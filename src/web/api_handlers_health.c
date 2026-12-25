/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_health.c
 * @brief Health check API handlers for the web server
 */

// Note: _GNU_SOURCE not needed - we use portable polling instead of pthread_timedjoin_np
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdatomic.h>
#include <curl/curl.h>
#include "core/shutdown_coordinator.h"

#include "web/api_handlers.h"
#include "web/api_handlers_health.h"
#include "web/http_server.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "core/authorization.h"
#include "database/db_fleet_query.h"
#include "telemetry/stream_metrics.h"
#include "storage/storage_manager.h"
#define LOG_COMPONENT "HealthCheck"
#include "core/logger.h"
#include "web/api_timing.h"
#include "core/config.h"
#include "utils/interruptible_sleep.h"
#include "video/unified_detection_thread.h"

// Forward declarations for functions defined later in this file
static bool is_web_server_thread_running(void);
static bool restart_web_server(void);

// Global variables for health check
static atomic_bool g_is_healthy = true;
static atomic_int g_failed_health_checks = 0;
static atomic_int g_total_requests = 0;
static atomic_int g_failed_requests = 0;
static struct timespec g_start_time_monotonic = {0, 0};
static atomic_bool g_start_time_monotonic_initialized = false;

// Add these variables to track server restart
static atomic_bool g_server_needs_restart = false;
static time_t g_last_restart_attempt = 0;
static atomic_int g_restart_attempts = 0;
static const int MAX_RESTART_ATTEMPTS = 5;
static const int RESTART_COOLDOWN_SECONDS = 30;

// Health check thread variables
static pthread_t g_health_check_thread;
static atomic_bool g_health_thread_running = false;
static atomic_bool g_health_thread_exited = true;
static atomic_bool g_health_thread_stopping = false;
/* Serialize ownership, joins, and configuration changes. A timed-out worker
 * stays joinable and owned until its exit is observed; it is never detached. */
static pthread_mutex_t g_health_lifecycle_mutex = PTHREAD_MUTEX_INITIALIZER;
// Serialize listener operations with stop and restart cancellation. The worker
// cannot take the lifecycle lock because stop holds it while waiting for exit.
static pthread_mutex_t g_restart_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool g_health_thread_created = false;
static int g_health_check_interval = 10; // seconds

// Wakeable sleep so stop_health_check_thread() can pull the thread out of its
// interval sleep immediately. Initialized once and never destroyed: the stop
// path retains a timed-out worker, so it can outlive the stop call and must
// not race a destroy.
static interruptible_sleep_t g_health_wake;
static bool g_health_wake_initialized = false;
static char g_health_check_url[256] = "http://127.0.0.1:8080/api/health?liveness=true";
// True when the listener terminates TLS, so the probe must speak HTTPS.
static bool g_health_check_tls = false;

// Web server thread tracking
static pthread_t g_web_server_thread_id = 0;
static bool g_web_server_thread_id_set = false;
static bool g_web_server_thread_running = false;
static pthread_mutex_t g_web_server_thread_mutex = PTHREAD_MUTEX_INITIALIZER;

double get_process_uptime_seconds(void) {
    struct timespec now;

    if (!atomic_load(&g_start_time_monotonic_initialized) ||
        clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        return 0;
    }

    double uptime = (double)(now.tv_sec - g_start_time_monotonic.tv_sec) +
                    (double)(now.tv_nsec - g_start_time_monotonic.tv_nsec) / 1000000000.0;
    return uptime > 0 ? uptime : 0;
}

// Curl response buffer
struct MemoryStruct {
    char *memory;
    size_t size;
};

/**
 * @brief Callback function for curl to write received data
 */
static size_t write_memory_callback(void *contents, size_t size, size_t nmemb, void *userp) {
    size_t realsize = size * nmemb;
    struct MemoryStruct *mem = (struct MemoryStruct *)userp;

    char *ptr = realloc(mem->memory, mem->size + realsize + 1);
    if (!ptr) {
        log_error("Failed to allocate memory for curl response");
        return 0;
    }

    mem->memory = ptr;
    memcpy(&(mem->memory[mem->size]), contents, realsize);
    mem->size += realsize;
    mem->memory[mem->size] = 0;

    return realsize;
}

/**
 * @brief Perform a health check using curl
 *
 * @return true if health check succeeded, false otherwise
 */
