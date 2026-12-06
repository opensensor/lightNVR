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
#include <ctype.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <stdatomic.h>

#include "database/db_recordings.h"
#include "storage/storage_deletion.h"
#include "database/db_core.h"
#include "database/db_storage_targets.h"
#include "core/logger.h"
#include "utils/strings.h"

#define MAX_MULTI_FILTER_VALUES 32
#define MAX_MULTI_FILTER_VALUE_LEN 128

/*
 * "Visible" predicate shared by the overview/timeline read paths.
 *
 * Complete segments are always visible.  A segment that is still being
 * recorded (is_complete = 0, end_time not yet set — issue #482) is visible
 * only while its start_time is fresh enough to belong to a live segment:
 * an active segment's start_time can age by at most its configured
 * segment_duration before rotation, so 2x that duration is a safe grace
 * window.  This also self-expires incomplete "zombie" rows left behind when
 * a writer thread is killed mid-segment (those keep their fixed, aging
 * start_time and drop out of the view once the window passes; the startup
 * reconcile pass in storage_manager.c finalizes them with any playback issue reported separately).
 *
 * When the per-stream config row is missing we fall back to the schema
 * default of 900 s.  The LEFT JOIN on streams is indexed on streams.name
 * (UNIQUE), so it is one cache-warm lookup per candidate row.
 */
#define RECORDINGS_VISIBLE_PREDICATE \
    "((r.is_complete = 1 AND r.end_time IS NOT NULL)" \
    " OR (r.is_complete = 0 AND COALESCE(r.end_time, 0) = 0" \
    " AND r.start_time >= CAST(strftime('%s','now') AS INTEGER)" \
    " - (2 * COALESCE(NULLIF(s.segment_duration, 0), 900))))"

/*
 * In-process change generation for the recordings table. Every mutation that
 * can alter what the recording list / count queries return bumps it, so
 * short-TTL caches keyed on a filter signature can drop stale totals as soon
 * as a segment completes or is deleted instead of waiting for the TTL.
 * Deletions that bypass this module (storage_deletion.c retention sweeps) are
 * covered by the TTL alone.
 */
static atomic_uint_fast64_t recordings_generation = 1;

static void bump_recordings_generation(void) {
    atomic_fetch_add_explicit(&recordings_generation, 1, memory_order_relaxed);
}

uint64_t db_recordings_generation(void) {
    return (uint64_t)atomic_load_explicit(&recordings_generation,
                                          memory_order_relaxed);
}

/*
 * Link detections which arrived while a recording segment was rotating or
 * before its database ID became visible to producers. The caller holds the
 * database mutex and has already marked recording_id complete, so its exact
 * [start_time, end_time] interval is available for an unambiguous backfill.
 *
 * The bounded stream/time lookup uses the partial annotation index added by
 * migration 0047, so segment completion never scans the full detections table.
 * Existing links are never overwritten.
 */
static int backfill_recording_detection_links_locked(sqlite3 *db,
                                                     uint64_t recording_id) {
    sqlite3_stmt *stmt = NULL;
    const char *recording_sql =
        "SELECT stream_name, camera_uuid, start_time, end_time "
        "FROM recordings "
        "WHERE id = ? AND is_complete = 1 AND end_time IS NOT NULL;";

    int rc = sqlite3_prepare_v2(db, recording_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare completed recording lookup: %s",
                  sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)recording_id);

    rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE) {
        sqlite3_finalize(stmt);
        return 0;
    }
    if (rc != SQLITE_ROW) {
        log_error("Failed to load completed recording for detection backfill: %s",
                  sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    char stream_name[MAX_STREAM_NAME];
    char camera_uuid[LIGHTNVR_UUID_STRING_SIZE];
    const unsigned char *db_stream_name = sqlite3_column_text(stmt, 0);
    const unsigned char *db_camera_uuid = sqlite3_column_text(stmt, 1);
    safe_strcpy(stream_name,
                db_stream_name ? (const char *)db_stream_name : "",
                sizeof(stream_name), 0);
    safe_strcpy(camera_uuid,
                db_camera_uuid ? (const char *)db_camera_uuid : "",
                sizeof(camera_uuid), 0);
    time_t start_time = (time_t)sqlite3_column_int64(stmt, 2);
    time_t end_time = (time_t)sqlite3_column_int64(stmt, 3);
    sqlite3_finalize(stmt);
    stmt = NULL;

    const char *update_sql =
        "UPDATE detections "
        "SET recording_id = ?, "
        "    camera_uuid = COALESCE(NULLIF(camera_uuid, ''), NULLIF(?, '')) "
        "WHERE recording_id IS NULL "
        "  AND stream_name = ? "
        "  AND timestamp >= ? "
        "  AND timestamp <= ?;";

    rc = sqlite3_prepare_v2(db, update_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare recording detection-link backfill: %s",
                  sqlite3_errmsg(db));
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)recording_id);
    sqlite3_bind_text(stmt, 2, camera_uuid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)start_time);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)end_time);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to backfill recording detection links: %s",
                  sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        return -1;
    }

    int linked = sqlite3_changes(db);
    sqlite3_finalize(stmt);
    return linked;
}

static int parse_csv_filter_values(const char *csv,
                                   char values[][MAX_MULTI_FILTER_VALUE_LEN],
                                   int max_values) {
    if (!csv || !*csv || max_values <= 0) {
        return 0;
    }

    char buffer[MAX_MULTI_FILTER_VALUES * MAX_MULTI_FILTER_VALUE_LEN];
    safe_strcpy(buffer, csv, sizeof(buffer), 0);

    int count = 0;
    char *saveptr = NULL;
    char *token = strtok_r(buffer, ",", &saveptr);

    while (token && count < max_values) {
        token = trim_ascii_whitespace(token);
        if (*token) {
            bool duplicate = false;
            for (int i = 0; i < count; i++) {
                if (strcmp(values[i], token) == 0) {
                    duplicate = true;
                    break;
                }
            }

            if (!duplicate) {
                safe_strcpy(values[count], token, MAX_MULTI_FILTER_VALUE_LEN, 0);
                count++;
            }
        }

        token = strtok_r(NULL, ",", &saveptr);
    }

    return count;
}

// Add recording metadata to the database
uint64_t add_recording_metadata(const recording_metadata_t *metadata) {
    int rc;
    sqlite3_stmt *stmt;
    uint64_t recording_id = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return 0;
    }

    if (!metadata) {
        log_error("Recording metadata is required");
        return 0;
    }

    char target_uuid[LIGHTNVR_UUID_STRING_SIZE] = {0};
    char object_key[STORAGE_TARGET_OBJECT_KEY_MAX] = {0};
    const char *placement_reason = metadata->placement_reason[0]
        ? metadata->placement_reason : "default-target";
    int64_t policy_version = metadata->storage_policy_version;
    bool has_target_uuid = metadata->storage_target_uuid[0] != '\0';
    bool has_object_key = metadata->object_key[0] != '\0';
    if (has_target_uuid != has_object_key) {
        log_error("Recording storage identity requires both target UUID and object key");
        return 0;
    }
    if (has_target_uuid) {
        char resolved_path[MAX_PATH_LENGTH];
        if (db_storage_target_resolve_path(metadata->storage_target_uuid,
                                           metadata->object_key,
                                           resolved_path) != 0 ||
            strcmp(resolved_path, metadata->file_path) != 0) {
            log_error("Recording storage identity does not resolve to its file path");
            return 0;
        }
        safe_strcpy(target_uuid, metadata->storage_target_uuid,
                    sizeof(target_uuid), 0);
        safe_strcpy(object_key, metadata->object_key, sizeof(object_key), 0);
    } else {
        (void)db_storage_target_classify_path(metadata->file_path, target_uuid,
                                              object_key);
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "INSERT INTO recordings (stream_name, file_path, start_time, end_time, "
                      "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
                      "retention_tier, disk_pressure_eligible, schedule_restricted, camera_uuid, "
                      "storage_target_uuid, object_key, placement_reason, storage_policy_version) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                      "COALESCE(NULLIF(?, ''), "
                      "(SELECT camera_uuid FROM streams WHERE name = ?)), ?, ?, ?, ?);";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    sqlite3_bind_text(stmt, 1, metadata->stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, metadata->file_path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)metadata->start_time);

    if (metadata->end_time > 0) {
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)metadata->end_time);
    } else {
        sqlite3_bind_null(stmt, 4);
    }

    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)metadata->size_bytes);
    sqlite3_bind_int(stmt, 6, metadata->width);
    sqlite3_bind_int(stmt, 7, metadata->height);
    sqlite3_bind_int(stmt, 8, metadata->fps);
    sqlite3_bind_text(stmt, 9, metadata->codec, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 10, metadata->is_complete ? 1 : 0);

    // Bind trigger_type, default to 'scheduled' if not set
    const char *trigger_type = (metadata->trigger_type[0] != '\0') ? metadata->trigger_type : "scheduled";
    sqlite3_bind_text(stmt, 11, trigger_type, -1, SQLITE_STATIC);

    // Bind retention tier and disk pressure eligibility.
    //
    // Central safety net: every creation site memset()s the metadata struct to
    // zero, which historically inserted disk_pressure_eligible = 0. Because the
    // emergency/disk-pressure cleanup query requires disk_pressure_eligible = 1,
    // that silently disabled the last-resort eviction path and let the disk fill
    // to 100%. Derive eligibility from protection status here so any caller
    // (present or future) is safe: an unprotected recording is always eligible
    // for disk-pressure eviction; protected recordings never are.
    int retention_tier = metadata->retention_tier;
    if (retention_tier < RETENTION_TIER_CRITICAL || retention_tier > RETENTION_TIER_EPHEMERAL) {
        retention_tier = RETENTION_TIER_STANDARD;
    }
    sqlite3_bind_int(stmt, 12, retention_tier);
    bool pressure_eligible = metadata->disk_pressure_eligible || !metadata->protected;
    sqlite3_bind_int(stmt, 13, pressure_eligible ? 1 : 0);
    if (metadata->schedule_restricted < 0) {
        sqlite3_bind_null(stmt, 14);
    } else {
        sqlite3_bind_int(stmt, 14, metadata->schedule_restricted ? 1 : 0);
    }
    sqlite3_bind_text(stmt, 15, metadata->camera_uuid, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 16, metadata->stream_name, -1, SQLITE_STATIC);
    if (target_uuid[0]) {
        sqlite3_bind_text(stmt, 17, target_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 18, object_key, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 19, placement_reason, -1, SQLITE_TRANSIENT);
    } else {
        sqlite3_bind_null(stmt, 17);
        sqlite3_bind_null(stmt, 18);
        sqlite3_bind_null(stmt, 19);
    }
    if (policy_version > 0) sqlite3_bind_int64(stmt, 20, policy_version);
    else sqlite3_bind_null(stmt, 20);

    // Execute statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to add recording metadata: %s", sqlite3_errmsg(db));
    } else {
        recording_id = (uint64_t)sqlite3_last_insert_rowid(db);
        bump_recordings_generation();
        log_debug("Added recording metadata with ID %llu", (unsigned long long)recording_id);
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return recording_id;
}

// Update recording metadata in the database
static int update_recording_metadata_with_issue(uint64_t id, time_t end_time,
                             uint64_t size_bytes, bool is_complete,
                             const char *playback_issue) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET end_time = ?, size_bytes = ?, is_complete = ?, "
                      "playback_issue = COALESCE(?5, playback_issue) "
                      "WHERE id = ?4;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)end_time);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)size_bytes);
    sqlite3_bind_int(stmt, 3, is_complete ? 1 : 0);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)id);

    if (playback_issue) sqlite3_bind_text(stmt, 5, playback_issue, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 5);

    // Execute statement
    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update recording metadata: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    bump_recordings_generation();

    if (is_complete && end_time > 0) {
        int linked = backfill_recording_detection_links_locked(db, id);
        if (linked > 0) {
            log_debug("Linked %d unassigned detections to completed recording %llu",
                      linked, (unsigned long long)id);
        } else if (linked < 0) {
            /* Recording finalization succeeded. Keep that durable result even
             * if the annotation repair failed; the error above is actionable
             * and timestamp fallbacks continue to serve legacy rows. */
            log_warn("Recording %llu completed but detection-link backfill failed",
                     (unsigned long long)id);
        }
    }

    pthread_mutex_unlock(db_mutex);

    return 0;
}

