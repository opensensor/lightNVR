/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_API_HANDLERS_LPR_WATCHLISTS_H
#define LIGHTNVR_API_HANDLERS_LPR_WATCHLISTS_H

#include "web/request_response.h"

/* Protected LPR watchlists (allow/deny). v1 is alert-only: matching reads
 * emit io.lightnvr.recognition.plate_watchlist_match.v1 and nothing is
 * blocked. All endpoints require the same lpr.read authorization as the
 * protected search (fleet-global; no camera scope). */

void handle_get_lpr_watchlists(const http_request_t *req, http_response_t *res);
void handle_post_lpr_watchlists(const http_request_t *req, http_response_t *res);
void handle_delete_lpr_watchlist(const http_request_t *req, http_response_t *res);
void handle_post_lpr_watchlist_entry(const http_request_t *req, http_response_t *res);
void handle_delete_lpr_watchlist_entry(const http_request_t *req, http_response_t *res);

#endif
