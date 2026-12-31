/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stddef.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <libgen.h>
#include <ctype.h>
#include <limits.h>
#include <syslog.h>
#include <pthread.h>
#include <stdatomic.h>
#include <math.h>

#include "ini.h"
#include "core/config.h"
#include "core/logger.h"
#include "core/path_utils.h"
#include "database/database_manager.h"
#include "utils/strings.h"
#include "utils/secrets_crypto.h"

// Global configuration variable
config_t g_config;

// Serialize full load operations (including loaded-path snapshot/rollback).
static pthread_mutex_t config_load_mutex = PTHREAD_MUTEX_INITIALIZER;
// Serialize stream save operations from snapshot acquisition through commit.
static pthread_mutex_t stream_save_mutex = PTHREAD_MUTEX_INITIALIZER;

static bool contains_unsupported_ini_credential_chars(const char *value,
                                                       size_t capacity) {
    if (!value || capacity == 0) return true;

    size_t len = strnlen(value, capacity);
    if (len == capacity) return true;
    if (len > 0) {
        if (isspace((unsigned char)value[0]) ||
            isspace((unsigned char)value[len - 1])) {
            return true;
        }
    }

    for (const unsigned char *p = (const unsigned char *)value;
         p < (const unsigned char *)value + len; ++p) {
        if (*p == '\n' || *p == '\r' || *p == ';' || *p == '#') {
            return true;
        }
    }

    return false;
}

static unsigned long stream_name_hash(const char *name) {
    const unsigned char *s = (const unsigned char *)name;
    unsigned long h = 5381UL;
    while (*s) h = ((h << 5) + h) + *s++;
    return h;
}

static int stream_name_index_slot(const stream_config_t *streams,
                                  const int *name_index_slots,
                                  int name_index_size,
                                  const char *name) {
    int slot = (int)(stream_name_hash(name) & (unsigned long)(name_index_size - 1));
    while (name_index_slots[slot] != -1) {
        int idx = name_index_slots[slot];
        if (strcmp(streams[idx].name, name) == 0) break;
        slot = (slot + 1) & (name_index_size - 1);
    }
    return slot;
}

// Also protects whole-config copies from racing with live option updates.
static pthread_mutex_t mp4_faststart_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t config_in_place_mutex = PTHREAD_MUTEX_INITIALIZER;

bool config_get_mp4_faststart(const config_t *config) {
    pthread_mutex_lock(&mp4_faststart_mutex);
    bool enabled = config->mp4_faststart;
    pthread_mutex_unlock(&mp4_faststart_mutex);
    return enabled;
}

void config_set_mp4_faststart(config_t *config, bool enabled) {
    pthread_mutex_lock(&mp4_faststart_mutex);
    config->mp4_faststart = enabled;
    pthread_mutex_unlock(&mp4_faststart_mutex);
}

bool config_copy(config_t *destination, const config_t *source) {
    if (!destination || !source) return false;
    if (destination == source) return true;
    pthread_mutex_lock(&mp4_faststart_mutex);
    stream_config_t *copy = NULL;
    if (source->streams) {
        if (source->max_streams <= 0 || source->max_streams > MAX_STREAMS ||
            (size_t)source->max_streams > SIZE_MAX / sizeof(*copy)) {
            log_error("config_copy: invalid stream capacity %d", source->max_streams);
            pthread_mutex_unlock(&mp4_faststart_mutex);
            return false;
        }
        size_t bytes = (size_t)source->max_streams * sizeof(*copy);
        if (destination->streams && destination->streams != source->streams &&
            destination->max_streams == source->max_streams) {
            copy = destination->streams;
        } else {
            copy = malloc(bytes);
            if (!copy) {
                log_error("config_copy: could not allocate %zu stream bytes", bytes);
                pthread_mutex_unlock(&mp4_faststart_mutex);
                return false;
            }
        }
        memcpy(copy, source->streams, bytes);
    }
    stream_config_t *old_streams = destination->streams;
    memcpy(destination, source, sizeof(*destination));
    destination->streams = copy;
    if (old_streams != copy && old_streams != source->streams) free(old_streams);
    pthread_mutex_unlock(&mp4_faststart_mutex);
    return true;
}

bool playback_transport_is_valid(const char *value) {
    if (!value) return false;
    static const char *const valid_values[] = {
        "auto", "webrtc_only", "mse_only", "hls_only",
        "webrtc_then_mse", "mse_then_hls"
    };
    for (size_t i = 0; i < sizeof(valid_values) / sizeof(valid_values[0]); i++) {
        if (strcmp(value, valid_values[i]) == 0) return true;
    }
    return false;
}

/**
 * Safe integer conversion from string using strtol.
 * Returns the converted value, or fallback on failure (empty string, non-numeric, overflow).
 * This replaces atoi() to satisfy cert-err34-c.
 */
static int safe_atoi(const char *str, int fallback) {
    if (!str || !*str) return fallback;

    int parsed = 0;
    char *end = NULL;
    errno = 0;
    long val = strtol(str, &end, 10);
    if (end == str) {
        return fallback;
    }

    while (*end != '\0' && isspace((unsigned char)*end)) {
        end++;
    }

    if (*end != '\0' || errno == ERANGE || val < INT_MIN || val > INT_MAX) {
        return fallback;
    }

    parsed = (int)val;
    return parsed;
}

static bool parse_bool_strict(const char *value, bool *result) {
    if (!value || !result) return false;
    if (strcasecmp(value, "true") == 0 || strcmp(value, "1") == 0 ||
        strcasecmp(value, "yes") == 0 || strcasecmp(value, "on") == 0) {
        *result = true;
        return true;
    }
    if (strcasecmp(value, "false") == 0 || strcmp(value, "0") == 0 ||
        strcasecmp(value, "no") == 0 || strcasecmp(value, "off") == 0) {
        *result = false;
        return true;
    }
    return false;
}

// ============================================================================
// Environment Variable Override Support
// ============================================================================
// This allows LIGHTNVR_ prefixed environment variables to override config
// values that are not already set in the config file. This is particularly
// useful for container deployments where settings like TURN server credentials
// can be injected via environment variables.
//
// Environment variable naming convention:
//   LIGHTNVR_<SECTION>_<SETTING>
// Examples:
//   LIGHTNVR_TURN_ENABLED=true
//   LIGHTNVR_TURN_SERVER_URL=turn:example.com:3478
//   LIGHTNVR_TURN_USERNAME=myuser
//   LIGHTNVR_TURN_PASSWORD=mypassword
//   LIGHTNVR_WEB_PORT=8080
//   LIGHTNVR_GO2RTC_STUN_ENABLED=true
// ============================================================================

// Configuration field types
typedef enum {
    CONFIG_TYPE_BOOL,
    CONFIG_TYPE_INT,
    CONFIG_TYPE_STRING
} config_field_type_t;

// Environment variable to config field mapping entry
typedef struct {
    const char *env_name;           // Environment variable name (without LIGHTNVR_ prefix)
    config_field_type_t type;       // Field type
    size_t offset;                  // Offset in config_t structure
    size_t size;                    // Size of string fields (0 for non-strings)
    const char *default_str_value;  // Default string value to check against (NULL for non-strings or empty check)
    int default_int_value;          // Default int value to check against
    bool default_bool_value;        // Default bool value to check against
} env_config_mapping_t;

// Helper macro to calculate offset in config_t
#define CONFIG_OFFSET(field) offsetof(config_t, field)

// Environment variable mappings - add new mappings here as needed
static const env_config_mapping_t env_config_mappings[] = {
    // TURN server settings (primary use case for provisioning)
    {"TURN_ENABLED",       CONFIG_TYPE_BOOL,   CONFIG_OFFSET(turn_enabled),       0,   NULL, 0, false},
    {"TURN_SERVER_URL",    CONFIG_TYPE_STRING, CONFIG_OFFSET(turn_server_url),    256, "",   0, false},
    {"TURN_USERNAME",      CONFIG_TYPE_STRING, CONFIG_OFFSET(turn_username),      64,  "",   0, false},
    {"TURN_PASSWORD",      CONFIG_TYPE_STRING, CONFIG_OFFSET(turn_password),      64,  "",   0, false},

    // go2rtc WebRTC settings
    {"GO2RTC_DIRECT_PLAYBACK", CONFIG_TYPE_BOOL, CONFIG_OFFSET(go2rtc_direct_playback), 0, NULL, 0, false},
    {"GO2RTC_DIRECT_PLAYBACK_DEMO", CONFIG_TYPE_BOOL, CONFIG_OFFSET(go2rtc_direct_playback_demo), 0, NULL, 0, false},
    {"GO2RTC_PLAYBACK_HTTP_PORT", CONFIG_TYPE_INT, CONFIG_OFFSET(go2rtc_playback_http_port), 0, NULL, 1985, false},
    {"GO2RTC_PLAYBACK_RTSP_PORT", CONFIG_TYPE_INT, CONFIG_OFFSET(go2rtc_playback_rtsp_port), 0, NULL, 8556, false},
    {"GO2RTC_ENABLED",         CONFIG_TYPE_BOOL,   CONFIG_OFFSET(go2rtc_enabled),           0,   NULL, 0, true},
    {"GO2RTC_WEBRTC_ENABLED",  CONFIG_TYPE_BOOL,   CONFIG_OFFSET(go2rtc_webrtc_enabled),    0,   NULL, 0, true},
    {"GO2RTC_STUN_ENABLED",    CONFIG_TYPE_BOOL,   CONFIG_OFFSET(go2rtc_stun_enabled),      0,   NULL, 0, true},
    {"GO2RTC_STUN_SERVER",     CONFIG_TYPE_STRING, CONFIG_OFFSET(go2rtc_stun_server),       256, "stun.l.google.com:19302", 0, false},
    {"GO2RTC_EXTERNAL_IP",     CONFIG_TYPE_STRING, CONFIG_OFFSET(go2rtc_external_ip),       256,  "",   0, false},
    {"GO2RTC_ICE_SERVERS",     CONFIG_TYPE_STRING, CONFIG_OFFSET(go2rtc_ice_servers),       512, "",   0, false},
    {"GO2RTC_WEBRTC_LISTEN_PORT", CONFIG_TYPE_INT, CONFIG_OFFSET(go2rtc_webrtc_listen_port), 0,  NULL, 8555, false},
    {"WEBRTC_CONNECTION_TIMEOUT_MS", CONFIG_TYPE_INT, CONFIG_OFFSET(webrtc_connection_timeout_ms),   0, NULL, 30000, false},
    {"WEBRTC_ICE_RECOVERY_TIMEOUT_MS", CONFIG_TYPE_INT, CONFIG_OFFSET(webrtc_ice_recovery_timeout_ms), 0, NULL, 5000, false},

    // Web server settings
    {"WEB_PORT",           CONFIG_TYPE_INT,    CONFIG_OFFSET(web_port),           0,   NULL, 8080, false},
    {"WEB_BIND_IP",        CONFIG_TYPE_STRING, CONFIG_OFFSET(web_bind_ip),        32,  "0.0.0.0", 0, false},
    {"WEB_SSL_ENABLED",    CONFIG_TYPE_BOOL,   CONFIG_OFFSET(web_ssl_enabled),    0,   NULL, 0, false},
    {"WEB_SSL_CERT_PATH",  CONFIG_TYPE_STRING, CONFIG_OFFSET(web_ssl_cert_path),  MAX_PATH_LENGTH, "", 0, false},
    {"WEB_SSL_KEY_PATH",   CONFIG_TYPE_STRING, CONFIG_OFFSET(web_ssl_key_path),   MAX_PATH_LENGTH, "", 0, false},
    {"WEB_AUTH_ENABLED",   CONFIG_TYPE_BOOL,   CONFIG_OFFSET(web_auth_enabled),   0,   NULL, 0, true},
    {"WEB_USERNAME",       CONFIG_TYPE_STRING, CONFIG_OFFSET(web_username),       32,  "admin", 0, false},
    {"WEB_TRUSTED_PROXY_CIDRS", CONFIG_TYPE_STRING, CONFIG_OFFSET(trusted_proxy_cidrs), WEB_TRUSTED_PROXY_CIDRS_MAX, "", 0, false},
    {"DEMO_MODE",          CONFIG_TYPE_BOOL,   CONFIG_OFFSET(demo_mode),          0,   NULL, 0, false},
    {"AUDIO_DISABLED",     CONFIG_TYPE_BOOL,   CONFIG_OFFSET(audio_disabled),     0,   NULL, 0, false},

    // General settings
    {"LOG_LEVEL",          CONFIG_TYPE_INT,    CONFIG_OFFSET(log_level),          0,   NULL, 2, false},

    // Storage settings
    {"STORAGE_PATH",       CONFIG_TYPE_STRING, CONFIG_OFFSET(storage_path),       MAX_PATH_LENGTH, "/var/lib/lightnvr/data/recordings", 0, false},
    {"RETENTION_DAYS",     CONFIG_TYPE_INT,    CONFIG_OFFSET(retention_days),     0,   NULL, 30, false},

    // Database settings
    {"DB_PATH",            CONFIG_TYPE_STRING, CONFIG_OFFSET(db_path),            MAX_PATH_LENGTH, "/var/lib/lightnvr/data/database/lightnvr.db", 0, false},
    {"DB_BACKUP_INTERVAL_MINUTES", CONFIG_TYPE_INT, CONFIG_OFFSET(db_backup_interval_minutes), 0, NULL, 0, false},
    {"DB_BACKUP_RETENTION_COUNT",  CONFIG_TYPE_INT, CONFIG_OFFSET(db_backup_retention_count),  0, NULL, 6, false},
    {"DB_POST_BACKUP_SCRIPT",      CONFIG_TYPE_STRING, CONFIG_OFFSET(db_post_backup_script),    MAX_PATH_LENGTH, "", 0, false},
    {"DB_STARTUP_CHECK",           CONFIG_TYPE_INT, CONFIG_OFFSET(db_startup_check),           0, NULL, DB_STARTUP_CHECK_OFF, false},
    {"DB_BACKUP_VERIFY",           CONFIG_TYPE_INT, CONFIG_OFFSET(db_backup_verify),           0, NULL, DB_BACKUP_VERIFY_FULL, false},

    // Sentinel to mark end of array
    {NULL, CONFIG_TYPE_BOOL, 0, 0, NULL, 0, false}
};

// Helper function to parse boolean environment variable value
static bool parse_env_bool(const char *value) {
    if (!value) return false;
    return (strcasecmp(value, "true") == 0 ||
            strcasecmp(value, "1") == 0 ||
            strcasecmp(value, "yes") == 0 ||
            strcasecmp(value, "on") == 0);
}

#define ENV_MAPPING_COUNT (sizeof(env_config_mappings) / sizeof(env_config_mappings[0]) - 1)

/**
 * Apply environment variable overrides to configuration
 * This function reads LIGHTNVR_ prefixed environment variables and applies
 * them only to config options that are absent from the INI file.
 *
 * The logic ensures that:
 * 1. Values explicitly present in the config file are NOT overridden
 * 2. Values not present in the config file CAN be overridden by env vars
 * 3. This allows container deployments to inject settings via env vars
 *
 * @param config Pointer to config structure to modify
 * @param ini_present Per-mapping presence flags indicating whether each
 *                    option was explicitly present in the INI file
 */
static void apply_env_overrides(config_t *config, const bool ini_present[ENV_MAPPING_COUNT]) {
    if (!config) return;

    log_info("Checking for LIGHTNVR_ environment variable overrides");

    for (int i = 0; env_config_mappings[i].env_name != NULL; i++) {
        const env_config_mapping_t *mapping = &env_config_mappings[i];

        // Build the full environment variable name
        char env_name[128];
        snprintf(env_name, sizeof(env_name), "LIGHTNVR_%s", mapping->env_name);

        // Get the environment variable value
        const char *env_value = getenv(env_name);
        if (!env_value) {
            continue; // Environment variable not set
        }

        // Get pointer to the config field
        void *field_ptr = (char *)config + mapping->offset;

        // Apply env override only if option was absent from INI.
        bool is_default = !ini_present[i];

        if (!is_default) {
            log_debug("Config field for %s already set, skipping env override", env_name);
            continue;
        }

        // Apply the environment variable value
        switch (mapping->type) {
            case CONFIG_TYPE_BOOL: {
                bool *bool_ptr = (bool *)field_ptr;
                bool new_value;
                if (!parse_bool_strict(env_value, &new_value)) {
                    log_warn("Invalid boolean for %s: '%s'; keeping existing value %s",
                             env_name, env_value, *bool_ptr ? "true" : "false");
                    break;
                }
                *bool_ptr = new_value;
                log_info("Applied env override: %s=%s (bool: %s)",
                         env_name, env_value, new_value ? "true" : "false");
                break;
            }
            case CONFIG_TYPE_INT: {
                int *int_ptr = (int *)field_ptr;
                char *endptr;
                int new_value;
                errno = 0;
                long parsed = strtol(env_value, &endptr, 10);

                // Preserve endptr from strtol to reliably detect "no conversion"
                char *parse_end = endptr;
                while (*parse_end != '\0' && isspace((unsigned char)*parse_end)) { // NOLINT(clang-analyzer-security.ArrayBound)
                    parse_end++;
                }

                if (endptr == env_value || *parse_end != '\0' ||
                    errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX) {
                    // Invalid or out-of-range integer: keep existing/default value
                    log_warn("Invalid integer for %s: '%s'; keeping existing value %d",
                                env_name, env_value, *int_ptr);
                    break;
                }

                new_value = (int)parsed;
                if (strcmp(mapping->env_name, "WEB_PORT") == 0 &&
                    (new_value <= 0 || new_value > 65535)) {
                    log_warn("Invalid web port for %s: '%s'; keeping existing value %d",
                             env_name, env_value, *int_ptr);
                    break;
                }
                if (strcmp(mapping->env_name, "WEBRTC_CONNECTION_TIMEOUT_MS") == 0 &&
                    new_value < 1000) {
                    log_warn("Invalid WebRTC connection timeout for %s: '%s'; "
                             "minimum is 1000 ms; keeping existing value %d",
                             env_name, env_value, *int_ptr);
                    break;
                }
                if (strcmp(mapping->env_name, "WEBRTC_ICE_RECOVERY_TIMEOUT_MS") == 0 &&
                    new_value < 0) {
                    log_warn("Invalid WebRTC ICE recovery timeout for %s: '%s'; "
                             "minimum is 0 ms; keeping existing value %d",
                             env_name, env_value, *int_ptr);
                    break;
                }
                if (strcmp(mapping->env_name, "GO2RTC_WEBRTC_LISTEN_PORT") == 0 &&
                    (new_value < 0 || new_value > 65535)) {
                    log_warn("Invalid go2rtc WebRTC listen port for %s: '%s'; "
                             "must be between 0 and 65535; keeping existing value %d",
                             env_name, env_value, *int_ptr);
                    break;
                }
                *int_ptr = new_value;

                log_info("Applied env override: %s=%s (int: %d)",
                         env_name, env_value, new_value);
                break;
            }
            case CONFIG_TYPE_STRING: {
                char *str_ptr = (char *)field_ptr;
                bool is_sensitive = (strstr(mapping->env_name, "PASSWORD") != NULL ||
                                     strstr(mapping->env_name, "SECRET") != NULL ||
                                     strstr(mapping->env_name, "ICE_SERVERS") != NULL);
                size_t env_len = strnlen(env_value, mapping->size);
                if (env_len >= mapping->size) {
                    if (is_sensitive) {
                        log_warn("Oversized value for %s rejected: exceeds max length %zu",
                                 env_name, mapping->size - 1);
                    } else {
                        log_warn("Oversized value for %s rejected: '%s' exceeds max length %zu",
                                 env_name, env_value, mapping->size - 1);
                    }
                    break;
                }
                safe_strcpy(str_ptr, env_value, mapping->size, 0);
                // Log with masked value for sensitive fields
                if (is_sensitive) {
                    log_info("Applied env override: %s=*** (string, masked)",
                             env_name);
                } else {
                    log_info("Applied env override: %s=%s (string)",
                             env_name, env_value);
                }
                break;
            }
        }
    }
}

