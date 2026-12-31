/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _XOPEN_SOURCE
#define _GNU_SOURCE

#include <stdio.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <syslog.h>
#include <pthread.h>
#include <cjson/cJSON.h>

#include "web/api_handlers.h"
#include "web/api_handlers_common.h"
#include "web/api_handlers_go2rtc_proxy.h"
#include "web/request_response.h"
#include "web/httpd_utils.h"
#define LOG_COMPONENT "SettingsAPI"
#include "core/logger.h"
#include "core/config.h"
#include "utils/strings.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "database/db_auth.h"
#include "database/db_system_settings.h"
#include "video/stream_manager.h"
#include "video/streams.h"
#include "video/mp4_recording.h"
#include "video/recording_path.h"
#include "video/go2rtc/go2rtc_process.h"
#include "video/go2rtc/go2rtc_api.h"
#include "video/go2rtc/go2rtc_stream.h"
#include "video/go2rtc/go2rtc_integration.h"
#include "video/go2rtc/go2rtc_lifecycle.h"
#include "video/hls/hls_api.h"
#include "core/ha_command.h"
#include "core/mqtt_client.h"
#include "core/mqtt_delivery_worker.h"
#include "storage/storage_manager.h"
#include "telemetry/system_health_policy.h"
#include "web/audit_log.h"
#include "utils/yaml_validate.h"

/**
 * @brief Validate that a path is safe to use as a storage path.
 *
 * A safe storage path must:
 *   - Be non-NULL and non-empty
 *   - Start with '/' (absolute path)
 *   - Contain no shell metacharacters that could enable OS command injection
 *     when the path is later used in disk-usage calculations.
 *
 * @param path  The candidate path string
 * @return true if the path is acceptable, false otherwise
 */
static bool is_safe_storage_path(const char *path) {
    if (!path || path[0] != '/') {
        return false;
    }
    /* Characters that carry special meaning to a POSIX shell */
    static const char dangerous[] = ";|&`$><\n\r\\\"'!{}()[]~*?";
    for (const char *c = path; *c != '\0'; c++) {
        if (strchr(dangerous, *c)) {
            return false;
        }
    }
    return true;
}

static bool health_setting_key_allowed(const char *name) {
    static const char *const keys[] = {
        "health_enabled", "health_profile", "health_fast_interval_seconds",
        "health_normal_interval_seconds", "health_slow_interval_seconds",
        "health_device_interval_seconds", "health_write_probe_enabled",
        "health_hardware_provider", "health_presence_interval_seconds",
        "health_incident_retention_days", "health_condition_overrides"
    };
    for (size_t index = 0; index < sizeof(keys) / sizeof(keys[0]); ++index) {
        if (strcmp(name, keys[index]) == 0) return true;
    }
    return false;
}

static int health_json_u32(const cJSON *settings, const char *name,
                           uint32_t *destination, bool *touched,
                           char error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH]) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(settings, name);
    if (!item) return 0;
    *touched = true;
    if (!cJSON_IsNumber(item) || item->valuedouble < 0.0 ||
        item->valuedouble > (double)UINT32_MAX) {
        snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                 "%s must be a non-negative whole number", name);
        return -1;
    }
    uint32_t parsed = (uint32_t)item->valuedouble;
    if ((double)parsed != item->valuedouble) {
        snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                 "%s must be a non-negative whole number", name);
        return -1;
    }
    *destination = parsed;
    return 0;
}

static int health_json_bool(const cJSON *settings, const char *name,
                            bool *destination, bool *touched,
                            char error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH]) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(settings, name);
    if (!item) return 0;
    *touched = true;
    if (!cJSON_IsBool(item)) {
        snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                 "%s must be boolean", name);
        return -1;
    }
    *destination = cJSON_IsTrue(item);
    return 0;
}

static int health_json_string(const cJSON *settings, const char *name,
                              char *destination, size_t destination_size,
                              bool *touched,
                              char error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH]) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(settings, name);
    if (!item) return 0;
    *touched = true;
    if (!cJSON_IsString(item) || !item->valuestring ||
        strlen(item->valuestring) >= destination_size) {
        snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                 "%s must be a bounded string", name);
        return -1;
    }
    safe_strcpy(destination, item->valuestring, destination_size, 0);
    return 0;
}

/*
 * Prepare a complete policy without mutating g_config or the active snapshot.
 * Return 1 for an update, 0 when no health field is present, -1 for a client
 * validation error, or -2 when the existing DB value cannot be read.
 */
static int prepare_health_policy_update(
    const cJSON *settings, system_health_policy_t *candidate,
    char **canonical_out, bool *persist_overrides,
    char error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH]) {
    bool touched = false;
    *canonical_out = NULL;
    *persist_overrides = false;
    error[0] = '\0';

    for (const cJSON *item = settings->child; item; item = item->next) {
        if (item->string && strncmp(item->string, "health_", 7U) == 0 &&
            !health_setting_key_allowed(item->string)) {
            snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                     "unknown health setting: %.96s", item->string);
            return -1;
        }
    }

    system_health_policy_settings_t scalar = g_config.health;
    if (health_json_bool(settings, "health_enabled", &scalar.enabled,
                         &touched, error) != 0 ||
        health_json_string(settings, "health_profile", scalar.profile,
                           sizeof(scalar.profile), &touched, error) != 0 ||
        health_json_u32(settings, "health_fast_interval_seconds",
                        &scalar.fast_interval_seconds, &touched, error) != 0 ||
        health_json_u32(settings, "health_normal_interval_seconds",
                        &scalar.normal_interval_seconds, &touched, error) != 0 ||
        health_json_u32(settings, "health_slow_interval_seconds",
                        &scalar.slow_interval_seconds, &touched, error) != 0 ||
        health_json_u32(settings, "health_device_interval_seconds",
                        &scalar.device_interval_seconds, &touched, error) != 0 ||
        health_json_bool(settings, "health_write_probe_enabled",
                         &scalar.write_probe_enabled, &touched, error) != 0 ||
        health_json_string(settings, "health_hardware_provider",
                           scalar.hardware_provider,
                           sizeof(scalar.hardware_provider), &touched,
                           error) != 0 ||
        health_json_u32(settings, "health_presence_interval_seconds",
                        &scalar.presence_interval_seconds, &touched, error) != 0 ||
        health_json_u32(settings, "health_incident_retention_days",
                        &scalar.incident_retention_days, &touched, error) != 0) {
        return -1;
    }

    const cJSON *override_object = cJSON_GetObjectItemCaseSensitive(
        settings, "health_condition_overrides");
    char *override_json = NULL;
    if (override_object) {
        touched = true;
        *persist_overrides = true;
        if (!cJSON_IsObject(override_object)) {
            snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                     "health_condition_overrides must be an object");
            return -1;
        }
        override_json = cJSON_PrintUnformatted(override_object);
        if (!override_json) {
            snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                     "could not allocate health overrides");
            return -2;
        }
    }
    if (!touched) return 0;

    if (!override_json) {
        size_t stored_length = 0;
        int result = db_get_system_setting_alloc(
            SYSTEM_HEALTH_OVERRIDES_SETTING_KEY, &override_json,
            &stored_length);
        (void)stored_length;
        if (result < 0) {
            snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                     "could not read existing health overrides");
            return -2;
        }
    }

    char *canonical = calloc(SYSTEM_HEALTH_OVERRIDE_JSON_MAX + 1U, 1U);
    if (!canonical) {
        free(override_json);
        snprintf(error, SYSTEM_HEALTH_POLICY_ERROR_LENGTH,
                 "could not allocate health policy");
        return -2;
    }
    int result = system_health_policy_build(
        &scalar, override_json, candidate, canonical,
        SYSTEM_HEALTH_OVERRIDE_JSON_MAX + 1U, error);
    free(override_json);
    if (result != 0) {
        free(canonical);
        return -1;
    }
    *canonical_out = canonical;
    return 1;
}

static void add_health_settings_json(cJSON *settings) {
    cJSON_AddBoolToObject(settings, "health_enabled", g_config.health.enabled);
    cJSON_AddStringToObject(settings, "health_profile", g_config.health.profile);
    cJSON_AddNumberToObject(settings, "health_fast_interval_seconds",
                            g_config.health.fast_interval_seconds);
    cJSON_AddNumberToObject(settings, "health_normal_interval_seconds",
                            g_config.health.normal_interval_seconds);
    cJSON_AddNumberToObject(settings, "health_slow_interval_seconds",
                            g_config.health.slow_interval_seconds);
    cJSON_AddNumberToObject(settings, "health_device_interval_seconds",
                            g_config.health.device_interval_seconds);
    cJSON_AddBoolToObject(settings, "health_write_probe_enabled",
                          g_config.health.write_probe_enabled);
    cJSON_AddStringToObject(settings, "health_hardware_provider",
                            g_config.health.hardware_provider);
    cJSON_AddNumberToObject(settings, "health_presence_interval_seconds",
                            g_config.health.presence_interval_seconds);
    cJSON_AddNumberToObject(settings, "health_incident_retention_days",
                            g_config.health.incident_retention_days);

    char *stored = NULL;
    size_t stored_length = 0;
    int db_result = db_get_system_setting_alloc(
        SYSTEM_HEALTH_OVERRIDES_SETTING_KEY, &stored, &stored_length);
    (void)stored_length;
    system_health_policy_t candidate;
    char *canonical = calloc(SYSTEM_HEALTH_OVERRIDE_JSON_MAX + 1U, 1U);
    char error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH];
    error[0] = '\0';
    int build_result = canonical
        ? system_health_policy_build(&g_config.health,
                                     db_result == 0 ? stored : NULL,
                                     &candidate, canonical,
                                     SYSTEM_HEALTH_OVERRIDE_JSON_MAX + 1U,
                                     error)
        : -1;
    free(stored);

    if (db_result >= 0 && build_result == 0) {
        cJSON *overrides = cJSON_Parse(canonical);
        if (overrides) {
            cJSON_AddItemToObject(settings, "health_condition_overrides",
                                  overrides);
        }
        char *effective_json = calloc(65536U, 1U);
        if (effective_json &&
            system_health_policy_serialize(&candidate, effective_json,
                                           65536U) == 0) {
            cJSON *effective = cJSON_Parse(effective_json);
            if (effective) {
                cJSON_AddItemToObject(settings, "health_effective_policy",
                                      effective);
            }
        }
        free(effective_json);
    } else {
        log_error("Rejected persisted health policy; active policy unchanged: %s",
                  build_result == 0 ? "atomic replacement failed" : error);
        cJSON_AddNullToObject(settings, "health_condition_overrides");
    }
    free(canonical);
}

/**
 * @brief Background task for MQTT reinit after settings change.
 *
 * MQTT cleanup and reconnection can take several seconds due to timeouts,
 * so we run it in a detached thread (same pattern as go2rtc below).
 */
typedef struct {
    bool mqtt_now_enabled;  // Whether MQTT is enabled after the settings change
} mqtt_settings_task_t;

static void *mqtt_settings_worker(void *argument) {
    mqtt_settings_task_t *task = argument;
    if (!task) return NULL;

    log_set_thread_context("Settings", NULL);
    log_info("MQTT settings worker: reinitializing MQTT client...");

    // Prevent a durable publish from racing broker teardown. Any pending or
    // leased row remains recoverable in SQLite.
    mqtt_delivery_worker_shutdown();
    int rc = mqtt_reinit(&g_config);
    // cppcheck-suppress knownConditionTrueFalse
    if (rc != 0) {
        log_error("MQTT settings worker: reinit failed (rc=%d)", rc);
#ifdef ENABLE_MQTT
    } else if (mqtt_delivery_worker_start() != 0) {
        log_error("MQTT settings worker: delivery worker restart failed");
#endif
    } else {
        log_info("MQTT settings worker: reinit complete (mqtt_enabled=%s)",
                 g_config.mqtt_enabled ? "true" : "false");
    }

    free(task);
    return NULL;
}

/**
 * @brief Background task for go2rtc start/stop after settings change.
 *
 * The actual go2rtc start/stop involves multiple sleep() calls (5-15+ seconds)
 * so we run it in a detached thread to avoid blocking the API response.
 */
typedef struct {
    bool becoming_enabled;   // true = user enabled go2rtc, false = user disabled it
} go2rtc_settings_task_t;

static void go2rtc_settings_worker(go2rtc_settings_task_t *task) {
    if (!task) return;

    log_set_thread_context("Settings", NULL);
    stream_config_t *all_streams = calloc(g_config.max_streams, sizeof(stream_config_t));
    if (!all_streams) {
        log_error("go2rtc_settings_worker: out of memory");
        free(task);
        return;
    }
    int stream_count = get_all_stream_configs(all_streams, g_config.max_streams);

    if (!task->becoming_enabled) {
        // go2rtc is being DISABLED — stop health monitor, stop go2rtc, start native HLS
        log_info("go2rtc settings worker: disabling go2rtc...");

        go2rtc_lifecycle_guard_t lifecycle_guard;
        bool lifecycle_entered = go2rtc_lifecycle_begin(
            GO2RTC_LIFECYCLE_CLEANUP, false, true, &lifecycle_guard);
        if (!lifecycle_entered) {
            log_error("go2rtc settings worker: failed to enter lifecycle for disable");
            free(all_streams);
            free(task);
            return;
        }

        // Stop the health monitor first so it doesn't restart go2rtc
        go2rtc_integration_cleanup();

        if (go2rtc_process_is_running()) {
            // Stop HLS streams that were routed through go2rtc
            for (int i = 0; i < stream_count; i++) {
                if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                    all_streams[i].streaming_enabled) {
                    stop_hls_stream(all_streams[i].name);
                }
            }

            // Stop MP4 recordings that were using go2rtc RTSP URLs
            // They will be restarted below with direct camera URLs
            for (int i = 0; i < stream_count; i++) {
                if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                    all_streams[i].record) {
                    log_info("Stopping MP4 recording for %s before go2rtc shutdown", all_streams[i].name);
                    stop_mp4_recording(all_streams[i].name);
                }
            }

            if (!go2rtc_process_stop()) {
                log_warn("Failed to stop go2rtc process cleanly");
            }
            sleep(2);
        }

        // Fully reset the stream module (process manager + API client) so that
        // a subsequent re-enable gets a completely fresh go2rtc_stream_init().
        // Without this, the stream module remains "initialized" with potentially
        // stale state, and go2rtc_integration_full_start() skips the init step.
        go2rtc_stream_cleanup();

        if (lifecycle_entered) {
            go2rtc_lifecycle_end(&lifecycle_guard, true);
        }

        // Restart MP4 recordings with direct camera URLs (go2rtc is now disabled)
        for (int i = 0; i < stream_count; i++) {
            if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                all_streams[i].record) {
                log_info("Restarting MP4 recording for %s with direct camera URL", all_streams[i].name);
                if (start_mp4_recording(all_streams[i].name) != 0) {
                    log_warn("Failed to restart MP4 recording for stream %s", all_streams[i].name);
                }
            }
        }

        // Start native HLS threads
        for (int i = 0; i < stream_count; i++) {
            if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                all_streams[i].streaming_enabled) {
                if (start_hls_stream(all_streams[i].name) != 0) {
                    log_warn("Failed to start native HLS for stream %s", all_streams[i].name);
                }
            }
        }

        log_info("go2rtc settings worker: go2rtc disabled, native HLS and recordings restarted");
    } else {
        // go2rtc is being ENABLED (or config changed) — restart go2rtc
        log_info("go2rtc settings worker: enabling go2rtc...");

        // Stop any existing HLS threads first
        for (int i = 0; i < stream_count; i++) {
            if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                all_streams[i].streaming_enabled) {
                stop_hls_stream(all_streams[i].name);
            }
        }

        // Stop MP4 recordings so they can be restarted with go2rtc RTSP URLs
        for (int i = 0; i < stream_count; i++) {
            if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                all_streams[i].record) {
                log_info("Stopping MP4 recording for %s before go2rtc startup", all_streams[i].name);
                stop_mp4_recording(all_streams[i].name);
            }
        }

        // One serialized reconfigure operation handles both the already-running
        // and freshly-enabled cases. This keeps stop/start atomic with respect
        // to refresh workers and the health monitor.
        if (!go2rtc_integration_restart_process()) {
            log_error("Failed to start go2rtc integration");

            // go2rtc failed to start — restart recordings with direct URLs as fallback
            for (int i = 0; i < stream_count; i++) {
                if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                    all_streams[i].record) {
                    log_info("Restarting MP4 recording for %s with direct URL (go2rtc failed)", all_streams[i].name);
                    if (start_mp4_recording(all_streams[i].name) != 0) {
                        log_warn("Failed to restart MP4 recording for stream %s", all_streams[i].name);
                    }
                }
            }
        } else {
            // Restart MP4 recordings routed through go2rtc
            for (int i = 0; i < stream_count; i++) {
                if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                    all_streams[i].record) {
                    log_info("Restarting MP4 recording for %s via go2rtc", all_streams[i].name);
                    if (go2rtc_integration_start_recording(all_streams[i].name) != 0) {
                        log_warn("Failed to restart MP4 recording for stream %s via go2rtc", all_streams[i].name);
                    }
                }
            }

            // Start HLS streams routed through go2rtc
            for (int i = 0; i < stream_count; i++) {
                if (all_streams[i].name[0] != '\0' && all_streams[i].enabled &&
                    all_streams[i].streaming_enabled) {
                    if (stream_start_hls(all_streams[i].name) != 0) {
                        log_warn("Failed to start HLS for stream %s", all_streams[i].name);
                    }
                }
            }
            log_info("go2rtc settings worker: go2rtc enabled, streams and recordings restarted");
        }
    }

    free(all_streams);
    free(task);
}

