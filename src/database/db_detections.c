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
#include <inttypes.h>
#include <limits.h>
#include <sqlite3.h>
#include <stdbool.h>
#include <math.h>

#include "database/db_detections.h"
#include "database/db_core.h"
#include "core/logger.h"
#include "utils/strings.h"
#include "video/detection_result.h"

/**
 * Store detection results in the database
 *
 * @param stream_name Stream name
 * @param result Detection results
 * @param timestamp Timestamp of the detection (0 for current time)
 * @param recording_id Recording ID to link detections to (0 for no link)
 * @return 0 on success, non-zero on failure
 */
static int store_detections_with_source(const char *camera_uuid,
                                        const char *stream_name,
                                        const detection_result_t *result,
                                        time_t timestamp,
                                        uint64_t recording_id,
                                        const char *source,
                                        bool open_interval) {
    int rc;
    sqlite3_stmt *stmt;
    
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    
    if (!db) {
        log_error("Database not initialized when trying to store detections");
        return -1;
    }
    
    if (!stream_name || !result) {
        log_error("Invalid parameters for store_detections_in_db: stream_name=%p, result=%p", 
                 stream_name, result);
        return -1;
    }

    if (result->count < 0 || result->count > MAX_DETECTIONS) {
        log_error("Invalid detection count: %d (expected 0..%d)", result->count, MAX_DETECTIONS);
        return -1;
    }
    
    // Use current time if timestamp is 0
    if (timestamp == 0) {
        timestamp = time(NULL);
    }
    
    log_debug("Storing %d detections in database for stream %s", result->count, stream_name);

    // Log the first detection for debugging
    if (result->count > 0) {
        log_debug("First detection: %s (%.2f%%) at [%.2f, %.2f, %.2f, %.2f]",
                result->detections[0].label,
                result->detections[0].confidence * 100.0f,
                result->detections[0].x,
                result->detections[0].y,
                result->detections[0].width,
                result->detections[0].height);
    }
    
    pthread_mutex_lock(db_mutex);
    
    // Note: detections table is created by SQL migrations (see db/migrations/)
    // No need for runtime table existence checks or fallback creation.
    char *err_msg = NULL;

    // Begin transaction for better performance when inserting multiple detections
    rc = sqlite3_exec(db, "BEGIN TRANSACTION;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_error("Failed to begin transaction: %s", err_msg);
        sqlite3_free(err_msg);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Preserve explicit capture identity: if both camera_uuid and recording_id are provided,
    // ensure the recording belongs to the same camera (treat empty UUIDs as NULL).
    if (recording_id != 0 && camera_uuid && camera_uuid[0] != '\0') {
        sqlite3_stmt *validate_stmt = NULL;
        const char *validate_sql = "SELECT NULLIF(camera_uuid, '') FROM recordings WHERE id = ?;";
        rc = sqlite3_prepare_v2(db, validate_sql, -1, &validate_stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare recording/camera validation statement: %s", sqlite3_errmsg(db));
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(db_mutex);
            return -1;
        }

        sqlite3_bind_int64(validate_stmt, 1, (sqlite3_int64)recording_id);
        rc = sqlite3_step(validate_stmt);
        if (rc == SQLITE_ROW) {
            const unsigned char *rec_camera_uuid = sqlite3_column_text(validate_stmt, 0);
            if (rec_camera_uuid && strcmp((const char *)rec_camera_uuid, camera_uuid) != 0) {
                log_error("Recording ID %" PRIu64 " belongs to camera '%s', but detection is for camera '%s'",
                          recording_id, (const char *)rec_camera_uuid, camera_uuid);
                sqlite3_finalize(validate_stmt);
                sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
                pthread_mutex_unlock(db_mutex);
                return -1;
            }
        } else if (rc != SQLITE_DONE) {
            log_error("Failed to validate recording/camera UUID: %s", sqlite3_errmsg(db));
            sqlite3_finalize(validate_stmt);
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(db_mutex);
            return -1;
        }

        sqlite3_finalize(validate_stmt);
    }
    
    const char *sql = "INSERT INTO detections (stream_name, timestamp, label, confidence, x, y, width, height, track_id, zone_id, recording_id, source, event_end_time, camera_uuid) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                      "COALESCE(NULLIF(?, ''), "
                      "(SELECT camera_uuid FROM streams WHERE name = ?)));";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Insert each detection
    for (int i = 0; i < result->count; i++) {
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)timestamp);
        sqlite3_bind_text(stmt, 3, result->detections[i].label, -1, SQLITE_STATIC);
        sqlite3_bind_double(stmt, 4, result->detections[i].confidence);
        sqlite3_bind_double(stmt, 5, result->detections[i].x);
        sqlite3_bind_double(stmt, 6, result->detections[i].y);
        sqlite3_bind_double(stmt, 7, result->detections[i].width);
        sqlite3_bind_double(stmt, 8, result->detections[i].height);
        sqlite3_bind_int(stmt, 9, result->detections[i].track_id);
        sqlite3_bind_text(stmt, 10, result->detections[i].zone_id, -1, SQLITE_STATIC);

        // Bind recording_id - NULL if 0, otherwise the actual ID
        if (recording_id > 0) {
            sqlite3_bind_int64(stmt, 11, (sqlite3_int64)recording_id);
        } else {
            sqlite3_bind_null(stmt, 11);
        }
        sqlite3_bind_text(stmt, 12, source ? source : "", -1, SQLITE_STATIC);
        if (open_interval) {
            sqlite3_bind_null(stmt, 13);
        } else {
            sqlite3_bind_int64(stmt, 13, (sqlite3_int64)timestamp);
        }
        sqlite3_bind_text(stmt, 14, camera_uuid ? camera_uuid : "", -1,
                          SQLITE_STATIC);
        sqlite3_bind_text(stmt, 15, stream_name, -1, SQLITE_STATIC);
        
        // Execute statement
        rc = sqlite3_step(stmt);
        if (rc != SQLITE_DONE) {
            log_error("Failed to insert detection %d: %s", i, sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        
        // Reset statement and clear bindings for next detection
        sqlite3_reset(stmt);
        sqlite3_clear_bindings(stmt);
    }
    
    // Untrack and finalize the prepared statement
    sqlite3_finalize(stmt);
    
    // Commit transaction
    rc = sqlite3_exec(db, "COMMIT;", NULL, NULL, &err_msg);
    if (rc != SQLITE_OK) {
        log_error("Failed to commit transaction: %s", err_msg);
        sqlite3_free(err_msg);
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    pthread_mutex_unlock(db_mutex);

    log_debug("Successfully stored %d detections in database for stream %s", result->count, stream_name);
    return 0;
}

int store_detections_in_db(const char *stream_name,
                           const detection_result_t *result,
                           time_t timestamp,
                           uint64_t recording_id) {
    return store_detections_with_source(NULL, stream_name, result, timestamp,
                                        recording_id, "", false);
}

int store_detections_in_db_for_camera(
    const char *camera_uuid, const char *stream_name,
    const detection_result_t *result, time_t timestamp,
    uint64_t recording_id) {
    return store_detections_with_source(camera_uuid, stream_name, result,
                                        timestamp, recording_id, "", false);
}

int store_external_motion_detections(const char *stream_name,
                                     const detection_result_t *result,
                                     time_t timestamp,
                                     uint64_t recording_id) {
    return store_detections_with_source(NULL, stream_name, result, timestamp,
                                        recording_id, "external_motion", true);
}

int close_external_motion_detections(const char *camera_uuid,
                                     const char *stream_name, time_t end_time) {
    if (!camera_uuid || camera_uuid[0] == '\0') return -1;
    if (!stream_name || stream_name[0] == '\0') return -1;
    if (end_time == 0) end_time = time(NULL);

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    if (!db) return -1;

    pthread_mutex_lock(db_mutex);
    const char *sql =
        "UPDATE detections SET event_end_time = "
        "CASE WHEN ? < timestamp THEN timestamp ELSE ? END "
        "WHERE source = 'external_motion' "
        "AND event_end_time IS NULL "
        "AND (camera_uuid = ? "
        "OR ((camera_uuid IS NULL OR camera_uuid = '') AND stream_name = ?));";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_int64(stmt, 1, (sqlite3_int64)end_time);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)end_time);
        sqlite3_bind_text(stmt, 3, camera_uuid, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);
        rc = sqlite3_step(stmt);
    }
    int changed = rc == SQLITE_DONE ? sqlite3_changes(db) : -1;
    if (stmt) sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);
    return changed;
}