static void init_stream_config_defaults(stream_config_t *stream) {
    memset(stream, 0, sizeof(*stream));
    stream->detection_based_recording = false;
    stream->detection_model[0] = '\0';
    stream->detection_interval = 10; // Check every 10 seconds
    stream->detection_threshold = 0.5f; // 50% confidence threshold
    stream->pre_detection_buffer = 5; // 5 seconds before detection
    stream->post_detection_buffer = 10; // 10 seconds after detection
    stream->detection_api_url[0] = '\0'; // Empty = use global config
    safe_strcpy(stream->detection_object_filter, "none", sizeof(stream->detection_object_filter), 0);
    stream->streaming_enabled = true; // Enable streaming by default
    stream->record_audio = false; // Disable audio recording by default

    // Tiered retention defaults
    stream->tier_critical_multiplier = 3.0;
    stream->tier_important_multiplier = 2.0;
    stream->tier_ephemeral_multiplier = 0.25;
    stream->storage_priority = 5;

    // INT_01 observation evidence is off by default (contract section 13)
    stream->observation_evidence_enabled = false;
    stream->observation_labels[0] = '\0';
    stream->observation_max_age_days = OBSERVATION_DEFAULT_MAX_AGE_DAYS;
    stream->observation_max_bytes = OBSERVATION_DEFAULT_MAX_BYTES;
}

int config_reset_stream_slots(config_t *config) {
    if (!config) return -1;

    pthread_mutex_lock(&mp4_faststart_mutex);

    if (!config->streams ||
        config->max_streams <= 0 || config->max_streams > MAX_STREAMS) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        return -1;
    }

    for (int i = 0; i < config->max_streams; i++) {
        init_stream_config_defaults(&config->streams[i]);
    }

    pthread_mutex_unlock(&mp4_faststart_mutex);
    return 0;
}

// Default configuration values
void load_default_config(config_t *config) {
    if (!config) return;

    pthread_mutex_lock(&mp4_faststart_mutex);

    // Free any existing dynamic streams array before zeroing the struct
    if (config->streams) {
        free(config->streams);
        config->streams = NULL;
    }

    // Clear the structure
    memset(config, 0, sizeof(config_t));

    // --- Runtime stream limit ---
    config->max_streams = DEFAULT_MAX_STREAMS; // overridden by [streams] max_streams in INI
    config->streams = calloc(config->max_streams, sizeof(stream_config_t));
    if (!config->streams) {
        // Fatal: we can't run without a streams array. Caller will detect NULL.
        log_error("load_default_config: failed to allocate streams array");
        pthread_mutex_unlock(&mp4_faststart_mutex);
        return;
    }

    // --- Web thread pool default: 2x online CPUs, clamped [2, 128] ---
    {
        long sc_cores = sysconf(_SC_NPROCESSORS_ONLN);
        int num_cores;

        if (sc_cores == -1) {
            // sysconf failed; log and fall back to a reasonable default.
            log_error("load_default_config: sysconf(_SC_NPROCESSORS_ONLN) failed, using default web thread pool size");
            num_cores = 0;
        } else if (sc_cores > INT_MAX) {
            // Extremely unlikely, but guard against overflow when casting.
            num_cores = INT_MAX;
        } else {
            num_cores = (int)sc_cores;
        }

        // Bound to useful range before multiplying to avoid signed overflow UB.
        if (num_cores > 64) num_cores = 64;

        config->web_thread_pool_size = (num_cores > 0) ? (num_cores * 2) : 8;
        if (config->web_thread_pool_size < 2)   config->web_thread_pool_size = 2;
        if (config->web_thread_pool_size > 128) config->web_thread_pool_size = 128;
    }
    
    // General settings
    safe_strcpy(config->pid_file, "/var/run/lightnvr/lightnvr.pid", MAX_PATH_LENGTH, 0);
    safe_strcpy(config->log_file, "/var/log/lightnvr/lightnvr.log", MAX_PATH_LENGTH, 0);
    config->log_level = LOG_LEVEL_INFO;

    // Syslog settings
    config->syslog_enabled = false;
    safe_strcpy(config->syslog_ident, "lightnvr", sizeof(config->syslog_ident), 0);
    config->syslog_facility = LOG_USER;

    // Storage settings
    safe_strcpy(config->storage_path, "/var/lib/lightnvr/data/recordings", MAX_PATH_LENGTH, 0);
    config->storage_path_hls[0] = '\0'; // Empty by default, will use storage_path if not specified
    config->max_storage_size = 0; // 0 means unlimited
    config->retention_days = 30;
    config->auto_delete_oldest = true;
    config->mp4_faststart = true; // mp4_faststart_mutex is already held.

    // Capacity-based retention: keep 10% of the volume free by default so the
    // disk is self-bounding even when retention_days exceeds what fits.
    config->storage_min_free_pct = 10;
    config->storage_pressure_warning_pct = 20.0;
    config->storage_pressure_critical_pct = 10.0;
    config->storage_pressure_emergency_pct = 5.0;

    // Thumbnail/grid view settings
    config->generate_thumbnails = true;
    config->thumbnails_per_recording = 3;

    // MP4 recording settings
    config->record_mp4_directly = false;
    safe_strcpy(config->mp4_storage_path, "/var/lib/lightnvr/data/recordings/mp4", sizeof(config->mp4_storage_path), 0);
    safe_strcpy(config->mp4_directory_format, "year_month_day",
                sizeof(config->mp4_directory_format), 0);
    config->mp4_segment_duration = 900; // 15 minutes
    config->mp4_retention_days = 30;

    // Models settings
    safe_strcpy(config->models_path, "/var/lib/lightnvr/data/models", MAX_PATH_LENGTH, 0);
    
    // API detection settings
    safe_strcpy(config->api_detection_url, "http://localhost:8000/api/v1/detect", MAX_URL_LENGTH, 0);
    safe_strcpy(config->api_detection_backend, "onnx", 32, 0); // Default to ONNX backend
    safe_strcpy(config->api_detection_format, API_DETECTION_FORMAT_NAME_LIGHT_OBJECT_DETECT,
                sizeof(config->api_detection_format), 0);
    safe_strcpy(config->api_detection_detector_name, "default",
                sizeof(config->api_detection_detector_name), 0);

    // Global detection defaults
    config->default_detection_threshold = 50;  // 50% confidence threshold
    config->default_pre_detection_buffer = 5;   // 5 seconds before detection
    config->default_post_detection_buffer = 10; // 10 seconds after detection
    config->playback_detection_limit = DEFAULT_PLAYBACK_DETECTION_LIMIT;
    config->detection_grace_period = 2;         // 2 seconds grace before post-buffer
    safe_strcpy(config->default_playback_transport, "auto",
                sizeof(config->default_playback_transport), 0);

    // In-process LiteRT detection engine defaults
    config->detection_engine.enabled = false;
    config->detection_engine.num_threads = 1;
    safe_strcpy(config->detection_engine.delegate, "xnnpack", 16, 0);

    // Database settings
    safe_strcpy(config->db_path, "/var/lib/lightnvr/data/database/lightnvr.db", MAX_PATH_LENGTH, 0);
    /* Full runtime backups are opt-in.  Large, continuously-written NVR
     * databases can otherwise create substantial periodic I/O and page-cache
     * pressure.  Initial and clean-shutdown backups remain enabled. */
    config->db_backup_interval_minutes = 0;
    config->db_backup_retention_count = 6;
    config->db_post_backup_script[0] = '\0';
    config->db_startup_check = DB_STARTUP_CHECK_OFF;
    config->db_backup_verify = DB_BACKUP_VERIFY_FULL;
    
    // Web server settings
    config->web_port = 8080;
    safe_strcpy(config->web_bind_ip, "0.0.0.0", 32, 0);
    safe_strcpy(config->web_root, "/var/lib/lightnvr/www", MAX_PATH_LENGTH, 0);
    config->web_ssl_enabled = false;
    config->web_ssl_cert_path[0] = '\0';
    config->web_ssl_key_path[0] = '\0';
    config->web_auth_enabled = true;
    safe_strcpy(config->web_username, "admin", 32, 0);
    // Blank means bootstrap admin/admin; db_auth_init requires first-login replacement.
    config->web_password[0] = '\0';
    config->audio_disabled = false;  // Audio is allowed by default
    config->auto_disabled = false;   // Auto view is enabled by default
    config->webrtc_disabled = false; // WebRTC is enabled by default
    config->hls_disabled = false;    // HLS is enabled by default (#397)
    config->mse_disabled = false;    // MSE is enabled by default (#397)
    config->auth_timeout_hours = 24; // Default session idle timeout: 24 hours
    config->auth_absolute_timeout_hours = 168; // Default absolute session lifetime: 7 days
    config->trusted_device_days = 30; // Default trusted-device lifetime: 30 days
    config->trusted_proxy_cidrs[0] = '\0';
    config->demo_mode = false; // Demo mode disabled by default

    // Security settings
    config->force_mfa_on_login = false;           // Force MFA disabled by default
    config->login_rate_limit_enabled = true;       // Rate limiting enabled by default
    config->login_rate_limit_max_attempts = 5;     // 5 attempts before lockout
    config->login_rate_limit_window_seconds = 300; // 5 minute window
    safe_strcpy(config->secrets_key_file, "/etc/lightnvr/secrets.key",
                sizeof(config->secrets_key_file), 0);
    config->secrets_decrypt_on_start = false;

    // Web optimization settings
    config->web_compression_enabled = true;
    config->web_use_minified_assets = true;
    config->web_cache_max_age_html = 3600;        // 1 hour for HTML
    config->web_cache_max_age_css = 604800;       // 1 week for CSS
    config->web_cache_max_age_js = 604800;        // 1 week for JS
    config->web_cache_max_age_images = 2592000;   // 30 days for images
    config->web_cache_max_age_fonts = 2592000;    // 30 days for fonts
    config->web_cache_max_age_default = 86400;    // 1 day default
    
    // Memory optimization
    config->buffer_size = 1024; // 1024 KB (1 MB) buffer size
    config->use_swap = true;
    safe_strcpy(config->swap_file, "/var/lib/lightnvr/data/swap", MAX_PATH_LENGTH, 0);
    config->swap_size = (uint64_t)128 * 1024 * 1024; // 128MB swap
    
    // Hardware acceleration
    config->hw_accel_enabled = false;
    memset(config->hw_accel_device, 0, 32);
    
    // go2rtc settings
    config->go2rtc_enabled = true;  // Enable go2rtc by default
    // Use the cmake-compiled-in path when available (set via -DGO2RTC_BINARY_PATH_RAW at build time),
    // falling back to the conventional system install location.
    // CMake passes these as string literals already (e.g. -DGO2RTC_BINARY_PATH_RAW="/usr/local/bin/go2rtc"),
    // so they must be used directly — NOT through STRINGIFY, which would double-quote the value.
#ifdef GO2RTC_BINARY_PATH_RAW
    safe_strcpy(config->go2rtc_binary_path, GO2RTC_BINARY_PATH_RAW, MAX_PATH_LENGTH, 0);
#else
    safe_strcpy(config->go2rtc_binary_path, "/usr/local/bin/go2rtc", MAX_PATH_LENGTH, 0);
#endif
#ifdef GO2RTC_CONFIG_DIR_RAW
    safe_strcpy(config->go2rtc_config_dir, GO2RTC_CONFIG_DIR_RAW, MAX_PATH_LENGTH, 0);
#else
    safe_strcpy(config->go2rtc_config_dir, "/etc/lightnvr/go2rtc", MAX_PATH_LENGTH, 0);
#endif
    config->go2rtc_direct_playback = false;
    config->go2rtc_direct_playback_demo = false;
    config->go2rtc_playback_http_port = 1985;
    config->go2rtc_playback_rtsp_port = 8556;
    config->go2rtc_api_port = 1984;
    config->go2rtc_rtsp_port = 8554;  // Default RTSP listen port
    config->go2rtc_force_native_hls = false;  // Use go2rtc HLS by default
    config->go2rtc_proxy_max_inflight = 16;  // Default: 16 concurrent proxy requests

    // go2rtc WebRTC settings for NAT traversal
    config->go2rtc_webrtc_enabled = true;  // Enable WebRTC by default
    config->go2rtc_webrtc_listen_port = 8555;  // Default WebRTC listen port
    config->go2rtc_stun_enabled = true;  // Enable STUN by default for NAT traversal
    safe_strcpy(config->go2rtc_stun_server, "stun.l.google.com:19302", sizeof(config->go2rtc_stun_server), 0);
    config->go2rtc_external_ip[0] = '\0';  // Empty by default (auto-detect)
    config->go2rtc_ice_servers[0] = '\0';  // Empty by default (use STUN server)

    // Browser-side WebRTC live-view timeouts (see include/core/config.h)
    config->webrtc_connection_timeout_ms = 30000;  // 30s overall connect timeout
    config->webrtc_ice_recovery_timeout_ms = 5000; // 5s grace after ICE disconnect

    // TURN server settings for WebRTC relay (exposed to browser)
    config->turn_enabled = false;  // Disabled by default
    config->turn_server_url[0] = '\0';  // Empty by default
    config->turn_username[0] = '\0';  // Empty by default
    config->turn_password[0] = '\0';  // Empty by default

    // ONVIF discovery settings
    config->onvif_discovery_enabled = false;  // Disabled by default
    config->onvif_discovery_interval = 300;   // 5 minutes between scans
    safe_strcpy(config->onvif_discovery_network, "auto", sizeof(config->onvif_discovery_network), 0);

    for (int i = 0; i < config->max_streams; i++) {
        init_stream_config_defaults(&config->streams[i]);
    }

    // MQTT settings for detection event streaming
    config->mqtt_enabled = false;               // Disabled by default
    config->mqtt_broker_host[0] = '\0';         // Must be configured
    config->mqtt_broker_port = 1883;            // Default MQTT port
    config->mqtt_username[0] = '\0';            // Optional
    config->mqtt_password[0] = '\0';            // Optional
    safe_strcpy(config->mqtt_client_id, "lightnvr", sizeof(config->mqtt_client_id), 0);
    safe_strcpy(config->mqtt_topic_prefix, "lightnvr", sizeof(config->mqtt_topic_prefix), 0);
    config->mqtt_tls_enabled = false;           // No TLS by default
    config->mqtt_keepalive = 60;                // 60 seconds keepalive
    config->mqtt_qos = 1;                       // QoS 1 (at least once)
    config->mqtt_retain = false;                // Don't retain messages by default

    // Home Assistant MQTT auto-discovery settings
    config->mqtt_ha_discovery = false;          // Disabled by default
    safe_strcpy(config->mqtt_ha_discovery_prefix, "homeassistant", sizeof(config->mqtt_ha_discovery_prefix), 0);
    config->mqtt_ha_snapshot_interval = 30;     // 30 seconds default
    config->mqtt_ha_last_plate = false;         // Opt-in (privacy): publish HA last-plate sensor

    // Host and hardware health defaults from OPS-03.
    system_health_policy_settings_defaults(&config->health);
    pthread_mutex_unlock(&mp4_faststart_mutex);
}

// Ensure all required directories exist
static int ensure_directories(const config_t *config) {
    // Storage directory
    if (mkdir_recursive(config->storage_path) != 0) {
        log_error("Failed to create storage directory: %s", config->storage_path);
        return -1;
    }
    
    // HLS storage directory if specified
    if (config->storage_path_hls[0] != '\0') {
        if (mkdir_recursive(config->storage_path_hls) != 0) {
            log_error("Failed to create HLS storage directory: %s", config->storage_path_hls);
            return -1;
        }
        log_info("Created HLS storage directory: %s", config->storage_path_hls);
    }
    
    // Models directory
    if (mkdir_recursive(config->models_path) != 0) {
        log_error("Failed to create models directory: %s", config->models_path);
        return -1;
    }
    
    // Database directory
    // Some dirname implementations actually modify the path argument and
    // will segfault when passed a read-only const string.
    if (ensure_path(config->db_path)) {
        log_error("Failed to create database directory: %s", config->db_path);
        return -1;
    }
    
    // Web root directory
    if (mkdir_recursive(config->web_root) != 0) {
        log_error("Failed to create web root directory: %s", config->web_root);
        return -1;
    }
    
    // Log directory
    if (ensure_path(config->log_file)) {
        log_error("Failed to create log directory: %s", config->log_file);
        return -1;
    }
    
    // Ensure log file is writable (use open() to set explicit permissions 0640)
    int cfg_log_fd = open(config->log_file, O_WRONLY | O_CREAT | O_APPEND, 0640);
    if (cfg_log_fd < 0) {
        log_warn("Log file %s is not writable: %s", config->log_file, strerror(errno));
    } else {
        close(cfg_log_fd);
    }
    
    return 0;
}