/**
 * @brief Build a cJSON object describing a yaml_validation_result_t.
 *
 * Shape:
 *   {
 *     "valid": true|false,
 *     "libyaml_available": true|false,
 *     "error": { "line": N, "column": N, "message": "..." }?,  // when invalid
 *     "warnings": ["...", ...]                                   // always
 *   }
 *
 * Caller takes ownership of the returned object.  Returns NULL on OOM.
 */
static cJSON *go2rtc_validation_result_to_json(const yaml_validation_result_t *r) {
    cJSON *root = cJSON_CreateObject();
    if (!root) return NULL;

    /* `valid` is asserted ONLY for actual validation outcomes:
     *   r->valid == 1  → valid: true
     *   r->valid == 0  → valid: false (real failure, error{} populated)
     *   r->valid == -1 → valid: true (libyaml unavailable; we can't prove
     *                    invalid, so don't block the user). The
     *                    `libyaml_available: false` + `skipped` fields tell
     *                    the API consumer this was not a real check. */
    cJSON_AddBoolToObject(root, "valid", r->valid != 0);
    cJSON_AddBoolToObject(root, "libyaml_available", r->valid != -1);
    cJSON_AddBoolToObject(root, "skipped", r->valid == -1);

    if (r->valid == 0) {
        cJSON *err = cJSON_CreateObject();
        if (err) {
            cJSON_AddNumberToObject(err, "line", r->err_line);
            cJSON_AddNumberToObject(err, "column", r->err_column);
            cJSON_AddStringToObject(err, "message", r->err_message);
            cJSON_AddBoolToObject(err, "duplicate_keys", r->duplicate_keys != 0);
            cJSON_AddBoolToObject(err, "non_mapping_root", r->non_mapping_root != 0);
            cJSON_AddBoolToObject(err, "parse_error", r->parse_error != 0);
            cJSON_AddItemToObject(root, "error", err);
        }
    } else if (r->valid == -1) {
        /* Surface the skip reason in a dedicated object too, for callers
         * that want a structured message rather than just the boolean. */
        cJSON *skip_obj = cJSON_CreateObject();
        if (skip_obj) {
            cJSON_AddStringToObject(skip_obj, "message", r->err_message);
            cJSON_AddItemToObject(root, "skip_reason", skip_obj);
        }
    }

    cJSON *warnings = cJSON_CreateArray();
    if (!warnings) {
        /* Stable contract: every successful response carries warnings: [].
         * Treat a CreateArray failure as OOM so the caller can return 500
         * rather than silently shipping a result that's missing a field
         * the API documents as always-present. */
        cJSON_Delete(root);
        return NULL;
    }
    for (int i = 0; i < r->warning_count; i++) {
        cJSON_AddItemToArray(warnings,
            cJSON_CreateString(r->warnings[i]));
    }
    cJSON_AddItemToObject(root, "warnings", warnings);

    return root;
}

void handle_post_settings_go2rtc_validate(const http_request_t *req,
                                          http_response_t *res) {
    log_info("Handling POST /api/settings/go2rtc/validate request");

    if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) {
        return;
    }

    /* Empty body or {"override":""} both mean "validate the empty document",
     * which is by definition valid. We only require valid JSON when a body
     * was actually sent — httpd_parse_json_body returns NULL for body_len==0,
     * which we want to treat as "validate empty" rather than 400. */
    cJSON *body = NULL;
    const char *src = "";
    size_t src_len = 0;
    if (req->body_len > 0) {
        body = httpd_parse_json_body(req);
        if (!body) {
            http_response_set_json_error(res, 400, "Invalid JSON in request body");
            return;
        }
        cJSON *override = cJSON_GetObjectItem(body, "override");
        if (override && cJSON_IsString(override) && override->valuestring) {
            src = override->valuestring;
            src_len = strlen(src);
        }
    }

    /* Same hard cap as the save path so the validator can't be used as a
     * denial-of-service vector via huge payloads. */
    if (src_len >= 65536) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 413,
            "override exceeds 65535 byte limit");
        return;
    }

    yaml_validation_result_t r;
    yaml_validate_go2rtc_override(src, src_len, &r);

    cJSON *result = go2rtc_validation_result_to_json(&r);
    cJSON_Delete(body);
    if (!result) {
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }

    char *result_str = cJSON_PrintUnformatted(result);
    cJSON_Delete(result);
    if (!result_str) {
        http_response_set_json_error(res, 500, "Out of memory");
        return;
    }

    http_response_set_json(res, 200, result_str);
    free(result_str);
}

/**
 * @brief GET /api/client-config
 *
 * Browser playback needs a small runtime contract, but the full settings
 * document contains paths, network topology and integration configuration.
 * Keep this endpoint authenticated and intentionally limited to values that
 * are already observable through the viewer UI.
 */
void handle_get_client_config(const http_request_t *req, http_response_t *res) {
    user_t user;
    if (!httpd_check_action_access(req, &user)) {
        http_response_set_json_error(res, 401, "Unauthorized");
        return;
    }
    cJSON *config = cJSON_CreateObject();
    if (!config) {
        http_response_set_json_error(res, 500, "Failed to create client config");
        return;
    }
    cJSON_AddBoolToObject(config, "go2rtc_enabled", g_config.go2rtc_enabled);
    cJSON_AddBoolToObject(config, "web_auth_enabled",
                          g_config.web_auth_enabled);
    cJSON_AddBoolToObject(config, "demo_mode", g_config.demo_mode);
    cJSON_AddBoolToObject(config, "audio_disabled", g_config.audio_disabled);
    cJSON_AddBoolToObject(config, "auto_disabled", g_config.auto_disabled);
    bool go2rtc_available = false;
    if (g_config.go2rtc_enabled) {
        int go2rtc_pid = -1;
        if (go2rtc_process_try_get_pid(&go2rtc_pid)) {
            go2rtc_available = go2rtc_pid > 0;
        } else {
            /*
             * A reload/start/stop currently owns the lifecycle guard.  API
             * workers must never wait behind it: the browser can keep using
             * its existing playback path while the transition completes.
             */
            go2rtc_available = true;
        }
    }
    cJSON_AddBoolToObject(config, "go2rtc_available", go2rtc_available);
    bool direct_playback = go2rtc_direct_playback_allowed(&user);
    if (direct_playback) {
        bool playback_ports_invalid;
        go2rtc_process_get_listener_policy(NULL, 0, &playback_ports_invalid);
        direct_playback = !playback_ports_invalid;
    }
    cJSON_AddBoolToObject(config, "go2rtc_direct_playback", direct_playback);
    cJSON_AddNumberToObject(config, "go2rtc_api_port",
                            g_config.go2rtc_api_port);
    cJSON_AddStringToObject(config, "go2rtc_base_path", go2rtc_api_get_base_path());
    cJSON_AddBoolToObject(config, "webrtc_disabled", g_config.webrtc_disabled);
    cJSON_AddBoolToObject(config, "hls_disabled", g_config.hls_disabled);
    cJSON_AddBoolToObject(config, "mse_disabled", g_config.mse_disabled);
    cJSON_AddStringToObject(config, "default_playback_transport",
                            playback_transport_is_valid(g_config.default_playback_transport)
                                ? g_config.default_playback_transport : "auto");
    cJSON_AddBoolToObject(config, "go2rtc_force_native_hls",
                          g_config.go2rtc_force_native_hls);
    cJSON_AddNumberToObject(config, "webrtc_connection_timeout_ms",
                            g_config.webrtc_connection_timeout_ms);
    cJSON_AddNumberToObject(config, "webrtc_ice_recovery_timeout_ms",
                            g_config.webrtc_ice_recovery_timeout_ms);
    cJSON_AddBoolToObject(config, "generate_thumbnails",
                          g_config.generate_thumbnails);
    cJSON_AddNumberToObject(config, "thumbnails_per_recording",
                            g_config.thumbnails_per_recording);
    char *json = cJSON_PrintUnformatted(config);
    cJSON_Delete(config);
    if (!json) {
        http_response_set_json_error(res, 500, "Failed to serialize client config");
        return;
    }
    http_response_set_json(res, 200, json);
    free(json);
}

/**
 * @brief Direct handler for GET /api/settings
 */