static bool perform_health_check(void) {
    CURL *curl;
    CURLcode res;
    bool success = false;
    struct MemoryStruct chunk;

    chunk.memory = malloc(1);
    if (!chunk.memory) {
        log_error("Failed to allocate initial buffer for health check response");
        g_failed_health_checks++;
        g_is_healthy = false;
        return false;
    }
    chunk.memory[0] = '\0';
    chunk.size = 0;

    curl = curl_easy_init();
    if (!curl) {
        log_error("Failed to initialize curl for health check");
        g_failed_health_checks++;
        g_is_healthy = false;
        free(chunk.memory);
        return false;
    }

    // Set curl options
    curl_easy_setopt(curl, CURLOPT_URL, g_health_check_url);
    // Ensure loopback/self-health probe is never routed through proxy settings.
    curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_memory_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)&chunk);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L); // 5 second timeout
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 3L); // 3 second connect timeout
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L); // Prevent curl from using signals
    if (g_health_check_tls) {
        // Loopback liveness probe of our own listener. The configured
        // certificate is issued for the server's public name, not 127.0.0.1,
        // and may chain to a CA curl does not know, so verifying it here
        // would only produce false failures (and restarts). The probe sends
        // no credentials and only reads the status code.
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    // Perform the request
    res = curl_easy_perform(curl);

    // Check for errors
    if (res != CURLE_OK) {
        log_error("Health check curl failed: %s", curl_easy_strerror(res));
        g_failed_health_checks++;
        g_is_healthy = false;
    } else {
        long response_code;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response_code);

        if (response_code == 200) {
            log_debug("Health check succeeded with response: %s", chunk.memory);
            success = true;

            g_is_healthy = true;
            g_failed_health_checks = 0;
        } else {
            log_warn("Health check failed with response code: %ld", response_code);
            g_failed_health_checks++;
            g_is_healthy = false;
        }
    }

    curl_easy_cleanup(curl);
    free(chunk.memory);

    return success;
}

/*
 * /api/health doubles as the unauthenticated process-liveness endpoint, so it
 * cannot reject the self-probe when web authentication is enabled.  It must,
 * however, apply the same live.view camera scope as every other camera list.
 * An unauthenticated probe therefore receives liveness/storage data with an
 * empty camera inventory; authenticated callers receive only authorized
 * camera metrics.
 */
static int compare_camera_name_ptrs(const void *a, const void *b) {
    const char *const *lhs = (const char *const *)a;
    const char *const *rhs = (const char *const *)b;
    return strcmp(*lhs, *rhs);
}

static int compare_snapshot_name_to_camera_name(const void *key,
                                                const void *elem) {
    const char *snapshot_name = (const char *)key;
    const char *const *camera_name = (const char *const *)elem;
    return strcmp(snapshot_name, *camera_name);
}

static int filter_authorized_stream_metrics(const http_request_t *req,
                                            stream_metrics_t *snapshots,
                                            int *count) {
    if (!req || !count || *count <= 0 || !g_config.web_auth_enabled) return 0;

    user_t user;
    memset(&user, 0, sizeof(user));
    if (!httpd_check_action_access(req, &user)) {
        *count = 0;
        return 0;
    }

    fleet_camera_t *cameras = NULL;
    int camera_count = 0;
    if (db_fleet_camera_load(&cameras, &camera_count) != 0) return -1;
    if (authorization_filter_visible_cameras(&user, cameras,
                                             &camera_count) != 0) {
        free(cameras);
        return -1;
    }

    const char **authorized_names = NULL;
    if (camera_count > 0) {
        authorized_names =
            (const char **)malloc((size_t)camera_count * sizeof(*authorized_names));
        if (!authorized_names) {
            free(cameras);
            return -1;
        }
        for (int camera_index = 0; camera_index < camera_count; camera_index++) {
            authorized_names[camera_index] = cameras[camera_index].name;
        }
        qsort(authorized_names, (size_t)camera_count, sizeof(*authorized_names),
              compare_camera_name_ptrs);
    }

    int visible_count = 0;
    for (int snapshot_index = 0; snapshot_index < *count; snapshot_index++) {
        bool visible = false;
        if (camera_count > 0) {
            visible = bsearch(snapshots[snapshot_index].stream_name,
                              authorized_names, (size_t)camera_count,
                              sizeof(*authorized_names),
                              compare_snapshot_name_to_camera_name) != NULL;
        }
        if (!visible) continue;
        if (visible_count != snapshot_index) {
            snapshots[visible_count] = snapshots[snapshot_index];
        }
        visible_count++;
    }

    free(authorized_names);
    free(cameras);
    *count = visible_count;
    return 0;
}


/**
 * @brief Backend-agnostic handler for GET /api/health
 */
