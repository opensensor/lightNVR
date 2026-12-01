/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#include "storage/storage_deletion.h"

#include <errno.h>
#include <dirent.h>
#include "core/config.h"
#include "video/recording_path.h"
#include <pthread.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "database/db_core.h"
#include "database/db_storage_targets.h"
#include "storage/storage_migration.h"
#include "storage/storage_s3.h"
#include "utils/strings.h"
#include "utils/uuid.h"

/* Seconds between full-ledger finalization sweeps in the worker. Deletions are
 * normally finalized by uuid right after their objects complete; the sweep
 * only recovers deletions interrupted between those two steps. */
#define STORAGE_DELETION_SWEEP_INTERVAL_SEC 60
/* Rows removed per prune transaction, bounding how long the mutex is held. */
#define STORAGE_DELETION_PRUNE_BATCH 500
/* Due objects considered per worker pass, in earliest-due order, before the
 * FIFO ordering below picks among them. Bounds the sort to a window the
 * partial index can deliver without scanning the ledger. */

typedef struct {
    int64_t id;
    char deletion[LIGHTNVR_UUID_STRING_SIZE];
    char target[LIGHTNVR_UUID_STRING_SIZE];
    char key[MAX_PATH_LENGTH];
    char upload_id[1024];
    char path[MAX_PATH_LENGTH];
    uint64_t size;
    char kind[24];
    char migration_job_uuid[LIGHTNVR_UUID_STRING_SIZE];
    char source_checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    char source_etag[192];
    bool source_identity_known;
    uint64_t source_dev, source_ino;
    int64_t source_ctime_sec, source_ctime_nsec;
    int claimed;
    int64_t lease_until;
} deletion_item_t;

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    pthread_t thread;
    int64_t id;
    int64_t lease_until;
    bool stop;
    bool started;
} deletion_heartbeat_t;

static void *renew_deletion_lease(void *argument) {
    deletion_heartbeat_t *heartbeat = argument;
    pthread_mutex_lock(&heartbeat->mutex);
    while (!heartbeat->stop) {
        struct timespec wake;
        clock_gettime(CLOCK_REALTIME, &wake);
        wake.tv_sec += 60;
        if (pthread_cond_timedwait(&heartbeat->condition, &heartbeat->mutex, &wake) != ETIMEDOUT)
            continue;
        sqlite3 *db = get_db_handle();
        pthread_mutex_t *db_mutex = get_db_mutex();
        sqlite3_stmt *statement = NULL;
        int64_t next = (int64_t)time(NULL) + 900;
        pthread_mutex_lock(db_mutex);
        int rc = sqlite3_prepare_v2(db,
            "UPDATE storage_deletion_objects SET next_attempt_at=?1,updated_at=strftime('%s','now') "
            "WHERE id=?2 AND state<>'completed' AND next_attempt_at=?3",
            -1, &statement, NULL);
        if (rc == SQLITE_OK) {
            sqlite3_bind_int64(statement, 1, next);
            sqlite3_bind_int64(statement, 2, heartbeat->id);
            sqlite3_bind_int64(statement, 3, heartbeat->lease_until);
            if (sqlite3_step(statement) == SQLITE_DONE && sqlite3_changes(db) == 1)
                heartbeat->lease_until = next;
        }
        if (statement) sqlite3_finalize(statement);
        pthread_mutex_unlock(db_mutex);
    }
    pthread_mutex_unlock(&heartbeat->mutex);
    return NULL;
}

static int start_deletion_heartbeat(deletion_heartbeat_t *heartbeat, const deletion_item_t *item) {
    memset(heartbeat, 0, sizeof(*heartbeat));
    heartbeat->id = item->id;
    heartbeat->lease_until = item->lease_until;
    if (pthread_mutex_init(&heartbeat->mutex, NULL) != 0) return -1;
    if (pthread_cond_init(&heartbeat->condition, NULL) != 0) {
        pthread_mutex_destroy(&heartbeat->mutex);
        return -1;
    }
    if (pthread_create(&heartbeat->thread, NULL, renew_deletion_lease, heartbeat) != 0) {
        pthread_cond_destroy(&heartbeat->condition);
        pthread_mutex_destroy(&heartbeat->mutex);
        return -1;
    }
    heartbeat->started = true;
    return 0;
}

static void stop_deletion_heartbeat(deletion_heartbeat_t *heartbeat, deletion_item_t *item) {
    if (!heartbeat->started) return;
    pthread_mutex_lock(&heartbeat->mutex);
    heartbeat->stop = true;
    pthread_cond_signal(&heartbeat->condition);
    pthread_mutex_unlock(&heartbeat->mutex);
    pthread_join(heartbeat->thread, NULL);
    item->lease_until = heartbeat->lease_until;
    heartbeat->started = false;
    pthread_cond_destroy(&heartbeat->condition);
    pthread_mutex_destroy(&heartbeat->mutex);
}

