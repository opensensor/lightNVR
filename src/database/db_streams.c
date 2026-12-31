/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sqlite3.h>
#include <stdbool.h>

#include "database/db_streams.h"
#include "database/db_core.h"
#include "database/db_schema.h"
#include "database/db_schema_cache.h"
#include "database/db_camera_tags.h"
#include "core/logger.h"
#include "core/config.h"
#include "utils/strings.h"
#include "utils/secrets_crypto.h"
#include "utils/memory.h"

/*
 * Secrets at rest (G2): url, sub_stream_url, publish_url, detection_url,
 * go2rtc_source_override and onvif_password are stored encrypted (enc:v1:)
 * once the backfill has run. All streams in this file are decrypted on read
 * into the plaintext struct fields and re-encrypted on write, so callers
 * never see ciphertext. A value that cannot be decrypted (missing key, wrong
 * key, wrong AAD) is marked unavailable and logged: consumers treat it as
 * unavailable (go2rtc refuses to register the stream, ONVIF auth fails, the
 * API emits empty strings) rather than ever acting on it — and a later write
 * round-trips the ciphertext instead of destroying it.
 */

/* Column AADs, matching the backfill (table.column). */
#define STREAM_AAD_URL "streams.url"
#define STREAM_AAD_SUB_STREAM_URL "streams.sub_stream_url"
#define STREAM_AAD_PUBLISH_URL "streams.publish_url"
#define STREAM_AAD_DETECTION_URL "streams.detection_url"
#define STREAM_AAD_GO2RTC_SOURCE_OVERRIDE "streams.go2rtc_source_override"
#define STREAM_AAD_ONVIF_PASSWORD "streams.onvif_password"

/* Plaintext fields are too small for ciphertext. Return only the sentinel
 * when locked. Both UPDATE paths preserve the original column in SQLite. */
static void stream_secret_from_storage(char *dst, size_t dst_size, const char *stored,
                                       const char *aad, const char *stream_name,
                                       const char *column) {
    if (!stored) {
        if (dst_size) dst[0] = '\0';
        return;
    }
    if (secrets_decrypt_if_encrypted(dst, dst_size, stored, aad) != 0) {
        log_error("stream %s: cannot decrypt %s (secrets key missing or wrong); "
                  "stream secrets unavailable", stream_name ? stream_name : "?", column);
        safe_strcpy(dst, SECRETS_CRYPTO_SENTINEL, dst_size, 0);
    }
}

/* Encrypt-on-write helper. Returns the value to bind: ciphertext when a key
 * is available, the input unchanged when it is already enc:v1:, or the
 * plaintext (with a loud warning) when no key is configured - matching the
 * backfill's no-key behavior. Returns -1 when encryption is possible but
 * fails, in which case the caller must abort the write. */
static int stream_secret_for_storage(char *dst, size_t dst_size, const char *value,
                                     const char *aad, const char *stream_name,
                                     const char *column) {
    if (!value) value = "";
    if (secrets_is_encrypted(value)) { /* already encrypted (re-write of stored value) */
        safe_strcpy(dst, value, dst_size, 0);
        return 0;
    }
    if (value[0] == '\0') {
        dst[0] = '\0';
        return 0;
    }
    if (!secrets_crypto_available()) {
        log_warn("stream %s: secrets key unavailable; storing %s unencrypted",
                 stream_name ? stream_name : "?", column);
        safe_strcpy(dst, value, dst_size, 0);
        return 0;
    }
    if (secrets_encrypt_string(dst, dst_size, value, aad) != 0) {
        log_error("stream %s: failed to encrypt %s; refusing to store it",
                  stream_name ? stream_name : "?", column);
        return -1;
    }
    return 0;
}

/* Per-write encrypted copies of the six secrets-bearing columns. */
typedef struct {
    char url[MAX_URL_LENGTH + 256];
    char sub_stream_url[MAX_URL_LENGTH + 256];
    char publish_url[MAX_URL_LENGTH + 256];
    char detection_url[MAX_URL_LENGTH + 256];
    char go2rtc_source_override[4 * ((8192 + SECRETS_CRYPTO_NONCE_SIZE +
                                     SECRETS_CRYPTO_TAG_SIZE + 2) / 3) +
                                SECRETS_CRYPTO_SENTINEL_LEN + 1];
    char onvif_password[512];
    bool ok;
} stream_secret_storage_t;

static stream_secret_storage_t stream_secrets_prepare(const stream_config_t *stream) {
    stream_secret_storage_t enc;
    memset(&enc, 0, sizeof(enc));
    enc.ok = false;
    const char *name = stream ? stream->name : "?";
    if (!stream) {
        return enc;
    }
    int rc = 0;
    rc |= stream_secret_for_storage(enc.url, sizeof(enc.url), stream->url,
                                    STREAM_AAD_URL, name, "url");
    rc |= stream_secret_for_storage(enc.sub_stream_url, sizeof(enc.sub_stream_url),
                                    stream->sub_stream_url, STREAM_AAD_SUB_STREAM_URL,
                                    name, "sub_stream_url");
    rc |= stream_secret_for_storage(enc.publish_url, sizeof(enc.publish_url),
                                    stream->publish_url, STREAM_AAD_PUBLISH_URL,
                                    name, "publish_url");
    rc |= stream_secret_for_storage(enc.detection_url, sizeof(enc.detection_url),
                                    stream->detection_url, STREAM_AAD_DETECTION_URL,
                                    name, "detection_url");
    /* Mirror normalized_go2rtc_source_override(): whitespace-only means "no override". */
    const char *override_src =
        string_has_non_whitespace(stream->go2rtc_source_override)
            ? stream->go2rtc_source_override
            : "";
    rc |= stream_secret_for_storage(enc.go2rtc_source_override,
                                    sizeof(enc.go2rtc_source_override),
                                    override_src,
                                    STREAM_AAD_GO2RTC_SOURCE_OVERRIDE, name,
                                    "go2rtc_source_override");
    rc |= stream_secret_for_storage(enc.onvif_password, sizeof(enc.onvif_password),
                                    stream->onvif_password, STREAM_AAD_ONVIF_PASSWORD,
                                    name, "onvif_password");
    enc.ok = (rc == 0);
    return enc;
}

/**
 * Serialize recording_schedule uint8_t[168] to comma-separated text string.
 * Output: "1,0,1,1,..." (168 values)
 * Buffer must be at least RECORDING_SCHEDULE_TEXT_SIZE bytes.
 */
static void serialize_recording_schedule(const uint8_t *schedule, char *buf, size_t buf_size) {
    if (!schedule || !buf || buf_size < 4) {
        if (buf && buf_size > 0) buf[0] = '\0';
        return;
    }
    int pos = 0;
    for (int i = 0; i < 168; i++) {
        int written = snprintf(buf + pos, buf_size - pos, "%s%d",
                               (i > 0) ? "," : "", schedule[i] ? 1 : 0);
        if (written < 0 || (size_t)pos + (size_t)written >= buf_size) break;
        pos += written;
    }
}

/**
 * Deserialize recording_schedule from comma-separated text string to uint8_t[168].
 * If the text is NULL/empty/invalid, all hours default to 1 (always record).
 */
static void deserialize_recording_schedule(const char *text, uint8_t *schedule) {
    if (!schedule) return;
    if (!text || text[0] == '\0') {
        // Default: always record
        memset(schedule, 1, 168);
        return;
    }
    char buf[RECORDING_SCHEDULE_TEXT_SIZE];
    safe_strcpy(buf, text, sizeof(buf), 0);

    int idx = 0;
    char *saveptr = NULL;
    const char *token = strtok_r(buf, ",", &saveptr);
    while (token && idx < 168) {
        schedule[idx++] = (uint8_t)(strtol(token, NULL, 10) ? 1 : 0);
        token = strtok_r(NULL, ",", &saveptr);
    }
    // Fill remaining slots with 1 if string was short
    while (idx < 168) {
        schedule[idx++] = 1;
    }
}

static const char *normalized_playback_transport(const char *value) {
    return playback_transport_is_valid(value) ? value : "auto";
}

static int normalized_observation_max_age_days(int value) {
    return value > 0 ? value : OBSERVATION_DEFAULT_MAX_AGE_DAYS;
}

static sqlite3_int64 normalized_observation_max_bytes(int64_t value) {
    return value > 0 ? (sqlite3_int64)value : (sqlite3_int64)OBSERVATION_DEFAULT_MAX_BYTES;
}

/* Bind the four migration-0095 evidence columns starting at index first. */
static void bind_observation_settings(sqlite3_stmt *stmt, int first,
                                      const stream_config_t *stream) {
    sqlite3_bind_int(stmt, first, stream->observation_evidence_enabled ? 1 : 0);
    sqlite3_bind_text(stmt, first + 1, stream->observation_labels, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, first + 2,
                     normalized_observation_max_age_days(stream->observation_max_age_days));
    sqlite3_bind_int64(stmt, first + 3,
                       normalized_observation_max_bytes(stream->observation_max_bytes));
}

/* Load the evidence columns starting at column first. */
static void load_observation_settings(sqlite3_stmt *stmt, int first,
                                      stream_config_t *stream) {
    stream->observation_evidence_enabled = sqlite3_column_int(stmt, first) != 0;
    const char *labels = (const char *)sqlite3_column_text(stmt, first + 1);
    safe_strcpy(stream->observation_labels, labels ? labels : "",
                sizeof(stream->observation_labels), 0);
    stream->observation_max_age_days =
        normalized_observation_max_age_days(sqlite3_column_int(stmt, first + 2));
    stream->observation_max_bytes =
        (int64_t)normalized_observation_max_bytes(sqlite3_column_int64(stmt, first + 3));
}

/* Bind the two migration-0108 sight-health columns starting at index first. */
static void bind_sight_health(sqlite3_stmt *stmt, int first,
                              const stream_config_t *stream) {
    sqlite3_bind_int(stmt, first, stream->sight_health_enabled ? 1 : 0);
    if (stream->sight_health_config[0] != '\0') {
        sqlite3_bind_text(stmt, first + 1, stream->sight_health_config, -1, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(stmt, first + 1);
    }
}

/* Load the sight-health columns starting at column first. */
static void load_sight_health(sqlite3_stmt *stmt, int first,
                              stream_config_t *stream) {
    stream->sight_health_enabled = sqlite3_column_int(stmt, first) != 0;
    const char *cfg = (const char *)sqlite3_column_text(stmt, first + 1);
    if (cfg) {
        safe_strcpy(stream->sight_health_config, cfg,
                    sizeof(stream->sight_health_config), 0);
    } else {
        stream->sight_health_config[0] = '\0';
    }
}

static bool stream_transaction_begin(sqlite3 *db, bool *owns_transaction) {
    *owns_transaction = sqlite3_get_autocommit(db) != 0;
    if (!*owns_transaction) return true;
    return sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) == SQLITE_OK;
}