void handle_get_health(const http_request_t *req, http_response_t *res) {
    log_info("Handling GET /api/health request");

    // Check for ?sparklines=true query parameter
    char sparklines_param[8] = {0};
    bool include_sparklines = false;
    if (http_request_get_query_param(req, "sparklines", sparklines_param, sizeof(sparklines_param)) > 0) {
        include_sparklines = (strcmp(sparklines_param, "true") == 0 || strcmp(sparklines_param, "1") == 0);
    }
    char history_param[8] = {0};
    bool history_only = false;
    if (http_request_get_query_param(req, "history_only", history_param,
                                     sizeof(history_param)) > 0) {
        history_only = strcmp(history_param, "true") == 0 ||
                       strcmp(history_param, "1") == 0;
    }

    // Create JSON object
    cJSON *health = cJSON_CreateObject();
    if (!health) {
        log_error("Failed to create health JSON object");
        http_response_set_json_error(res, 500, "Failed to create health JSON");
        return;
    }

    // Backward-compatible fields
    cJSON_AddBoolToObject(health, "healthy", true);
    cJSON_AddNumberToObject(health, "uptime", get_process_uptime_seconds());
    cJSON_AddNumberToObject(health, "totalRequests", g_total_requests);
    cJSON_AddNumberToObject(health, "failedRequests", g_failed_requests);

    // Timestamp
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm_buf;
    const struct tm *tm_info = localtime_r(&now, &tm_buf);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    cJSON_AddStringToObject(health, "timestamp", timestamp);

    /* The HTTP watchdog only needs process liveness. Building camera details
     * can wait on database, metrics, or detector locks during recovery. */
    char liveness_param[8] = {0};
    bool liveness_only = http_request_get_query_param(
        req, "liveness", liveness_param, sizeof(liveness_param)) > 0 &&
        (strcmp(liveness_param, "true") == 0 || strcmp(liveness_param, "1") == 0);
    if (liveness_only) {
        cJSON_AddBoolToObject(health, "liveness", true);
        char *body = cJSON_PrintUnformatted(health);
        cJSON_Delete(health);
        if (!body) {
            http_response_set_json_error(res, 500, "Failed to encode liveness JSON");
            return;
        }
        http_response_set_json(res, 200, body);
        free(body);
        log_debug("Successfully handled process liveness request");
        return;
    }

    // Stream health summary
    api_phase_timer_t phase = api_phase_begin(req, "runtime metrics snapshot");
    int max_streams = metrics_get_max_streams();
    stream_metrics_t *snaps = NULL;
    int count = 0;
    if (max_streams > 0) {
        snaps = calloc((size_t)max_streams, sizeof(stream_metrics_t));
        if (!snaps) {
            api_phase_end(&phase);
            cJSON_Delete(health);
            http_response_set_json_error(
                res, 500, "Failed to allocate runtime metrics snapshot");
            return;
        }
        count = metrics_snapshot_all(snaps, max_streams);
    }
    api_phase_end(&phase);
    phase = api_phase_begin(req, "camera inventory authorization");
    int authorization_result = filter_authorized_stream_metrics(req, snaps, &count);
    api_phase_end(&phase);
    if (authorization_result != 0) {
        free(snaps);
        cJSON_Delete(health);
        http_response_set_json_error(
            res, 500, "Authorization policy evaluation failed");
        return;
    }

    if (history_only) {
        cJSON *detail_arr = cJSON_CreateArray();
        if (!detail_arr) {
            free(snaps);
            cJSON_Delete(health);
            http_response_set_json_error(res, 500,
                                         "Failed to create health history");
            return;
        }
        for (int i = 0; i < count; i++) {
            cJSON *sd = cJSON_CreateObject();
            cJSON *fps_arr = cJSON_CreateArray();
            cJSON *bitrate_arr = cJSON_CreateArray();
            if (!sd || !fps_arr || !bitrate_arr) {
                cJSON_Delete(sd);
                cJSON_Delete(fps_arr);
                cJSON_Delete(bitrate_arr);
                continue;
            }
            cJSON_AddStringToObject(sd, "name", snaps[i].stream_name);
            metrics_ring_sample_t ring_data[60];
            int ring_count = metrics_get_ring_data(
                snaps[i].stream_name, ring_data, 60);
            for (int j = 0; j < ring_count; j++) {
                cJSON_AddItemToArray(
                    fps_arr, cJSON_CreateNumber(ring_data[j].fps));
                cJSON_AddItemToArray(
                    bitrate_arr,
                    cJSON_CreateNumber(ring_data[j].bitrate_kbps));
            }
            cJSON_AddItemToObject(sd, "sparkline_fps", fps_arr);
            cJSON_AddItemToObject(sd, "sparkline_bitrate", bitrate_arr);
            cJSON_AddItemToArray(detail_arr, sd);
        }
        cJSON_AddItemToObject(health, "streams_detail", detail_arr);
        free(snaps);
        char *history_json = cJSON_PrintUnformatted(health);
        if (!history_json) {
            cJSON_Delete(health);
            http_response_set_json_error(res, 500,
                                         "Failed to encode health history");
            return;
        }
        http_response_set_json(res, 200, history_json);
        free(history_json);
        cJSON_Delete(health);
        return;
    }

    int streams_up = 0, streams_degraded = 0, streams_down = 0;
    for (int i = 0; i < count; i++) {
        switch ((stream_health_status_t)snaps[i].health_status) {
            case STREAM_HEALTH_UP:       streams_up++;       break;
            case STREAM_HEALTH_DEGRADED: streams_degraded++; break;
            case STREAM_HEALTH_DOWN:     streams_down++;     break;
        }
    }

    // Overall status
    const char *overall_status = "healthy";
    if (streams_down > 0) overall_status = "critical";
    else if (streams_degraded > 0) overall_status = "degraded";
    cJSON_ReplaceItemInObjectCaseSensitive(
        health, "healthy", cJSON_CreateBool(strcmp(overall_status, "healthy") == 0));
    cJSON_AddStringToObject(health, "status", overall_status);

    // Streams summary object
    cJSON *streams_obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(streams_obj, "total", count);
    cJSON_AddNumberToObject(streams_obj, "up", streams_up);
    cJSON_AddNumberToObject(streams_obj, "degraded", streams_degraded);
    cJSON_AddNumberToObject(streams_obj, "down", streams_down);
    cJSON_AddItemToObject(health, "streams", streams_obj);

    // Storage summary
    storage_health_t storage_health;
    phase = api_phase_begin(req, "storage health snapshot");
    get_storage_health(&storage_health);
    api_phase_end(&phase);
    cJSON *storage_obj = cJSON_CreateObject();
    cJSON_AddNumberToObject(storage_obj, "used_bytes", (double)storage_health.used_space_bytes);
    cJSON_AddNumberToObject(storage_obj, "available_bytes", (double)storage_health.free_space_bytes);
    cJSON_AddItemToObject(health, "storage", storage_obj);

    phase = api_phase_begin(req, "detector state and stream details");
    // Per-stream detail array
    cJSON *detail_arr = cJSON_CreateArray();
    for (int i = 0; i < count; i++) {
        cJSON *sd = cJSON_CreateObject();
        cJSON_AddStringToObject(sd, "name", snaps[i].stream_name);

        const char *status_str = "down";
        switch ((stream_health_status_t)snaps[i].health_status) {
            case STREAM_HEALTH_UP:       status_str = "up";       break;
            case STREAM_HEALTH_DEGRADED: status_str = "degraded"; break;
            case STREAM_HEALTH_DOWN:     status_str = "down";     break;
        }
        cJSON_AddStringToObject(sd, "status", status_str);
        cJSON_AddNumberToObject(sd, "observed_fps", snaps[i].current_fps);
        cJSON_AddNumberToObject(sd, "current_fps", snaps[i].current_fps);
        cJSON_AddNumberToObject(sd, "expected_fps", snaps[i].configured_fps);
        /* Backward-compatible names for existing API consumers. */
        cJSON_AddNumberToObject(sd, "fps", snaps[i].current_fps);
        cJSON_AddNumberToObject(sd, "configured_fps", snaps[i].configured_fps);
        cJSON_AddNumberToObject(sd, "bitrate_bps", snaps[i].current_bitrate_bps);
        cJSON_AddNumberToObject(sd, "uptime_seconds", (double)snaps[i].uptime_seconds);
        cJSON_AddNumberToObject(sd, "reconnects", (double)snaps[i].reconnects_total);
        cJSON_AddNumberToObject(sd, "last_packet_ts",
                                (double)snaps[i].last_packet_ts);
        cJSON_AddNumberToObject(sd, "last_frame_ts", (double)snaps[i].last_frame_ts);
        cJSON_AddNumberToObject(sd, "last_completed_segment_ts",
                                (double)snaps[i].last_completed_segment_ts);
        cJSON_AddNumberToObject(sd, "frames_total", (double)snaps[i].frames_total);
        cJSON_AddNumberToObject(sd, "frames_dropped", (double)snaps[i].frames_dropped);
        cJSON_AddNumberToObject(sd, "connection_latency_ms", snaps[i].connection_latency_ms);
        double packet_age = snaps[i].last_packet_ts > 0
            ? difftime(now, (time_t)snaps[i].last_packet_ts) : 1e9;
        double frame_age = snaps[i].last_frame_ts > 0
            ? difftime(now, (time_t)snaps[i].last_frame_ts) : 1e9;
        bool source_connected = packet_age <= STREAM_HEALTH_FRAME_TIMEOUT_DOWN;
        bool video_advancing = frame_age <= STREAM_HEALTH_FRAME_TIMEOUT_UP;
        bool recorder_writing = metrics_has_recent_recording(&snaps[i], now);
        unified_detection_state_t detector_state =
            get_unified_detection_state(snaps[i].stream_name);
        bool detector_operating = video_advancing &&
            (detector_state == UDT_STATE_BUFFERING ||
             detector_state == UDT_STATE_RECORDING ||
             detector_state == UDT_STATE_POST_BUFFER);
        cJSON_AddBoolToObject(sd, "source_connected", source_connected);
        cJSON_AddBoolToObject(sd, "video_advancing", video_advancing);
        cJSON_AddBoolToObject(sd, "recorder_writing", recorder_writing);
        cJSON_AddBoolToObject(sd, "detector_operating", detector_operating);
        cJSON_AddBoolToObject(sd, "recorder_session_active",
                              snaps[i].recording_active != 0);
        cJSON_AddBoolToObject(sd, "recording_active", recorder_writing);
        cJSON_AddNumberToObject(sd, "recording_gaps", (double)snaps[i].recording_gaps_total);

        // Sparkline data (last 60 samples = 5 minutes at 5s intervals)
        if (include_sparklines) {
            metrics_ring_sample_t ring_data[60];
            int ring_count = metrics_get_ring_data(snaps[i].stream_name, ring_data, 60);

            cJSON *fps_arr = cJSON_CreateArray();
            cJSON *bitrate_arr = cJSON_CreateArray();
            for (int j = 0; j < ring_count; j++) {
                cJSON_AddItemToArray(fps_arr, cJSON_CreateNumber(ring_data[j].fps));
                cJSON_AddItemToArray(bitrate_arr, cJSON_CreateNumber(ring_data[j].bitrate_kbps));
            }
            cJSON_AddItemToObject(sd, "sparkline_fps", fps_arr);
            cJSON_AddItemToObject(sd, "sparkline_bitrate", bitrate_arr);
        }

        cJSON_AddItemToArray(detail_arr, sd);
    }
    cJSON_AddItemToObject(health, "streams_detail", detail_arr);
    api_phase_end(&phase);

    free(snaps);

    // Convert to string
    char *json_str = cJSON_PrintUnformatted(health);
    if (!json_str) {
        log_error("Failed to convert health JSON to string");
        cJSON_Delete(health);
        http_response_set_json_error(res, 500, "Failed to convert health JSON to string");
        return;
    }

    // Send response
    http_response_set_json(res, 200, json_str);

    // Clean up
    free(json_str);
    cJSON_Delete(health);

    log_info("Successfully handled GET /api/health request");
}

