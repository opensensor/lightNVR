/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <ctype.h>
#include <string.h>
#include <strings.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <time.h>
#include <mbedtls/sha256.h>

#include "web/httpd_utils.h"
#include "web/request_response.h"
#define LOG_COMPONENT "HTTP"
#include "core/logger.h"
#include "core/config.h"
#include "utils/strings.h"
#include "database/db_auth.h"
#include "database/db_system_settings.h"
#include "database/db_api_tokens.h"
#include "database/db_fleet_query.h"
#include "database/db_streams.h"
#include "web/audit_log.h"

#define MEDIA_AUTH_CACHE_CAPACITY \
    ((MAX_STREAMS * 2 < 64) ? 64 : ((MAX_STREAMS * 2 > 2048) ? 2048 : MAX_STREAMS * 2))
#define MEDIA_AUTH_CACHE_TTL_SECONDS 30

typedef struct {
    bool occupied;
    char fingerprint[65];
    char stream_name[MAX_STREAM_NAME];
    authorization_action_t action;
    time_t authorized_until;
    time_t last_used;
    int64_t grant_expires_at; /* 0 when no effective grant expires */
} media_auth_cache_entry_t;

static media_auth_cache_entry_t g_media_auth_cache[MEDIA_AUTH_CACHE_CAPACITY];
static pthread_mutex_t g_media_auth_cache_mutex = PTHREAD_MUTEX_INITIALIZER;

cJSON* httpd_parse_json_body(const http_request_t *req) {
    if (!req || !req->body || req->body_len == 0) {
        return NULL;
    }

    // Make a null-terminated copy of the body
    char *body = malloc(req->body_len + 1);
    if (!body) {
        log_error("Failed to allocate memory for request body");
        return NULL;
    }

    memcpy(body, req->body, req->body_len);
    body[req->body_len] = '\0';

    cJSON *json = cJSON_Parse(body);
    free(body);

    if (!json) {
        log_error("Failed to parse JSON from request body");
        return NULL;
    }

    return json;
}

/**
 * Base64 decode helper for Basic Auth
 */
static int base64_decode(const char *src, size_t src_len, char *dst, size_t dst_size) {
    static const unsigned char table[256] = {
        ['A']=0,['B']=1,['C']=2,['D']=3,['E']=4,['F']=5,['G']=6,['H']=7,
        ['I']=8,['J']=9,['K']=10,['L']=11,['M']=12,['N']=13,['O']=14,['P']=15,
        ['Q']=16,['R']=17,['S']=18,['T']=19,['U']=20,['V']=21,['W']=22,['X']=23,
        ['Y']=24,['Z']=25,['a']=26,['b']=27,['c']=28,['d']=29,['e']=30,['f']=31,
        ['g']=32,['h']=33,['i']=34,['j']=35,['k']=36,['l']=37,['m']=38,['n']=39,
        ['o']=40,['p']=41,['q']=42,['r']=43,['s']=44,['t']=45,['u']=46,['v']=47,
        ['w']=48,['x']=49,['y']=50,['z']=51,['0']=52,['1']=53,['2']=54,['3']=55,
        ['4']=56,['5']=57,['6']=58,['7']=59,['8']=60,['9']=61,['+']=62,['/']=63
    };

    size_t j = 0;
    unsigned int accum = 0;
    int bits = 0;

    for (size_t i = 0; i < src_len && src[i] != '='; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c == ' ' || c == '\n' || c == '\r') continue;
        accum = (accum << 6) | table[c];
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (j < dst_size - 1) {
                dst[j++] = (char)((accum >> bits) & 0xFF);
            }
        }
    }
    dst[j] = '\0';
    return (int)j;
}

static bool normalize_ip_literal(const char *input, char *normalized, size_t normalized_size) {
    if (!input || !normalized || normalized_size == 0) {
        return false;
    }

    normalized[0] = '\0';

    char candidate_buffer[INET6_ADDRSTRLEN + 8];
    if (strlen(input) >= sizeof(candidate_buffer)) {
        return false;
    }
    safe_strcpy(candidate_buffer, input, sizeof(candidate_buffer), 0);

    char *candidate = trim_ascii_whitespace(candidate_buffer);
    if (!candidate || candidate[0] == '\0') {
        return false;
    }

    if (candidate[0] == '[') {
        char *closing = strchr(candidate, ']');
        if (!closing || closing[1] != '\0') {
            return false;
        }
        *closing = '\0';
        candidate++;
    }

    unsigned char addr[sizeof(struct in6_addr)] = {0};
    if (inet_pton(AF_INET, candidate, addr) == 1) {
        return inet_ntop(AF_INET, addr, normalized, (socklen_t)normalized_size) != NULL;
    }
    if (inet_pton(AF_INET6, candidate, addr) == 1) {
        return inet_ntop(AF_INET6, addr, normalized, (socklen_t)normalized_size) != NULL;
    }
    return false;
}

static bool ip_matches_cidr_list(const char *cidr_list, const char *ip) {
    if (!cidr_list || cidr_list[0] == '\0' || !ip || ip[0] == '\0') {
        return false;
    }

    user_t rules;
    memset(&rules, 0, sizeof(rules));
    safe_strcpy(rules.allowed_login_cidrs, cidr_list, sizeof(rules.allowed_login_cidrs), 0);
    rules.has_login_cidr_restriction = true;
    return db_auth_ip_allowed_for_user(&rules, ip);
}