static int execute_id(sqlite3 *db, const char *sql, uint64_t id, const char *uuid) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
        if (uuid) sqlite3_bind_text(statement, 2, uuid, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    if (statement) sqlite3_finalize(statement);
    return result == SQLITE_DONE ? 0 : -1;
}

static int process_item(deletion_item_t *item, bool local_only, uint64_t *removed) {
    storage_target_t target;
    char path[MAX_PATH_LENGTH] = {0}, error[STORAGE_TARGET_ERROR_MAX] = {0};
    bool success = false, file_removed = false;
    deletion_heartbeat_t heartbeat;
    if (start_deletion_heartbeat(&heartbeat, item) != 0) {
        safe_strcpy(error, "Cannot start deletion lease renewal", sizeof(error), 0);
        goto persist;
    }
    if (item->target[0]) {
        if (db_storage_target_get(item->target, &target) != DB_STORAGE_TARGET_OK) {
            safe_strcpy(error, "Deletion target is unavailable", sizeof(error), 0);
        } else if (strcmp(target.target_type, "s3") == 0) {
            if (local_only) {
                stop_deletion_heartbeat(&heartbeat, item);
                return 0;
            }
            /* Do not interpret a missing bucket or configuration drift as an
             * authoritative missing object. Reads/deletes remain allowed for
             * disabled targets so disablement cannot strand their inventory. */
            if (storage_s3_probe(&target, false) == 0) {
                if (strcmp(item->kind, "abort_upload") == 0)
                    success = item->key[0] && item->upload_id[0] &&
                        storage_s3_abort_upload(&target, item->key, item->upload_id, error) == 0;
                else if (strcmp(item->kind, "verified_source") == 0)
                    success = item->source_etag[0] &&
                        storage_s3_delete_if_match(&target, item->key,
                                                   item->source_etag, error) == 0;
                else
                    success = storage_s3_abort_upload(&target, item->key, item->upload_id, error) == 0 &&
                        storage_s3_delete(&target, item->key, error) == 0;
            }
            else safe_strcpy(error, target.last_error, sizeof(error), 0);
        } else if (strcmp(item->kind, "abort_upload") == 0) {
            safe_strcpy(error, "Multipart abort target is not S3", sizeof(error), 0);
        } else if (!db_storage_target_mount_guard_active(&target)) {
            safe_strcpy(error, "Deletion target mount is absent", sizeof(error), 0);
        } else if (db_storage_target_resolve_path(item->target, item->key, path) != 0) {
            safe_strcpy(error, "Deletion object identity is invalid", sizeof(error), 0);
        }
    } else safe_strcpy(path, item->path, sizeof(path), 0);
    if (path[0]) {
        if (strcmp(item->kind, "verified_source") == 0) {
            storage_migration_job_t source = {0};
            safe_strcpy(source.uuid, item->migration_job_uuid, sizeof(source.uuid), 0);
            safe_strcpy(source.checksum, item->source_checksum, sizeof(source.checksum), 0);
            source.bytes_total = item->size;
            source.source_identity_known = item->source_identity_known;
            source.source_dev = item->source_dev;
            source.source_ino = item->source_ino;
            source.source_ctime_sec = item->source_ctime_sec;
            source.source_ctime_nsec = item->source_ctime_nsec;
            storage_migration_source_cleanup_t cleanup;
            int remove_result = storage_migration_remove_verified_source(&source, NULL, NULL,
                                                                         path, error,
                                                                         &cleanup);
            file_removed = cleanup.file_removed;
            success = remove_result == 0;
            if (cleanup.source_restored) {
                stop_deletion_heartbeat(&heartbeat, item);
                sqlite3 *db = get_db_handle();
                pthread_mutex_t *mutex = get_db_mutex();
                sqlite3_stmt *statement = NULL;
                pthread_mutex_lock(mutex);
                int update_result = sqlite3_prepare_v2(
                    db,
                    "UPDATE storage_deletion_objects "
                    "SET source_ctime_sec=?1, source_ctime_nsec=?2 "
                    "WHERE id=?3 AND deletion_uuid=?4 AND state<>'completed' "
                    "AND next_attempt_at=?5 AND source_ctime_sec=?6 "
                    "AND source_ctime_nsec=?7",
                    -1, &statement, NULL);
                if (update_result == SQLITE_OK) {
                    sqlite3_bind_int64(statement, 1, cleanup.restored_ctime_sec);
                    sqlite3_bind_int64(statement, 2, cleanup.restored_ctime_nsec);
                    sqlite3_bind_int64(statement, 3, item->id);
                    sqlite3_bind_text(statement, 4, item->deletion, -1, SQLITE_TRANSIENT);
                    sqlite3_bind_int64(statement, 5, item->lease_until);
                    sqlite3_bind_int64(statement, 6, source.source_ctime_sec);
                    sqlite3_bind_int64(statement, 7, source.source_ctime_nsec);
                    update_result = sqlite3_step(statement);
                }
                int changed = update_result == SQLITE_DONE ? sqlite3_changes(db) : 0;
                if (statement) sqlite3_finalize(statement);
                pthread_mutex_unlock(mutex);
                if (changed != 1) {
                    safe_strcpy(error, "Failed to persist refreshed source identity in deletion ledger",
                                sizeof(error), 0);
                    success = false;
                }
            }
        } else {
            struct stat info;
            if (lstat(path, &info) == 0 && !S_ISREG(info.st_mode)) {
                safe_strcpy(error, "Deletion object is not a regular file", sizeof(error), 0);
            } else if (unlink(path) == 0) success = file_removed = true;
            else if (errno == ENOENT) success = true;
            else {
                int unlink_errno = errno;
                char unlink_error[STORAGE_TARGET_ERROR_MAX];
                snprintf(unlink_error, sizeof(unlink_error), "Cannot remove recording file (errno=%d: %s)",
                    unlink_errno, strerror(unlink_errno));
                safe_strcpy(error, unlink_error, sizeof(error), 0);
            }
        }
    }
persist:
    stop_deletion_heartbeat(&heartbeat, item);
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    const char *sql = "UPDATE storage_deletion_objects SET state=?,last_error=?,"
        "attempt_count=attempt_count+1,next_attempt_at=CASE WHEN ? THEN 0 ELSE "
        "strftime('%s','now')+MIN(3600,30*(1<<MIN(attempt_count,7))) END,"
        "target_uuid=CASE WHEN ? THEN NULL ELSE target_uuid END,updated_at=strftime('%s','now') WHERE id=? AND state<>'completed' AND next_attempt_at=?;";
    int updated = 0;
    if (sqlite3_prepare_v2(db, sql, -1, &statement, NULL) == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, success ? "completed" : "retry_wait", -1, SQLITE_STATIC);
        sqlite3_bind_text(statement, 2, success ? "" : (*error ? error : "Deletion failed"), -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(statement, 3, success);
        sqlite3_bind_int(statement, 4, success);
        sqlite3_bind_int64(statement, 5, item->id);
        sqlite3_bind_int64(statement, 6, item->lease_until);
        if (sqlite3_step(statement) == SQLITE_DONE && sqlite3_changes(db) == 1) updated = 1;
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    if (updated && file_removed && removed) *removed += item->size;
    return 1;
}

static int execute_uuid(sqlite3 *db, const char *sql, const char *uuid) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        if (uuid) sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    if (statement) sqlite3_finalize(statement);
    return result == SQLITE_DONE ? 0 : -1;
}

