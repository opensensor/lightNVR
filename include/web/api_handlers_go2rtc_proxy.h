/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_go2rtc_proxy.h
 * @brief Reverse proxy handler for forwarding requests to go2rtc
 *
 * This handler proxies allowed /go2rtc/ endpoints to the local go2rtc instance
 * on localhost:{go2rtc_api_port}. This allows HTTP media signaling and HLS streaming to work off-network
 * by routing through lightNVR's port instead of requiring direct access to go2rtc's port.
 */

#ifndef API_HANDLERS_GO2RTC_PROXY_H
#define API_HANDLERS_GO2RTC_PROXY_H

#include "web/request_response.h"
#include "database/db_auth.h"

/**
 * @brief Proxy handler for allowed /go2rtc/ endpoints
 *
 * Forwards the request to go2rtc running on localhost, translating the public path
 * and forwarding a validated, canonical query plus the method and body. The response from go2rtc is
 * forwarded back to the client.
 *
 * @param req HTTP request
 * @param res HTTP response
 */
void handle_go2rtc_proxy(const http_request_t *req, http_response_t *res);

bool go2rtc_proxy_create_media_lease(const http_request_t *req,
                                    http_response_t *res, char token[37]);
bool go2rtc_direct_playback_allowed(const user_t *principal);
void handle_go2rtc_direct_playback_lease(const http_request_t *req, http_response_t *res);
void handle_go2rtc_direct_playback_streams(const http_request_t *req, http_response_t *res);
void handle_internal_media_lease(const http_request_t *req, http_response_t *res);

/* Exact canonical endpoint allow-list, shared by both proxy paths. */
bool go2rtc_proxy_path_matches(const char *path);

/* Strict, shared playback query parsing and canonical upstream URL building. */
bool go2rtc_proxy_parse_source(const http_request_t *req, char *name, size_t capacity);
bool go2rtc_proxy_build_url(const http_request_t *req, char *url, size_t capacity);

/* Shared by the detached libuv proxy worker. HLS session follow-up requests
 * are bound to the credential/camera authorized at manifest creation. */
bool go2rtc_proxy_authorize_request(const http_request_t *req,
                                    http_response_t *res);
void go2rtc_proxy_capture_hls_sessions(const http_request_t *req,
                                       const void *manifest,
                                       size_t manifest_size);
void go2rtc_proxy_capture_hls_sessions_for(const char *stream_name,
                                           const char *auth_fingerprint,
                                           const void *manifest,
                                           size_t manifest_size);

#endif /* API_HANDLERS_GO2RTC_PROXY_H */