static bool stream_transaction_finish(sqlite3 *db, bool owns_transaction,
                                      bool success) {
    if (!owns_transaction) return success;
    if (!success) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        return false;
    }
    if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) {
        return true;
    }
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
}

/**
 * Add a stream configuration to the database
 *
 * @param stream Stream configuration to add
 * @return Stream ID on success, 0 on failure
 */
uint64_t add_stream_config(const stream_config_t *stream) {
    int rc;
    sqlite3_stmt *stmt;
    uint64_t stream_id = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return 0;
    }

    if (!stream) {
        log_error("Stream configuration is required");
        return 0;
    }

    stream_secret_storage_t enc_storage = stream_secrets_prepare(stream);
    const stream_secret_storage_t *enc = &enc_storage;
    if (!enc->ok) {
        return 0;
    }

    // Reject empty or whitespace-only stream names
    const char *p = stream->name;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') {
        log_error("Stream name is empty or whitespace-only, rejecting");
        return 0;
    }

    pthread_mutex_lock(db_mutex);

    // Check if a stream with this name already exists but is disabled
    const char *check_sql = "SELECT id FROM streams WHERE name = ? AND enabled = 0;";
    sqlite3_stmt *check_stmt;

    rc = sqlite3_prepare_v2(db, check_sql, -1, &check_stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement to check for disabled stream: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    sqlite3_bind_text(check_stmt, 1, stream->name, -1, SQLITE_STATIC);

    if (sqlite3_step(check_stmt) == SQLITE_ROW) {
        // Stream exists but is disabled, enable it by updating
        uint64_t existing_id = (uint64_t)sqlite3_column_int64(check_stmt, 0);

        // Finalize the prepared statement
        if (check_stmt) {
            sqlite3_finalize(check_stmt);
            check_stmt = NULL;
        }

        const char *update_sql = "UPDATE streams SET "
                                "url = COALESCE(NULLIF(?, 'enc:v1:'), url), enabled = ?, streaming_enabled = ?, width = ?, height = ?, "
                                "fps = ?, codec = ?, priority = ?, record = ?, segment_duration = ?, "
                                "detection_based_recording = ?, detection_model = ?, detection_threshold = ?, "
                                "detection_interval = ?, pre_detection_buffer = ?, post_detection_buffer = ?, "
                                "detection_api_url = ?, detection_object_filter = ?, detection_object_filter_list = ?, "
                                "protocol = ?, is_onvif = ?, record_audio = ?, "
                                "backchannel_enabled = ?, retention_days = ?, detection_retention_days = ?, max_storage_mb = ?, "
                                "tier_critical_multiplier = ?, tier_important_multiplier = ?, tier_ephemeral_multiplier = ?, storage_priority = ?, "
                                "ptz_enabled = ?, ptz_max_x = ?, ptz_max_y = ?, ptz_max_z = ?, ptz_has_home = ?, "
                                "onvif_username = ?, onvif_password = COALESCE(NULLIF(?, 'enc:v1:'), onvif_password), onvif_profile = ?, onvif_port = ?, "
                                "record_on_schedule = ?, recording_schedule = ?, tags = ?, admin_url = ?, "
                                "privacy_mode = ?, motion_trigger_source = ?, go2rtc_source_override = COALESCE(NULLIF(?, 'enc:v1:'), go2rtc_source_override), "
                                "sub_stream_url = COALESCE(NULLIF(?, 'enc:v1:'), sub_stream_url), audio_voice_enhancement = ?, "
                                "detection_url = COALESCE(NULLIF(?, 'enc:v1:'), detection_url), publish_url = COALESCE(NULLIF(?, 'enc:v1:'), publish_url), "
                                "detection_record_on_schedule = ?, detection_recording_schedule = ?, "
                                "playback_transport = ?, eptz_config = ?, "
                                "observation_evidence_enabled = ?, observation_labels = ?, "
                                "observation_max_age_days = ?, observation_max_bytes = ?, "
                                "sight_health_enabled = ?, sight_health_config = ? "
                                "WHERE id = ?;";

        rc = sqlite3_prepare_v2(db, update_sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement to update disabled stream: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return 0;
        }

        // Bind parameters for basic stream settings
        sqlite3_bind_text(stmt, 1, enc->url, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 2, stream->enabled ? 1 : 0);
        sqlite3_bind_int(stmt, 3, stream->streaming_enabled ? 1 : 0);
        sqlite3_bind_int(stmt, 4, stream->width);
        sqlite3_bind_int(stmt, 5, stream->height);
        sqlite3_bind_int(stmt, 6, stream->fps);
        sqlite3_bind_text(stmt, 7, stream->codec, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 8, stream->priority);
        sqlite3_bind_int(stmt, 9, stream->record ? 1 : 0);
        sqlite3_bind_int(stmt, 10, stream->segment_duration);

        // Bind parameters for detection settings
        sqlite3_bind_int(stmt, 11, stream->detection_based_recording ? 1 : 0);
        sqlite3_bind_text(stmt, 12, stream->detection_model, -1, SQLITE_STATIC);
        sqlite3_bind_double(stmt, 13, stream->detection_threshold);
        sqlite3_bind_int(stmt, 14, stream->detection_interval);
        sqlite3_bind_int(stmt, 15, stream->pre_detection_buffer);
        sqlite3_bind_int(stmt, 16, stream->post_detection_buffer);
        sqlite3_bind_text(stmt, 17, stream->detection_api_url, -1, SQLITE_STATIC);

        // Bind detection object filter parameters
        sqlite3_bind_text(stmt, 18, stream->detection_object_filter, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 19, stream->detection_object_filter_list, -1, SQLITE_STATIC);

        // Bind protocol parameter
        sqlite3_bind_int(stmt, 20, (int)stream->protocol);

        // Bind is_onvif parameter
        sqlite3_bind_int(stmt, 21, stream->is_onvif ? 1 : 0);

        // Bind record_audio parameter
        sqlite3_bind_int(stmt, 22, stream->record_audio ? 1 : 0);

        // Bind backchannel_enabled parameter
        sqlite3_bind_int(stmt, 23, stream->backchannel_enabled ? 1 : 0);

        // Bind retention policy parameters
        sqlite3_bind_int(stmt, 24, stream->retention_days);
        sqlite3_bind_int(stmt, 25, stream->detection_retention_days);
        sqlite3_bind_int(stmt, 26, stream->max_storage_mb);

        // Bind tier multiplier parameters
        sqlite3_bind_double(stmt, 27, stream->tier_critical_multiplier);
        sqlite3_bind_double(stmt, 28, stream->tier_important_multiplier);
        sqlite3_bind_double(stmt, 29, stream->tier_ephemeral_multiplier);
        sqlite3_bind_int(stmt, 30, stream->storage_priority);

        // Bind PTZ parameters
        sqlite3_bind_int(stmt, 31, stream->ptz_enabled ? 1 : 0);
        sqlite3_bind_int(stmt, 32, stream->ptz_max_x);
        sqlite3_bind_int(stmt, 33, stream->ptz_max_y);
        sqlite3_bind_int(stmt, 34, stream->ptz_max_z);
        sqlite3_bind_int(stmt, 35, stream->ptz_has_home ? 1 : 0);

        // Bind ONVIF credentials
        sqlite3_bind_text(stmt, 36, stream->onvif_username, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 37, enc->onvif_password, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 38, stream->onvif_profile, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 39, stream->onvif_port);

        // Bind recording schedule parameters
        sqlite3_bind_int(stmt, 40, stream->record_on_schedule ? 1 : 0);
        char schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
        serialize_recording_schedule(stream->recording_schedule, schedule_buf, sizeof(schedule_buf));
        sqlite3_bind_text(stmt, 41, schedule_buf, -1, SQLITE_TRANSIENT);

        // Bind tags, admin URL, privacy_mode and motion_trigger_source parameters
        sqlite3_bind_text(stmt, 42, stream->tags, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 43, stream->admin_url, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 44, stream->privacy_mode ? 1 : 0);
        sqlite3_bind_text(stmt, 45, stream->motion_trigger_source, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 46, enc->go2rtc_source_override, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 47, enc->sub_stream_url, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 48, stream->audio_voice_enhancement ? 1 : 0);
        sqlite3_bind_text(stmt, 49, enc->detection_url, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 50, enc->publish_url, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 51, stream->detection_record_on_schedule ? 1 : 0);
        char detection_schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
        serialize_recording_schedule(stream->detection_recording_schedule,
                                     detection_schedule_buf, sizeof(detection_schedule_buf));
        sqlite3_bind_text(stmt, 52, detection_schedule_buf, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 53,
                          normalized_playback_transport(stream->playback_transport),
                          -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 54, stream->eptz_config, -1, SQLITE_STATIC);
        bind_observation_settings(stmt, 55, stream);
        bind_sight_health(stmt, 59, stream);

        // Bind ID parameter
        sqlite3_bind_int64(stmt, 61, (sqlite3_int64)existing_id);

        bool owns_transaction = false;
        if (!stream_transaction_begin(db, &owns_transaction)) {
            log_error("Failed to begin reactivation transaction: %s",
                      sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            pthread_mutex_unlock(db_mutex);
            return 0;
        }

        // Execute statement
        rc = sqlite3_step(stmt);
        if (rc != SQLITE_DONE) {
            log_error("Failed to update disabled stream configuration: %s", sqlite3_errmsg(db));

            // Finalize the prepared statement
            if (stmt) {
                sqlite3_finalize(stmt);
                stmt = NULL;
            }
            stream_transaction_finish(db, owns_transaction, false);
            pthread_mutex_unlock(db_mutex);
            return 0;
        }

        // Finalize the prepared statement
        if (stmt) {
            sqlite3_finalize(stmt);
            stmt = NULL;
        }

        if (db_camera_tags_sync_legacy_by_name_locked(
                db, stream->name, stream->tags) != 0) {
            log_error("Failed to sync normalized tags for reactivated stream %s",
                      stream->name);
            stream_transaction_finish(db, owns_transaction, false);
            pthread_mutex_unlock(db_mutex);
            return 0;
        }
        if (!stream_transaction_finish(db, owns_transaction, true)) {
            log_error("Failed to commit reactivated stream %s: %s",
                      stream->name, sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return 0;
        }

        log_info("Updated disabled stream configuration: name=%s, enabled=%s, detection=%s, model=%s",
                stream->name,
                stream->enabled ? "true" : "false",
                stream->detection_based_recording ? "true" : "false",
                stream->detection_model);

        pthread_mutex_unlock(db_mutex);
        return existing_id;
    }

    // Finalize the prepared statement
    if (check_stmt) {
        sqlite3_finalize(check_stmt);
        check_stmt = NULL;
    }

    // No disabled stream found, insert a new one
    const char *sql = "INSERT INTO streams (name, url, enabled, streaming_enabled, width, height, fps, codec, priority, record, segment_duration, "
          "detection_based_recording, detection_model, detection_threshold, detection_interval, "
          "pre_detection_buffer, post_detection_buffer, detection_api_url, "
          "detection_object_filter, detection_object_filter_list, "
          "protocol, is_onvif, record_audio, backchannel_enabled, "
          "retention_days, detection_retention_days, max_storage_mb, "
          "tier_critical_multiplier, tier_important_multiplier, tier_ephemeral_multiplier, storage_priority, "
          "ptz_enabled, ptz_max_x, ptz_max_y, ptz_max_z, ptz_has_home, "
          "onvif_username, onvif_password, onvif_profile, onvif_port, "
          "record_on_schedule, recording_schedule, tags, admin_url, privacy_mode, motion_trigger_source, "
          "go2rtc_source_override, sub_stream_url, audio_voice_enhancement, detection_url, publish_url, "
          "detection_record_on_schedule, detection_recording_schedule, playback_transport, eptz_config, "
          "observation_evidence_enabled, observation_labels, observation_max_age_days, observation_max_bytes, "
          "sight_health_enabled, sight_health_config, "
          "camera_uuid, location_uuid) "
          "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
          "?, ?, ?, ?, ?, ?, "
          "lower(hex(randomblob(4)) || '-' || hex(randomblob(2)) || '-4' || "
          "substr(hex(randomblob(2)), 2) || '-' || "
          "substr('89ab', (abs(random()) % 4) + 1, 1) || "
          "substr(hex(randomblob(2)), 2) || '-' || hex(randomblob(6))), "
          "(SELECT uuid FROM camera_locations WHERE is_system = 1 LIMIT 1));";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    // Bind parameters for basic stream settings
    sqlite3_bind_text(stmt, 1, stream->name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, enc->url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, stream->enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 4, stream->streaming_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 5, stream->width);
    sqlite3_bind_int(stmt, 6, stream->height);
    sqlite3_bind_int(stmt, 7, stream->fps);
    sqlite3_bind_text(stmt, 8, stream->codec, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 9, stream->priority);
    sqlite3_bind_int(stmt, 10, stream->record ? 1 : 0);
    sqlite3_bind_int(stmt, 11, stream->segment_duration);

    // Bind parameters for detection settings
    sqlite3_bind_int(stmt, 12, stream->detection_based_recording ? 1 : 0);
    sqlite3_bind_text(stmt, 13, stream->detection_model, -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 14, stream->detection_threshold);
    sqlite3_bind_int(stmt, 15, stream->detection_interval);
    sqlite3_bind_int(stmt, 16, stream->pre_detection_buffer);
    sqlite3_bind_int(stmt, 17, stream->post_detection_buffer);
    sqlite3_bind_text(stmt, 18, stream->detection_api_url, -1, SQLITE_STATIC);

    // Bind detection object filter parameters
    sqlite3_bind_text(stmt, 19, stream->detection_object_filter, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 20, stream->detection_object_filter_list, -1, SQLITE_STATIC);

    // Bind protocol parameter
    sqlite3_bind_int(stmt, 21, (int)stream->protocol);

    // Bind is_onvif parameter
    sqlite3_bind_int(stmt, 22, stream->is_onvif ? 1 : 0);

    // Bind record_audio parameter
    sqlite3_bind_int(stmt, 23, stream->record_audio ? 1 : 0);

    // Bind backchannel_enabled parameter
    sqlite3_bind_int(stmt, 24, stream->backchannel_enabled ? 1 : 0);

    // Bind retention policy parameters
    sqlite3_bind_int(stmt, 25, stream->retention_days);
    sqlite3_bind_int(stmt, 26, stream->detection_retention_days);
    sqlite3_bind_int(stmt, 27, stream->max_storage_mb);

    // Bind tier multiplier parameters
    sqlite3_bind_double(stmt, 28, stream->tier_critical_multiplier);
    sqlite3_bind_double(stmt, 29, stream->tier_important_multiplier);
    sqlite3_bind_double(stmt, 30, stream->tier_ephemeral_multiplier);
    sqlite3_bind_int(stmt, 31, stream->storage_priority);

    // Bind PTZ parameters
    sqlite3_bind_int(stmt, 32, stream->ptz_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 33, stream->ptz_max_x);
    sqlite3_bind_int(stmt, 34, stream->ptz_max_y);
    sqlite3_bind_int(stmt, 35, stream->ptz_max_z);
    sqlite3_bind_int(stmt, 36, stream->ptz_has_home ? 1 : 0);

    // Bind ONVIF credentials
    sqlite3_bind_text(stmt, 37, stream->onvif_username, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 38, enc->onvif_password, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 39, stream->onvif_profile, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 40, stream->onvif_port);

    // Bind recording schedule parameters
    sqlite3_bind_int(stmt, 41, stream->record_on_schedule ? 1 : 0);
    char insert_schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
    serialize_recording_schedule(stream->recording_schedule, insert_schedule_buf, sizeof(insert_schedule_buf));
    sqlite3_bind_text(stmt, 42, insert_schedule_buf, -1, SQLITE_TRANSIENT);

    // Bind tags, admin URL, privacy_mode, motion_trigger_source, go2rtc override, and sub-stream parameters
    sqlite3_bind_text(stmt, 43, stream->tags, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 44, stream->admin_url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 45, stream->privacy_mode ? 1 : 0);
    sqlite3_bind_text(stmt, 46, stream->motion_trigger_source, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 47, enc->go2rtc_source_override, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 48, enc->sub_stream_url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 49, stream->audio_voice_enhancement ? 1 : 0);
    sqlite3_bind_text(stmt, 50, enc->detection_url, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 51, enc->publish_url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 52, stream->detection_record_on_schedule ? 1 : 0);
    char insert_detection_schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
    serialize_recording_schedule(stream->detection_recording_schedule,
                                 insert_detection_schedule_buf, sizeof(insert_detection_schedule_buf));
    sqlite3_bind_text(stmt, 53, insert_detection_schedule_buf, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 54,
                      normalized_playback_transport(stream->playback_transport),
                      -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 55, stream->eptz_config, -1, SQLITE_STATIC);
    bind_observation_settings(stmt, 56, stream);
    bind_sight_health(stmt, 60, stream);

    bool owns_transaction = false;
    if (!stream_transaction_begin(db, &owns_transaction)) {
        log_error("Failed to begin stream insert transaction: %s",
                  sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    // Execute statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to add stream configuration: %s", sqlite3_errmsg(db));
    } else {
        stream_id = (uint64_t)sqlite3_last_insert_rowid(db);
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }
    bool success = stream_id != 0;
    if (success && db_camera_tags_sync_legacy_by_name_locked(
            db, stream->name, stream->tags) != 0) {
        log_error("Failed to sync normalized tags for new stream %s",
                  stream->name);
        success = false;
    }
    if (!stream_transaction_finish(db, owns_transaction, success)) {
        stream_id = 0;
    }
    if (stream_id != 0) {
        log_debug("Added stream configuration with ID %llu",
                  (unsigned long long)stream_id);
        log_info("Added stream configuration: name=%s, enabled=%s, detection=%s, model=%s",
                 stream->name,
                 stream->enabled ? "true" : "false",
                 stream->detection_based_recording ? "true" : "false",
                 stream->detection_model);
    }
    pthread_mutex_unlock(db_mutex);

    return stream_id;
}

/**
 * Set a stream's privacy mode. This is the only writer of privacy_mode for an
 * existing stream; update_stream_config() leaves it untouched.
 *
 * @return 0 on success, -1 on error or if the stream does not exist
 */
int set_stream_privacy_mode(const char *name, bool privacy_mode) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db || !name) {
        return -1;
    }

    pthread_mutex_lock(db_mutex);
    sqlite3_stmt *stmt = NULL;
    int result = -1;
    if (sqlite3_prepare_v2(db, "UPDATE streams SET privacy_mode = ? WHERE name = ?;",
                           -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, privacy_mode ? 1 : 0);
        sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_DONE) {
            result = sqlite3_changes(db) > 0 ? 0 : -1;
        } else {
            log_error("Failed to set privacy mode for stream %s: %s", name, sqlite3_errmsg(db));
        }
    } else {
        log_error("Failed to prepare privacy mode update: %s", sqlite3_errmsg(db));
    }
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    return result;
}