/* Close deletions whose objects have all completed, detach their detections
 * and drop the recording rows. With a uuid only that ledger entry is inspected
 * (primary key + idx_storage_deletion_object_deletion); without one the sweep
 * walks the open entries through idx_storage_deletion_completed and the
 * pending recordings through idx_recordings_deletion_pending, so its cost
 * follows the in-flight set rather than the size of the ledger or catalog. */
static int finalize_deletions_locked(sqlite3 *db, const char *uuid) {
    static const char *const scoped[] = {
        "UPDATE storage_deletions SET completed_at=strftime('%s','now') WHERE uuid=?1 AND completed_at IS NULL "
        "AND NOT EXISTS(SELECT 1 FROM storage_deletion_objects o WHERE o.deletion_uuid=?1 AND o.state<>'completed');",
        "UPDATE detections SET recording_id=NULL WHERE recording_id IN "
        "(SELECT recording_id FROM storage_deletions WHERE uuid=?1 AND completed_at IS NOT NULL);",
        "DELETE FROM recordings WHERE deletion_pending=1 AND id IN "
        "(SELECT recording_id FROM storage_deletions WHERE uuid=?1 AND completed_at IS NOT NULL);"
    };
    static const char *const sweep[] = {
        "UPDATE storage_deletions SET completed_at=strftime('%s','now') "
        "WHERE completed_at IS NULL AND NOT EXISTS(SELECT 1 FROM storage_deletion_objects o "
        "WHERE o.deletion_uuid=storage_deletions.uuid AND o.state<>'completed');",
        "UPDATE detections SET recording_id=NULL WHERE recording_id IN "
        "(SELECT r.id FROM recordings r JOIN storage_deletions d ON d.recording_id=r.id "
        "WHERE r.deletion_pending=1 AND d.completed_at IS NOT NULL);",
        "DELETE FROM recordings WHERE deletion_pending=1 AND EXISTS(SELECT 1 FROM storage_deletions d "
        "WHERE d.recording_id=recordings.id AND d.completed_at IS NOT NULL);"
    };
    const char *const *steps = uuid ? scoped : sweep;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) return -1;
    int result = 0;
    for (size_t i = 0; result == 0 && i < 3; i++) result = execute_uuid(db, steps[i], uuid);
    if (result == 0 && sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) return 0;
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return -1;
}

