/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/* Webhook destination delivery transport.
 *
 * Design notes:
 *  - POST exactly body_len bytes (the outbox envelope); curl sets
 *    Content-Length from CURLOPT_POSTFIELDSIZE_LARGE.
 *  - Redirects are never followed (CURLOPT_FOLLOWLOCATION=0); 3xx is a
 *    permanent failure so a moved endpoint is surfaced, not chased.
 *  - 100-continue is disabled via an empty "Expect:" header so proxies
 *    do not stall the request waiting for a body the receiver may reject.
 *  - SSRF guard runs BEFORE connect: every address returned by
 *    getaddrinfo() is classified; one forbidden address refuses the whole
 *    destination. The validated set is pinned via CURLOPT_RESOLVE so the
 *    connect uses the same resolution the check saw (mitigates DNS
 *    rebinding between check and connect; literal-IP hosts need no DNS).
 *  - 169.254.169.254 (cloud metadata) is always rejected, even when
 *    allow_private is set. This applies to IPv4-embedded IPv6 forms too.
 *  - Secrets are never logged; only a short status summary is emitted.
 */

#define _POSIX_C_SOURCE 200809L

#include "web/webhook_destination_client.h"

#define LOG_COMPONENT "WebhookDestination"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdarg.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <curl/curl.h>
#include <mbedtls/md.h>

#include "core/logger.h"
#include "core/version.h"
#include "utils/memory.h"

#define URL_MAX WEBHOOK_DESTINATION_URL_MAX

/* ------------------------------------------------------------------ */
/* Address classification (SSRF guard)                                */
/* ------------------------------------------------------------------ */

#define METADATA_IPV4 0xA9FEA9FEu /* 169.254.169.254 */

static bool ipv4_forbidden(uint32_t ip, bool allow_private) {
    /* Cloud metadata is never allowed, even with allow_private. */
    if (ip == METADATA_IPV4) return true;
    if (allow_private) return false;
    /* this-network, loopback, link-local */
    if ((ip & 0xFF000000u) == 0x00000000u) return true;  /* 0.0.0.0/8   */
    if ((ip & 0xFF000000u) == 0x7F000000u) return true;  /* 127.0.0.0/8 */
    if ((ip & 0xFFFF0000u) == 0xA9FE0000u) return true;  /* 169.254.0.0/16 */
    /* RFC1918 */
    if ((ip & 0xFF000000u) == 0x0A000000u) return true;  /* 10.0.0.0/8  */
    if ((ip & 0xFFF00000u) == 0xAC100000u) return true;  /* 172.16.0.0/12 */
    if ((ip & 0xFFFF0000u) == 0xC0A80000u) return true;  /* 192.168.0.0/16 */
    /* CGNAT / shared address space */
    if ((ip & 0xFFC00000u) == 0x64400000u) return true;  /* 100.64.0.0/10 */
    /* IETF protocol assignments + documentation/benchmark ranges */
    if ((ip & 0xFFFFFF00u) == 0xC0000000u) return true;  /* 192.0.0.0/24  */
    if ((ip & 0xFFFFFF00u) == 0xC0000200u) return true;  /* 192.0.2.0/24  */
    if ((ip & 0xFFFE0000u) == 0xC6120000u) return true;  /* 198.18.0.0/15 */
    if ((ip & 0xFFFFFF00u) == 0xC6336400u) return true;  /* 198.51.100.0/24 */
    if ((ip & 0xFFFFFF00u) == 0xCB007100u) return true;  /* 203.0.113.0/24 */
    /* multicast and reserved */
    if ((ip & 0xF0000000u) == 0xE0000000u) return true;  /* 224.0.0.0/4   */
    if ((ip & 0xF0000000u) == 0xF0000000u) return true;  /* 240.0.0.0/4   */
    return false;
}

/* Returns true if an IPv4 address is the metadata endpoint (or embedded in
 * a tunnel). Used by the always-reject check. */