static int get_external_motion_intervals_for_identity(
    const char *identity, bool by_camera_uuid, time_t start_time,
    time_t end_time, detection_interval_t *intervals, int max_intervals) {
    if (!identity || !intervals || max_intervals <= 0) return -1;
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) return -1;

    char sql[1024];
    snprintf(sql, sizeof(sql),
        "SELECT timestamp, COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) "
        "FROM detections d WHERE %s "
        "AND source = 'external_motion' AND timestamp <= ? "
        "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ? "
        "GROUP BY timestamp, event_end_time ORDER BY timestamp ASC LIMIT ?;",
        by_camera_uuid ? DB_CAPTURE_CAMERA_FILTER_SQL("d", "?1") : "stream_name = ?1");
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        db_close_readonly_connection(db);
        return -1;
    }
    sqlite3_bind_text(stmt, 1, identity, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)end_time);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)start_time);
    sqlite3_bind_int(stmt, 4, max_intervals);

    int count = 0;
    int step_result;
    while ((step_result = sqlite3_step(stmt)) == SQLITE_ROW && count < max_intervals) {
        intervals[count].start_time = (time_t)sqlite3_column_int64(stmt, 0);
        intervals[count].end_time = (time_t)sqlite3_column_int64(stmt, 1);
        count++;
    }
    sqlite3_finalize(stmt);
    db_close_readonly_connection(db);
    return step_result == SQLITE_DONE || step_result == SQLITE_ROW ? count : -1;
}

int get_external_motion_detection_intervals(const char *stream_name,
                                            time_t start_time,
                                            time_t end_time,
                                            detection_interval_t *intervals,
                                            int max_intervals) {
    return get_external_motion_intervals_for_identity(
        stream_name, false, start_time, end_time, intervals, max_intervals);
}

int get_external_motion_detection_intervals_by_camera_uuid(
    const char *camera_uuid, time_t start_time, time_t end_time,
    detection_interval_t *intervals, int max_intervals) {
    return get_external_motion_intervals_for_identity(
        camera_uuid, true, start_time, end_time, intervals, max_intervals);
}

/**
 * Get detection results from the database
 * 
 * @param stream_name Stream name
 * @param result Detection results to fill
 * @param max_age Maximum age in seconds (0 for all)
 * @param start_time Start time filter (0 for no filter)
 * @param end_time End time filter (0 for no filter)
 * @return Number of detections found, or -1 on error
 */