/**
 * @brief Set the web server thread ID
 *
 * @param thread_id The thread ID of the web server thread
 */
void set_web_server_thread_id(pthread_t thread_id) {
    pthread_mutex_lock(&g_web_server_thread_mutex);
    g_web_server_thread_id = thread_id;
    g_web_server_thread_id_set = true;
    g_web_server_thread_running = true;
    pthread_mutex_unlock(&g_web_server_thread_mutex);

    log_info("Web server thread ID set: %lu", (unsigned long)thread_id);
}

void mark_web_server_thread_stopped(void) {
    pthread_mutex_lock(&g_web_server_thread_mutex);
    g_web_server_thread_running = false;
    pthread_mutex_unlock(&g_web_server_thread_mutex);

    log_info("Web server event-loop thread marked stopped");
}

/**
 * @brief Backend-agnostic handler for GET /api/health/hls
 */
void handle_get_hls_health(const http_request_t *req, http_response_t *res) {
    (void)req;
    log_info("Handling GET /api/health/hls request");

    // Get the HLS watchdog restart count
    extern int get_hls_watchdog_restart_count(void);
    int restart_count = get_hls_watchdog_restart_count();

    // Create JSON object
    cJSON *health = cJSON_CreateObject();
    if (!health) {
        log_error("Failed to create HLS health JSON object");
        http_response_set_json_error(res, 500, "Failed to create HLS health JSON");
        return;
    }

    // Add HLS health status
    cJSON_AddBoolToObject(health, "healthy", true);
    cJSON_AddStringToObject(health, "status", "ok");
    cJSON_AddNumberToObject(health, "watchdogRestartCount", restart_count);

    // Add timestamp
    char timestamp[32];
    time_t now = time(NULL);
    struct tm tm_buf;
    const struct tm *tm_info = localtime_r(&now, &tm_buf);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    cJSON_AddStringToObject(health, "timestamp", timestamp);

    // Convert to string
    char *json_str = cJSON_PrintUnformatted(health);
    if (!json_str) {
        log_error("Failed to convert HLS health JSON to string");
        cJSON_Delete(health);
        http_response_set_json_error(res, 500, "Failed to convert HLS health JSON to string");
        return;
    }

    // Send response
    http_response_set_json(res, 200, json_str);

    // Clean up
    free(json_str);
    cJSON_Delete(health);

    log_info("Successfully handled GET /api/health/hls request");
}

