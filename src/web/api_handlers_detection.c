/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _XOPEN_SOURCE
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>

#include "web/api_handlers.h"
#include "web/request_response.h"
#include "web/httpd_utils.h"
#define LOG_COMPONENT "DetectionAPI"
#include "core/logger.h"
#include "web/api_timing.h"
#include "core/config.h"
#include "video/detection.h"
#include "video/detection_result.h"
#include "video/stream_manager.h"
#include "video/go2rtc/go2rtc_integration.h"
#include "video/unified_detection_thread.h"
#include "database/database_manager.h"
#include "database/db_observation_classifications.h"
#include "web/api_handlers_observations.h"
#include "utils/uuid.h"

// Minimum/default window for live-view detection queries (seconds).
// The actual window is max(MIN_DETECTION_AGE, stream_detection_interval * 2) so
// that a stored detection is never aged out before the next one could be stored.
// Without this, a 5-second window paired with a 5-second detection interval creates
// a guaranteed gap where the API returns nothing (stale box disappears mid-motion).
#define MIN_DETECTION_AGE 30

/**
 * @brief Backend-agnostic handler for GET /api/detection/results/:stream
 */
void handle_get_detection_results(const http_request_t *req, http_response_t *res) {
    // Extract stream name from URL
    char stream_name[MAX_STREAM_NAME];
    if (http_request_extract_path_param(req, "/api/detection/results/", stream_name, sizeof(stream_name)) != 0) {
        log_error("Failed to extract stream name from URL");
        http_response_set_json_error(res, 400, "Invalid request path");
        return;
    }
    api_phase_timer_t phase = api_phase_begin(req, "detection camera authorization");
    user_t user;
    fleet_camera_t camera;
    authorization_evaluation_t evaluation;
    bool authorized = httpd_authorize_stream_action_with_context(
        req, res, AUTHZ_LIVE_VIEW, stream_name, &user, &camera, &evaluation);
    api_phase_end(&phase);
    if (!authorized) return;

    log_info("Handling GET /api/detection/results/%s request", stream_name);

    // Parse query parameters for time range
    time_t start_time = 0;
    time_t end_time = 0;
    bool has_start = false;
    bool has_end = false;

    // Extract and validate start time parameter
    char start_str[32] = {0};
    if (http_request_get_query_param(req, "start", start_str, sizeof(start_str)) > 0 && start_str[0]) {
        char *endptr = NULL;
        errno = 0;
        long long parsed_start = strtoll(start_str, &endptr, 10);
        if (endptr == start_str || *endptr != '\0' || errno == ERANGE || parsed_start <= 0) {
            http_response_set_json_error(res, 400, "Invalid 'start' query parameter");
            return;
        }
        start_time = (time_t)parsed_start;
        has_start = true;
        log_info("Using start_time filter: %lld (str='%s')", (long long)start_time, start_str);
    }

    // Extract and validate end time parameter
    char end_str[32] = {0};
    if (http_request_get_query_param(req, "end", end_str, sizeof(end_str)) > 0 && end_str[0]) {
        char *endptr = NULL;
        errno = 0;
        long long parsed_end = strtoll(end_str, &endptr, 10);
        if (endptr == end_str || *endptr != '\0' || errno == ERANGE || parsed_end <= 0) {
            http_response_set_json_error(res, 400, "Invalid 'end' query parameter");
            return;
        }
        end_time = (time_t)parsed_end;
        has_end = true;
        log_info("Using end_time filter: %lld (str='%s')", (long long)end_time, end_str);
    }

    if (has_start && has_end && start_time > end_time) {
        http_response_set_json_error(res, 400, "Invalid time range: 'start' must be <= 'end'");
        return;
    }

    // If no time range specified, compute a per-stream max_age so that a stored
    // detection is never aged out before the next one can arrive.  We use at
    // least MIN_DETECTION_AGE (30 s) or the stream's detection_interval * 2,
    // whichever is larger.
    uint64_t max_age = MIN_DETECTION_AGE;
    if (start_time > 0 || end_time > 0) {
        // Custom time range specified — bypass max_age entirely
        max_age = 0;
    } else {
        // For live detection queries (no time range), require stream to exist
        stream_handle_t stream = get_stream_by_name(stream_name);
        if (!stream) {
            log_error("Stream not found: %s", stream_name);
            http_response_set_json_error(res, 404, "Stream not found");
            return;
        }

        // Widen the window to cover at least two full detection intervals so
        // the bounding box stays visible between consecutive detection checks.
        stream_config_t stream_cfg;
        if (get_stream_config(stream, &stream_cfg) == 0 && stream_cfg.detection_interval > 0) {
            uint64_t interval_window = (uint64_t)stream_cfg.detection_interval * 2;
            if (interval_window > max_age) {
                max_age = interval_window;
            }
        }
    }
    
    // Playback spans multiple frames. Live polling and open-ended queries
    // keep their small, fixed response even when playback is unlimited.
    int limit = start_time > 0 && end_time > 0
        ? g_config.playback_detection_limit : MAX_DETECTIONS;
    detection_row_t *rows = NULL;
    phase = api_phase_begin(req, "detection result database snapshot");
    int count = get_camera_detection_rows_readonly(camera.camera_uuid, stream_name,
        &rows, limit, max_age, start_time, end_time);
    api_phase_end(&phase);
    
    if (count < 0) {
        log_error("Failed to get detections from database for stream: %s", stream_name);
        http_response_set_json_error(res, 500, "Failed to get detection results");
        return;
    }
    
    // Create JSON response
    cJSON *response = cJSON_CreateObject();
    if (!response) {
        free(rows);
        log_error("Failed to create response JSON object");
        http_response_set_json_error(res, 500, "Failed to create response JSON");
        return;
    }
    
    // Create detections array
    cJSON *detections_array = cJSON_CreateArray();
    if (!detections_array || !cJSON_AddItemToObject(response, "detections", detections_array)) {
        cJSON_Delete(detections_array);
        free(rows);
        log_error("Failed to create detections JSON array");
        cJSON_Delete(response);
        http_response_set_json_error(res, 500, "Failed to create detections JSON");
        return;
    }
    
    // Add timestamp
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm_buf;
    const struct tm *tm_info = localtime_r(&now, &tm_buf);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    cJSON_AddStringToObject(response, "timestamp", timestamp);

    // Resolve and add stream status so clients can display connectivity state
    // without requiring a separate /api/streams poll.
    {
        const char *status_str = "Unknown";
        stream_handle_t sh = get_stream_by_name(stream_name);
        if (sh) {
            stream_config_t scfg;
            memset(&scfg, 0, sizeof(scfg));
            if (get_stream_config(sh, &scfg) == 0) {
                stream_status_t ss = get_stream_status(sh);
                // Mirror resolve_effective_stream_status() from api_handlers_streams_get.c:
                // When go2rtc manages streams the state-manager stays STOPPED; consult UDT.
                if (ss == STREAM_STATUS_STOPPED && scfg.enabled
                        && go2rtc_integration_is_initialized()) {
                    stream_status_t udt = get_unified_detection_effective_status(stream_name);
                    ss = (udt != STREAM_STATUS_STOPPED) ? udt : STREAM_STATUS_RUNNING;
                }
                switch (ss) {
                    case STREAM_STATUS_STOPPED:      status_str = "Stopped";      break;
                    case STREAM_STATUS_STARTING:     status_str = "Starting";     break;
                    case STREAM_STATUS_RUNNING:      status_str = "Running";      break;
                    case STREAM_STATUS_STOPPING:     status_str = "Stopping";     break;
                    case STREAM_STATUS_ERROR:        status_str = "Error";        break;
                    case STREAM_STATUS_RECONNECTING: status_str = "Reconnecting"; break;
                    default:                         status_str = "Unknown";      break;
                }
            }
        }
        cJSON_AddStringToObject(response, "stream_status", status_str);
    }

    // INT_01 L15: link each detection to the observation captured by this
    // already-authorized camera (live.view above) in the same second +/-1 with
    // the same label, so the UI can show a classification without one request
    // per detection. Additive: unlinked detections carry no "observation".
    // Heap, not stack: each link embeds a full annotation (~0.6 KiB).
    observation_detection_link_t *links = NULL;
    observation_detection_ref_t *refs = NULL;
    if (count > 0 && lightnvr_uuid_is_valid(camera.camera_uuid)) {
        refs = calloc((size_t)count, sizeof(*refs));
        if (refs) links = calloc((size_t)count, sizeof(*links));
    }
    if (links) {
        for (int i = 0; i < count; i++) {
            refs[i].label = rows[i].detection.label;
            refs[i].timestamp = (int64_t)rows[i].timestamp;
        }
        phase = api_phase_begin(req, "detection observation link");
        if (db_observation_link_detections(camera.camera_uuid, refs, (size_t)count,
                                           links) != DB_OBS_OK) {
            log_warn("Observation links unavailable for stream %s", stream_name);
        }
        api_phase_end(&phase);
    }

    free(refs);

    // Add each detection to the array
    for (int i = 0; i < count; i++) {
        cJSON *detection = cJSON_CreateObject();
        const detection_t *box = &rows[i].detection;
        if (!detection ||
            !cJSON_AddStringToObject(detection, "label", box->label) ||
            !cJSON_AddNumberToObject(detection, "confidence", box->confidence) ||
            !cJSON_AddNumberToObject(detection, "x", box->x) ||
            !cJSON_AddNumberToObject(detection, "y", box->y) ||
            !cJSON_AddNumberToObject(detection, "width", box->width) ||
            !cJSON_AddNumberToObject(detection, "height", box->height) ||
            !cJSON_AddNumberToObject(detection, "timestamp", (double)rows[i].timestamp) ||
            !cJSON_AddNumberToObject(detection, "end_timestamp", (double)rows[i].end_timestamp) ||
            !cJSON_AddItemToArray(detections_array, detection)) {
            cJSON_Delete(detection);
            cJSON_Delete(response);
            free(links);
            free(rows);
            http_response_set_json_error(res, 500, "Failed to create detection JSON");
            return;
        }
        cJSON *observation = links ? observation_detection_link_to_json(&links[i]) : NULL;
        if (observation && !cJSON_AddItemToObject(detection, "observation", observation))
            cJSON_Delete(observation);
    }

    free(links);
    free(rows);

    // Convert to string
    char *json_str = cJSON_PrintUnformatted(response);
    if (!json_str) {
        log_error("Failed to convert response JSON to string");
        cJSON_Delete(response);
        http_response_set_json_error(res, 500, "Failed to convert response JSON to string");
        return;
    }

    // Send response
    http_response_set_json(res, 200, json_str);
    
    // Clean up
    free(json_str);
    cJSON_Delete(response);
    
    log_info("Successfully handled GET /api/detection/results/%s request, returned %d detections",
             stream_name, count);
}