static int resolve_client_ip_from_forwarded_headers(const http_request_t *req,
                                                    char *client_ip,
                                                    size_t client_ip_size) {
    const char *xff = http_request_get_header(req, "X-Forwarded-For");
    if (xff && xff[0] != '\0') {
        char xff_copy[1024];
        if (strlen(xff) >= sizeof(xff_copy)) {
            return -1;
        }
        safe_strcpy(xff_copy, xff, sizeof(xff_copy), 0);

        char normalized_tokens[16][INET6_ADDRSTRLEN] = {{0}};
        int token_count = 0;
        char *saveptr = NULL;
        for (char *token = strtok_r(xff_copy, ",", &saveptr);
             token != NULL && token_count < 16;
             token = strtok_r(NULL, ",", &saveptr)) {
            char normalized[INET6_ADDRSTRLEN] = {0};
            if (!normalize_ip_literal(token, normalized, sizeof(normalized))) {
                return -1;
            }
            safe_strcpy(normalized_tokens[token_count], normalized, sizeof(normalized_tokens[token_count]), 0);
            token_count++;
        }

        if (token_count > 0) {
            for (int i = token_count - 1; i >= 0; --i) {
                if (!ip_matches_cidr_list(g_config.trusted_proxy_cidrs, normalized_tokens[i])) {
                    safe_strcpy(client_ip, normalized_tokens[i], client_ip_size, 0);
                    return 0;
                }
            }
        }
    }

    const char *x_real_ip = http_request_get_header(req, "X-Real-IP");
    if (x_real_ip && x_real_ip[0] != '\0') {
        char normalized[INET6_ADDRSTRLEN] = {0};
        if (!normalize_ip_literal(x_real_ip, normalized, sizeof(normalized))) {
            return -1;
        }
        safe_strcpy(client_ip, normalized, client_ip_size, 0);
        return 0;
    }

    return -1;
}

int httpd_get_basic_auth_credentials(const http_request_t *req,
                                      char *username, size_t username_size,
                                      char *password, size_t password_size) {
    if (!req || !username || !password) return -1;

    username[0] = '\0';
    password[0] = '\0';

    const char *auth = http_request_get_header(req, "Authorization");
    if (!auth) return -1;

    // Check for "Basic " prefix
    if (strncasecmp(auth, "Basic ", 6) != 0) return -1;

    const char *encoded = auth + 6;
    while (*encoded == ' ') encoded++;

    // Decode base64
    char decoded[256] = {0};
    base64_decode(encoded, strlen(encoded), decoded, sizeof(decoded));

    // Split at ':'
    char *colon = strchr(decoded, ':');
    if (!colon) return -1;

    *colon = '\0';
    safe_strcpy(username, decoded, username_size, 0);
    safe_strcpy(password, colon + 1, password_size, 0);

    return 0;
}

int httpd_get_api_key(const http_request_t *req, char *api_key, size_t api_key_size) {
    if (!req || !api_key || api_key_size == 0) {
        return -1;
    }

    api_key[0] = '\0';

    const char *header_value = http_request_get_header(req, "X-API-Key");
    if (header_value && copy_trimmed_value(api_key, api_key_size, header_value, 0)) {
        return 0;
    }

    const char *auth = http_request_get_header(req, "Authorization");
    if (!auth || strncasecmp(auth, "Bearer ", 7) != 0) {
        return -1;
    }

    return copy_trimmed_value(api_key, api_key_size, auth + 7, 0) ? 0 : -1;
}

bool httpd_peer_is_trusted_proxy(const http_request_t *req) {
    if (!req || req->client_ip[0] == '\0') return false;
    if (g_config.trusted_proxy_cidrs[0] == '\0') return false;
    char peer_ip[INET6_ADDRSTRLEN] = {0};
    if (!normalize_ip_literal(req->client_ip, peer_ip, sizeof(peer_ip))) {
        return false;
    }
    return ip_matches_cidr_list(g_config.trusted_proxy_cidrs, peer_ip);
}

int httpd_get_effective_client_ip(const http_request_t *req, char *client_ip, size_t client_ip_size) {
    if (!req || !client_ip || client_ip_size == 0) {
        return -1;
    }

    client_ip[0] = '\0';
    if (req->client_ip[0] == '\0') {
        return -1;
    }

    char peer_ip[INET6_ADDRSTRLEN] = {0};
    if (!normalize_ip_literal(req->client_ip, peer_ip, sizeof(peer_ip))) {
        return copy_trimmed_value(client_ip, client_ip_size, req->client_ip, 0) ? 0 : -1;
    }

    if (g_config.trusted_proxy_cidrs[0] != '\0' &&
        ip_matches_cidr_list(g_config.trusted_proxy_cidrs, peer_ip) &&
        resolve_client_ip_from_forwarded_headers(req, client_ip, client_ip_size) == 0) {
        return 0;
    }

    safe_strcpy(client_ip, peer_ip, client_ip_size, 0);
    return 0;
}