/**
 * @brief Check if the web server thread is still running
 *
 * @return true if running, false otherwise
 */
static bool is_web_server_thread_running(void) {
    pthread_mutex_lock(&g_web_server_thread_mutex);

    if (!g_web_server_thread_id_set) {
        // Thread ID has not been registered yet.  This happens during initial
        // startup and briefly after a restart while the new event-loop thread
        // is initialising.  Treat as "running" to avoid a spurious restart
        // attempt before the server has had a chance to start.
        pthread_mutex_unlock(&g_web_server_thread_mutex);
        return true;
    }

    // pthread_t identifiers may be reused immediately after pthread_join(), so
    // pthread_kill(id, 0) is not a valid liveness test for a finished thread.
    // The event-loop thread explicitly publishes both transitions instead.
    bool running = g_web_server_thread_running;
    pthread_mutex_unlock(&g_web_server_thread_mutex);
    return running;
}

/**
 * @brief Restart the web server
 *
 * This function attempts to restart the web server after its event-loop thread
 * has exited. A live but slow event loop is deliberately left intact.
 *
 * @return true if restart succeeded, false otherwise
 */
static bool restart_web_server(void) {
    // Get the global http_server from main.c
    extern http_server_handle_t http_server;
    extern void http_server_stop(http_server_handle_t server);

    // Check cooldown period
    time_t now = time(NULL);
    if (now - g_last_restart_attempt < RESTART_COOLDOWN_SECONDS) {
        log_warn("Web server restart attempt too soon, waiting for cooldown");
        return false;
    }

    // Check max restart attempts
    if (g_restart_attempts >= MAX_RESTART_ATTEMPTS) {
        log_error("Maximum web server restart attempts (%d) reached", MAX_RESTART_ATTEMPTS);
        return false;
    }

    pthread_mutex_lock(&g_restart_mutex);
    if (!g_health_thread_running || is_shutdown_initiated() ||
        !g_server_needs_restart || !http_server || is_web_server_thread_running()) {
        pthread_mutex_unlock(&g_restart_mutex);
        return false;
    }

    g_last_restart_attempt = now;
    g_restart_attempts++;

    log_info("Attempting to restart web server (attempt %d/%d)",
             g_restart_attempts, MAX_RESTART_ATTEMPTS);

    // CRITICAL FIX: First stop the server to signal the event loop to exit
    // This is necessary because http_server_start() returns early if server->running is true
    log_info("Stopping web server before restart...");
    http_server_stop(http_server);
    pthread_mutex_unlock(&g_restart_mutex);

    // Small delay to ensure resources are released
    usleep(500000);  // 500ms

    // Stop may have revoked the restart while the listener was down.
    // Keep the check and start together so cleanup cannot pass between them.
    pthread_mutex_lock(&g_restart_mutex);
    if (!g_health_thread_running || is_shutdown_initiated() || !g_server_needs_restart) {
        pthread_mutex_unlock(&g_restart_mutex);
        log_warn("Aborting web server restart: shutdown/stop requested during restart delay");
        return false;
    }

    // Now start the server again - this will create a new event loop thread
    int result = http_server_start(http_server);
    if (result == 0) g_server_needs_restart = false;
    pthread_mutex_unlock(&g_restart_mutex);
    if (result != 0) {
        log_error("Failed to restart web server");
        return false;
    }

    log_info("Web server restarted successfully");
    // Do not reset g_restart_attempts here: a successful start is not yet a
    // confirmed healthy recovery. The counter is reset after a successful
    // health probe in the monitoring path.
    // Likewise, do not mark the server healthy here; keep health/failure
    // state unchanged until perform_health_check() confirms recovery.

    return true;
}