int get_detections_from_db_time_range(const char *stream_name, detection_result_t *result, 
                                     uint64_t max_age, time_t start_time, time_t end_time) {
    int rc;
    sqlite3_stmt *stmt;
    
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();
    
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }
    
    if (!stream_name || !result) {
        log_error("Invalid parameters for get_detections_from_db_time_range");
        return -1;
    }
    
    // Initialize result
    memset(result, 0, sizeof(detection_result_t));
    
    pthread_mutex_lock(db_mutex);
    
    // Apply max_age alongside explicit bounds when both are supplied.
    if (max_age > 0 && (start_time > 0 || end_time > 0)) {
        time_t cutoff_time = time(NULL) - (time_t)max_age;
        if (start_time <= 0 || start_time < cutoff_time) start_time = cutoff_time;
    }

    // Build query based on filters
    char sql[2048];
    
    if (start_time > 0 && end_time > 0) {
        // Time range filter
        log_info("Getting detections for stream %s between %lld and %lld (MAX_DETECTIONS=%d)",
                stream_name, (long long)start_time, (long long)end_time, MAX_DETECTIONS);

        snprintf(sql, sizeof(sql),
                "SELECT label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? AND timestamp <= ? "
                "UNION ALL "
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' AND timestamp <= ? "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)start_time);
        sqlite3_bind_int64(stmt, 3, (sqlite3_int64)end_time);
        sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 5, (sqlite3_int64)end_time);
        sqlite3_bind_int64(stmt, 6, (sqlite3_int64)start_time);
        sqlite3_bind_int(stmt, 7, MAX_DETECTIONS);
    } else if (start_time > 0) {
        // Start time filter only
        log_debug("Getting detections for stream %s from %lld",
                stream_name, (long long)start_time);
        
        snprintf(sql, sizeof(sql),
                "SELECT label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? "
                "UNION ALL "
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)start_time);
        sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)start_time);
        sqlite3_bind_int(stmt, 5, MAX_DETECTIONS);
    } else if (end_time > 0) {
        // End time filter only
        log_debug("Getting detections for stream %s until %lld",
                stream_name, (long long)end_time);
        
        snprintf(sql, sizeof(sql), 
                "SELECT label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections "
                "WHERE stream_name = ? AND timestamp <= ? "
                "ORDER BY timestamp DESC "
                "LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)end_time);
        sqlite3_bind_int(stmt, 3, MAX_DETECTIONS);
    } else if (max_age > 0) {
        // Max age filter
        // Calculate cutoff time
        time_t cutoff_time = time(NULL) - (time_t)max_age;

        log_debug("Getting detections for stream %s since %lld (max age %llu seconds)",
                stream_name, (long long)cutoff_time, (unsigned long long)max_age);

        // Get all detections within the time window (not just the latest timestamp)
        snprintf(sql, sizeof(sql),
                "SELECT label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? "
                "UNION ALL "
                "SELECT label, confidence, x, y, width, height, track_id, zone_id, timestamp "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");

        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }

        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)cutoff_time);
        sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)cutoff_time);
        sqlite3_bind_int(stmt, 5, MAX_DETECTIONS);
    } else {
        // No filters, just get the latest detections
        log_debug("Getting latest detections for stream %s (no time filters)", stream_name);
        
        snprintf(sql, sizeof(sql), 
                "SELECT label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections "
                "WHERE stream_name = ? "
                "ORDER BY timestamp DESC "
                "LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 2, MAX_DETECTIONS);
    }
    
    // Execute query and fetch results
    int count = 0;
    int step_rc = SQLITE_ROW;
    while (count < MAX_DETECTIONS && (step_rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        // Get detection data
        const char *label = (const char *)sqlite3_column_text(stmt, 0);
        float confidence = (float)sqlite3_column_double(stmt, 1);
        float x = (float)sqlite3_column_double(stmt, 2);
        float y = (float)sqlite3_column_double(stmt, 3);
        float width = (float)sqlite3_column_double(stmt, 4);
        float height = (float)sqlite3_column_double(stmt, 5);
        
        // Store in result
        if (label) {
            safe_strcpy(result->detections[count].label, label, MAX_LABEL_LENGTH, 0);
        } else {
            safe_strcpy(result->detections[count].label, "unknown", MAX_LABEL_LENGTH, 0);
        }
        
        result->detections[count].confidence = confidence;
        result->detections[count].x = x;
        result->detections[count].y = y;
        result->detections[count].width = width;
        result->detections[count].height = height;
        result->detections[count].track_id = sqlite3_column_type(stmt, 6) == SQLITE_NULL
            ? -1 : sqlite3_column_int(stmt, 6);
        const char *zone_id = (const char *)sqlite3_column_text(stmt, 7);
        if (zone_id) {
            safe_strcpy(result->detections[count].zone_id, zone_id,
                        sizeof(result->detections[count].zone_id), 0);
        }
        
        count++;
    }

    if (step_rc != SQLITE_DONE && !(count == MAX_DETECTIONS && step_rc == SQLITE_ROW)) {
        log_error("Failed to execute detection query: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }
    
    result->count = count;

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    log_info("Found %d detections in database for stream %s (start=%lld, end=%lld)",
             count, stream_name, (long long)start_time, (long long)end_time);
    return count;
}

/**
 * Read detection rows and their timestamps from the database.
 *
 * @param db Open SQLite database handle.
 * @param stream_name Stream name to query.
 * @param maximum Maximum number of rows to read (0..MAX_DETECTIONS).
 * @param result Optional output detection results buffer.
 * @param timestamps Output array for row start timestamps; must have capacity for at least
 *                   `maximum` entries.
 * @param end_timestamps Optional output array for row end timestamps; if non-NULL, must have
 *                       capacity for at least `maximum` entries.
 * @param max_age Maximum age in seconds (0 for all).
 * @param start_time Start time filter (0 for no filter).
 * @param end_time End time filter (0 for no filter).
 * @return Number of rows read on success, or -1 on failure.
 */
static int read_detection_rows(sqlite3 *db, const char *stream_name,
                               int maximum, detection_result_t *result,
                               time_t *timestamps, time_t *end_timestamps,
                               uint64_t max_age, time_t start_time, time_t end_time) {
    if (!db || !stream_name || !timestamps || maximum < 0 || maximum > MAX_DETECTIONS)
        return -1;
    if (maximum == 0) return 0;
    int rc;
    sqlite3_stmt *stmt = NULL;
    // Build query based on filters
    char sql[2048];

    time_t effective_start_time = start_time;
    if (max_age > 0) {
        time_t now = time(NULL);
        time_t age_lower_bound = now - (time_t)max_age;
        if (effective_start_time > 0) {
            if (age_lower_bound > effective_start_time)
                effective_start_time = age_lower_bound;
        } else {
            effective_start_time = age_lower_bound;
        }
    }
    
    if (effective_start_time > 0 && end_time > 0) {
        // Time range filter
        snprintf(sql, sizeof(sql),
                "SELECT timestamp, interval_end, label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT timestamp, COALESCE(event_end_time, timestamp) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? AND timestamp <= ? "
                "UNION ALL "
                "SELECT timestamp, COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' AND timestamp <= ? "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            return -1;
        }

        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)effective_start_time);
        sqlite3_bind_int64(stmt, 3, (sqlite3_int64)end_time);
        sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 5, (sqlite3_int64)end_time);
        sqlite3_bind_int64(stmt, 6, (sqlite3_int64)effective_start_time);
        sqlite3_bind_int(stmt, 7, MAX_DETECTIONS);
    } else if (effective_start_time > 0) {
        // Start time filter only
        snprintf(sql, sizeof(sql),
                "SELECT timestamp, interval_end, label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT timestamp, COALESCE(event_end_time, timestamp) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? "
                "UNION ALL "
                "SELECT timestamp, COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)effective_start_time);
        sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)effective_start_time);
        sqlite3_bind_int(stmt, 5, MAX_DETECTIONS);
    } else if (end_time > 0) {
        // End time filter only
        snprintf(sql, sizeof(sql),
                "SELECT timestamp, COALESCE(event_end_time, CASE WHEN source = 'external_motion' "
                "THEN CAST(strftime('%%s','now') AS INTEGER) ELSE timestamp END), label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections "
                "WHERE stream_name = ? AND timestamp <= ? "
                "ORDER BY timestamp DESC "
                "LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)end_time);
        sqlite3_bind_int(stmt, 3, MAX_DETECTIONS);
    } else if (max_age > 0) {
        // Max age filter
        // Calculate cutoff time
        time_t cutoff_time = time(NULL) - (time_t)max_age;
        
        // First get the latest timestamp
        snprintf(sql, sizeof(sql),
                "SELECT timestamp, interval_end, label, confidence, x, y, width, height, track_id, zone_id FROM ("
                "SELECT timestamp, COALESCE(event_end_time, timestamp) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? "
                "UNION ALL "
                "SELECT timestamp, COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) AS interval_end, "
                "label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections WHERE stream_name = ? "
                "AND source = 'external_motion' "
                "AND COALESCE(event_end_time, CAST(strftime('%%s','now') AS INTEGER)) >= ?"
                ") ORDER BY timestamp DESC LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)cutoff_time);
        sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 4, (sqlite3_int64)cutoff_time);
        sqlite3_bind_int(stmt, 5, MAX_DETECTIONS);
    } else {
        // No filters, just get the latest detections
        snprintf(sql, sizeof(sql),
                "SELECT timestamp, COALESCE(event_end_time, CASE WHEN source = 'external_motion' "
                "THEN CAST(strftime('%%s','now') AS INTEGER) ELSE timestamp END), label, confidence, x, y, width, height, track_id, zone_id "
                "FROM detections "
                "WHERE stream_name = ? "
                "ORDER BY timestamp DESC "
                "LIMIT ?;");
        
        rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
            return -1;
        }
        
        // Bind parameters
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int(stmt, 2, MAX_DETECTIONS);
    }
    
    int count = 0;
    while (count < maximum && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        timestamps[count] = (time_t)sqlite3_column_int64(stmt, 0);
        if (end_timestamps) end_timestamps[count] = (time_t)sqlite3_column_int64(stmt, 1);
        if (result) {
            detection_t *detection = &result->detections[count];
            const char *label = (const char *)sqlite3_column_text(stmt, 2);
            safe_strcpy(detection->label, label ? label : "unknown", MAX_LABEL_LENGTH, 0);
            detection->confidence = (float)sqlite3_column_double(stmt, 3);
            detection->x = (float)sqlite3_column_double(stmt, 4);
            detection->y = (float)sqlite3_column_double(stmt, 5);
            detection->width = (float)sqlite3_column_double(stmt, 6);
            detection->height = (float)sqlite3_column_double(stmt, 7);
            detection->track_id = (sqlite3_column_type(stmt, 8) == SQLITE_NULL) ? -1 : sqlite3_column_int(stmt, 8);
            const char *zone_id = (const char *)sqlite3_column_text(stmt, 9);
            safe_strcpy(detection->zone_id, zone_id ? zone_id : "",
                        sizeof(detection->zone_id), 0);
        }
        count++;
    }
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE && count < maximum) {
        log_error("Failed to read detection rows: %s", sqlite3_errmsg(db));
        return -1;
    }
    if (result) result->count = count;
    return count;
}