int httpd_get_cookie_value(const http_request_t *req, const char *cookie_name,
                           char *value, size_t value_size) {
    if (!req || !cookie_name || !value || value_size == 0) return -1;

    value[0] = '\0';
    const char *cookie = http_request_get_header(req, "Cookie");
    if (!cookie) return -1;

    size_t name_len = strlen(cookie_name);
    const char *cursor = cookie;

    while (cursor && *cursor) {
        while (*cursor == ' ' || *cursor == ';') cursor++;
        if (strncmp(cursor, cookie_name, name_len) == 0 && cursor[name_len] == '=') {
            const char *value_start = cursor + name_len + 1;
            const char *value_end = strchr(value_start, ';');
            size_t len = value_end ? (size_t)(value_end - value_start) : strlen(value_start);
            if (len == 0 || len >= value_size) return -1;
            memcpy(value, value_start, len);
            value[len] = '\0';
            return 0;
        }
        cursor = strchr(cursor, ';');
        if (cursor) cursor++;
    }

    return -1;
}

int httpd_get_session_token(const http_request_t *req, char *token, size_t token_size) {
    return httpd_get_cookie_value(req, "session", token, token_size);
}

int httpd_auth_absolute_timeout_seconds(void) {
    int64_t seconds = (int64_t)g_config.auth_absolute_timeout_hours * 3600;
    if (seconds <= 0 || seconds > INT32_MAX) {
        return 604800;
    }
    return (int)seconds;
}

int httpd_trusted_device_lifetime_seconds(void) {
    int64_t seconds = (int64_t)g_config.trusted_device_days * 86400;
    if (seconds <= 0 || seconds > INT32_MAX) {
        return 0;
    }
    return (int)seconds;
}

// Written once at server start-up, read by worker threads.
static volatile bool g_secure_cookies = false;

void httpd_set_secure_cookies(bool secure) {
    g_secure_cookies = secure;
}

bool httpd_secure_cookies(void) {
    return g_secure_cookies;
}

static const char *cookie_secure_attribute(void) {
    return g_secure_cookies ? "; Secure" : "";
}

void httpd_add_session_cookie(http_response_t *res, const char *token) {
    if (!res || !token || token[0] == '\0') {
        return;
    }

    char cookie_header[256];
    snprintf(cookie_header, sizeof(cookie_header),
             "session=%s; Path=/; Max-Age=%d; HttpOnly; SameSite=Lax%s",
             token, httpd_auth_absolute_timeout_seconds(), cookie_secure_attribute());
    http_response_add_header(res, "Set-Cookie", cookie_header);
}

void httpd_clear_session_cookie(http_response_t *res) {
    if (!res) {
        return;
    }
    char cookie_header[128];
    snprintf(cookie_header, sizeof(cookie_header),
             "session=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax%s",
             cookie_secure_attribute());
    http_response_add_header(res, "Set-Cookie", cookie_header);
}

void httpd_add_trusted_device_cookie(http_response_t *res, const char *token) {
    int lifetime = httpd_trusted_device_lifetime_seconds();
    if (!res || !token || token[0] == '\0' || lifetime <= 0) {
        return;
    }

    char cookie_header[256];
    snprintf(cookie_header, sizeof(cookie_header),
             "trusted_device=%s; Path=/; Max-Age=%d; HttpOnly; SameSite=Lax%s",
             token, lifetime, cookie_secure_attribute());
    http_response_add_header(res, "Set-Cookie", cookie_header);
}

void httpd_clear_trusted_device_cookie(http_response_t *res) {
    if (!res) {
        return;
    }
    char cookie_header[128];
    snprintf(cookie_header, sizeof(cookie_header),
             "trusted_device=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax%s",
             cookie_secure_attribute());
    http_response_add_header(res, "Set-Cookie", cookie_header);
}

// Returns true when the request path is reachable before setup has been
// completed on a fresh install. Allowed: the setup API itself, the health
// endpoint, and non-API paths (static UI assets so the wizard can load).
// Everything else - APIs, the go2rtc proxy, HLS, /logout - is gated.
static bool setup_gate_path_allowed(const char *path) {
    if (!path) return false;
    if (strncmp(path, "/api/setup/", 11) == 0) return true;
    if (strcmp(path, "/api/health") == 0 || strcmp(path, "/api/healthz") == 0 ||
        strcmp(path, "/api/health/hls") == 0) return true;
    if (strncmp(path, "/api", 4) == 0) return false;
    if (strncmp(path, "/go2rtc", 7) == 0 &&
        (path[7] == '\0' || path[7] == '/')) return false;
    if (strncmp(path, "/hls", 4) == 0 &&
        (path[4] == '\0' || path[4] == '/')) return false;
    if (strncmp(path, "/logout", 7) == 0 &&
        (path[7] == '\0' || path[7] == '/')) return false;
    /* Non-API paths (static UI assets, etc.) stay reachable so the setup
     * wizard can load. */
    return true;
}