// Validate and normalize configuration values
int validate_config(config_t *config) {
    if (!config) return -1;

    if (!secrets_crypto_env_key_ok()) {
        log_error("LIGHTNVR_SECRETS_KEY_HEX must be exactly 64 hexadecimal characters (32 bytes)");
        return -1;
    }

    char health_error[SYSTEM_HEALTH_POLICY_ERROR_LENGTH];
    if (system_health_policy_validate_settings(&config->health,
                                               health_error) != 0) {
        log_error("Invalid health configuration: %s", health_error);
        return -1;
    }

    if (config->auth_absolute_timeout_hours < config->auth_timeout_hours) {
        log_warn("auth_absolute_timeout_hours (%d) is less than auth_timeout_hours (%d); clamping idle timeout to the absolute timeout",
                 config->auth_absolute_timeout_hours, config->auth_timeout_hours);
        config->auth_timeout_hours = config->auth_absolute_timeout_hours;
    }
    
    // Check for required paths
    if (strlen(config->storage_path) == 0) {
        log_error("Storage path is required");
        return -1;
    }
    
    if (strlen(config->models_path) == 0) {
        log_error("Models path is required");
        return -1;
    }
    
    if (strlen(config->db_path) == 0) {
        log_error("Database path is required");
        return -1;
    }

    if (config->db_backup_interval_minutes < 0) {
        log_warn("db_backup_interval_minutes (%d) is negative; clamping to 0",
                 config->db_backup_interval_minutes);
        config->db_backup_interval_minutes = 0;
    }

    if (config->db_backup_retention_count < 0) {
        log_warn("db_backup_retention_count (%d) is negative; clamping to 0",
                 config->db_backup_retention_count);
        config->db_backup_retention_count = 0;
    }

    if (config->db_startup_check < DB_STARTUP_CHECK_OFF ||
        config->db_startup_check > DB_STARTUP_CHECK_FULL) {
        log_warn("db startup_check (%d) out of range [%d,%d]; using off",
                 config->db_startup_check, DB_STARTUP_CHECK_OFF, DB_STARTUP_CHECK_FULL);
        config->db_startup_check = DB_STARTUP_CHECK_OFF;
    }

    if (config->db_backup_verify < DB_BACKUP_VERIFY_OFF ||
        config->db_backup_verify > DB_BACKUP_VERIFY_FULL) {
        log_warn("db backup_verify (%d) out of range [%d,%d]; using full",
                 config->db_backup_verify, DB_BACKUP_VERIFY_OFF, DB_BACKUP_VERIFY_FULL);
        config->db_backup_verify = DB_BACKUP_VERIFY_FULL;
    }

    // Clamp capacity/pressure settings to sane ranges. min_free_pct must leave
    // room to actually record; anything above ~90% would evict everything.
    if (config->storage_min_free_pct < 0 || config->storage_min_free_pct > 90) {
        log_warn("storage min_free_pct (%d) out of range [0,90]; clamping",
                 config->storage_min_free_pct);
        config->storage_min_free_pct = config->storage_min_free_pct < 0 ? 0 : 90;
    }
    if (!isfinite(config->storage_pressure_emergency_pct) ||
        !isfinite(config->storage_pressure_critical_pct) ||
        !isfinite(config->storage_pressure_warning_pct) ||
        config->storage_pressure_emergency_pct < 0.0 ||
        config->storage_pressure_emergency_pct >= config->storage_pressure_critical_pct ||
        config->storage_pressure_critical_pct >= config->storage_pressure_warning_pct ||
        config->storage_pressure_warning_pct > 100.0) {
        log_warn("storage pressure thresholds invalid (emergency=%.1f critical=%.1f warning=%.1f); "
                 "resetting to defaults 5/10/20",
                 config->storage_pressure_emergency_pct,
                 config->storage_pressure_critical_pct,
                 config->storage_pressure_warning_pct);
        config->storage_pressure_emergency_pct = 5.0;
        config->storage_pressure_critical_pct = 10.0;
        config->storage_pressure_warning_pct = 20.0;
    }

    if (strlen(config->web_root) == 0) {
        log_error("Web root path is required");
        return -1;
    }
    
    // Check web port
    if (config->web_port <= 0 || config->web_port > 65535) {
        log_error("Invalid web port: %d", config->web_port);
        return -1;
    }
    
    // Check buffer size
    if (config->buffer_size <= 0) {
        log_error("Invalid buffer size: %d", config->buffer_size);
        return -1;
    }
    
    // Check swap size (swap_size is unsigned, so only check for zero)
    if (config->use_swap && config->swap_size == 0) {
        log_error("Invalid swap size: %llu", (unsigned long long)config->swap_size);
        return -1;
    }
    
    return 0;
}

void config_set_detection_grace_period(config_t *config, int seconds) {
    if (seconds < 0)  seconds = 0;
    if (seconds > 60) seconds = 60;
    pthread_mutex_lock(&mp4_faststart_mutex);
    config->detection_grace_period = seconds;
    pthread_mutex_unlock(&mp4_faststart_mutex);
}

void config_set_detection_engine_threads(config_t *config, int threads) {
    if (threads < 1)  threads = 1;
    if (threads > 16) threads = 16;
    pthread_mutex_lock(&mp4_faststart_mutex);
    config->detection_engine.num_threads = threads;
    pthread_mutex_unlock(&mp4_faststart_mutex);
}

bool config_set_detection_engine_delegate(config_t *config, const char *delegate) {
    if (!delegate ||
        (strcmp(delegate, "xnnpack") != 0 && strcmp(delegate, "gpu") != 0 &&
         strcmp(delegate, "none") != 0)) {
        return false;
    }
    pthread_mutex_lock(&mp4_faststart_mutex);
    safe_strcpy(config->detection_engine.delegate, delegate,
                sizeof(config->detection_engine.delegate), 0);
    pthread_mutex_unlock(&mp4_faststart_mutex);
    return true;
}

typedef struct {
    config_t *config;
    bool *ini_present;
} config_ini_context_t;

// Match the INI section/key spelling to the corresponding environment mapping.
static void mark_ini_option(const char *section, const char *name, bool *ini_present) {
    const char *prefix = NULL;
    const char *key = name;
    if (strcmp(section, "general") == 0) prefix = "";
    else if (strcmp(section, "storage") == 0) {
        prefix = strcmp(name, "retention_days") == 0 ? "" : "STORAGE_";
        if (strcmp(name, "path") != 0 && strcmp(name, "retention_days") != 0) return;
    } else if (strcmp(section, "database") == 0) prefix = "DB_";
    else if (strcmp(section, "web") == 0) {
        prefix = (strcmp(name, "audio_disabled") == 0 || strcmp(name, "demo_mode") == 0) ? "" : "WEB_";
    } else if (strcmp(section, "go2rtc") == 0) {
        prefix = (strncmp(name, "turn_", 5) == 0 || strncmp(name, "webrtc_connection_", 18) == 0 ||
                  strncmp(name, "webrtc_ice_", 11) == 0) ? "" : "GO2RTC_";
        if (strcmp(name, "webrtc_port") == 0) key = "webrtc_listen_port";
    } else return;

    char mapped_name[128];
    int length = snprintf(mapped_name, sizeof(mapped_name), "%s%s", prefix, key);
    if (length < 0 || (size_t)length >= sizeof(mapped_name)) return;
    for (char *p = mapped_name; *p; ++p) *p = (char)toupper((unsigned char)*p);
    for (size_t i = 0; i < ENV_MAPPING_COUNT; ++i) {
        if (strcmp(mapped_name, env_config_mappings[i].env_name) == 0) {
            ini_present[i] = true;
            break;
        }
    }
}