int get_camera_detection_rows_readonly(const char *camera_uuid,
    const char *legacy_stream_name, detection_row_t **rows, int limit,
    uint64_t max_age, time_t start_time, time_t end_time) {
    if (!rows) return -1;
    *rows = NULL;
    if (!camera_uuid || !*camera_uuid || !legacy_stream_name || limit < 0 ||
        (limit == 0 && (start_time <= 0 || end_time <= 0))) return -1;
    int count = 0;
    size_t capacity = 0;
    detection_row_t *data = NULL;
    sqlite3 *connection = NULL;
    if (db_open_readonly_connection(&connection) != 0) return -1;
    sqlite3_busy_timeout(connection, 1000);
    time_t now = time(NULL);
    time_t lower = (start_time > 0) ? start_time : 0;
    if (max_age > 0) {
        time_t age_lower = now - (time_t)max_age;
        if (lower <= 0 || lower < age_lower)
            lower = age_lower;
    }
    /* Bind the already-authorized capture identity in the same SELECT as rows
     * and timestamps. Reusing a display name cannot attach another camera's
     * captured detections; legacy NULL/empty identities retain name fallback. */
    char sql[2048];
    int offset = snprintf(sql, sizeof(sql),
        "SELECT timestamp, event_end, label, confidence, x, y, width, height, track_id, zone_id FROM ("
        "SELECT timestamp, COALESCE(event_end_time, timestamp) AS event_end, label, confidence, x, y, width, height, track_id, zone_id "
        "FROM detections WHERE (camera_uuid=?1 OR "
        "((camera_uuid IS NULL OR camera_uuid='') AND stream_name=?2)) "
        "AND (source IS NULL OR source!='external_motion') ");
    if (lower > 0) {
        offset += snprintf(sql + offset, sizeof(sql) - (size_t)offset,
            "AND timestamp>=?3 ");
    }
    if (end_time > 0) {
        offset += snprintf(sql + offset, sizeof(sql) - (size_t)offset,
            "AND timestamp<=?4 ");
    }
    offset += snprintf(sql + offset, sizeof(sql) - (size_t)offset,
        "UNION ALL "
        "SELECT timestamp, COALESCE(event_end_time, ?5) AS event_end, label, confidence, x, y, width, height, track_id, zone_id "
        "FROM detections WHERE (camera_uuid=?1 OR "
        "((camera_uuid IS NULL OR camera_uuid='') AND stream_name=?2)) "
        "AND source='external_motion' ");
    if (lower > 0) {
        offset += snprintf(sql + offset, sizeof(sql) - (size_t)offset,
            "AND COALESCE(event_end_time, ?5)>=?3 ");
    }
    if (end_time > 0) {
        offset += snprintf(sql + offset, sizeof(sql) - (size_t)offset,
            "AND timestamp<=?4 ");
    }
    snprintf(sql + offset, sizeof(sql) - (size_t)offset,
        ") ORDER BY timestamp DESC LIMIT ?6");
    sqlite3_stmt *statement = NULL;
    int rc = sqlite3_prepare_v2(connection, sql, -1, &statement, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, camera_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 2, legacy_stream_name, -1, SQLITE_TRANSIENT);
        if (lower > 0) {
            sqlite3_bind_int64(statement, 3, (sqlite3_int64)lower);
        }
        if (end_time > 0) {
            sqlite3_bind_int64(statement, 4, (sqlite3_int64)end_time);
        }
        sqlite3_bind_int64(statement, 5, (sqlite3_int64)now);
        sqlite3_bind_int(statement, 6, limit ? limit : -1);
        while ((rc = sqlite3_step(statement)) == SQLITE_ROW) {
            // Grow with actual matches, even for a very large configured limit.
            if ((size_t)count == capacity) {
                size_t next = capacity ? capacity * 2 : MAX_DETECTIONS;
                if (limit && next > (size_t)limit) next = (size_t)limit;
                if (next <= capacity || next > INT_MAX || next > SIZE_MAX / sizeof(*data)) {
                    rc = SQLITE_TOOBIG;
                    break;
                }
                detection_row_t *grown = realloc(data, next * sizeof(*data));
                if (!grown) {
                    rc = SQLITE_NOMEM;
                    break;
                }
                data = grown;
                capacity = next;
            }
            detection_row_t *row = &data[count++];
            detection_t *detection = &row->detection;
            row->timestamp = (time_t)sqlite3_column_int64(statement, 0);
            row->end_timestamp = (time_t)sqlite3_column_int64(statement, 1);
            const char *label = (const char *)sqlite3_column_text(statement, 2);
            safe_strcpy(detection->label, label ? label : "unknown", MAX_LABEL_LENGTH, 0);
            detection->confidence = (float)sqlite3_column_double(statement, 3);
            detection->x = (float)sqlite3_column_double(statement, 4);
            detection->y = (float)sqlite3_column_double(statement, 5);
            detection->width = (float)sqlite3_column_double(statement, 6);
            detection->height = (float)sqlite3_column_double(statement, 7);
            detection->track_id = sqlite3_column_type(statement, 8) == SQLITE_NULL
                ? -1 : sqlite3_column_int(statement, 8);
            const char *zone_id = (const char *)sqlite3_column_text(statement, 9);
            safe_strcpy(detection->zone_id, zone_id ? zone_id : "",
                        sizeof(detection->zone_id), 0);
        }
    }
    sqlite3_finalize(statement);
    db_close_readonly_connection(connection);
    if (rc != SQLITE_DONE) {
        free(data);
        return -1;
    }
    *rows = data;
    return count;
}

int get_detection_results_for_camera_readonly(const char *camera_uuid,
    const char *legacy_stream_name, detection_result_t *result,
    time_t *timestamps, time_t *end_timestamps, uint64_t max_age,
    time_t start_time, time_t end_time) {
    if (!camera_uuid || !*camera_uuid || !legacy_stream_name || !result || !timestamps)
        return -1;
    memset(result, 0, sizeof(*result));
    detection_row_t *rows = NULL;
    int count = get_camera_detection_rows_readonly(camera_uuid, legacy_stream_name,
        &rows, MAX_DETECTIONS, max_age, start_time, end_time);
    if (count < 0) return -1;
    for (int i = 0; i < count; ++i) {
        result->detections[i] = rows[i].detection;
        timestamps[i] = rows[i].timestamp;
        if (end_timestamps) end_timestamps[i] = rows[i].end_timestamp;
    }
    free(rows);
    result->count = count;
    return count;
}

int get_detection_results_readonly(const char *stream_name,
                                   detection_result_t *result,
                                   time_t *timestamps, time_t *end_timestamps,
                                   uint64_t max_age, time_t start_time, time_t end_time) {
    if (!stream_name || !result || !timestamps) return -1;
    memset(result, 0, sizeof(*result));
    sqlite3 *connection = NULL;
    if (db_open_readonly_connection(&connection) != 0) return -1;
    sqlite3_busy_timeout(connection, 1000);
    /* Results and timestamps come from one SELECT and the same WAL snapshot. */
    int count = read_detection_rows(connection, stream_name, MAX_DETECTIONS,
                                    result, timestamps, end_timestamps,
                                    max_age, start_time, end_time);
    db_close_readonly_connection(connection);
    return count;
}

/**
 * Get detection results from the database
 * 
 * @param stream_name Stream name
 * @param result Detection results to fill
 * @param max_age Maximum age in seconds (0 for all)
 * @return Number of detections found, or -1 on error
 */