/**
 * Update a stream configuration in the database
 *
 * Note: does not write privacy_mode; use set_stream_privacy_mode().
 *
 * @param name Stream name to update
 * @param stream Updated stream configuration
 * @return 0 on success, non-zero on failure
 */
int update_stream_config(const char *name, const stream_config_t *stream) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!name || !stream) {
        log_error("Stream name and configuration are required");
        return -1;
    }

    stream_secret_storage_t enc_storage = stream_secrets_prepare(stream);
    const stream_secret_storage_t *enc = &enc_storage;
    if (!enc->ok) {
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // Schema migrations should have already been run during database initialization
    // No need to check for columns here anymore

    // Now update the stream with all fields including detection settings, protocol, is_onvif, record_audio, backchannel_enabled, retention settings, PTZ, ONVIF credentials, recording schedule, and tags.
    // privacy_mode is deliberately NOT written here: it is owned by
    // set_stream_privacy_mode(). Callers pass in-memory or earlier-loaded
    // configs whose privacy_mode can be stale, and writing it back would
    // silently turn privacy mode off. Parameter 45 is bound to NULL so the
    // COALESCE keeps the stored value (and the parameter numbering is unchanged).
    const char *sql = "UPDATE streams SET "
                      "name = ?, url = COALESCE(NULLIF(?, 'enc:v1:'), url), enabled = ?, streaming_enabled = ?, width = ?, height = ?, "
                      "fps = ?, codec = ?, priority = ?, record = ?, segment_duration = ?, "
                      "detection_based_recording = ?, detection_model = ?, detection_threshold = ?, "
                      "detection_interval = ?, pre_detection_buffer = ?, post_detection_buffer = ?, "
                      "detection_api_url = ?, detection_object_filter = ?, detection_object_filter_list = ?, "
                      "protocol = ?, is_onvif = ?, record_audio = ?, "
                      "backchannel_enabled = ?, retention_days = ?, detection_retention_days = ?, max_storage_mb = ?, "
                      "tier_critical_multiplier = ?, tier_important_multiplier = ?, tier_ephemeral_multiplier = ?, storage_priority = ?, "
                      "ptz_enabled = ?, ptz_max_x = ?, ptz_max_y = ?, ptz_max_z = ?, ptz_has_home = ?, "
                      "onvif_username = ?, onvif_password = COALESCE(NULLIF(?, 'enc:v1:'), onvif_password), onvif_profile = ?, onvif_port = ?, "
                      "record_on_schedule = ?, recording_schedule = ?, tags = ?, admin_url = ?, privacy_mode = COALESCE(?, privacy_mode), "
                      "motion_trigger_source = ?, go2rtc_source_override = COALESCE(NULLIF(?, 'enc:v1:'), go2rtc_source_override), "
                      "sub_stream_url = COALESCE(NULLIF(?, 'enc:v1:'), sub_stream_url), audio_voice_enhancement = ?, "
                      "detection_url = COALESCE(NULLIF(?, 'enc:v1:'), detection_url), publish_url = COALESCE(NULLIF(?, 'enc:v1:'), publish_url), "
                      "detection_record_on_schedule = ?, detection_recording_schedule = ?, "
                      "playback_transport = ?, eptz_config = ?, "
                      "observation_evidence_enabled = ?, observation_labels = ?, "
                      "observation_max_age_days = ?, observation_max_bytes = ?, "
                      "sight_health_enabled = ?, sight_health_config = ? "
                      "WHERE name = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Bind parameters for basic stream settings
    sqlite3_bind_text(stmt, 1, stream->name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, enc->url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 3, stream->enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 4, stream->streaming_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 5, stream->width);
    sqlite3_bind_int(stmt, 6, stream->height);
    sqlite3_bind_int(stmt, 7, stream->fps);
    sqlite3_bind_text(stmt, 8, stream->codec, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 9, stream->priority);
    sqlite3_bind_int(stmt, 10, stream->record ? 1 : 0);
    sqlite3_bind_int(stmt, 11, stream->segment_duration);

    // Bind parameters for detection settings
    sqlite3_bind_int(stmt, 12, stream->detection_based_recording ? 1 : 0);
    sqlite3_bind_text(stmt, 13, stream->detection_model, -1, SQLITE_STATIC);
    sqlite3_bind_double(stmt, 14, stream->detection_threshold);
    sqlite3_bind_int(stmt, 15, stream->detection_interval);
    sqlite3_bind_int(stmt, 16, stream->pre_detection_buffer);
    sqlite3_bind_int(stmt, 17, stream->post_detection_buffer);
    sqlite3_bind_text(stmt, 18, stream->detection_api_url, -1, SQLITE_STATIC);

    // Bind detection object filter parameters
    sqlite3_bind_text(stmt, 19, stream->detection_object_filter, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 20, stream->detection_object_filter_list, -1, SQLITE_STATIC);

    // Bind protocol parameter
    sqlite3_bind_int(stmt, 21, (int)stream->protocol);

    // Bind is_onvif parameter
    sqlite3_bind_int(stmt, 22, stream->is_onvif ? 1 : 0);

    // Bind record_audio parameter
    sqlite3_bind_int(stmt, 23, stream->record_audio ? 1 : 0);

    // Bind backchannel_enabled parameter
    sqlite3_bind_int(stmt, 24, stream->backchannel_enabled ? 1 : 0);

    // Bind retention policy parameters
    sqlite3_bind_int(stmt, 25, stream->retention_days);
    sqlite3_bind_int(stmt, 26, stream->detection_retention_days);
    sqlite3_bind_int(stmt, 27, stream->max_storage_mb);

    // Bind tier multiplier parameters
    sqlite3_bind_double(stmt, 28, stream->tier_critical_multiplier);
    sqlite3_bind_double(stmt, 29, stream->tier_important_multiplier);
    sqlite3_bind_double(stmt, 30, stream->tier_ephemeral_multiplier);
    sqlite3_bind_int(stmt, 31, stream->storage_priority);

    // Bind PTZ parameters
    sqlite3_bind_int(stmt, 32, stream->ptz_enabled ? 1 : 0);
    sqlite3_bind_int(stmt, 33, stream->ptz_max_x);
    sqlite3_bind_int(stmt, 34, stream->ptz_max_y);
    sqlite3_bind_int(stmt, 35, stream->ptz_max_z);
    sqlite3_bind_int(stmt, 36, stream->ptz_has_home ? 1 : 0);

    // Bind ONVIF credentials
    sqlite3_bind_text(stmt, 37, stream->onvif_username, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 38, enc->onvif_password, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 39, stream->onvif_profile, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 40, stream->onvif_port);

    // Bind recording schedule parameters
    sqlite3_bind_int(stmt, 41, stream->record_on_schedule ? 1 : 0);
    char update_schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
    serialize_recording_schedule(stream->recording_schedule, update_schedule_buf, sizeof(update_schedule_buf));
    sqlite3_bind_text(stmt, 42, update_schedule_buf, -1, SQLITE_TRANSIENT);

    // Bind tags, admin URL, privacy_mode, motion_trigger_source, go2rtc override, and sub-stream parameters
    sqlite3_bind_text(stmt, 43, stream->tags, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 44, stream->admin_url, -1, SQLITE_STATIC);
    sqlite3_bind_null(stmt, 45);  // privacy_mode: keep stored value (see SQL comment)
    sqlite3_bind_text(stmt, 46, stream->motion_trigger_source, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 47, enc->go2rtc_source_override, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 48, enc->sub_stream_url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 49, stream->audio_voice_enhancement ? 1 : 0);
    sqlite3_bind_text(stmt, 50, enc->detection_url, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 51, enc->publish_url, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 52, stream->detection_record_on_schedule ? 1 : 0);
    char update_detection_schedule_buf[RECORDING_SCHEDULE_TEXT_SIZE];
    serialize_recording_schedule(stream->detection_recording_schedule,
                                 update_detection_schedule_buf, sizeof(update_detection_schedule_buf));
    sqlite3_bind_text(stmt, 53, update_detection_schedule_buf, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 54,
                      normalized_playback_transport(stream->playback_transport),
                      -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 55, stream->eptz_config, -1, SQLITE_STATIC);
    bind_observation_settings(stmt, 56, stream);
    bind_sight_health(stmt, 60, stream);

    // Bind the WHERE clause parameter
    sqlite3_bind_text(stmt, 62, name, -1, SQLITE_STATIC);

    bool owns_transaction = false;
    if (!stream_transaction_begin(db, &owns_transaction)) {
        log_error("Failed to begin stream update transaction: %s",
                  sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Execute statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update stream configuration: %s", sqlite3_errmsg(db));

        // Finalize the prepared statement
        if (stmt) {
            sqlite3_finalize(stmt);
            stmt = NULL;
        }
        stream_transaction_finish(db, owns_transaction, false);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }

    if (db_camera_tags_sync_legacy_by_name_locked(
            db, stream->name, stream->tags) != 0) {
        log_error("Failed to sync normalized tags for stream %s", name);
        stream_transaction_finish(db, owns_transaction, false);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }
    if (!stream_transaction_finish(db, owns_transaction, true)) {
        log_error("Failed to commit stream update for %s: %s", name,
                  sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Log the update
    log_info("Updated stream configuration for %s: enabled=%s, detection=%s, model=%s",
             stream->name,
             stream->enabled ? "true" : "false",
             stream->detection_based_recording ? "true" : "false",
             stream->detection_model);

    pthread_mutex_unlock(db_mutex);

    return 0;
}

/**
 * Update auto-detected video parameters for a stream.
 * Always updates to the detected values so the database stays in sync with the
 * actual stream resolution (which may change if the camera firmware is updated,
 * the user switches sub-stream / main-stream, etc.).
 *
 * A resolution change is logged at INFO level so operators can spot it.
 */
int update_stream_video_params(const char *stream_name, int width, int height, int fps, const char *codec) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name) {
        log_error("Stream name is required for video param update");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // First, read the current values so we can log meaningful changes
    int old_width = 0, old_height = 0, old_fps = 0;
    char old_codec[16] = {0};

    const char *select_sql =
        "SELECT width, height, fps, codec FROM streams WHERE name = ?;";
    rc = sqlite3_prepare_v2(db, select_sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            old_width  = sqlite3_column_int(stmt, 0);
            old_height = sqlite3_column_int(stmt, 1);
            old_fps    = sqlite3_column_int(stmt, 2);
            const char *c = (const char *)sqlite3_column_text(stmt, 3);
            if (c) {
                safe_strcpy(old_codec, c, sizeof(old_codec), 0);
            }
        }
        sqlite3_finalize(stmt);
        stmt = NULL;
    }

    // Skip the UPDATE entirely if nothing changed — avoids unnecessary writes
    bool same = (old_width == width && old_height == height && old_fps == fps);
    if (same && codec) {
        same = (strcmp(old_codec, codec) == 0);
    }
    if (same) {
        pthread_mutex_unlock(db_mutex);
        return 0;   // nothing to do
    }

    // Always overwrite with the freshly-detected values
    const char *sql =
        "UPDATE streams SET "
        "width  = ?, "
        "height = ?, "
        "fps    = ?, "
        "codec  = ? "
        "WHERE name = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare video params update: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, width);
    sqlite3_bind_int(stmt, 2, height);
    sqlite3_bind_int(stmt, 3, fps);
    sqlite3_bind_text(stmt, 4, codec ? codec : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, stream_name, -1, SQLITE_STATIC);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update video params for stream %s: %s", stream_name, sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    int changes = sqlite3_changes(db);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (changes > 0) {
        if (old_width != width || old_height != height) {
            log_info("Stream %s resolution changed: %dx%d -> %dx%d (fps %d->%d, codec %s->%s)",
                     stream_name, old_width, old_height, width, height,
                     old_fps, fps,
                     old_codec[0] ? old_codec : "?",
                     codec ? codec : "?");
        } else {
            log_info("Auto-detected video params for stream %s: %dx%d @ %d fps, codec=%s",
                     stream_name, width, height, fps, codec ? codec : "unknown");
        }
    }

    return 0;
}