// True when a fresh install has not finished setup and the request must be
// refused. Configured-password and pre-existing installs are unaffected:
// once any user exists, or once setup is marked complete, the gate is off.
// Installs with web auth disabled keep the pre-existing (unauthenticated)
// behavior. Calls to a broken database fail closed (gate stays on).
bool httpd_setup_gate_blocks(const http_request_t *req) {
    if (!req) return false;
    if (!g_config.web_auth_enabled) return false;
    /* Demo mode is an explicit operator opt-in to anonymous browsing; it
     * keeps its existing behavior (the evaluator denies what demo viewers
     * cannot see). Consistent with request_allowed_during_required_password_change. */
    if (g_config.demo_mode) return false;
    if (db_is_setup_complete()) return false;
    if (db_auth_users_exist() == 1) return false;
    return !setup_gate_path_allowed(req->path);
}

static bool request_allowed_during_required_password_change(
    const http_request_t *req, const user_t *user) {
    if (!req || !user || !user->must_change_password || g_config.demo_mode) {
        return true;
    }

    if (req->method == HTTP_METHOD_GET &&
        strcmp(req->path, "/api/auth/verify") == 0) {
        return true;
    }

    char password_path[128];
    int written = snprintf(password_path, sizeof(password_path),
                           "/api/auth/users/%lld/password",
                           (long long)user->id);
    return written > 0 && (size_t)written < sizeof(password_path) &&
           req->method == HTTP_METHOD_PUT &&
           strcmp(req->path, password_path) == 0;
}

static int get_authenticated_user(const http_request_t *req, user_t *user,
                                  bool allow_scoped_token) {
    if (!req || !user) return 0;
    if (httpd_setup_gate_blocks(req)) return 0;

    char effective_client_ip[64] = {0};
    if (httpd_get_effective_client_ip(req, effective_client_ip, sizeof(effective_client_ip)) != 0) {
        safe_strcpy(effective_client_ip, req->client_ip, sizeof(effective_client_ip), 0);
    }

    // If authentication is disabled, return a dummy admin user
    if (!g_config.web_auth_enabled) {
        memset(user, 0, sizeof(user_t));
        safe_strcpy(user->username, "admin", sizeof(user->username), 0);
        safe_strcpy(user->authentication_method, "auth_disabled",
                    sizeof(user->authentication_method), 0);
        user->role = USER_ROLE_ADMIN;
        user->is_active = true;
        return 1;
    }

    // First, check for session token in cookie
    char session_token[64] = {0};
    if (httpd_get_session_token(req, session_token, sizeof(session_token)) == 0) {
        int64_t user_id;
        int rc = db_auth_validate_session(session_token, &user_id);
        if (rc == 0) {
            rc = db_auth_get_user_by_id(user_id, user);
            if (rc == 0 && db_auth_ip_allowed_for_user(user, effective_client_ip)) {
                rc = db_auth_validate_session_with_context(session_token, &user_id,
                                                           effective_client_ip, req->user_agent);
                if (rc == 0) {
                    safe_strcpy(user->authentication_method, "session",
                                sizeof(user->authentication_method), 0);
                    if (request_allowed_during_required_password_change(req, user)) {
                        return 1;
                    }
                    log_warn("Session access restricted pending password change for user '%s'",
                             user->username);
                }
            } else if (rc == 0) {
                log_warn("Session auth blocked by allowed_login_cidrs for user '%s' from IP %s",
                         user->username, effective_client_ip[0] != '\0' ? effective_client_ip : "(unknown)");
            }
        }
    }

    // Fall back to HTTP Basic Auth
    char username[64] = {0};
    char password[64] = {0};
    if (httpd_get_basic_auth_credentials(req, username, sizeof(username),
                                          password, sizeof(password)) == 0) {
        if (username[0] != '\0' && password[0] != '\0') {
            int64_t user_id;
            int rc = db_auth_authenticate(username, password, &user_id);
            if (rc == 0) {
                rc = db_auth_get_user_by_id(user_id, user);
                if (rc == 0 && db_auth_ip_allowed_for_user(user, effective_client_ip)) {
                    safe_strcpy(user->authentication_method, "basic",
                                sizeof(user->authentication_method), 0);
                    if (request_allowed_during_required_password_change(req, user)) {
                        return 1;
                    }
                    log_warn("Basic auth access restricted pending password change for user '%s'",
                             user->username);
                } else if (rc == 0) {
                    log_warn("Basic auth blocked by allowed_login_cidrs for user '%s' from IP %s",
                             user->username, effective_client_ip[0] != '\0' ? effective_client_ip : "(unknown)");
                }
            }

            // Config-based authentication fallback removed - all auth is now database-based
        }
    }

    // API keys and scoped tokens are deliberately exempt from the pending
    // password-change gate: they are separate credentials with their own
    // lifecycle, and a bootstrap admin flagged by db_auth_init() would
    // otherwise take every token-authenticated integration down with it. An
    // attacker who guesses the default password holds no key, and the gate
    // blocks the endpoints that would disclose one.
    char api_key[128] = {0};
    if (httpd_get_api_key(req, api_key, sizeof(api_key)) == 0) {
        int rc = db_auth_get_user_by_api_key(api_key, user);
        if (rc == 0 && user->is_active && db_auth_ip_allowed_for_user(user, effective_client_ip)) {
            safe_strcpy(user->authentication_method, "legacy_api_key",
                        sizeof(user->authentication_method), 0);
            return 1;
        }
        if (rc == 0 && user->is_active) {
            log_warn("API key auth blocked by allowed_login_cidrs for user '%s' from IP %s",
                     user->username, effective_client_ip[0] != '\0' ? effective_client_ip : "(unknown)");
        }
        if (rc != 0 && allow_scoped_token) {
            int64_t user_id = 0;
            char token_uuid[CAMERA_UUID_STRING_SIZE] = {0};
            bool usage_audit_due = false;
            db_api_token_result_t token_result = db_api_token_authenticate(
                api_key, &user_id, token_uuid, &usage_audit_due);
            if (token_result == DB_API_TOKEN_OK &&
                db_auth_get_user_by_id(user_id, user) == 0 &&
                user->is_active &&
                db_auth_ip_allowed_for_user(user, effective_client_ip)) {
                user->authenticated_via_scoped_token = true;
                safe_strcpy(user->authentication_method, "scoped_token",
                            sizeof(user->authentication_method), 0);
                safe_strcpy(user->api_token_uuid, token_uuid,
                            sizeof(user->api_token_uuid), 0);
                if (usage_audit_due) {
                    cJSON *details = cJSON_CreateObject();
                    if (details) {
                        cJSON_AddStringToObject(details, "event_type",
                                                "api_token.use");
                        cJSON_AddStringToObject(details, "reason", "active");
                    }
                    audit_log_append(req, user, "api_token.use", "api_token",
                                     token_uuid, "success", details);
                    cJSON_Delete(details);
                }
                return 1;
            }
            if (strncmp(api_key, "lnvr_", 5) == 0) {
                user_t denied_user = {0};
                user_t *principal = NULL;
                if (user_id > 0 &&
                    db_auth_get_user_by_id(user_id, &denied_user) == 0) {
                    safe_strcpy(denied_user.authentication_method,
                                "scoped_token",
                                sizeof(denied_user.authentication_method), 0);
                    denied_user.authenticated_via_scoped_token = true;
                    safe_strcpy(denied_user.api_token_uuid, token_uuid,
                                sizeof(denied_user.api_token_uuid), 0);
                    principal = &denied_user;
                }
                const char *reason = token_result == DB_API_TOKEN_EXPIRED
                    ? "expired" : token_result == DB_API_TOKEN_REVOKED
                    ? "revoked" : token_result == DB_API_TOKEN_INACTIVE_OWNER
                    ? "inactive_owner" : token_result == DB_API_TOKEN_ERROR
                    ? "error" : "unknown";
                cJSON *details = cJSON_CreateObject();
                if (details) {
                    cJSON_AddStringToObject(details, "event_type",
                                            "api_token.use");
                    cJSON_AddStringToObject(details, "reason", reason);
                }
                audit_log_append(req, principal, "api_token.use", "api_token",
                                 token_uuid[0] ? token_uuid : NULL, "denied",
                                 details);
                cJSON_Delete(details);
            }
        }
    }

    return 0;
}