/**
 * @brief Health check thread function
 *
 * This thread periodically checks if the web server is healthy and attempts
 * to restart it if necessary.
 */
static void *health_check_thread_func(void *arg) {
    (void)arg;

    log_set_thread_context("HealthCheck", NULL);
    log_info("Health check thread started");

    while (g_health_thread_running) {
        // Don't check during shutdown
        if (is_shutdown_initiated()) {
            log_info("Shutdown initiated, stopping health check thread");
            break;
        }

        // Sleep for the health check interval; stop_health_check_thread() wakes
        // us out of this immediately.
        if (g_health_wake_initialized) {
            interruptible_sleep_wait(&g_health_wake, g_health_check_interval);
        } else {
            // Fallback if wakeable sleep could not be initialized.
            for (int i = 0; i < g_health_check_interval && g_health_thread_running; i++) {
                sleep(1);
                if (is_shutdown_initiated()) break;
            }
        }

        if (!g_health_thread_running || is_shutdown_initiated()) {
            break;
        }

        // Perform health check
        bool check_result = perform_health_check();
        // A probe completing during stop must not restart the listener.
        if (!g_health_thread_running || is_shutdown_initiated()) break;

        if (!check_result) {
            log_warn("Health check failed (consecutive failures: %d)", g_failed_health_checks);

            // A slow request must not cause the watchdog to stop a live
            // listener. In-process restart is only safe and useful after the
            // event-loop thread itself has exited.
            bool event_loop_running = is_web_server_thread_running();
            if (!event_loop_running) {
                log_error("Web server thread is not running!");
                g_server_needs_restart = true;
            }

            if (g_server_needs_restart && !event_loop_running) {
                log_warn("Web server event-loop thread exited, attempting restart");

                if (restart_web_server()) {
                    log_info("Web server restart succeeded");
                } else {
                    log_error("Web server restart failed");
                }
            } else if (g_server_needs_restart && event_loop_running) {
                log_warn("Restart requested but web event loop is still running; "
                         "skipping in-process restart to avoid stopping a live listener");
            } else if (g_failed_health_checks >= 2) {
                log_warn("Health endpoint remains slow but the web event loop is alive; "
                         "leaving the listener intact and retrying without an in-process restart");
            }
        } else {
            // Reset restart attempts counter on successful health check
            if (g_restart_attempts > 0) {
                log_info("Health check succeeded after restart, resetting attempt counter");
                g_restart_attempts = 0;
            }
        }
    }

    log_info("Health check thread exiting");
    g_health_thread_running = false;
    g_health_thread_exited = true;  // Publish completion after the last state access
    return NULL;
}