int update_recording_metadata(uint64_t id, time_t end_time,
                             uint64_t size_bytes, bool is_complete) {
    return update_recording_metadata_with_issue(id, end_time, size_bytes, is_complete, NULL);
}

int finalize_recording_reconciliation(uint64_t id, time_t end_time,
                                      uint64_t size_bytes, const char *playback_issue) {
    if (!playback_issue) return -1;
    return update_recording_metadata_with_issue(id, end_time, size_bytes, true, playback_issue);
}

/**
 * Correct the start_time of an existing recording in the database.
 *
 * Used after flushing the pre-event circular buffer into a detection recording
 * so that the stored start_time matches the actual first packet timestamp
 * rather than the time mp4_writer_create() was called.
 */
int update_recording_start_time(uint64_t id, time_t start_time) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET start_time = ? WHERE id = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare update_recording_start_time statement: %s",
                  sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)start_time);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update recording start_time (id=%llu): %s",
                  (unsigned long long)id, sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    bump_recordings_generation();

    log_debug("Corrected start_time for recording ID %llu to %ld",
              (unsigned long long)id, (long)start_time);
    return 0;
}

// Get recording metadata by ID
int get_recording_metadata_by_id(uint64_t id, recording_metadata_t *metadata) {
    int rc;
    sqlite3_stmt *stmt;
    int result = -1;

    if (!metadata) {
        log_error("Invalid parameters for get_recording_metadata_by_id");
        return -1;
    }

    /* Detail/playback/download lookups read a private WAL snapshot so they
     * never queue behind the writer mutex (see db_open_readonly_connection). */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    const char *sql = "SELECT r.id, r.stream_name, r.file_path, "
                      "r.start_time, r.end_time, "
                      "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
                      "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
                      "schedule_restricted, camera_uuid, r.storage_target_uuid, "
                      "r.object_key, r.placement_reason, r.storage_policy_version, r.playback_issue "
                      "FROM recordings r WHERE r.id = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)id);

    // Execute query and fetch result
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        metadata->id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *stream = (const char *)sqlite3_column_text(stmt, 1);
        if (stream) {
            safe_strcpy(metadata->stream_name, stream, sizeof(metadata->stream_name), 0);
        } else {
            metadata->stream_name[0] = '\0';
        }

        const char *path = (const char *)sqlite3_column_text(stmt, 2);
        if (path) {
            safe_strcpy(metadata->file_path, path, sizeof(metadata->file_path), 0);
        } else {
            metadata->file_path[0] = '\0';
        }

        metadata->start_time = (time_t)sqlite3_column_int64(stmt, 3);

        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            metadata->end_time = (time_t)sqlite3_column_int64(stmt, 4);
        } else {
            metadata->end_time = 0;
        }

        metadata->size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        metadata->width = sqlite3_column_int(stmt, 6);
        metadata->height = sqlite3_column_int(stmt, 7);
        metadata->fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(metadata->codec, codec, sizeof(metadata->codec), 0);
        } else {
            metadata->codec[0] = '\0';
        }

        metadata->is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
        if (trigger_type) {
            safe_strcpy(metadata->trigger_type, trigger_type, sizeof(metadata->trigger_type), 0);
        } else {
            safe_strcpy(metadata->trigger_type, "scheduled", sizeof(metadata->trigger_type), 0);
        }

        metadata->protected = sqlite3_column_int(stmt, 12) != 0;

        if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
            metadata->retention_override_days = sqlite3_column_int(stmt, 13);
        } else {
            metadata->retention_override_days = -1;
        }

        metadata->retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
        metadata->disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 15) != 0) : true;
        metadata->schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 16) != 0) : -1;
        const char *camera_uuid = (const char *)sqlite3_column_text(stmt, 17);
        safe_strcpy(metadata->camera_uuid, camera_uuid ? camera_uuid : "",
                    sizeof(metadata->camera_uuid), 0);
        const char *target_uuid = (const char *)sqlite3_column_text(stmt, 18);
        safe_strcpy(metadata->storage_target_uuid,
                    target_uuid ? target_uuid : "",
                    sizeof(metadata->storage_target_uuid), 0);
        const char *object_key = (const char *)sqlite3_column_text(stmt, 19);
        safe_strcpy(metadata->object_key, object_key ? object_key : "",
                    sizeof(metadata->object_key), 0);
        const char *placement_reason =
            (const char *)sqlite3_column_text(stmt, 20);
        safe_strcpy(metadata->placement_reason,
                    placement_reason ? placement_reason : "",
                    sizeof(metadata->placement_reason), 0);
        metadata->storage_policy_version =
            sqlite3_column_type(stmt, 21) == SQLITE_NULL
                ? 0 : sqlite3_column_int64(stmt, 21);

        const char *playback_issue = (const char *)sqlite3_column_text(stmt, 22);
        safe_strcpy((*metadata).playback_issue, playback_issue ? playback_issue : "",
                    sizeof((*metadata).playback_issue), 0);

        result = 0; // Success
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    if (result == 0 && metadata->storage_target_uuid[0] &&
        metadata->object_key[0]) {
        char resolved_path[MAX_PATH_LENGTH];
        if (db_storage_target_resolve_path(metadata->storage_target_uuid,
                                           metadata->object_key,
                                           resolved_path) == 0) {
            safe_strcpy(metadata->file_path, resolved_path,
                        sizeof(metadata->file_path), 0);
        } else {
            log_warn("Could not resolve storage identity for recording %llu; using compatibility path",
                     (unsigned long long)id);
        }
    }

    return result;
}

// Get recording metadata by file path
int get_recording_metadata_by_path(const char *file_path, recording_metadata_t *metadata) {
    int rc;
    sqlite3_stmt *stmt;
    int result = -1;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!file_path || !metadata) {
        log_error("Invalid parameters for get_recording_metadata_by_path");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "SELECT id, stream_name, file_path, start_time, end_time, "
                      "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
                      "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
                      "schedule_restricted, camera_uuid, playback_issue "
                      "FROM recordings WHERE file_path = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, file_path, -1, SQLITE_STATIC);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        metadata->id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *stream = (const char *)sqlite3_column_text(stmt, 1);
        if (stream) {
            safe_strcpy(metadata->stream_name, stream, sizeof(metadata->stream_name), 0);
        } else {
            metadata->stream_name[0] = '\0';
        }

        const char *path = (const char *)sqlite3_column_text(stmt, 2);
        if (path) {
            safe_strcpy(metadata->file_path, path, sizeof(metadata->file_path), 0);
        } else {
            metadata->file_path[0] = '\0';
        }

        metadata->start_time = (time_t)sqlite3_column_int64(stmt, 3);

        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            metadata->end_time = (time_t)sqlite3_column_int64(stmt, 4);
        } else {
            metadata->end_time = 0;
        }

        metadata->size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        metadata->width = sqlite3_column_int(stmt, 6);
        metadata->height = sqlite3_column_int(stmt, 7);
        metadata->fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(metadata->codec, codec, sizeof(metadata->codec), 0);
        } else {
            metadata->codec[0] = '\0';
        }

        metadata->is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
        if (trigger_type) {
            safe_strcpy(metadata->trigger_type, trigger_type, sizeof(metadata->trigger_type), 0);
        } else {
            safe_strcpy(metadata->trigger_type, "scheduled", sizeof(metadata->trigger_type), 0);
        }

        metadata->protected = sqlite3_column_int(stmt, 12) != 0;

        if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
            metadata->retention_override_days = sqlite3_column_int(stmt, 13);
        } else {
            metadata->retention_override_days = -1;
        }

        metadata->retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
        metadata->disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 15) != 0) : true;
        metadata->schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 16) != 0) : -1;
        const char *camera_uuid = (const char *)sqlite3_column_text(stmt, 17);
        safe_strcpy(metadata->camera_uuid, camera_uuid ? camera_uuid : "",
                    sizeof(metadata->camera_uuid), 0);

        const char *playback_issue = (const char *)sqlite3_column_text(stmt, 18);
        safe_strcpy((*metadata).playback_issue, playback_issue ? playback_issue : "",
                    sizeof((*metadata).playback_issue), 0);

        result = 0; // Success
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return result;
}

