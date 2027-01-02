/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef API_HANDLERS_SETUP_H
#define API_HANDLERS_SETUP_H

#include "web/http_server.h"
#include "web/request_response.h"

/**
 * @brief GET /api/setup/status
 *
 * Returns the current setup wizard state.  No authentication required so that
 * the frontend can always determine whether to show the wizard.
 *
 * Response:
 * {
 *   "complete": bool,
 *   "setup_completed_at": int | null   // epoch seconds, 0 when not complete
 * }
 */
void handle_get_setup_status(const http_request_t *req, http_response_t *res);

/**
 * @brief POST /api/setup/complete (canonical), also reachable at POST /api/setup/status
 *
 * Fresh install (one-time setup token issued at bootstrap): requires
 *   { "token": "<64 hex chars>", "password": "<operator password>" }
 * Creates the admin account, marks setup complete, burns the token and
 * writes an audit entry. Wrong tokens are rejected with 403.
 *
 * Legacy (existing installs / configured-password installs):
 *   { "complete": true } (default) marks setup done; { "complete": false }
 *   resets the wizard. Unauthenticated callers are only permitted while the
 *   wizard has never been completed.
 *
 * Response: { "success": true }
 */
void handle_post_setup_complete(const http_request_t *req, http_response_t *res);

#endif /* API_HANDLERS_SETUP_H */