int get_detections_from_db(const char *stream_name, detection_result_t *result, uint64_t max_age) {
    // Call the new function with no time range filters
    return get_detections_from_db_time_range(stream_name, result, max_age, 0, 0);
}

/**
 * Check if there are any detections for a stream within a time range
 *
 * @param stream_name Stream name
 * @param start_time Start time (inclusive)
 * @param end_time End time (inclusive)
 * @return 1 if detections exist, 0 if none, -1 on error
 */
int has_detections_in_time_range(const char *stream_name, time_t start_time, time_t end_time) {
    int rc;
    sqlite3_stmt *stmt;
    int has_detections = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name) {
        log_error("Stream name is required for has_detections_in_time_range");
        return -1;
    }

    log_debug("Checking for detections: stream=%s, start=%lld, end=%lld",
             stream_name, (long long)start_time, (long long)end_time);

    pthread_mutex_lock(db_mutex);

    // Keep point detections and true intervals in separate EXISTS clauses so
    // SQLite can apply both timestamp bounds to the large point-detection set.
    const char *sql =
        "SELECT ("
        "EXISTS(SELECT 1 FROM detections WHERE stream_name = ? "
        "AND (source IS NULL OR source != 'external_motion') AND timestamp >= ? AND timestamp <= ? LIMIT 1) "
        "OR EXISTS(SELECT 1 FROM detections WHERE stream_name = ? "
        "AND source = 'external_motion' AND timestamp <= ? "
        "AND COALESCE(event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= ? LIMIT 1)"
        ");";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)start_time);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)end_time);
    sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)end_time);
    sqlite3_bind_int64(stmt, 6, (sqlite3_int64)start_time);

    rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) {
        has_detections = sqlite3_column_int(stmt, 0);
        log_debug("Detection check result for stream %s: %d", stream_name, has_detections);
    } else {
        log_error("Failed to check for detections: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return has_detections;
}

/**
 * Delete old detections from the database
 *
 * @param max_age Maximum age in seconds
 * @return Number of detections deleted, or -1 on error
 */
int delete_old_detections(uint64_t max_age) {
    int deleted_count = 0;
    const int batch_size = 1000;
    pthread_mutex_t *db_mutex = get_db_mutex();
    time_t cutoff_time = time(NULL) - (time_t)max_age;

    // Closed intervals expire by their end. Open external-motion intervals
    // have no end and remain live; ordinary points without an end expire by
    // timestamp. Each phase uses its own ordered partial index.
    const char *queries[] = {
        "DELETE FROM detections WHERE id IN ("
        "SELECT id FROM detections "
        "WHERE event_end_time IS NOT NULL AND event_end_time < ? "
        "ORDER BY event_end_time LIMIT ?);",
        "DELETE FROM detections WHERE id IN ("
        "SELECT id FROM detections "
        "WHERE event_end_time IS NULL "
        "AND (source IS NULL OR source != 'external_motion') AND timestamp < ? "
        "ORDER BY timestamp LIMIT ?);"
    };

    for (size_t phase = 0; phase < sizeof(queries) / sizeof(queries[0]); phase++) {
        int batch_deleted;
        do {
            pthread_mutex_lock(db_mutex);
            sqlite3 *db = get_db_handle();
            if (!db) {
                pthread_mutex_unlock(db_mutex);
                log_error("Database not initialized");
                return -1;
            }
            sqlite3_stmt *stmt = NULL;
            int rc = sqlite3_prepare_v2(db, queries[phase], -1, &stmt, NULL);
            if (rc != SQLITE_OK) {
                log_error("Failed to prepare detection retention statement: %s", sqlite3_errmsg(db));
                pthread_mutex_unlock(db_mutex);
                return -1;
            }
            sqlite3_bind_int64(stmt, 1, (sqlite3_int64)cutoff_time);
            sqlite3_bind_int(stmt, 2, batch_size);
            rc = sqlite3_step(stmt);
            if (rc != SQLITE_DONE) {
                log_error("Failed to delete old detections: %s", sqlite3_errmsg(db));
                sqlite3_finalize(stmt);
                pthread_mutex_unlock(db_mutex);
                return -1;
            }
            batch_deleted = sqlite3_changes(db);
            sqlite3_finalize(stmt);
            pthread_mutex_unlock(db_mutex);
            deleted_count += batch_deleted;
        } while (batch_deleted == batch_size);
    }

    log_info("Deleted %d old detections from database", deleted_count);
    return deleted_count;
}

int delete_old_detections_for_stream(const char *stream_name, uint64_t max_age, int batch_limit) {
    int rc;
    sqlite3_stmt *stmt;
    int deleted_count = 0;

    if (!stream_name || stream_name[0] == '\0' || batch_limit <= 0) {
        return -1;
    }

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // Selecting ids first keeps deletes index-friendly and lets LIMIT bound
    // each batch without requiring SQLITE_ENABLE_UPDATE_DELETE_LIMIT.
    // Split expiration classes so SQLite can use class-specific indexes.
    const char *sql_closed_intervals =
        "DELETE FROM detections WHERE id IN ("
        "  SELECT id FROM detections"
        "  WHERE stream_name = ?"
        "    AND event_end_time IS NOT NULL"
        "    AND event_end_time < ?"
        "  LIMIT ?"
        ");";

    const char *sql_points_non_external_motion =
        "DELETE FROM detections WHERE id IN ("
        "  SELECT id FROM detections"
        "  WHERE stream_name = ?"
        "    AND event_end_time IS NULL"
        "    AND (source IS NULL OR source != 'external_motion')"
        "    AND timestamp < ?"
        "  LIMIT ?"
        ");";

    time_t cutoff_time = time(NULL) - (time_t)max_age;
    int remaining = batch_limit;

    rc = sqlite3_prepare_v2(db, sql_closed_intervals, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare closed-interval prune statement: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)cutoff_time);
    sqlite3_bind_int(stmt, 3, remaining);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to prune detections for stream %s: %s",
                  stream_name, sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    deleted_count = sqlite3_changes(db);

    sqlite3_finalize(stmt);
    remaining -= deleted_count;
    if (remaining > 0) {
        rc = sqlite3_prepare_v2(db, sql_points_non_external_motion, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare point-detection prune statement: %s", sqlite3_errmsg(db));
            pthread_mutex_unlock(db_mutex);
            return -1;
        }

        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)cutoff_time);
        sqlite3_bind_int(stmt, 3, remaining);

        rc = sqlite3_step(stmt);
        if (rc != SQLITE_DONE) {
            log_error("Failed to prune point detections for stream %s: %s",
                      stream_name, sqlite3_errmsg(db));
            sqlite3_finalize(stmt);
            pthread_mutex_unlock(db_mutex);
            return -1;
        }
        deleted_count += sqlite3_changes(db);
        sqlite3_finalize(stmt);
    }
    pthread_mutex_unlock(db_mutex);

    return deleted_count;
}

/**
 * Get a summary of detection labels for a stream within a time range
 * Returns unique labels with their counts, sorted by count descending
 *
 * @param stream_name Stream name
 * @param start_time Start time (inclusive)
 * @param end_time End time (inclusive)
 * @param labels Array to store label summaries (must have space for max_labels entries)
 * @param max_labels Maximum number of labels to return
 * @return Number of unique labels found, or -1 on error
 */