/**
 * Delete a stream configuration from the database
 *
 * @param name Stream name to delete
 * @return 0 on success, non-zero on failure
 */
int delete_stream_config(const char *name) {
    return delete_stream_config_internal(name, false);
}

/**
 * Delete a stream configuration from the database with option for permanent deletion
 *
 * @param name Stream name to delete
 * @param permanent If true, permanently delete the stream; if false, just disable it
 * @return 0 on success, non-zero on failure
 */
int delete_stream_config_internal(const char *name, bool permanent) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!name) {
        log_error("Stream name is required");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql;
    if (permanent) {
        // Permanently delete the stream
        sql = "DELETE FROM streams WHERE name = ?;";
        log_info("Preparing to permanently delete stream: %s", name);
    } else {
        // Disable the stream by setting enabled = 0
        sql = "UPDATE streams SET enabled = 0 WHERE name = ?;";
        log_info("Preparing to disable stream: %s", name);
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Bind parameters
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);

    // Execute statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to %s stream configuration: %s",
                permanent ? "permanently delete" : "disable",
                sqlite3_errmsg(db));

        // Finalize the prepared statement
        if (stmt) {
            sqlite3_finalize(stmt);
            stmt = NULL;
        }
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }

    if (permanent) {
        log_info("Permanently deleted stream configuration: %s", name);
    } else {
        log_info("Disabled stream configuration: %s", name);
    }

    pthread_mutex_unlock(db_mutex);

    return 0;
}