// Get recording metadata from the database
int get_recording_metadata(time_t start_time, time_t end_time,
                          const char *stream_name, recording_metadata_t *metadata,
                          int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!metadata || max_count <= 0) {
        log_error("Invalid parameters for get_recording_metadata");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // Build query based on filters
    char sql[1024];
    snprintf(sql, sizeof(sql), "SELECT id, stream_name, file_path, start_time, end_time, "
                 "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
                 "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
                 "schedule_restricted, camera_uuid, playback_issue "
                 "FROM recordings WHERE is_complete = 1 AND end_time IS NOT NULL"); // Only complete recordings with end_time set

    if (start_time > 0) {
        safe_strcat(sql, " AND start_time >= ?", sizeof(sql));
    }

    if (end_time > 0) {
        safe_strcat(sql, " AND start_time <= ?", sizeof(sql));
    }

    if (stream_name) {
        safe_strcat(sql, " AND stream_name = ?", sizeof(sql));
    }

    safe_strcat(sql, " ORDER BY start_time DESC LIMIT ?;", sizeof(sql));

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    int param_index = 1;

    if (start_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)start_time);
    }

    if (end_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)end_time);
    }

    if (stream_name) {
        sqlite3_bind_text(stmt, param_index++, stream_name, -1, SQLITE_STATIC);
    }

    sqlite3_bind_int(stmt, param_index, max_count);

    // Execute query and fetch results
    int rc_step;
    while ((rc_step = sqlite3_step(stmt)) == SQLITE_ROW && count < max_count) {
        // Safely copy data to metadata structure
        {
            metadata[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

            const char *stream = (const char *)sqlite3_column_text(stmt, 1);
            if (stream) {
                safe_strcpy(metadata[count].stream_name, stream, sizeof(metadata[count].stream_name), 0);
            } else {
                metadata[count].stream_name[0] = '\0';
            }

            const char *path = (const char *)sqlite3_column_text(stmt, 2);
            if (path) {
                safe_strcpy(metadata[count].file_path, path, sizeof(metadata[count].file_path), 0);
            } else {
                metadata[count].file_path[0] = '\0';
            }

            metadata[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);

            if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
                metadata[count].end_time = (time_t)sqlite3_column_int64(stmt, 4);
            } else {
                metadata[count].end_time = 0;
            }

            metadata[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
            metadata[count].width = sqlite3_column_int(stmt, 6);
            metadata[count].height = sqlite3_column_int(stmt, 7);
            metadata[count].fps = sqlite3_column_int(stmt, 8);

            const char *codec = (const char *)sqlite3_column_text(stmt, 9);
            if (codec) {
                safe_strcpy(metadata[count].codec, codec, sizeof(metadata[count].codec), 0);
            } else {
                metadata[count].codec[0] = '\0';
            }

            metadata[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

            const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
            if (trigger_type) {
                safe_strcpy(metadata[count].trigger_type, trigger_type, sizeof(metadata[count].trigger_type), 0);
            } else {
                safe_strcpy(metadata[count].trigger_type, "scheduled", sizeof(metadata[count].trigger_type), 0);
            }

            metadata[count].protected = sqlite3_column_int(stmt, 12) != 0;

            if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
                metadata[count].retention_override_days = sqlite3_column_int(stmt, 13);
            } else {
                metadata[count].retention_override_days = -1;
            }

            metadata[count].retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
                ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
            metadata[count].disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
                ? (sqlite3_column_int(stmt, 15) != 0) : true;
            metadata[count].schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
                ? (sqlite3_column_int(stmt, 16) != 0) : -1;
            const char *camera_uuid = (const char *)sqlite3_column_text(stmt, 17);
            safe_strcpy(metadata[count].camera_uuid,
                        camera_uuid ? camera_uuid : "",
                        sizeof(metadata[count].camera_uuid), 0);

            const char *playback_issue = (const char *)sqlite3_column_text(stmt, 18);
            safe_strcpy(metadata[count].playback_issue, playback_issue ? playback_issue : "",
                        sizeof(metadata[count].playback_issue), 0);

            count++;
        }
    }

    if (rc_step != SQLITE_DONE && rc_step != SQLITE_ROW) {
        log_error("Error while fetching recordings: %s", sqlite3_errmsg(db));
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    log_info("Found %d recordings in database matching criteria", count);
    return count;
}

// Get total count of recordings matching filter criteria
/* Authorized read queries replace both historical name correlation and the
 * direct recording link with capture-aware correlation before binding values.
 * Tokens below are fixed SQL generated here, never request-supplied SQL. */
static int scope_recording_detection_sql(char *sql, size_t capacity) {
    const char *needles[] = {"d.stream_name = r.stream_name", "d.recording_id = r.id"};
    const char *replacements[] = {
        DB_CAPTURE_CAMERA_MATCH_SQL("d", "r"),
        "d.recording_id = r.id AND " DB_CAPTURE_CAMERA_MATCH_SQL("d", "r")
    };
    for (size_t i = 0; i < sizeof(needles)/sizeof(needles[0]); i++) {
        char *cursor = sql;
        size_t extra = strlen(replacements[i]) - strlen(needles[i]);
        while ((cursor = strstr(cursor, needles[i])) != NULL) {
            if (strlen(sql) + extra >= capacity) return -1;
            memmove(cursor + strlen(replacements[i]), cursor + strlen(needles[i]),
                    strlen(cursor + strlen(needles[i])) + 1);
            memcpy(cursor, replacements[i], strlen(replacements[i]));
            cursor += strlen(replacements[i]);
        }
    }
    return 0;
}

static int get_recording_count_scoped(time_t start_time, time_t end_time,
                       const char *stream_name, int has_detection,
                       const char *detection_label, int protected_filter,
                       const char * const *allowed_streams, int allowed_streams_count,
                       const char *tag_filter, const char *capture_method_filter,
                       bool include_in_progress, bool camera_scope) ;

int get_recording_count(time_t start_time, time_t end_time,
                       const char *stream_name, int has_detection,
                       const char *detection_label, int protected_filter,
                       const char * const *allowed_streams, int allowed_streams_count,
                       const char *tag_filter, const char *capture_method_filter,
                       bool include_in_progress) {
    return get_recording_count_scoped(start_time, end_time, stream_name, has_detection, detection_label, protected_filter, allowed_streams, allowed_streams_count, tag_filter, capture_method_filter, include_in_progress, false);
}

int get_recording_count_for_cameras(time_t start_time, time_t end_time,
                       const char *stream_name, int has_detection,
                       const char *detection_label, int protected_filter,
                       const char * const *allowed_streams, int allowed_streams_count,
                       const char *tag_filter, const char *capture_method_filter,
                       bool include_in_progress) {
    if (!allowed_streams || allowed_streams_count <= 0) return 0;
    if (allowed_streams_count > MAX_STREAMS) return -1;
    return get_recording_count_scoped(start_time, end_time, stream_name, has_detection, detection_label, protected_filter, allowed_streams, allowed_streams_count, tag_filter, capture_method_filter, include_in_progress, true);
}

static int get_recording_count_scoped(time_t start_time, time_t end_time,
                       const char *stream_name, int has_detection,
                       const char *detection_label, int protected_filter,
                       const char * const *allowed_streams, int allowed_streams_count,
                       const char *tag_filter, const char *capture_method_filter,
                       bool include_in_progress, bool camera_scope) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;
    char stream_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char detection_label_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char tag_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char capture_method_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    int stream_filter_count = parse_csv_filter_values(stream_name, stream_filters, MAX_MULTI_FILTER_VALUES);
    int detection_label_count = parse_csv_filter_values(detection_label, detection_label_filters, MAX_MULTI_FILTER_VALUES);
    int tag_filter_count = parse_csv_filter_values(tag_filter, tag_filters, MAX_MULTI_FILTER_VALUES);
    int capture_method_count = parse_csv_filter_values(capture_method_filter, capture_method_filters, MAX_MULTI_FILTER_VALUES);

    // Build query based on filters
    char sql[32768];

    // Use trigger_type and/or detections table to filter detection-based recordings
    if (include_in_progress) {
        safe_strcpy(sql,
                    "SELECT COUNT(*) FROM recordings r "
                    "LEFT JOIN streams s ON s.name = r.stream_name "
                    "WHERE " RECORDINGS_VISIBLE_PREDICATE,
                    sizeof(sql), 0);
    } else {
        safe_strcpy(sql,
                    "SELECT COUNT(*) FROM recordings r "
                    "WHERE r.is_complete = 1 AND r.end_time IS NOT NULL",
                    sizeof(sql), 0);
    }

    if (has_detection == 1) {
        // Filter by trigger_type = 'detection' OR existence of linked detections via recording_id (fast index lookup)
        // Falls back to timestamp range scan for legacy detections without recording_id
        safe_strcat(sql, " AND (r.trigger_type = 'detection'"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id)"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time)"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source = 'external_motion' AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time))",
                    sizeof(sql));
        log_debug("Adding detection filter (trigger_type OR recording_id OR timestamp range)");
    } else if (has_detection == -1) {
        // Filter to recordings with NO detections
        safe_strcat(sql, " AND (r.trigger_type != 'detection' OR r.trigger_type IS NULL)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source = 'external_motion' AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time)",
                    sizeof(sql));
        log_debug("Adding no-detection filter (no trigger_type AND no linked detections)");
    }

    if (detection_label_count > 0) {
        // Filter by specific detection label - prefer recording_id FK lookup, fall back to timestamp range
        safe_strcat(sql, " AND (EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id AND (",
                sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")) OR EXISTS (SELECT 1 FROM detections d"
                    " WHERE d.stream_name = r.stream_name AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time AND (",
                    sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")) OR EXISTS (SELECT 1 FROM detections d"
                    " WHERE d.stream_name = r.stream_name AND d.source = 'external_motion'"
                    " AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time AND (",
                    sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")))", sizeof(sql));
        log_debug("Adding %d detection_label filters", detection_label_count);
    }

    if (start_time > 0) {
        safe_strcat(sql, " AND r.start_time >= ?", sizeof(sql));
        log_debug("Adding start_time filter: %ld", (long)start_time);
    }

    if (end_time > 0) {
        safe_strcat(sql, " AND r.start_time <= ?", sizeof(sql));
        log_debug("Adding end_time filter: %ld", (long)end_time);
    }

    if (stream_filter_count > 0) {
        safe_strcat(sql, " AND r.stream_name IN (", sizeof(sql));
        for (int i = 0; i < stream_filter_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
    }
    if (allowed_streams && allowed_streams_count > 0) {
        // Server-resolved policy/collection scope intersects any explicit
        // stream predicate; one must never replace the other.
        safe_strcat(sql, camera_scope ? " AND " DB_CAPTURE_CAMERA_IDENTITY_SQL("r") " IN ("
                                    : " AND r.stream_name IN (", sizeof(sql));
        for (int i = 0; i < allowed_streams_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
        log_debug("Adding allowed_streams IN filter (%d streams)", allowed_streams_count);
    }

    if (protected_filter == 0) {
        safe_strcat(sql, " AND r.protected = 0", sizeof(sql));
        log_debug("Adding protected_filter=0 (unprotected only)");
    } else if (protected_filter == 1) {
        safe_strcat(sql, " AND r.protected = 1", sizeof(sql));
        log_debug("Adding protected_filter=1 (protected only)");
    }

    if (tag_filter_count > 0) {
        safe_strcat(sql, " AND EXISTS (SELECT 1 FROM recording_tags rt WHERE rt.recording_id = r.id AND rt.tag IN (",
                sizeof(sql));
        for (int i = 0; i < tag_filter_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, "))", sizeof(sql));
        log_debug("Adding %d tag filters", tag_filter_count);
    }

    if (capture_method_count > 0) {
        safe_strcat(sql,
                    " AND CASE WHEN COALESCE(r.trigger_type, 'scheduled') = 'scheduled'"
                    " AND r.schedule_restricted = 0 THEN 'continuous'"
                    " ELSE COALESCE(r.trigger_type, 'scheduled') END IN (",
                    sizeof(sql));
        for (int i = 0; i < capture_method_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
        log_debug("Adding %d capture_method filters", capture_method_count);
    }

    if (camera_scope && scope_recording_detection_sql(sql, sizeof(sql)) != 0) return -1;
    log_debug("SQL query for get_recording_count: %s", sql);

    /* The exact COUNT can take seconds on a large archive. Run it on a
     * private read-only WAL snapshot so it neither waits for nor blocks the
     * shared writer connection (retention DELETEs, segment INSERTs). */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    int param_index = 1;

    if (detection_label_count > 0) {
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
    }

    if (start_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)start_time);
    }

    if (end_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)end_time);
    }

    if (stream_filter_count > 0) {
        for (int i = 0; i < stream_filter_count; i++) {
            sqlite3_bind_text(stmt, param_index++, stream_filters[i], -1, SQLITE_TRANSIENT);
        }
    }
    if (allowed_streams && allowed_streams_count > 0) {
        for (int i = 0; i < allowed_streams_count; i++) {
            sqlite3_bind_text(stmt, param_index++, allowed_streams[i], -1, SQLITE_STATIC);
        }
    }

    for (int i = 0; i < tag_filter_count; i++) {
        sqlite3_bind_text(stmt, param_index++, tag_filters[i], -1, SQLITE_TRANSIENT);
    }

    for (int i = 0; i < capture_method_count; i++) {
        sqlite3_bind_text(stmt, param_index++, capture_method_filters[i], -1, SQLITE_TRANSIENT);
    }

    // Execute query and get count
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    } else {
        log_error("Error while getting recording count: %s", sqlite3_errmsg(db));
        count = -1;
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    log_debug("Total count of recordings matching criteria: %d", count);
    return count;
}

// Get paginated recording metadata from the database with sorting
static int get_recording_metadata_paginated_scoped(time_t start_time, time_t end_time,
                                   const char *stream_name, int has_detection,
                                   const char *detection_label,
                                   int protected_filter,
                                   const char *sort_field, const char *sort_order,
                                   recording_metadata_t *metadata,
                                   int limit, int offset,
                                    const char * const *allowed_streams, int allowed_streams_count,
                                    const char *tag_filter, const char *capture_method_filter,
                                    bool include_in_progress, bool camera_scope) ;

int get_recording_metadata_paginated(time_t start_time, time_t end_time,
                                   const char *stream_name, int has_detection,
                                   const char *detection_label,
                                   int protected_filter,
                                   const char *sort_field, const char *sort_order,
                                   recording_metadata_t *metadata,
                                   int limit, int offset,
                                    const char * const *allowed_streams, int allowed_streams_count,
                                    const char *tag_filter, const char *capture_method_filter,
                                    bool include_in_progress) {
    return get_recording_metadata_paginated_scoped(start_time, end_time, stream_name, has_detection, detection_label, protected_filter, sort_field, sort_order, metadata, limit, offset, allowed_streams, allowed_streams_count, tag_filter, capture_method_filter, include_in_progress, false);
}