int httpd_get_authenticated_user(const http_request_t *req, user_t *user) {
    return get_authenticated_user(req, user, false);
}

int httpd_check_admin_privileges(const http_request_t *req, http_response_t *res) {
    if (httpd_setup_gate_blocks(req)) {
        http_response_set_json_error(res, 403, "Setup required");
        return 0;
    }

    // If authentication is disabled, grant admin access to all requests
    if (!g_config.web_auth_enabled) {
        return 1;
    }

    user_t user;
    if (httpd_get_authenticated_user(req, &user)) {
        if (user.role == USER_ROLE_ADMIN) {
            return 1;
        }
        log_warn("Access denied: User '%s' (role: %s) attempted admin action",
                 user.username, db_auth_get_role_name(user.role));
        http_response_set_json_error(res, 403, "Forbidden: Admin privileges required");
        return 0;
    }
    log_warn("Access denied: Unauthenticated request attempted admin action");
    http_response_set_json_error(res, 401, "Unauthorized: Authentication required");
    return 0;
}

int httpd_is_demo_mode(void) {
    return g_config.demo_mode ? 1 : 0;
}

static int check_viewer_access(const http_request_t *req, user_t *user,
                               bool allow_scoped_token) {
    if (!user) return 0;
    if (httpd_setup_gate_blocks(req)) return 0;

    // First, try to get an authenticated user
    if (get_authenticated_user(req, user, allow_scoped_token)) {
        // User is authenticated - they have at least viewer access
        return 1;
    }

    // Authentication being disabled is already handled inside
    // get_authenticated_user(), which returns a dummy admin, so there is no
    // unauthenticated fall-through for that case to handle here.

    // If demo mode is enabled, grant viewer access to unauthenticated users
    if (g_config.demo_mode) {
        // Create a demo viewer pseudo-user
        memset(user, 0, sizeof(user_t));
        safe_strcpy(user->username, "demo", sizeof(user->username), 0);
        safe_strcpy(user->authentication_method, "demo",
                    sizeof(user->authentication_method), 0);
        user->role = USER_ROLE_VIEWER;
        user->is_active = true;
        log_debug("Demo mode: granting viewer access to unauthenticated user");
        return 1;
    }

    // Not authenticated and not in demo mode
    return 0;
}