/**
 * Get a stream configuration from the database
 *
 * @param name Stream name to get
 * @param stream Stream configuration to fill
 * @return 0 on success, non-zero on failure
 */
int get_stream_config_by_name(const char *name, stream_config_t *stream) {
    int rc;
    sqlite3_stmt *stmt;
    int result = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!name || !stream) {
        log_error("Stream name and configuration pointer are required");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // After migrations, all columns are guaranteed to exist
    // Use a single query with all columns - column indices are fixed
    const char *sql =
        "SELECT name, url, enabled, streaming_enabled, width, height, fps, codec, priority, record, segment_duration, "
        "detection_based_recording, detection_model, detection_threshold, detection_interval, "
        "pre_detection_buffer, post_detection_buffer, detection_api_url, "
        "detection_object_filter, detection_object_filter_list, "
        "protocol, is_onvif, record_audio, backchannel_enabled, "
        "retention_days, detection_retention_days, max_storage_mb, "
        "tier_critical_multiplier, tier_important_multiplier, tier_ephemeral_multiplier, storage_priority, "
        "ptz_enabled, ptz_max_x, ptz_max_y, ptz_max_z, ptz_has_home, "
        "onvif_username, onvif_password, onvif_profile, onvif_port, "
        "record_on_schedule, recording_schedule, tags, admin_url, privacy_mode, motion_trigger_source, "
        "go2rtc_source_override, sub_stream_url, audio_voice_enhancement, detection_url, publish_url, "
        "detection_record_on_schedule, detection_recording_schedule, camera_uuid, location_uuid, playback_transport, eptz_config, "
        "observation_evidence_enabled, observation_labels, observation_max_age_days, observation_max_bytes, "
        "sight_health_enabled, sight_health_config "
        "FROM streams WHERE name = ?;";

    // Column index constants for readability
    enum {
        COL_NAME = 0, COL_URL, COL_ENABLED, COL_STREAMING_ENABLED,
        COL_WIDTH, COL_HEIGHT, COL_FPS, COL_CODEC, COL_PRIORITY, COL_RECORD, COL_SEGMENT_DURATION,
        COL_DETECTION_BASED_RECORDING, COL_DETECTION_MODEL, COL_DETECTION_THRESHOLD, COL_DETECTION_INTERVAL,
        COL_PRE_DETECTION_BUFFER, COL_POST_DETECTION_BUFFER, COL_DETECTION_API_URL,
        COL_DETECTION_OBJECT_FILTER, COL_DETECTION_OBJECT_FILTER_LIST,
        COL_PROTOCOL, COL_IS_ONVIF, COL_RECORD_AUDIO, COL_BACKCHANNEL_ENABLED,
        COL_RETENTION_DAYS, COL_DETECTION_RETENTION_DAYS, COL_MAX_STORAGE_MB,
        COL_TIER_CRITICAL_MULTIPLIER, COL_TIER_IMPORTANT_MULTIPLIER, COL_TIER_EPHEMERAL_MULTIPLIER, COL_STORAGE_PRIORITY,
        COL_PTZ_ENABLED, COL_PTZ_MAX_X, COL_PTZ_MAX_Y, COL_PTZ_MAX_Z, COL_PTZ_HAS_HOME,
        COL_ONVIF_USERNAME, COL_ONVIF_PASSWORD, COL_ONVIF_PROFILE, COL_ONVIF_PORT,
        COL_RECORD_ON_SCHEDULE, COL_RECORDING_SCHEDULE, COL_TAGS, COL_ADMIN_URL, COL_PRIVACY_MODE,
        COL_MOTION_TRIGGER_SOURCE, COL_GO2RTC_SOURCE_OVERRIDE, COL_SUB_STREAM_URL,
        COL_AUDIO_VOICE_ENHANCEMENT, COL_DETECTION_URL, COL_PUBLISH_URL,
        COL_DETECTION_RECORD_ON_SCHEDULE, COL_DETECTION_RECORDING_SCHEDULE,
        COL_CAMERA_UUID, COL_LOCATION_UUID, COL_PLAYBACK_TRANSPORT, COL_EPTZ_CONFIG,
        COL_OBSERVATION_EVIDENCE_ENABLED, COL_SIGHT_HEALTH_ENABLED
    };

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        memset(stream, 0, sizeof(stream_config_t));

        const char *camera_uuid =
            (const char *)sqlite3_column_text(stmt, COL_CAMERA_UUID);
        if (camera_uuid) {
            safe_strcpy(stream->camera_uuid, camera_uuid,
                        sizeof(stream->camera_uuid), 0);
        }
        const char *location_uuid =
            (const char *)sqlite3_column_text(stmt, COL_LOCATION_UUID);
        if (location_uuid) {
            safe_strcpy(stream->location_uuid, location_uuid,
                        sizeof(stream->location_uuid), 0);
        }

        // Basic stream settings
        const char *stream_name = (const char *)sqlite3_column_text(stmt, COL_NAME);
        if (stream_name) {
            safe_strcpy(stream->name, stream_name, MAX_STREAM_NAME, 0);
        }

        stream_secret_from_storage(stream->url, sizeof(stream->url),
                                   (const char *)sqlite3_column_text(stmt, COL_URL),
                                   STREAM_AAD_URL, stream->name, "url");

        stream->enabled = sqlite3_column_int(stmt, COL_ENABLED) != 0;
        stream->streaming_enabled = sqlite3_column_int(stmt, COL_STREAMING_ENABLED) != 0;
        stream->width = sqlite3_column_int(stmt, COL_WIDTH);
        stream->height = sqlite3_column_int(stmt, COL_HEIGHT);
        stream->fps = sqlite3_column_int(stmt, COL_FPS);

        const char *codec = (const char *)sqlite3_column_text(stmt, COL_CODEC);
        if (codec) {
            safe_strcpy(stream->codec, codec, sizeof(stream->codec), 0);
        }

        stream->priority = sqlite3_column_int(stmt, COL_PRIORITY);
        stream->record = sqlite3_column_int(stmt, COL_RECORD) != 0;
        stream->segment_duration = sqlite3_column_int(stmt, COL_SEGMENT_DURATION);

        // Detection settings
        stream->detection_based_recording = sqlite3_column_int(stmt, COL_DETECTION_BASED_RECORDING) != 0;

        const char *detection_model = (const char *)sqlite3_column_text(stmt, COL_DETECTION_MODEL);
        if (detection_model) {
            safe_strcpy(stream->detection_model, detection_model, MAX_PATH_LENGTH, 0);
        }

        stream->detection_threshold = (sqlite3_column_type(stmt, COL_DETECTION_THRESHOLD) != SQLITE_NULL)
            ? (float)sqlite3_column_double(stmt, COL_DETECTION_THRESHOLD) : 0.5f;
        stream->detection_interval = (sqlite3_column_type(stmt, COL_DETECTION_INTERVAL) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_DETECTION_INTERVAL) : 10;
        stream->pre_detection_buffer = (sqlite3_column_type(stmt, COL_PRE_DETECTION_BUFFER) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PRE_DETECTION_BUFFER) : 0;
        stream->post_detection_buffer = (sqlite3_column_type(stmt, COL_POST_DETECTION_BUFFER) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_POST_DETECTION_BUFFER) : 3;

        const char *detection_api_url = (const char *)sqlite3_column_text(stmt, COL_DETECTION_API_URL);
        if (detection_api_url) {
            safe_strcpy(stream->detection_api_url, detection_api_url, MAX_URL_LENGTH, 0);
        }

        // Detection object filter settings
        const char *detection_object_filter = (const char *)sqlite3_column_text(stmt, COL_DETECTION_OBJECT_FILTER);
        if (detection_object_filter) {
            safe_strcpy(stream->detection_object_filter, detection_object_filter, sizeof(stream->detection_object_filter), 0);
        } else {
            safe_strcpy(stream->detection_object_filter, "none", sizeof(stream->detection_object_filter), 0);
        }

        const char *detection_object_filter_list = (const char *)sqlite3_column_text(stmt, COL_DETECTION_OBJECT_FILTER_LIST);
        if (detection_object_filter_list) {
            safe_strcpy(stream->detection_object_filter_list, detection_object_filter_list, sizeof(stream->detection_object_filter_list), 0);
        }

        // Protocol and ONVIF
        stream->protocol = (sqlite3_column_type(stmt, COL_PROTOCOL) != SQLITE_NULL)
            ? (stream_protocol_t)sqlite3_column_int(stmt, COL_PROTOCOL) : STREAM_PROTOCOL_TCP;
        stream->is_onvif = sqlite3_column_int(stmt, COL_IS_ONVIF) != 0;
        stream->record_audio = sqlite3_column_int(stmt, COL_RECORD_AUDIO) != 0;
        stream->backchannel_enabled = sqlite3_column_int(stmt, COL_BACKCHANNEL_ENABLED) != 0;

        // Retention settings
        stream->retention_days = (sqlite3_column_type(stmt, COL_RETENTION_DAYS) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_RETENTION_DAYS) : 0;
        stream->detection_retention_days = (sqlite3_column_type(stmt, COL_DETECTION_RETENTION_DAYS) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_DETECTION_RETENTION_DAYS) : 0;
        stream->max_storage_mb = (sqlite3_column_type(stmt, COL_MAX_STORAGE_MB) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_MAX_STORAGE_MB) : 0;

        // Tier multiplier settings
        stream->tier_critical_multiplier = (sqlite3_column_type(stmt, COL_TIER_CRITICAL_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_CRITICAL_MULTIPLIER) : 3.0;
        stream->tier_important_multiplier = (sqlite3_column_type(stmt, COL_TIER_IMPORTANT_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_IMPORTANT_MULTIPLIER) : 2.0;
        stream->tier_ephemeral_multiplier = (sqlite3_column_type(stmt, COL_TIER_EPHEMERAL_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_EPHEMERAL_MULTIPLIER) : 0.25;
        stream->storage_priority = (sqlite3_column_type(stmt, COL_STORAGE_PRIORITY) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_STORAGE_PRIORITY) : 5;

        // PTZ settings
        stream->ptz_enabled = sqlite3_column_int(stmt, COL_PTZ_ENABLED) != 0;
        stream->ptz_max_x = (sqlite3_column_type(stmt, COL_PTZ_MAX_X) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_X) : 0;
        stream->ptz_max_y = (sqlite3_column_type(stmt, COL_PTZ_MAX_Y) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_Y) : 0;
        stream->ptz_max_z = (sqlite3_column_type(stmt, COL_PTZ_MAX_Z) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_Z) : 0;
        stream->ptz_has_home = sqlite3_column_int(stmt, COL_PTZ_HAS_HOME) != 0;

        // ONVIF credentials
        const char *onvif_username = (const char *)sqlite3_column_text(stmt, COL_ONVIF_USERNAME);
        if (onvif_username) {
            safe_strcpy(stream->onvif_username, onvif_username, sizeof(stream->onvif_username), 0);
        }

        stream_secret_from_storage(stream->onvif_password, sizeof(stream->onvif_password),
                                   (const char *)sqlite3_column_text(stmt, COL_ONVIF_PASSWORD),
                                   STREAM_AAD_ONVIF_PASSWORD, stream->name, "onvif_password");

        const char *onvif_profile = (const char *)sqlite3_column_text(stmt, COL_ONVIF_PROFILE);
        if (onvif_profile) {
            safe_strcpy(stream->onvif_profile, onvif_profile, sizeof(stream->onvif_profile), 0);
        }

        stream->onvif_port = (sqlite3_column_type(stmt, COL_ONVIF_PORT) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_ONVIF_PORT) : 0;

        // Recording schedule
        stream->record_on_schedule = sqlite3_column_int(stmt, COL_RECORD_ON_SCHEDULE) != 0;
        const char *recording_schedule_text = (const char *)sqlite3_column_text(stmt, COL_RECORDING_SCHEDULE);
        deserialize_recording_schedule(recording_schedule_text, stream->recording_schedule);

        // Tags
        const char *tags_val = (const char *)sqlite3_column_text(stmt, COL_TAGS);
        if (tags_val) {
            safe_strcpy(stream->tags, tags_val, sizeof(stream->tags), 0);
        } else {
            stream->tags[0] = '\0';
        }

        const char *admin_url = (const char *)sqlite3_column_text(stmt, COL_ADMIN_URL);
        if (admin_url) {
            safe_strcpy(stream->admin_url, admin_url, sizeof(stream->admin_url), 0);
        } else {
            stream->admin_url[0] = '\0';
        }

        // Privacy mode
        stream->privacy_mode = sqlite3_column_int(stmt, COL_PRIVACY_MODE) != 0;

        // Cross-stream motion trigger source
        const char *motion_trigger_source = (const char *)sqlite3_column_text(stmt, COL_MOTION_TRIGGER_SOURCE);
        if (motion_trigger_source) {
            safe_strcpy(stream->motion_trigger_source, motion_trigger_source, sizeof(stream->motion_trigger_source), 0);
        } else {
            stream->motion_trigger_source[0] = '\0';
        }

        // go2rtc source override
        {
            char override_tmp[8192];
            stream_secret_from_storage(override_tmp, sizeof(override_tmp),
                                       (const char *)sqlite3_column_text(stmt, COL_GO2RTC_SOURCE_OVERRIDE),
                                       STREAM_AAD_GO2RTC_SOURCE_OVERRIDE, stream->name,
                                       "go2rtc_source_override");
            if (string_has_non_whitespace(override_tmp)) {
                safe_strcpy(stream->go2rtc_source_override, override_tmp,
                            sizeof(stream->go2rtc_source_override), 0);
            } else {
                stream->go2rtc_source_override[0] = '\0';
            }
            secure_zero_memory(override_tmp, sizeof(override_tmp));
        }

        // Sub-stream URL
        stream_secret_from_storage(stream->sub_stream_url, sizeof(stream->sub_stream_url),
                                   (const char *)sqlite3_column_text(stmt, COL_SUB_STREAM_URL),
                                   STREAM_AAD_SUB_STREAM_URL, stream->name, "sub_stream_url");

        // Audio voice-enhancement opt-in (discussion #395)
        stream->audio_voice_enhancement = sqlite3_column_int(stmt, COL_AUDIO_VOICE_ENHANCEMENT) != 0;

        // Secondary detection stream URL
        stream_secret_from_storage(stream->detection_url, sizeof(stream->detection_url),
                                   (const char *)sqlite3_column_text(stmt, COL_DETECTION_URL),
                                   STREAM_AAD_DETECTION_URL, stream->name, "detection_url");

        // RTMP/RTMPS publish (restream) destination URL
        stream_secret_from_storage(stream->publish_url, sizeof(stream->publish_url),
                                   (const char *)sqlite3_column_text(stmt, COL_PUBLISH_URL),
                                   STREAM_AAD_PUBLISH_URL, stream->name, "publish_url");

        stream->detection_record_on_schedule =
            sqlite3_column_int(stmt, COL_DETECTION_RECORD_ON_SCHEDULE) != 0;
        const char *detection_schedule_text =
            (const char *)sqlite3_column_text(stmt, COL_DETECTION_RECORDING_SCHEDULE);
        deserialize_recording_schedule(detection_schedule_text,
                                       stream->detection_recording_schedule);

        const char *playback_transport =
            (const char *)sqlite3_column_text(stmt, COL_PLAYBACK_TRANSPORT);
        safe_strcpy(stream->playback_transport,
                    normalized_playback_transport(playback_transport),
                    sizeof(stream->playback_transport), 0);

        const char *eptz_config =
            (const char *)sqlite3_column_text(stmt, COL_EPTZ_CONFIG);
        safe_strcpy(stream->eptz_config, eptz_config ? eptz_config : "",
                    sizeof(stream->eptz_config), 0);
        load_observation_settings(stmt, COL_OBSERVATION_EVIDENCE_ENABLED, stream);
        load_sight_health(stmt, COL_SIGHT_HEALTH_ENABLED, stream);

        result = 0;
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }
    pthread_mutex_unlock(db_mutex);

    return result;
}

/**
 * Get a stream configuration by immutable camera UUID.
 */
int get_stream_config_by_uuid(const char *camera_uuid, stream_config_t *stream) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    sqlite3_stmt *stmt = NULL;
    char stream_name[MAX_STREAM_NAME] = {0};

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }
    if (!camera_uuid || strlen(camera_uuid) != CAMERA_UUID_STRING_SIZE - 1 ||
        !stream) {
        log_error("Valid camera UUID and stream configuration pointer are required");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    int rc = sqlite3_prepare_v2(
        db, "SELECT name FROM streams WHERE camera_uuid = ?;", -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, camera_uuid, -1, SQLITE_STATIC);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char *name = (const char *)sqlite3_column_text(stmt, 0);
            if (name) {
                safe_strcpy(stream_name, name, sizeof(stream_name), 0);
            }
        }
    } else {
        log_error("Failed to prepare camera UUID lookup: %s", sqlite3_errmsg(db));
    }

    if (stmt) {
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(db_mutex);

    if (stream_name[0] == '\0') {
        return -1;
    }
    return get_stream_config_by_name(stream_name, stream);
}