void handle_get_settings(const http_request_t *req, http_response_t *res) {
    log_info("Handling GET /api/settings request");

    if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) return;

    // Get global configuration
    // Create JSON object
    cJSON *settings = cJSON_CreateObject();
    if (!settings) {
        log_error("Failed to create settings JSON object");
        http_response_set_json_error(res, 500, "Failed to create settings JSON");
        return;
    }
    
    // Add settings properties
    cJSON_AddNumberToObject(settings, "web_thread_pool_size", g_config.web_thread_pool_size);
    cJSON_AddNumberToObject(settings, "web_port", g_config.web_port);
    cJSON_AddStringToObject(settings, "web_bind_ip", g_config.web_bind_ip);
    cJSON_AddStringToObject(settings, "web_root", g_config.web_root);
    cJSON_AddBoolToObject(settings, "web_auth_enabled", g_config.web_auth_enabled);
    cJSON_AddBoolToObject(settings, "demo_mode", g_config.demo_mode);
    // Note: web_username and web_password removed - user management is now fully database-based
    cJSON_AddBoolToObject(settings, "audio_disabled",  g_config.audio_disabled);
    cJSON_AddBoolToObject(settings, "auto_disabled",   g_config.auto_disabled);
    cJSON_AddBoolToObject(settings, "webrtc_disabled", g_config.webrtc_disabled);
    cJSON_AddBoolToObject(settings, "hls_disabled",    g_config.hls_disabled);
    cJSON_AddBoolToObject(settings, "mse_disabled",    g_config.mse_disabled);
    add_health_settings_json(settings);
    
    cJSON_AddStringToObject(settings, "storage_path", g_config.storage_path);
    cJSON_AddStringToObject(settings, "storage_path_hls", g_config.storage_path_hls);
    cJSON_AddNumberToObject(settings, "max_storage_size", (double)g_config.max_storage_size);
    cJSON_AddNumberToObject(settings, "retention_days", g_config.retention_days);
    {
        char lpr_retention[32] = {0};
        int days = 30;
        if (db_get_system_setting("lpr_retention_days", lpr_retention,
                                  sizeof(lpr_retention)) == 0) {
            char *end = NULL;
            long parsed = strtol(lpr_retention, &end, 10);
            if (end != lpr_retention && *end == '\0' && parsed >= 1 &&
                parsed <= 36500) {
                days = (int)parsed;
            }
        }
        cJSON_AddNumberToObject(settings, "lpr_retention_days", days);
    }
    cJSON_AddBoolToObject(settings, "auto_delete_oldest", g_config.auto_delete_oldest);
    cJSON_AddBoolToObject(settings, "mp4_faststart", config_get_mp4_faststart(&g_config));
    cJSON_AddNumberToObject(settings, "storage_min_free_pct", g_config.storage_min_free_pct);
    cJSON_AddNumberToObject(settings, "storage_pressure_warning_pct", g_config.storage_pressure_warning_pct);
    cJSON_AddNumberToObject(settings, "storage_pressure_critical_pct", g_config.storage_pressure_critical_pct);
    cJSON_AddNumberToObject(settings, "storage_pressure_emergency_pct", g_config.storage_pressure_emergency_pct);
    cJSON_AddBoolToObject(settings, "generate_thumbnails", g_config.generate_thumbnails);
    cJSON_AddNumberToObject(settings, "thumbnails_per_recording", g_config.thumbnails_per_recording);
    cJSON_AddStringToObject(settings, "mp4_directory_format", g_config.mp4_directory_format);
    cJSON_AddNumberToObject(settings, "max_streams", g_config.max_streams);
    cJSON_AddNumberToObject(settings, "max_streams_ceiling", MAX_STREAMS);
    cJSON_AddStringToObject(settings, "log_file", g_config.log_file);
    cJSON_AddNumberToObject(settings, "log_level", g_config.log_level);
    cJSON_AddStringToObject(settings, "pid_file", g_config.pid_file);
    cJSON_AddStringToObject(settings, "db_path", g_config.db_path);
    cJSON_AddNumberToObject(settings, "db_backup_interval_minutes", g_config.db_backup_interval_minutes);
    cJSON_AddNumberToObject(settings, "db_backup_retention_count", g_config.db_backup_retention_count);
    cJSON_AddStringToObject(settings, "db_post_backup_script", g_config.db_post_backup_script);
    cJSON_AddStringToObject(settings, "db_backup_verify",
                            g_config.db_backup_verify == DB_BACKUP_VERIFY_OFF ? "off" :
                            g_config.db_backup_verify == DB_BACKUP_VERIFY_QUICK ? "quick" : "full");
    cJSON_AddStringToObject(settings, "models_path", g_config.models_path);
    cJSON_AddNumberToObject(settings, "buffer_size", g_config.buffer_size);
    cJSON_AddBoolToObject(settings, "use_swap", g_config.use_swap);
    cJSON_AddNumberToObject(settings, "swap_size", (double)g_config.swap_size / (double)(1024ULL * 1024ULL)); // Convert bytes to MB

    // Syslog settings
    cJSON_AddBoolToObject(settings, "syslog_enabled", g_config.syslog_enabled);
    cJSON_AddStringToObject(settings, "syslog_ident", g_config.syslog_ident);
    // Convert facility number to name for the API
    {
        const char *facility_name;
        switch (g_config.syslog_facility) {
            case LOG_USER: facility_name = "LOG_USER"; break;
            case LOG_DAEMON: facility_name = "LOG_DAEMON"; break;
            case LOG_LOCAL0: facility_name = "LOG_LOCAL0"; break;
            case LOG_LOCAL1: facility_name = "LOG_LOCAL1"; break;
            case LOG_LOCAL2: facility_name = "LOG_LOCAL2"; break;
            case LOG_LOCAL3: facility_name = "LOG_LOCAL3"; break;
            case LOG_LOCAL4: facility_name = "LOG_LOCAL4"; break;
            case LOG_LOCAL5: facility_name = "LOG_LOCAL5"; break;
            case LOG_LOCAL6: facility_name = "LOG_LOCAL6"; break;
            case LOG_LOCAL7: facility_name = "LOG_LOCAL7"; break;
            default: facility_name = "LOG_USER"; break;
        }
        cJSON_AddStringToObject(settings, "syslog_facility", facility_name);
    }

    // API detection settings
    cJSON_AddStringToObject(settings, "api_detection_url", g_config.api_detection_url);
    cJSON_AddStringToObject(settings, "api_detection_backend", g_config.api_detection_backend);
    cJSON_AddStringToObject(settings, "api_detection_format", g_config.api_detection_format);
    cJSON_AddStringToObject(settings, "api_detection_detector_name", g_config.api_detection_detector_name);

    // Detection defaults
    cJSON_AddNumberToObject(settings, "default_detection_threshold", g_config.default_detection_threshold);
    cJSON_AddNumberToObject(settings, "pre_detection_buffer", g_config.default_pre_detection_buffer);
    cJSON_AddNumberToObject(settings, "post_detection_buffer", g_config.default_post_detection_buffer);
    cJSON_AddStringToObject(settings, "default_playback_transport",
                            playback_transport_is_valid(g_config.default_playback_transport)
                                ? g_config.default_playback_transport : "auto");
    cJSON_AddNumberToObject(settings, "detection_grace_period", g_config.detection_grace_period);

    // In-process LiteRT detection engine settings
    cJSON_AddBoolToObject(settings,   "detection_engine_enabled",  g_config.detection_engine.enabled);
    cJSON_AddNumberToObject(settings, "detection_engine_threads",  g_config.detection_engine.num_threads);
    cJSON_AddStringToObject(settings, "detection_engine_delegate", g_config.detection_engine.delegate);

    // Auth timeout
    cJSON_AddNumberToObject(settings, "auth_timeout_hours", g_config.auth_timeout_hours);
    cJSON_AddNumberToObject(settings, "auth_absolute_timeout_hours", g_config.auth_absolute_timeout_hours);
    cJSON_AddNumberToObject(settings, "trusted_device_days", g_config.trusted_device_days);
    cJSON_AddStringToObject(settings, "trusted_proxy_cidrs", g_config.trusted_proxy_cidrs);

    // Security settings
    cJSON_AddBoolToObject(settings, "force_mfa_on_login", g_config.force_mfa_on_login);
    cJSON_AddBoolToObject(settings, "login_rate_limit_enabled", g_config.login_rate_limit_enabled);
    cJSON_AddNumberToObject(settings, "login_rate_limit_max_attempts", g_config.login_rate_limit_max_attempts);
    cJSON_AddNumberToObject(settings, "login_rate_limit_window_seconds", g_config.login_rate_limit_window_seconds);

    // go2rtc settings
    cJSON_AddBoolToObject(settings, "go2rtc_enabled", g_config.go2rtc_enabled);
    cJSON_AddBoolToObject(settings, "go2rtc_direct_playback", g_config.go2rtc_direct_playback);
    cJSON_AddBoolToObject(settings, "go2rtc_direct_playback_demo", g_config.go2rtc_direct_playback_demo);
    cJSON_AddStringToObject(settings, "go2rtc_binary_path", g_config.go2rtc_binary_path);
    cJSON_AddStringToObject(settings, "go2rtc_config_dir", g_config.go2rtc_config_dir);
    cJSON_AddNumberToObject(settings, "go2rtc_api_port", g_config.go2rtc_api_port);
    cJSON_AddStringToObject(settings, "go2rtc_base_path", go2rtc_api_get_base_path());
    cJSON_AddNumberToObject(settings, "go2rtc_rtsp_port", g_config.go2rtc_rtsp_port);
    cJSON_AddBoolToObject(settings, "go2rtc_webrtc_enabled", g_config.go2rtc_webrtc_enabled);
    cJSON_AddNumberToObject(settings, "go2rtc_webrtc_listen_port", g_config.go2rtc_webrtc_listen_port);
    cJSON_AddBoolToObject(settings, "go2rtc_stun_enabled", g_config.go2rtc_stun_enabled);
    cJSON_AddStringToObject(settings, "go2rtc_stun_server", g_config.go2rtc_stun_server);
    cJSON_AddStringToObject(settings, "go2rtc_external_ip", g_config.go2rtc_external_ip);
    cJSON_AddStringToObject(settings, "go2rtc_ice_servers", g_config.go2rtc_ice_servers);
    cJSON_AddNumberToObject(settings, "webrtc_connection_timeout_ms", g_config.webrtc_connection_timeout_ms);
    cJSON_AddNumberToObject(settings, "webrtc_ice_recovery_timeout_ms", g_config.webrtc_ice_recovery_timeout_ms);
    cJSON_AddBoolToObject(settings, "go2rtc_force_native_hls", g_config.go2rtc_force_native_hls);

    // go2rtc global config override (stored in system_settings table).
    // Value can be up to ~64 KB (ffmpeg templates, HomeKit blocks, etc.), so
    // read it into a heap buffer rather than a large stack array — on musl
    // libuv worker threads the default stack is only 128 KB.
    {
        char *go2rtc_config_override_buf = NULL;
        size_t go2rtc_config_override_len = 0;
        int rc_override = db_get_system_setting_alloc("go2rtc_config_override",
                                                      &go2rtc_config_override_buf,
                                                      &go2rtc_config_override_len);
        if (rc_override == 0 && go2rtc_config_override_buf) {
            cJSON_AddStringToObject(settings, "go2rtc_config_override", go2rtc_config_override_buf);
        } else {
            cJSON_AddStringToObject(settings, "go2rtc_config_override", "");
        }
        (void)go2rtc_config_override_len; /* length only needed for potential future logging */
        free(go2rtc_config_override_buf); /* free(NULL) is well-defined */
    }

    /* T4b/T14 — quarantine surface so the UI can render an inline banner.
     * `go2rtc_config_override_disabled_reason` is set by the runtime
     * crash-loop guard (T4b) and the upgrade-validator (T14); presence is
     * the signal.  `go2rtc_config_override_quarantined` carries the
     * pre-upgrade value the user may want to copy back after fixing it. */
    {
        char *reason = NULL;
        size_t reason_len = 0;
        int rc = db_get_system_setting_alloc(
            "go2rtc_config_override_disabled_reason", &reason, &reason_len);
        if (rc == 0 && reason && reason_len > 0) {
            cJSON_AddStringToObject(settings,
                "go2rtc_config_override_disabled_reason", reason);
        } else {
            cJSON_AddStringToObject(settings,
                "go2rtc_config_override_disabled_reason", "");
        }
        free(reason);

        char *quar = NULL;
        size_t quar_len = 0;
        rc = db_get_system_setting_alloc(
            "go2rtc_config_override_quarantined", &quar, &quar_len);
        if (rc == 0 && quar && quar_len > 0) {
            cJSON_AddStringToObject(settings,
                "go2rtc_config_override_quarantined", quar);
        } else {
            cJSON_AddStringToObject(settings,
                "go2rtc_config_override_quarantined", "");
        }
        free(quar);
    }

    // MQTT settings
    cJSON_AddBoolToObject(settings, "mqtt_enabled", g_config.mqtt_enabled);
    cJSON_AddStringToObject(settings, "mqtt_broker_host", g_config.mqtt_broker_host);
    cJSON_AddNumberToObject(settings, "mqtt_broker_port", g_config.mqtt_broker_port);
    cJSON_AddStringToObject(settings, "mqtt_username", g_config.mqtt_username);
    // Don't include the password for security reasons
    cJSON_AddStringToObject(settings, "mqtt_password", g_config.mqtt_password[0] ? "********" : "");
    cJSON_AddStringToObject(settings, "mqtt_client_id", g_config.mqtt_client_id);
    cJSON_AddStringToObject(settings, "mqtt_topic_prefix", g_config.mqtt_topic_prefix);
    cJSON_AddBoolToObject(settings, "mqtt_tls_enabled", g_config.mqtt_tls_enabled);
    cJSON_AddNumberToObject(settings, "mqtt_keepalive", g_config.mqtt_keepalive);
    cJSON_AddNumberToObject(settings, "mqtt_qos", g_config.mqtt_qos);
    cJSON_AddBoolToObject(settings, "mqtt_retain", g_config.mqtt_retain);

    // Home Assistant MQTT auto-discovery settings
    cJSON_AddBoolToObject(settings, "mqtt_ha_discovery", g_config.mqtt_ha_discovery);
    cJSON_AddStringToObject(settings, "mqtt_ha_discovery_prefix", g_config.mqtt_ha_discovery_prefix);
    cJSON_AddNumberToObject(settings, "mqtt_ha_snapshot_interval", g_config.mqtt_ha_snapshot_interval);
    // HA command execution is a system_settings concern (scoped token), not an INI value.
    cJSON_AddBoolToObject(settings, "ha_commands_enabled", ha_command_enabled());

    // TURN server settings for WebRTC relay
    cJSON_AddBoolToObject(settings, "turn_enabled", g_config.turn_enabled);
    cJSON_AddStringToObject(settings, "turn_server_url", g_config.turn_server_url);
    cJSON_AddStringToObject(settings, "turn_username", g_config.turn_username);
    // Don't include the password for security reasons
    cJSON_AddStringToObject(settings, "turn_password", g_config.turn_password[0] ? "********" : "");

    // ONVIF discovery settings
    cJSON_AddBoolToObject(settings, "onvif_discovery_enabled", g_config.onvif_discovery_enabled);
    cJSON_AddNumberToObject(settings, "onvif_discovery_interval", g_config.onvif_discovery_interval);
    cJSON_AddStringToObject(settings, "onvif_discovery_network", g_config.onvif_discovery_network);

    // Convert to string
    char *json_str = cJSON_PrintUnformatted(settings);
    if (!json_str) {
        log_error("Failed to convert settings JSON to string");
        cJSON_Delete(settings);
        http_response_set_json_error(res, 500, "Failed to convert settings JSON to string");
        return;
    }
    
    // Send response
    http_response_set_json(res, 200, json_str);
    
    // Clean up
    free(json_str);
    cJSON_Delete(settings);
    
    log_info("Successfully handled GET /api/settings request");
}

/**
 * @brief Direct handler for POST /api/settings
 */