static bool ipv4_is_metadata(uint32_t ip) {
    return ip == METADATA_IPV4;
}

static bool ipv6_forbidden(const struct in6_addr *addr, bool allow_private) {
    const unsigned char *b = addr->s6_addr;

    /* :: (unspecified) */
    static const unsigned char zero[16] = {0};
    if (memcmp(b, zero, 16) == 0) return !allow_private;

    /* ::1 (loopback) */
    static const unsigned char loopback[16] = {
        0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1
    };
    if (memcmp(b, loopback, 16) == 0) return !allow_private;

    /* IPv4-mapped ::ffff:a.b.c.d — classify the embedded address. The
     * metadata address is refused regardless of allow_private. */
    if (memcmp(b,
               (const unsigned char[]){0,0,0,0,0,0,0,0,0,0,0xff,0xff},
               12) == 0) {
        uint32_t ip = ((uint32_t)b[12] << 24) | ((uint32_t)b[13] << 16) |
                      ((uint32_t)b[14] << 8) | (uint32_t)b[15];
        if (ipv4_is_metadata(ip)) return true;
        return ipv4_forbidden(ip, allow_private);
    }

    /* IPv4-compatible ::a.b.c.d (deprecated) — classify embedded address. */
    static const unsigned char v4compat_zero[12] = {0};
    if (memcmp(b, v4compat_zero, 12) == 0) {
        uint32_t ip = ((uint32_t)b[12] << 24) | ((uint32_t)b[13] << 16) |
                      ((uint32_t)b[14] << 8) | (uint32_t)b[15];
        if (ipv4_is_metadata(ip)) return true;
        return ipv4_forbidden(ip, allow_private);
    }

    /* NAT64 64:ff9b::/96 — last 4 bytes are the embedded IPv4. */
    static const unsigned char nat64[12] = {0x00,0x64,0xff,0x9b,0,0,0,0,0,0,0,0};
    if (memcmp(b, nat64, 12) == 0) {
        uint32_t ip = ((uint32_t)b[12] << 24) | ((uint32_t)b[13] << 16) |
                      ((uint32_t)b[14] << 8) | (uint32_t)b[15];
        if (ipv4_is_metadata(ip)) return true;
        return ipv4_forbidden(ip, allow_private);
    }

    /* 6to4 2002:xxxx::/16 — bytes 2..5 are the embedded IPv4. */
    if (b[0] == 0x20 && b[1] == 0x02) {
        uint32_t ip = ((uint32_t)b[2] << 24) | ((uint32_t)b[3] << 16) |
                      ((uint32_t)b[4] << 8) | (uint32_t)b[5];
        if (ipv4_is_metadata(ip)) return true;
        return ipv4_forbidden(ip, allow_private);
    }

    if (allow_private) return false;

    /* 100::/64 discard-only */
    if (b[0] == 0x00 && b[1] == 0x64 &&
        b[2] == 0 && b[3] == 0 && b[4] == 0 && b[5] == 0 &&
        b[6] == 0 && b[7] == 0) return true;

    /* 2001::/32 Teredo — embedded IPv4 is obfuscated; treat as refused. */
    if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00)
        return true;

    /* 2001:db8::/32 documentation */
    if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8)
        return true;

    /* 2001:db8:1::/48 is inside the range above; no separate check needed */

    /* fc00::/7 unique local */
    if ((b[0] & 0xfe) == 0xfc) return true;

    /* fe80::/10 link-local */
    if (b[0] == 0xfe && (b[1] & 0xc0) == 0x80) return true;

    /* fec0::/10 site-local (deprecated) */
    if (b[0] == 0xfe && (b[1] & 0xc0) == 0xc0) return true;

    /* ff00::/8 multicast */
    if (b[0] == 0xff) return true;

    return false;
}