int get_recording_metadata_paginated_for_cameras(time_t start_time, time_t end_time,
                                   const char *stream_name, int has_detection,
                                   const char *detection_label,
                                   int protected_filter,
                                   const char *sort_field, const char *sort_order,
                                   recording_metadata_t *metadata,
                                   int limit, int offset,
                                    const char * const *allowed_streams, int allowed_streams_count,
                                    const char *tag_filter, const char *capture_method_filter,
                                    bool include_in_progress) {
    if (!allowed_streams || allowed_streams_count <= 0) return 0;
    if (allowed_streams_count > MAX_STREAMS) return -1;
    return get_recording_metadata_paginated_scoped(start_time, end_time, stream_name, has_detection, detection_label, protected_filter, sort_field, sort_order, metadata, limit, offset, allowed_streams, allowed_streams_count, tag_filter, capture_method_filter, include_in_progress, true);
}

static int get_recording_metadata_paginated_scoped(time_t start_time, time_t end_time,
                                   const char *stream_name, int has_detection,
                                   const char *detection_label,
                                   int protected_filter,
                                   const char *sort_field, const char *sort_order,
                                   recording_metadata_t *metadata,
                                   int limit, int offset,
                                    const char * const *allowed_streams, int allowed_streams_count,
                                    const char *tag_filter, const char *capture_method_filter,
                                    bool include_in_progress, bool camera_scope) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;
    char stream_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char detection_label_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char tag_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    char capture_method_filters[MAX_MULTI_FILTER_VALUES][MAX_MULTI_FILTER_VALUE_LEN] = {{0}};
    int stream_filter_count = parse_csv_filter_values(stream_name, stream_filters, MAX_MULTI_FILTER_VALUES);
    int detection_label_count = parse_csv_filter_values(detection_label, detection_label_filters, MAX_MULTI_FILTER_VALUES);
    int tag_filter_count = parse_csv_filter_values(tag_filter, tag_filters, MAX_MULTI_FILTER_VALUES);
    int capture_method_count = parse_csv_filter_values(capture_method_filter, capture_method_filters, MAX_MULTI_FILTER_VALUES);

    if (!metadata || limit <= 0) {
        log_error("Invalid parameters for get_recording_metadata_paginated");
        return -1;
    }

    // Validate and sanitize sort field to prevent SQL injection
    char safe_sort_field[32] = "start_time"; // Default sort field
    if (sort_field) {
        if (strcmp(sort_field, "id") == 0 ||
            strcmp(sort_field, "stream_name") == 0 ||
            strcmp(sort_field, "start_time") == 0 ||
            strcmp(sort_field, "end_time") == 0 ||
            strcmp(sort_field, "size_bytes") == 0) {
            safe_strcpy(safe_sort_field, sort_field, sizeof(safe_sort_field), 0);
        } else {
            log_warn("Invalid sort field: %s, using default", sort_field);
        }
    }

    // Validate sort order
    char safe_sort_order[8] = "DESC"; // Default sort order
    if (sort_order) {
        if (strcasecmp(sort_order, "asc") == 0) {
            strcpy(safe_sort_order, "ASC");
        } else if (strcasecmp(sort_order, "desc") == 0) {
            strcpy(safe_sort_order, "DESC");
        } else {
            log_warn("Invalid sort order: %s, using default", sort_order);
        }
    }

    // Build query based on filters
    char sql[32768];

    // Use trigger_type and/or detections table to filter detection-based recordings.
    // Built with safe_strcpy (never snprintf): RECORDINGS_VISIBLE_PREDICATE
    // contains strftime('%s', ...) placeholders that snprintf would misread
    // as conversion specifiers.
    if (include_in_progress) {
        safe_strcpy(sql,
                "SELECT r.id, r.stream_name, r.file_path, r.start_time, r.end_time, "
                "r.size_bytes, r.width, r.height, r.fps, r.codec, r.is_complete, r.trigger_type, "
                "r.protected, r.retention_override_days, r.retention_tier, r.disk_pressure_eligible, "
                "r.schedule_restricted, r.camera_uuid, r.playback_issue "
                "FROM recordings r "
                "LEFT JOIN streams s ON s.name = r.stream_name "
                "WHERE " RECORDINGS_VISIBLE_PREDICATE,
                sizeof(sql), 0);
    } else {
        safe_strcpy(sql,
                "SELECT r.id, r.stream_name, r.file_path, r.start_time, r.end_time, "
                "r.size_bytes, r.width, r.height, r.fps, r.codec, r.is_complete, r.trigger_type, "
                "r.protected, r.retention_override_days, r.retention_tier, r.disk_pressure_eligible, "
                "r.schedule_restricted, r.camera_uuid, r.playback_issue "
                "FROM recordings r WHERE r.is_complete = 1 AND r.end_time IS NOT NULL",
                sizeof(sql), 0);
    }

    if (has_detection == 1) {
        // Filter by trigger_type = 'detection' OR existence of linked detections via recording_id (fast index lookup)
        // Falls back to timestamp range scan for legacy detections without recording_id
        safe_strcat(sql, " AND (r.trigger_type = 'detection'"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id)"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time)"
                    " OR EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source = 'external_motion' AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time))",
                    sizeof(sql));
        log_info("Adding detection filter (trigger_type OR recording_id OR timestamp range)");
    } else if (has_detection == -1) {
        // Filter to recordings with NO detections
        safe_strcat(sql, " AND (r.trigger_type != 'detection' OR r.trigger_type IS NULL)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time)"
                    " AND NOT EXISTS (SELECT 1 FROM detections d WHERE d.stream_name = r.stream_name"
                    " AND d.source = 'external_motion' AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time)",
                    sizeof(sql));
        log_info("Adding no-detection filter (no trigger_type AND no linked detections)");
    }

    if (detection_label_count > 0) {
        // Filter by specific detection label - prefer recording_id FK lookup, fall back to timestamp range
        safe_strcat(sql, " AND (EXISTS (SELECT 1 FROM detections d WHERE d.recording_id = r.id AND (",
                sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")) OR EXISTS (SELECT 1 FROM detections d"
                    " WHERE d.stream_name = r.stream_name AND d.source != 'external_motion'"
                    " AND d.timestamp >= r.start_time AND d.timestamp <= r.end_time AND (",
                    sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")) OR EXISTS (SELECT 1 FROM detections d"
                    " WHERE d.stream_name = r.stream_name AND d.source = 'external_motion'"
                    " AND d.timestamp <= r.end_time"
                    " AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= r.start_time AND (",
                    sizeof(sql));
        for (int i = 0; i < detection_label_count; i++) {
            if (i > 0) safe_strcat(sql, " OR ", sizeof(sql));
            safe_strcat(sql, "d.label LIKE ?", sizeof(sql));
        }
        safe_strcat(sql, ")))", sizeof(sql));
        log_info("Adding %d detection_label filters", detection_label_count);
    }

    if (start_time > 0) {
        safe_strcat(sql, " AND r.start_time >= ?", sizeof(sql));
        log_info("Adding start_time filter to paginated query: %ld", (long)start_time);
    }

    if (end_time > 0) {
        safe_strcat(sql, " AND r.start_time <= ?", sizeof(sql));
        log_info("Adding end_time filter to paginated query: %ld", (long)end_time);
    }

    if (stream_filter_count > 0) {
        safe_strcat(sql, " AND r.stream_name IN (", sizeof(sql));
        for (int i = 0; i < stream_filter_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
    }
    if (allowed_streams && allowed_streams_count > 0) {
        // Server-resolved policy/collection scope intersects any explicit
        // stream predicate; one must never replace the other.
        safe_strcat(sql, camera_scope ? " AND " DB_CAPTURE_CAMERA_IDENTITY_SQL("r") " IN ("
                                    : " AND r.stream_name IN (", sizeof(sql));
        for (int i = 0; i < allowed_streams_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
        log_debug("Adding allowed_streams IN filter (%d streams) to paginated query", allowed_streams_count);
    }

    if (protected_filter == 0) {
        safe_strcat(sql, " AND r.protected = 0", sizeof(sql));
        log_debug("Adding protected_filter=0 (unprotected only) to paginated query");
    } else if (protected_filter == 1) {
        safe_strcat(sql, " AND r.protected = 1", sizeof(sql));
        log_debug("Adding protected_filter=1 (protected only) to paginated query");
    }

    if (tag_filter_count > 0) {
        safe_strcat(sql, " AND EXISTS (SELECT 1 FROM recording_tags rt WHERE rt.recording_id = r.id AND rt.tag IN (",
                sizeof(sql));
        for (int i = 0; i < tag_filter_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, "))", sizeof(sql));
        log_debug("Adding %d tag filters to paginated query", tag_filter_count);
    }

    if (capture_method_count > 0) {
        safe_strcat(sql,
                    " AND CASE WHEN COALESCE(r.trigger_type, 'scheduled') = 'scheduled'"
                    " AND r.schedule_restricted = 0 THEN 'continuous'"
                    " ELSE COALESCE(r.trigger_type, 'scheduled') END IN (",
                    sizeof(sql));
        for (int i = 0; i < capture_method_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "?", sizeof(sql));
        }
        safe_strcat(sql, ")", sizeof(sql));
        log_debug("Adding %d capture_method filters to paginated query", capture_method_count);
    }

    // Add ORDER BY clause with sanitized field and order
    char order_clause[64];
    snprintf(order_clause, sizeof(order_clause), " ORDER BY r.%s %s", safe_sort_field, safe_sort_order);
    safe_strcat(sql, order_clause, sizeof(sql));

    // Add LIMIT and OFFSET for pagination
    char limit_clause[64];
    safe_strcpy(limit_clause, " LIMIT ? OFFSET ?", sizeof(limit_clause), 0);
    safe_strcat(sql, limit_clause, sizeof(sql));

    if (camera_scope && scope_recording_detection_sql(sql, sizeof(sql)) != 0) return -1;
    log_debug("SQL query for get_recording_metadata_paginated: %s", sql);

    /* Page reads use a private read-only WAL snapshot (see get_recording_count)
     * so the interactive list never queues behind the writer mutex. The
     * snapshot is held only for prepare/step/row-copy and closed before return. */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    // No longer tracking statements - each function is responsible for finalizing its own statements

    // Bind parameters
    int param_index = 1;

    if (detection_label_count > 0) {
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
        for (int i = 0; i < detection_label_count; i++) {
            char label_pattern[MAX_MULTI_FILTER_VALUE_LEN + 2];
            snprintf(label_pattern, sizeof(label_pattern), "%%%s%%", detection_label_filters[i]);
            sqlite3_bind_text(stmt, param_index++, label_pattern, -1, SQLITE_TRANSIENT);
        }
    }

    if (start_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)start_time);
    }

    if (end_time > 0) {
        sqlite3_bind_int64(stmt, param_index++, (sqlite3_int64)end_time);
    }

    if (stream_filter_count > 0) {
        for (int i = 0; i < stream_filter_count; i++) {
            sqlite3_bind_text(stmt, param_index++, stream_filters[i], -1, SQLITE_TRANSIENT);
        }
    }
    if (allowed_streams && allowed_streams_count > 0) {
        for (int i = 0; i < allowed_streams_count; i++) {
            sqlite3_bind_text(stmt, param_index++, allowed_streams[i], -1, SQLITE_STATIC);
        }
    }

    for (int i = 0; i < tag_filter_count; i++) {
        sqlite3_bind_text(stmt, param_index++, tag_filters[i], -1, SQLITE_TRANSIENT);
    }

    for (int i = 0; i < capture_method_count; i++) {
        sqlite3_bind_text(stmt, param_index++, capture_method_filters[i], -1, SQLITE_TRANSIENT);
    }

    // Bind LIMIT and OFFSET parameters
    sqlite3_bind_int(stmt, param_index++, limit);
    sqlite3_bind_int(stmt, param_index, offset);

    // Execute query and fetch results
    int rc_step;
    while ((rc_step = sqlite3_step(stmt)) == SQLITE_ROW && count < limit) {
        // Safely copy data to metadata structure
        {
            metadata[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

            const char *stream = (const char *)sqlite3_column_text(stmt, 1);
            if (stream) {
                safe_strcpy(metadata[count].stream_name, stream, sizeof(metadata[count].stream_name), 0);
            } else {
                metadata[count].stream_name[0] = '\0';
            }

            const char *path = (const char *)sqlite3_column_text(stmt, 2);
            if (path) {
                safe_strcpy(metadata[count].file_path, path, sizeof(metadata[count].file_path), 0);
            } else {
                metadata[count].file_path[0] = '\0';
            }

            metadata[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);

            if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
                metadata[count].end_time = (time_t)sqlite3_column_int64(stmt, 4);
            } else {
                metadata[count].end_time = 0;
            }

            metadata[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
            metadata[count].width = sqlite3_column_int(stmt, 6);
            metadata[count].height = sqlite3_column_int(stmt, 7);
            metadata[count].fps = sqlite3_column_int(stmt, 8);

            const char *codec = (const char *)sqlite3_column_text(stmt, 9);
            if (codec) {
                safe_strcpy(metadata[count].codec, codec, sizeof(metadata[count].codec), 0);
            } else {
                metadata[count].codec[0] = '\0';
            }

            metadata[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

            const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
            if (trigger_type) {
                safe_strcpy(metadata[count].trigger_type, trigger_type, sizeof(metadata[count].trigger_type), 0);
            } else {
                safe_strcpy(metadata[count].trigger_type, "scheduled", sizeof(metadata[count].trigger_type), 0);
            }

            metadata[count].protected = sqlite3_column_int(stmt, 12) != 0;

            if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
                metadata[count].retention_override_days = sqlite3_column_int(stmt, 13);
            } else {
                metadata[count].retention_override_days = -1;
            }

            metadata[count].retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
                ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
            metadata[count].disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
                ? (sqlite3_column_int(stmt, 15) != 0) : true;
            metadata[count].schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
                ? (sqlite3_column_int(stmt, 16) != 0) : -1;
            const char *camera_uuid = (const char *)sqlite3_column_text(stmt, 17);
            safe_strcpy(metadata[count].camera_uuid,
                        camera_uuid ? camera_uuid : "",
                        sizeof(metadata[count].camera_uuid), 0);

            const char *playback_issue = (const char *)sqlite3_column_text(stmt, 18);
            safe_strcpy(metadata[count].playback_issue, playback_issue ? playback_issue : "",
                        sizeof(metadata[count].playback_issue), 0);

            count++;
        }
    }

    if (rc_step != SQLITE_DONE && rc_step != SQLITE_ROW) {
        log_error("Error while fetching recordings: %s", sqlite3_errmsg(db));
        if (camera_scope) count = -1;
    }

    // Finalize the prepared statement
    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    log_debug("Found %d recordings in database matching criteria (page %d, limit %d)",
             count, (offset / limit) + 1, limit);
    return count;
}

