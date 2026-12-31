/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file httpd_utils.h
 * @brief Backend-agnostic HTTP utility functions for API handlers
 *
 * These functions work with http_request_t/http_response_t and provide
 * application-level helpers (JSON parsing, auth, etc.) without depending
 * on any specific HTTP server backend.
 */

#ifndef HTTPD_UTILS_H
#define HTTPD_UTILS_H

#include <cjson/cJSON.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "web/request_response.h"
#include "database/db_auth.h"
#include "core/authorization.h"

/**
 * @brief Parse JSON body from an HTTP request
 * @param req HTTP request
 * @return cJSON* Parsed JSON object or NULL on error. Caller must free with cJSON_Delete.
 */
cJSON* httpd_parse_json_body(const http_request_t *req);

/**
 * @brief Extract HTTP Basic Auth credentials from request
 * @param req HTTP request
 * @param username Buffer to store username
 * @param username_size Size of username buffer
 * @param password Buffer to store password
 * @param password_size Size of password buffer
 * @return 0 if credentials found, -1 if not
 */
int httpd_get_basic_auth_credentials(const http_request_t *req,
                                      char *username, size_t username_size,
                                      char *password, size_t password_size);

/**
 * @brief Extract an API key from request headers
 *
 * Supports either X-API-Key or Authorization: Bearer <token>.
 *
 * @return 0 if an API key was found, -1 otherwise
 */
int httpd_get_api_key(const http_request_t *req, char *api_key, size_t api_key_size);

/**
 * @brief Resolve the effective client IP for the request.
 *
 * Returns the direct peer IP unless that peer is in trusted_proxy_cidrs, in
 * which case X-Forwarded-For / X-Real-IP may be honored.
 *
 * @return 0 on success, -1 on error
 */
int httpd_get_effective_client_ip(const http_request_t *req, char *client_ip, size_t client_ip_size);

/**
 * @brief Whether the direct peer is inside trusted_proxy_cidrs.
 *
 * Request metadata that a client can set freely (forwarded addresses, an
 * inbound correlation ID) may only be believed when it came from a proxy the
 * operator declared. Defaults to false when no proxies are configured.
 */
bool httpd_peer_is_trusted_proxy(const http_request_t *req);

/**
 * @brief Get the authenticated user from the HTTP request
 *
 * Checks session cookie first, then falls back to HTTP Basic Auth.
 *
 * @param req HTTP request
 * @param user Pointer to store the user information
 * @return 1 if user is authenticated, 0 otherwise
 */
int httpd_get_authenticated_user(const http_request_t *req, user_t *user);

/**
 * @brief Check if the authenticated user has admin privileges
 *
 * If not authenticated or not admin, sets an appropriate error response.
 *
 * @param req HTTP request
 * @param res HTTP response (error will be set if not admin)
 * @return 1 if user is admin, 0 otherwise (error response already set)
 */
int httpd_check_admin_privileges(const http_request_t *req, http_response_t *res);

/**
 * @brief Extract session token from Cookie header
 * @param req HTTP request
 * @param token Buffer to store the session token
 * @param token_size Size of token buffer
 * @return 0 if session token found, -1 if not
 */
int httpd_get_session_token(const http_request_t *req, char *token, size_t token_size);

/**
 * @brief Extract a named cookie value from the Cookie header
 * @return 0 if found, -1 otherwise
 */
int httpd_get_cookie_value(const http_request_t *req, const char *cookie_name,
                           char *value, size_t value_size);

/**
 * @brief Resolve the configured absolute session cookie lifetime in seconds.
 */
int httpd_auth_absolute_timeout_seconds(void);

/**
 * @brief Resolve the configured trusted-device cookie lifetime in seconds.
 */
int httpd_trusted_device_lifetime_seconds(void);

/**
 * @brief Mark auth cookies Secure (set while the web server terminates TLS).
 */
void httpd_set_secure_cookies(bool secure);
bool httpd_secure_cookies(void);

/**
 * @brief Add or clear auth-related cookies on an HTTP response.
 */
void httpd_add_session_cookie(http_response_t *res, const char *token);
void httpd_clear_session_cookie(http_response_t *res);
void httpd_add_trusted_device_cookie(http_response_t *res, const char *token);
void httpd_clear_trusted_device_cookie(http_response_t *res);

/**
 * @brief Check if the request has viewer-level access
 *
 * In demo mode, unauthenticated users are granted viewer-level access.
 * Otherwise, requires authentication with any role.
 *
 * @param req HTTP request
 * @param user Pointer to store the user information (may be a demo user)
 * @return 1 if user has viewer access, 0 otherwise
 */
int httpd_check_viewer_access(const http_request_t *req, user_t *user);

/**
 * Authenticate for a handler that immediately applies centralized action
 * authorization. This additionally accepts scoped API tokens. Do not use it
 * in handlers that rely only on legacy role or allowed-tag checks.
 */
int httpd_check_action_access(const http_request_t *req, user_t *user);