bool webhook_address_permitted(const struct sockaddr *addr,
                               bool allow_private) {
    if (!addr) return false;
    if (addr->sa_family == AF_INET) {
        const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
        uint32_t ip = ntohl(in->sin_addr.s_addr);
        return !ipv4_forbidden(ip, allow_private);
    }
    if (addr->sa_family == AF_INET6) {
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)addr;
        return !ipv6_forbidden(&in6->sin6_addr, allow_private);
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Signature                                                          */
/* ------------------------------------------------------------------ */

int webhook_signature_hmac_hex(const char *secret, uint64_t timestamp,
                               const char *body, size_t body_len,
                               char out[WEBHOOK_DESTINATION_SIGNATURE_HEX_LEN + 1]) {
    if (!out) return -1;
    out[0] = '\0';
    if (!secret || !body) return -1;

    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!info) return -1;

    char prefix[24];
    int prefix_len = snprintf(prefix, sizeof(prefix), "%llu.",
                              (unsigned long long)timestamp);
    if (prefix_len < 0 || (size_t)prefix_len >= sizeof(prefix)) return -1;

    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    if (mbedtls_md_setup(&ctx, info, 1) != 0) {
        mbedtls_md_free(&ctx);
        return -1;
    }
    if (mbedtls_md_hmac_starts(&ctx, (const unsigned char *)secret,
                               strlen(secret)) != 0) {
        mbedtls_md_free(&ctx);
        return -1;
    }
    int rc = 0;
    rc |= mbedtls_md_hmac_update(&ctx, (const unsigned char *)prefix,
                                 (size_t)prefix_len);
    rc |= mbedtls_md_hmac_update(&ctx, (const unsigned char *)body, body_len);
    unsigned char digest[32];
    if (rc != 0 || mbedtls_md_hmac_finish(&ctx, digest) != 0) {
        mbedtls_md_free(&ctx);
        memset(digest, 0, sizeof(digest));
        return -1;
    }
    mbedtls_md_free(&ctx);

    static const char hex_digits[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hex_digits[(digest[i] >> 4) & 0x0f];
        out[i * 2 + 1] = hex_digits[digest[i] & 0x0f];
    }
    out[64] = '\0';
    memset(digest, 0, sizeof(digest));
    return 0;
}

const char *webhook_result_string(webhook_result_t result) {
    switch (result) {
        case WEBHOOK_RESULT_OK: return "ok";
        case WEBHOOK_RESULT_RETRYABLE: return "retryable";
        case WEBHOOK_RESULT_PERMANENT: return "permanent";
        default: return "unknown";
    }
}

/* ------------------------------------------------------------------ */
/* Internal helpers                                                   */
/* ------------------------------------------------------------------ */

static void set_error(char *error, size_t error_size, const char *fmt, ...) {
    if (!error || error_size == 0) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(error, error_size, fmt, args);
    va_end(args);
}

typedef struct {
    char data[WEBHOOK_DESTINATION_RESPONSE_CAPTURE_MAX];
    size_t len;
    bool truncated;
} response_capture_t;

static size_t capture_response(char *ptr, size_t size, size_t nmemb,
                               void *userdata) {
    response_capture_t *capture = userdata;
    size_t chunk = size * nmemb;
    size_t remaining = WEBHOOK_DESTINATION_RESPONSE_CAPTURE_MAX - capture->len;
    size_t take = chunk < remaining ? chunk : remaining;
    if (take > 0) {
        memcpy(capture->data + capture->len, ptr, take);
        capture->len += take;
    }
    if (take < chunk) capture->truncated = true;
    /* Always consume the full chunk so curl does not abort the transfer;
     * the response body itself is not needed for delivery classification. */
    return chunk;
}

typedef struct {
    struct curl_slist *pins;      /* CURLOPT_RESOLVE entries */
    bool built;
} pin_list_t;

static void pin_list_free(pin_list_t *pins) {
    if (pins->pins) curl_slist_free_all(pins->pins);
    pins->pins = NULL;
    pins->built = false;
}