/**
 * Get all stream configurations from the database
 *
 * @param streams Array to fill with stream configurations
 * @param max_count Maximum number of streams to return
 * @return Number of streams found, or -1 on error
 */
static int get_all_stream_configs_on_connection(sqlite3 *db,
                                                stream_config_t *streams,
                                                int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!streams || max_count <= 0) {
        log_error("Invalid parameters for get_all_stream_configs");
        return -1;
    }

    // After migrations, all columns are guaranteed to exist
    const char *sql =
        "SELECT name, url, enabled, streaming_enabled, width, height, fps, codec, priority, record, segment_duration, "
        "detection_based_recording, detection_model, detection_threshold, detection_interval, "
        "pre_detection_buffer, post_detection_buffer, detection_api_url, "
        "detection_object_filter, detection_object_filter_list, "
        "protocol, is_onvif, record_audio, backchannel_enabled, "
        "retention_days, detection_retention_days, max_storage_mb, "
        "tier_critical_multiplier, tier_important_multiplier, tier_ephemeral_multiplier, storage_priority, "
        "ptz_enabled, ptz_max_x, ptz_max_y, ptz_max_z, ptz_has_home, "
        "onvif_username, onvif_password, onvif_profile, onvif_port, "
        "record_on_schedule, recording_schedule, tags, admin_url, privacy_mode, motion_trigger_source, "
        "go2rtc_source_override, sub_stream_url, audio_voice_enhancement, detection_url, publish_url, "
        "detection_record_on_schedule, detection_recording_schedule, camera_uuid, location_uuid, playback_transport, eptz_config, "
        "observation_evidence_enabled, observation_labels, observation_max_age_days, observation_max_bytes, "
        "sight_health_enabled, sight_health_config "
        "FROM streams ORDER BY name;";

    // Column index constants (same as get_stream_config_by_name)
    enum {
        COL_NAME = 0, COL_URL, COL_ENABLED, COL_STREAMING_ENABLED,
        COL_WIDTH, COL_HEIGHT, COL_FPS, COL_CODEC, COL_PRIORITY, COL_RECORD, COL_SEGMENT_DURATION,
        COL_DETECTION_BASED_RECORDING, COL_DETECTION_MODEL, COL_DETECTION_THRESHOLD, COL_DETECTION_INTERVAL,
        COL_PRE_DETECTION_BUFFER, COL_POST_DETECTION_BUFFER, COL_DETECTION_API_URL,
        COL_DETECTION_OBJECT_FILTER, COL_DETECTION_OBJECT_FILTER_LIST,
        COL_PROTOCOL, COL_IS_ONVIF, COL_RECORD_AUDIO, COL_BACKCHANNEL_ENABLED,
        COL_RETENTION_DAYS, COL_DETECTION_RETENTION_DAYS, COL_MAX_STORAGE_MB,
        COL_TIER_CRITICAL_MULTIPLIER, COL_TIER_IMPORTANT_MULTIPLIER, COL_TIER_EPHEMERAL_MULTIPLIER, COL_STORAGE_PRIORITY,
        COL_PTZ_ENABLED, COL_PTZ_MAX_X, COL_PTZ_MAX_Y, COL_PTZ_MAX_Z, COL_PTZ_HAS_HOME,
        COL_ONVIF_USERNAME, COL_ONVIF_PASSWORD, COL_ONVIF_PROFILE, COL_ONVIF_PORT,
        COL_RECORD_ON_SCHEDULE, COL_RECORDING_SCHEDULE, COL_TAGS, COL_ADMIN_URL, COL_PRIVACY_MODE,
        COL_MOTION_TRIGGER_SOURCE, COL_GO2RTC_SOURCE_OVERRIDE, COL_SUB_STREAM_URL,
        COL_AUDIO_VOICE_ENHANCEMENT, COL_DETECTION_URL, COL_PUBLISH_URL,
        COL_DETECTION_RECORD_ON_SCHEDULE, COL_DETECTION_RECORDING_SCHEDULE,
        COL_CAMERA_UUID, COL_LOCATION_UUID, COL_PLAYBACK_TRANSPORT, COL_EPTZ_CONFIG,
        COL_OBSERVATION_EVIDENCE_ENABLED, COL_SIGHT_HEALTH_ENABLED
    };

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        return -1;
    }

    while (count < max_count && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        stream_config_t *s = &streams[count];
        memset(s, 0, sizeof(stream_config_t));

        const char *camera_uuid =
            (const char *)sqlite3_column_text(stmt, COL_CAMERA_UUID);
        if (camera_uuid) {
            safe_strcpy(s->camera_uuid, camera_uuid,
                        sizeof(s->camera_uuid), 0);
        }
        const char *location_uuid =
            (const char *)sqlite3_column_text(stmt, COL_LOCATION_UUID);
        if (location_uuid) {
            safe_strcpy(s->location_uuid, location_uuid,
                        sizeof(s->location_uuid), 0);
        }

        // Basic settings
        const char *name = (const char *)sqlite3_column_text(stmt, COL_NAME);
        if (name) {
            safe_strcpy(s->name, name, MAX_STREAM_NAME, 0);
        }

        stream_secret_from_storage(s->url, sizeof(s->url),
                                   (const char *)sqlite3_column_text(stmt, COL_URL),
                                   STREAM_AAD_URL, s->name, "url");

        s->enabled = sqlite3_column_int(stmt, COL_ENABLED) != 0;
        s->streaming_enabled = sqlite3_column_int(stmt, COL_STREAMING_ENABLED) != 0;
        s->width = sqlite3_column_int(stmt, COL_WIDTH);
        s->height = sqlite3_column_int(stmt, COL_HEIGHT);
        s->fps = sqlite3_column_int(stmt, COL_FPS);

        const char *codec = (const char *)sqlite3_column_text(stmt, COL_CODEC);
        if (codec) {
            safe_strcpy(s->codec, codec, sizeof(s->codec), 0);
        }

        s->priority = sqlite3_column_int(stmt, COL_PRIORITY);
        s->record = sqlite3_column_int(stmt, COL_RECORD) != 0;
        s->segment_duration = sqlite3_column_int(stmt, COL_SEGMENT_DURATION);

        // Detection settings
        s->detection_based_recording = sqlite3_column_int(stmt, COL_DETECTION_BASED_RECORDING) != 0;

        const char *detection_model = (const char *)sqlite3_column_text(stmt, COL_DETECTION_MODEL);
        if (detection_model) {
            safe_strcpy(s->detection_model, detection_model, MAX_PATH_LENGTH, 0);
        }

        s->detection_threshold = (sqlite3_column_type(stmt, COL_DETECTION_THRESHOLD) != SQLITE_NULL)
            ? (float)sqlite3_column_double(stmt, COL_DETECTION_THRESHOLD) : 0.5f;
        s->detection_interval = (sqlite3_column_type(stmt, COL_DETECTION_INTERVAL) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_DETECTION_INTERVAL) : 10;
        s->pre_detection_buffer = (sqlite3_column_type(stmt, COL_PRE_DETECTION_BUFFER) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PRE_DETECTION_BUFFER) : 0;
        s->post_detection_buffer = (sqlite3_column_type(stmt, COL_POST_DETECTION_BUFFER) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_POST_DETECTION_BUFFER) : 3;

        const char *detection_api_url = (const char *)sqlite3_column_text(stmt, COL_DETECTION_API_URL);
        if (detection_api_url) {
            safe_strcpy(s->detection_api_url, detection_api_url, MAX_URL_LENGTH, 0);
        }

        // Detection object filter settings
        const char *detection_object_filter = (const char *)sqlite3_column_text(stmt, COL_DETECTION_OBJECT_FILTER);
        if (detection_object_filter) {
            safe_strcpy(s->detection_object_filter, detection_object_filter, sizeof(s->detection_object_filter), 0);
        } else {
            safe_strcpy(s->detection_object_filter, "none", sizeof(s->detection_object_filter), 0);
        }

        const char *detection_object_filter_list = (const char *)sqlite3_column_text(stmt, COL_DETECTION_OBJECT_FILTER_LIST);
        if (detection_object_filter_list) {
            safe_strcpy(s->detection_object_filter_list, detection_object_filter_list, sizeof(s->detection_object_filter_list), 0);
        }

        // Protocol and ONVIF
        s->protocol = (sqlite3_column_type(stmt, COL_PROTOCOL) != SQLITE_NULL)
            ? (stream_protocol_t)sqlite3_column_int(stmt, COL_PROTOCOL) : STREAM_PROTOCOL_TCP;
        s->is_onvif = sqlite3_column_int(stmt, COL_IS_ONVIF) != 0;
        s->record_audio = sqlite3_column_int(stmt, COL_RECORD_AUDIO) != 0;
        s->backchannel_enabled = sqlite3_column_int(stmt, COL_BACKCHANNEL_ENABLED) != 0;

        // Retention settings
        s->retention_days = (sqlite3_column_type(stmt, COL_RETENTION_DAYS) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_RETENTION_DAYS) : 0;
        s->detection_retention_days = (sqlite3_column_type(stmt, COL_DETECTION_RETENTION_DAYS) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_DETECTION_RETENTION_DAYS) : 0;
        s->max_storage_mb = (sqlite3_column_type(stmt, COL_MAX_STORAGE_MB) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_MAX_STORAGE_MB) : 0;

        // Tier multiplier settings
        s->tier_critical_multiplier = (sqlite3_column_type(stmt, COL_TIER_CRITICAL_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_CRITICAL_MULTIPLIER) : 3.0;
        s->tier_important_multiplier = (sqlite3_column_type(stmt, COL_TIER_IMPORTANT_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_IMPORTANT_MULTIPLIER) : 2.0;
        s->tier_ephemeral_multiplier = (sqlite3_column_type(stmt, COL_TIER_EPHEMERAL_MULTIPLIER) != SQLITE_NULL)
            ? sqlite3_column_double(stmt, COL_TIER_EPHEMERAL_MULTIPLIER) : 0.25;
        s->storage_priority = (sqlite3_column_type(stmt, COL_STORAGE_PRIORITY) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_STORAGE_PRIORITY) : 5;

        // PTZ settings
        s->ptz_enabled = sqlite3_column_int(stmt, COL_PTZ_ENABLED) != 0;
        s->ptz_max_x = (sqlite3_column_type(stmt, COL_PTZ_MAX_X) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_X) : 0;
        s->ptz_max_y = (sqlite3_column_type(stmt, COL_PTZ_MAX_Y) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_Y) : 0;
        s->ptz_max_z = (sqlite3_column_type(stmt, COL_PTZ_MAX_Z) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_PTZ_MAX_Z) : 0;
        s->ptz_has_home = sqlite3_column_int(stmt, COL_PTZ_HAS_HOME) != 0;

        // ONVIF credentials and settings
        const char *onvif_username = (const char *)sqlite3_column_text(stmt, COL_ONVIF_USERNAME);
        if (onvif_username) {
            safe_strcpy(s->onvif_username, onvif_username, sizeof(s->onvif_username), 0);
        }

        stream_secret_from_storage(s->onvif_password, sizeof(s->onvif_password),
                                   (const char *)sqlite3_column_text(stmt, COL_ONVIF_PASSWORD),
                                   STREAM_AAD_ONVIF_PASSWORD, s->name, "onvif_password");

        const char *onvif_profile = (const char *)sqlite3_column_text(stmt, COL_ONVIF_PROFILE);
        if (onvif_profile) {
            safe_strcpy(s->onvif_profile, onvif_profile, sizeof(s->onvif_profile), 0);
        }

        s->onvif_port = (sqlite3_column_type(stmt, COL_ONVIF_PORT) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, COL_ONVIF_PORT) : 0;

        // Recording schedule
        s->record_on_schedule = sqlite3_column_int(stmt, COL_RECORD_ON_SCHEDULE) != 0;
        const char *recording_schedule_text = (const char *)sqlite3_column_text(stmt, COL_RECORDING_SCHEDULE);
        deserialize_recording_schedule(recording_schedule_text, s->recording_schedule);

        // Tags
        const char *tags_val = (const char *)sqlite3_column_text(stmt, COL_TAGS);
        if (tags_val) {
            safe_strcpy(s->tags, tags_val, sizeof(s->tags), 0);
        } else {
            s->tags[0] = '\0';
        }

        const char *admin_url = (const char *)sqlite3_column_text(stmt, COL_ADMIN_URL);
        if (admin_url) {
            safe_strcpy(s->admin_url, admin_url, sizeof(s->admin_url), 0);
        } else {
            s->admin_url[0] = '\0';
        }

        // Privacy mode
        s->privacy_mode = sqlite3_column_int(stmt, COL_PRIVACY_MODE) != 0;

        // Cross-stream motion trigger source
        const char *motion_trigger_src = (const char *)sqlite3_column_text(stmt, COL_MOTION_TRIGGER_SOURCE);
        if (motion_trigger_src) {
            safe_strcpy(s->motion_trigger_source, motion_trigger_src, sizeof(s->motion_trigger_source), 0);
        } else {
            s->motion_trigger_source[0] = '\0';
        }

        // go2rtc source override
        {
            char override_tmp[8192];
            stream_secret_from_storage(override_tmp, sizeof(override_tmp),
                                       (const char *)sqlite3_column_text(stmt, COL_GO2RTC_SOURCE_OVERRIDE),
                                       STREAM_AAD_GO2RTC_SOURCE_OVERRIDE, s->name,
                                       "go2rtc_source_override");
            if (string_has_non_whitespace(override_tmp)) {
                safe_strcpy(s->go2rtc_source_override, override_tmp,
                            sizeof(s->go2rtc_source_override), 0);
            } else {
                s->go2rtc_source_override[0] = '\0';
            }
            secure_zero_memory(override_tmp, sizeof(override_tmp));
        }

        // Sub-stream URL
        stream_secret_from_storage(s->sub_stream_url, sizeof(s->sub_stream_url),
                                   (const char *)sqlite3_column_text(stmt, COL_SUB_STREAM_URL),
                                   STREAM_AAD_SUB_STREAM_URL, s->name, "sub_stream_url");

        // Audio voice-enhancement opt-in (discussion #395)
        s->audio_voice_enhancement = sqlite3_column_int(stmt, COL_AUDIO_VOICE_ENHANCEMENT) != 0;

        // Secondary detection stream URL
        stream_secret_from_storage(s->detection_url, sizeof(s->detection_url),
                                   (const char *)sqlite3_column_text(stmt, COL_DETECTION_URL),
                                   STREAM_AAD_DETECTION_URL, s->name, "detection_url");

        // RTMP/RTMPS publish (restream) destination URL
        stream_secret_from_storage(s->publish_url, sizeof(s->publish_url),
                                   (const char *)sqlite3_column_text(stmt, COL_PUBLISH_URL),
                                   STREAM_AAD_PUBLISH_URL, s->name, "publish_url");

        s->detection_record_on_schedule =
            sqlite3_column_int(stmt, COL_DETECTION_RECORD_ON_SCHEDULE) != 0;
        const char *detection_schedule_text =
            (const char *)sqlite3_column_text(stmt, COL_DETECTION_RECORDING_SCHEDULE);
        deserialize_recording_schedule(detection_schedule_text,
                                       s->detection_recording_schedule);

        const char *playback_transport =
            (const char *)sqlite3_column_text(stmt, COL_PLAYBACK_TRANSPORT);
        safe_strcpy(s->playback_transport,
                    normalized_playback_transport(playback_transport),
                    sizeof(s->playback_transport), 0);

        const char *eptz_config =
            (const char *)sqlite3_column_text(stmt, COL_EPTZ_CONFIG);
        safe_strcpy(s->eptz_config, eptz_config ? eptz_config : "",
                    sizeof(s->eptz_config), 0);
        load_observation_settings(stmt, COL_OBSERVATION_EVIDENCE_ENABLED, s);
        load_sight_health(stmt, COL_SIGHT_HEALTH_ENABLED, s);

        count++;
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }
    if (rc != SQLITE_DONE && count < max_count) {
        log_error("Failed to read stream configurations: %s", sqlite3_errmsg(db));
        return -1;
    }

    return count;
}

int get_all_stream_configs(stream_config_t *streams, int max_count) {
    pthread_mutex_t *mutex = get_db_mutex();
    pthread_mutex_lock(mutex);
    int count = get_all_stream_configs_on_connection(get_db_handle(), streams, max_count);
    pthread_mutex_unlock(mutex);
    return count;
}

int get_all_stream_configs_readonly(stream_config_t *streams, int max_count) {
    if (!streams || max_count <= 0) return -1;
    sqlite3 *connection = NULL;
    if (db_open_readonly_connection(&connection) != 0) return -1;
    sqlite3_busy_timeout(connection, 1000);
    int count = get_all_stream_configs_on_connection(connection, streams, max_count);
    db_close_readonly_connection(connection);
    return count;
}

/**
 * Check if a stream is eligible for live streaming
 *
 * @param stream_name Name of the stream to check
 * @return 1 if eligible, 0 if not eligible, -1 on error
 */
int is_stream_eligible_for_live_streaming(const char *stream_name) {
    int rc;
    sqlite3_stmt *stmt;
    int result = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name) {
        log_error("Stream name is required");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT enabled, streaming_enabled, privacy_mode FROM streams WHERE name = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Bind parameters
    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        bool enabled = sqlite3_column_int(stmt, 0) != 0;
        bool streaming_enabled = sqlite3_column_int(stmt, 1) != 0;
        bool privacy_mode = sqlite3_column_int(stmt, 2) != 0;

        // Stream is eligible if it's enabled, streaming is enabled, and privacy mode is off
        result = (enabled && streaming_enabled && !privacy_mode) ? 1 : 0;

        if (!enabled) {
            log_info("Stream %s is not eligible for live streaming: not enabled", stream_name);
        } else if (!streaming_enabled) {
            log_info("Stream %s is not eligible for live streaming: streaming not enabled", stream_name);
        } else if (privacy_mode) {
            log_info("Stream %s is not eligible for live streaming: privacy mode active", stream_name);
        }
    } else {
        log_error("Stream %s not found", stream_name);
        result = 0; // Not eligible if not found
    }

    // Finalize the prepared statement
    if (stmt) {
        sqlite3_finalize(stmt);
        stmt = NULL;
    }
    pthread_mutex_unlock(db_mutex);

    return result;
}