// Delete recording metadata from the database
int delete_recording_metadata(uint64_t id) {
    int rc = storage_recording_delete(id, "recording deletion", NULL);
    if (rc == 0) bump_recordings_generation();
    return rc;
}

int delete_stale_incomplete_recording_metadata(uint64_t id) {
    int rc = storage_recording_delete_stale_incomplete(id);
    if (rc == 0) bump_recordings_generation();
    return rc;
}

// Delete old recording metadata from the database
int delete_old_recording_metadata(uint64_t max_age) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    uint64_t ids[256];
    int count = 0, deleted = 0;
    int64_t cutoff = (int64_t)time(NULL) - (int64_t)max_age;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    if (sqlite3_prepare_v2(db, "SELECT r.id FROM recordings r LEFT JOIN storage_recording_policies p ON p.recording_id=r.id "
        "WHERE " STORAGE_LEGACY_EXPIRY_PREDICATE " AND r.protected=0 "
        "AND r.deletion_pending=0 ORDER BY r.end_time LIMIT 256;", -1, &statement, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(statement, 1, cutoff);
        while (count < 256 && sqlite3_step(statement) == SQLITE_ROW)
            ids[count++] = (uint64_t)sqlite3_column_int64(statement, 0);
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    for (int i = 0; i < count; i++)
        if (storage_recording_expire_age(ids[i], cutoff) == 0) deleted++;
    if (deleted > 0) bump_recordings_generation();
    return deleted;
}

/**
 * Set protection status for a recording
 *
 * @param id Recording ID
 * @param protected Whether to protect the recording
 * @return 0 on success, non-zero on failure
 */
int set_recording_protected(uint64_t id, bool protected) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET protected = ? WHERE id = ? AND deletion_pending=0;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, protected ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)id);

    rc = sqlite3_step(stmt);
    int changed = sqlite3_changes(db);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (rc != SQLITE_DONE || changed != 1) {
        log_error("Failed to update recording protection: %s", sqlite3_errmsg(db));
        return -1;
    }

    bump_recordings_generation();
    log_info("Recording %llu protection set to %s", (unsigned long long)id, protected ? "true" : "false");
    return 0;
}

/**
 * Set custom retention override for a recording
 *
 * @param id Recording ID
 * @param days Custom retention days (-1 to remove override)
 * @return 0 on success, non-zero on failure
 */
int set_recording_retention_override(uint64_t id, int days) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET retention_override_days = ? WHERE id = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    if (days < 0) {
        sqlite3_bind_null(stmt, 1);
    } else {
        sqlite3_bind_int(stmt, 1, days);
    }
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)id);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (rc != SQLITE_DONE) {
        log_error("Failed to update recording retention override: %s", sqlite3_errmsg(db));
        return -1;
    }

    log_info("Recording %llu retention override set to %d days", (unsigned long long)id, days);
    return 0;
}

/**
 * Get count of protected recordings for a stream
 *
 * @param stream_name Stream name (NULL for all streams)
 * @return Count of protected recordings, or -1 on error
 */
int get_protected_recordings_count(const char *stream_name) {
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

    const char *sql;
    if (stream_name) {
        sql = "SELECT COUNT(*) FROM recordings WHERE protected = 1 AND stream_name = ?;";
    } else {
        sql = "SELECT COUNT(*) FROM recordings WHERE protected = 1;";
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    if (stream_name) {
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    }

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

static int protected_count_for_scope(
    const char *const *stream_names, int stream_count, bool camera_scope) ;
int get_protected_recordings_count_for_streams(
    const char *const *stream_names, int stream_count) { return protected_count_for_scope(stream_names, stream_count, false); }
int get_protected_recordings_count_for_cameras(const char *const *camera_uuids, int camera_count) {
    return protected_count_for_scope(camera_uuids, camera_count, true);
}
static int protected_count_for_scope(
    const char *const *stream_names, int stream_count, bool camera_scope) {
    if (!stream_names || stream_count <= 0) return 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    if (!db || !db_mutex) return -1;
    pthread_mutex_lock(db_mutex);
    int variable_limit = sqlite3_limit(db, SQLITE_LIMIT_VARIABLE_NUMBER, -1);
    int batch_limit = variable_limit > 0 ? variable_limit : 1;
    if (batch_limit > 256) batch_limit = 256;
    int total = 0;
    bool failed = false;
    for (int offset = 0; offset < stream_count; offset += batch_limit) {
        int batch_count = stream_count - offset;
        if (batch_count > batch_limit) batch_count = batch_limit;
        size_t sql_size = 512 + (size_t)batch_count * 3;
        char *sql = calloc(sql_size, 1);
        if (!sql) {
            failed = true;
            break;
        }
        safe_strcpy(sql,
                    camera_scope
                    ? "SELECT COUNT(*) FROM recordings r WHERE protected=1 AND " DB_CAPTURE_CAMERA_IDENTITY_SQL("r") " IN ("
                    : "SELECT COUNT(*) FROM recordings WHERE protected=1 AND stream_name IN (", sql_size, 0);
        for (int i = 0; i < batch_count; i++) {
            safe_strcat(sql, i == 0 ? "?" : ",?", sql_size);
        }
        safe_strcat(sql, ");", sql_size);
        sqlite3_stmt *stmt = NULL;
        int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        free(sql);
        if (rc == SQLITE_OK) {
            for (int i = 0; i < batch_count; i++) {
                sqlite3_bind_text(stmt, i + 1, stream_names[offset + i], -1,
                                  SQLITE_TRANSIENT);
            }
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                total += sqlite3_column_int(stmt, 0);
            } else {
                failed = true;
            }
        } else {
            failed = true;
        }
        if (stmt) sqlite3_finalize(stmt);
        if (failed) break;
    }
    pthread_mutex_unlock(db_mutex);
    return failed ? -1 : total;
}


/**
 * Get recordings eligible for deletion based on retention policy
 * Priority 1: Regular recordings past retention period
 * Priority 2: Detection recordings past detection retention period
 * Protected recordings are never returned
 *
 * @param stream_name Stream name to filter
 * @param retention_days Regular recordings retention in days
 * @param detection_retention_days Detection recordings retention in days
 * @param recordings Array to fill with recording metadata
 * @param max_count Maximum number of recordings to return
 * @return Number of recordings found, or -1 on error
 */
int get_recordings_for_retention(const char *stream_name,
                                 int retention_days,
                                 int detection_retention_days,
                                 recording_metadata_t *recordings,
                                 int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = NULL;

    if (!stream_name || !recordings || max_count <= 0) {
        log_error("Invalid parameters for get_recordings_for_retention");
        return -1;
    }

    // Calculate cutoff times
    time_t now = time(NULL);
    time_t regular_cutoff = (retention_days > 0) ? now - ((time_t)retention_days * 86400) : 0;
    time_t detection_cutoff = (detection_retention_days > 0) ? now - ((time_t)detection_retention_days * 86400) : 0;

    // Candidate selection runs on a read-only connection: WAL readers never
    // block the writer, and maintenance must not queue behind (or starve)
    // the global writer mutex that every API handler shares.
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Failed to open a read-only connection for %s", "get_recordings_for_retention");
        return -1;
    }

    // Query for recordings past retention, ordered by priority (regular first, then detection)
    // and by start_time (oldest first)
    // Protected recordings are excluded
    // Also exclude recordings with retention_override_days that haven't expired yet
    const char *sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, protected, retention_override_days "
        "FROM recordings "
        "WHERE stream_name = ? "
        "AND protected = 0 AND deletion_pending=0 "
        "AND is_complete = 1 "
        "AND NOT EXISTS(SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id "
        "AND p.minimum_retention_days>0 AND start_time>=strftime('%s','now')-p.minimum_retention_days*86400) "
        "AND ("
        "  (trigger_type != 'detection' AND ? > 0 AND start_time < ?) "
        "  OR "
        "  (trigger_type = 'detection' AND ? > 0 AND start_time < ?)"
        ") "
        "AND ("
        "  retention_override_days IS NULL OR retention_override_days<0 "
        "  OR (retention_override_days>0 AND start_time < (strftime('%s', 'now') - retention_override_days * 86400))"
        ") "
        "ORDER BY "
        "  CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC, "
        "  start_time ASC "
        "LIMIT ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, retention_days);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)regular_cutoff);
    sqlite3_bind_int(stmt, 4, detection_retention_days);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)detection_cutoff);
    sqlite3_bind_int(stmt, 6, max_count);

    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        recordings[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *stream = (const char *)sqlite3_column_text(stmt, 1);
        if (stream) {
            safe_strcpy(recordings[count].stream_name, stream, sizeof(recordings[count].stream_name), 0);
        } else {
            recordings[count].stream_name[0] = '\0';
        }

        const char *path = (const char *)sqlite3_column_text(stmt, 2);
        if (path) {
            safe_strcpy(recordings[count].file_path, path, sizeof(recordings[count].file_path), 0);
        } else {
            recordings[count].file_path[0] = '\0';
        }

        recordings[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);

        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            recordings[count].end_time = (time_t)sqlite3_column_int64(stmt, 4);
        } else {
            recordings[count].end_time = 0;
        }

        recordings[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[count].width = sqlite3_column_int(stmt, 6);
        recordings[count].height = sqlite3_column_int(stmt, 7);
        recordings[count].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(recordings[count].codec, codec, sizeof(recordings[count].codec), 0);
        } else {
            recordings[count].codec[0] = '\0';
        }

        recordings[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
        if (trigger_type) {
            safe_strcpy(recordings[count].trigger_type, trigger_type, sizeof(recordings[count].trigger_type), 0);
        } else {
            safe_strcpy(recordings[count].trigger_type, "scheduled", sizeof(recordings[count].trigger_type), 0);
        }

        recordings[count].protected = sqlite3_column_int(stmt, 12) != 0;

        if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
            recordings[count].retention_override_days = sqlite3_column_int(stmt, 13);
        } else {
            recordings[count].retention_override_days = -1;
        }

        count++;
    }

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    return count;
}