/* Format one pin entry "host:port:addr". IPv6 addresses are bracketed. */
static int pin_list_add(pin_list_t *pins, const char *host,
                        const char *port_text,
                        const struct addrinfo *ai) {
    char addr[INET6_ADDRSTRLEN + 1] = {0};
    const void *src = NULL;
    if (ai->ai_family == AF_INET) {
        src = &((const struct sockaddr_in *)ai->ai_addr)->sin_addr;
    } else if (ai->ai_family == AF_INET6) {
        src = &((const struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
    } else {
        return -1;
    }
    if (!inet_ntop(ai->ai_family, src, addr, sizeof(addr))) return -1;

    char entry[WEBHOOK_DESTINATION_URL_MAX + INET6_ADDRSTRLEN + 32];
    if (ai->ai_family == AF_INET6) {
        snprintf(entry, sizeof(entry), "%s:%s:[%s]", host, port_text, addr);
    } else {
        snprintf(entry, sizeof(entry), "%s:%s:%s", host, port_text, addr);
    }
    struct curl_slist *next = curl_slist_append(pins->pins, entry);
    if (!next) return -1;
    pins->pins = next;
    pins->built = true;
    return 0;
}

/* Parse "scheme://host[:port][/path]..." via libcurl's URL parser. */
typedef struct {
    char scheme[16];
    char host[256];
    char port[8];
    bool port_explicit;
    bool has_userinfo;
    bool has_fragment;
    bool is_ipv6_literal;
} parsed_url_t;

static int parse_url(const char *url, parsed_url_t *out,
                     char *error, size_t error_size) {
    memset(out, 0, sizeof(*out));
    CURLU *handle = curl_url();
    if (!handle) {
        set_error(error, error_size, "webhook: URL parser unavailable");
        return -1;
    }
    CURLUcode set_rc = curl_url_set(handle, CURLUPART_URL, url, 0);
    if (set_rc != CURLUE_OK) {
        curl_url_cleanup(handle);
        set_error(error, error_size, "webhook: malformed URL");
        return -1;
    }

    char *scheme = NULL, *host = NULL, *port = NULL, *user = NULL,
         *passwd = NULL, *fragment = NULL;
    curl_url_get(handle, CURLUPART_SCHEME, &scheme, 0);
    curl_url_get(handle, CURLUPART_HOST, &host, 0);
    curl_url_get(handle, CURLUPART_PORT, &port, 0);
    curl_url_get(handle, CURLUPART_USER, &user, 0);
    curl_url_get(handle, CURLUPART_PASSWORD, &passwd, 0);
    curl_url_get(handle, CURLUPART_FRAGMENT, &fragment, 0);

    int rc = -1;
    if (!scheme || !host || !host[0]) {
        set_error(error, error_size, "webhook: URL is missing scheme or host");
        goto done;
    }
    if (user || passwd) {
        set_error(error, error_size,
                  "webhook: URL must not contain userinfo");
        goto done;
    }
    if (fragment) {
        set_error(error, error_size, "webhook: URL must not contain a fragment");
        goto done;
    }

    /* Host charset sanity: printable ASCII only; no '%' (no pct-encoding
     * tricks), no whitespace. getaddrinfo does the real validation. */
    for (const char *p = host; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x21 || c > 0x7e || c == '%') {
            set_error(error, error_size, "webhook: host contains invalid characters");
            goto done;
        }
    }

    /* libcurl keeps IPv6 literals bracketed; strip for getaddrinfo. */
    const char *host_effective = host;
    size_t host_len = strlen(host);
    if (host[0] == '[') {
        if (host_len < 2 || host[host_len - 1] != ']') {
            set_error(error, error_size, "webhook: malformed IPv6 literal host");
            goto done;
        }
        host_effective = host + 1;
        host_len -= 2;
        out->is_ipv6_literal = true;
    }
    if (strlen(scheme) >= sizeof(out->scheme) ||
        host_len >= sizeof(out->host)) {
        set_error(error, error_size, "webhook: URL component too long");
        goto done;
    }
    snprintf(out->scheme, sizeof(out->scheme), "%s", scheme);
    snprintf(out->host, sizeof(out->host), "%.*s", (int)host_len, host_effective);

    if (port) {
        /* curl returns the port as given; must be all digits and 1..65535 */
        size_t n = strlen(port);
        if (n == 0 || n > 5) {
            set_error(error, error_size, "webhook: invalid port");
            goto done;
        }
        long value = 0;
        for (size_t i = 0; i < n; i++) {
            if (!isdigit((unsigned char)port[i])) {
                set_error(error, error_size, "webhook: invalid port");
                goto done;
            }
            value = value * 10 + (port[i] - '0');
        }
        if (value < 1 || value > 65535) {
            set_error(error, error_size, "webhook: port out of range");
            goto done;
        }
        snprintf(out->port, sizeof(out->port), "%ld", value);
        out->port_explicit = true;
    } else {
        snprintf(out->port, sizeof(out->port),
                 strcmp(scheme, "https") == 0 ? "443" : "80");
    }
    rc = 0;

done:
    curl_free(scheme);
    curl_free(host);
    curl_free(port);
    curl_free(user);
    curl_free(passwd);
    curl_free(fragment);
    curl_url_cleanup(handle);
    return rc;
}

/* Resolve host and verify every returned address against the SSRF policy.
 * Fills *pins with "host:port:addr" entries for validated addresses.
 * Returns 0 on success, -1 if any address is forbidden (or resolution
 * fails), storing a message in error. */
static int resolve_and_verify(const parsed_url_t *url, bool allow_private,
                              pin_list_t *pins, char *error, size_t error_size) {
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICSERV;

    struct addrinfo *results = NULL;
    int rc = getaddrinfo(url->host, url->port, &hints, &results);
    if (rc != 0 || !results) {
        /* DNS failure / resolution error — treat as retryable transport. */
        set_error(error, error_size, "webhook: could not resolve host");
        if (results) freeaddrinfo(results);
        return -2;
    }

    char forbidden_desc[INET6_ADDRSTRLEN + 16] = {0};
    for (struct addrinfo *ai = results; ai; ai = ai->ai_next) {
        if (webhook_address_permitted(ai->ai_addr, allow_private)) continue;
        const void *src = NULL;
        if (ai->ai_family == AF_INET) {
            src = &((struct sockaddr_in *)ai->ai_addr)->sin_addr;
        } else if (ai->ai_family == AF_INET6) {
            src = &((struct sockaddr_in6 *)ai->ai_addr)->sin6_addr;
        }
        if (src) {
            if (!inet_ntop(ai->ai_family, src, forbidden_desc, sizeof(forbidden_desc))) {
                snprintf(forbidden_desc, sizeof(forbidden_desc), "?");
            }
        }
        set_error(error, error_size,
                  "webhook: destination resolves to a forbidden address (%s)",
                  forbidden_desc);
        freeaddrinfo(results);
        return -1;
    }

    /* Pin the validated addresses so the connect cannot be re-pointed by a
     * concurrent DNS re-resolution. Skip for IPv6 literals: no DNS lookup
     * happens for them, and a bracketed pin list is ambiguous. */
    if (!url->is_ipv6_literal) {
        for (struct addrinfo *ai = results; ai; ai = ai->ai_next) {
            /* On pin failure, fall back to unpinned connect (the addresses
             * were still verified); the rebinding caveat is documented. */
            if (pin_list_add(pins, url->host, url->port, ai) != 0) {
                log_warn("WebhookDestination: failed to build resolve pin for one address");
            }
        }
    }
    freeaddrinfo(results);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Publish                                                            */
/* ------------------------------------------------------------------ */

static webhook_result_t result_from_http_status(long status) {
    if (status >= 200 && status <= 299) return WEBHOOK_RESULT_OK;
    if (status >= 300 && status <= 499) return WEBHOOK_RESULT_PERMANENT;
    if (status >= 500 && status <= 599) return WEBHOOK_RESULT_RETRYABLE;
    return WEBHOOK_RESULT_PERMANENT; /* 1xx or out-of-range: do not retry */
}

static webhook_result_t result_from_curl_code(CURLcode code) {
    switch (code) {
        case CURLE_OK:
            return WEBHOOK_RESULT_OK;
        /* Configuration / URL problems: never retry. */
        case CURLE_URL_MALFORMAT:
        case CURLE_UNSUPPORTED_PROTOCOL:
        case CURLE_TOO_LARGE:
            return WEBHOOK_RESULT_PERMANENT;
        /* TLS verification failures: destination problem, not transient. */
        case CURLE_PEER_FAILED_VERIFICATION:
        case CURLE_SSL_ISSUER_ERROR:
        case CURLE_SSL_INVALIDCERTSTATUS:
        case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
        case CURLE_SSL_CERTPROBLEM:
            return WEBHOOK_RESULT_PERMANENT;
        /* Everything else (timeout, refused, reset, recv/send errors,
         * resolution failure) is transient network territory. */
        default:
            return WEBHOOK_RESULT_RETRYABLE;
    }
}

webhook_result_t webhook_destination_publish(
    const webhook_destination_t *dest,
    const char *body, size_t body_len,
    const char *event_id, uint64_t timestamp,
    char *error, size_t error_size) {
    if (error && error_size > 0) error[0] = '\0';

    if (!dest || !body || !event_id) {
        set_error(error, error_size, "webhook: missing destination, body or event id");
        return WEBHOOK_RESULT_PERMANENT;
    }
    if (dest->timeout_ms < WEBHOOK_DESTINATION_TIMEOUT_MIN_MS ||
        dest->timeout_ms > WEBHOOK_DESTINATION_TIMEOUT_MAX_MS) {
        set_error(error, error_size,
                  "webhook: timeout out of range (must be 1000..%d ms)",
                  WEBHOOK_DESTINATION_TIMEOUT_MAX_MS);
        return WEBHOOK_RESULT_PERMANENT;
    }
    /* event_id goes into an HTTP header; reject control characters. */
    for (const char *p = event_id; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7f) {
            set_error(error, error_size, "webhook: event id contains control characters");
            return WEBHOOK_RESULT_PERMANENT;
        }
    }
    if (strlen(event_id) > WEBHOOK_DESTINATION_EVENT_ID_MAX) {
        set_error(error, error_size, "webhook: event id too long");
        return WEBHOOK_RESULT_PERMANENT;
    }
    /* Secret must not contain NUL/control chars either (defense in depth for
     * the signing input). */
    for (const char *p = dest->secret; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7f) {
            set_error(error, error_size, "webhook: secret contains control characters");
            return WEBHOOK_RESULT_PERMANENT;
        }
    }

    /* ---- Parse + SSRF guard ---- */
    parsed_url_t parsed;
    if (parse_url(dest->url, &parsed, error, error_size) != 0)
        return WEBHOOK_RESULT_PERMANENT;

    bool is_https = strcasecmp(parsed.scheme, "https") == 0;
    bool is_http = strcasecmp(parsed.scheme, "http") == 0;
    if (!is_https && !(is_http && dest->allow_insecure_http)) {
        set_error(error, error_size,
                  "webhook: https required unless allow_insecure_http is set");
        return WEBHOOK_RESULT_PERMANENT;
    }

    pin_list_t pins = {0};
    int resolve_rc = resolve_and_verify(&parsed, dest->allow_private, &pins,
                                        error, error_size);
    if (resolve_rc != 0) {
        pin_list_free(&pins);
        /* -1 = forbidden by policy (permanent); -2 = DNS/transport (retry). */
        return resolve_rc == -1 ? WEBHOOK_RESULT_PERMANENT
                                : WEBHOOK_RESULT_RETRYABLE;
    }

    /* ---- Build the request ---- */
    char signature_hex[WEBHOOK_DESTINATION_SIGNATURE_HEX_LEN + 1];
    if (webhook_signature_hmac_hex(dest->secret, timestamp, body, body_len,
                                   signature_hex) != 0) {
        set_error(error, error_size, "webhook: signature computation failed");
        pin_list_free(&pins);
        return WEBHOOK_RESULT_PERMANENT;
    }

    char signature_header[160];
    snprintf(signature_header, sizeof(signature_header),
             "t=%llu,v1=%s", (unsigned long long)timestamp, signature_hex);

    CURL *curl = curl_easy_init();
    if (!curl) {
        set_error(error, error_size, "webhook: failed to initialize HTTP client");
        pin_list_free(&pins);
        return WEBHOOK_RESULT_RETRYABLE;
    }

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    headers = curl_slist_append(headers, "Expect:");
    headers = curl_slist_append(headers, "User-Agent: lightnvr/" LIGHTNVR_VERSION_STRING);
    char ts_hdr[96];
    snprintf(ts_hdr, sizeof(ts_hdr), "X-LightNVR-Timestamp: %llu",
             (unsigned long long)timestamp);
    headers = curl_slist_append(headers, ts_hdr);
    char id_hdr[WEBHOOK_DESTINATION_EVENT_ID_MAX + 32];
    snprintf(id_hdr, sizeof(id_hdr), "X-LightNVR-Event-Id: %s", event_id);
    headers = curl_slist_append(headers, id_hdr);
    char sig_hdr[192];
    snprintf(sig_hdr, sizeof(sig_hdr), "X-LightNVR-Signature: %s", signature_header);
    headers = curl_slist_append(headers, sig_hdr);

    response_capture_t capture;
    memset(&capture, 0, sizeof(capture));

    curl_easy_setopt(curl, CURLOPT_URL, dest->url);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body_len);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)dest->timeout_ms);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)dest->timeout_ms);
