/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_WEBHOOK_DESTINATION_CLIENT_H
#define LIGHTNVR_WEBHOOK_DESTINATION_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/socket.h>

/* Webhook delivery transport.
 *
 * Posts the exact outbox envelope bytes to a destination-configured HTTPS
 * (or, when explicitly allowed, HTTP) endpoint. Implements the SSRF guard
 * required before any connection attempt and signs the request with an
 * HMAC-SHA256 over "<timestamp>.<body>".
 *
 * The caller (delivery worker) is responsible for fetching/decrypting the
 * secret; this module never touches the database. The `secret` field of
 * webhook_destination_t is the DECRYPTED secret owned by the caller.
 *
 * SSRF policy (all resolved addresses are checked before connecting):
 *   - Loopback (127.0.0.0/8, ::1), link-local (169.254.0.0/16, fe80::/10),
 *     CGNAT (100.64.0.0/10), 0.0.0.0/8, RFC1918 (10/8, 172.16/12,
 *     192.168/16), IETF/benchmark/documentation ranges, multicast, reserved
 *     and IPv6 ULA/unspecified/transition ranges are all REJECTED unless
 *     allow_private is set.
 *   - 169.254.169.254 (cloud metadata) and any IPv4-embedded form of it are
 *     ALWAYS rejected, even with allow_private set.
 *   - If ANY resolved address is forbidden, the whole destination is
 *     refused (fail closed).
 *   - Resolution for the check and the actual connect are the same set of
 *     addresses (they are pinned with CURLOPT_RESOLVE), which closes the
 *     DNS-rebinding window between check and connect. For IPv6-literal
 *     hosts there is no DNS, so no pin is applied (none is needed).
 *     Residual caveat: if pinning were not possible (e.g. IPv6 literal),
 *     a hostile DNS answer could still swap addresses between the check
 *     and the connect; HTTPS with a valid certificate plus
 *     allow_private=0 (or the metadata-IP override) is the mitigation.
 *
 * DNS rebinding note: the check-then-connect sequence cannot be made
 * atomic for names, hence the CURLOPT_RESOLVE pin. Do not "simplify" this
 * back to a plain hostname connect.
 */

#define WEBHOOK_DESTINATION_URL_MAX 2048
#define WEBHOOK_DESTINATION_SECRET_MAX 256
#define WEBHOOK_DESTINATION_EVENT_ID_MAX 128
#define WEBHOOK_DESTINATION_TIMEOUT_MIN_MS 1
#define WEBHOOK_DESTINATION_TIMEOUT_MAX_MS 60000
#define WEBHOOK_DESTINATION_DEFAULT_TIMEOUT_MS 10000
/* Response bodies are never logged; capture is capped at this many bytes. */
#define WEBHOOK_DESTINATION_RESPONSE_CAPTURE_MAX 4096
#define WEBHOOK_DESTINATION_ERROR_MAX 256
#define WEBHOOK_DESTINATION_SIGNATURE_HEX_LEN 64 /* 32-byte SHA256 as hex */

typedef struct {
    char url[WEBHOOK_DESTINATION_URL_MAX];
    /* Decrypted secret. Empty string is allowed (HMAC with empty key). */
    char secret[WEBHOOK_DESTINATION_SECRET_MAX];
    int timeout_ms;          /* connect and total timeout, milliseconds */
    bool allow_private;      /* allow loopback/RFC1918/etc.; metadata IP still refused */
    bool allow_insecure_http; /* allow http:// (default requires https) */
} webhook_destination_t;

typedef enum {
    WEBHOOK_RESULT_OK = 0,      /* 2xx                        */
    WEBHOOK_RESULT_RETRYABLE,   /* 5xx / transport failure / timeout / conn reset */
    WEBHOOK_RESULT_PERMANENT    /* 4xx / 3xx (redirects refused) / invalid config */
} webhook_result_t;

const char *webhook_result_string(webhook_result_t result);

/* Publish `body` (exactly body_len bytes, as stored in the outbox) to the
 * destination. `timestamp` is a unix epoch in seconds used both in the
 * X-LightNVR-Timestamp header and inside the signature payload.
 *
 * Headers sent:
 *   Content-Type: application/json
 *   User-Agent: lightnvr/<version>
 *   Expect: (empty)
 *   X-LightNVR-Event-Id: <event_id>
 *   X-LightNVR-Timestamp: <timestamp>
 *   X-LightNVR-Signature: t=<timestamp>,v1=<lowercase-hex HMAC-SHA256(secret, "<timestamp>.<body>")>
 *
 * On failure `error` (if non-NULL) is filled with a short, secret-free
 * message. Returns a classification usable by the delivery worker to decide
 * retry vs dead-letter. */
webhook_result_t webhook_destination_publish(
    const webhook_destination_t *dest,
    const char *body, size_t body_len,
    const char *event_id, uint64_t timestamp,
    char *error, size_t error_size);

/* ---- Test/introspection helpers (not used by the delivery worker) ---- */

/* True iff `addr` is permitted for webhook delivery under the SSRF policy.
 * 169.254.169.254 (and IPv4-embedded forms) are never permitted. */
bool webhook_address_permitted(const struct sockaddr *addr, bool allow_private);

/* Compute lowercase hex HMAC-SHA256(secret, "<timestamp>.<body>").
 * `out` must hold at least 65 bytes (64 hex + NUL). Returns 0 on success. */
int webhook_signature_hmac_hex(const char *secret, uint64_t timestamp,
                               const char *body, size_t body_len,
                               char out[WEBHOOK_DESTINATION_SIGNATURE_HEX_LEN + 1]);

#endif /* LIGHTNVR_WEBHOOK_DESTINATION_CLIENT_H */