/* Caller holds g_health_lifecycle_mutex. Never join a worker that is still
 * accessing health state. Keep ownership on join failure as well. */
static bool reap_health_thread_locked(void) {
    if (!g_health_thread_created) return true;
    if (!g_health_thread_exited) return false;
    int rc = pthread_join(g_health_check_thread, NULL);
    if (rc != 0) {
        log_error("Failed to join health check thread: %s", strerror(rc));
        return false;
    }
    g_health_thread_created = false;
    g_health_thread_stopping = false;
    return true;
}

/**
 * @brief Initialize health check system
 */
void init_health_check_system(void) {
    pthread_mutex_lock(&g_health_lifecycle_mutex);
    if (!reap_health_thread_locked()) {
        log_warn("Health check worker still active; initialization deferred");
        pthread_mutex_unlock(&g_health_lifecycle_mutex);
        return;
    }
    // Publish the process baseline once under the lifecycle lock. A health
    // worker restart must not reset uptime or race with concurrent readers.
    if (!atomic_load(&g_start_time_monotonic_initialized) &&
        clock_gettime(CLOCK_MONOTONIC, &g_start_time_monotonic) == 0) {
        atomic_store(&g_start_time_monotonic_initialized, true);
    }
    g_is_healthy = true;
    g_failed_health_checks = 0;
    g_total_requests = 0;
    g_failed_requests = 0;
    g_server_needs_restart = false;
    g_restart_attempts = 0;
    g_last_restart_attempt = 0;

    // Get the web port from config
    extern config_t config;
    // Match the listener's effective transport: the server enables Secure
    // cookies exactly when it terminates TLS, which also covers a build
    // without TLS support that falls back to HTTP.
    g_health_check_tls = httpd_secure_cookies();
    snprintf(g_health_check_url, sizeof(g_health_check_url),
             g_health_check_tls
                 ? "https://127.0.0.1:%d/api/health?liveness=true"
                 : "http://127.0.0.1:%d/api/health?liveness=true",
             config.web_port);

    log_info("Health check system initialized with URL: %s", g_health_check_url);
    pthread_mutex_unlock(&g_health_lifecycle_mutex);
}

/**
 * @brief Start health check thread
 */
void start_health_check_thread(void) {
    pthread_mutex_lock(&g_health_lifecycle_mutex);
    if (!reap_health_thread_locked()) {
        log_warn("Health check worker already owned; start deferred until it exits");
        pthread_mutex_unlock(&g_health_lifecycle_mutex);
        return;
    }

    // Initialize the wakeable sleep once for the process; reset any stale
    // pending wake from a previous start/stop cycle.
    if (!g_health_wake_initialized) {
        if (interruptible_sleep_init(&g_health_wake) == 0) {
            g_health_wake_initialized = true;
        }
    } else {
        interruptible_sleep_reset(&g_health_wake);
    }

    g_health_thread_running = true;
    g_health_thread_exited = false;  // Reset the exited flag

    if (pthread_create(&g_health_check_thread, NULL, health_check_thread_func, NULL) != 0) {
        log_error("Failed to create health check thread");
        g_health_thread_running = false;
        g_health_thread_exited = true;
        pthread_mutex_unlock(&g_health_lifecycle_mutex);
        return;
    }

    g_health_thread_created = true;
    log_info("Health check thread started with %d second interval", g_health_check_interval);
    pthread_mutex_unlock(&g_health_lifecycle_mutex);
}

/**
 * @brief Stop health check thread
 *
 * Uses a portable polling approach instead of pthread_timedjoin_np (GNU extension)
 * to work on both glibc and musl (e.g., Linux 4.4 with thingino-firmware)
 */