int get_detection_labels_summary(const char *stream_name, time_t start_time, time_t end_time,
                                 detection_label_summary_t *labels, int max_labels) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name || !labels || max_labels <= 0) {
        log_error("Invalid parameters for get_detection_labels_summary");
        return -1;
    }

    // Initialize labels array
    memset(labels, 0, max_labels * sizeof(detection_label_summary_t));

    pthread_mutex_lock(db_mutex);

    // Aggregate point detections and true intervals independently. A single
    // overlap predicate prevents SQLite from using the lower timestamp bound
    // for millions of ordinary point detections.
    const char *sql =
        "SELECT label, SUM(cnt) AS cnt FROM ("
        "SELECT label, COUNT(*) AS cnt FROM detections "
        "WHERE stream_name = ? AND (source IS NULL OR source != 'external_motion') "
        "AND timestamp >= ? AND timestamp <= ? GROUP BY label "
        "UNION ALL "
        "SELECT label, COUNT(*) AS cnt FROM detections "
        "WHERE stream_name = ? AND source = 'external_motion' "
        "AND timestamp <= ? "
        "AND COALESCE(event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= ? "
        "GROUP BY label"
        ") GROUP BY label ORDER BY cnt DESC "
        "LIMIT ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement for get_detection_labels_summary: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Bind parameters
    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)start_time);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)end_time);
    sqlite3_bind_text(stmt, 4, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)end_time);
    sqlite3_bind_int64(stmt, 6, (sqlite3_int64)start_time);
    sqlite3_bind_int(stmt, 7, max_labels);

    // Execute query and fetch results
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW && count < max_labels) {
        const char *label = (const char *)sqlite3_column_text(stmt, 0);
        int label_count = sqlite3_column_int(stmt, 1);

        if (label) {
            safe_strcpy(labels[count].label, label, MAX_LABEL_LENGTH, 0);
            labels[count].count = label_count;
            count++;
        }
    }

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        log_error("Failed to fetch detection labels: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

#define RECORDING_DETECTION_QUERY_BATCH_SIZE 100

static int detection_summaries_for_scope(
    sqlite3 *db, const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries, bool camera_scope) ;
int get_recording_detection_summaries_on_connection(
    sqlite3 *db, const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries) { return detection_summaries_for_scope(db, recordings, count, summaries, false); }
int get_recording_detection_summaries_for_cameras_on_connection(
    sqlite3 *db, const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries) { return detection_summaries_for_scope(db, recordings, count, summaries, true); }
static int detection_summaries_for_scope(
    sqlite3 *db, const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries, bool camera_scope) {
    if (!db || !recordings || count <= 0 || !summaries) {
        return -1;
    }

    memset(summaries, 0, (size_t)count * sizeof(*summaries));

    int batch_limit = sqlite3_limit(db, SQLITE_LIMIT_VARIABLE_NUMBER, -1) / 5;
    if (batch_limit < 1) return -1;
    if (batch_limit > RECORDING_DETECTION_QUERY_BATCH_SIZE) batch_limit = RECORDING_DETECTION_QUERY_BATCH_SIZE;
    for (int batch_start = 0; batch_start < count;
         batch_start += batch_limit) {
        int batch_count = count - batch_start;
        if (batch_count > batch_limit) {
            batch_count = batch_limit;
        }

        char sql[8192];
        safe_strcpy(sql,
            "WITH requested(recording_id, stream_name, start_time, end_time, camera_uuid) AS (VALUES ",
            sizeof(sql), 0);
        for (int i = 0; i < batch_count; i++) {
            if (i > 0) safe_strcat(sql, ",", sizeof(sql));
            safe_strcat(sql, "(?,?,?,?,?)", sizeof(sql));
        }
        safe_strcat(sql,
            "), label_counts AS ("
            "SELECT q.recording_id, d.label, COUNT(*) AS cnt "
            "FROM requested q CROSS JOIN detections d ON d.recording_id = q.recording_id "
            "AND d.timestamp >= q.start_time AND d.timestamp <= q.end_time ", sizeof(sql));
        if (camera_scope) {
            safe_strcat(sql, "AND " DB_CAPTURE_CAMERA_MATCH_SQL("d", "q") " ", sizeof(sql));
        } else {
            safe_strcat(sql, "AND d.stream_name = q.stream_name ", sizeof(sql));
        }
        safe_strcat(sql,
            "WHERE (d.source IS NULL OR d.source != 'external_motion') "
            "GROUP BY q.recording_id, d.label "
            "UNION ALL "
            "SELECT q.recording_id, d.label, COUNT(*) AS cnt "
            "FROM requested q CROSS JOIN detections d "
            "ON ", sizeof(sql));
        safe_strcat(sql, camera_scope ? DB_CAPTURE_CAMERA_MATCH_SQL("d", "q") : "d.stream_name = q.stream_name", sizeof(sql));
        safe_strcat(sql, " "
            "AND d.timestamp >= q.start_time AND d.timestamp <= q.end_time "
            "WHERE (d.recording_id IS NULL OR d.recording_id != q.recording_id) "
            "AND (d.source IS NULL OR d.source != 'external_motion') "
            "GROUP BY q.recording_id, d.label ", sizeof(sql));
        /* Keep the two disjoint identity branches separate for intervals.
         * An OR join here lets SQLite build a source-only automatic index by
         * scanning the entire detections archive for every page request. */
        for (int legacy = 0; legacy < (camera_scope ? 2 : 1); legacy++) {
            safe_strcat(sql,
                "UNION ALL SELECT q.recording_id, d.label, COUNT(*) AS cnt "
                "FROM requested q ", sizeof(sql));
            if (camera_scope && legacy) {
                safe_strcat(sql,
                    "CROSS JOIN streams legacy ON legacy.camera_uuid = " DB_CAPTURE_CAMERA_IDENTITY_SQL("q") " "
                    "CROSS JOIN detections d ON d.stream_name = legacy.name "
                    "AND (d.camera_uuid IS NULL OR d.camera_uuid = '') ", sizeof(sql));
            } else {
                safe_strcat(sql, "CROSS JOIN detections d ON ", sizeof(sql));
                safe_strcat(sql, camera_scope
                    ? "d.camera_uuid = " DB_CAPTURE_CAMERA_IDENTITY_SQL("q") " "
                    : "d.stream_name = q.stream_name ", sizeof(sql));
            }
            safe_strcat(sql,
                "AND d.timestamp <= q.end_time WHERE d.source = 'external_motion' "
                "AND COALESCE(d.event_end_time, CAST(strftime('%s','now') AS INTEGER)) >= q.start_time "
                "GROUP BY q.recording_id, d.label ", sizeof(sql));
        }
        safe_strcat(sql, ") "
            "SELECT recording_id, label, SUM(cnt) AS label_count "
            "FROM label_counts GROUP BY recording_id, label "
            "ORDER BY recording_id, label_count DESC, label;",
            sizeof(sql));

        sqlite3_stmt *stmt = NULL;
        int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare recording detection summaries: %s",
                      sqlite3_errmsg(db));
            return -1;
        }

        int param_index = 1;
        for (int i = 0; i < batch_count; i++) {
            const recording_metadata_t *recording = &recordings[batch_start + i];
            time_t effective_end_time = recording->end_time > 0
                ? recording->end_time
                : time(NULL);
            sqlite3_bind_int64(stmt, param_index++,
                               (sqlite3_int64)recording->id);
            sqlite3_bind_text(stmt, param_index++, recording->stream_name, -1,
                              SQLITE_STATIC);
            sqlite3_bind_int64(stmt, param_index++,
                               (sqlite3_int64)recording->start_time);
            sqlite3_bind_int64(stmt, param_index++,
                               (sqlite3_int64)effective_end_time);
            sqlite3_bind_text(stmt, param_index++, recording->camera_uuid, -1, SQLITE_STATIC);
        }

        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            uint64_t recording_id = (uint64_t)sqlite3_column_int64(stmt, 0);
            const char *label = (const char *)sqlite3_column_text(stmt, 1);
            int label_count = sqlite3_column_int(stmt, 2);
            if (!label) continue;

            for (int i = 0; i < batch_count; i++) {
                int output_index = batch_start + i;
                if (recordings[output_index].id != recording_id) continue;

                recording_detection_summary_t *summary = &summaries[output_index];
                summary->has_detection = true;
                if (summary->label_count < MAX_DETECTION_LABELS) {
                    detection_label_summary_t *output =
                        &summary->labels[summary->label_count];
                    safe_strcpy(output->label, label, sizeof(output->label), 0);
                    output->count = label_count;
                    summary->label_count++;
                }
                break;
            }
        }

        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            log_error("Failed to fetch recording detection summaries: %s",
                      sqlite3_errmsg(db));
            return -1;
        }
    }

    return 0;
}