#if LIBCURL_VERSION_NUM >= ((7 << 16) | (85 << 8) | 0) /* 7.85.0 */
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
#endif
    /* TLS: verify peer, verify host, TLS >= 1.2. */
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    /* Response capture is capped; body is never logged. */
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, capture_response);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &capture);
    if (pins.pins) {
        curl_easy_setopt(curl, CURLOPT_RESOLVE, pins.pins);
    }

    CURLcode code = curl_easy_perform(curl);
    long status = 0;
    if (code == CURLE_OK) {
        if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
            status = 0;
        }
    }

    webhook_result_t result;
    if (code == CURLE_OK) {
        result = result_from_http_status(status);
        if (result == WEBHOOK_RESULT_OK) {
            log_debug("WebhookDestination: delivery to host succeeded (HTTP %ld)",
                      status);
        } else if (result == WEBHOOK_RESULT_PERMANENT) {
            set_error(error, error_size, "webhook: HTTP %ld", status);
            log_warn("WebhookDestination: permanent failure, HTTP %ld", status);
        } else {
            set_error(error, error_size, "webhook: HTTP %ld", status);
            log_warn("WebhookDestination: retryable failure, HTTP %ld", status);
        }
    } else {
        result = result_from_curl_code(code);
        set_error(error, error_size, "webhook: %s", curl_easy_strerror(code));
        log_warn("WebhookDestination: transport failure (curl %d): %s",
                 (int)code, curl_easy_strerror(code));
    }

    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    pin_list_free(&pins);
    /* Best-effort wipe of the derived signature material. */
    secure_zero_memory(signature_hex, sizeof(signature_hex));
    secure_zero_memory(&capture, sizeof(capture));
    return result;
}