// Handler function for inih
static int config_ini_handler(void* user, const char* section, const char* name, const char* value) {
    config_ini_context_t *context = (config_ini_context_t *)user;
    config_t *config = context->config;
    mark_ini_option(section, name, context->ini_present);
    
    // General settings
    if (strcmp(section, "general") == 0) {
        if (strcmp(name, "pid_file") == 0) {
            safe_strcpy(config->pid_file, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "log_file") == 0) {
            safe_strcpy(config->log_file, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "log_level") == 0) {
            config->log_level = safe_atoi(value, 0);
        } else if (strcmp(name, "syslog_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for general.syslog_enabled: '%s'", value);
                return 0;
            }
            config->syslog_enabled = parsed_bool;
        } else if (strcmp(name, "syslog_ident") == 0) {
            safe_strcpy(config->syslog_ident, value, sizeof(config->syslog_ident), 0);
        } else if (strcmp(name, "syslog_facility") == 0) {
            // Parse syslog facility - support both numeric and string values
            if (isdigit((unsigned char)value[0])) {
                config->syslog_facility = safe_atoi(value, 0);
            } else {
                // Map facility names to values (LOG_USER is also the default)
                if (strcmp(value, "LOG_DAEMON") == 0) config->syslog_facility = LOG_DAEMON;
                else if (strcmp(value, "LOG_LOCAL0") == 0) config->syslog_facility = LOG_LOCAL0;
                else if (strcmp(value, "LOG_LOCAL1") == 0) config->syslog_facility = LOG_LOCAL1;
                else if (strcmp(value, "LOG_LOCAL2") == 0) config->syslog_facility = LOG_LOCAL2;
                else if (strcmp(value, "LOG_LOCAL3") == 0) config->syslog_facility = LOG_LOCAL3;
                else if (strcmp(value, "LOG_LOCAL4") == 0) config->syslog_facility = LOG_LOCAL4;
                else if (strcmp(value, "LOG_LOCAL5") == 0) config->syslog_facility = LOG_LOCAL5;
                else if (strcmp(value, "LOG_LOCAL6") == 0) config->syslog_facility = LOG_LOCAL6;
                else if (strcmp(value, "LOG_LOCAL7") == 0) config->syslog_facility = LOG_LOCAL7;
                else config->syslog_facility = LOG_USER; // Default
            }
        }
    }
    // Host and hardware health. Invalid/unknown health keys fail the complete
    // INI load instead of being silently clamped or ignored.
    else if (strcmp(section, "health") == 0) {
        bool parsed_bool;
        if (strcmp(name, "enabled") == 0) {
            if (!parse_bool_strict(value, &parsed_bool)) return 0;
            config->health.enabled = parsed_bool;
        } else if (strcmp(name, "profile") == 0) {
            safe_strcpy(config->health.profile, value,
                        sizeof(config->health.profile), 0);
        } else if (strcmp(name, "fast_interval_seconds") == 0) {
            config->health.fast_interval_seconds =
                (uint32_t)safe_atoi(value, -1);
        } else if (strcmp(name, "normal_interval_seconds") == 0) {
            config->health.normal_interval_seconds =
                (uint32_t)safe_atoi(value, -1);
        } else if (strcmp(name, "slow_interval_seconds") == 0) {
            config->health.slow_interval_seconds =
                (uint32_t)safe_atoi(value, -1);
        } else if (strcmp(name, "device_interval_seconds") == 0) {
            config->health.device_interval_seconds =
                (uint32_t)safe_atoi(value, -1);
        } else if (strcmp(name, "write_probe_enabled") == 0) {
            if (!parse_bool_strict(value, &parsed_bool)) return 0;
            config->health.write_probe_enabled = parsed_bool;
        } else if (strcmp(name, "hardware_provider") == 0) {
            safe_strcpy(config->health.hardware_provider, value,
                        sizeof(config->health.hardware_provider), 0);
        } else if (strcmp(name, "presence_interval_seconds") == 0) {
            config->health.presence_interval_seconds =
                (uint32_t)safe_atoi(value, -1);
        } else if (strcmp(name, "incident_retention_days") == 0) {
            config->health.incident_retention_days =
                (uint32_t)safe_atoi(value, -1);
        } else {
            return 0;
        }
    }
    // Storage settings
    else if (strcmp(section, "storage") == 0) {
        if (strcmp(name, "path") == 0) {
            safe_strcpy(config->storage_path, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "path_hls") == 0) {
            safe_strcpy(config->storage_path_hls, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "max_size") == 0) {
            char *endptr = NULL;
            errno = 0;
            if (value[0] == '\0' || strspn(value, "0123456789") != strlen(value)) {
                log_warn("Ignoring invalid max_size '%s'", value);
            } else {
                unsigned long long parsed = strtoull(value, &endptr, 10);
                if (errno == ERANGE || endptr == value || *endptr != '\0') {
                    log_warn("Ignoring out-of-range max_size '%s'", value);
                } else {
                    config->max_storage_size = parsed;
                }
            }
        } else if (strcmp(name, "retention_days") == 0) {
            config->retention_days = safe_atoi(value, 0);
        } else if (strcmp(name, "auto_delete_oldest") == 0) {
            config->auto_delete_oldest = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "mp4_faststart") == 0) {
            config_set_mp4_faststart(config, strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "min_free_pct") == 0) {
            config->storage_min_free_pct = safe_atoi(value, 10);
        } else if (strcmp(name, "pressure_warning_pct") == 0) {
            char *endptr = NULL;
            errno = 0;
            double parsed = strtod(value, &endptr);
            while (endptr && isspace((unsigned char)*endptr)) {
                endptr++;
            }
            if (endptr == value || (endptr && *endptr != '\0') || errno == ERANGE || !isfinite(parsed)) {
                log_warn("Ignoring invalid pressure_warning_pct '%s'", value);
            } else {
                config->storage_pressure_warning_pct = parsed;
            }
        } else if (strcmp(name, "pressure_critical_pct") == 0) {
            char *endptr = NULL;
            errno = 0;
            double parsed = strtod(value, &endptr);
            while (endptr && isspace((unsigned char)*endptr)) {
                endptr++;
            }
            if (endptr == value || (endptr && *endptr != '\0') || errno == ERANGE || !isfinite(parsed)) {
                log_warn("Ignoring invalid pressure_critical_pct '%s'", value);
            } else {
                config->storage_pressure_critical_pct = parsed;
            }
        } else if (strcmp(name, "pressure_emergency_pct") == 0) {
            char *endptr = NULL;
            errno = 0;
            double parsed = strtod(value, &endptr);
            while (endptr && isspace((unsigned char)*endptr)) {
                endptr++;
            }
            if (endptr == value || (endptr && *endptr != '\0') || errno == ERANGE || !isfinite(parsed)) {
                log_warn("Ignoring invalid pressure_emergency_pct '%s'", value);
            } else {
                config->storage_pressure_emergency_pct = parsed;
            }
        } else if (strcmp(name, "record_mp4_directly") == 0) {
            config->record_mp4_directly = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "mp4_path") == 0) {
            safe_strcpy(config->mp4_storage_path, value, sizeof(config->mp4_storage_path), 0);
        } else if (strcmp(name, "mp4_directory_format") == 0) {
            if (strcmp(value, "flat") == 0 || strcmp(value, "year_month") == 0 ||
                strcmp(value, "year_month_day") == 0) {
                safe_strcpy(config->mp4_directory_format, value,
                            sizeof(config->mp4_directory_format), 0);
            } else {
                log_warn("Ignoring invalid mp4_directory_format '%s'", value);
            }
        } else if (strcmp(name, "mp4_segment_duration") == 0) {
            config->mp4_segment_duration = safe_atoi(value, 0);
        } else if (strcmp(name, "mp4_retention_days") == 0) {
            config->mp4_retention_days = safe_atoi(value, 0);
        } else if (strcmp(name, "generate_thumbnails") == 0) {
            config->generate_thumbnails = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "thumbnails_per_recording") == 0) {
            int n = safe_atoi(value, 3);
            config->thumbnails_per_recording = (n <= 1) ? 1 : 3;
        }
    }
    // Models settings
    else if (strcmp(section, "models") == 0) {
        if (strcmp(name, "path") == 0) {
            safe_strcpy(config->models_path, value, MAX_PATH_LENGTH, 0);
        }
    }
    // API detection settings
    else if (strcmp(section, "api_detection") == 0) {
        if (strcmp(name, "url") == 0) {
            safe_strcpy(config->api_detection_url, value, MAX_URL_LENGTH, 0);
        } else if (strcmp(name, "backend") == 0) {
            safe_strcpy(config->api_detection_backend, value, sizeof(config->api_detection_backend), 0);
        } else if (strcmp(name, "format") == 0) {
            if (!config_set_api_detection_format(config, value)) {
                log_warn("Unknown [api_detection] format '%s'; expected %s or %s, keeping %s",
                         value, API_DETECTION_FORMAT_NAME_LIGHT_OBJECT_DETECT,
                         API_DETECTION_FORMAT_NAME_DOODS2, config->api_detection_format);
            }
        } else if (strcmp(name, "detector_name") == 0) {
            safe_strcpy(config->api_detection_detector_name, value,
                        sizeof(config->api_detection_detector_name), 0);
        } else if (strcmp(name, "detection_threshold") == 0) {
            config->default_detection_threshold = safe_atoi(value, 0);
            // Clamp to valid range
            if (config->default_detection_threshold < 0) config->default_detection_threshold = 0;
            if (config->default_detection_threshold > 100) config->default_detection_threshold = 100;
        } else if (strcmp(name, "pre_detection_buffer") == 0) {
            config->default_pre_detection_buffer = safe_atoi(value, 0);
            // Clamp to valid range
            if (config->default_pre_detection_buffer < 0) config->default_pre_detection_buffer = 0;
            if (config->default_pre_detection_buffer > 60) config->default_pre_detection_buffer = 60;
        } else if (strcmp(name, "post_detection_buffer") == 0) {
            config->default_post_detection_buffer = safe_atoi(value, 0);
            // Clamp to valid range
            if (config->default_post_detection_buffer < 0) config->default_post_detection_buffer = 0;
            if (config->default_post_detection_buffer > 300) config->default_post_detection_buffer = 300;
        }
    }
    // In-process LiteRT (TFLite) detection engine settings
    else if (strcmp(section, "detection_engine") == 0) {
        if (strcmp(name, "enabled") == 0) {
            config->detection_engine.enabled = (strcmp(value, "true") == 0 ||
                                                 strcmp(value, "1") == 0 ||
                                                 strcmp(value, "yes") == 0 ||
                                                 strcmp(value, "on") == 0);
        } else if (strcmp(name, "threads") == 0) {
            config_set_detection_engine_threads(config, safe_atoi(value, 1));
        } else if (strcmp(name, "delegate") == 0) {
            if (!config_set_detection_engine_delegate(config, value)) {
                log_warn("Unknown detection_engine.delegate '%s'; using xnnpack", value);
                config_set_detection_engine_delegate(config, "xnnpack");
            }
        }
    }
    // General detection behaviour settings (apply to all detection backends)
    else if (strcmp(section, "detection") == 0) {
        if (strcmp(name, "grace_period") == 0) {
            config_set_detection_grace_period(config, safe_atoi(value, 0));
        } else if (strcmp(name, "playback_limit") == 0) {
            int limit = safe_atoi(value, DEFAULT_PLAYBACK_DETECTION_LIMIT);
            config->playback_detection_limit = limit < 0 ? DEFAULT_PLAYBACK_DETECTION_LIMIT : limit;
        }
    }
    // Database settings
    else if (strcmp(section, "database") == 0) {
        if (strcmp(name, "path") == 0) {
            safe_strcpy(config->db_path, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "backup_interval_minutes") == 0) {
            config->db_backup_interval_minutes = safe_atoi(value, 0);
        } else if (strcmp(name, "backup_retention_count") == 0) {
            config->db_backup_retention_count = safe_atoi(value, 0);
        } else if (strcmp(name, "post_backup_script") == 0) {
            safe_strcpy(config->db_post_backup_script, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "startup_check") == 0) {
            if (strcasecmp(value, "off") == 0 || strcasecmp(value, "none") == 0) {
                config->db_startup_check = DB_STARTUP_CHECK_OFF;
            } else if (strcasecmp(value, "full") == 0) {
                config->db_startup_check = DB_STARTUP_CHECK_FULL;
            } else if (strcasecmp(value, "quick") == 0) {
                config->db_startup_check = DB_STARTUP_CHECK_QUICK;
            } else {
                config->db_startup_check = safe_atoi(value, DB_STARTUP_CHECK_OFF);
            }
        } else if (strcmp(name, "backup_verify") == 0) {
            if (strcasecmp(value, "off") == 0 || strcasecmp(value, "none") == 0) {
                config->db_backup_verify = DB_BACKUP_VERIFY_OFF;
            } else if (strcasecmp(value, "full") == 0) {
                config->db_backup_verify = DB_BACKUP_VERIFY_FULL;
            } else if (strcasecmp(value, "quick") == 0) {
                config->db_backup_verify = DB_BACKUP_VERIFY_QUICK;
            } else {
                config->db_backup_verify = safe_atoi(value, DB_BACKUP_VERIFY_FULL);
            }
        }
    }
    // Web server settings
    else if (strcmp(section, "web") == 0) {
        if (strcmp(name, "port") == 0) {
            config->web_port = safe_atoi(value, 0);
        } else if (strcmp(name, "bind_ip") == 0) {
            safe_strcpy(config->web_bind_ip, value, sizeof(config->web_bind_ip), 0);
        } else if (strcmp(name, "root") == 0) {
            safe_strcpy(config->web_root, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "ssl_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.ssl_enabled: '%s'", value);
                return 0;
            }
            config->web_ssl_enabled = parsed_bool;
        } else if (strcmp(name, "ssl_cert_path") == 0) {
            safe_strcpy(config->web_ssl_cert_path, value, sizeof(config->web_ssl_cert_path), 0);
        } else if (strcmp(name, "ssl_key_path") == 0) {
            safe_strcpy(config->web_ssl_key_path, value, sizeof(config->web_ssl_key_path), 0);
        } else if (strcmp(name, "auth_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.auth_enabled: '%s'", value);
                return 0;
            }
            config->web_auth_enabled = parsed_bool;
        } else if (strcmp(name, "username") == 0) {
            safe_strcpy(config->web_username, value, sizeof(config->web_username), 0);
        } else if (strcmp(name, "password") == 0) {
            safe_strcpy(config->web_password, value, sizeof(config->web_password), 0);
        } else if (strcmp(name, "audio_disabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.audio_disabled: '%s'", value);
                return 0;
            }
            config->audio_disabled = parsed_bool;
        } else if (strcmp(name, "auto_disabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.auto_disabled: '%s'", value);
                return 0;
            }
            config->auto_disabled = parsed_bool;
        } else if (strcmp(name, "webrtc_disabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.webrtc_disabled: '%s'", value);
                return 0;
            }
            config->webrtc_disabled = parsed_bool;
        } else if (strcmp(name, "hls_disabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.hls_disabled: '%s'", value);
                return 0;
            }
            config->hls_disabled = parsed_bool;
        } else if (strcmp(name, "mse_disabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.mse_disabled: '%s'", value);
                return 0;
            }
            config->mse_disabled = parsed_bool;
        } else if (strcmp(name, "default_playback_transport") == 0) {
            if (playback_transport_is_valid(value)) {
                safe_strcpy(config->default_playback_transport, value,
                            sizeof(config->default_playback_transport), 0);
            } else {
                log_warn("Unknown default playback transport '%s'; using auto", value);
                safe_strcpy(config->default_playback_transport, "auto",
                            sizeof(config->default_playback_transport), 0);
            }
        } else if (strcmp(name, "auth_timeout_hours") == 0) {
            config->auth_timeout_hours = safe_atoi(value, 0);
            if (config->auth_timeout_hours < 1) {
                config->auth_timeout_hours = 1; // Minimum 1 hour
            } else if (config->auth_timeout_hours > (INT_MAX / 3600)) {
                config->auth_timeout_hours = (INT_MAX / 3600);
            }
        } else if (strcmp(name, "auth_absolute_timeout_hours") == 0) {
            config->auth_absolute_timeout_hours = safe_atoi(value, 0);
            if (config->auth_absolute_timeout_hours < 1) {
                config->auth_absolute_timeout_hours = 1;
            } else if (config->auth_absolute_timeout_hours > (INT_MAX / 3600)) {
                config->auth_absolute_timeout_hours = (INT_MAX / 3600);
            }
        } else if (strcmp(name, "trusted_device_days") == 0) {
            config->trusted_device_days = safe_atoi(value, 0);
            if (config->trusted_device_days < 0) {
                config->trusted_device_days = 0;
            } else if (config->trusted_device_days > (INT_MAX / 86400)) {
                config->trusted_device_days = (INT_MAX / 86400);
            }
        } else if (strcmp(name, "trusted_proxy_cidrs") == 0) {
            safe_strcpy(config->trusted_proxy_cidrs, value, sizeof(config->trusted_proxy_cidrs), 0);
        } else if (strcmp(name, "demo_mode") == 0) {
            config->demo_mode = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "force_mfa_on_login") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.force_mfa_on_login: '%s'", value);
                return 0;
            }
            config->force_mfa_on_login = parsed_bool;
        } else if (strcmp(name, "login_rate_limit_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid boolean value for web.login_rate_limit_enabled: '%s'", value);
                return 0;
            }
            config->login_rate_limit_enabled = parsed_bool;
        } else if (strcmp(name, "login_rate_limit_max_attempts") == 0) {
            config->login_rate_limit_max_attempts = safe_atoi(value, 0);
            if (config->login_rate_limit_max_attempts < 1) {
                config->login_rate_limit_max_attempts = 1;
            }
        } else if (strcmp(name, "login_rate_limit_window_seconds") == 0) {
            config->login_rate_limit_window_seconds = safe_atoi(value, 0);
            if (config->login_rate_limit_window_seconds < 10) {
                config->login_rate_limit_window_seconds = 10; // Minimum 10 seconds
            }
        } else if (strcmp(name, "web_compression_enabled") == 0) {
            config->web_compression_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "web_use_minified_assets") == 0) {
            config->web_use_minified_assets = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "web_cache_max_age_html") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_html = v;
        } else if (strcmp(name, "web_cache_max_age_css") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_css = v;
        } else if (strcmp(name, "web_cache_max_age_js") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_js = v;
        } else if (strcmp(name, "web_cache_max_age_images") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_images = v;
        } else if (strcmp(name, "web_cache_max_age_fonts") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_fonts = v;
        } else if (strcmp(name, "web_cache_max_age_default") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 0) v = 0;
            config->web_cache_max_age_default = v;
        } else if (strcmp(name, "web_thread_pool_size") == 0) {
            int v = safe_atoi(value, 0);
            if (v < 2)   v = 2;
            if (v > 128) v = 128;
            config->web_thread_pool_size = v;
        }
    }
    // Stream settings
    else if (strcmp(section, "streams") == 0) {
        if (strcmp(name, "max_streams") == 0) {
            int new_max = safe_atoi(value, 0);
            if (new_max < 1)          new_max = 1;
            if (new_max > MAX_STREAMS) new_max = MAX_STREAMS;
            if (new_max != config->max_streams) {
                int old_max = config->max_streams;
                stream_config_t *p = realloc(config->streams, new_max * sizeof(stream_config_t));
                if (p) {
                    // Give each new slot its own complete defaults. Never copy a
                    // potentially configured stream into an unrelated slot.
                    for (int i = old_max; i < new_max; i++) {
                        init_stream_config_defaults(&p[i]);
                    }
                    config->streams    = p;
                    config->max_streams = new_max;
                    log_info("max_streams set to %d", new_max);
                } else {
                    log_error("Failed to realloc streams array for max_streams=%d, keeping %d",
                              new_max, config->max_streams);
                    return 0;
                }
            }
        }
    }
    // Stream-specific [stream.X] sections are no longer read from the INI file.
    // All stream configuration is stored exclusively in the database.
    // Warn once per section so operators know to clean up stale config files.
    else if (strstr(section, "stream.") == section) {
        static char last_warned_section[256] = {0};
        if (strcmp(last_warned_section, section) != 0) {
            log_warn("Ignoring stale INI section [%s]: stream config lives in the database. "
                     "Remove this section from the config file.", section);
            safe_strcpy(last_warned_section, section, sizeof(last_warned_section), 0);
        }
    }
    // Memory optimization
    else if (strcmp(section, "memory") == 0) {
        if (strcmp(name, "buffer_size") == 0) {
            config->buffer_size = safe_atoi(value, 0);
        } else if (strcmp(name, "use_swap") == 0) {
            config->use_swap = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "swap_file") == 0) {
            safe_strcpy(config->swap_file, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "swap_size") == 0) {
            char *endptr = NULL;
            errno = 0;

            if (value[0] == '\0' || strspn(value, "0123456789") != strlen(value)) {
                log_warn("Invalid swap_size '%s': expected a non-negative integer. Keeping previous value.", value);
            } else {
                unsigned long long parsed = strtoull(value, &endptr, 10);
                if (errno == ERANGE || endptr == value || *endptr != '\0') {
                    log_warn("Invalid swap_size '%s': expected a non-negative integer in range. Keeping previous value.",
                             value);
                } else {
                    config->swap_size = parsed;
                }
            }
        }
    }
    // Hardware acceleration
    else if (strcmp(section, "hardware") == 0) {
        if (strcmp(name, "hw_accel_enabled") == 0) {
            config->hw_accel_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "hw_accel_device") == 0) {
            safe_strcpy(config->hw_accel_device, value, sizeof(config->hw_accel_device), 0);
        }
    }
    // go2rtc settings
    else if (strcmp(section, "go2rtc") == 0) {
        if (strcmp(name, "enabled") == 0) {
            config->go2rtc_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "direct_playback") == 0) {
            config->go2rtc_direct_playback = strcmp(value, "true") == 0 || strcmp(value, "1") == 0;
        } else if (strcmp(name, "direct_playback_demo") == 0) {
            config->go2rtc_direct_playback_demo = strcmp(value, "true") == 0 || strcmp(value, "1") == 0;
        } else if (strcmp(name, "playback_http_port") == 0 || strcmp(name, "playback_rtsp_port") == 0) {
            int port = safe_atoi(value, -1);
            if (port < 1 || port > 65535) {
                log_error("Invalid go2rtc %s: %d (expected 1-65535)", name, port);
                return 0;
            }
            if (strcmp(name, "playback_http_port") == 0) config->go2rtc_playback_http_port = port;
            else config->go2rtc_playback_rtsp_port = port;
        } else if (strcmp(name, "binary_path") == 0) {
            safe_strcpy(config->go2rtc_binary_path, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "config_dir") == 0) {
            safe_strcpy(config->go2rtc_config_dir, value, MAX_PATH_LENGTH, 0);
        } else if (strcmp(name, "api_port") == 0) {
            int port = safe_atoi(value, -1);
            if (port < 0 || port > 65535) {
                log_error("Invalid go2rtc api_port: %d (expected 0-65535)", port);
                return 0;
            }
            config->go2rtc_api_port = port;
        } else if (strcmp(name, "rtsp_port") == 0) {
            int port = safe_atoi(value, -1);
            if (port < 0 || port > 65535) {
                log_error("Invalid go2rtc rtsp_port: %d (expected 0-65535)", port);
                return 0;
            }
            config->go2rtc_rtsp_port = port;
        } else if (strcmp(name, "webrtc_port") == 0 || strcmp(name, "webrtc_listen_port") == 0) {
            int port = safe_atoi(value, -1);
            if (port < 0 || port > 65535) {
                log_error("Invalid go2rtc webrtc_listen_port: %d (expected 0-65535)", port);
                return 0;
            }
            config->go2rtc_webrtc_listen_port = port;
        } else if (strcmp(name, "webrtc_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid go2rtc webrtc_enabled value: '%s' (expected true/false/1/0/yes/no/on/off)", value);
                return 0;
            }
            config->go2rtc_webrtc_enabled = parsed_bool;
        } else if (strcmp(name, "stun_enabled") == 0) {
            bool parsed_bool = false;
            if (!parse_bool_strict(value, &parsed_bool)) {
                log_error("Invalid go2rtc stun_enabled value: '%s' (expected true/false/1/0/yes/no/on/off)", value);
                return 0;
            }
            config->go2rtc_stun_enabled = parsed_bool;
        } else if (strcmp(name, "stun_server") == 0) {
            safe_strcpy(config->go2rtc_stun_server, value, sizeof(config->go2rtc_stun_server), 0);
        } else if (strcmp(name, "external_ip") == 0) {
            safe_strcpy(config->go2rtc_external_ip, value, sizeof(config->go2rtc_external_ip), 0);
        } else if (strcmp(name, "ice_servers") == 0) {
            safe_strcpy(config->go2rtc_ice_servers, value, sizeof(config->go2rtc_ice_servers), 0);
        } else if (strcmp(name, "webrtc_connection_timeout_ms") == 0) {
            config->webrtc_connection_timeout_ms = safe_atoi(value, 30000);
            if (config->webrtc_connection_timeout_ms < 1000) {
                config->webrtc_connection_timeout_ms = 1000;  // Minimum 1s
            }
        } else if (strcmp(name, "webrtc_ice_recovery_timeout_ms") == 0) {
            config->webrtc_ice_recovery_timeout_ms = safe_atoi(value, 5000);
            if (config->webrtc_ice_recovery_timeout_ms < 0) {
                config->webrtc_ice_recovery_timeout_ms = 0;
            }
        } else if (strcmp(name, "force_native_hls") == 0) {
            config->go2rtc_force_native_hls = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "proxy_max_inflight") == 0) {
            config->go2rtc_proxy_max_inflight = safe_atoi(value, 0);
            if (config->go2rtc_proxy_max_inflight < 1) {
                config->go2rtc_proxy_max_inflight = 1;  // Minimum 1
            }
            if (config->go2rtc_proxy_max_inflight > 128) {
                config->go2rtc_proxy_max_inflight = 128;  // Maximum 128
            }
        } else if (strcmp(name, "turn_enabled") == 0) {
            config->turn_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "turn_server_url") == 0) {
            safe_strcpy(config->turn_server_url, value, sizeof(config->turn_server_url), 0);
        } else if (strcmp(name, "turn_username") == 0) {
            if (contains_unsupported_ini_credential_chars(value, sizeof(config->turn_username))) {
                log_error("Invalid go2rtc.turn_username in INI: unsupported characters or value too long");
                return 0;
            }
            safe_strcpy(config->turn_username, value, sizeof(config->turn_username), 0);
        } else if (strcmp(name, "turn_password") == 0) {
            if (contains_unsupported_ini_credential_chars(value, sizeof(config->turn_password))) {
                log_error("Invalid go2rtc.turn_password in INI: unsupported characters or value too long");
                return 0;
            }
            safe_strcpy(config->turn_password, value, sizeof(config->turn_password), 0);
        }
    }
    // ONVIF settings
    else if (strcmp(section, "onvif") == 0) {
        if (strcmp(name, "discovery_enabled") == 0) {
            config->onvif_discovery_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "discovery_interval") == 0) {
            config->onvif_discovery_interval = safe_atoi(value, 0);
            // Clamp to reasonable range (30 seconds to 1 hour)
            if (config->onvif_discovery_interval < 30) {
                config->onvif_discovery_interval = 30;
            }
            if (config->onvif_discovery_interval > 3600) {
                config->onvif_discovery_interval = 3600;
            }
        } else if (strcmp(name, "discovery_network") == 0) {
            safe_strcpy(config->onvif_discovery_network, value, sizeof(config->onvif_discovery_network), 0);
        }
    }
    // MQTT settings for detection event streaming
    else if (strcmp(section, "mqtt") == 0) {
        if (strcmp(name, "enabled") == 0) {
            config->mqtt_enabled = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "broker_host") == 0) {
            safe_strcpy(config->mqtt_broker_host, value, sizeof(config->mqtt_broker_host), 0);
        } else if (strcmp(name, "broker_port") == 0) {
            config->mqtt_broker_port = safe_atoi(value, 0);
            if (config->mqtt_broker_port <= 0 || config->mqtt_broker_port > 65535) {
                config->mqtt_broker_port = 1883; // Default port
            }
        } else if (strcmp(name, "username") == 0) {
            safe_strcpy(config->mqtt_username, value, sizeof(config->mqtt_username), 0);
        } else if (strcmp(name, "password") == 0) {
            safe_strcpy(config->mqtt_password, value, sizeof(config->mqtt_password), 0);
        } else if (strcmp(name, "client_id") == 0) {
            safe_strcpy(config->mqtt_client_id, value, sizeof(config->mqtt_client_id), 0);
        } else if (strcmp(name, "topic_prefix") == 0) {
            safe_strcpy(config->mqtt_topic_prefix, value, sizeof(config->mqtt_topic_prefix), 0);
        } else if (strcmp(name, "tls_enabled") == 0) {
            bool tls_enabled = false;
            if (!parse_bool_strict(value, &tls_enabled)) {
                log_error("Invalid mqtt.tls_enabled value '%s' (expected true/false, yes/no, on/off, 1/0)", value ? value : "(null)");
                return 0;
            }
            config->mqtt_tls_enabled = tls_enabled;
        } else if (strcmp(name, "keepalive") == 0) {
            config->mqtt_keepalive = safe_atoi(value, 0);
            if (config->mqtt_keepalive < 5) {
                config->mqtt_keepalive = 5; // Minimum 5 seconds
            }
            if (config->mqtt_keepalive > 3600) {
                config->mqtt_keepalive = 3600; // Maximum 1 hour
            }
        } else if (strcmp(name, "qos") == 0) {
            config->mqtt_qos = safe_atoi(value, 0);
            if (config->mqtt_qos < 0 || config->mqtt_qos > 2) {
                config->mqtt_qos = 1; // Default to QoS 1
            }
        } else if (strcmp(name, "retain") == 0) {
            config->mqtt_retain = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "ha_discovery") == 0 || strcmp(name, "ha_discovery_enabled") == 0) {
            config->mqtt_ha_discovery = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        } else if (strcmp(name, "ha_discovery_prefix") == 0) {
            safe_strcpy(config->mqtt_ha_discovery_prefix, value, sizeof(config->mqtt_ha_discovery_prefix), 0);
        } else if (strcmp(name, "ha_snapshot_interval") == 0) {
            config->mqtt_ha_snapshot_interval = safe_atoi(value, 0);
            if (config->mqtt_ha_snapshot_interval < 0) {
                config->mqtt_ha_snapshot_interval = 0; // 0 = disabled
            }
            if (config->mqtt_ha_snapshot_interval > 300) {
                config->mqtt_ha_snapshot_interval = 300; // Maximum 5 minutes
            }
        } else if (strcmp(name, "ha_last_plate") == 0 || strcmp(name, "mqtt_ha_last_plate") == 0) {
            config->mqtt_ha_last_plate = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        }
    }

    // Security settings (secrets encryption at rest)
    else if (strcmp(section, "security") == 0) {
        if (strcmp(name, "secrets_key_file") == 0) {
            safe_strcpy(config->secrets_key_file, value, sizeof(config->secrets_key_file), 0);
        } else if (strcmp(name, "secrets_decrypt_on_start") == 0) {
            config->secrets_decrypt_on_start = (strcmp(value, "true") == 0 || strcmp(value, "1") == 0);
        }
    }

    return 1; // Return 1 to continue processing
}