int get_recording_detection_summaries(
    const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries) {
    if (!recordings || count <= 0 || !summaries) {
        return -1;
    }

    /* Page enrichment reads a private read-only WAL snapshot so the list
     * endpoint never queues behind the shared writer mutex. */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    if (sqlite3_exec(db, "BEGIN;", NULL, NULL, NULL) != SQLITE_OK) {
        log_error("Failed to begin read transaction for recording detection summaries: %s",
                  sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    int result = get_recording_detection_summaries_on_connection(
        db, recordings, count, summaries);

    if (result == 0) {
        if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            log_error("Failed to commit read transaction for recording detection summaries: %s",
                      sqlite3_errmsg(db));
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            result = -1;
        }
    } else {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    }

    db_close_readonly_connection(db);
    return result;
}
int get_recording_detection_summaries_for_cameras(
    const recording_metadata_t *recordings, int count,
    recording_detection_summary_t *summaries) {
    if (!recordings || count <= 0 || !summaries) {
        return -1;
    }

    /* Page enrichment reads a private read-only WAL snapshot so the list
     * endpoint never queues behind the shared writer mutex. */
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) {
        log_error("Database not initialized");
        return -1;
    }

    if (sqlite3_exec(db, "BEGIN;", NULL, NULL, NULL) != SQLITE_OK) {
        log_error("Failed to begin read transaction for camera detection summaries: %s",
                  sqlite3_errmsg(db));
        db_close_readonly_connection(db);
        return -1;
    }

    int result = get_recording_detection_summaries_for_cameras_on_connection(
        db, recordings, count, summaries);

    if (result == 0) {
        if (sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) {
            log_error("Failed to commit read transaction for camera detection summaries: %s",
                      sqlite3_errmsg(db));
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            result = -1;
        }
    } else {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    }

    db_close_readonly_connection(db);
    return result;
}

int get_all_unique_detection_labels(char labels[][MAX_LABEL_LENGTH], int max_labels) {
    int rc;
    sqlite3_stmt *stmt;
    int count = 0;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!labels || max_labels <= 0) {
        log_error("Invalid parameters for get_all_unique_detection_labels");
        return -1;
    }

    memset(labels, 0, (size_t)max_labels * MAX_LABEL_LENGTH);

    pthread_mutex_lock(db_mutex);

    const char *sql =
        "SELECT DISTINCT label "
        "FROM detections "
        "WHERE label IS NOT NULL AND TRIM(label) <> '' "
        "ORDER BY label ASC "
        "LIMIT ?;";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement for get_all_unique_detection_labels: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_bind_int(stmt, 1, max_labels);

    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW && count < max_labels) {
        const char *label = (const char *)sqlite3_column_text(stmt, 0);

        if (label) {
            safe_strcpy(labels[count], label, MAX_LABEL_LENGTH, 0);
            count++;
        }
    }

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        log_error("Failed to fetch unique detection labels: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    return count;
}

/*
 * The recordings filter needs the distinct labels of every authorized
 * stream. SQLite has no loose index scan, so "SELECT DISTINCT label ...
 * WHERE stream_name IN (...)" visits every detection row of those streams
 * even though the answer is a dozen strings: seconds of I/O per request on a
 * multi-million-row table, and the UI times out. That query shape cannot
 * even use the partial (stream_name, label) index from migration 0079:
 * SQLite only admits the index when the query also carries a range term on
 * label (on 3.46 INDEXED BY reports "no query solution" without one), so it
 * fell back to a row fetch per index entry.
 *
 * Walk the index instead. Each step seeks to the smallest label above the
 * previous one for a single stream, which is one covering-index probe, so a
 * request costs O(streams x labels x log N) regardless of row count. The
 * predicate must keep the index's own WHERE clause and the range term
 * spelled out or the planner drops back to a scan.
 */
static const char UNIQUE_LABEL_STEP_SQL[] =
    "SELECT MIN(label) FROM detections "
    "WHERE stream_name = ? AND label > ? "
    "AND label IS NOT NULL AND TRIM(label) <> '';";

/* Merge one label into the ascending, de-duplicated labels[] list, keeping
 * the smallest max_labels entries. Returns the new count. */
static int merge_unique_label(char labels[][MAX_LABEL_LENGTH], int count,
                              int max_labels, const char *label) {
    /* Compare what would be stored so over-long labels de-duplicate too. */
    char stored[MAX_LABEL_LENGTH];
    safe_strcpy(stored, label, sizeof(stored), 0);
    if (stored[0] == '\0') return count;

    int insert_at = 0;
    while (insert_at < count && strcmp(labels[insert_at], stored) < 0) {
        insert_at++;
    }
    if (insert_at < count && strcmp(labels[insert_at], stored) == 0) {
        return count;
    }
    if (insert_at >= max_labels) return count;

    int move_count = count < max_labels ? count - insert_at
                                        : max_labels - insert_at - 1;
    if (move_count > 0) {
        memmove(labels[insert_at + 1], labels[insert_at],
                (size_t)move_count * MAX_LABEL_LENGTH);
    }
    safe_strcpy(labels[insert_at], stored, MAX_LABEL_LENGTH, 0);
    return count < max_labels ? count + 1 : count;
}