/**
 * Get recordings for quota enforcement.
 *
 * Returns lower-priority recordings first so quota cleanup preserves more
 * important clips: lower retention tier first, then no manual override,
 * then non-detection, then oldest first.
 *
 * @param stream_name Stream name
 * @param recordings Array to fill with recording metadata
 * @param max_count Maximum number of recordings to return
 * @return Number of recordings found, or -1 on error
 */
int get_recordings_for_quota_enforcement(const char *stream_name,
                                         recording_metadata_t *recordings,
                                         int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = NULL;

    if (!stream_name || !recordings || max_count <= 0) {
        log_error("Invalid parameters for get_recordings_for_quota_enforcement");
        return -1;
    }

    // Candidate selection runs on a read-only connection: WAL readers never
    // block the writer, and maintenance must not queue behind (or starve)
    // the global writer mutex that every API handler shares.
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Failed to open a read-only connection for %s", "get_recordings_for_quota_enforcement");
        return -1;
    }

    // Get lower-priority unprotected recordings first.
    const char *sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, protected, retention_override_days "
        "FROM recordings "
        "WHERE stream_name = ? "
        "AND protected = 0 AND deletion_pending=0 "
        "AND is_complete = 1 "
        "AND NOT EXISTS(SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id "
        "AND p.minimum_retention_days>0 AND start_time>=strftime('%s','now')-p.minimum_retention_days*86400) "
        "ORDER BY retention_tier DESC, "
        "CASE WHEN retention_override_days IS NULL OR retention_override_days < 0 THEN 0 ELSE 1 END ASC, "
        "CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC, "
        "start_time ASC "
        "LIMIT ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int(stmt, 2, max_count);

    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        recordings[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *stream = (const char *)sqlite3_column_text(stmt, 1);
        if (stream) {
            safe_strcpy(recordings[count].stream_name, stream, sizeof(recordings[count].stream_name), 0);
        } else {
            recordings[count].stream_name[0] = '\0';
        }

        const char *path = (const char *)sqlite3_column_text(stmt, 2);
        if (path) {
            safe_strcpy(recordings[count].file_path, path, sizeof(recordings[count].file_path), 0);
        } else {
            recordings[count].file_path[0] = '\0';
        }

        recordings[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);

        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            recordings[count].end_time = (time_t)sqlite3_column_int64(stmt, 4);
        } else {
            recordings[count].end_time = 0;
        }

        recordings[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[count].width = sqlite3_column_int(stmt, 6);
        recordings[count].height = sqlite3_column_int(stmt, 7);
        recordings[count].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(recordings[count].codec, codec, sizeof(recordings[count].codec), 0);
        } else {
            recordings[count].codec[0] = '\0';
        }

        recordings[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
        if (trigger_type) {
            safe_strcpy(recordings[count].trigger_type, trigger_type, sizeof(recordings[count].trigger_type), 0);
        } else {
            safe_strcpy(recordings[count].trigger_type, "scheduled", sizeof(recordings[count].trigger_type), 0);
        }

        recordings[count].protected = sqlite3_column_int(stmt, 12) != 0;

        if (sqlite3_column_type(stmt, 13) != SQLITE_NULL) {
            recordings[count].retention_override_days = sqlite3_column_int(stmt, 13);
        } else {
            recordings[count].retention_override_days = -1;
        }

        count++;
    }

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    return count;
}

/**
 * Get orphaned recording entries (DB entries without files on disk)
 * Protected recordings are excluded (never considered orphaned).
 *
 * Uses a two-phase approach to avoid holding db_mutex during filesystem I/O:
 *   Phase 1: Under lock — get total count + fetch a limited batch of candidates
 *   Phase 2: Without lock — check access() on each candidate path
 *
 * @param recordings Array to fill with recording metadata
 * @param max_count Maximum number of recordings to return
 * @param total_checked If non-NULL, receives the number of candidates whose
 *                      paths were checked. The caller uses this for the orphan
 *                      safety ratio.
 * @return Number of orphaned recordings found, or -1 on error
 */
int get_orphaned_db_entries(recording_metadata_t *recordings, int max_count,
                            int *total_checked) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!recordings || max_count <= 0) {
        log_error("Invalid parameters for get_orphaned_db_entries");
        return -1;
    }

    // Only the default recording target (and legacy unattributed rows) belongs
    // to this cleanup. Archive targets can disappear temporarily; access() on
    // their paths cannot establish that an archived recording was deleted.
    // Phase 1a: Get total count of eligible recordings (fast, index-only)
    int total_count = 0;
    pthread_mutex_lock(db_mutex);

    const char *count_sql =
        "SELECT COUNT(*) FROM recordings "
        "WHERE is_complete = 1 AND protected = 0 "
        "AND deletion_pending=0 AND NOT EXISTS(SELECT 1 FROM storage_targets t WHERE "
        "t.uuid=recordings.storage_target_uuid AND t.target_type='s3') "
        "AND (storage_target_uuid IS NULL OR EXISTS(SELECT 1 FROM storage_targets t "
        "WHERE t.uuid=recordings.storage_target_uuid AND t.is_default=1)) "
        "AND NOT EXISTS(SELECT 1 FROM storage_recording_copies c WHERE c.recording_id=recordings.id) "
        "AND NOT EXISTS(SELECT 1 FROM storage_migration_jobs j WHERE j.recording_id=recordings.id "
        "AND j.state<>'completed') "";";

    rc = sqlite3_prepare_v2(db, count_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare orphan count query: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total_count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);

    if (total_count == 0) {
        if (total_checked) *total_checked = 0;
        pthread_mutex_unlock(db_mutex);
        return 0;
    }

    // Phase 1b: Fetch a limited batch of candidates (oldest first)
    // We fetch up to max_count candidates and will check them for orphans.
    const char *sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type "
        "FROM recordings "
        "WHERE is_complete = 1 "
        "AND protected = 0 "
        "AND deletion_pending=0 AND NOT EXISTS(SELECT 1 FROM storage_targets t WHERE "
        "t.uuid=recordings.storage_target_uuid AND t.target_type='s3') "
        "AND (storage_target_uuid IS NULL OR EXISTS(SELECT 1 FROM storage_targets t "
        "WHERE t.uuid=recordings.storage_target_uuid AND t.is_default=1)) "
        "AND NOT EXISTS(SELECT 1 FROM storage_recording_copies c WHERE c.recording_id=recordings.id) "
        "AND NOT EXISTS(SELECT 1 FROM storage_migration_jobs j WHERE j.recording_id=recordings.id "
        "AND j.state<>'completed') "
        "ORDER BY start_time ASC "
        "LIMIT ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare orphan candidate query: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, max_count);

    // Read all candidates into the output buffer (reuse it as scratch space)
    int candidates = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW && candidates < max_count) {
        recordings[candidates].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *stream = (const char *)sqlite3_column_text(stmt, 1);
        if (stream) {
            safe_strcpy(recordings[candidates].stream_name, stream, sizeof(recordings[candidates].stream_name), 0);
        } else {
            recordings[candidates].stream_name[0] = '\0';
        }

        const char *path = (const char *)sqlite3_column_text(stmt, 2);
        if (path) {
            safe_strcpy(recordings[candidates].file_path, path, sizeof(recordings[candidates].file_path), 0);
        } else {
            recordings[candidates].file_path[0] = '\0';
        }

        recordings[candidates].start_time = (time_t)sqlite3_column_int64(stmt, 3);

        if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
            recordings[candidates].end_time = (time_t)sqlite3_column_int64(stmt, 4);
        } else {
            recordings[candidates].end_time = 0;
        }

        recordings[candidates].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[candidates].width = sqlite3_column_int(stmt, 6);
        recordings[candidates].height = sqlite3_column_int(stmt, 7);
        recordings[candidates].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(recordings[candidates].codec, codec, sizeof(recordings[candidates].codec), 0);
        } else {
            recordings[candidates].codec[0] = '\0';
        }

        recordings[candidates].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *trigger_type = (const char *)sqlite3_column_text(stmt, 11);
        if (trigger_type) {
            safe_strcpy(recordings[candidates].trigger_type, trigger_type, sizeof(recordings[candidates].trigger_type), 0);
        } else {
            safe_strcpy(recordings[candidates].trigger_type, "scheduled", sizeof(recordings[candidates].trigger_type), 0);
        }

        candidates++;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    if (total_checked) *total_checked = candidates;
    // --- db_mutex released: filesystem I/O below does not block DB writers ---

    // Phase 2: Check which candidates are orphaned (file missing on disk)
    // Compact orphaned entries to the front of the recordings array.
    for (int i = 0; i < candidates; i++) {
        if (recordings[i].file_path[0] != '\0' &&
            access(recordings[i].file_path, F_OK) != 0) {
            // File doesn't exist — orphaned entry
            if (count != i) {
                recordings[count] = recordings[i];
            }
            count++;
        }
    }

    log_info("Orphan check: %d candidates checked, %d orphaned (total recordings: %d)",
             candidates, count, total_count);
    return count;
}

/**
 * Get recordings eligible for deletion based on tiered retention policy.
 * Returns recordings ordered by tier (ephemeral first) then by age (oldest first).
 */