#define DELETION_DUE_SELECT \
    "SELECT o.id,o.deletion_uuid,COALESCE(o.target_uuid,''),o.object_key,o.file_path,o.size_bytes,o.upload_id," \
    "o.deletion_kind,o.migration_job_uuid,o.source_checksum,o.source_identity_known," \
    "o.source_dev,o.source_ino,o.source_ctime_sec,o.source_ctime_nsec,o.source_etag " \
    "FROM storage_deletion_objects o LEFT JOIN storage_targets t ON t.uuid=o.target_uuid WHERE "
#define DELETION_DUE_FILTER \
    " AND (?2=0 OR COALESCE(t.target_type,'filesystem')='filesystem') " \
    "AND NOT EXISTS(SELECT 1 FROM storage_deletions d JOIN storage_read_leases l ON l.recording_id=d.recording_id " \
    "WHERE d.uuid=o.deletion_uuid AND l.expires_at>strftime('%s','now')) " \
    "AND NOT EXISTS(SELECT 1 FROM storage_deletions d JOIN storage_retrieval_jobs j ON j.recording_id=d.recording_id " \
    "WHERE d.uuid=o.deletion_uuid AND j.state='fetching')"

static int process_due(const char *deletion_uuid, bool local_only, uint64_t *removed) {
    /* One deletion: probe its objects through idx_storage_deletion_object_deletion.
     * Sweep: take the earliest-due window from idx_storage_deletion_object_open
     * (a partial index over open objects) and process it in next_attempt_at,id
     * order; plain ORDER BY o.id can make the planner walk the whole table. */
    static const char *const scoped = DELETION_DUE_SELECT
        "o.deletion_uuid=?1 AND o.state<>'completed' AND o.next_attempt_at<=strftime('%s','now')"
        DELETION_DUE_FILTER " ORDER BY o.id LIMIT ?3;";
    static const char *const sweep = DELETION_DUE_SELECT
        "o.state<>'completed' AND o.next_attempt_at<=strftime('%s','now')"
        DELETION_DUE_FILTER " ORDER BY o.next_attempt_at,o.id LIMIT ?3;";
    static time_t last_sweep;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    deletion_item_t items[32];
    int count = 0;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    int rc = sqlite3_prepare_v2(db, deletion_uuid ? scoped : sweep, -1, &statement, NULL);
    if (rc == SQLITE_OK) {
        if (deletion_uuid) sqlite3_bind_text(statement, 1, deletion_uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(statement, 2, local_only);
        sqlite3_bind_int(statement, 3, local_only ? 32 : 1);
        while (count < 32) {
            rc = sqlite3_step(statement);
            if (rc != SQLITE_ROW) break;
            deletion_item_t *item = &items[count++];
            memset(item, 0, sizeof(*item));
            item->id = sqlite3_column_int64(statement, 0);
            safe_strcpy(item->deletion, (const char *)sqlite3_column_text(statement, 1), sizeof(item->deletion), 0);
            safe_strcpy(item->target, (const char *)sqlite3_column_text(statement, 2), sizeof(item->target), 0);
            safe_strcpy(item->key, (const char *)sqlite3_column_text(statement, 3), sizeof(item->key), 0);
            safe_strcpy(item->path, (const char *)sqlite3_column_text(statement, 4), sizeof(item->path), 0);
            item->size = (uint64_t)sqlite3_column_int64(statement, 5);
            safe_strcpy(item->upload_id, (const char *)sqlite3_column_text(statement, 6), sizeof(item->upload_id), 0);
            safe_strcpy(item->kind, (const char *)sqlite3_column_text(statement, 7), sizeof(item->kind), 0);
            safe_strcpy(item->migration_job_uuid, (const char *)sqlite3_column_text(statement, 8),
                        sizeof(item->migration_job_uuid), 0);
            safe_strcpy(item->source_checksum, (const char *)sqlite3_column_text(statement, 9),
                        sizeof(item->source_checksum), 0);
            item->source_identity_known = sqlite3_column_int(statement, 10) != 0;
            item->source_dev = (uint64_t)sqlite3_column_int64(statement, 11);
            item->source_ino = (uint64_t)sqlite3_column_int64(statement, 12);
            item->source_ctime_sec = sqlite3_column_int64(statement, 13);
            item->source_ctime_nsec = sqlite3_column_int64(statement, 14);
            safe_strcpy(item->source_etag, (const char *)sqlite3_column_text(statement, 15),
                        sizeof(item->source_etag), 0);
            item->claimed = 0;
        }
        if (count == 32) rc = sqlite3_step(statement);
    }
    if (statement) sqlite3_finalize(statement);
    if (rc != SQLITE_DONE) {
        pthread_mutex_unlock(mutex);
        return -1;
    }
    int claimed_count = 0;
    pthread_mutex_unlock(mutex);
    for (int i = 0; i < count; i++) {
        sqlite3_stmt *claim_stmt = NULL;
        static const char *const claim_sql =
            "UPDATE storage_deletion_objects SET next_attempt_at=?3,"
            "updated_at=strftime('%s','now') "
            "WHERE id=?1 AND state<>'completed' AND "
            "next_attempt_at<=strftime('%s','now')"
            " AND EXISTS (SELECT 1 FROM storage_deletion_objects o "
            "LEFT JOIN storage_targets t ON t.uuid=o.target_uuid WHERE o.id=?1"
            DELETION_DUE_FILTER ");";
        pthread_mutex_lock(mutex);
        if (sqlite3_prepare_v2(db, claim_sql, -1, &claim_stmt, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(claim_stmt, 1, items[i].id);
            sqlite3_bind_int(claim_stmt, 2, local_only);
            items[i].lease_until = (int64_t)time(NULL) + 900;
            sqlite3_bind_int64(claim_stmt, 3, items[i].lease_until);
            if (sqlite3_step(claim_stmt) == SQLITE_DONE && sqlite3_changes(db) == 1) {
                items[i].claimed = 1;
                claimed_count++;
            }
        }
        if (claim_stmt) sqlite3_finalize(claim_stmt);
        pthread_mutex_unlock(mutex);
        if (!items[i].claimed) continue;
        process_item(&items[i], local_only, removed);
    }
    pthread_mutex_lock(mutex);
    if (deletion_uuid) {
        finalize_deletions_locked(db, deletion_uuid);
    } else {
        for (int i = 0; i < count; i++) {
            if (!items[i].claimed) continue;
            int seen = 0;
            for (int j = 0; j < i && !seen; j++) {
                if (!items[j].claimed) continue;
                seen = strcmp(items[j].deletion, items[i].deletion) == 0;
            }
            if (!seen) finalize_deletions_locked(db, items[i].deletion);
        }
        time_t now = time(NULL);
        if (now - last_sweep >= STORAGE_DELETION_SWEEP_INTERVAL_SEC) {
            last_sweep = now;
            finalize_deletions_locked(db, NULL);
        }
    }
    pthread_mutex_unlock(mutex);
    return claimed_count;
}

static bool recovery_read_only(void) {
    const char *value = getenv("LIGHTNVR_STORAGE_READ_ONLY");
    return value && !strcmp(value, "1");
}
int storage_deletion_process_one(void) { return recovery_read_only() ? 0 : process_due(NULL, false, NULL); }

int storage_deletion_finalize_all(void) {
    if (recovery_read_only()) return 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    pthread_mutex_lock(mutex);
    int result = finalize_deletions_locked(db, NULL);
    pthread_mutex_unlock(mutex);
    return result;
}

/* Remove one batch of finished ledger entries. Both statements select the same
 * rows (same ordered window, one transaction, and the first touches only the
 * child table), so objects are removed explicitly even when the connection has
 * foreign-key enforcement off; with it on, the cascade finds nothing left. */
static int prune_batch_locked(sqlite3 *db, int64_t cutoff, int limit) {
    static const char *const steps[] = {
        "DELETE FROM storage_deletion_objects WHERE deletion_uuid IN (SELECT uuid FROM storage_deletions "
        "WHERE completed_at IS NOT NULL AND completed_at<?1 ORDER BY completed_at,rowid LIMIT ?2);",
        "DELETE FROM storage_deletions WHERE rowid IN (SELECT rowid FROM storage_deletions "
        "WHERE completed_at IS NOT NULL AND completed_at<?1 ORDER BY completed_at,rowid LIMIT ?2);"
    };
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) return -1;
    int pruned = 0;
    for (size_t i = 0; pruned >= 0 && i < 2; i++) {
        sqlite3_stmt *statement = NULL;
        int result = sqlite3_prepare_v2(db, steps[i], -1, &statement, NULL);
        if (result == SQLITE_OK) {
            sqlite3_bind_int64(statement, 1, (sqlite3_int64)cutoff);
            sqlite3_bind_int(statement, 2, limit);
            result = sqlite3_step(statement);
        }
        if (statement) sqlite3_finalize(statement);
        pruned = result == SQLITE_DONE ? sqlite3_changes(db) : -1;
    }
    if (pruned >= 0 && sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK) return pruned;
    sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    return -1;
}

int storage_deletion_prune_completed(int older_than_days, int max_rows) {
    if (recovery_read_only()) return 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    if (older_than_days <= 0) older_than_days = STORAGE_DELETION_PRUNE_DEFAULT_DAYS;
    if (max_rows <= 0) max_rows = STORAGE_DELETION_PRUNE_DEFAULT_ROWS;
    int64_t cutoff = (int64_t)time(NULL) - (int64_t)older_than_days * 86400;
    int pruned = 0;
    while (pruned < max_rows) {
        int limit = max_rows - pruned;
        if (limit > STORAGE_DELETION_PRUNE_BATCH) limit = STORAGE_DELETION_PRUNE_BATCH;
        pthread_mutex_lock(mutex);
        int batch = prune_batch_locked(db, cutoff, limit);
        pthread_mutex_unlock(mutex);
        if (batch < 0) return pruned ? pruned : -1;
        pruned += batch;
        if (batch < limit) break;
    }
    return pruned;
}

static int inventory_path(sqlite3 *db, const char *uuid, const char *path) {
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, "INSERT INTO storage_deletion_objects(deletion_uuid,file_path) VALUES(?,?);", -1, &stmt, NULL);
    if (rc == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, path, -1, SQLITE_TRANSIENT);
        rc = sqlite3_step(stmt);
    }
    if (stmt) sqlite3_finalize(stmt);
    return rc == SQLITE_DONE ? 0 : -1;
}