int httpd_check_viewer_access(const http_request_t *req, user_t *user) {
    return check_viewer_access(req, user, false);
}

int httpd_check_action_access(const http_request_t *req, user_t *user) {
    return check_viewer_access(req, user, true);
}

int httpd_authorize_action(const http_request_t *req, http_response_t *res,
                           authorization_action_t action,
                           const fleet_camera_t *camera, user_t *user,
                           authorization_evaluation_t *evaluation) {
    if (!req || !res || !user || !evaluation) return 0;
    memset(user, 0, sizeof(*user));
    memset(evaluation, 0, sizeof(*evaluation));
    if (httpd_setup_gate_blocks(req)) {
        http_response_set_json_error(res, 403, "Setup required");
        return 0;
    }
    if (!httpd_check_action_access(req, user)) {
        audit_log_authorization(req, NULL, action, camera, NULL, "denied");
        http_response_set_json_error(res, 401, "Unauthorized");
        return 0;
    }
    if (authorization_evaluate(user, action, camera, evaluation) != 0) {
        audit_log_authorization(req, user, action, camera, NULL, "error");
        log_error("Authorization evaluation failed for user '%s' and action %d",
                  user->username, (int)action);
        http_response_set_json_error(res, 500,
                                     "Authorization policy evaluation failed");
        return 0;
    }
    if (evaluation->decision != AUTHZ_DECISION_ALLOW) {
        audit_log_authorization(req, user, action, camera, evaluation, "denied");
        log_warn("Access denied: User '%s' action %d: %s", user->username,
                 (int)action, evaluation->explanation);
        http_response_set_json_error(res, 403, "Forbidden");
        return 0;
    }
    audit_log_authorization(req, user, action, camera, evaluation, "allowed");
    return 1;
}

int httpd_authorize_global_action(const http_request_t *req,
                                  http_response_t *res,
                                  authorization_action_t action) {
    user_t user;
    authorization_evaluation_t evaluation;
    return httpd_authorize_action(req, res, action, NULL, &user, &evaluation);
}

int httpd_evaluate_stream_action(const user_t *user,
                                 authorization_action_t action,
                                 const char *stream_name,
                                 authorization_evaluation_t *evaluation) {
    if (!user || !stream_name || !evaluation) return -1;
    fleet_camera_t camera;
    memset(&camera, 0, sizeof(camera));
    int result = db_fleet_camera_find_by_name_readonly(stream_name, &camera);
    if (result != 0) return result;
    return authorization_evaluate(user, action, &camera, evaluation);
}

int httpd_authorize_stream_action(const http_request_t *req,
                                  http_response_t *res,
                                  authorization_action_t action,
                                  const char *stream_name) {
    user_t user;
    fleet_camera_t camera;
    authorization_evaluation_t evaluation;
    return httpd_authorize_stream_action_with_context(
        req, res, action, stream_name, &user, &camera, &evaluation);
}

int httpd_request_auth_fingerprint(const http_request_t *req,
                                   char fingerprint[65]) {
    if (!req || !fingerprint) return -1;
    char material[1152] = {0};
    char session_token[64] = {0};
    const char *authorization = http_request_get_header(req, "Authorization");
    const char *api_key = http_request_get_header(req, "X-API-Key");

    if (httpd_get_session_token(req, session_token,
                                sizeof(session_token)) == 0) {
        snprintf(material, sizeof(material), "session:%s", session_token);
    } else if (authorization && strncasecmp(authorization, "Basic ", 6) == 0) {
        snprintf(material, sizeof(material), "basic:%s", authorization + 6);
    } else if (api_key && api_key[0] != '\0') {
        snprintf(material, sizeof(material), "api:%s", api_key);
    } else if (authorization && strncasecmp(authorization, "Bearer ", 7) == 0) {
        snprintf(material, sizeof(material), "bearer:%s", authorization + 7);
    } else if (!g_config.web_auth_enabled) {
        snprintf(material, sizeof(material), "auth-disabled:%s", req->client_ip);
    } else if (g_config.demo_mode) {
        snprintf(material, sizeof(material), "demo:%s", req->client_ip);
    } else {
        return -1;
    }

    unsigned char digest[32];
    if (mbedtls_sha256((const unsigned char *)material, strlen(material),
                       digest, 0) != 0) {
        memset(material, 0, sizeof(material));
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(digest); i++) {
        fingerprint[i * 2] = hex[digest[i] >> 4];
        fingerprint[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    fingerprint[64] = '\0';
    memset(digest, 0, sizeof(digest));
    memset(material, 0, sizeof(material));
    return 0;
}

/*
 * Cache TTL bound for a media authorization with the given earliest
 * effective grant expiry (Unix seconds; 0 when no effective grant expires).
 * Returns MEDIA_AUTH_CACHE_TTL_SECONDS normally, a shorter value (but at
 * least 1 second) when an effective grant expires within that window, or 0
 * when the earliest expiry is already in the past (do not cache).
 */
time_t httpd_media_auth_cache_ttl(time_t now, int64_t earliest_expiry) {
    if (earliest_expiry > 0) {
        int64_t remaining = earliest_expiry - (int64_t)now;
        if (remaining <= 0) return 0;
        if (remaining < MEDIA_AUTH_CACHE_TTL_SECONDS) {
            return (time_t)remaining;
        }
    }
    return MEDIA_AUTH_CACHE_TTL_SECONDS;
}

/* Fold the earliest effective grant expiry into the cache fingerprint so a
 * cached decision can never outlive the grant that authorizes it. */
static int media_auth_fingerprint_with_expiry(const char *base_fingerprint,
                                              int64_t earliest_expiry,
                                              char out[65]) {
    char material[96];
    if (earliest_expiry > 0) {
        snprintf(material, sizeof(material), "%s|exp:%lld",
                 base_fingerprint, (long long)earliest_expiry);
    } else {
        snprintf(material, sizeof(material), "%s|exp:inf", base_fingerprint);
    }
    unsigned char digest[32];
    if (mbedtls_sha256((const unsigned char *)material, strlen(material),
                       digest, 0) != 0) {
        return -1;
    }
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(digest); i++) {
        out[i * 2] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 0x0f];
    }
    out[64] = '\0';
    memset(digest, 0, sizeof(digest));
    memset(material, 0, sizeof(material));
    return 0;
}

