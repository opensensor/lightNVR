/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef API_HANDLERS_EXCLUSION_ZONES_H
#define API_HANDLERS_EXCLUSION_ZONES_H

#include "web/request_response.h"

/**
 * Handler for GET /api/streams/:stream_name/exclusion-zones
 * Lists exclusion zones for a stream.
 */
void handle_get_exclusion_zones(const http_request_t *req, http_response_t *res);

/**
 * Handler for POST /api/streams/:stream_name/exclusion-zones
 * Creates or updates (by name) an exclusion zone.
 */
void handle_post_exclusion_zones(const http_request_t *req, http_response_t *res);

/**
 * Handler for PUT /api/streams/:stream_name/exclusion-zones/:id
 * Replaces an exclusion zone by id.
 */
void handle_put_exclusion_zone(const http_request_t *req, http_response_t *res);

/**
 * Handler for DELETE /api/streams/:stream_name/exclusion-zones/:id
 * Deletes an exclusion zone by id.
 */
void handle_delete_exclusion_zone(const http_request_t *req, http_response_t *res);

#endif /* API_HANDLERS_EXCLUSION_ZONES_H */