static void stop_health_thread_locked(void) {
    if (reap_health_thread_locked()) return;

    // Portable bounded shutdown deadline for both lock acquisition and reap wait.
    const int timeout_ms = 5000;
    const int poll_interval_ms = 50;
    struct timespec start_ts;
    if (clock_gettime(CLOCK_MONOTONIC, &start_ts) != 0) {
        start_ts.tv_sec = 0;
        start_ts.tv_nsec = 0;
    }

    bool restart_lock_acquired = false;
    while (true) {
        if (pthread_mutex_trylock(&g_restart_mutex) == 0) {
            restart_lock_acquired = true;
            break;
        }

        struct timespec now_ts;
        if (clock_gettime(CLOCK_MONOTONIC, &now_ts) != 0) {
            break;
        }
        long elapsed_ms = (long)((now_ts.tv_sec - start_ts.tv_sec) * 1000L) +
                          (long)((now_ts.tv_nsec - start_ts.tv_nsec) / 1000000L);
        if (elapsed_ms >= timeout_ms) {
            break;
        }

        usleep(poll_interval_ms * 1000);
    }

    if (!restart_lock_acquired) {
        log_warn("Health check shutdown timed out after %d ms waiting for restart mutex; retaining ownership", timeout_ms);
        return;
    }

    g_health_thread_stopping = true;
    g_health_thread_running = false;
    pthread_mutex_unlock(&g_restart_mutex);
    if (g_health_wake_initialized) interruptible_sleep_wake(&g_health_wake);

    // Continue bounded wait using remaining time budget.
    while (true) {
        if (reap_health_thread_locked()) return;

        struct timespec now_ts;
        if (clock_gettime(CLOCK_MONOTONIC, &now_ts) != 0) {
            break;
        }
        long elapsed_ms = (long)((now_ts.tv_sec - start_ts.tv_sec) * 1000L) +
                          (long)((now_ts.tv_nsec - start_ts.tv_nsec) / 1000000L);
        if (elapsed_ms >= timeout_ms) {
            break;
        }

        usleep(poll_interval_ms * 1000);
    }

    if (!reap_health_thread_locked())
        log_warn("Health check thread still stopping after %d ms total shutdown deadline; retaining ownership", timeout_ms);
}

void stop_health_check_thread(void) {
    pthread_mutex_lock(&g_health_lifecycle_mutex);
    stop_health_thread_locked();
    pthread_mutex_unlock(&g_health_lifecycle_mutex);
}

/** @brief Cleanup only after the worker has stopped accessing health state. */
void cleanup_health_check_system(void) {
    pthread_mutex_lock(&g_health_lifecycle_mutex);
    stop_health_thread_locked();
    if (!g_health_thread_created) {
        g_is_healthy = false;
        g_failed_health_checks = 0;
        g_server_needs_restart = false;
        log_info("Health check system cleaned up");
    }
    pthread_mutex_unlock(&g_health_lifecycle_mutex);
}

/**
 * @brief Update health check metrics for a request
 */
void update_health_metrics(bool request_succeeded) {
    g_total_requests++;
    if (!request_succeeded) {
        g_failed_requests++;
    }
}

/**
 * @brief Check if the web server is healthy
 */
bool is_web_server_healthy(void) {
    return !g_health_thread_stopping && g_is_healthy && is_web_server_thread_running();
}

/**
 * @brief Get the number of consecutive failed health checks
 */
int get_failed_health_checks(void) {
    return g_failed_health_checks;
}

/**
 * @brief Reset health check metrics
 */
void reset_health_metrics(void) {
    pthread_mutex_lock(&g_health_lifecycle_mutex);
    if (g_health_thread_stopping && !reap_health_thread_locked()) {
        pthread_mutex_unlock(&g_health_lifecycle_mutex);
        return;
    }
    g_total_requests = 0;
    g_failed_requests = 0;
    g_failed_health_checks = 0;
    g_is_healthy = true;
    pthread_mutex_unlock(&g_health_lifecycle_mutex);
}

/**
 * @brief Check if the server needs to be restarted
 */
bool check_server_restart_needed(void) {
    return g_server_needs_restart;
}

/**
 * @brief Mark the server as needing restart
 */
void mark_server_for_restart(void) {
    pthread_mutex_lock(&g_restart_mutex);
    g_server_needs_restart = true;
    pthread_mutex_unlock(&g_restart_mutex);
    log_warn("Web server marked for restart");
}

/**
 * @brief Reset the restart flag after successful restart
 */
void reset_server_restart_flag(void) {
    pthread_mutex_lock(&g_restart_mutex);
    g_server_needs_restart = false;
    g_restart_attempts = 0;
    pthread_mutex_unlock(&g_restart_mutex);
}