#define DERIVATIVE_PATHS_MAX 32

typedef struct {
    int count;
    char paths[DERIVATIVE_PATHS_MAX][MAX_PATH_LENGTH];
} derivative_paths_t;

static void derivative_add(derivative_paths_t *out, const char *path) {
    /* Beyond the cap the caller's post-deletion sweep removes the rest. */
    if (out->count >= DERIVATIVE_PATHS_MAX) return;
    safe_strcpy(out->paths[out->count++], path, MAX_PATH_LENGTH, 0);
}

/*
 * Probe the filesystem for a recording's derivatives (thumbnails, transcode
 * cache, investigation stills) before the ledger transaction opens. Journal
 * only derivatives that exist: a recording without any then costs one ledger
 * row and one unlink instead of five. These access() and readdir() calls
 * used to run inside BEGIN IMMEDIATE while holding the global database
 * mutex, so a slow volume stalled every API request for the length of each
 * deletion. Derivatives a still-running consumer writes after this point are
 * removed by the caller's post-deletion cleanup (storage_manager).
 */
static int collect_derivatives(uint64_t id, derivative_paths_t *out) {
    char path[MAX_PATH_LENGTH], directory[MAX_PATH_LENGTH];
    out->count = 0;
    for (int i = 0; i < 3; i++) {
        int n = snprintf(path, sizeof(path), "%s/thumbnails/%llu_%d.jpg", g_config.storage_path, (unsigned long long)id, i);
        if (n < 0 || n >= (int)sizeof(path)) return -1;
        if (access(path, F_OK) == 0) derivative_add(out, path);
        else if (errno != ENOENT) return -1;
    }
    if (!build_recording_transcode_cache_path(g_config.storage_path, id, path, sizeof(path))) {
        if (access(path, F_OK) == 0) derivative_add(out, path);
        else if (errno != ENOENT) return -1;
    }
    int n = snprintf(directory, sizeof(directory), "%s/thumbnails/investigation/%llu", g_config.storage_path, (unsigned long long)id);
    if (n < 0 || n >= (int)sizeof(directory)) return -1;
    DIR *dir = opendir(directory);
    if (!dir) return errno == ENOENT ? 0 : -1;
    int result = 0;
    struct dirent *entry;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) result = -1;
            break;
        }
        size_t digits = strspn(entry->d_name, "0123456789");
        if (!digits || strcmp(entry->d_name + digits, ".jpg")) continue;
        if (out->count >= DERIVATIVE_PATHS_MAX) break;
        n = snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
        if (n < 0 || n >= (int)sizeof(path)) { result = -1; break; }
        derivative_add(out, path);
    }
    closedir(dir);
    return result;
}