/* Earliest effective grant expiry for this request, or 0 when none applies.
 * Returns false when the requester cannot be resolved or evaluation fails, in
 * which case the caller must fall back to the uncached path. */
static bool media_auth_earliest_expiry(const http_request_t *req,
                                       authorization_action_t action,
                                       int64_t *earliest) {
    user_t user;
    if (!check_viewer_access(req, &user, true)) return false;
    return authorization_earliest_grant_expiry(&user, action, earliest) == 0;
}

int httpd_authorize_media_stream_action(const http_request_t *req,
                                        http_response_t *res,
                                        authorization_action_t action,
                                        const char *stream_name) {
    if (!req || !res || !stream_name || stream_name[0] == '\0') return 0;
    char base_fingerprint[65];
    time_t now = time(NULL);
    if (httpd_request_auth_fingerprint(req, base_fingerprint) == 0) {
        int64_t earliest = 0;
        char fingerprint[65];
        if (media_auth_earliest_expiry(req, action, &earliest) &&
            media_auth_fingerprint_with_expiry(base_fingerprint, earliest,
                                               fingerprint) == 0) {
            pthread_mutex_lock(&g_media_auth_cache_mutex);
            for (int i = 0; i < MEDIA_AUTH_CACHE_CAPACITY; i++) {
                media_auth_cache_entry_t *entry = &g_media_auth_cache[i];
                if (entry->occupied && entry->authorized_until > now &&
                    entry->action == action &&
                    strcmp(entry->fingerprint, fingerprint) == 0 &&
                    strcmp(entry->stream_name, stream_name) == 0 &&
                    (entry->grant_expires_at == 0 ||
                     entry->grant_expires_at > (int64_t)now)) {
                    entry->last_used = now;
                    pthread_mutex_unlock(&g_media_auth_cache_mutex);
                    return 1;
                }
            }
            pthread_mutex_unlock(&g_media_auth_cache_mutex);
        }
    }

    // Misses use the normal fail-closed path. This produces the durable allow,
    // deny, or error decision that covers the next short media cache window.
    if (!httpd_authorize_stream_action(req, res, action, stream_name)) return 0;
    char base[65];
    if (httpd_request_auth_fingerprint(req, base) != 0) return 1;
    int64_t earliest = 0;
    if (!media_auth_earliest_expiry(req, action, &earliest)) return 1;
    char fingerprint[65];
    if (media_auth_fingerprint_with_expiry(base, earliest, fingerprint) != 0) {
        return 1;
    }
    time_t ttl = httpd_media_auth_cache_ttl(now, earliest);
    if (ttl <= 0) return 1; /* a grant expires right now; do not cache */

    pthread_mutex_lock(&g_media_auth_cache_mutex);
    int selected = 0;
    time_t oldest = g_media_auth_cache[0].last_used;
    for (int i = 0; i < MEDIA_AUTH_CACHE_CAPACITY; i++) {
        media_auth_cache_entry_t *entry = &g_media_auth_cache[i];
        if (!entry->occupied || entry->authorized_until <= now) {
            selected = i;
            break;
        }
        if (i == 0 || entry->last_used < oldest) {
            selected = i;
            oldest = entry->last_used;
        }
    }
    media_auth_cache_entry_t *entry = &g_media_auth_cache[selected];
    memset(entry, 0, sizeof(*entry));
    entry->occupied = true;
    safe_strcpy(entry->fingerprint, fingerprint,
                sizeof(entry->fingerprint), 0);
    safe_strcpy(entry->stream_name, stream_name,
                sizeof(entry->stream_name), 0);
    entry->action = action;
    entry->authorized_until = now + ttl;
    entry->last_used = now;
    entry->grant_expires_at = earliest;
    pthread_mutex_unlock(&g_media_auth_cache_mutex);
    return 1;
}