int get_recordings_for_tiered_retention(const char *stream_name,
                                        int base_retention_days,
                                        const double *tier_multipliers,
                                        recording_metadata_t *recordings,
                                        int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = NULL;

    if (!tier_multipliers || !recordings || max_count <= 0) {
        log_error("Invalid parameters for get_recordings_for_tiered_retention");
        return -1;
    }

    time_t now = time(NULL);

    // Calculate cutoff times for each tier
    time_t cutoff_critical = now - (time_t)(base_retention_days * tier_multipliers[RETENTION_TIER_CRITICAL] * 86400);
    time_t cutoff_important = now - (time_t)(base_retention_days * tier_multipliers[RETENTION_TIER_IMPORTANT] * 86400);
    time_t cutoff_standard = now - (time_t)(base_retention_days * tier_multipliers[RETENTION_TIER_STANDARD] * 86400);
    time_t cutoff_ephemeral = now - (time_t)(base_retention_days * tier_multipliers[RETENTION_TIER_EPHEMERAL] * 86400);

    // Candidate selection runs on a read-only connection: WAL readers never
    // block the writer, and maintenance must not queue behind (or starve)
    // the global writer mutex that every API handler shares.
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Failed to open a read-only connection for %s", "get_recordings_for_tiered_retention");
        return -1;
    }

    // Select recordings past their tier-specific retention cutoff
    // Order by tier descending (ephemeral=3 first) then oldest first
    const char *sql;
    if (stream_name) {
        sql = "SELECT id, stream_name, file_path, start_time, end_time, "
              "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
              "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
              "schedule_restricted "
              "FROM recordings "
              "WHERE stream_name = ? "
              "AND protected = 0 AND deletion_pending=0 "
              "AND is_complete = 1 "
              "AND NOT EXISTS (SELECT 1 FROM storage_migration_jobs j WHERE "
              "j.recording_id=recordings.id AND j.state NOT IN ('completed','failed','cancelled')) "
              "AND (("
              "  (retention_tier = 0 AND start_time < ?) OR "
              "  (retention_tier = 1 AND start_time < ?) OR "
              "  (retention_tier = 2 AND start_time < ?) OR "
              "  (retention_tier = 3 AND start_time < ?)"
              ") OR EXISTS (SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND p.enabled=1 "
              "AND p.uuid=substr(COALESCE(placement_reason,''),instr(COALESCE(placement_reason,''),':')+1) "
              "AND p.maximum_retention_days>0 AND start_time < "
              "strftime('%s','now')-p.maximum_retention_days*86400)) "
              "AND (retention_override_days IS NULL OR retention_override_days<0 "
              "  OR (retention_override_days>0 AND start_time < (strftime('%s', 'now') - retention_override_days * 86400))) "
              "AND NOT EXISTS (SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND p.enabled=1 "
              "AND p.uuid=substr(COALESCE(placement_reason,''),instr(COALESCE(placement_reason,''),':')+1) "
              "AND p.minimum_retention_days>0 AND start_time >= "
              "strftime('%s','now')-p.minimum_retention_days*86400) "
              "ORDER BY retention_tier DESC, start_time ASC "
              "LIMIT ?;";
    } else {
        sql = "SELECT id, stream_name, file_path, start_time, end_time, "
              "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
              "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
              "schedule_restricted "
              "FROM recordings "
              "WHERE protected = 0 AND deletion_pending=0 "
              "AND is_complete = 1 "
              "AND NOT EXISTS (SELECT 1 FROM storage_migration_jobs j WHERE "
              "j.recording_id=recordings.id AND j.state NOT IN ('completed','failed','cancelled')) "
              "AND (("
              "  (retention_tier = 0 AND start_time < ?) OR "
              "  (retention_tier = 1 AND start_time < ?) OR "
              "  (retention_tier = 2 AND start_time < ?) OR "
              "  (retention_tier = 3 AND start_time < ?)"
              ") OR EXISTS (SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND p.enabled=1 "
              "AND p.uuid=substr(COALESCE(placement_reason,''),instr(COALESCE(placement_reason,''),':')+1) "
              "AND p.maximum_retention_days>0 AND start_time < "
              "strftime('%s','now')-p.maximum_retention_days*86400)) "
              "AND (retention_override_days IS NULL OR retention_override_days<0 "
              "  OR (retention_override_days>0 AND start_time < (strftime('%s', 'now') - retention_override_days * 86400))) "
              "AND NOT EXISTS (SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND p.enabled=1 "
              "AND p.uuid=substr(COALESCE(placement_reason,''),instr(COALESCE(placement_reason,''),':')+1) "
              "AND p.minimum_retention_days>0 AND start_time >= "
              "strftime('%s','now')-p.minimum_retention_days*86400) "
              "ORDER BY retention_tier DESC, start_time ASC "
              "LIMIT ?;";
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare tiered retention query: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    int param = 1;
    if (stream_name) {
        sqlite3_bind_text(stmt, param++, stream_name, -1, SQLITE_STATIC);
    }
    sqlite3_bind_int64(stmt, param++, (sqlite3_int64)cutoff_critical);
    sqlite3_bind_int64(stmt, param++, (sqlite3_int64)cutoff_important);
    sqlite3_bind_int64(stmt, param++, (sqlite3_int64)cutoff_standard);
    sqlite3_bind_int64(stmt, param++, (sqlite3_int64)cutoff_ephemeral);
    sqlite3_bind_int(stmt, param++, max_count);

    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        recordings[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *sname = (const char *)sqlite3_column_text(stmt, 1);
        if (sname) {
            safe_strcpy(recordings[count].stream_name, sname, sizeof(recordings[count].stream_name), 0);
        }

        const char *fpath = (const char *)sqlite3_column_text(stmt, 2);
        if (fpath) {
            safe_strcpy(recordings[count].file_path, fpath, sizeof(recordings[count].file_path), 0);
        }

        recordings[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);
        recordings[count].end_time = (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
            ? (time_t)sqlite3_column_int64(stmt, 4) : 0;
        recordings[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[count].width = sqlite3_column_int(stmt, 6);
        recordings[count].height = sqlite3_column_int(stmt, 7);
        recordings[count].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(recordings[count].codec, codec, sizeof(recordings[count].codec), 0);
        }

        recordings[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *ttype = (const char *)sqlite3_column_text(stmt, 11);
        if (ttype) {
            safe_strcpy(recordings[count].trigger_type, ttype, sizeof(recordings[count].trigger_type), 0);
        } else {
            safe_strcpy(recordings[count].trigger_type, "scheduled", sizeof(recordings[count].trigger_type), 0);
        }

        recordings[count].protected = sqlite3_column_int(stmt, 12) != 0;
        recordings[count].retention_override_days = (sqlite3_column_type(stmt, 13) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 13) : -1;
        recordings[count].retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
        recordings[count].disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 15) != 0) : true;
        recordings[count].schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 16) != 0) : -1;

        count++;
    }

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    log_info("Found %d recordings eligible for tiered retention cleanup", count);
    return count;
}


/**
 * Get recordings eligible for disk pressure cleanup.
 * Returns disk_pressure_eligible recordings ordered by deletion priority:
 * lower retention tier first, then no manual override, then non-detection,
 * then oldest first; protected recordings are excluded.
 */
static int get_pressure_cleanup_recordings(
    const char *storage_target_uuid, bool include_unattributed,
    recording_metadata_t *recordings, int max_count) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = NULL;

    if (!recordings || max_count <= 0 ||
        (storage_target_uuid && storage_target_uuid[0] == '\0')) {
        log_error("Invalid parameters for get_recordings_for_pressure_cleanup");
        return -1;
    }

    // Candidate selection runs on a read-only connection: WAL readers never
    // block the writer, and maintenance must not queue behind (or starve)
    // the global writer mutex that every API handler shares.
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Failed to open a read-only connection for %s", "get_pressure_cleanup_recordings");
        return -1;
    }

#define POLICY_PRESSURE_GUARD \
        "AND deletion_pending=0 " \
        "AND NOT EXISTS (SELECT 1 FROM storage_migration_jobs j WHERE " \
        "j.recording_id=recordings.id AND " \
        "j.state NOT IN ('completed','failed','cancelled')) " \
        "AND NOT EXISTS (SELECT 1 FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND p.enabled=1 " \
        "AND p.uuid=substr(COALESCE(placement_reason,'')," \
        "instr(COALESCE(placement_reason,''),':')+1) AND (" \
        "(p.migration_target_uuid IS NOT NULL AND (p.archive_after_seconds>=0 OR " \
        "p.archive_protected=1 OR p.archive_on_pressure=1 OR p.migration_after_days>0)) OR " \
        "p.required_copy_count>1 OR (p.minimum_retention_days>0 AND " \
        "start_time>=strftime('%s','now')-p.minimum_retention_days*86400))) "
#define POLICY_PRESSURE_ORDER \
        "COALESCE((SELECT p.pressure_priority FROM storage_recording_policies p WHERE p.recording_id=recordings.id AND " \
        "p.uuid=substr(COALESCE(placement_reason,'')," \
        "instr(COALESCE(placement_reason,''),':')+1)),100) ASC, "

    const char *global_sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
        "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
        "schedule_restricted, COALESCE(storage_target_uuid,''), "
        "COALESCE(object_key,''), COALESCE(placement_reason,''), "
        "COALESCE(storage_policy_version,0) "
        "FROM recordings "
        "WHERE protected = 0 AND deletion_pending=0 "
        "AND disk_pressure_eligible = 1 "
        "AND is_complete = 1 "
        POLICY_PRESSURE_GUARD
        "ORDER BY " POLICY_PRESSURE_ORDER
        "retention_tier DESC, "
        "CASE WHEN retention_override_days IS NULL OR retention_override_days < 0 THEN 0 ELSE 1 END ASC, "
        "CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC, "
        "start_time ASC "
        "LIMIT ?;";
    const char *target_sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
        "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
        "schedule_restricted, COALESCE(storage_target_uuid,''), "
        "COALESCE(object_key,''), COALESCE(placement_reason,''), "
        "COALESCE(storage_policy_version,0) "
        "FROM recordings "
        "WHERE protected = 0 AND deletion_pending=0 "
        "AND disk_pressure_eligible = 1 "
        "AND is_complete = 1 "
        "AND storage_target_uuid = ? "
        POLICY_PRESSURE_GUARD
        "ORDER BY " POLICY_PRESSURE_ORDER
        "retention_tier DESC, "
        "CASE WHEN retention_override_days IS NULL OR retention_override_days < 0 THEN 0 ELSE 1 END ASC, "
        "CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC, "
        "start_time ASC "
        "LIMIT ?;";
    /*
     * Same as target_sql but also returns rows written before storage target
     * attribution existed, or whose path the bootstrap could not classify.
     * Only the default target may ask for these: they carry no evidence of
     * which target holds them, so no other target may claim them.
     */
    const char *default_target_sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
        "protected, retention_override_days, retention_tier, disk_pressure_eligible, "
        "schedule_restricted, COALESCE(storage_target_uuid,''), "
        "COALESCE(object_key,''), COALESCE(placement_reason,''), "
        "COALESCE(storage_policy_version,0) "
        "FROM recordings "
        "WHERE protected = 0 AND deletion_pending=0 "
        "AND disk_pressure_eligible = 1 "
        "AND is_complete = 1 "
        "AND (storage_target_uuid = ? OR storage_target_uuid IS NULL) "
        POLICY_PRESSURE_GUARD
        "ORDER BY " POLICY_PRESSURE_ORDER
        "retention_tier DESC, "
        "CASE WHEN retention_override_days IS NULL OR retention_override_days < 0 THEN 0 ELSE 1 END ASC, "
        "CASE WHEN trigger_type = 'detection' THEN 1 ELSE 0 END ASC, "
        "start_time ASC "
        "LIMIT ?;";

    const char *selected_sql = global_sql;