static int inventory_derivatives(sqlite3 *db, const char *uuid, const derivative_paths_t *paths) {
    for (int i = 0; i < paths->count; i++) {
        if (inventory_path(db, uuid, paths->paths[i])) return -1;
    }
    return 0;
}

static int recording_delete(uint64_t id, const char *reason, uint64_t *removed,
                            bool require_policy_expiry, int64_t age_cutoff,
                            bool stale_incomplete, bool require_archive_budget) {
    if (recovery_read_only()) return -1;
    if (removed) *removed = 0;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex || !id) return -1;
    char uuid[LIGHTNVR_UUID_STRING_SIZE];
    if (lightnvr_uuid_generate_v4(uuid)) return -1;
    derivative_paths_t derivatives;
    if (collect_derivatives(id, &derivatives) != 0) return -1;
    pthread_mutex_lock(mutex);
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) {
        pthread_mutex_unlock(mutex);
        return -1;
    }
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, "SELECT protected,EXISTS(SELECT 1 FROM storage_migration_jobs "
        "WHERE recording_id=?1 AND state IN('copying','verifying','committing')),deletion_pending,is_complete,"
        "EXISTS(SELECT 1 FROM storage_recording_copies WHERE recording_id=?1) "
        "FROM recordings WHERE id=?1;",
        -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
        result = sqlite3_step(statement);
    }
    /* Check inside the deletion transaction: an ID selected from the live
     * recordings list must never remove a file the recorder is writing. Startup
     * reconciliation is the one caller that targets incomplete rows, and it
     * must not take archived copies with a row whose local media is gone. */
    bool blocked = result == SQLITE_ROW && (sqlite3_column_int(statement, 0) ||
        sqlite3_column_int(statement, 1) ||
        (stale_incomplete ? (sqlite3_column_int(statement, 3) || sqlite3_column_int(statement, 4))
                          : !sqlite3_column_int(statement, 3)));
    bool pending = result == SQLITE_ROW && sqlite3_column_int(statement, 2);
    if (statement) sqlite3_finalize(statement);
    if (blocked || pending || result != SQLITE_ROW) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
        pthread_mutex_unlock(mutex);
        return blocked ? -2 : (pending ? 1 : (result == SQLITE_DONE ? 0 : -1));
    }
    if (age_cutoff) {
        statement = NULL;
        result = sqlite3_prepare_v2(db,
            "SELECT 1 FROM recordings r LEFT JOIN storage_recording_policies p ON p.recording_id=r.id "
            "WHERE " STORAGE_LEGACY_EXPIRY_PREDICATE " AND r.id=?2;", -1, &statement, NULL);
        if (result == SQLITE_OK) {
            sqlite3_bind_int64(statement, 1, age_cutoff);
            sqlite3_bind_int64(statement, 2, (sqlite3_int64)id);
            result = sqlite3_step(statement);
        }
        if (statement) sqlite3_finalize(statement);
        if (result != SQLITE_ROW) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(mutex);
            return result == SQLITE_DONE ? -2 : -1;
        }
    }
    if (require_policy_expiry) {
        /* Keep this predicate consistent with db_storage_lifecycle_expire. A
         * policy application or override edit may occur after candidate selection. */
        statement = NULL;
        result = sqlite3_prepare_v2(db,
            "SELECT 1 FROM recordings r JOIN storage_recording_policies p ON p.recording_id=r.id "
            "WHERE r.id=? AND r.is_complete=1 AND COALESCE(r.retention_override_days,-1)<>0 AND "
            "(p.minimum_retention_days=0 OR r.start_time<strftime('%s','now')-p.minimum_retention_days*86400) AND "
            "((r.retention_override_days>0 AND r.start_time<strftime('%s','now')-r.retention_override_days*86400) OR "
            "(COALESCE(r.retention_override_days,-1)<0 AND p.maximum_retention_days>0 AND "
            "r.start_time<strftime('%s','now')-p.maximum_retention_days*86400));", -1, &statement, NULL);
        if (result == SQLITE_OK) {
            sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
            result = sqlite3_step(statement);
        }
        if (statement) sqlite3_finalize(statement);
        if (result != SQLITE_ROW) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(mutex);
            return result == SQLITE_DONE ? -2 : -1;
        }
    }
    if (require_archive_budget) {
        /* Candidate selection happens on a separate snapshot. Recheck under
         * the deletion transaction so policy edits and queued deletions cannot
         * turn a previously eligible recording into an excess deletion. */
        statement = NULL;
        result = sqlite3_prepare_v2(db,
            "SELECT 1 FROM recordings r JOIN storage_targets t "
            "ON t.uuid=r.storage_target_uuid "
            "LEFT JOIN storage_policy_versions v ON v.uuid=r.storage_policy_uuid "
            "AND v.revision=r.storage_policy_version "
            "LEFT JOIN storage_policies p ON p.uuid=COALESCE(r.storage_policy_uuid,"
            "substr(r.placement_reason,instr(r.placement_reason,':')+1)) "
            "AND v.uuid IS NULL "
            "WHERE r.id=? AND t.target_type='s3' AND t.enabled=1 "
            "AND t.archive_budget_bytes>0 AND t.recording_bytes-"
            "COALESCE((SELECT SUM(size_bytes) FROM recordings "
            "WHERE storage_target_uuid=t.uuid AND deletion_pending=1),0)>t.archive_budget_bytes "
            "AND r.deletion_pending=0 AND r.protected=0 "
            "AND (COALESCE(r.retention_override_days,-1)<0 OR "
            "(r.retention_override_days>0 AND r.start_time<"
            "strftime('%s','now')-r.retention_override_days*86400)) "
            "AND r.start_time<strftime('%s','now')-"
            "COALESCE(v.minimum_retention_days,p.minimum_retention_days,0)*86400 "
            "AND NOT EXISTS(SELECT 1 FROM storage_recording_copies c "
            "WHERE c.recording_id=r.id);", -1, &statement, NULL);
        if (result == SQLITE_OK) {
            sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
            result = sqlite3_step(statement);
        }
        if (statement) sqlite3_finalize(statement);
        if (result != SQLITE_ROW) {
            sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
            pthread_mutex_unlock(mutex);
            return result == SQLITE_DONE ? -2 : -1;
        }
    }
    result = SQLITE_OK;
    statement = NULL;
    if (result == SQLITE_OK) result = sqlite3_prepare_v2(db,
        "INSERT INTO storage_deletions(uuid,recording_id,camera_uuid,stream_name,reason) "
        "SELECT ?2,id,COALESCE(camera_uuid,''),stream_name,?3 FROM recordings WHERE id=?1;", -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
        sqlite3_bind_text(statement, 2, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 3, reason ? reason : "recording deletion", -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    if (statement) sqlite3_finalize(statement);
    const char *inventory[] = {
        "INSERT INTO storage_deletion_objects(deletion_uuid,target_uuid,object_key,file_path,size_bytes) "
        "SELECT ?2,storage_target_uuid,COALESCE(object_key,''),file_path,MAX(size_bytes,0) FROM recordings "
        "WHERE id=?1 AND (file_path<>'' OR storage_target_uuid IS NOT NULL);",
        "INSERT INTO storage_deletion_objects(deletion_uuid,target_uuid,object_key,size_bytes) "
        "SELECT ?2,target_uuid,object_key,size_bytes FROM storage_recording_copies WHERE recording_id=?1;",
        "INSERT INTO storage_deletion_objects(deletion_uuid,target_uuid,object_key,size_bytes,"
        "deletion_kind,migration_job_uuid,source_checksum,source_identity_known,source_dev,"
        "source_ino,source_ctime_sec,source_ctime_nsec,source_etag) "
        "SELECT ?2,j.source_target_uuid,j.source_object_key,j.bytes_total,"
        "'verified_source',"
        "j.uuid,j.checksum,j.source_identity_known,j.source_dev,j.source_ino,"
        "j.source_ctime_sec,j.source_ctime_nsec,j.source_etag FROM storage_migration_jobs j "
        "JOIN storage_targets t ON t.uuid=j.source_target_uuid "
        "WHERE j.recording_id=?1 AND j.state='cleanup_pending';",
        "INSERT INTO storage_deletion_objects(deletion_uuid,target_uuid,object_key,upload_id,deletion_kind) "
        "SELECT ?2,j.destination_target_uuid,j.destination_object_key,j.upload_id,'abort_upload' "
        "FROM storage_migration_jobs j JOIN storage_targets t ON t.uuid=j.destination_target_uuid "
        "WHERE j.recording_id=?1 AND j.state NOT IN('completed','cleanup_pending') "
        "AND t.target_type='s3' AND j.upload_id<>'';",
        "INSERT INTO storage_deletion_objects(deletion_uuid,file_path,size_bytes) "
        "SELECT ?2,file_path,size_bytes FROM storage_retrieval_jobs WHERE recording_id=?1;",
        "UPDATE storage_migration_jobs SET cancel_requested=1,state='cancelled' WHERE recording_id=?1 "
        "AND state NOT IN('completed','cleanup_pending');",
        "UPDATE recordings SET deletion_pending=1 WHERE id=?1;"
    };
    for (size_t i = 0; result == SQLITE_DONE && i < sizeof(inventory) / sizeof(inventory[0]); i++)
        if (execute_id(db, inventory[i], id, i < 5 ? uuid : NULL)) result = SQLITE_ERROR;
    if (result == SQLITE_DONE && inventory_derivatives(db, uuid, &derivatives)) result = SQLITE_ERROR;
    bool committed = result == SQLITE_DONE && sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL) == SQLITE_OK;
    if (!committed) sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    pthread_mutex_unlock(mutex);
    if (!committed) return -1;
    /* Preserve synchronous local reclamation for the pressure controller. Remote
     * work is handled by the background worker and remains in the journal. Only
     * this deletion's ledger entry is inspected and finalized here. */
    process_due(uuid, true, removed);
    pthread_mutex_lock(mutex);
    statement = NULL;
    int pending_status = -1;
    if (sqlite3_prepare_v2(db, "SELECT 1 FROM recordings WHERE id=?;", -1, &statement, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(statement, 1, (sqlite3_int64)id);
        int step_result = sqlite3_step(statement);
        if (step_result == SQLITE_ROW) pending_status = 1;
        else if (step_result == SQLITE_DONE) pending_status = 0;
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    return pending_status;
}

int storage_recording_delete(uint64_t id, const char *reason, uint64_t *removed) {
    return recording_delete(id, reason, removed, false, 0, false, false);
}

int storage_recording_delete_archive_budget(uint64_t id) {
    return recording_delete(id, "archive budget", NULL, false, 0, false, true);
}

int storage_recording_expire_policy(uint64_t id) {
    return recording_delete(id, "policy expiry", NULL, true, 0, false, false);
}

int storage_recording_expire_age(uint64_t id, int64_t cutoff) {
    if (!cutoff) return -2;
    return recording_delete(id, "legacy age retention", NULL, false, cutoff, false, false);
}

int storage_recording_delete_stale_incomplete(uint64_t id) {
    return recording_delete(id, "stale incomplete recording", NULL, false, 0, true, false);
}