/**
 * Count the number of enabled stream configurations in the database
 *
 * @return Number of enabled streams, or -1 on error
 */
int get_enabled_stream_count(void) {
    int rc;
    sqlite3_stmt *stmt;
    int count = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT COUNT(*) FROM streams WHERE enabled = 1;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }

    // finalize the prepared statement
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

/**
 * Count the number of stream configurations in the database
 *
 * @return Number of streams, or -1 on error
 */
int count_stream_configs(void) {
    int rc;
    sqlite3_stmt *stmt;
    int count = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT COUNT(*) FROM streams;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }

    // finalize the prepared statement
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

/**
 * Get retention configuration for a stream
 *
 * @param stream_name Stream name
 * @param config Pointer to retention config structure to fill
 * @return 0 on success, non-zero on failure
 */
int get_stream_retention_config(const char *stream_name, stream_retention_config_t *config) {
    int rc;
    sqlite3_stmt *stmt;
    int result = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name || !config) {
        log_error("Stream name and config pointer are required");
        return -1;
    }

    // Set defaults
    config->retention_days = -1;
    config->detection_retention_days = -1;
    config->max_storage_mb = 0;

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT retention_days, detection_retention_days, max_storage_mb "
                      "FROM streams WHERE name = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        if (sqlite3_column_type(stmt, 0) != SQLITE_NULL) {
            config->retention_days = sqlite3_column_int(stmt, 0);
        }
        if (sqlite3_column_type(stmt, 1) != SQLITE_NULL) {
            config->detection_retention_days = sqlite3_column_int(stmt, 1);
        }
        if (sqlite3_column_type(stmt, 2) != SQLITE_NULL) {
            config->max_storage_mb = (uint64_t)sqlite3_column_int64(stmt, 2);
        }
        result = 0;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return result;
}