int httpd_authorize_stream_action_with_context(
    const http_request_t *req, http_response_t *res,
    authorization_action_t action, const char *stream_name, user_t *user,
    fleet_camera_t *camera, authorization_evaluation_t *evaluation) {
    if (!req || !res || !stream_name || !user || !camera || !evaluation) {
        return 0;
    }
    memset(user, 0, sizeof(*user));
    memset(camera, 0, sizeof(*camera));
    memset(evaluation, 0, sizeof(*evaluation));
    if (!httpd_check_action_access(req, user)) {
        audit_log_authorization(req, NULL, action, NULL, NULL, "denied");
        http_response_set_json_error(res, 401, "Unauthorized");
        return 0;
    }
    int result = db_fleet_camera_find_by_name_readonly(stream_name, camera);
    if (result > 0) {
        const authorization_action_metadata_t *metadata =
            authorization_action_metadata(action);
        cJSON *details = cJSON_CreateObject();
        if (details) {
            cJSON_AddStringToObject(details, "event_type",
                                    "authorization.resource_not_found");
            cJSON_AddStringToObject(details, "stream_name", stream_name);
        }
        audit_log_append(req, user, metadata ? metadata->key : "unknown",
                         "camera", NULL, "failure", details);
        cJSON_Delete(details);
        http_response_set_json_error(res, 404, "Camera not found");
        return 0;
    }
    if (result < 0 ||
        authorization_evaluate(user, action, camera, evaluation) != 0) {
        audit_log_authorization(req, user, action, camera,
                                result < 0 ? NULL : evaluation, "error");
        log_error("Failed to evaluate authorization for stream '%s'",
                  stream_name);
        http_response_set_json_error(
            res, 500, "Authorization policy evaluation failed");
        return 0;
    }
    if (evaluation->decision != AUTHZ_DECISION_ALLOW) {
        audit_log_authorization(req, user, action, camera, evaluation,
                                "denied");
        log_warn("Access denied: User '%s' action %d on stream '%s': %s",
                 user->username, (int)action, stream_name,
                 evaluation->explanation);
        http_response_set_json_error(res, 403, "Forbidden");
        return 0;
    }
    audit_log_authorization(req, user, action, camera, evaluation,
                            "allowed");
    return 1;
}

int httpd_evaluate_camera_identity_action(const user_t *user,
    authorization_action_t action, const char *camera_uuid,
    const char *legacy_stream_name, authorization_evaluation_t *evaluation) {
    if (!user || !evaluation) return -1;
    memset(evaluation, 0, sizeof(*evaluation));
    fleet_camera_t camera = {0};
    int result = camera_uuid && camera_uuid[0]
        ? db_fleet_camera_find_by_uuid_readonly(camera_uuid, &camera)
        : db_fleet_camera_find_by_name_readonly(legacy_stream_name, &camera);
    if (result != 0) return result;
    return authorization_evaluate(user, action, &camera, evaluation);
}

int httpd_authorize_camera_identity_action_with_context(
    const http_request_t *req, http_response_t *res,
    authorization_action_t action, const char *camera_uuid,
    const char *legacy_stream_name, user_t *user, fleet_camera_t *camera,
    authorization_evaluation_t *evaluation) {
    if (!camera_uuid || !camera_uuid[0]) {
        return httpd_authorize_stream_action_with_context(
            req, res, action, legacy_stream_name, user, camera, evaluation);
    }
    if (!req || !res || !user || !camera || !evaluation) return 0;
    memset(user, 0, sizeof(*user));
    memset(camera, 0, sizeof(*camera));
    memset(evaluation, 0, sizeof(*evaluation));
    /* Preserve UUID route's resource-not-found ordering, but retain the UUID
     * lookup result for authorization rather than looking the name up again. */
    int result = db_fleet_camera_find_by_uuid_readonly(camera_uuid, camera);
    if (result > 0) {
        http_response_set_json_error(res, 404, "Camera not found");
        return 0;
    }
    if (!httpd_check_action_access(req, user)) {
        audit_log_authorization(req, NULL, action, NULL, NULL, "denied");
        http_response_set_json_error(res, 401, "Unauthorized");
        return 0;
    }
    if (result < 0 || authorization_evaluate(user, action, camera, evaluation) != 0) {
        audit_log_authorization(req, user, action, camera, result < 0 ? NULL : evaluation, "error");
        http_response_set_json_error(res, 500, "Authorization policy evaluation failed");
        return 0;
    }
    if (evaluation->decision != AUTHZ_DECISION_ALLOW) {
        audit_log_authorization(req, user, action, camera, evaluation, "denied");
        http_response_set_json_error(res, 403, "Forbidden");
        return 0;
    }
    audit_log_authorization(req, user, action, camera, evaluation, "allowed");
    return 1;
}

void httpd_sanitize_attachment_filename(const char *input, char *output,
                                        size_t output_size) {
    if (!output || output_size == 0) return;
    output[0] = '\0';
    if (!input) return;
    const char *basename = input;
    for (const char *cursor = input; *cursor; cursor++) {
        if (*cursor == '/' || *cursor == '\\') basename = cursor + 1;
    }
    size_t written = 0;
    for (const unsigned char *cursor = (const unsigned char *)basename;
         *cursor && written + 1 < output_size; cursor++) {
        unsigned char character = *cursor;
        output[written++] = (isalnum(character) || character == '.' ||
                             character == '-' || character == '_')
            ? (char)character : '_';
    }
    output[written] = '\0';
}