#undef POLICY_PRESSURE_ORDER
#undef POLICY_PRESSURE_GUARD
    if (storage_target_uuid) {
        selected_sql = include_unattributed ? default_target_sql : target_sql;
    }
    rc = sqlite3_prepare_v2(db, selected_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare pressure cleanup query: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    int limit_parameter = 1;
    if (storage_target_uuid) {
        sqlite3_bind_text(stmt, 1, storage_target_uuid, -1,
                          SQLITE_TRANSIENT);
        limit_parameter = 2;
    }
    sqlite3_bind_int(stmt, limit_parameter, max_count);

    while (sqlite3_step(stmt) == SQLITE_ROW && count < max_count) {
        recordings[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *sname = (const char *)sqlite3_column_text(stmt, 1);
        if (sname) {
            safe_strcpy(recordings[count].stream_name, sname, sizeof(recordings[count].stream_name), 0);
        }

        const char *fpath = (const char *)sqlite3_column_text(stmt, 2);
        if (fpath) {
            safe_strcpy(recordings[count].file_path, fpath, sizeof(recordings[count].file_path), 0);
        }

        recordings[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);
        recordings[count].end_time = (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
            ? (time_t)sqlite3_column_int64(stmt, 4) : 0;
        recordings[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[count].width = sqlite3_column_int(stmt, 6);
        recordings[count].height = sqlite3_column_int(stmt, 7);
        recordings[count].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) {
            safe_strcpy(recordings[count].codec, codec, sizeof(recordings[count].codec), 0);
        }

        recordings[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *ttype = (const char *)sqlite3_column_text(stmt, 11);
        if (ttype) {
            safe_strcpy(recordings[count].trigger_type, ttype, sizeof(recordings[count].trigger_type), 0);
        } else {
            safe_strcpy(recordings[count].trigger_type, "scheduled", sizeof(recordings[count].trigger_type), 0);
        }

        recordings[count].protected = sqlite3_column_int(stmt, 12) != 0;
        recordings[count].retention_override_days = (sqlite3_column_type(stmt, 13) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 13) : -1;
        recordings[count].retention_tier = (sqlite3_column_type(stmt, 14) != SQLITE_NULL)
            ? sqlite3_column_int(stmt, 14) : RETENTION_TIER_STANDARD;
        recordings[count].disk_pressure_eligible = (sqlite3_column_type(stmt, 15) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 15) != 0) : true;
        recordings[count].schedule_restricted = (sqlite3_column_type(stmt, 16) != SQLITE_NULL)
            ? (sqlite3_column_int(stmt, 16) != 0) : -1;

        const char *target_uuid = (const char *)sqlite3_column_text(stmt, 17);
        const char *object_key = (const char *)sqlite3_column_text(stmt, 18);
        const char *placement_reason =
            (const char *)sqlite3_column_text(stmt, 19);
        safe_strcpy(recordings[count].storage_target_uuid,
                    target_uuid ? target_uuid : "",
                    sizeof(recordings[count].storage_target_uuid), 0);
        safe_strcpy(recordings[count].object_key,
                    object_key ? object_key : "",
                    sizeof(recordings[count].object_key), 0);
        safe_strcpy(recordings[count].placement_reason,
                    placement_reason ? placement_reason : "",
                    sizeof(recordings[count].placement_reason), 0);
        recordings[count].storage_policy_version =
            sqlite3_column_int64(stmt, 20);

        count++;
    }

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    log_info("Found %d recordings eligible for disk pressure cleanup", count);
    return count;
}

int get_recordings_for_pressure_cleanup(recording_metadata_t *recordings,
                                        int max_count) {
    return get_pressure_cleanup_recordings(NULL, false, recordings, max_count);
}

int get_recordings_for_pressure_cleanup_target(
    const char *storage_target_uuid, recording_metadata_t *recordings,
    int max_count) {
    return get_pressure_cleanup_recordings(storage_target_uuid, false,
                                           recordings, max_count);
}

int get_recordings_for_pressure_cleanup_default_target(
    const char *storage_target_uuid, recording_metadata_t *recordings,
    int max_count) {
    return get_pressure_cleanup_recordings(storage_target_uuid, true,
                                           recordings, max_count);
}

/**
 * Page through interrupted recordings and previously flagged playback issues
 * that started before cutoff. The caller checks the on-disk file to finalize
 * stopped writers, refresh playback status, or prune missing/empty files.
 *
 * Paging is keyed on id, so a row the caller has to retain is never returned
 * again and cannot stop the scan from reaching newer rows.
 */
static int capture_recording_boundary_locked(sqlite3 *db, uint64_t *maximum_id) {
    *maximum_id = 0;
    sqlite3_stmt *statement = NULL;
    int rc = sqlite3_prepare_v2(db,
        "SELECT COALESCE(MAX(id), 0) FROM recordings;", -1, &statement, NULL);
    if (rc == SQLITE_OK) rc = sqlite3_step(statement);
    if (rc == SQLITE_ROW) {
        sqlite3_int64 value = sqlite3_column_int64(statement, 0);
        if (value >= 0) *maximum_id = (uint64_t)value;
        else rc = SQLITE_ERROR;
    }
    sqlite3_finalize(statement);
    return rc == SQLITE_ROW ? 0 : -1;
}

int db_recordings_capture_startup_boundary(uint64_t *maximum_id) {
    if (!maximum_id) return -1;
    *maximum_id = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    pthread_mutex_lock(mutex);
    int result = capture_recording_boundary_locked(db, maximum_id);
    pthread_mutex_unlock(mutex);
    return result;
}

static int incomplete_recordings_page(recording_metadata_t *recordings,
    int max_count, time_t cutoff, bool use_age, uint64_t after_id,
    uint64_t *maximum_id, bool capture_boundary) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db || !db_mutex) {
        log_error("Database not initialized");
        return -1;
    }
    if (!recordings || max_count <= 0 || !maximum_id ||
        after_id > INT64_MAX || (!capture_boundary && *maximum_id > INT64_MAX)) {
        log_error("Invalid parameters for get_stale_incomplete_recordings_page");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    if (capture_boundary && after_id == 0) {
        if (capture_recording_boundary_locked(db, maximum_id) != 0) {
            log_error("Failed to bound stale-incomplete scan: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
    }

    const char *sql =
        "SELECT id, stream_name, file_path, start_time, end_time, "
        "size_bytes, width, height, fps, codec, is_complete, trigger_type, "
        "storage_target_uuid, object_key "
        "FROM recordings "
        "WHERE (is_complete = 0 OR playback_issue != '') AND deletion_pending = 0 "
        "AND (?1 = 0 OR start_time < ?2) AND id > ?3 AND id <= ?4 "
        "ORDER BY id ASC "
        "LIMIT ?5;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare stale-incomplete query: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, use_age ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)cutoff);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)after_id);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)*maximum_id);
    sqlite3_bind_int(stmt, 5, max_count);

    while (count < max_count && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        recordings[count].id = (uint64_t)sqlite3_column_int64(stmt, 0);

        const char *sname = (const char *)sqlite3_column_text(stmt, 1);
        if (sname) safe_strcpy(recordings[count].stream_name, sname, sizeof(recordings[count].stream_name), 0);
        else recordings[count].stream_name[0] = '\0';

        const char *fpath = (const char *)sqlite3_column_text(stmt, 2);
        if (fpath) safe_strcpy(recordings[count].file_path, fpath, sizeof(recordings[count].file_path), 0);
        else recordings[count].file_path[0] = '\0';

        recordings[count].start_time = (time_t)sqlite3_column_int64(stmt, 3);
        recordings[count].end_time = (sqlite3_column_type(stmt, 4) != SQLITE_NULL)
            ? (time_t)sqlite3_column_int64(stmt, 4) : 0;
        recordings[count].size_bytes = (uint64_t)sqlite3_column_int64(stmt, 5);
        recordings[count].width = sqlite3_column_int(stmt, 6);
        recordings[count].height = sqlite3_column_int(stmt, 7);
        recordings[count].fps = sqlite3_column_int(stmt, 8);

        const char *codec = (const char *)sqlite3_column_text(stmt, 9);
        if (codec) safe_strcpy(recordings[count].codec, codec, sizeof(recordings[count].codec), 0);
        else recordings[count].codec[0] = '\0';

        recordings[count].is_complete = sqlite3_column_int(stmt, 10) != 0;

        const char *ttype = (const char *)sqlite3_column_text(stmt, 11);
        if (ttype) safe_strcpy(recordings[count].trigger_type, ttype, sizeof(recordings[count].trigger_type), 0);
        else safe_strcpy(recordings[count].trigger_type, "scheduled", sizeof(recordings[count].trigger_type), 0);

        recordings[count].protected = false;
        recordings[count].retention_override_days = -1;
        recordings[count].retention_tier = RETENTION_TIER_STANDARD;
        recordings[count].disk_pressure_eligible = true;
        recordings[count].schedule_restricted = -1;

        const char *target = (const char *)sqlite3_column_text(stmt, 12);
        if (target) safe_strcpy(recordings[count].storage_target_uuid, target,
                                sizeof(recordings[count].storage_target_uuid), 0);
        else recordings[count].storage_target_uuid[0] = '\0';

        const char *object_key = (const char *)sqlite3_column_text(stmt, 13);
        safe_strcpy(recordings[count].object_key, object_key ? object_key : "",
                    sizeof(recordings[count].object_key), 0);

        count++;
    }

    bool failed = count < max_count && rc != SQLITE_DONE;
    if (failed) log_error("Failed to read stale-incomplete recordings: %s", sqlite3_errmsg(db));
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    return failed ? -1 : count;
}

int get_stale_incomplete_recordings_page(recording_metadata_t *recordings, int max_count,
                                         time_t cutoff, uint64_t after_id, uint64_t *maximum_id) {
    return incomplete_recordings_page(recordings, max_count, cutoff, true,
                                     after_id, maximum_id, true);
}

int get_startup_incomplete_recordings_page(recording_metadata_t *recordings,
    int max_count, uint64_t after_id, uint64_t maximum_id) {
    return incomplete_recordings_page(recordings, max_count, 0, false,
                                     after_id, &maximum_id, false);
}

/**
 * Get total storage bytes used by a stream from the database.
 */
int64_t get_stream_storage_bytes(const char *stream_name) {
    int rc;
    sqlite3_stmt *stmt;
    int64_t total_bytes = -1;

    sqlite3 *db = NULL;

    // Candidate selection runs on a read-only connection: WAL readers never
    // block the writer, and maintenance must not queue behind (or starve)
    // the global writer mutex that every API handler shares.
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Failed to open a read-only connection for %s", "get_stream_storage_bytes");
        return -1;
    }

    const char *sql;
    if (stream_name) {
        sql = "SELECT COALESCE(SUM(size_bytes), 0) FROM recordings WHERE stream_name = ? AND is_complete = 1;";
    } else {
        sql = "SELECT COALESCE(SUM(size_bytes), 0) FROM recordings WHERE is_complete = 1;";
    }

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare storage bytes query: %s", sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    if (stream_name) {
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    }

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        total_bytes = sqlite3_column_int64(stmt, 0);
    }

    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);

    return total_bytes;
}

int get_recent_recording_storage_stats(time_t since_time,
                                       uint64_t *total_bytes,
                                       time_t *oldest_start_time,
                                       time_t *newest_end_time,
                                       uint64_t *recording_count) {
    if (!total_bytes || !oldest_start_time || !newest_end_time ||
        !recording_count) {
        return -1;
    }

    *total_bytes = 0;
    *oldest_start_time = 0;
    *newest_end_time = 0;
    *recording_count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);
    const char *sql =
        "SELECT COALESCE(SUM(size_bytes), 0), "
        "       COALESCE(MIN(start_time), 0), "
        "       COALESCE(MAX(end_time), 0), COUNT(*) "
        "FROM recordings "
        "WHERE is_complete = 1 AND end_time IS NOT NULL "
        "  AND end_time >= ? AND size_bytes > 0;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare recent storage stats query: %s",
                  sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)since_time);
    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        *total_bytes = (uint64_t)sqlite3_column_int64(stmt, 0);
        *oldest_start_time = (time_t)sqlite3_column_int64(stmt, 1);
        *newest_end_time = (time_t)sqlite3_column_int64(stmt, 2);
        *recording_count = (uint64_t)sqlite3_column_int64(stmt, 3);
        rc = SQLITE_OK;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    return rc == SQLITE_OK ? 0 : -1;
}

/**
 * Set retention tier for a recording.
 */
int set_recording_retention_tier(uint64_t id, int tier) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (tier < RETENTION_TIER_CRITICAL || tier > RETENTION_TIER_EPHEMERAL) {
        log_error("Invalid retention tier: %d", tier);
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET retention_tier = ? WHERE id = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, tier);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)id);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (rc != SQLITE_DONE) {
        log_error("Failed to set retention tier for recording %llu: %s",
                  (unsigned long long)id, sqlite3_errmsg(db));
        return -1;
    }

    log_debug("Recording %llu retention tier set to %d", (unsigned long long)id, tier);
    return 0;
}

/**
 * Set disk pressure eligibility for a recording.
 */
int set_recording_disk_pressure_eligible(uint64_t id, bool eligible) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    const char *sql = "UPDATE recordings SET disk_pressure_eligible = ? WHERE id = ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, eligible ? 1 : 0);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)id);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (rc != SQLITE_DONE) {
        log_error("Failed to set disk pressure eligibility for recording %llu: %s",
                  (unsigned long long)id, sqlite3_errmsg(db));
        return -1;
    }

    log_debug("Recording %llu disk pressure eligible set to %s",
              (unsigned long long)id, eligible ? "true" : "false");
    return 0;
}