/**
 * Set retention configuration for a stream
 *
 * @param stream_name Stream name
 * @param config Pointer to retention config structure with new values
 * @return 0 on success, non-zero on failure
 */
int set_stream_retention_config(const char *stream_name, const stream_retention_config_t *config) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name || !config) {
        log_error("Stream name and config are required");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE streams SET retention_days = ?, detection_retention_days = ?, "
                      "max_storage_mb = ? WHERE name = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, config->retention_days);
    sqlite3_bind_int(stmt, 2, config->detection_retention_days);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)config->max_storage_mb);
    sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (rc != SQLITE_DONE) {
        log_error("Failed to update stream retention config: %s", sqlite3_errmsg(db));
        return -1;
    }

    log_info("Updated retention config for stream %s: retention_days=%d, detection_retention_days=%d, max_storage_mb=%lu",
             stream_name, config->retention_days, config->detection_retention_days,
             (unsigned long)config->max_storage_mb);

    return 0;
}

/**
 * Run a single-column name query and copy each row into `names`.
 *
 * Shared by the stream-name listings below; `caller` only labels log lines.
 */
static int collect_stream_names(const char *sql, const char *caller,
                                char names[][MAX_STREAM_NAME], int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!names || max_count <= 0) {
        log_error("Invalid parameters for %s", caller);
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement for %s: %s", caller, sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name) {
            safe_strcpy(names[count], name, MAX_STREAM_NAME, 0);
            count++;
        }
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

/**
 * Get all enabled stream names
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of streams found, or -1 on error
 */
int get_all_stream_names(char names[][MAX_STREAM_NAME], int max_count) {
    return collect_stream_names(
        "SELECT name FROM streams WHERE enabled = 1 ORDER BY name;",
        "get_all_stream_names", names, max_count);
}

/**
 * Get every configured stream name, enabled or not, for retention processing
 *
 * Enabled streams are listed first (each group sorted by name) so a cleanup
 * pass working under a time budget reaches the live cameras before it works
 * through a backlog on disabled ones.
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of streams found, or -1 on error
 */
int get_all_stream_names_including_disabled(char names[][MAX_STREAM_NAME], int max_count) {
    return collect_stream_names(
        "SELECT name FROM streams ORDER BY enabled DESC, name;",
        "get_all_stream_names_including_disabled", names, max_count);
}

/**
 * Get stream names that still own rows in `recordings` but no longer have a
 * row in `streams` (cameras that were permanently deleted)
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of orphaned stream names found (sorted by name), or -1 on error
 */
int get_orphaned_recording_stream_names(char names[][MAX_STREAM_NAME], int max_count) {
    // The DISTINCT runs first over the covering stream_name index, so the
    // existence probe against `streams` costs one lookup per camera rather
    // than one per recording row (about 20 ms at 500k rows).
    return collect_stream_names(
        "SELECT stream_name FROM (SELECT DISTINCT stream_name FROM recordings) r "
        "WHERE stream_name IS NOT NULL AND stream_name != '' "
        "AND NOT EXISTS (SELECT 1 FROM streams s WHERE s.name = r.stream_name) "
        "ORDER BY stream_name;",
        "get_orphaned_recording_stream_names", names, max_count);
}

/**
 * Get storage usage for a stream in bytes
 *
 * @param stream_name Stream name
 * @return Total size in bytes, or 0 on error
 */
uint64_t get_stream_storage_usage_db(const char *stream_name) {
    int rc;
    sqlite3_stmt *stmt;
    uint64_t size_bytes = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return 0;
    }

    if (!stream_name) {
        log_error("Stream name is required");
        return 0;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT COALESCE(SUM(size_bytes), 0) FROM recordings "
                      "WHERE stream_name = ? AND is_complete = 1;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        size_bytes = (uint64_t)sqlite3_column_int64(stmt, 0);
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return size_bytes;
}

/**
 * Read the per-stream sight-health opt-in flags (migration 0108).
 * Used by the Prometheus metrics endpoint; returns the enabled flag for
 * every configured stream (including disabled/soft-deleted rows, which
 * report 0). Names are copied with safe_strcpy.
 *
 * @param names Output array of stream names (caller-allocated, max_entries entries)
 * @param enabled Output array of 0/1 flags (same indexing as names)
 * @param max_entries Capacity of both arrays
 * @return number of entries written, or -1 on error
 */
int db_streams_list_sight_health_enabled(char names[][MAX_STREAM_NAME],
                                         uint8_t *enabled,
                                         size_t max_entries) {
    if (!names || !enabled || max_entries == 0) {
        return -1;
    }

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT name, sight_health_enabled FROM streams ORDER BY name;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) {
        log_error("Failed to prepare sight-health metrics query: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    size_t count = 0;
    while (count < max_entries && sqlite3_step(stmt) == SQLITE_ROW) {
        const char *name = (const char *)sqlite3_column_text(stmt, 0);
        if (name) {
            safe_strcpy(names[count], name, MAX_STREAM_NAME, 0);
            enabled[count] = sqlite3_column_int(stmt, 1) != 0 ? 1 : 0;
            count++;
        }
    }
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    return (int)count;
}
