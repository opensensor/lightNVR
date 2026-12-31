/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * T-G4D: per-camera sight-health settings on the stream API (migration 0108).
 * Shared by the stream GET/POST/PUT handlers so every path applies the same
 * bounds. Off by default; sight_health_config is a JSON object with
 * per-stream overrides for the built-in defaults.
 *
 * JSON fields (stream GET/POST/PUT):
 *   sight_health_enabled  bool, default false
 *   sight_health_config   object|null. null clears stored overrides (defaults).
 *                         Omitted/partial objects are merged key-by-key with
 *                         the stored object (partial update = merge). Unknown
 *                         keys are rejected with 400.
 *
 * Known keys in sight_health_config (all optional):
 *   variance_min, mad_covered_max, moved_mad_min, moved_pixel_fraction,
 *   moved_pixel_delta, laplacian_ratio, laplacian_floor
 *       numbers, finite, >= 0. Consumed by the detection-side core
 *       (src/video/sight_health.c) to classify obstructed views.
 *   sample_interval_sec   integer 1..60, minimum time between detection samples.
 *   cooldown_sec          integer 0..86400 (0 disables the cooldown).
 *   confirm_count         integer 1..10 consecutive bad samples.
 *   ptz_suppress_sec      integer 5..120, quiet period after a PTZ command.
 *
 * Nothing here takes any action on its own; enabling is gated off in the
 * core sight-health sampler when sight_health_enabled is 0.
 */

#ifndef LIGHTNVR_STREAM_SIGHT_HEALTH_SETTINGS_H
#define LIGHTNVR_STREAM_SIGHT_HEALTH_SETTINGS_H

#include <stdbool.h>
#include <stddef.h>

#include <cjson/cJSON.h>
#include "core/config.h"

/* Add sight_health_enabled (bool) and sight_health_config (object or null)
 * to a stream JSON object. An empty stored config is emitted as null. */
void stream_sight_health_settings_to_json(cJSON *object, const stream_config_t *config);

/*
 * Validate and apply whichever of the two fields body carries. Nothing in
 * config changes unless every present field is valid. sight_health_config
 * object values are merged key-by-key onto the stored object; a JSON null
 * clears the stored overrides. Returns 0 on success (*changed reports
 * whether anything differs) or -1 with a client message in error.
 */
int stream_sight_health_settings_apply_json(const cJSON *body, stream_config_t *config,
                                            bool *changed, char *error, size_t error_size);

#endif