/**
 * Authenticate and authorize a request through the centralized action policy.
 * A NULL camera is valid for global actions and all-fleet grants. Evaluation
 * errors fail closed with a 500 response; denials return 403.
 */
int httpd_authorize_action(const http_request_t *req, http_response_t *res,
                           authorization_action_t action,
                           const fleet_camera_t *camera, user_t *user,
                           authorization_evaluation_t *evaluation);

/* Authorize a system-wide action when the handler does not need principal
 * context after the decision. Camera-scoped actions passed here require an
 * all-fleet grant, which is appropriate for fleet-wide metadata mutations. */
int httpd_authorize_global_action(const http_request_t *req,
                                  http_response_t *res,
                                  authorization_action_t action);

/**
 * Resolve a stream to its immutable fleet camera and authorize a camera-scoped
 * action. Missing streams return 404, query failures return 500, and policy
 * denials return 403. This avoids trusting a client-supplied selector or UUID.
 */
int httpd_authorize_stream_action(const http_request_t *req,
                                  http_response_t *res,
                                  authorization_action_t action,
                                  const char *stream_name);

/**
 * Authorize a high-volume media request with a short-lived, bounded decision
 * cache. Allowed decisions are reused for at most 30 seconds and therefore do
 * not append one durable audit row per HLS segment. Denials and evaluation
 * errors always take the normal audited path.
 */
int httpd_authorize_media_stream_action(const http_request_t *req,
                                        http_response_t *res,
                                        authorization_action_t action,
                                        const char *stream_name);

/**
 * Cache TTL (seconds) for a media authorization whose earliest effective
 * grant expires at earliest_expiry (Unix seconds; 0 = no expiring grant).
 * Returns the number of seconds the cached decision may be reused, capped at
 * 30s and at one second less than the grant's remaining lifetime; 0 means do
 * not cache at all. Exposed for unit testing.
 */
time_t httpd_media_auth_cache_ttl(time_t now, int64_t earliest_expiry);

/** Hash the request's presented authentication material for in-process cache
 * binding. The raw credential is never retained or logged. */
int httpd_request_auth_fingerprint(const http_request_t *req,
                                   char fingerprint[65]);

/**
 * Resolve and authorize a camera-scoped action while returning the trusted
 * principal, immutable camera identity, and policy evaluation to the caller.
 * The output structures are cleared before use and are valid only when the
 * function returns 1.
 */
int httpd_authorize_stream_action_with_context(
    const http_request_t *req, http_response_t *res,
    authorization_action_t action, const char *stream_name, user_t *user,
    fleet_camera_t *camera, authorization_evaluation_t *evaluation);

/**
 * Authorize historical media using its immutable capture-time camera UUID.
 * legacy_stream_name is consulted only for pre-migration rows whose UUID is
 * unresolved. This prevents a camera rename from orphaning authorized media.
 */
/* Batch equivalent: 0 means evaluated, 1 missing identity, -1 DB/policy error.
 * A nonempty UUID never falls back to the supplied historical display name. */
int httpd_evaluate_camera_identity_action(const user_t *user,
    authorization_action_t action, const char *camera_uuid,
    const char *legacy_stream_name, authorization_evaluation_t *evaluation);

int httpd_authorize_camera_identity_action_with_context(
    const http_request_t *req, http_response_t *res,
    authorization_action_t action, const char *camera_uuid,
    const char *legacy_stream_name, user_t *user, fleet_camera_t *camera,
    authorization_evaluation_t *evaluation);

/**
 * Evaluate an already-authenticated user against a server-resolved stream.
 * Returns 0 with an allow/deny evaluation, 1 if the stream does not exist, and
 * -1 on a database or policy evaluation error. Useful for batch operations.
 */
int httpd_evaluate_stream_action(const user_t *user,
                                 authorization_action_t action,
                                 const char *stream_name,
                                 authorization_evaluation_t *evaluation);

/** Copy a basename into an HTTP attachment-safe ASCII filename. */
void httpd_sanitize_attachment_filename(const char *input, char *output,
                                        size_t output_size);

/**
 * @brief Check if demo mode is enabled
 * @return 1 if demo mode is enabled, 0 otherwise
 */
int httpd_is_demo_mode(void);

/**
 * @brief Setup-gate check for fresh installs.
 *
 * Returns true when the request must be refused before setup has completed:
 * a fresh install (web auth enabled, no users in the database) whose setup
 * has not been marked complete may only reach the setup API, the health API,
 * and non-API paths (static UI assets). Everything else is blocked so an
 * un-provisioned instance cannot be used or probed.
 *
 * Configured-password installs and installs with existing users (or with
 * auth disabled) return false, preserving existing behavior. Demo mode is
 * also exempt, matching the existing demo-mode exemption elsewhere in the
 * auth stack (demo viewers get unauthenticated viewer access by operator
 * choice).
 *
 * @param req HTTP request to test
 * @return true if the request must be refused with 403
 */
bool httpd_setup_gate_blocks(const http_request_t *req);

#endif /* HTTPD_UTILS_H */