int get_unique_detection_labels_for_streams_on_connection(
    sqlite3 *db, const char *const *stream_names, int stream_count,
    char labels[][MAX_LABEL_LENGTH], int max_labels) {
    if (!stream_names || stream_count <= 0 || !labels || max_labels <= 0) return 0;
    if (!db) return -1;
    memset(labels, 0, (size_t)max_labels * MAX_LABEL_LENGTH);

    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, UNIQUE_LABEL_STEP_SQL, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare detection label walk: %s",
                  sqlite3_errmsg(db));
        return -1;
    }

    int count = 0;
    bool failed = false;
    /* Full text of the last label seen, so a label longer than
     * MAX_LABEL_LENGTH cannot pin the walk on its truncated prefix. */
    char *cursor = NULL;
    for (int s = 0; s < stream_count && !failed; s++) {
        const char *stream_name = stream_names[s];
        if (!stream_name || stream_name[0] == '\0') continue;
        free(cursor);
        cursor = NULL;
        /* A stream stops contributing after max_labels accepted entries.
         * Keep walking past full labels that collapse to existing truncated
         * stored labels so later distinct labels are still considered. */
        int stream_added = 0;
        while (stream_added < max_labels) {
            sqlite3_reset(stmt);
            sqlite3_clear_bindings(stmt);
            sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
            sqlite3_bind_text(stmt, 2, cursor ? cursor : "", -1,
                              SQLITE_TRANSIENT);
            rc = sqlite3_step(stmt);
            if (rc != SQLITE_ROW) {
                /* MIN() always yields exactly one row, so this is an error. */
                log_error("Detection label walk failed for stream %s: %s",
                          stream_name, sqlite3_errmsg(db));
                failed = true;
                break;
            }
            if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) break;
            const char *label = (const char *)sqlite3_column_text(stmt, 0);
            if (!label) break;
            char *next = strdup(label);
            if (!next) {
                log_error("Out of memory walking detection labels");
                failed = true;
                break;
            }
            free(cursor);
            cursor = next;
            /* Subsequent labels are lexicographically larger and cannot
             * enter an already full list once they reach its last entry. */
            if (count == max_labels &&
                strcmp(label, labels[count - 1]) >= 0) break;
            int prev_count = count;
            count = merge_unique_label(labels, count, max_labels, label);
            if (count > prev_count) stream_added++;
        }
    }
    free(cursor);
    sqlite3_finalize(stmt);
    return failed ? -1 : count;
}

int get_unique_detection_labels_for_streams(
    const char *const *stream_names, int stream_count,
    char labels[][MAX_LABEL_LENGTH], int max_labels) {
    if (!stream_names || stream_count <= 0 || !labels || max_labels <= 0) return 0;
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) return -1;
    int count = get_unique_detection_labels_for_streams_on_connection(
        db, stream_names, stream_count, labels, max_labels);
    db_close_readonly_connection(db);
    return count;
}

/* UUID and legacy branches are separate so the captured rows use the
 * existing (camera_uuid,label,...) index. Only NULL/empty captures use the
 * current stream-name lookup; supplied UUIDs are never re-resolved by name. */
int get_unique_detection_labels_for_cameras_on_connection(
    sqlite3 *db, const char *const *camera_uuids, int camera_count,
    char labels[][MAX_LABEL_LENGTH], int max_labels) {
    if (!camera_uuids || camera_count <= 0 || !labels || max_labels <= 0) return 0;
    if (!db) return -1;
    memset(labels, 0, (size_t)max_labels * MAX_LABEL_LENGTH);
    const char *queries[] = {
        "SELECT MIN(label) FROM detections WHERE camera_uuid=? AND label>? "
        "AND label IS NOT NULL AND TRIM(label)<>'';",
        "SELECT MIN(label) FROM detections WHERE stream_name=(SELECT name FROM streams WHERE camera_uuid=?) "
        "AND label>? AND label IS NOT NULL AND TRIM(label)<>'' "
        "AND (camera_uuid IS NULL OR camera_uuid='');"
    };
    int count = 0;
    for (size_t branch = 0; branch < sizeof(queries)/sizeof(queries[0]); branch++) {
        sqlite3_stmt *stmt = NULL;
        if (sqlite3_prepare_v2(db, queries[branch], -1, &stmt, NULL) != SQLITE_OK) return -1;
        for (int camera = 0; camera < camera_count; camera++) {
            if (!camera_uuids[camera] || !camera_uuids[camera][0]) continue;
            char *cursor = NULL;
            for (;;) {
                sqlite3_reset(stmt);
                sqlite3_clear_bindings(stmt);
                sqlite3_bind_text(stmt, 1, camera_uuids[camera], -1, SQLITE_STATIC);
                sqlite3_bind_text(stmt, 2, cursor ? cursor : "", -1, SQLITE_TRANSIENT);
                if (sqlite3_step(stmt) != SQLITE_ROW) {
                    free(cursor); sqlite3_finalize(stmt); return -1;
                }
                if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) break;
                const char *label = (const char *)sqlite3_column_text(stmt, 0);
                char *next = label ? strdup(label) : NULL;
                if (!next) { free(cursor); sqlite3_finalize(stmt); return -1; }
                free(cursor);
                cursor = next;
                /* Later labels in this camera are larger. They cannot enter
                 * a full result once this candidate reaches its last label. */
                if (count == max_labels &&
                    strcmp(label, labels[count - 1]) >= 0) break;
                count = merge_unique_label(labels, count, max_labels, label);
            }
            free(cursor);
        }
        sqlite3_finalize(stmt);
    }
    return count;
}

int get_unique_detection_labels_for_cameras(
    const char *const *camera_uuids, int camera_count,
    char labels[][MAX_LABEL_LENGTH], int max_labels) {
    if (!camera_uuids || camera_count <= 0 || !labels || max_labels <= 0) return 0;
    sqlite3 *db = NULL;
    if (db_open_readonly_connection(&db) != 0) return -1;
    int count = get_unique_detection_labels_for_cameras_on_connection(
        db, camera_uuids, camera_count, labels, max_labels);
    db_close_readonly_connection(db);
    return count;
}

/**
 * Update recent detections with a recording_id
 * This links detections that were stored before the recording was created to the recording.
 * Useful for detection-triggered recordings where the first detection triggers the recording.
 */
int update_detections_recording_id(const char *stream_name, uint64_t recording_id, time_t since_time) {
    int rc;
    sqlite3_stmt *stmt;

    sqlite3 *db = get_db_handle();
    pthread_mutex_t *db_mutex = get_db_mutex();

    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    if (!stream_name || recording_id == 0) {
        log_error("Invalid parameters for update_detections_recording_id");
        return -1;
    }

    pthread_mutex_lock(db_mutex);

    // Update detections where recording_id is NULL or 0 for the given stream/time range.
    // Only backfill camera_uuid for legacy NULL/empty values (or when already matching),
    // and preserve non-empty captured UUIDs to avoid cross-camera reassignment.
    const char *sql =
        "UPDATE detections "
        "SET recording_id = ?, "
        "camera_uuid = CASE "
        "  WHEN camera_uuid IS NULL OR camera_uuid = '' THEN "
        "    COALESCE((SELECT camera_uuid FROM recordings WHERE id = ?), camera_uuid) "
        "  ELSE camera_uuid "
        "END "
        "WHERE stream_name = ? AND timestamp >= ? AND (recording_id IS NULL OR recording_id = 0) "
        "AND (camera_uuid IS NULL OR camera_uuid = '' OR "
        "     camera_uuid = (SELECT camera_uuid FROM recordings WHERE id = ?));";

    rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare statement for update_detections_recording_id: %s", sqlite3_errmsg(db));
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    // Bind parameters
    sqlite3_bind_int64(stmt, 1, (sqlite3_int64)recording_id);
    sqlite3_bind_int64(stmt, 2, (sqlite3_int64)recording_id);
    sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_int64(stmt, 4, (sqlite3_int64)since_time);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)recording_id);

    rc = sqlite3_step(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to update detections with recording_id: %s", sqlite3_errmsg(db));
        sqlite3_finalize(stmt);
        pthread_mutex_unlock(db_mutex);
        return -1;
    }

    int updated = sqlite3_changes(db);

    sqlite3_finalize(stmt);
    pthread_mutex_unlock(db_mutex);

    if (updated > 0) {
        log_debug("Updated %d detections with recording_id %lu for stream %s",
                  updated, (unsigned long)recording_id, stream_name);
    }

    return updated;
}