// Load configuration from file using inih
static int load_config_from_file(const char *filename, config_t *config, bool *ini_present) {
    // Parsing may resize streams, so the temporary copy needs its own array.
    pthread_mutex_lock(&mp4_faststart_mutex);
    config_t temp_config = *config;
    temp_config.streams = NULL;
    if (config->streams && config->max_streams > 0) {
        size_t bytes = (size_t)config->max_streams * sizeof(stream_config_t);
        temp_config.streams = malloc(bytes);
        if (!temp_config.streams) {
            pthread_mutex_unlock(&mp4_faststart_mutex);
            log_error("Could not copy streams array before parsing %s", filename);
            return -1;
        }
        memcpy(temp_config.streams, config->streams, bytes);
    }
    pthread_mutex_unlock(&mp4_faststart_mutex);

    // Use inih to parse the INI file through a locked descriptor
    config_ini_context_t context = {&temp_config, ini_present};
    int result = -1;
    int cfg_fd = -1;
    FILE *cfg_file = NULL;
    struct flock rdlock;
    struct stat st;

    memset(&rdlock, 0, sizeof(rdlock));
    rdlock.l_type = F_RDLCK;
    rdlock.l_whence = SEEK_SET;
    rdlock.l_start = 0;
    rdlock.l_len = 0;  // whole file

    pthread_mutex_lock(&config_in_place_mutex);
    cfg_fd = open(filename, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (cfg_fd >= 0 && fstat(cfg_fd, &st) == 0 && S_ISREG(st.st_mode) &&
        fcntl(cfg_fd, F_SETLKW, &rdlock) == 0) {
        cfg_file = fdopen(cfg_fd, "r");
        if (cfg_file) result = ini_parse_file(cfg_file, config_ini_handler, &context);
    }

    if (cfg_file) {
        fclose(cfg_file);
    } else if (cfg_fd >= 0) {
        close(cfg_fd);
    }
    pthread_mutex_unlock(&config_in_place_mutex);

    if (result < 0) {
        free(temp_config.streams);
        log_warn("Could not read config file %s", filename);
        return -1;
    } else if (result > 0) {
        free(temp_config.streams);
        log_warn("Error in config file %s at line %d", filename, result);
        return -1;
    }

    pthread_mutex_lock(&mp4_faststart_mutex);
    free(config->streams);
    *config = temp_config;
    pthread_mutex_unlock(&mp4_faststart_mutex);
    return 0;
}

// Load stream configurations from database
int load_stream_configs(config_t *config) {
    if (!config) return -1;

    pthread_mutex_lock(&stream_save_mutex);
    pthread_mutex_lock(&mp4_faststart_mutex);
    stream_config_t *initial_streams = config->streams;
    int initial_max_streams = config->max_streams;
    if (!initial_streams || initial_max_streams <= 0 || initial_max_streams > MAX_STREAMS) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        log_error("load_stream_configs: invalid max_streams value (%d)", initial_max_streams);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    size_t max_streams = (size_t)initial_max_streams;
    if (max_streams > SIZE_MAX / sizeof(stream_config_t)) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        log_error("load_stream_configs: max_streams causes size overflow");
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    size_t snapshot_bytes = max_streams * sizeof(stream_config_t);
    stream_config_t *initial_snapshot = malloc(snapshot_bytes);
    if (!initial_snapshot) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        log_error("load_stream_configs: out of memory allocating stream snapshot");
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    memcpy(initial_snapshot, initial_streams, snapshot_bytes);
    pthread_mutex_unlock(&mp4_faststart_mutex);

    // Get stream count from database
    int count = count_stream_configs();
    if (count < 0) {
        log_error("Failed to count stream configurations in database");
        free(initial_snapshot);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    if (count == 0) {
        pthread_mutex_lock(&mp4_faststart_mutex);
        if (config->streams != initial_streams ||
            config->max_streams != initial_max_streams ||
            memcmp(config->streams, initial_snapshot, snapshot_bytes) != 0) {
            pthread_mutex_unlock(&mp4_faststart_mutex);
            free(initial_snapshot);
            pthread_mutex_unlock(&stream_save_mutex);
            return -1;
        }
        for (size_t i = 0; i < max_streams; i++) {
            init_stream_config_defaults(&config->streams[i]);
        }
        pthread_mutex_unlock(&mp4_faststart_mutex);
        free(initial_snapshot);

        log_info("No stream configurations found in database");
        pthread_mutex_unlock(&stream_save_mutex);
        return 0;
    }

    size_t load_capacity = (size_t)count < max_streams ? (size_t)count : max_streams;
    if ((size_t)count > max_streams) {
        log_warn("load_stream_configs: database has %d streams, truncating to configured limit %zu",
                 count, max_streams);
    }

    // Heap-allocate the temporary buffer; stream_config_t is large and the
    // configured capacity can be as high as MAX_STREAMS.
    stream_config_t *db_streams = calloc(load_capacity, sizeof(stream_config_t));
    if (!db_streams) {
        log_error("load_stream_configs: out of memory allocating %zu stream configs", load_capacity);
        free(initial_snapshot);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    int loaded = get_all_stream_configs(db_streams, (int)load_capacity);
    if (loaded < 0) {
        log_error("Failed to load stream configurations from database");
        free(db_streams);
        free(initial_snapshot);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    // Publish stream configurations under the same mutex used by snapshot readers.
    pthread_mutex_lock(&mp4_faststart_mutex);
    if (config->streams != initial_streams ||
        config->max_streams != initial_max_streams ||
        memcmp(config->streams, initial_snapshot, snapshot_bytes) != 0) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        free(db_streams);
        free(initial_snapshot);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    // Reset all slots to defaults first; populated DB rows override these defaults.
    for (size_t i = 0; i < max_streams; i++) {
        init_stream_config_defaults(&config->streams[i]);
    }

    // Copy stream configurations to config
    for (int i = 0; i < loaded; i++) {
        memcpy(&config->streams[i], &db_streams[i], sizeof(stream_config_t));
    }
    pthread_mutex_unlock(&mp4_faststart_mutex);
    free(db_streams);
    free(initial_snapshot);

    log_info("Loaded %d stream configurations from database", loaded);
    pthread_mutex_unlock(&stream_save_mutex);
    return loaded;
}

typedef struct {
    const char *name;
    int idx;
} db_name_index_entry_t;

static int db_name_index_cmp(const void *a, const void *b) {
    const db_name_index_entry_t *ea = a;
    const db_name_index_entry_t *eb = b;
    return strcmp(ea->name, eb->name);
}

// Save stream configurations to database with improved timeout protection
int save_stream_configs(config_t *config) {
    if (!config) return -1;
    pthread_mutex_lock(&stream_save_mutex);
    pthread_mutex_lock(&mp4_faststart_mutex);
    int max_streams = config->max_streams;
    stream_config_t *initial_streams = config->streams;
    if (!initial_streams || max_streams <= 0 || max_streams > MAX_STREAMS) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    stream_config_t *streams_snapshot = malloc((size_t)max_streams * sizeof(*streams_snapshot));
    if (!streams_snapshot) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        log_error("Failed to allocate stream snapshot");
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    memcpy(streams_snapshot, initial_streams,
           (size_t)max_streams * sizeof(*streams_snapshot));
    pthread_mutex_unlock(&mp4_faststart_mutex);
    
    int saved = 0;

    // We don't set an alarm here anymore - the caller should handle timeouts
    // The alarm is now set in handle_post_settings with a proper signal handler

    // Begin transaction
    if (begin_transaction() != 0) {
        log_error("Failed to begin transaction for saving stream configurations");
        free(streams_snapshot);
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    // Get existing stream configurations from database
    int count = count_stream_configs();
    if (count < 0) {
        log_error("Failed to count stream configurations in database");
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    
    // Always continue so initial in-memory stream configs can be inserted
    // into an empty database. Only skip existing-row loading work when count is zero.
    if (count > max_streams) {
        log_error("Cannot replace stream configurations: database has %d streams, exceeds max_streams=%d",
                  count, max_streams);
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    stream_config_t *db_streams = calloc((size_t)max_streams, sizeof(*db_streams));
    if (!db_streams) {
        log_error("save_stream_configs: out of memory");
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    int loaded = 0;
    if (count > 0) {
        loaded = get_all_stream_configs(db_streams, max_streams);
        if (loaded < 0) {
            log_error("Failed to load stream configurations from database");
            free(db_streams);
            free(streams_snapshot);
            rollback_transaction();
            pthread_mutex_unlock(&stream_save_mutex);
            return -1;
        }
    }

    /* Database-owned identity belongs to each matching stream, regardless of
     * whether other streams were added, removed, or renamed. */
    db_name_index_entry_t *db_name_index = NULL;
    if (loaded > 0) {
        db_name_index = calloc((size_t)loaded, sizeof(*db_name_index));
        if (!db_name_index) {
            log_error("save_stream_configs: out of memory");
            free(db_streams);
            free(streams_snapshot);
            rollback_transaction();
            pthread_mutex_unlock(&stream_save_mutex);
            return -1;
        }
        for (int j = 0; j < loaded; j++) {
            db_name_index[j].name = db_streams[j].name;
            db_name_index[j].idx = j;
        }
        qsort(db_name_index, (size_t)loaded, sizeof(*db_name_index), db_name_index_cmp);
    }

    for (int i = 0; i < max_streams; i++) {
        if (streams_snapshot[i].name[0] == '\0' || loaded <= 0) continue;

        db_name_index_entry_t key = {
            .name = streams_snapshot[i].name,
            .idx = -1
        };
        db_name_index_entry_t *found =
            bsearch(&key, db_name_index, (size_t)loaded, sizeof(*db_name_index), db_name_index_cmp);
        if (found) {
            int j = found->idx;
            safe_strcpy(streams_snapshot[i].camera_uuid,
                        db_streams[j].camera_uuid,
                        sizeof(streams_snapshot[i].camera_uuid), 0);
            safe_strcpy(streams_snapshot[i].location_uuid,
                        db_streams[j].location_uuid,
                        sizeof(streams_snapshot[i].location_uuid), 0);
        }
    }

    free(db_name_index);

    // Delete existing stream configurations
    // 'loaded' is bounded by max_streams (the calloc capacity)
    if (loaded > max_streams) loaded = max_streams;
    for (int i = 0; i < loaded; i++) {
        if (delete_stream_config(db_streams[i].name) != 0) {
            log_error("Failed to delete stream configuration: %s", db_streams[i].name);
            free(db_streams);
            free(streams_snapshot);
            rollback_transaction();
            pthread_mutex_unlock(&stream_save_mutex);
            return -1;
        }
    }
    free(db_streams);

    // Add stream configurations to database
    for (int i = 0; i < max_streams; i++) {
        if (strlen(streams_snapshot[i].name) > 0) {
            char stream_name[MAX_STREAM_NAME];
            safe_strcpy(stream_name, streams_snapshot[i].name,
                        sizeof(stream_name), 0);
            uint64_t result = add_stream_config(&streams_snapshot[i]);
            if (result == 0) {
                log_error("Failed to add stream configuration: %s", stream_name);
                free(streams_snapshot);
                rollback_transaction();
                pthread_mutex_unlock(&stream_save_mutex);
                return -1;
            }
            saved++;
        }
    }

    // Reload stable identities in one batch to avoid one query per stream.
    stream_config_t *reloaded_streams = calloc((size_t)max_streams, sizeof(*reloaded_streams));
    if (!reloaded_streams) {
        log_error("Failed to allocate stream identity reload buffer");
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    int reloaded_count = get_all_stream_configs(reloaded_streams, max_streams);
    if (reloaded_count < 0) {
        log_error("Failed to reload stream configurations after save");
        free(reloaded_streams);
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    int name_index_size = 1;
    while (name_index_size < (reloaded_count * 2)) name_index_size <<= 1;
    int *name_index_slots = (int *)malloc((size_t)name_index_size * sizeof(int));
    if (!name_index_slots) {
        log_error("Failed to allocate stream identity name index");
        free(reloaded_streams);
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    for (int i = 0; i < name_index_size; i++) name_index_slots[i] = -1;

    for (int j = 0; j < reloaded_count; j++) {
        int slot = stream_name_index_slot(reloaded_streams, name_index_slots,
                                          name_index_size, reloaded_streams[j].name);
        if (name_index_slots[slot] == -1) name_index_slots[slot] = j;
    }

    for (int i = 0; i < max_streams; i++) {
        if (strlen(streams_snapshot[i].name) == 0) continue;

        int slot = stream_name_index_slot(reloaded_streams, name_index_slots,
                                          name_index_size, streams_snapshot[i].name);

        bool found = false;
        if (name_index_slots[slot] != -1) {
            int idx = name_index_slots[slot];
            if (strcmp(streams_snapshot[i].name, reloaded_streams[idx].name) == 0) {
                streams_snapshot[i] = reloaded_streams[idx];
                found = true;
            }
        }

        if (!found) {
            log_error("Failed to reload stable identity for stream: %s",
                      streams_snapshot[i].name);
            free(name_index_slots);
            free(reloaded_streams);
            free(streams_snapshot);
            rollback_transaction();
            pthread_mutex_unlock(&stream_save_mutex);
            return -1;
        }
    }
    free(name_index_slots);
    free(reloaded_streams);

    int table_size = 1;
    while (table_size < (max_streams * 2)) table_size <<= 1;
    int *hash_slots = (int *)malloc((size_t)table_size * sizeof(int));
    if (!hash_slots) {
        free(streams_snapshot);
        log_error("Failed to allocate stream identity index");
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }
    for (int i = 0; i < table_size; i++) hash_slots[i] = -1;

    // Commit transaction
    if (commit_transaction() != 0) {
        log_error("Failed to commit transaction for saving stream configurations");
        // Try to rollback, but don't check the result since we're already in an error state
        free(hash_slots);
        free(streams_snapshot);
        rollback_transaction();
        pthread_mutex_unlock(&stream_save_mutex);
        return -1;
    }

    for (int i = 0; i < max_streams; i++) {
        if (streams_snapshot[i].name[0] == '\0') continue;
        int slot = stream_name_index_slot(streams_snapshot, hash_slots,
                                          table_size, streams_snapshot[i].name);
        if (slot >= 0 && hash_slots[slot] == -1) hash_slots[slot] = i;
    }

    pthread_mutex_lock(&mp4_faststart_mutex);
    if (config->streams != initial_streams || config->max_streams != max_streams) {
        pthread_mutex_unlock(&mp4_faststart_mutex);
        free(hash_slots);
        free(streams_snapshot);
        log_warn("Stream destination changed after database save; stable identities will reload later");
        pthread_mutex_unlock(&stream_save_mutex);
        return saved;
    }
    for (int j = 0; j < max_streams; j++) {
        if (config->streams[j].name[0] == '\0') continue;
        int slot = stream_name_index_slot(streams_snapshot, hash_slots,
                                          table_size, config->streams[j].name);
        if (slot >= 0 && hash_slots[slot] != -1) {
            int idx = hash_slots[slot];
            safe_strcpy(config->streams[j].camera_uuid,
                        streams_snapshot[idx].camera_uuid,
                        sizeof(config->streams[j].camera_uuid), 0);
            safe_strcpy(config->streams[j].location_uuid,
                        streams_snapshot[idx].location_uuid,
                        sizeof(config->streams[j].location_uuid), 0);
        }
    }
    pthread_mutex_unlock(&mp4_faststart_mutex);

    free(hash_slots);
    free(streams_snapshot);
    log_info("Saved %d stream configurations to database", saved);
    pthread_mutex_unlock(&stream_save_mutex);
    return saved;
}

// Global variable to store the custom config path
static char g_custom_config_path[MAX_PATH_LENGTH] = {0};

// Global variable to store the actual loaded config path
static char g_loaded_config_path[MAX_PATH_LENGTH] = {0};

// Function to set the custom config path
// Validates the path length and rejects path-traversal parent components ("..") before storing.
void set_custom_config_path(const char *path) {
    if (!path || path[0] == '\0') return;

    // Enforce maximum C-string length (strlen checks up to the first terminator)
    size_t provided_len = strlen(path);
    if (provided_len >= MAX_PATH_LENGTH) {
        log_warn("Custom config path too long, ignoring");
        return;
    }

    // Reject path traversal components ("..") exactly, not prefixes like "..data"
    bool has_parent_component = false;
    const char *component_start = path;
    const char *p = path;
    while (1) {
        if (*p == '/' || *p == '\0') {
            size_t comp_len = (size_t)(p - component_start);
            if (comp_len == 2 && component_start[0] == '.' && component_start[1] == '.') {
                has_parent_component = true;
                break;
            }

            if (*p == '\0') break;
            component_start = p + 1;
        }
        ++p;
    }

    if (has_parent_component) {
        log_warn("Custom config path contains path traversal sequence, ignoring: %s", path);
        return;
    }

    pthread_mutex_lock(&config_load_mutex);
    safe_strcpy(g_custom_config_path, path, MAX_PATH_LENGTH, 0);
    log_info("Custom config path set to: %s", g_custom_config_path);
    pthread_mutex_unlock(&config_load_mutex);
}

// Return a thread-local snapshot so callers never observe a concurrent update.
const char* get_custom_config_path(void) {
    static _Thread_local char snapshot[MAX_PATH_LENGTH];
    pthread_mutex_lock(&config_load_mutex);
    safe_strcpy(snapshot, g_custom_config_path, sizeof(snapshot), 0);
    pthread_mutex_unlock(&config_load_mutex);
    return snapshot[0] ? snapshot : NULL;
}

// Return a thread-local snapshot so callers never observe a concurrent reload.
const char* get_loaded_config_path(void) {
    static _Thread_local char snapshot[MAX_PATH_LENGTH];
    pthread_mutex_lock(&config_load_mutex);
    safe_strcpy(snapshot, g_loaded_config_path, sizeof(snapshot), 0);
    pthread_mutex_unlock(&config_load_mutex);
    return snapshot[0] ? snapshot : NULL;
}

// Function to set the loaded config path
static void set_loaded_config_path(const char *path) {
    if (!path || path[0] == '\0') return;

    // Prevent silent truncation of resolved paths that exceed storage capacity.
    size_t len = strnlen(path, MAX_PATH_LENGTH);
    if (len >= MAX_PATH_LENGTH) {
        log_warn("Loaded config path too long, ignoring");
        return;
    }

    safe_strcpy(g_loaded_config_path, path, MAX_PATH_LENGTH, 0);
    log_info("Loaded config path set to: %s", g_loaded_config_path);
}

// Load configuration into a private destination. The public wrapper publishes
// it only after every parse, validation, and directory check succeeds.
static int load_config_into(config_t *config) {
    if (!config) return -1;

    // Reset loaded-path tracking for this load attempt.
    // It will be set again only if a config file is successfully loaded.
    g_loaded_config_path[0] = '\0';

    bool ini_present[ENV_MAPPING_COUNT] = {false};
    
    // Load default configuration
    load_default_config(config);

    // Fail fast if defaults could not initialize required stream state.
    // This prevents continuing with a partially initialized config.
    if (config->streams == NULL || config->max_streams <= 0) {
        log_error("Failed to initialize default stream configuration");
        return -1;
    }
    
    int loaded = 0;
    
    // First try to load from custom config path if specified
    if (g_custom_config_path[0] != '\0') {
        if (access(g_custom_config_path, R_OK) == 0) {
            // Canonicalise the path via realpath() so that any remaining ".." or
            // symlink components are resolved before the file is opened.
            char resolved_custom_path[PATH_MAX];
            const char *canon_path = realpath(g_custom_config_path, resolved_custom_path);
            if (!canon_path) {
                log_error("Failed to resolve config path '%s': %s",
                          g_custom_config_path, strerror(errno));
                return -1;
            } else if (load_config_from_file(canon_path, config, ini_present) == 0) {
                log_info("Loaded configuration from custom path: %s", canon_path);
                set_loaded_config_path(canon_path);
                loaded = 1;
            } else {
                log_error("Failed to load configuration from custom path: %s", canon_path);
                return -1;
            }
        } else {
            log_error("Custom config file not accessible: %s", g_custom_config_path);
            return -1;
        }
    }
    
    // If no custom config or failed to load, try default paths
    if (!loaded) {
        // Try to load from config file - INI format only
        const char *config_paths[] = {
            "./lightnvr.ini",             // Current directory INI format
            "/etc/lightnvr/lightnvr.ini", // System directory INI format
            "./config/lightnvr.ini",      // Subdirectory (dev/repo layout)
            NULL
        };

        for (int i = 0; config_paths[i] != NULL && !loaded; i++) {
            if (access(config_paths[i], R_OK) == 0) {
                char resolved_default_path[PATH_MAX];
                const char *canon_default_path = realpath(config_paths[i], resolved_default_path);
                if (!canon_default_path) {
                    log_error("Failed to resolve config path '%s': %s",
                              config_paths[i], strerror(errno));
                    continue;
                }

                if (load_config_from_file(canon_default_path, config, ini_present) == 0) {
                    log_info("Loaded configuration from %s", canon_default_path);
                    set_loaded_config_path(canon_default_path);
                    loaded = 1;
                    break;
                } else {
                    log_error("Failed to load configuration from %s", canon_default_path);
                    return -1;
                }
            }
        }
    }

    if (!loaded) {
        log_warn("No configuration file found, using defaults");
    }

    // Apply environment variable overrides
    // This allows LIGHTNVR_ prefixed env vars to set config values
    // that are not already set in the config file (useful for container deployments)
    pthread_mutex_lock(&mp4_faststart_mutex);
    apply_env_overrides(config, ini_present);

    // Set the web root default before validation checks required paths.
    if (config->web_root[0] == '\0') {
        safe_strcpy(config->web_root, "/var/www/lightnvr", sizeof(config->web_root), 0);
    }

    // Validate configuration while holding the same mutex used by config snapshots/readers
    if (validate_config(config) != 0) {
        log_error("Invalid configuration");
        pthread_mutex_unlock(&mp4_faststart_mutex);
        return -1;
    }
    pthread_mutex_unlock(&mp4_faststart_mutex);

    // Add logging to debug
    log_info("Using web root: %s", config->web_root);

    // Make sure the directory exists
    struct stat st;
    if (stat(config->web_root, &st) != 0 || !S_ISDIR(st.st_mode)) {
        log_warn("Web root directory %s does not exist or is not a directory", config->web_root);
        // Possibly create it or use a fallback
    }
    
    // Ensure directories exist
    if (ensure_directories(config) != 0) {
        log_error("Failed to create required directories");
        return -1;
    }
    
    return 0;
}

int load_config(config_t *config) {
    if (!config) return -1;

    pthread_mutex_lock(&config_load_mutex);

    config_t original;
    stream_config_t *original_streams = NULL;
    pthread_mutex_lock(&mp4_faststart_mutex);
    memcpy(&original, config, sizeof(original));
    if (config->streams) {
        if (config->max_streams <= 0 || config->max_streams > MAX_STREAMS ||
            (size_t)config->max_streams > SIZE_MAX / sizeof(*original_streams)) {
            pthread_mutex_unlock(&mp4_faststart_mutex);
            pthread_mutex_unlock(&config_load_mutex);
            return -1;
        }
        size_t bytes = (size_t)config->max_streams * sizeof(*original_streams);
        original_streams = malloc(bytes);
        if (!original_streams) {
            pthread_mutex_unlock(&mp4_faststart_mutex);
            pthread_mutex_unlock(&config_load_mutex);
            return -1;
        }
        memcpy(original_streams, config->streams, bytes);
    }
    pthread_mutex_unlock(&mp4_faststart_mutex);

    char previous_loaded_path[MAX_PATH_LENGTH];
    safe_strcpy(previous_loaded_path, g_loaded_config_path,
                sizeof(previous_loaded_path), 0);
    config_t next_config = {0};
    int result = load_config_into(&next_config);
    if (result == 0) {
        pthread_mutex_lock(&mp4_faststart_mutex);
        bool changed = memcmp(config, &original, sizeof(original)) != 0;
        if (!changed && original_streams) {
            changed = memcmp(config->streams, original_streams,
                             (size_t)original.max_streams * sizeof(*original_streams)) != 0;
        }
        if (!changed) {
            if (config->streams && next_config.streams &&
                config->max_streams == next_config.max_streams) {
                stream_config_t *preserved_streams = config->streams;
                memcpy(preserved_streams, next_config.streams,
                       (size_t)next_config.max_streams * sizeof(*preserved_streams));
                *config = next_config;
                config->streams = preserved_streams;
            } else {
                stream_config_t *old_streams = config->streams;
                *config = next_config;
                next_config.streams = NULL;
                free(old_streams);
            }
        } else {
            result = -1;
        }
        pthread_mutex_unlock(&mp4_faststart_mutex);
    }
    if (result != 0) {
        safe_strcpy(g_loaded_config_path, previous_loaded_path,
                    sizeof(g_loaded_config_path), 0);
    }
    free(next_config.streams);
    free(original_streams);
    pthread_mutex_unlock(&config_load_mutex);
    return result;
}

static int copy_config_fd(int source_fd, int destination_fd) {
    if (ftruncate(destination_fd, 0) != 0) return -1;
    char buffer[16384];
    off_t offset = 0;
    for (;;) {
        ssize_t count = pread(source_fd, buffer, sizeof(buffer), offset);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return -1;
        if (count == 0) break;
        ssize_t written = 0;
        while (written < count) {
            ssize_t n = pwrite(destination_fd, buffer + written,
                               (size_t)(count - written), offset + written);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) return -1;
            written += n;
        }
        offset += count;
    }
    return fsync(destination_fd);
}

/* Bind mounts and read-only parent directories cannot accept rename. Keep a
 * private, synced backup until the in-place copy has completed or recovered. */

/* Closing any descriptor for the same file can release process-scoped fcntl
 * locks. Serialize every close of the original with in-place publication. */
static void close_original_config_fd(int fd) {
    if (fd < 0) return;
    pthread_mutex_lock(&config_in_place_mutex);
    close(fd);
    pthread_mutex_unlock(&config_in_place_mutex);
}

/* Caller holds config_in_place_mutex across target revalidation and publish. */
static int publish_config_in_place_locked(int dir_fd, const char *filename,
                                   const struct stat *original_stat,
                                   int original_fd, int staged_fd) {
    if (original_fd < 0 || !original_stat) return -1;

    struct flock lock = {
        .l_type = F_WRLCK,
        .l_whence = SEEK_SET,
        .l_start = 0,
        .l_len = 0
    };
    if (fcntl(original_fd, F_SETLKW, &lock) != 0) {
        return -1;
    }

    int read_fd = openat(dir_fd, filename,
                         O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    struct stat current;
    if (read_fd < 0 || fstat(read_fd, &current) != 0 ||
        !S_ISREG(current.st_mode) ||
        current.st_dev != original_stat->st_dev ||
        current.st_ino != original_stat->st_ino || current.st_nlink != 1) {
        if (read_fd >= 0) close(read_fd);
        lock.l_type = F_UNLCK;
        (void)fcntl(original_fd, F_SETLK, &lock);
        return -1;
    }
    char backup_path[] = "/tmp/lightnvr-config-backup-XXXXXX";
#if defined(__linux__)
    int backup_fd = mkostemp(backup_path, O_CLOEXEC);
#else
    int backup_fd = mkstemp(backup_path);
    if (backup_fd >= 0) {
        int fd_flags = fcntl(backup_fd, F_GETFD);
        if (fd_flags < 0 || fcntl(backup_fd, F_SETFD, fd_flags | FD_CLOEXEC) != 0) {
            close(backup_fd);
            unlink(backup_path);
            backup_fd = -1;
        }
    }
#endif
    if (backup_fd < 0) {
        close(read_fd);
        lock.l_type = F_UNLCK;
        (void)fcntl(original_fd, F_SETLK, &lock);
        return -1;
    }
    int result = copy_config_fd(read_fd, backup_fd);
    if (result != 0) {
        close(read_fd);
        close(backup_fd);
        unlink(backup_path);
        lock.l_type = F_UNLCK;
        (void)fcntl(original_fd, F_SETLK, &lock);
        return -1;
    }
    result = copy_config_fd(staged_fd, original_fd);
    if (result != 0) {
        if (copy_config_fd(backup_fd, original_fd) != 0) {
            log_error("Could not restore config; private backup retained at %s", backup_path);
            close(read_fd);
            close(backup_fd);
            lock.l_type = F_UNLCK;
            (void)fcntl(original_fd, F_SETLK, &lock);
            return -1;
        }
    }
    close(read_fd);
    close(backup_fd);
    unlink(backup_path);
    lock.l_type = F_UNLCK;
    (void)fcntl(original_fd, F_SETLK, &lock);
    return result;
}

// Save configuration to file in INI format
static int save_config_snapshot(const config_t *config, const char *path) {
    if (!config) {
        log_error("Invalid config parameter for save_config: config=%p", config);
        return -1;
    }
    struct {
        const char *name;
        const char *value;
        size_t capacity;
    } validated_fields[] = {
        {"turn_username", config->turn_username, sizeof(config->turn_username)},
        {"turn_password", config->turn_password, sizeof(config->turn_password)},
        {"mqtt_username", config->mqtt_username, sizeof(config->mqtt_username)},
        {"mqtt_password", config->mqtt_password, sizeof(config->mqtt_password)},
        {"mqtt_client_id", config->mqtt_client_id, sizeof(config->mqtt_client_id)},
        {"mqtt_topic_prefix", config->mqtt_topic_prefix, sizeof(config->mqtt_topic_prefix)},
        {"mqtt_broker_host", config->mqtt_broker_host, sizeof(config->mqtt_broker_host)},
        {"turn_server_url", config->turn_server_url, sizeof(config->turn_server_url)},
        {"mqtt_ha_discovery_prefix", config->mqtt_ha_discovery_prefix, sizeof(config->mqtt_ha_discovery_prefix)},
        {"db_post_backup_script", config->db_post_backup_script, sizeof(config->db_post_backup_script)},
        {"web_username", config->web_username, sizeof(config->web_username)},
        {"api_detection_detector_name", config->api_detection_detector_name,
         sizeof(config->api_detection_detector_name)},
        {"health.profile", config->health.profile, sizeof(config->health.profile)},
        {"health.hardware_provider", config->health.hardware_provider, sizeof(config->health.hardware_provider)},
        {"api_detection_backend", config->api_detection_backend, sizeof(config->api_detection_backend)},
        {"api_detection_format", config->api_detection_format, sizeof(config->api_detection_format)},
        {"detection_engine.delegate", config->detection_engine.delegate, sizeof(config->detection_engine.delegate)},
        {"mp4_directory_format", config->mp4_directory_format, sizeof(config->mp4_directory_format)},
        {"default_playback_transport", config->default_playback_transport, sizeof(config->default_playback_transport)},
        {"pid_file", config->pid_file, sizeof(config->pid_file)},
        {"log_file", config->log_file, sizeof(config->log_file)},
        {"syslog_ident", config->syslog_ident, sizeof(config->syslog_ident)},
        {"storage_path", config->storage_path, sizeof(config->storage_path)},
        {"storage_path_hls", config->storage_path_hls, sizeof(config->storage_path_hls)},
        {"mp4_storage_path", config->mp4_storage_path, sizeof(config->mp4_storage_path)},
        {"swap_file", config->swap_file, sizeof(config->swap_file)},
        {"hw_accel_device", config->hw_accel_device, sizeof(config->hw_accel_device)},
        {"db_path", config->db_path, sizeof(config->db_path)},
        {"web_root", config->web_root, sizeof(config->web_root)},
        {"web_bind_ip", config->web_bind_ip, sizeof(config->web_bind_ip)},
        {"web_ssl_cert_path", config->web_ssl_cert_path, sizeof(config->web_ssl_cert_path)},
        {"web_ssl_key_path", config->web_ssl_key_path, sizeof(config->web_ssl_key_path)},
        {"models_path", config->models_path, sizeof(config->models_path)},
        {"trusted_proxy_cidrs", config->trusted_proxy_cidrs, sizeof(config->trusted_proxy_cidrs)},
        {"api_detection_url", config->api_detection_url, sizeof(config->api_detection_url)},
        {"go2rtc_config_dir", config->go2rtc_config_dir, sizeof(config->go2rtc_config_dir)},
        {"go2rtc_binary_path", config->go2rtc_binary_path, sizeof(config->go2rtc_binary_path)},
        {"go2rtc_stun_server", config->go2rtc_stun_server, sizeof(config->go2rtc_stun_server)},
        {"go2rtc_external_ip", config->go2rtc_external_ip, sizeof(config->go2rtc_external_ip)},
        {"go2rtc_ice_servers", config->go2rtc_ice_servers, sizeof(config->go2rtc_ice_servers)},
        {"onvif_discovery_network", config->onvif_discovery_network,
         sizeof(config->onvif_discovery_network)},
    };

    for (size_t i = 0; i < sizeof(validated_fields) / sizeof(validated_fields[0]); ++i) {
        if (contains_unsupported_ini_credential_chars(validated_fields[i].value,
                                                      validated_fields[i].capacity)) {
            log_error("Configuration field '%s' contains unsupported INI characters or boundary whitespace; refusing to save",
                      validated_fields[i].name);
            return -1;
        }
    }
    
    // If no path is specified, try tracked paths then well-known defaults
    char save_path_buf[PATH_MAX];
    const char *save_path = NULL;
    if (path && path[0] != '\0') {
        if (snprintf(save_path_buf, sizeof(save_path_buf), "%s", path) >= (int)sizeof(save_path_buf)) {
            log_error("Specified save path is too long");
            return -1;
        }
        save_path = save_path_buf;
    } else {
        pthread_mutex_lock(&config_load_mutex);
        const char *loaded_path = g_loaded_config_path[0] ? g_loaded_config_path : NULL;
        if (loaded_path && loaded_path[0] != '\0') {
            if (snprintf(save_path_buf, sizeof(save_path_buf), "%s", loaded_path) >= (int)sizeof(save_path_buf)) {
                pthread_mutex_unlock(&config_load_mutex);
                log_error("Loaded config path is too long");
                return -1;
            }
            save_path = save_path_buf;
        } else {
            const char *custom_path = g_custom_config_path[0] ? g_custom_config_path : NULL;
            if (custom_path && custom_path[0] != '\0') {
                if (snprintf(save_path_buf, sizeof(save_path_buf), "%s", custom_path) >= (int)sizeof(save_path_buf)) {
                    pthread_mutex_unlock(&config_load_mutex);
                    log_error("Custom config path is too long");
                    return -1;
                }
                save_path = save_path_buf;
            }
        }
        pthread_mutex_unlock(&config_load_mutex);

        if (!save_path) {
            // Fall back to well-known default locations (writable check)
            static const char *defaults[] = {
                "./lightnvr.ini",
                "/etc/lightnvr/lightnvr.ini",
                "./config/lightnvr.ini",
                NULL
            };
            for (int i = 0; defaults[i]; i++) {
                if (access(defaults[i], W_OK) == 0) {
                    save_path = defaults[i];
                    log_info("Using fallback config path for save: %s", save_path);
                    break;
                }
            }
        }
        if (!save_path) {
            log_error("No path specified and no loaded config path available");
            return -1;
        }
    }
    
    log_info("Attempting to save configuration to %s", save_path);
    if (strnlen(save_path, MAX_PATH_LENGTH) == MAX_PATH_LENGTH) {
        log_error("Config path exceeds the supported length");
        return -1;
    }
    
    // Check if directory exists and is writable
    char dir_path[MAX_PATH_LENGTH];
    safe_strcpy(dir_path, save_path, MAX_PATH_LENGTH, 0);
    
    // Get directory part
    char *last_slash = strrchr(dir_path, '/');
    if (last_slash) {
        if (last_slash == dir_path) {
            // Root-level destination like "/lightnvr.ini" -> directory is "/"
            dir_path[1] = '\0';
        } else {
            *last_slash = '\0'; // Truncate at last slash to get directory
        }
        
        // Check if directory exists
        struct stat st;
        if (stat(dir_path, &st) != 0) {
            log_warn("Directory %s does not exist, attempting to create it", dir_path);
            if (mkdir_recursive(dir_path) != 0) {
                log_error("Failed to create directory %s: %s", dir_path, strerror(errno));
                return -1;
            }
        } else if (!S_ISDIR(st.st_mode)) {
            log_error("Path %s exists but is not a directory", dir_path);
            return -1;
        }

        // Only require directory write permission when a new file may need to be created.
        // Updating an existing writable file in place does not require writable parent dir.
        struct stat file_st;
        if (stat(save_path, &file_st) == 0) {
            if (!S_ISREG(file_st.st_mode)) {
                log_error("Path %s exists but is not a regular file", save_path);
                return -1;
            }
        } else if (errno == ENOENT) {
            if (access(dir_path, W_OK) != 0) {
                log_error("Directory %s is not writable: %s", dir_path, strerror(errno));
                return -1;
            }
        } else {
            log_error("Failed to inspect %s: %s", save_path, strerror(errno));
            return -1;
        }
    }
    
    // Build a canonical path by resolving the directory component with realpath()
    // and rejoining the basename. This neutralises any ".." or symlink traversal
    // remaining in save_path before the file descriptor is opened.
    char canonical_save_path[PATH_MAX];
    char resolved_dir[PATH_MAX];
    char validated_filename[MAX_PATH_LENGTH];
    {
        char tmp[MAX_PATH_LENGTH];
        safe_strcpy(tmp, save_path, MAX_PATH_LENGTH, 0);

        const char *fname;
        char fname_buf[MAX_PATH_LENGTH];

        char *sl = strrchr(tmp, '/');
        if (sl) {
            safe_strcpy(fname_buf, sl + 1, MAX_PATH_LENGTH, 0);
            fname = fname_buf;
            if (sl == tmp) {
                /* Root-level path, e.g. "/lightnvr.ini": keep directory as "/" */
                tmp[0] = '/';
                tmp[1] = '\0';
            } else {
                *sl = '\0'; /* tmp is now the directory portion */
            }
            if (realpath(tmp, resolved_dir) == NULL) {
                log_error("Cannot resolve config directory '%s': %s", tmp, strerror(errno));
                return -1;
            }
        } else {
            safe_strcpy(fname_buf, tmp, MAX_PATH_LENGTH, 0);
            fname = fname_buf;
            /* No directory separator — resolve CWD as the directory. */
            char cwd[PATH_MAX];
            if (getcwd(cwd, sizeof(cwd)) == NULL ||
                realpath(cwd, resolved_dir) == NULL) {
                log_error("Cannot resolve current working directory: %s", strerror(errno));
                return -1;
            }
        }

        /* Validate the filename component: reject empty names, names
         * containing '/' (shouldn't happen after the split above, but
         * defence-in-depth), and the special names ".." / "." which would
         * escape the resolved directory. */
        if (fname[0] == '\0' || strchr(fname, '/') != NULL ||
            strcmp(fname, "..") == 0 || strcmp(fname, ".") == 0) {
            log_error("Invalid config filename: '%s'", fname);
            return -1;
        }

        /* Explicit new destinations must use the config extension. A path
         * already selected by the loader or CLI may have another suffix. */
        size_t fname_len = strlen(fname);
        if (fname_len < 4 || strcmp(fname + fname_len - 4, ".ini") != 0) {
            pthread_mutex_lock(&config_load_mutex);
            bool tracked_path =
                (g_loaded_config_path[0] && strcmp(save_path, g_loaded_config_path) == 0) ||
                (g_custom_config_path[0] && strcmp(save_path, g_custom_config_path) == 0);
            pthread_mutex_unlock(&config_load_mutex);
            if (!tracked_path) {
                log_error("Config filename must end with .ini or match the tracked config path: '%s'", fname);
                return -1;
            }
        }

        int n = snprintf(canonical_save_path, sizeof(canonical_save_path),
                         "%s/%s", resolved_dir, fname);
        if (n < 0 || (size_t)n >= sizeof(canonical_save_path)) {
            log_error("Canonical config path too long");
            return -1;
        }

        int fname_written = snprintf(validated_filename, sizeof(validated_filename), "%s", fname);
        if (fname_written < 0 || (size_t)fname_written >= sizeof(validated_filename)) {
            log_error("Config filename too long: '%s'", fname);
            return -1;
        }
    }

    // Open the config file with 0600 permissions so passwords written to it
    // are not world-readable. Using open()+fdopen() instead of fopen() lets us
    // specify the mode explicitly and avoid relying on the process umask.
    //
    // Security: open the file relative to a trusted directory fd so the final
    // file open is anchored to the realpath()-resolved directory while the
    // untrusted portion is limited to a validated basename.
    int dir_fd = open(resolved_dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (dir_fd < 0) {
        log_error("Could not open config directory for writing: %s (error: %s)", resolved_dir, strerror(errno));
        return -1;
    }

    int original_fd = openat(dir_fd, validated_filename,
                             O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    bool target_exists = original_fd >= 0;
    struct stat config_stat = {0};
    if (!target_exists) {
        if (errno == ENOENT) {
            /* Target does not yet exist; creation path below will handle it. */
        } else if (errno == EACCES || errno == EPERM) {
            /* Cannot open for inspection (for example legacy root-owned 0600), but
             * we may still be allowed to replace the directory entry atomically.
             * Validate metadata without following symlinks. */
            if (fstatat(dir_fd, validated_filename, &config_stat, AT_SYMLINK_NOFOLLOW) != 0) {
                log_error("Could not stat config file for inspection: %s", strerror(errno));
                close(dir_fd);
                return -1;
            }
            if (!S_ISREG(config_stat.st_mode) || config_stat.st_nlink != 1) {
                log_error("Config save target must be a regular file with one link: %s", canonical_save_path);
                close(dir_fd);
                return -1;
            }
            target_exists = true;
            original_fd = -1;
        } else {
            log_error("Could not open config file for inspection: %s", strerror(errno));
            close(dir_fd);
            return -1;
        }
    }
    if (target_exists && original_fd >= 0) {
        if (fstat(original_fd, &config_stat) != 0 ||
            !S_ISREG(config_stat.st_mode) || config_stat.st_nlink != 1) {
            log_error("Config save target must be a regular file with one link: %s", canonical_save_path);
            close_original_config_fd(original_fd);
            close(dir_fd);
            return -1;
        }
        close_original_config_fd(original_fd);
        original_fd = openat(dir_fd, validated_filename,
                             O_RDWR | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (original_fd >= 0) {
            struct stat reopened_stat;
            if (fstat(original_fd, &reopened_stat) != 0 ||
                !S_ISREG(reopened_stat.st_mode) || reopened_stat.st_nlink != 1 ||
                reopened_stat.st_dev != config_stat.st_dev ||
                reopened_stat.st_ino != config_stat.st_ino) {
                log_error("Config save target changed before reopening: %s", canonical_save_path);
                close_original_config_fd(original_fd);
                close(dir_fd);
                return -1;
            }
            if (fchmod(original_fd, 0600) != 0) {
                if (errno != EPERM) {
                    log_error("Could not restrict config file: %s", strerror(errno));
                    close_original_config_fd(original_fd);
                    close(dir_fd);
                    return -1;
                }
                /* A legacy root-owned file can only be replaced, not rewritten. */
                close_original_config_fd(original_fd);
                original_fd = -1;
            }
        } else if (errno == EACCES || errno == EPERM) {
            /* Exists but not writable: allow replacement path when directory permits it. */
            original_fd = -1;
        } else {
            log_error("Could not open config file for writing: %s", strerror(errno));
            close(dir_fd);
            return -1;
        }
    }

    char replacement_name[96] = {0};
    char external_staging_path[] = "/tmp/lightnvr-config-stage-XXXXXX";
    bool external_staging = false;
    static atomic_uint replacement_sequence = 0;
    int config_fd = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        snprintf(replacement_name, sizeof(replacement_name),
                 ".lightnvr-config-%ld-%u.tmp", (long)getpid(),
                 atomic_fetch_add(&replacement_sequence, 1));
        config_fd = openat(dir_fd, replacement_name,
            O_RDWR | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (config_fd >= 0 || errno != EEXIST) break;
    }
    if (config_fd < 0 && original_fd >= 0 &&
        (errno == EACCES || errno == EROFS)) {
        /* A writable existing file may live in an unwritable directory. */
#if defined(__GLIBC__) || defined(__linux__)
        config_fd = mkostemp(external_staging_path, O_CLOEXEC);
#else
        config_fd = mkstemp(external_staging_path);
        if (config_fd >= 0) {
            int fd_flags = fcntl(config_fd, F_GETFD);
            if (fd_flags < 0 || fcntl(config_fd, F_SETFD, fd_flags | FD_CLOEXEC) != 0) {
                close(config_fd);
                unlink(external_staging_path);
                config_fd = -1;
            }
        }
#endif
        if (config_fd >= 0) external_staging = true;
    }
    if (config_fd < 0) {
        log_error("Could not prepare private config staging file: %s", strerror(errno));
        close_original_config_fd(original_fd);
        close(dir_fd);
        return -1;
    }
    if (fchmod(config_fd, 0600) != 0) {
        log_error("Could not prepare private config file: %s", strerror(errno));
        close(config_fd);
        if (external_staging) unlink(external_staging_path);
        else unlinkat(dir_fd, replacement_name, 0);
        close_original_config_fd(original_fd);
        close(dir_fd);
        return -1;
    }

    FILE *file = fdopen(config_fd, "w");
    if (!file) {
        log_error("Could not open config file for writing: %s (error: %s)", canonical_save_path, strerror(errno));
        close(config_fd);
        if (external_staging) unlink(external_staging_path);
        else unlinkat(dir_fd, replacement_name, 0);
        close_original_config_fd(original_fd);
        close(dir_fd);
        return -1;
    }
    
    // Write header
    fprintf(file, "; LightNVR Configuration File (INI format)\n\n");
    
    // Write general settings
    fprintf(file, "[general]\n");
    fprintf(file, "pid_file = %s\n", config->pid_file);
    fprintf(file, "log_file = %s\n", config->log_file);
    fprintf(file, "log_level = %d  ; 0=ERROR, 1=WARN, 2=INFO, 3=DEBUG\n", config->log_level);
    fprintf(file, "syslog_enabled = %s\n", config->syslog_enabled ? "true" : "false");
    fprintf(file, "syslog_ident = %s\n", config->syslog_ident);

    // Convert facility number to name for readability.
    // Preserve values not explicitly mapped here by writing them numerically.
    const char *facility_name = NULL;
    switch (config->syslog_facility) {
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
        default: break;
    }
    if (facility_name) {
        fprintf(file, "syslog_facility = %s  ; Syslog facility for system logging\n\n", facility_name);
    } else {
        fprintf(file, "syslog_facility = %d  ; Syslog facility for system logging\n\n",
                config->syslog_facility);
    }

    // Structured condition overrides intentionally are not written here; they
    // are one canonical, bounded system_settings value.
    fprintf(file, "[health]\n");
    fprintf(file, "enabled = %s\n", config->health.enabled ? "true" : "false");
    fprintf(file, "profile = %s\n", config->health.profile);
    fprintf(file, "fast_interval_seconds = %u\n",
            config->health.fast_interval_seconds);
    fprintf(file, "normal_interval_seconds = %u\n",
            config->health.normal_interval_seconds);
    fprintf(file, "slow_interval_seconds = %u\n",
            config->health.slow_interval_seconds);
    fprintf(file, "device_interval_seconds = %u\n",
            config->health.device_interval_seconds);
    fprintf(file, "write_probe_enabled = %s\n",
            config->health.write_probe_enabled ? "true" : "false");
    fprintf(file, "hardware_provider = %s\n",
            config->health.hardware_provider);
    fprintf(file, "presence_interval_seconds = %u\n",
            config->health.presence_interval_seconds);
    fprintf(file, "incident_retention_days = %u\n\n",
            config->health.incident_retention_days);
    
    // Write storage settings
    fprintf(file, "[storage]\n");
    fprintf(file, "path = %s\n", config->storage_path);
    
    // Write storage_path_hls if it's specified
    if (config->storage_path_hls[0] != '\0') {
        fprintf(file, "path_hls = %s  ; Dedicated path for HLS segments\n", config->storage_path_hls);
    }
    
    fprintf(file, "max_size = %llu  ; 0 means unlimited, otherwise bytes\n", (unsigned long long)config->max_storage_size);
    fprintf(file, "retention_days = %d\n", config->retention_days);
    fprintf(file, "auto_delete_oldest = %s\n", config->auto_delete_oldest ? "true" : "false");
    fprintf(file, "mp4_faststart = %s  ; false avoids the post-segment rewrite (less I/O on NAS/HDD)\n",
            config_get_mp4_faststart(config) ? "true" : "false");
    fprintf(file, "min_free_pct = %d  ; keep at least this %% of the volume free (0 disables capacity cap)\n",
            config->storage_min_free_pct);
    fprintf(file, "pressure_warning_pct = %.17g\n", config->storage_pressure_warning_pct);
    fprintf(file, "pressure_critical_pct = %.17g\n", config->storage_pressure_critical_pct);
    fprintf(file, "pressure_emergency_pct = %.17g\n\n", config->storage_pressure_emergency_pct);

    // Write MP4 recording settings
    fprintf(file, "; New recording format options\n");
    fprintf(file, "record_mp4_directly = %s\n", config->record_mp4_directly ? "true" : "false");
    if (config->mp4_storage_path[0] != '\0') {
        fprintf(file, "mp4_path = %s\n", config->mp4_storage_path);
    }
    fprintf(file, "mp4_directory_format = %s  ; flat, year_month, or year_month_day\n",
            config->mp4_directory_format);
    fprintf(file, "mp4_segment_duration = %d\n", config->mp4_segment_duration);
    fprintf(file, "mp4_retention_days = %d\n\n", config->mp4_retention_days);

    // Write thumbnail/grid view settings
    fprintf(file, "; Thumbnail preview settings\n");
    fprintf(file, "generate_thumbnails = %s\n", config->generate_thumbnails ? "true" : "false");
    fprintf(file, "; Thumbnails per recording: 1 = single first-frame thumb (saves CPU on slow hardware); 3 = start/middle/end with hover cycling\n");
    fprintf(file, "thumbnails_per_recording = %d\n\n", config->thumbnails_per_recording);

    // Write models settings
    fprintf(file, "[models]\n");
    fprintf(file, "path = %s\n\n", config->models_path);

    // Write general detection behaviour settings (apply to all backends)
    fprintf(file, "[detection]\n");
    fprintf(file, "playback_limit = %d  ; Rows per playback query (0 = unlimited)\n",
            config->playback_detection_limit);
    fprintf(file, "grace_period = %d  ; Seconds after last detection before entering post-buffer (0-60, default: 2)\n\n",
            config->detection_grace_period);

    // Write API detection settings
    fprintf(file, "[api_detection]\n");
    fprintf(file, "url = %s\n", config->api_detection_url);
    fprintf(file, "backend = %s\n", config->api_detection_backend);
    fprintf(file, "format = %s  ; Request format: light-object-detect (multipart upload) or doods2 (JSON body)\n",
            config->api_detection_format);
    fprintf(file, "detector_name = %s  ; DOODS2 only: detector_name sent with each request\n",
            config->api_detection_detector_name);
    fprintf(file, "detection_threshold = %d  ; Default confidence threshold (0-100%%)\n", config->default_detection_threshold);
    fprintf(file, "pre_detection_buffer = %d\n", config->default_pre_detection_buffer);
    fprintf(file, "post_detection_buffer = %d\n\n", config->default_post_detection_buffer);

    // Write in-process LiteRT detection engine settings
    fprintf(file, "[detection_engine]\n");
    fprintf(file, "; In-process TFLite/LiteRT inference. Streams using a .tflite model_path\n");
    fprintf(file, "; will route through this engine. Per-model labels are read from a sidecar\n");
    fprintf(file, "; <basename>.labels.txt next to the model.\n");
    fprintf(file, "enabled = %s\n", config->detection_engine.enabled ? "true" : "false");
    fprintf(file, "threads = %d  ; Interpreter threads (1-16, default: 1)\n",
            config->detection_engine.num_threads);
    fprintf(file, "delegate = %s  ; xnnpack | gpu | none (default: xnnpack; gpu requires -DLITERT_WITH_GPU=ON)\n\n",
            config->detection_engine.delegate);

    // Write database settings
    fprintf(file, "[database]\n");
    fprintf(file, "path = %s\n", config->db_path);
    fprintf(file, "backup_interval_minutes = %d  ; 0 disables periodic runtime backups\n",
            config->db_backup_interval_minutes);
    fprintf(file, "backup_retention_count = %d  ; Number of timestamped backups to keep\n",
            config->db_backup_retention_count);
    fprintf(file, "startup_check = %s  ; Boot consistency check: off (default), quick, or full\n",
            config->db_startup_check == DB_STARTUP_CHECK_OFF ? "off" :
            config->db_startup_check == DB_STARTUP_CHECK_FULL ? "full" : "quick");
    fprintf(file, "backup_verify = %s  ; Post-copy backup verification: full (default), quick, or off\n",
            config->db_backup_verify == DB_BACKUP_VERIFY_OFF ? "off" :
            config->db_backup_verify == DB_BACKUP_VERIFY_QUICK ? "quick" : "full");
    fprintf(file, "; Optional absolute path to executable hook\n");
    fprintf(file, "post_backup_script = %s\n\n", config->db_post_backup_script);
    
    // Write web server settings
    fprintf(file, "[web]\n");
    fprintf(file, "web_thread_pool_size = %d  ; libuv UV_THREADPOOL_SIZE (default: 2x CPU cores; requires restart)\n", config->web_thread_pool_size);
    fprintf(file, "web_compression_enabled = %s\n", config->web_compression_enabled ? "true" : "false");
    fprintf(file, "web_use_minified_assets = %s\n", config->web_use_minified_assets ? "true" : "false");
    fprintf(file, "web_cache_max_age_html = %d\n", config->web_cache_max_age_html);
    fprintf(file, "web_cache_max_age_css = %d\n", config->web_cache_max_age_css);
    fprintf(file, "web_cache_max_age_js = %d\n", config->web_cache_max_age_js);
    fprintf(file, "web_cache_max_age_images = %d\n", config->web_cache_max_age_images);
    fprintf(file, "web_cache_max_age_fonts = %d\n", config->web_cache_max_age_fonts);
    fprintf(file, "web_cache_max_age_default = %d\n", config->web_cache_max_age_default);
    fprintf(file, "port = %d\n", config->web_port);
    fprintf(file, "bind_ip = %s\n", config->web_bind_ip);
    fprintf(file, "root = %s\n", config->web_root);
    fprintf(file, "ssl_enabled = %s  ; Serve HTTPS directly (needs a build with -DENABLE_SSL=ON)\n",
            config->web_ssl_enabled ? "true" : "false");
    fprintf(file, "; PEM certificate chain, leaf first\n");
    fprintf(file, "ssl_cert_path = %s\n", config->web_ssl_cert_path);
    fprintf(file, "; PEM private key (unencrypted)\n");
    fprintf(file, "ssl_key_path = %s\n", config->web_ssl_key_path);
    fprintf(file, "auth_enabled = %s\n", config->web_auth_enabled ? "true" : "false");
    fprintf(file, "username = %s\n", config->web_username);
    // Note: web_password is no longer saved to config - user passwords are managed in the database
    fprintf(file, "audio_disabled = %s  ; Instance-wide audio compliance policy\n", config->audio_disabled ? "true" : "false");
    fprintf(file, "auto_disabled = %s  ; Hide Auto view and use the first enabled explicit transport\n", config->auto_disabled ? "true" : "false");
    fprintf(file, "webrtc_disabled = %s  ; Hide WebRTC view on dashboard\n", config->webrtc_disabled ? "true" : "false");
    fprintf(file, "hls_disabled = %s     ; Hide HLS view on dashboard\n", config->hls_disabled ? "true" : "false");
    fprintf(file, "mse_disabled = %s     ; Hide MSE view on dashboard\n", config->mse_disabled ? "true" : "false");
    fprintf(file, "default_playback_transport = %s  ; Default transport profile for new streams\n",
            config->default_playback_transport);
    fprintf(file, "auth_timeout_hours = %d  ; Session idle timeout in hours (default: 24)\n", config->auth_timeout_hours);
    fprintf(file, "auth_absolute_timeout_hours = %d  ; Absolute session lifetime in hours (default: 168)\n", config->auth_absolute_timeout_hours);
    fprintf(file, "trusted_device_days = %d  ; Remember trusted device for N days (0 disables, default: 30)\n", config->trusted_device_days);
    fprintf(file, "; Trusted reverse-proxy CIDRs for X-Forwarded-For (blank disables trust)\n");
    // CIDR ranges configure proxy trust; they contain no credential or secret.
    // The complete config, including actual TURN/MQTT credentials, is staged
    // and published with mode 0600 before any of these values are written.
    fprintf(file, "trusted_proxy_cidrs = %s\n", config->trusted_proxy_cidrs); // codeql[cpp/cleartext-storage-file] - non-secret CIDR list in private configuration
    fprintf(file, "demo_mode = %s  ; Demo mode: allows unauthenticated viewer access\n", config->demo_mode ? "true" : "false");
    fprintf(file, "force_mfa_on_login = %s  ; Require TOTP code with password at login (prevents password-only brute force)\n", config->force_mfa_on_login ? "true" : "false");
    fprintf(file, "login_rate_limit_enabled = %s  ; Enable login rate limiting\n", config->login_rate_limit_enabled ? "true" : "false");
    fprintf(file, "login_rate_limit_max_attempts = %d  ; Max login attempts before lockout (default: 5)\n", config->login_rate_limit_max_attempts);
    fprintf(file, "login_rate_limit_window_seconds = %d  ; Rate limit window in seconds (default: 300)\n", config->login_rate_limit_window_seconds);
    fprintf(file, "\n");

    fprintf(file, "[security]\n");
    fprintf(file, "secrets_key_file = %s  ; Path to hex-encoded 32-byte secrets key (must be mode 0600)\n", config->secrets_key_file);
    if (config->secrets_decrypt_on_start) {
        fprintf(file, "secrets_decrypt_on_start = true  ; ONE-SHOT: decrypt all enc:v1: secrets back to plaintext at startup, then remove this line\n");
    }
    fprintf(file, "\n");

    // Write stream settings
    fprintf(file, "[streams]\n");
    fprintf(file, "max_streams = %d  ; Runtime stream slot limit (default: %d, ceiling: %d; requires restart)\n\n",
            config->max_streams, DEFAULT_MAX_STREAMS, MAX_STREAMS);
    
    // Write memory optimization settings
    fprintf(file, "[memory]\n");
    fprintf(file, "buffer_size = %d  ; Buffer size in KB\n", config->buffer_size);
    fprintf(file, "use_swap = %s\n", config->use_swap ? "true" : "false");
    fprintf(file, "swap_file = %s\n", config->swap_file);
    fprintf(file, "swap_size = %llu  ; Size in bytes\n\n", (unsigned long long)config->swap_size);
    
    // Write hardware acceleration settings
    fprintf(file, "[hardware]\n");
    fprintf(file, "hw_accel_enabled = %s\n", config->hw_accel_enabled ? "true" : "false");
    fprintf(file, "hw_accel_device = %s\n\n", config->hw_accel_device);
    
    // Write go2rtc settings
    fprintf(file, "[go2rtc]\n");
    fprintf(file, "enabled = %s\n", config->go2rtc_enabled ? "true" : "false");
    fprintf(file, "binary_path = %s\n", config->go2rtc_binary_path);
    fprintf(file, "config_dir = %s\n", config->go2rtc_config_dir);
    fprintf(file, "direct_playback = %s\n", config->go2rtc_direct_playback ? "true" : "false");
    fprintf(file, "direct_playback_demo = %s\n", config->go2rtc_direct_playback_demo ? "true" : "false");
    fprintf(file, "playback_http_port = %d\n", config->go2rtc_playback_http_port);
    fprintf(file, "playback_rtsp_port = %d\n", config->go2rtc_playback_rtsp_port);
    fprintf(file, "api_port = %d\n", config->go2rtc_api_port);
    fprintf(file, "rtsp_port = %d\n", config->go2rtc_rtsp_port);
    fprintf(file, "webrtc_enabled = %s\n", config->go2rtc_webrtc_enabled ? "true" : "false");
    fprintf(file, "webrtc_listen_port = %d\n", config->go2rtc_webrtc_listen_port);
    fprintf(file, "stun_enabled = %s\n", config->go2rtc_stun_enabled ? "true" : "false");
    fprintf(file, "stun_server = %s\n", config->go2rtc_stun_server);
    fprintf(file, "external_ip = %s\n", config->go2rtc_external_ip);
    fprintf(file, "ice_servers = %s\n", config->go2rtc_ice_servers);
    fprintf(file, "webrtc_connection_timeout_ms = %d\n", config->webrtc_connection_timeout_ms);
    fprintf(file, "webrtc_ice_recovery_timeout_ms = %d\n", config->webrtc_ice_recovery_timeout_ms);
    fprintf(file, "force_native_hls = %s\n", config->go2rtc_force_native_hls ? "true" : "false");
    fprintf(file, "proxy_max_inflight = %d\n", config->go2rtc_proxy_max_inflight);
    // TURN server settings
    fprintf(file, "turn_enabled = %s\n", config->turn_enabled ? "true" : "false");
    fprintf(file, "turn_server_url = %s\n", config->turn_server_url);
    fprintf(file, "turn_username = %s\n", config->turn_username);
    if (config->turn_password[0] != '\0') {
        fprintf(file, "turn_password = %s\n", config->turn_password); // codeql[cpp/cleartext-storage-file] - user-configured credential stored in 0600 config file
    }

    // Write MQTT settings
    fprintf(file, "\n[mqtt]\n");
    fprintf(file, "enabled = %s\n", config->mqtt_enabled ? "true" : "false");
    if (config->mqtt_broker_host[0] != '\0') {
        fprintf(file, "broker_host = %s\n", config->mqtt_broker_host);
    }
    fprintf(file, "broker_port = %d\n", config->mqtt_broker_port);
    if (config->mqtt_username[0] != '\0') {
        fprintf(file, "username = %s\n", config->mqtt_username);
    }
    if (config->mqtt_password[0] != '\0') {
        fprintf(file, "password = %s\n", config->mqtt_password); // codeql[cpp/cleartext-storage-file] - user-configured credential stored in 0600 config file
    }
    fprintf(file, "client_id = %s\n", config->mqtt_client_id);
    fprintf(file, "topic_prefix = %s\n", config->mqtt_topic_prefix);
    fprintf(file, "tls_enabled = %s\n", config->mqtt_tls_enabled ? "true" : "false");
    fprintf(file, "keepalive = %d\n", config->mqtt_keepalive);
    fprintf(file, "qos = %d\n", config->mqtt_qos);
    fprintf(file, "retain = %s\n", config->mqtt_retain ? "true" : "false");
    fprintf(file, "; Home Assistant MQTT auto-discovery\n");
    fprintf(file, "ha_discovery = %s\n", config->mqtt_ha_discovery ? "true" : "false");
    fprintf(file, "ha_discovery_prefix = %s\n", config->mqtt_ha_discovery_prefix);
    fprintf(file, "ha_snapshot_interval = %d\n", config->mqtt_ha_snapshot_interval);
    fprintf(file, "ha_last_plate = %s\n", config->mqtt_ha_last_plate ? "true" : "false");

    // Write ONVIF settings
    fprintf(file, "\n[onvif]\n");
    fprintf(file, "discovery_enabled = %s\n", config->onvif_discovery_enabled ? "true" : "false");
    fprintf(file, "discovery_interval = %d\n", config->onvif_discovery_interval);
    fprintf(file, "discovery_network = %s\n", config->onvif_discovery_network);

    // Stream configurations are stored exclusively in the database.
    // Do NOT write [stream.X] sections here.
    
    int write_failed = ferror(file);
    if (fflush(file) != 0 || fsync(fileno(file)) != 0) write_failed = 1;
    /* Keep a stable handle to the private staging file for the in-place
     * fallback, but close the stream before publishing so close errors count. */
    int staged_fd = -1;
    if (!write_failed) {
        staged_fd = fcntl(fileno(file), F_DUPFD_CLOEXEC, 0);
        if (staged_fd < 0) write_failed = 1;
    }
    if (fclose(file) != 0) write_failed = 1;
    if (!write_failed) {
        if (pthread_mutex_lock(&config_in_place_mutex) != 0) {
            write_failed = 1;
        } else {
            /* Do not replace a symlink, hardlink, or changed target introduced
             * while the replacement was being written. */
            struct stat current;
            int stat_result = fstatat(dir_fd, validated_filename, &current, AT_SYMLINK_NOFOLLOW);
            bool unchanged = target_exists
                ? stat_result == 0 && S_ISREG(current.st_mode) && current.st_nlink == 1 &&
                  current.st_dev == config_stat.st_dev && current.st_ino == config_stat.st_ino
                : stat_result != 0 && errno == ENOENT;
            if (!unchanged) {
                write_failed = 1;
            } else if (external_staging) {
                if (publish_config_in_place_locked(dir_fd, validated_filename,
                        &config_stat, original_fd, staged_fd) != 0) write_failed = 1;
            } else if (renameat(dir_fd, replacement_name, dir_fd, validated_filename) != 0) {
                if (errno == EBUSY && original_fd >= 0) {
                    if (publish_config_in_place_locked(dir_fd, validated_filename,
                            &config_stat, original_fd, staged_fd) != 0) write_failed = 1;
                } else {
                    write_failed = 1;
                }
            } else if (fsync(dir_fd) != 0) {
                log_warn("Could not sync config directory after replacement: %s", strerror(errno));
            }
            pthread_mutex_unlock(&config_in_place_mutex);
        }
    }
    if (staged_fd >= 0) close(staged_fd);
    if (external_staging) unlink(external_staging_path);
    else unlinkat(dir_fd, replacement_name, 0);
    close_original_config_fd(original_fd);
    close(dir_fd);
    if (write_failed) {
        log_error("Failed to write config file: %s", canonical_save_path);
        return -1;
    }

    // We don't need to save stream configurations when saving settings
    // This was causing the server to hang due to database locks
    // Stream configurations are managed separately through the streams API
    
    return 0;
}

static bool config_copy_settings_only(config_t *dst, const config_t *src) {
    if (!dst || !src) {
        return false;
    }

    pthread_mutex_lock(&mp4_faststart_mutex);
    *dst = *src;
    pthread_mutex_unlock(&mp4_faststart_mutex);

    // Saving settings does not serialize stream rows; avoid deep-copying them.
    dst->streams = NULL;
    return true;
}

int save_config(const config_t *config, const char *path) {
    if (!config) return -1;
    config_t snapshot = {0};
    if (!config_copy_settings_only(&snapshot, config)) {
        log_error("Could not create config snapshot for saving");
        return -1;
    }
    int result = save_config_snapshot(&snapshot, path);
    return result;
}

// Print configuration to stdout (for debugging)
void print_config(const config_t *config) {
    if (!config) return;

    config_t snapshot = {0};
    if (!config_copy(&snapshot, config)) {
        log_error("Could not create config snapshot for printing");
        return;
    }

    printf("LightNVR Configuration:\n");
    printf("  General Settings:\n");
    printf("    PID File: %s\n", snapshot.pid_file);
    printf("    Log File: %s\n", snapshot.log_file);
    printf("    Log Level: %d\n", snapshot.log_level);
    
    printf("  Storage Settings:\n");
    printf("    Storage Path: %s\n", snapshot.storage_path);
    if (snapshot.storage_path_hls[0] != '\0') {
        printf("    HLS Storage Path: %s\n", snapshot.storage_path_hls);
    }
    printf("    Max Storage Size: %llu bytes\n", (unsigned long long)snapshot.max_storage_size);
    printf("    Retention Days: %d\n", snapshot.retention_days);
    printf("    Auto Delete Oldest: %s\n", snapshot.auto_delete_oldest ? "true" : "false");
    printf("    MP4 Faststart: %s\n", config_get_mp4_faststart(&snapshot) ? "true" : "false");

    printf("  Health Settings:\n");
    printf("    Enabled: %s\n", snapshot.health.enabled ? "true" : "false");
    printf("    Profile: %s\n", snapshot.health.profile);
    printf("    Sampling intervals: %u/%u/%u/%u seconds\n",
           snapshot.health.fast_interval_seconds,
           snapshot.health.normal_interval_seconds,
           snapshot.health.slow_interval_seconds,
           snapshot.health.device_interval_seconds);
    
    printf("  Models Settings:\n");
    printf("    Models Path: %s\n", snapshot.models_path);
    
    printf("  API Detection Settings:\n");
    printf("    API URL: %s\n",
           snapshot.api_detection_url[0] ? "(configured)" : "(not configured)");
    
    printf("  Database Settings:\n");
    printf("    Database Path: %s\n", snapshot.db_path);
    printf("    Backup Interval: %d minutes\n", snapshot.db_backup_interval_minutes);
    printf("    Backup Retention Count: %d\n", snapshot.db_backup_retention_count);
    printf("    Startup Check: %s\n",
           snapshot.db_startup_check == DB_STARTUP_CHECK_OFF ? "off" :
           snapshot.db_startup_check == DB_STARTUP_CHECK_FULL ? "full" : "quick");
    printf("    Backup Verification: %s\n",
           snapshot.db_backup_verify == DB_BACKUP_VERIFY_OFF ? "off" :
           snapshot.db_backup_verify == DB_BACKUP_VERIFY_QUICK ? "quick" : "full");
    printf("    Post-backup Script: %s\n",
           snapshot.db_post_backup_script[0] ? snapshot.db_post_backup_script : "(disabled)");
    
    printf("  Web Server Settings:\n");
    printf("    Web Port: %d\n", snapshot.web_port);
    printf("    Web Bind Address: %s\n", snapshot.web_bind_ip);
    printf("    Web Root: %s\n", snapshot.web_root);
    printf("    Web Auth Enabled: %s\n", snapshot.web_auth_enabled ? "true" : "false");
    printf("    Web Username: %s\n", snapshot.web_username);
    printf("    Web Password: %s\n", "********");
    printf("    Audio Disabled: %s\n",  snapshot.audio_disabled ? "true" : "false");
    printf("    Auto Disabled: %s\n",   snapshot.auto_disabled ? "true" : "false");
    printf("    WebRTC Disabled: %s\n", snapshot.webrtc_disabled ? "true" : "false");
    printf("    HLS Disabled: %s\n",    snapshot.hls_disabled ? "true" : "false");
    printf("    MSE Disabled: %s\n",    snapshot.mse_disabled ? "true" : "false");
    printf("    Auth Idle Timeout: %d hours\n", snapshot.auth_timeout_hours);
    printf("    Auth Absolute Timeout: %d hours\n", snapshot.auth_absolute_timeout_hours);
    printf("    Trusted Device Lifetime: %d days\n", snapshot.trusted_device_days);
    printf("    Demo Mode: %s\n", snapshot.demo_mode ? "true" : "false");
    printf("    Force MFA on Login: %s\n", snapshot.force_mfa_on_login ? "true" : "false");
    printf("    Login Rate Limit: %s\n", snapshot.login_rate_limit_enabled ? "true" : "false");
    printf("    Login Rate Limit Max Attempts: %d\n", snapshot.login_rate_limit_max_attempts);
    printf("    Login Rate Limit Window: %d seconds\n", snapshot.login_rate_limit_window_seconds);
    printf("    Secrets Key File: %s\n", snapshot.secrets_key_file);
    printf("    Secrets Decrypt On Start: %s\n", snapshot.secrets_decrypt_on_start ? "true" : "false");

    printf("  Stream Settings:\n");
    printf("    Max Streams: %d (runtime) / %d (compile-time ceiling)\n",
           snapshot.max_streams, MAX_STREAMS);
    printf("  Web Thread Pool Size: %d\n", snapshot.web_thread_pool_size);
    
    printf("  Memory Optimization:\n");
    printf("    Buffer Size: %d KB\n", snapshot.buffer_size);
    printf("    Use Swap: %s\n", snapshot.use_swap ? "true" : "false");
    printf("    Swap File: %s\n", snapshot.swap_file);
    printf("    Swap Size: %llu bytes\n", (unsigned long long)snapshot.swap_size);
    
    printf("  Hardware Acceleration:\n");
    printf("    HW Accel Enabled: %s\n", snapshot.hw_accel_enabled ? "true" : "false");
    printf("    HW Accel Device: %s\n", snapshot.hw_accel_device);
    
    printf("  Stream Configurations:\n");
    for (int i = 0; snapshot.streams && i < snapshot.max_streams; i++) {
        if (strlen(snapshot.streams[i].name) > 0) {
            printf("    Stream %d:\n", i);
            printf("      Name: %s\n", snapshot.streams[i].name);
            printf("      URL: %s\n", snapshot.streams[i].url[0] ? "[redacted]" : "(empty)");
            printf("      Enabled: %s\n", snapshot.streams[i].enabled ? "true" : "false");
            printf("      Resolution: %dx%d\n", snapshot.streams[i].width, snapshot.streams[i].height);
            printf("      FPS: %d\n", snapshot.streams[i].fps);
            printf("      Codec: %s\n", snapshot.streams[i].codec);
            printf("      Priority: %d\n", snapshot.streams[i].priority);
            printf("      Record: %s\n", snapshot.streams[i].record ? "true" : "false");
            printf("      Segment Duration: %d seconds\n", snapshot.streams[i].segment_duration);
            printf("      Detection-based Recording: %s\n", 
                   snapshot.streams[i].detection_based_recording ? "true" : "false");
            printf("      Record Audio: %s\n",
                   snapshot.streams[i].record_audio ? "true" : "false");
            
            if (snapshot.streams[i].detection_based_recording) {
                printf("      Detection Model: %s\n", 
                       snapshot.streams[i].detection_model[0] ? snapshot.streams[i].detection_model : "None");
                printf("      Detection Interval: %d seconds\n", snapshot.streams[i].detection_interval);
                printf("      Detection Threshold: %.2f\n", snapshot.streams[i].detection_threshold);
                printf("      Pre-detection Buffer: %d seconds\n", snapshot.streams[i].pre_detection_buffer);
                printf("      Post-detection Buffer: %d seconds\n", snapshot.streams[i].post_detection_buffer);
            }
        }
    }

    free(snapshot.streams);
}

/* ------------------------------------------------------------------------- */
/* API detection wire format helpers                                         */
/* ------------------------------------------------------------------------- */

const char *api_detection_format_name(api_detection_format_t format) {
    switch (format) {
    case API_DETECTION_FORMAT_DOODS2:
        return API_DETECTION_FORMAT_NAME_DOODS2;
    case API_DETECTION_FORMAT_LIGHT_OBJECT_DETECT:
    default:
        return API_DETECTION_FORMAT_NAME_LIGHT_OBJECT_DETECT;
    }
}

bool api_detection_format_parse(const char *name, api_detection_format_t *out) {
    if (!name || !out) {
        return false;
    }

    // Tolerate surrounding whitespace from hand-edited ini files.
    while (*name == ' ' || *name == '\t') {
        name++;
    }
    size_t len = strlen(name);
    while (len > 0 && (name[len - 1] == ' ' || name[len - 1] == '\t')) {
        len--;
    }
    if (len == 0 || len >= API_DETECTION_FORMAT_MAX) {
        return false;
    }

    char trimmed[API_DETECTION_FORMAT_MAX];
    memcpy(trimmed, name, len);
    trimmed[len] = '\0';

    if (strcasecmp(trimmed, API_DETECTION_FORMAT_NAME_LIGHT_OBJECT_DETECT) == 0 ||
        strcasecmp(trimmed, "light_object_detect") == 0 ||
        strcasecmp(trimmed, "lod") == 0) {
        *out = API_DETECTION_FORMAT_LIGHT_OBJECT_DETECT;
        return true;
    }
    if (strcasecmp(trimmed, API_DETECTION_FORMAT_NAME_DOODS2) == 0 ||
        strcasecmp(trimmed, "doods") == 0) {
        *out = API_DETECTION_FORMAT_DOODS2;
        return true;
    }
    return false;
}

bool config_set_api_detection_format(config_t *config, const char *name) {
    api_detection_format_t format;
    if (!config || !api_detection_format_parse(name, &format)) {
        return false;
    }
    pthread_mutex_lock(&mp4_faststart_mutex);
    safe_strcpy(config->api_detection_format, api_detection_format_name(format),
                sizeof(config->api_detection_format), 0);
    pthread_mutex_unlock(&mp4_faststart_mutex);
    return true;
}