void handle_post_settings(const http_request_t *req, http_response_t *res) {
    log_info("Handling POST /api/settings request");

    // Check if user has admin privileges to modify settings
    if (!httpd_authorize_global_action(req, res, AUTHZ_SYSTEM_ADMIN)) {
        return;  // Error response already sent
    }

    // Parse JSON from request body
    cJSON *settings = httpd_parse_json_body(req);
    if (!settings) {
        log_error("Failed to parse settings JSON from request body");
        http_response_set_json_error(res, 400, "Invalid JSON in request body");
        return;
    }

    // Preflight: reject enabling external read-only playback while go2rtc is
    // disabled. Persisting it would silently do nothing (the playback listener
    // is only started with the managed go2rtc), so refuse the whole update.
    {
        const cJSON *direct_playback = cJSON_GetObjectItem(settings, "go2rtc_direct_playback");
        if (direct_playback && cJSON_IsBool(direct_playback) && cJSON_IsTrue(direct_playback)) {
            bool go2rtc_enabled_after = g_config.go2rtc_enabled;
            const cJSON *enabled = cJSON_GetObjectItem(settings, "go2rtc_enabled");
            if (enabled && cJSON_IsBool(enabled)) go2rtc_enabled_after = cJSON_IsTrue(enabled);
            if (!go2rtc_enabled_after) {
                log_warn("Rejected go2rtc_direct_playback=true while go2rtc is disabled");
                cJSON_Delete(settings);
                http_response_set_json_error(res, 400, "go2rtc_direct_playback requires go2rtc_enabled");
                return;
            }
        }
    }

    // Preflight: reject an unknown api_detection_format before any setting is
    // applied, so a bad request cannot leave g_config partially updated.
    {
        const cJSON *format = cJSON_GetObjectItem(settings, "api_detection_format");
        api_detection_format_t parsed_format;
        if (format && cJSON_IsString(format) &&
            !api_detection_format_parse(format->valuestring, &parsed_format)) {
            log_warn("Rejected invalid api_detection_format setting");
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400, "Invalid api_detection_format: expected light-object-detect or doods2");
            return;
        }
    }

    /* Home Assistant command execution: provisioning a scoped token for the
     * 'home-assistant' identity, or revoking it. Runs before any other setting
     * is applied so a provisioning failure aborts the whole update. Toggling
     * is idempotent; the token itself is never exposed to the client. */
    {
        const cJSON *ha_commands = cJSON_GetObjectItem(settings, "ha_commands_enabled");
        if (ha_commands && cJSON_IsBool(ha_commands)) {
            bool requested = cJSON_IsTrue(ha_commands);
            user_t ha_actor;
            memset(&ha_actor, 0, sizeof(ha_actor));
            if (!httpd_get_authenticated_user(req, &ha_actor)) {
                cJSON_Delete(settings);
                http_response_set_json_error(res, 500,
                    "Unable to resolve the requesting user for HA command provisioning");
                return;
            }
            int rc = requested ? ha_command_enable(&ha_actor)
                               : ha_command_disable(&ha_actor);
            cJSON *ha_details = cJSON_CreateObject();
            if (ha_details) {
                cJSON_AddBoolToObject(ha_details, "ha_commands_enabled", requested);
            }
            audit_log_operation(req, &ha_actor, "ha.command",
                                "system_settings", NULL,
                                requested ? "commands.enable" : "commands.disable",
                                rc == 0 ? "success" : "failure", ha_details);
            cJSON_Delete(ha_details);
            if (rc != 0) {
                log_error("Failed to %s HA command token",
                          requested ? "create" : "revoke");
                cJSON_Delete(settings);
                http_response_set_json_error(res, 500,
                    requested ? "Failed to create the Home Assistant command token"
                             : "Failed to revoke the Home Assistant command token");
                return;
            }
        }
    }

    // Update settings
    bool settings_changed = false;
    bool restart_required = false;
    bool web_thread_pool_restart_required = false;
    bool max_streams_restart_required = false;
    bool go2rtc_config_changed = false;  // Track if go2rtc-related settings changed
    bool go2rtc_becoming_enabled = false;  // Track transition direction
    bool mqtt_config_changed = false;     // Track if MQTT-related settings changed

    // Snapshot current MQTT settings before parsing new values
    bool old_mqtt_enabled = g_config.mqtt_enabled;
    char old_mqtt_broker_host[256];
    safe_strcpy(old_mqtt_broker_host, g_config.mqtt_broker_host, sizeof(old_mqtt_broker_host), 0);
    int old_mqtt_broker_port = g_config.mqtt_broker_port;
    char old_mqtt_username[128];
    safe_strcpy(old_mqtt_username, g_config.mqtt_username, sizeof(old_mqtt_username), 0);
    char old_mqtt_password[128];
    safe_strcpy(old_mqtt_password, g_config.mqtt_password, sizeof(old_mqtt_password), 0);
    char old_mqtt_client_id[128];
    safe_strcpy(old_mqtt_client_id, g_config.mqtt_client_id, sizeof(old_mqtt_client_id), 0);
    char old_mqtt_topic_prefix[256];
    safe_strcpy(old_mqtt_topic_prefix, g_config.mqtt_topic_prefix, sizeof(old_mqtt_topic_prefix), 0);
    bool old_mqtt_tls_enabled = g_config.mqtt_tls_enabled;
    int old_mqtt_keepalive = g_config.mqtt_keepalive;
    int old_mqtt_qos = g_config.mqtt_qos;
    bool old_mqtt_retain = g_config.mqtt_retain;
    bool old_mqtt_ha_discovery = g_config.mqtt_ha_discovery;
    char old_mqtt_ha_discovery_prefix[128];
    safe_strcpy(old_mqtt_ha_discovery_prefix, g_config.mqtt_ha_discovery_prefix, sizeof(old_mqtt_ha_discovery_prefix), 0);
    int old_mqtt_ha_snapshot_interval = g_config.mqtt_ha_snapshot_interval;

    // Web thread pool size (requires restart; stored in config only)
    cJSON *web_thread_pool_size_j = cJSON_GetObjectItem(settings, "web_thread_pool_size");
    if (web_thread_pool_size_j && cJSON_IsNumber(web_thread_pool_size_j)) {
        int v = web_thread_pool_size_j->valueint;
        if (v < 2)   v = 2;
        if (v > 128) v = 128;
        if (v != g_config.web_thread_pool_size) {
            g_config.web_thread_pool_size = v;
            settings_changed = true;
            restart_required = true;
            web_thread_pool_restart_required = true;
            log_info("Updated web_thread_pool_size: %d (restart required)", v);
        }
    }

    // Web port
    cJSON *web_port = cJSON_GetObjectItem(settings, "web_port");
    if (web_port && cJSON_IsNumber(web_port)) {
        g_config.web_port = web_port->valueint;
        settings_changed = true;
        log_info("Updated web_port: %d", g_config.web_port);
    }

    // Web bind address
    cJSON *web_bind_ip = cJSON_GetObjectItem(settings, "web_bind_ip");
    if (web_bind_ip && cJSON_IsString(web_bind_ip)) {
        const char *new_bind_ip = web_bind_ip->valuestring;
        bool bind_ip_empty = (new_bind_ip == NULL);

        if (!bind_ip_empty) {
            while (isspace((unsigned char)*new_bind_ip)) {
                new_bind_ip++;
            }
            bind_ip_empty = (*new_bind_ip == '\0');
        }

        if (bind_ip_empty) {
            log_warn("Rejected empty web_bind_ip update");
        } else if (strcmp(g_config.web_bind_ip, new_bind_ip) != 0) {
            safe_strcpy(g_config.web_bind_ip, new_bind_ip, sizeof(g_config.web_bind_ip), 0);
            settings_changed = true;
            restart_required = true;
            log_info("Updated web_bind_ip: %s (restart required)", g_config.web_bind_ip);
        }
    }

    // Web root
    cJSON *web_root = cJSON_GetObjectItem(settings, "web_root");
    if (web_root && cJSON_IsString(web_root)) {
        safe_strcpy(g_config.web_root, web_root->valuestring, sizeof(g_config.web_root), 0);
        settings_changed = true;
        log_info("Updated web_root: %s", g_config.web_root);
    }

    // Web auth enabled
    cJSON *web_auth_enabled = cJSON_GetObjectItem(settings, "web_auth_enabled");
    if (web_auth_enabled && cJSON_IsBool(web_auth_enabled)) {
        g_config.web_auth_enabled = cJSON_IsTrue(web_auth_enabled);
        settings_changed = true;
        log_info("Updated web_auth_enabled: %s", g_config.web_auth_enabled ? "true" : "false");
    }

    // Demo mode
    cJSON *demo_mode = cJSON_GetObjectItem(settings, "demo_mode");
    if (demo_mode && cJSON_IsBool(demo_mode)) {
        g_config.demo_mode = cJSON_IsTrue(demo_mode);
        settings_changed = true;
        log_info("Updated demo_mode: %s", g_config.demo_mode ? "true" : "false");
    }

    // Note: web_username and web_password settings removed - user management is now fully database-based

    // Instance-wide audio compliance policy. When go2rtc is active, restart
    // its media workers so every registered source is rebuilt video-only.
    cJSON *audio_disabled = cJSON_GetObjectItem(settings, "audio_disabled");
    if (audio_disabled && cJSON_IsBool(audio_disabled)) {
        bool new_audio_disabled = cJSON_IsTrue(audio_disabled);
        if (new_audio_disabled != g_config.audio_disabled) {
            g_config.audio_disabled = new_audio_disabled;
            settings_changed = true;
            if (g_config.go2rtc_enabled) {
                go2rtc_config_changed = true;
                go2rtc_becoming_enabled = true;
            }
            log_info("Updated audio_disabled: %s%s",
                     g_config.audio_disabled ? "true" : "false",
                     g_config.go2rtc_enabled ? "; restarting go2rtc media workers" : "");
        }
    }

    // Dashboard view methods (#397) — Auto / WebRTC / HLS / MSE can be
    // individually disabled. Auto is a selection policy rather than a media
    // transport, so at least one of the three concrete transports must remain.
    cJSON *auto_disabled   = cJSON_GetObjectItem(settings, "auto_disabled");
    cJSON *webrtc_disabled = cJSON_GetObjectItem(settings, "webrtc_disabled");
    cJSON *hls_disabled    = cJSON_GetObjectItem(settings, "hls_disabled");
    cJSON *mse_disabled    = cJSON_GetObjectItem(settings, "mse_disabled");
    {
        bool new_webrtc_disabled = (webrtc_disabled && cJSON_IsBool(webrtc_disabled))
            ? cJSON_IsTrue(webrtc_disabled) : g_config.webrtc_disabled;
        bool new_hls_disabled    = (hls_disabled && cJSON_IsBool(hls_disabled))
            ? cJSON_IsTrue(hls_disabled)    : g_config.hls_disabled;
        bool new_mse_disabled    = (mse_disabled && cJSON_IsBool(mse_disabled))
            ? cJSON_IsTrue(mse_disabled)    : g_config.mse_disabled;

        if (new_webrtc_disabled && new_hls_disabled && new_mse_disabled) {
            log_warn("Rejected settings: all three concrete playback transports disabled");
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "At least one dashboard view method (WebRTC, HLS, or MSE) must remain enabled");
            return;
        }
    }

    if (auto_disabled && cJSON_IsBool(auto_disabled)) {
        g_config.auto_disabled = cJSON_IsTrue(auto_disabled);
        settings_changed = true;
        log_info("Updated auto_disabled: %s", g_config.auto_disabled ? "true" : "false");
    }

    if (webrtc_disabled && cJSON_IsBool(webrtc_disabled)) {
        bool old_webrtc_disabled = g_config.webrtc_disabled;
        g_config.webrtc_disabled = cJSON_IsTrue(webrtc_disabled);
        settings_changed = true;
        log_info("Updated webrtc_disabled: %s", g_config.webrtc_disabled ? "true" : "false");

        // If webrtc_disabled changed, we need to restart go2rtc so its
        // generated config reflects the new WebRTC state.  HLS/MSE don't
        // change go2rtc's config — they're UI-side view toggles only.
        if (old_webrtc_disabled != g_config.webrtc_disabled) {
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = g_config.go2rtc_enabled;  // restart, not a toggle
            log_info("WebRTC disabled setting changed, will restart go2rtc");
        }
    }

    if (hls_disabled && cJSON_IsBool(hls_disabled)) {
        g_config.hls_disabled = cJSON_IsTrue(hls_disabled);
        settings_changed = true;
        log_info("Updated hls_disabled: %s", g_config.hls_disabled ? "true" : "false");
    }

    if (mse_disabled && cJSON_IsBool(mse_disabled)) {
        g_config.mse_disabled = cJSON_IsTrue(mse_disabled);
        settings_changed = true;
        log_info("Updated mse_disabled: %s", g_config.mse_disabled ? "true" : "false");
    }

    // Auth timeout hours
    cJSON *auth_timeout_hours = cJSON_GetObjectItem(settings, "auth_timeout_hours");
    if (auth_timeout_hours && cJSON_IsNumber(auth_timeout_hours)) {
        int value = auth_timeout_hours->valueint;
        if (value < 1) value = 1; // Minimum 1 hour
        g_config.auth_timeout_hours = value;
        settings_changed = true;
        log_info("Updated auth_timeout_hours: %d", g_config.auth_timeout_hours);
    }

    cJSON *auth_absolute_timeout_hours = cJSON_GetObjectItem(settings, "auth_absolute_timeout_hours");
    if (auth_absolute_timeout_hours && cJSON_IsNumber(auth_absolute_timeout_hours)) {
        int value = auth_absolute_timeout_hours->valueint;
        if (value < 1) value = 1;
        g_config.auth_absolute_timeout_hours = value;
        settings_changed = true;
        log_info("Updated auth_absolute_timeout_hours: %d", g_config.auth_absolute_timeout_hours);
    }

    cJSON *trusted_device_days = cJSON_GetObjectItem(settings, "trusted_device_days");
    if (trusted_device_days && cJSON_IsNumber(trusted_device_days)) {
        int value = trusted_device_days->valueint;
        if (value < 0) value = 0;
        g_config.trusted_device_days = value;
        settings_changed = true;
        log_info("Updated trusted_device_days: %d", g_config.trusted_device_days);
    }

    cJSON *trusted_proxy_cidrs = cJSON_GetObjectItem(settings, "trusted_proxy_cidrs");
    if (trusted_proxy_cidrs && cJSON_IsString(trusted_proxy_cidrs)) {
        if (db_auth_validate_allowed_login_cidrs(trusted_proxy_cidrs->valuestring) != 0) {
            log_warn("Rejected invalid trusted_proxy_cidrs setting");
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400, "Invalid trusted_proxy_cidrs: expected comma- or newline-separated IPv4/IPv6 CIDRs");
            return;
        }
        safe_strcpy(g_config.trusted_proxy_cidrs, trusted_proxy_cidrs->valuestring,
                sizeof(g_config.trusted_proxy_cidrs), 0);
        settings_changed = true;
        log_info("Updated trusted_proxy_cidrs");
    }

    if (g_config.auth_absolute_timeout_hours < g_config.auth_timeout_hours) {
        g_config.auth_absolute_timeout_hours = g_config.auth_timeout_hours;
    }

    // Force MFA on login
    cJSON *force_mfa_on_login = cJSON_GetObjectItem(settings, "force_mfa_on_login");
    if (force_mfa_on_login && cJSON_IsBool(force_mfa_on_login)) {
        g_config.force_mfa_on_login = cJSON_IsTrue(force_mfa_on_login);
        settings_changed = true;
        log_info("Updated force_mfa_on_login: %s", g_config.force_mfa_on_login ? "true" : "false");
    }

    // Login rate limit enabled
    cJSON *login_rate_limit_enabled = cJSON_GetObjectItem(settings, "login_rate_limit_enabled");
    if (login_rate_limit_enabled && cJSON_IsBool(login_rate_limit_enabled)) {
        g_config.login_rate_limit_enabled = cJSON_IsTrue(login_rate_limit_enabled);
        settings_changed = true;
        log_info("Updated login_rate_limit_enabled: %s", g_config.login_rate_limit_enabled ? "true" : "false");
    }

    // Login rate limit max attempts
    cJSON *login_rate_limit_max_attempts = cJSON_GetObjectItem(settings, "login_rate_limit_max_attempts");
    if (login_rate_limit_max_attempts && cJSON_IsNumber(login_rate_limit_max_attempts)) {
        int value = login_rate_limit_max_attempts->valueint;
        if (value < 1) value = 1;
        g_config.login_rate_limit_max_attempts = value;
        settings_changed = true;
        log_info("Updated login_rate_limit_max_attempts: %d", g_config.login_rate_limit_max_attempts);
    }

    // Login rate limit window seconds
    cJSON *login_rate_limit_window_seconds = cJSON_GetObjectItem(settings, "login_rate_limit_window_seconds");
    if (login_rate_limit_window_seconds && cJSON_IsNumber(login_rate_limit_window_seconds)) {
        int value = login_rate_limit_window_seconds->valueint;
        if (value < 10) value = 10; // Minimum 10 seconds
        g_config.login_rate_limit_window_seconds = value;
        settings_changed = true;
        log_info("Updated login_rate_limit_window_seconds: %d", g_config.login_rate_limit_window_seconds);
    }

    // Storage path — validate before accepting to prevent shell injection
    cJSON *storage_path = cJSON_GetObjectItem(settings, "storage_path");
    if (storage_path && cJSON_IsString(storage_path)) {
        if (!is_safe_storage_path(storage_path->valuestring)) {
            log_warn("Rejected unsafe storage_path: %s", storage_path->valuestring);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "Invalid storage_path: must be an absolute path without shell metacharacters");
            return;
        }
        safe_strcpy(g_config.storage_path, storage_path->valuestring, sizeof(g_config.storage_path), 0);
        settings_changed = true;
        log_info("Updated storage_path: %s", g_config.storage_path);
    }

    // Storage path for HLS segments — optional field, empty string means "use storage_path"
    cJSON *storage_path_hls = cJSON_GetObjectItem(settings, "storage_path_hls");
    if (storage_path_hls && cJSON_IsString(storage_path_hls)) {
        const char *hls_path_val = storage_path_hls->valuestring;
        // Only validate when non-empty; empty string clears the override
        if (hls_path_val[0] != '\0' && !is_safe_storage_path(hls_path_val)) {
            log_warn("Rejected unsafe storage_path_hls: %s", hls_path_val);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "Invalid storage_path_hls: must be an absolute path without shell metacharacters");
            return;
        }
        safe_strcpy(g_config.storage_path_hls, hls_path_val, sizeof(g_config.storage_path_hls), 0);
        settings_changed = true;
        log_info("Updated storage_path_hls: %s",
                 hls_path_val[0] ? hls_path_val : "(cleared, will use storage_path)");
    }

    // Safe, preset-only MP4 recording directory layout.
    cJSON *mp4_directory_format = cJSON_GetObjectItem(settings, "mp4_directory_format");
    if (mp4_directory_format && cJSON_IsString(mp4_directory_format)) {
        if (!mp4_directory_format_is_valid(mp4_directory_format->valuestring)) {
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "mp4_directory_format must be flat, year_month, or year_month_day");
            return;
        }
        safe_strcpy(g_config.mp4_directory_format,
                    mp4_directory_format->valuestring,
                    sizeof(g_config.mp4_directory_format), 0);
        settings_changed = true;
        log_info("Updated mp4_directory_format: %s", g_config.mp4_directory_format);
    }
    
    // Max storage size
    cJSON *max_storage_size = cJSON_GetObjectItem(settings, "max_storage_size");
    if (max_storage_size && cJSON_IsNumber(max_storage_size)) {
        g_config.max_storage_size = max_storage_size->valueint;
        settings_changed = true;
        log_info("Updated max_storage_size: %" PRIu64, g_config.max_storage_size);
    }
    
    // Retention days
    cJSON *retention_days = cJSON_GetObjectItem(settings, "retention_days");
    if (retention_days && cJSON_IsNumber(retention_days)) {
        if (retention_days->valueint < 0 || retention_days->valueint > 365) {
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "retention_days must be between 0 and 365");
            return;
        }
        g_config.retention_days = retention_days->valueint;
        set_retention_days(g_config.retention_days);
        settings_changed = true;
        log_info("Updated retention_days: %d", g_config.retention_days);
    }

    // Protected LPR metadata is retained independently of video.
    cJSON *lpr_retention_days = cJSON_GetObjectItem(
        settings, "lpr_retention_days");
    if (lpr_retention_days) {
        if (!cJSON_IsNumber(lpr_retention_days) ||
            lpr_retention_days->valuedouble !=
                (double)lpr_retention_days->valueint ||
            lpr_retention_days->valueint < 1 ||
            lpr_retention_days->valueint > 36500) {
            cJSON_Delete(settings);
            http_response_set_json_error(
                res, 400,
                "lpr_retention_days must be an integer between 1 and 36500");
            return;
        }
        char value[32];
        snprintf(value, sizeof(value), "%d", lpr_retention_days->valueint);
        if (db_set_system_setting("lpr_retention_days", value) != 0) {
            cJSON_Delete(settings);
            http_response_set_json_error(
                res, 500, "Failed to save LPR retention setting");
            return;
        }
        log_info("Updated protected LPR retention policy");
    }
    
    // Auto delete oldest
    cJSON *auto_delete_oldest = cJSON_GetObjectItem(settings, "auto_delete_oldest");
    if (auto_delete_oldest && cJSON_IsBool(auto_delete_oldest)) {
        g_config.auto_delete_oldest = cJSON_IsTrue(auto_delete_oldest);
        settings_changed = true;
        log_info("Updated auto_delete_oldest: %s", g_config.auto_delete_oldest ? "true" : "false");
    }

    // MP4 faststart (applies to segments opened after the change)
    cJSON *mp4_faststart = cJSON_GetObjectItem(settings, "mp4_faststart");
    if (mp4_faststart && cJSON_IsBool(mp4_faststart)) {
        bool enabled = cJSON_IsTrue(mp4_faststart);
        config_set_mp4_faststart(&g_config, enabled);
        settings_changed = true;
        log_info("Updated mp4_faststart: %s", enabled ? "true" : "false");
    }

    // Capacity-based retention: minimum free-space headroom to maintain (%)
    cJSON *min_free_pct = cJSON_GetObjectItem(settings, "storage_min_free_pct");
    if (min_free_pct && cJSON_IsNumber(min_free_pct)) {
        int v = min_free_pct->valueint;
        if (v < 0) v = 0;
        if (v > 90) v = 90;
        g_config.storage_min_free_pct = v;
        settings_changed = true;
        log_info("Updated storage_min_free_pct: %d", g_config.storage_min_free_pct);
    }

    // Disk-pressure thresholds (%). Only apply the trio if it stays well-ordered.
    cJSON *warn = cJSON_GetObjectItem(settings, "storage_pressure_warning_pct");
    cJSON *crit = cJSON_GetObjectItem(settings, "storage_pressure_critical_pct");
    cJSON *emerg = cJSON_GetObjectItem(settings, "storage_pressure_emergency_pct");
    if (warn && crit && emerg && cJSON_IsNumber(warn) && cJSON_IsNumber(crit) && cJSON_IsNumber(emerg)) {
        double w = warn->valuedouble, c = crit->valuedouble, e = emerg->valuedouble;
        if (e > 0.0 && c > e && w > c && w <= 100.0) {
            g_config.storage_pressure_warning_pct = w;
            g_config.storage_pressure_critical_pct = c;
            g_config.storage_pressure_emergency_pct = e;
            settings_changed = true;
            log_info("Updated disk pressure thresholds: warning=%.1f critical=%.1f emergency=%.1f", w, c, e);
        } else {
            log_warn("Ignoring disk pressure thresholds (must satisfy 0 < emergency < critical < warning <= 100): "
                     "warning=%.1f critical=%.1f emergency=%.1f", w, c, e);
        }
    }

    // Generate thumbnails (grid view)
    cJSON *generate_thumbnails = cJSON_GetObjectItem(settings, "generate_thumbnails");
    if (generate_thumbnails && cJSON_IsBool(generate_thumbnails)) {
        g_config.generate_thumbnails = cJSON_IsTrue(generate_thumbnails);
        settings_changed = true;
        log_info("Updated generate_thumbnails: %s", g_config.generate_thumbnails ? "true" : "false");
    }

    // Thumbnails per recording (1 or 3). Anything else is coerced to 3 — we
    // don't want a typo turning the whole grid into dead cards.
    cJSON *tpr = cJSON_GetObjectItem(settings, "thumbnails_per_recording");
    if (tpr && cJSON_IsNumber(tpr)) {
        int n = tpr->valueint;
        g_config.thumbnails_per_recording = (n <= 1) ? 1 : 3;
        settings_changed = true;
        log_info("Updated thumbnails_per_recording: %d", g_config.thumbnails_per_recording);
    }

    // Models path
    cJSON *models_path = cJSON_GetObjectItem(settings, "models_path");
    if (models_path && cJSON_IsString(models_path)) {
        safe_strcpy(g_config.models_path, models_path->valuestring, sizeof(g_config.models_path), 0);
        settings_changed = true;
        log_info("Updated models_path: %s", g_config.models_path);
    }
    
    // max_streams — runtime stream slot limit (requires restart to take effect)
    cJSON *max_streams_j = cJSON_GetObjectItem(settings, "max_streams");
    if (max_streams_j && cJSON_IsNumber(max_streams_j)) {
        int new_max = max_streams_j->valueint;
        if (new_max < 1)           new_max = 1;
        if (new_max > MAX_STREAMS) new_max = MAX_STREAMS;
        if (new_max != g_config.max_streams) {
            g_config.max_streams = new_max;
            settings_changed = true;
            restart_required = true;
            max_streams_restart_required = true;
            log_info("Updated max_streams: %d (restart required)", new_max);
        }
    }

    // Log file
    cJSON *log_file = cJSON_GetObjectItem(settings, "log_file");
    if (log_file && cJSON_IsString(log_file)) {
        safe_strcpy(g_config.log_file, log_file->valuestring, sizeof(g_config.log_file), 0);
        settings_changed = true;
        log_info("Updated log_file: %s", g_config.log_file);
    }
    
    // Log level
    cJSON *log_level = cJSON_GetObjectItem(settings, "log_level");
    if (log_level && cJSON_IsNumber(log_level)) {
        g_config.log_level = log_level->valueint;
        set_log_level(g_config.log_level);
        settings_changed = true;
        log_info("Updated log_level: %d", g_config.log_level);
    }

    // Syslog enabled
    cJSON *syslog_enabled = cJSON_GetObjectItem(settings, "syslog_enabled");
    if (syslog_enabled && cJSON_IsBool(syslog_enabled)) {
        g_config.syslog_enabled = cJSON_IsTrue(syslog_enabled);
        settings_changed = true;
        log_info("Updated syslog_enabled: %s", g_config.syslog_enabled ? "true" : "false");
    }

    // Syslog ident
    cJSON *syslog_ident = cJSON_GetObjectItem(settings, "syslog_ident");
    if (syslog_ident && cJSON_IsString(syslog_ident)) {
        safe_strcpy(g_config.syslog_ident, syslog_ident->valuestring, sizeof(g_config.syslog_ident), 0);
        settings_changed = true;
        log_info("Updated syslog_ident: %s", g_config.syslog_ident);
    }

    // Syslog facility
    cJSON *syslog_facility = cJSON_GetObjectItem(settings, "syslog_facility");
    if (syslog_facility && cJSON_IsString(syslog_facility)) {
        const char *val = syslog_facility->valuestring;
        if (strcmp(val, "LOG_DAEMON") == 0) g_config.syslog_facility = LOG_DAEMON;
        else if (strcmp(val, "LOG_LOCAL0") == 0) g_config.syslog_facility = LOG_LOCAL0;
        else if (strcmp(val, "LOG_LOCAL1") == 0) g_config.syslog_facility = LOG_LOCAL1;
        else if (strcmp(val, "LOG_LOCAL2") == 0) g_config.syslog_facility = LOG_LOCAL2;
        else if (strcmp(val, "LOG_LOCAL3") == 0) g_config.syslog_facility = LOG_LOCAL3;
        else if (strcmp(val, "LOG_LOCAL4") == 0) g_config.syslog_facility = LOG_LOCAL4;
        else if (strcmp(val, "LOG_LOCAL5") == 0) g_config.syslog_facility = LOG_LOCAL5;
        else if (strcmp(val, "LOG_LOCAL6") == 0) g_config.syslog_facility = LOG_LOCAL6;
        else if (strcmp(val, "LOG_LOCAL7") == 0) g_config.syslog_facility = LOG_LOCAL7;
        else g_config.syslog_facility = LOG_USER;
        settings_changed = true;
        log_info("Updated syslog_facility: %d", g_config.syslog_facility);
    }

    // Buffer size
    cJSON *buffer_size = cJSON_GetObjectItem(settings, "buffer_size");
    if (buffer_size && cJSON_IsNumber(buffer_size)) {
        g_config.buffer_size = buffer_size->valueint;
        settings_changed = true;
        log_info("Updated buffer_size: %d", g_config.buffer_size);
    }
    
    // Use swap
    cJSON *use_swap = cJSON_GetObjectItem(settings, "use_swap");
    if (use_swap && cJSON_IsBool(use_swap)) {
        g_config.use_swap = cJSON_IsTrue(use_swap);
        settings_changed = true;
        log_info("Updated use_swap: %s", g_config.use_swap ? "true" : "false");
    }
    
    // Swap size
    cJSON *swap_size = cJSON_GetObjectItem(settings, "swap_size");
    if (swap_size && cJSON_IsNumber(swap_size)) {
        g_config.swap_size = (uint64_t)swap_size->valueint * 1024 * 1024; // Convert MB to bytes
        settings_changed = true;
        log_info("Updated swap_size: %llu bytes", (unsigned long long)g_config.swap_size);
    }

    // Default detection threshold
    cJSON *default_detection_threshold = cJSON_GetObjectItem(settings, "default_detection_threshold");
    if (default_detection_threshold && cJSON_IsNumber(default_detection_threshold)) {
        int value = default_detection_threshold->valueint;
        // Clamp to valid range
        if (value < 0) value = 0;
        if (value > 100) value = 100;
        g_config.default_detection_threshold = value;
        settings_changed = true;
        log_info("Updated default_detection_threshold: %d%%", g_config.default_detection_threshold);
    }

    // Pre-detection buffer (default for new streams)
    cJSON *pre_detection_buffer = cJSON_GetObjectItem(settings, "pre_detection_buffer");
    if (pre_detection_buffer && cJSON_IsNumber(pre_detection_buffer)) {
        int value = pre_detection_buffer->valueint;
        // Clamp to valid range
        if (value < 0) value = 0;
        if (value > 60) value = 60;
        g_config.default_pre_detection_buffer = value;
        settings_changed = true;
        log_info("Updated default_pre_detection_buffer: %d seconds", g_config.default_pre_detection_buffer);
    }

    // Post-detection buffer (default for new streams)
    cJSON *post_detection_buffer = cJSON_GetObjectItem(settings, "post_detection_buffer");
    if (post_detection_buffer && cJSON_IsNumber(post_detection_buffer)) {
        int value = post_detection_buffer->valueint;
        // Clamp to valid range
        if (value < 0) value = 0;
        if (value > 300) value = 300;
        g_config.default_post_detection_buffer = value;
        settings_changed = true;
        log_info("Updated default_post_detection_buffer: %d seconds", g_config.default_post_detection_buffer);
    }

    // Playback transport profile applied to newly-created streams.
    cJSON *default_playback_transport =
        cJSON_GetObjectItem(settings, "default_playback_transport");
    if (default_playback_transport) {
        if (!cJSON_IsString(default_playback_transport) ||
            !playback_transport_is_valid(default_playback_transport->valuestring)) {
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "default_playback_transport is invalid");
            return;
        }
        safe_strcpy(g_config.default_playback_transport,
                    default_playback_transport->valuestring,
                    sizeof(g_config.default_playback_transport), 0);
        settings_changed = true;
        log_info("Updated default_playback_transport: %s",
                 g_config.default_playback_transport);
    }

    // Detection grace period
    cJSON *detection_grace_period = cJSON_GetObjectItem(settings, "detection_grace_period");
    if (detection_grace_period && cJSON_IsNumber(detection_grace_period)) {
        config_set_detection_grace_period(&g_config, detection_grace_period->valueint);
        settings_changed = true;
        log_info("Updated detection_grace_period: %d seconds", g_config.detection_grace_period);
    }

    // API detection URL
    cJSON *api_detection_url = cJSON_GetObjectItem(settings, "api_detection_url");
    if (api_detection_url && cJSON_IsString(api_detection_url)) {
        safe_strcpy(g_config.api_detection_url, api_detection_url->valuestring, sizeof(g_config.api_detection_url), 0);
        settings_changed = true;
        log_info("Updated api_detection_url: %s", g_config.api_detection_url);
    }

    // API detection backend
    cJSON *api_detection_backend = cJSON_GetObjectItem(settings, "api_detection_backend");
    if (api_detection_backend && cJSON_IsString(api_detection_backend)) {
        safe_strcpy(g_config.api_detection_backend, api_detection_backend->valuestring, sizeof(g_config.api_detection_backend), 0);
        settings_changed = true;
        log_info("Updated api_detection_backend: %s", g_config.api_detection_backend);
    }

    // API detection request format (light-object-detect or doods2); validated above.
    cJSON *api_detection_format = cJSON_GetObjectItem(settings, "api_detection_format");
    if (api_detection_format && cJSON_IsString(api_detection_format) &&
        config_set_api_detection_format(&g_config, api_detection_format->valuestring)) {
        settings_changed = true;
        log_info("Updated api_detection_format: %s", g_config.api_detection_format);
    }

    // DOODS2 detector name
    cJSON *api_detection_detector_name = cJSON_GetObjectItem(settings, "api_detection_detector_name");
    if (api_detection_detector_name && cJSON_IsString(api_detection_detector_name)) {
        const char *detector_name = api_detection_detector_name->valuestring;
        safe_strcpy(g_config.api_detection_detector_name, detector_name[0] ? detector_name : "default",
                    sizeof(g_config.api_detection_detector_name), 0);
        settings_changed = true;
        log_info("Updated api_detection_detector_name: %s", g_config.api_detection_detector_name);
    }

    // In-process LiteRT (TFLite) detection engine settings
    cJSON *de_enabled = cJSON_GetObjectItem(settings, "detection_engine_enabled");
    if (de_enabled && cJSON_IsBool(de_enabled)) {
        g_config.detection_engine.enabled = cJSON_IsTrue(de_enabled);
        settings_changed = true;
        log_info("Updated detection_engine.enabled: %s",
                 g_config.detection_engine.enabled ? "true" : "false");
    }
    cJSON *de_threads = cJSON_GetObjectItem(settings, "detection_engine_threads");
    if (de_threads && cJSON_IsNumber(de_threads)) {
        config_set_detection_engine_threads(&g_config, de_threads->valueint);
        settings_changed = true;
        log_info("Updated detection_engine.num_threads: %d", g_config.detection_engine.num_threads);
    }
    cJSON *de_delegate = cJSON_GetObjectItem(settings, "detection_engine_delegate");
    if (de_delegate && cJSON_IsString(de_delegate)) {
        if (config_set_detection_engine_delegate(&g_config, de_delegate->valuestring)) {
            settings_changed = true;
            log_info("Updated detection_engine.delegate: %s", g_config.detection_engine.delegate);
        } else {
            log_warn("Ignored unknown detection_engine_delegate '%s'", de_delegate->valuestring);
        }
    }

    // go2rtc settings
    cJSON *go2rtc_enabled = cJSON_GetObjectItem(settings, "go2rtc_enabled");
    if (go2rtc_enabled && cJSON_IsBool(go2rtc_enabled)) {
        bool old_go2rtc_enabled = g_config.go2rtc_enabled;
        g_config.go2rtc_enabled = cJSON_IsTrue(go2rtc_enabled);
        settings_changed = true;
        log_info("Updated go2rtc_enabled: %s", g_config.go2rtc_enabled ? "true" : "false");

        // If go2rtc_enabled changed, we need to start/stop go2rtc
        if (old_go2rtc_enabled != g_config.go2rtc_enabled) {
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = g_config.go2rtc_enabled;
            log_info("go2rtc_enabled setting changed from %s to %s",
                    old_go2rtc_enabled ? "true" : "false",
                    g_config.go2rtc_enabled ? "true" : "false");
        }
    }

    cJSON *direct_playback = cJSON_GetObjectItem(settings, "go2rtc_direct_playback");
    if (cJSON_IsBool(direct_playback) &&
        g_config.go2rtc_direct_playback != cJSON_IsTrue(direct_playback)) {
        g_config.go2rtc_direct_playback = cJSON_IsTrue(direct_playback);
        settings_changed = true;
        go2rtc_config_changed = true;
        go2rtc_becoming_enabled = g_config.go2rtc_enabled;
    }

    cJSON *direct_playback_demo = cJSON_GetObjectItem(settings, "go2rtc_direct_playback_demo");
    if (cJSON_IsBool(direct_playback_demo) &&
        g_config.go2rtc_direct_playback_demo != cJSON_IsTrue(direct_playback_demo)) {
        g_config.go2rtc_direct_playback_demo = cJSON_IsTrue(direct_playback_demo);
        settings_changed = true;
    }

    cJSON *go2rtc_binary_path = cJSON_GetObjectItem(settings, "go2rtc_binary_path");
    if (go2rtc_binary_path && cJSON_IsString(go2rtc_binary_path)) {
        safe_strcpy(g_config.go2rtc_binary_path, go2rtc_binary_path->valuestring, sizeof(g_config.go2rtc_binary_path), 0);
        settings_changed = true;
        log_info("Updated go2rtc_binary_path: %s", g_config.go2rtc_binary_path);
    }

    cJSON *go2rtc_config_dir = cJSON_GetObjectItem(settings, "go2rtc_config_dir");
    if (go2rtc_config_dir && cJSON_IsString(go2rtc_config_dir)) {
        safe_strcpy(g_config.go2rtc_config_dir, go2rtc_config_dir->valuestring, sizeof(g_config.go2rtc_config_dir), 0);
        settings_changed = true;
        log_info("Updated go2rtc_config_dir: %s", g_config.go2rtc_config_dir);
    }

    cJSON *go2rtc_api_port = cJSON_GetObjectItem(settings, "go2rtc_api_port");
    if (go2rtc_api_port && cJSON_IsNumber(go2rtc_api_port)) {
        g_config.go2rtc_api_port = go2rtc_api_port->valueint;
        settings_changed = true;
        log_info("Updated go2rtc_api_port: %d", g_config.go2rtc_api_port);
    }

    cJSON *go2rtc_rtsp_port = cJSON_GetObjectItem(settings, "go2rtc_rtsp_port");
    if (go2rtc_rtsp_port && cJSON_IsNumber(go2rtc_rtsp_port)) {
        g_config.go2rtc_rtsp_port = go2rtc_rtsp_port->valueint;
        settings_changed = true;
        log_info("Updated go2rtc_rtsp_port: %d", g_config.go2rtc_rtsp_port);
    }

    cJSON *go2rtc_webrtc_enabled = cJSON_GetObjectItem(settings, "go2rtc_webrtc_enabled");
    if (go2rtc_webrtc_enabled && cJSON_IsBool(go2rtc_webrtc_enabled)) {
        g_config.go2rtc_webrtc_enabled = cJSON_IsTrue(go2rtc_webrtc_enabled);
        settings_changed = true;
        log_info("Updated go2rtc_webrtc_enabled: %s", g_config.go2rtc_webrtc_enabled ? "true" : "false");
    }

    cJSON *go2rtc_webrtc_listen_port = cJSON_GetObjectItem(settings, "go2rtc_webrtc_listen_port");
    if (go2rtc_webrtc_listen_port && cJSON_IsNumber(go2rtc_webrtc_listen_port)) {
        g_config.go2rtc_webrtc_listen_port = go2rtc_webrtc_listen_port->valueint;
        settings_changed = true;
        log_info("Updated go2rtc_webrtc_listen_port: %d", g_config.go2rtc_webrtc_listen_port);
    }

    cJSON *webrtc_connection_timeout_ms = cJSON_GetObjectItem(settings, "webrtc_connection_timeout_ms");
    if (webrtc_connection_timeout_ms && cJSON_IsNumber(webrtc_connection_timeout_ms)) {
        int v = webrtc_connection_timeout_ms->valueint;
        if (v < 1000) v = 1000;  // Minimum 1s to avoid unusable UI
        g_config.webrtc_connection_timeout_ms = v;
        settings_changed = true;
        log_info("Updated webrtc_connection_timeout_ms: %d", g_config.webrtc_connection_timeout_ms);
    }

    cJSON *webrtc_ice_recovery_timeout_ms = cJSON_GetObjectItem(settings, "webrtc_ice_recovery_timeout_ms");
    if (webrtc_ice_recovery_timeout_ms && cJSON_IsNumber(webrtc_ice_recovery_timeout_ms)) {
        int v = webrtc_ice_recovery_timeout_ms->valueint;
        if (v < 0) v = 0;
        g_config.webrtc_ice_recovery_timeout_ms = v;
        settings_changed = true;
        log_info("Updated webrtc_ice_recovery_timeout_ms: %d", g_config.webrtc_ice_recovery_timeout_ms);
    }

    cJSON *go2rtc_stun_enabled = cJSON_GetObjectItem(settings, "go2rtc_stun_enabled");
    if (go2rtc_stun_enabled && cJSON_IsBool(go2rtc_stun_enabled)) {
        g_config.go2rtc_stun_enabled = cJSON_IsTrue(go2rtc_stun_enabled);
        settings_changed = true;
        log_info("Updated go2rtc_stun_enabled: %s", g_config.go2rtc_stun_enabled ? "true" : "false");
    }

    cJSON *go2rtc_stun_server = cJSON_GetObjectItem(settings, "go2rtc_stun_server");
    if (go2rtc_stun_server && cJSON_IsString(go2rtc_stun_server)) {
        safe_strcpy(g_config.go2rtc_stun_server, go2rtc_stun_server->valuestring, sizeof(g_config.go2rtc_stun_server), 0);
        settings_changed = true;
        log_info("Updated go2rtc_stun_server: %s", g_config.go2rtc_stun_server);
    }

    cJSON *go2rtc_external_ip = cJSON_GetObjectItem(settings, "go2rtc_external_ip");
    if (go2rtc_external_ip && cJSON_IsString(go2rtc_external_ip)) {
        char candidates[GO2RTC_MAX_EXTERNAL_CANDIDATES][GO2RTC_CANDIDATE_SIZE];
        if (strlen(go2rtc_external_ip->valuestring) >= sizeof(g_config.go2rtc_external_ip) ||
            go2rtc_parse_external_candidates(go2rtc_external_ip->valuestring, 8555, candidates,
                                             GO2RTC_MAX_EXTERNAL_CANDIDATES) < 0) {
            log_warn("Rejected invalid go2rtc_external_ip setting");
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "Invalid go2rtc_external_ip: expected up to 8 comma-separated IPs or hostnames "
                "(optionally :port), '*' for auto-detect, or stun[:port]; "
                "configure STUN servers in the STUN/ICE server settings");
            return;
        }
        safe_strcpy(g_config.go2rtc_external_ip, go2rtc_external_ip->valuestring, sizeof(g_config.go2rtc_external_ip), 0);
        settings_changed = true;
        log_info("Updated go2rtc_external_ip: %s", g_config.go2rtc_external_ip);
    }

    cJSON *go2rtc_ice_servers = cJSON_GetObjectItem(settings, "go2rtc_ice_servers");
    if (go2rtc_ice_servers && cJSON_IsString(go2rtc_ice_servers)) {
        safe_strcpy(g_config.go2rtc_ice_servers, go2rtc_ice_servers->valuestring, sizeof(g_config.go2rtc_ice_servers), 0);
        settings_changed = true;
        log_info("Updated go2rtc_ice_servers: %s", g_config.go2rtc_ice_servers);
    }

    cJSON *go2rtc_force_native_hls = cJSON_GetObjectItem(settings, "go2rtc_force_native_hls");
    if (go2rtc_force_native_hls && cJSON_IsBool(go2rtc_force_native_hls)) {
        g_config.go2rtc_force_native_hls = cJSON_IsTrue(go2rtc_force_native_hls);
        settings_changed = true;
        log_info("Updated go2rtc_force_native_hls: %s", g_config.go2rtc_force_native_hls ? "true" : "false");
    }

    // go2rtc global config override (stored in system_settings).
    // Cap at 64 KiB - 1 byte; this is large enough for ffmpeg templates and
    // HomeKit blocks while still bounding the blob SQLite must page for the
    // singleton settings row.
    cJSON *go2rtc_config_override = cJSON_GetObjectItem(settings, "go2rtc_config_override");
    if (go2rtc_config_override && cJSON_IsString(go2rtc_config_override)) {
        size_t override_len = strlen(go2rtc_config_override->valuestring);
        if (override_len >= 65536) {
            log_error("go2rtc_config_override too long (%zu bytes, max 65535)", override_len);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 413,
                "go2rtc_config_override exceeds 65535 byte limit");
            return;
        }

        /* Run the same validator the dedicated /api/settings/go2rtc/validate
         * endpoint uses.  Reject invalid YAML and duplicate top-level keys
         * with HTTP 400 carrying the structured result, so the UI can render
         * the error inline.  When libyaml is unavailable (valid==-1), skip
         * the gate — the runtime will still get the original parse error
         * from go2rtc itself. */
        yaml_validation_result_t vr;
        yaml_validate_go2rtc_override(go2rtc_config_override->valuestring,
                                       override_len, &vr);
        if (vr.valid == 0) {
            log_warn("Rejecting go2rtc_config_override: %s", vr.err_message);
            cJSON *result = go2rtc_validation_result_to_json(&vr);
            cJSON_Delete(settings);
            if (!result) {
                http_response_set_json_error(res, 500, "Out of memory");
                return;
            }
            char *result_str = cJSON_PrintUnformatted(result);
            cJSON_Delete(result);
            if (!result_str) {
                http_response_set_json_error(res, 500, "Out of memory");
                return;
            }
            http_response_set_json(res, 400, result_str);
            free(result_str);
            return;
        }

        if (db_set_system_setting("go2rtc_config_override", go2rtc_config_override->valuestring) != 0) {
            log_error("Failed to save go2rtc_config_override to system_settings");
        } else {
            log_info("Updated go2rtc_config_override (%zu bytes)", override_len);
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = g_config.go2rtc_enabled;
            /* T4b — a successful save clears any active quarantine so the
             * new value gets a clean shot at startup. */
            go2rtc_process_clear_override_quarantine();
        }
    }

    // MQTT enabled
    cJSON *mqtt_enabled = cJSON_GetObjectItem(settings, "mqtt_enabled");
    if (mqtt_enabled && cJSON_IsBool(mqtt_enabled)) {
        g_config.mqtt_enabled = cJSON_IsTrue(mqtt_enabled);
        settings_changed = true;
        log_info("Updated mqtt_enabled: %s", g_config.mqtt_enabled ? "true" : "false");
    }

    // MQTT broker host
    cJSON *mqtt_broker_host = cJSON_GetObjectItem(settings, "mqtt_broker_host");
    if (mqtt_broker_host && cJSON_IsString(mqtt_broker_host)) {
        safe_strcpy(g_config.mqtt_broker_host, mqtt_broker_host->valuestring, sizeof(g_config.mqtt_broker_host), 0);
        settings_changed = true;
        log_info("Updated mqtt_broker_host: %s", g_config.mqtt_broker_host);
    }

    // MQTT broker port
    cJSON *mqtt_broker_port = cJSON_GetObjectItem(settings, "mqtt_broker_port");
    if (mqtt_broker_port && cJSON_IsNumber(mqtt_broker_port)) {
        g_config.mqtt_broker_port = mqtt_broker_port->valueint;
        settings_changed = true;
        log_info("Updated mqtt_broker_port: %d", g_config.mqtt_broker_port);
    }

    // MQTT username
    cJSON *mqtt_username = cJSON_GetObjectItem(settings, "mqtt_username");
    if (mqtt_username && cJSON_IsString(mqtt_username)) {
        safe_strcpy(g_config.mqtt_username, mqtt_username->valuestring, sizeof(g_config.mqtt_username), 0);
        settings_changed = true;
        log_info("Updated mqtt_username: %s", g_config.mqtt_username);
    }

    // MQTT password (only update if not masked)
    cJSON *mqtt_password = cJSON_GetObjectItem(settings, "mqtt_password");
    if (mqtt_password && cJSON_IsString(mqtt_password) && strcmp(mqtt_password->valuestring, "********") != 0) {
        safe_strcpy(g_config.mqtt_password, mqtt_password->valuestring, sizeof(g_config.mqtt_password), 0);
        settings_changed = true;
        log_info("Updated mqtt_password");
    }

    // MQTT client ID
    cJSON *mqtt_client_id = cJSON_GetObjectItem(settings, "mqtt_client_id");
    if (mqtt_client_id && cJSON_IsString(mqtt_client_id)) {
        safe_strcpy(g_config.mqtt_client_id, mqtt_client_id->valuestring, sizeof(g_config.mqtt_client_id), 0);
        settings_changed = true;
        log_info("Updated mqtt_client_id: %s", g_config.mqtt_client_id);
    }

    // MQTT topic prefix
    cJSON *mqtt_topic_prefix = cJSON_GetObjectItem(settings, "mqtt_topic_prefix");
    if (mqtt_topic_prefix && cJSON_IsString(mqtt_topic_prefix)) {
        safe_strcpy(g_config.mqtt_topic_prefix, mqtt_topic_prefix->valuestring, sizeof(g_config.mqtt_topic_prefix), 0);
        settings_changed = true;
        log_info("Updated mqtt_topic_prefix: %s", g_config.mqtt_topic_prefix);
    }

    // MQTT TLS enabled
    cJSON *mqtt_tls_enabled = cJSON_GetObjectItem(settings, "mqtt_tls_enabled");
    if (mqtt_tls_enabled && cJSON_IsBool(mqtt_tls_enabled)) {
        g_config.mqtt_tls_enabled = cJSON_IsTrue(mqtt_tls_enabled);
        settings_changed = true;
        log_info("Updated mqtt_tls_enabled: %s", g_config.mqtt_tls_enabled ? "true" : "false");
    }

    // MQTT keepalive
    cJSON *mqtt_keepalive = cJSON_GetObjectItem(settings, "mqtt_keepalive");
    if (mqtt_keepalive && cJSON_IsNumber(mqtt_keepalive)) {
        g_config.mqtt_keepalive = mqtt_keepalive->valueint;
        settings_changed = true;
        log_info("Updated mqtt_keepalive: %d", g_config.mqtt_keepalive);
    }

    // MQTT QoS
    cJSON *mqtt_qos = cJSON_GetObjectItem(settings, "mqtt_qos");
    if (mqtt_qos && cJSON_IsNumber(mqtt_qos)) {
        int qos = mqtt_qos->valueint;
        if (qos < 0) qos = 0;
        if (qos > 2) qos = 2;
        g_config.mqtt_qos = qos;
        settings_changed = true;
        log_info("Updated mqtt_qos: %d", g_config.mqtt_qos);
    }

    // MQTT retain
    cJSON *mqtt_retain = cJSON_GetObjectItem(settings, "mqtt_retain");
    if (mqtt_retain && cJSON_IsBool(mqtt_retain)) {
        g_config.mqtt_retain = cJSON_IsTrue(mqtt_retain);
        settings_changed = true;
        log_info("Updated mqtt_retain: %s", g_config.mqtt_retain ? "true" : "false");
    }

    // MQTT HA discovery enabled
    cJSON *mqtt_ha_discovery = cJSON_GetObjectItem(settings, "mqtt_ha_discovery");
    if (mqtt_ha_discovery && cJSON_IsBool(mqtt_ha_discovery)) {
        g_config.mqtt_ha_discovery = cJSON_IsTrue(mqtt_ha_discovery);
        settings_changed = true;
        log_info("Updated mqtt_ha_discovery: %s", g_config.mqtt_ha_discovery ? "true" : "false");
    }

    // MQTT HA discovery prefix
    cJSON *mqtt_ha_discovery_prefix = cJSON_GetObjectItem(settings, "mqtt_ha_discovery_prefix");
    if (mqtt_ha_discovery_prefix && cJSON_IsString(mqtt_ha_discovery_prefix)) {
        safe_strcpy(g_config.mqtt_ha_discovery_prefix, mqtt_ha_discovery_prefix->valuestring, sizeof(g_config.mqtt_ha_discovery_prefix), 0);
        settings_changed = true;
        log_info("Updated mqtt_ha_discovery_prefix: %s", g_config.mqtt_ha_discovery_prefix);
    }

    // MQTT HA snapshot interval
    cJSON *mqtt_ha_snapshot_interval = cJSON_GetObjectItem(settings, "mqtt_ha_snapshot_interval");
    if (mqtt_ha_snapshot_interval && cJSON_IsNumber(mqtt_ha_snapshot_interval)) {
        int interval = mqtt_ha_snapshot_interval->valueint;
        if (interval < 0) interval = 0;
        if (interval > 300) interval = 300;
        g_config.mqtt_ha_snapshot_interval = interval;
        settings_changed = true;
        log_info("Updated mqtt_ha_snapshot_interval: %d", g_config.mqtt_ha_snapshot_interval);
    }

    // Detect if any MQTT setting actually changed
    if (old_mqtt_enabled != g_config.mqtt_enabled ||
        strcmp(old_mqtt_broker_host, g_config.mqtt_broker_host) != 0 ||
        old_mqtt_broker_port != g_config.mqtt_broker_port ||
        strcmp(old_mqtt_username, g_config.mqtt_username) != 0 ||
        strcmp(old_mqtt_password, g_config.mqtt_password) != 0 ||
        strcmp(old_mqtt_client_id, g_config.mqtt_client_id) != 0 ||
        strcmp(old_mqtt_topic_prefix, g_config.mqtt_topic_prefix) != 0 ||
        old_mqtt_tls_enabled != g_config.mqtt_tls_enabled ||
        old_mqtt_keepalive != g_config.mqtt_keepalive ||
        old_mqtt_qos != g_config.mqtt_qos ||
        old_mqtt_retain != g_config.mqtt_retain ||
        old_mqtt_ha_discovery != g_config.mqtt_ha_discovery ||
        strcmp(old_mqtt_ha_discovery_prefix, g_config.mqtt_ha_discovery_prefix) != 0 ||
        old_mqtt_ha_snapshot_interval != g_config.mqtt_ha_snapshot_interval) {
        mqtt_config_changed = true;
        log_info("MQTT settings changed, will reinitialize MQTT client");
    }

    // TURN server settings for WebRTC relay
    // Changes to TURN settings require go2rtc restart to regenerate config
    cJSON *turn_enabled = cJSON_GetObjectItem(settings, "turn_enabled");
    if (turn_enabled && cJSON_IsBool(turn_enabled)) {
        bool old_turn_enabled = g_config.turn_enabled;
        g_config.turn_enabled = cJSON_IsTrue(turn_enabled);
        settings_changed = true;
        log_info("Updated turn_enabled: %s", g_config.turn_enabled ? "true" : "false");
        if (old_turn_enabled != g_config.turn_enabled && g_config.go2rtc_enabled) {
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = true;  // Restart go2rtc to apply new TURN config
            log_info("TURN enabled setting changed, will restart go2rtc");
        }
    }

    cJSON *turn_server_url = cJSON_GetObjectItem(settings, "turn_server_url");
    if (turn_server_url && cJSON_IsString(turn_server_url)) {
        char old_turn_server_url[256];
        safe_strcpy(old_turn_server_url, g_config.turn_server_url, sizeof(old_turn_server_url), 0);
        safe_strcpy(g_config.turn_server_url, turn_server_url->valuestring, sizeof(g_config.turn_server_url), 0);
        settings_changed = true;
        log_info("Updated turn_server_url: %s", g_config.turn_server_url);
        if (strcmp(old_turn_server_url, g_config.turn_server_url) != 0 && g_config.go2rtc_enabled && g_config.turn_enabled) {
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = true;  // Restart go2rtc to apply new TURN config
            log_info("TURN server URL changed, will restart go2rtc");
        }
    }

    cJSON *turn_username = cJSON_GetObjectItem(settings, "turn_username");
    if (turn_username && cJSON_IsString(turn_username)) {
        char old_turn_username[128];
        safe_strcpy(old_turn_username, g_config.turn_username, sizeof(old_turn_username), 0);
        safe_strcpy(g_config.turn_username, turn_username->valuestring, sizeof(g_config.turn_username), 0);
        settings_changed = true;
        log_info("Updated turn_username: %s", g_config.turn_username);
        if (strcmp(old_turn_username, g_config.turn_username) != 0 && g_config.go2rtc_enabled && g_config.turn_enabled) {
            go2rtc_config_changed = true;
            go2rtc_becoming_enabled = true;  // Restart go2rtc to apply new TURN config
            log_info("TURN username changed, will restart go2rtc");
        }
    }

    cJSON *turn_password = cJSON_GetObjectItem(settings, "turn_password");
    if (turn_password && cJSON_IsString(turn_password)) {
        // Only update if not the masked value
        if (strcmp(turn_password->valuestring, "********") != 0) {
            char old_turn_password[128];
            safe_strcpy(old_turn_password, g_config.turn_password, sizeof(old_turn_password), 0);
            safe_strcpy(g_config.turn_password, turn_password->valuestring, sizeof(g_config.turn_password), 0);
            settings_changed = true;
            log_info("Updated turn_password");
            if (strcmp(old_turn_password, g_config.turn_password) != 0 && g_config.go2rtc_enabled && g_config.turn_enabled) {
                go2rtc_config_changed = true;
                go2rtc_becoming_enabled = true;  // Restart go2rtc to apply new TURN config
                log_info("TURN password changed, will restart go2rtc");
            }
        }
    }

    // ONVIF discovery enabled
    cJSON *onvif_discovery_enabled = cJSON_GetObjectItem(settings, "onvif_discovery_enabled");
    if (onvif_discovery_enabled && cJSON_IsBool(onvif_discovery_enabled)) {
        g_config.onvif_discovery_enabled = cJSON_IsTrue(onvif_discovery_enabled);
        settings_changed = true;
        log_info("Updated onvif_discovery_enabled: %s", g_config.onvif_discovery_enabled ? "true" : "false");
    }

    // ONVIF discovery interval
    cJSON *onvif_discovery_interval = cJSON_GetObjectItem(settings, "onvif_discovery_interval");
    if (onvif_discovery_interval && cJSON_IsNumber(onvif_discovery_interval)) {
        int value = onvif_discovery_interval->valueint;
        if (value < 30) value = 30;
        if (value > 3600) value = 3600;
        g_config.onvif_discovery_interval = value;
        settings_changed = true;
        log_info("Updated onvif_discovery_interval: %d", g_config.onvif_discovery_interval);
    }

    // ONVIF discovery network
    cJSON *onvif_discovery_network = cJSON_GetObjectItem(settings, "onvif_discovery_network");
    if (onvif_discovery_network && cJSON_IsString(onvif_discovery_network)) {
        safe_strcpy(g_config.onvif_discovery_network, onvif_discovery_network->valuestring, sizeof(g_config.onvif_discovery_network), 0);
        settings_changed = true;
        log_info("Updated onvif_discovery_network: %s", g_config.onvif_discovery_network);
    }

    cJSON *db_backup_interval_minutes = cJSON_GetObjectItem(settings, "db_backup_interval_minutes");
    if (db_backup_interval_minutes && cJSON_IsNumber(db_backup_interval_minutes)) {
        int value = db_backup_interval_minutes->valueint;
        if (value < 0) value = 0;
        g_config.db_backup_interval_minutes = value;
        settings_changed = true;
        log_info("Updated db_backup_interval_minutes: %d", g_config.db_backup_interval_minutes);
    }

    cJSON *db_backup_retention_count = cJSON_GetObjectItem(settings, "db_backup_retention_count");
    if (db_backup_retention_count && cJSON_IsNumber(db_backup_retention_count)) {
        int value = db_backup_retention_count->valueint;
        if (value < 0) value = 0;
        g_config.db_backup_retention_count = value;
        settings_changed = true;
        log_info("Updated db_backup_retention_count: %d", g_config.db_backup_retention_count);
    }

    cJSON *db_backup_verify = cJSON_GetObjectItem(settings, "db_backup_verify");
    if (db_backup_verify && cJSON_IsString(db_backup_verify)) {
        const char *mode = db_backup_verify->valuestring;
        int value;
        if (strcasecmp(mode, "full") == 0) {
            value = DB_BACKUP_VERIFY_FULL;
        } else if (strcasecmp(mode, "quick") == 0) {
            value = DB_BACKUP_VERIFY_QUICK;
        } else if (strcasecmp(mode, "off") == 0) {
            value = DB_BACKUP_VERIFY_OFF;
        } else {
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "Invalid db_backup_verify: expected \"full\", \"quick\" or \"off\"");
            return;
        }
        if (value != g_config.db_backup_verify) {
            g_config.db_backup_verify = value;
            settings_changed = true;
            log_info("Updated db_backup_verify: %s", mode);
        }
    }

    cJSON *db_post_backup_script = cJSON_GetObjectItem(settings, "db_post_backup_script");
    if (db_post_backup_script && cJSON_IsString(db_post_backup_script)) {
        const char *script_path = db_post_backup_script->valuestring;
        if (script_path[0] != '\0' && !is_safe_storage_path(script_path)) {
            log_warn("Rejected unsafe db_post_backup_script: %s", script_path);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 400,
                "Invalid db_post_backup_script: must be an absolute path without shell metacharacters");
            return;
        }

        safe_strcpy(g_config.db_post_backup_script, script_path, sizeof(g_config.db_post_backup_script), 0);
        settings_changed = true;
        log_info("Updated db_post_backup_script: %s",
                 g_config.db_post_backup_script[0] ? g_config.db_post_backup_script : "(disabled)");
    }

    // Database path
    cJSON *db_path = cJSON_GetObjectItem(settings, "db_path");
    if (db_path && cJSON_IsString(db_path) && 
        strcmp(g_config.db_path, db_path->valuestring) != 0) {
        
        char old_db_path[MAX_PATH_LENGTH];
        safe_strcpy(old_db_path, g_config.db_path, sizeof(old_db_path), 0);
        
        // Update the config with the new path
        safe_strcpy(g_config.db_path, db_path->valuestring, sizeof(g_config.db_path), 0);
        settings_changed = true;
        log_info("Database path changed from %s to %s", old_db_path, g_config.db_path);
        
        // First, stop all HLS streams explicitly to ensure they're properly shut down
        log_info("Stopping all HLS streams before changing database path...");
        
        // Get a list of all active streams on the heap; MAX_STREAMS entries
        // would make this unsafe on the stack.
        char (*active_streams)[MAX_STREAM_NAME] = calloc(g_config.max_streams, MAX_STREAM_NAME);
        if (!active_streams) {
            log_error("handle_post_settings: out of memory for active_streams");
            cJSON_Delete(settings);
            http_response_set_json_error(res, 500, "Internal error");
            return;
        }
        int active_stream_count = 0;

        log_info("Scanning for active streams...");
        for (int i = 0; i < g_config.max_streams; i++) {
            log_info("Checking stream slot %d: name='%s', enabled=%d", 
                    i, g_config.streams[i].name, g_config.streams[i].enabled);
            
            if (g_config.streams[i].name[0] != '\0') {
                // Explicitly stop HLS streaming for all streams, even if they're not enabled
                log_info("Explicitly stopping HLS streaming for stream: %s", g_config.streams[i].name);
                stream_stop_hls(g_config.streams[i].name);
                
                // Only add enabled streams to the active list
                if (g_config.streams[i].enabled) {
                    // Copy the stream name for later use
                    safe_strcpy(active_streams[active_stream_count], g_config.streams[i].name, MAX_STREAM_NAME, 0);
                    log_info("Added active stream %d: %s", active_stream_count, active_streams[active_stream_count]);
                    active_stream_count++;
                    
                    // Stop the stream
                    log_info("Stopping stream: %s", g_config.streams[i].name);
                    
                    // Get the stream handle
                    stream_handle_t stream = get_stream_by_name(g_config.streams[i].name);
                    if (stream) {
                        // Stop the stream
                        if (stop_stream(stream) == 0) {
                            log_info("Stream stopped: %s", g_config.streams[i].name);
                        } else {
                            log_warn("Failed to stop stream: %s", g_config.streams[i].name);
                        }
                    } else {
                        log_warn("Failed to get stream handle for: %s", g_config.streams[i].name);
                    }
                }
            }
        }
        
        log_info("Found %d active streams", active_stream_count);
        
        // Wait a bit to ensure all streams are fully stopped
        log_info("Waiting for streams to fully stop...");
        sleep(2);
        
        // We need to restart the database and stream manager
        log_info("Shutting down stream manager to change database path...");
        shutdown_stream_manager();

        // Persist any audit summaries buffered against the database we are
        // about to close: audit_log_decision_modes_init() below reallocates
        // the summary table from scratch on whichever database ends up live,
        // and would otherwise silently drop pending counts.
        audit_log_flush_summaries(false);

        log_info("Shutting down database...");
        shutdown_database();

        log_info("Initializing database with new path: %s", g_config.db_path);
        if (init_database(g_config.db_path) != 0) {
            log_error("Failed to initialize database with new path, reverting to old path");

            // Revert to the old path
            safe_strcpy(g_config.db_path, old_db_path, sizeof(g_config.db_path), 0);

            // Try to reinitialize with the old path
            if (init_database(g_config.db_path) != 0) {
                log_error("Failed to reinitialize database with old path, database may be unavailable");
            } else {
                log_info("Successfully reinitialized database with old path");
                // Reload decision modes (and reallocate a fresh summary
                // table) against the database that is actually live again.
                audit_log_decision_modes_init();
            }

            // Reinitialize stream manager
            if (init_stream_manager(g_config.max_streams) != 0) {
                log_error("Failed to reinitialize stream manager");
            } else {
                log_info("Successfully reinitialized stream manager");
            }

            // Send error response
            free(active_streams);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 500, "Failed to initialize database with new path");
            return;
        }

        // Reload decision modes (and reallocate a fresh summary table) from
        // the newly active database; the in-memory copies otherwise still
        // belong to the database this handler just closed.
        audit_log_decision_modes_init();

        log_info("Reinitializing stream manager...");
        if (init_stream_manager(g_config.max_streams) != 0) {
            log_error("Failed to reinitialize stream manager");

            // Send error response
            free(active_streams);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 500, "Failed to reinitialize stream manager");
            return;
        }
        
        // Restart streams from configuration
        log_info("Restarting streams from configuration...");
        
        // Restart all streams that were previously active
        log_info("Active stream count: %d", active_stream_count);
        for (int i = 0; i < active_stream_count; i++) {
            log_info("Processing active stream %d: %s", i, active_streams[i]);
            log_info("Restarting stream: %s", active_streams[i]);
            
            // Get the stream handle
            stream_handle_t stream = get_stream_by_name(active_streams[i]);
            if (stream) {
                // Get the stream configuration
                stream_config_t config;
                if (get_stream_config(stream, &config) != 0) {
                    log_error("Failed to get stream configuration for %s", active_streams[i]);
                    continue;
                }
                
                // Start the stream
                if (start_stream(stream) == 0) {
                    log_info("Stream restarted: %s", active_streams[i]);
                    
                    // Explicitly start HLS streaming if enabled
                    if (config.streaming_enabled) {
                        log_info("Starting HLS streaming for stream: %s", active_streams[i]);
                        
                        // Try multiple times to start HLS streaming
                        bool hls_started = false;
                        for (int retry = 0; retry < 3 && !hls_started; retry++) {
                            if (retry > 0) {
                                log_info("Retry %d starting HLS streaming for stream: %s", retry, active_streams[i]);
                                // Wait a bit before retrying
                                usleep(500000); // 500ms
                            }
                            
                            if (stream_start_hls(active_streams[i]) == 0) {
                                log_info("HLS streaming started for stream: %s", active_streams[i]);
                                hls_started = true;
                            } else {
                                log_warn("Failed to start HLS streaming for stream: %s (attempt %d/3)", 
                                        active_streams[i], retry + 1);
                            }
                        }
                        
                        if (!hls_started) {
                            log_error("Failed to start HLS streaming for stream: %s after multiple attempts", 
                                    active_streams[i]);
                        }
                    }
                } else {
                    log_warn("Failed to restart stream: %s", active_streams[i]);
                }
            } else {
                log_warn("Failed to get stream handle for: %s", active_streams[i]);
                
                // Try to find the stream configuration in the global config
                const stream_config_t *config = NULL;
                for (int j = 0; j < g_config.max_streams; j++) {
                    if (strcmp(g_config.streams[j].name, active_streams[i]) == 0) {
                        config = &g_config.streams[j];
                        break;
                    }
                }
                
                if (config) {
                    // Try to add the stream first
                    stream = add_stream(config);
                    if (stream) {
                        log_info("Added stream: %s", active_streams[i]);
                        
                        // Start the stream
                        if (start_stream(stream) == 0) {
                            log_info("Stream started: %s", active_streams[i]);
                            
                            // Explicitly start HLS streaming if enabled
                            if (config->streaming_enabled) {
                                log_info("Starting HLS streaming for stream: %s", active_streams[i]);
                                
                                // Try multiple times to start HLS streaming
                                bool hls_started = false;
                                for (int retry = 0; retry < 3 && !hls_started; retry++) {
                                    if (retry > 0) {
                                        log_info("Retry %d starting HLS streaming for stream: %s", retry, active_streams[i]);
                                        // Wait a bit before retrying
                                        usleep(500000); // 500ms
                                    }
                                    
                                    if (stream_start_hls(active_streams[i]) == 0) {
                                        log_info("HLS streaming started for stream: %s", active_streams[i]);
                                        hls_started = true;
                                    } else {
                                        log_warn("Failed to start HLS streaming for stream: %s (attempt %d/3)", 
                                                active_streams[i], retry + 1);
                                    }
                                }
                                
                                if (!hls_started) {
                                    log_error("Failed to start HLS streaming for stream: %s after multiple attempts", 
                                            active_streams[i]);
                                }
                            }
                        } else {
                            log_warn("Failed to start stream: %s", active_streams[i]);
                        }
                    } else {
                        log_error("Failed to add stream: %s", active_streams[i]);
                    }
                } else {
                    log_error("Failed to find configuration for stream: %s", active_streams[i]);
                }
            }
        }
        
        // Wait a bit to ensure all streams have time to start
        log_info("Waiting for streams to fully start...");
        sleep(2);
        
        // Force restart all HLS streams to ensure they're properly started
        log_info("Force restarting all HLS streams to ensure they're properly started...");
        for (int i = 0; i < active_stream_count; i++) {
            log_info("Force restarting HLS for active stream %d: %s", i, active_streams[i]);
            
            // Get the stream handle
            stream_handle_t stream = get_stream_by_name(active_streams[i]);
            if (stream) {
                // Get the stream configuration
                stream_config_t config;
                if (get_stream_config(stream, &config) != 0) {
                    log_error("Failed to get stream configuration for %s", active_streams[i]);
                    continue;
                }
                
                // Explicitly restart HLS streaming if enabled
                if (config.streaming_enabled) {
                    log_info("Force restarting HLS streaming for stream: %s", active_streams[i]);
                    
                    // First stop the HLS stream
                    if (stream_stop_hls(active_streams[i]) != 0) {
                        log_warn("Failed to stop HLS stream for restart: %s", active_streams[i]);
                    }

                    // Wait a bit to ensure the stream is fully stopped
                    usleep(500000); // 500ms

                    // Start the HLS stream again
                    if (stream_start_hls(active_streams[i]) == 0) {
                        log_info("HLS streaming force restarted for stream: %s", active_streams[i]);
                    } else {
                        log_warn("Failed to force restart HLS streaming for stream: %s", active_streams[i]);
                    }
                } else {
                    log_warn("Streaming not enabled for stream: %s", active_streams[i]);
                }
            } else {
                log_warn("Failed to get stream handle for force restart: %s", active_streams[i]);
            }
        }
        
        // Always start all streams from the database after changing the database path
        log_info("Starting all streams from the database after changing database path...");
        
        // Get all stream configurations from the database (heap-allocated)
        stream_config_t *db_streams = calloc(g_config.max_streams, sizeof(stream_config_t));
        if (!db_streams) {
            log_error("handle_post_settings: out of memory for db_streams");
            free(active_streams);
            cJSON_Delete(settings);
            http_response_set_json_error(res, 500, "Internal error");
            return;
        }
        int count = get_all_stream_configs(db_streams, g_config.max_streams);
        
        if (count > 0) {
            log_info("Found %d streams in the database", count);
            
            // Start each stream
            for (int i = 0; i < count; i++) {
                if (db_streams[i].name[0] != '\0' && db_streams[i].enabled) {
                    log_info("Starting stream from database: %s (streaming_enabled=%d)", 
                            db_streams[i].name, db_streams[i].streaming_enabled);
                    
                    // Add the stream
                    stream_handle_t stream = add_stream(&db_streams[i]);
                    if (stream) {
                        log_info("Added stream from database: %s", db_streams[i].name);
                        
                        // Start the stream
                        if (start_stream(stream) == 0) {
                            log_info("Started stream from database: %s", db_streams[i].name);
                            
                            // Explicitly start HLS streaming if enabled
                            if (db_streams[i].streaming_enabled) {
                                log_info("Starting HLS streaming for database stream: %s", db_streams[i].name);
                                
                                // Try multiple times to start HLS streaming
                                bool hls_started = false;
                                for (int retry = 0; retry < 3 && !hls_started; retry++) {
                                    if (retry > 0) {
                                        log_info("Retry %d starting HLS streaming for database stream: %s", 
                                                retry, db_streams[i].name);
                                        // Wait a bit before retrying
                                        usleep(500000); // 500ms
                                    }
                                    
                                    if (stream_start_hls(db_streams[i].name) == 0) {
                                        log_info("HLS streaming started for database stream: %s", db_streams[i].name);
                                        hls_started = true;
                                    } else {
                                        log_warn("Failed to start HLS streaming for database stream: %s (attempt %d/3)", 
                                                db_streams[i].name, retry + 1);
                                    }
                                }
                                
                                if (!hls_started) {
                                    log_error("Failed to start HLS streaming for database stream: %s after multiple attempts", 
                                            db_streams[i].name);
                                }
                            } else {
                                log_warn("HLS streaming not enabled for database stream: %s", db_streams[i].name);
                            }
                        } else {
                            log_warn("Failed to start stream from database: %s", db_streams[i].name);
                        }
                    } else {
                        log_error("Failed to add stream from database: %s", db_streams[i].name);
                    }
                }
            }
            
            // Wait a bit to ensure all streams have time to start
            log_info("Waiting for database streams to fully start...");
            sleep(2);
            
            // Force restart all HLS streams to ensure they're properly started
            log_info("Force restarting all HLS streams from database to ensure they're properly started...");
            for (int i = 0; i < count; i++) {
                if (db_streams[i].name[0] != '\0' && db_streams[i].enabled && db_streams[i].streaming_enabled) {
                    log_info("Force restarting HLS for database stream: %s", db_streams[i].name);
                    
                    // First stop the HLS stream
                    if (stream_stop_hls(db_streams[i].name) != 0) {
                        log_warn("Failed to stop HLS stream for restart: %s", db_streams[i].name);
                    }

                    // Wait a bit to ensure the stream is fully stopped
                    usleep(500000); // 500ms

                    // Start the HLS stream again
                    if (stream_start_hls(db_streams[i].name) == 0) {
                        log_info("HLS streaming force restarted for database stream: %s", db_streams[i].name);
                    } else {
                        log_warn("Failed to force restart HLS streaming for database stream: %s", db_streams[i].name);
                    }
                }
            }
        } else {
            log_warn("No streams found in the database");
        }
        free(db_streams);
        free(active_streams);

        log_info("Database path changed successfully");
    }

        // Health settings are staged as one complete policy after every other
        // request validation path above. Nothing active changes on a bad
        // scalar, partial override, wrong unit, or invalid threshold order.
        system_health_policy_t health_candidate;
        system_health_policy_settings_t prior_health_settings = g_config.health;
        char *health_canonical = NULL;
        bool persist_health_overrides = false;
        char health_error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH];
        int health_update = prepare_health_policy_update(
            settings, &health_candidate, &health_canonical,
            &persist_health_overrides, health_error);
        if (health_update < 0) {
            cJSON_Delete(settings);
            http_response_set_json_error(
                res, health_update == -1 ? 400 : 500, health_error);
            return;
        }
        if (health_update == 1) {
            g_config.health = health_candidate.settings;
            settings_changed = true;
        }

        // Save settings if changed
        if (settings_changed) {
            // Use the loaded config path - save_config will handle this automatically
            const char* config_path = get_loaded_config_path();
            log_info("Saving configuration to file: %s", config_path ? config_path : "default path");
            
            // Print the current database path to verify it's set correctly
            log_info("Current database path before saving: %s", g_config.db_path);
            
            // Save to the specific config file path if available
            int save_result;
            if (config_path) {
                save_result = save_config(&g_config, config_path);
            } else {
                save_result = save_config(&g_config, NULL);
            }
            
            if (save_result != 0) {
                if (health_update == 1) g_config.health = prior_health_settings;
                free(health_canonical);
                log_error("Failed to save configuration, error code: %d", save_result);
                cJSON_Delete(settings);
                http_response_set_json_error(res, 500, "Failed to save configuration");
                return;
            }
            
            log_info("Configuration saved successfully");

            if (health_update == 1) {
                char *previous_overrides = NULL;
                size_t previous_overrides_length = 0;
                int previous_result = 1;
                if (persist_health_overrides) {
                    previous_result = db_get_system_setting_alloc(
                        SYSTEM_HEALTH_OVERRIDES_SETTING_KEY,
                        &previous_overrides, &previous_overrides_length);
                    (void)previous_overrides_length;
                    if (previous_result < 0 || db_set_system_setting(
                            SYSTEM_HEALTH_OVERRIDES_SETTING_KEY,
                            health_canonical) != 0) {
                        free(previous_overrides);
                        g_config.health = prior_health_settings;
                        (void)save_config(&g_config, config_path);
                        free(health_canonical);
                        cJSON_Delete(settings);
                        http_response_set_json_error(
                            res, 500, "Failed to persist health overrides");
                        return;
                    }
                }
                if (system_health_policy_replace(&health_candidate,
                                                 health_error) != 0) {
                    if (persist_health_overrides) {
                        db_set_system_setting(
                            SYSTEM_HEALTH_OVERRIDES_SETTING_KEY,
                            previous_result == 0 && previous_overrides
                                ? previous_overrides
                                : "{\"version\":1,\"conditions\":[]}");
                    }
                    free(previous_overrides);
                    g_config.health = prior_health_settings;
                    (void)save_config(&g_config, config_path);
                    free(health_canonical);
                    cJSON_Delete(settings);
                    http_response_set_json_error(
                        res, 500, "Failed to activate health policy");
                    return;
                }
                free(previous_overrides);
            }

            // Do NOT re-read the config from disk here. Every setting above is
            // already applied to g_config in place and persisted by
            // save_config(), so reloading is redundant — and was dangerous: it
            // ran load_default_config(), which free()s the global config.streams
            // array on this libuv worker thread while the main thread is reading
            // config.streams[...] (a use-after-free; ASan caught it in
            // stop_detection_stream_reader). Settings that need more than an
            // in-memory update (e.g. max_streams) already set restart_required
            // and take effect on the next restart.

        } else {
            log_info("No settings changed");
        }
        free(health_canonical);

        // Dispatch go2rtc and MQTT background workers outside settings_changed
        // so that DB-backed overrides (go2rtc_config_override in system_settings)
        // trigger a restart even when no g_config field changed.

        // If go2rtc-related settings changed, spawn background thread
        // to handle start/stop (avoids blocking the API response for 5-15+ seconds)
        if (go2rtc_config_changed) {
            go2rtc_settings_task_t *task = calloc(1, sizeof(go2rtc_settings_task_t));
            if (task) {
                task->becoming_enabled = go2rtc_becoming_enabled;

                pthread_t thread_id;
                pthread_attr_t attr;
                pthread_attr_init(&attr);
                pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

                if (pthread_create(&thread_id, &attr,
                                   (void *(*)(void *))go2rtc_settings_worker, task) != 0) {
                    log_error("Failed to create go2rtc settings worker thread");
                    free(task);
                } else {
                    log_info("go2rtc settings change dispatched to background thread (becoming_%s)",
                             go2rtc_becoming_enabled ? "enabled" : "disabled");
                }
                pthread_attr_destroy(&attr);
            } else {
                log_error("Failed to allocate go2rtc settings task");
            }
        }

        // If MQTT-related settings changed, spawn background thread
        // to handle cleanup + reinit (avoids blocking the API response)
        if (mqtt_config_changed) {
            mqtt_settings_task_t *task = calloc(1, sizeof(mqtt_settings_task_t));
            if (task) {
                task->mqtt_now_enabled = g_config.mqtt_enabled;

                pthread_t thread_id;
                pthread_attr_t attr;
                pthread_attr_init(&attr);
                pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

                if (pthread_create(&thread_id, &attr,
                                   mqtt_settings_worker, task) != 0) {
                    log_error("Failed to create MQTT settings worker thread");
                    free(task);
                } else {
                    log_info("MQTT settings change dispatched to background thread");
                }
                pthread_attr_destroy(&attr);
            } else {
                log_error("Failed to allocate MQTT settings task");
            }
        }
    
    // Clean up
    cJSON_Delete(settings);
    
    // Create success response using cJSON
    cJSON *success = cJSON_CreateObject();
    if (!success) {
        log_error("Failed to create success JSON object");
        http_response_set_json_error(res, 500, "Failed to create success JSON");
        return;
    }
    
    cJSON_AddBoolToObject(success, "success", true);
    cJSON_AddBoolToObject(success, "restart_required", restart_required);

    if (restart_required) {
        if (web_thread_pool_restart_required && max_streams_restart_required) {
            cJSON_AddStringToObject(success, "restart_required_message",
                                    "Worker thread pool size and Max Streams were saved, but LightNVR must be restarted before the new runtime capacity takes effect.");
        } else if (web_thread_pool_restart_required) {
            cJSON_AddStringToObject(success, "restart_required_message",
                                    "Worker thread pool size was saved, but LightNVR must be restarted before the new thread pool takes effect.");
        } else if (max_streams_restart_required) {
            cJSON_AddStringToObject(success, "restart_required_message",
                                    "Max Streams was saved, but LightNVR must be restarted before the new camera capacity takes effect.");
        }
    }
    
    // Convert to string
    char *json_str = cJSON_PrintUnformatted(success);
    if (!json_str) {
        log_error("Failed to convert success JSON to string");
        cJSON_Delete(success);
        http_response_set_json_error(res, 500, "Failed to convert success JSON to string");
        return;
    }
    
    // Send response
    http_response_set_json(res, 200, json_str);
    
    // Clean up
    free(json_str);
    cJSON_Delete(success);
    
    log_info("Successfully handled POST /api/settings request");
}
