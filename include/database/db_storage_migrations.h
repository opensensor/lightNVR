/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_DB_STORAGE_MIGRATIONS_H
#define LIGHTNVR_DB_STORAGE_MIGRATIONS_H

#include <stdbool.h>
#include <stdint.h>

#include "database/db_storage_targets.h"

#define STORAGE_MIGRATION_STATE_MAX 24
#define STORAGE_MIGRATION_CHECKSUM_MAX 65
#define STORAGE_MIGRATION_ERROR_MAX 256
#define STORAGE_MIGRATION_OPERATION_MAX 8
#define STORAGE_MIGRATION_MAX_VISIBLE 256

typedef struct {
    char uuid[LIGHTNVR_UUID_STRING_SIZE];
    uint64_t recording_id;
    int64_t owner_user_id;
    char operation[STORAGE_MIGRATION_OPERATION_MAX];
    char source_target_uuid[LIGHTNVR_UUID_STRING_SIZE];
    char source_object_key[STORAGE_TARGET_OBJECT_KEY_MAX];
    char destination_target_uuid[LIGHTNVR_UUID_STRING_SIZE];
    char destination_object_key[STORAGE_TARGET_OBJECT_KEY_MAX];
    char state[STORAGE_MIGRATION_STATE_MAX];
    char checksum[STORAGE_MIGRATION_CHECKSUM_MAX];
    uint64_t bytes_total;
    uint64_t bytes_copied;
    int attempt_count;
    int max_attempts;
    int64_t next_attempt_at;
    char last_error[STORAGE_MIGRATION_ERROR_MAX];
    bool cancel_requested;
    uint64_t bandwidth_limit_bps;
    int window_start_minute;
    int window_end_minute;
    int64_t revision;
    int64_t created_at;
    int64_t updated_at;
    int64_t started_at;
    int64_t completed_at;
    bool source_identity_known;
    uint64_t source_dev;
    uint64_t source_ino;
    int64_t source_ctime_sec;
    int64_t source_ctime_nsec;
    char source_etag[192];
    bool destination_identity_known;
    uint64_t destination_dev;
    uint64_t destination_ino;
    int64_t destination_ctime_sec;
    int64_t destination_ctime_nsec;
    char staging_path[MAX_PATH_LENGTH];
    uint64_t staging_dev;
    uint64_t staging_ino;
} storage_migration_job_t;

typedef enum {
    DB_STORAGE_MIGRATION_OK = 0,
    DB_STORAGE_MIGRATION_NOT_FOUND = -1,
    DB_STORAGE_MIGRATION_CONFLICT = -2,
    DB_STORAGE_MIGRATION_INVALID = -3,
    DB_STORAGE_MIGRATION_SOURCE_INCOMPLETE = -4,
    DB_STORAGE_MIGRATION_TARGET_UNAVAILABLE = -5,
    DB_STORAGE_MIGRATION_SOURCE_CHANGED = -6,
    DB_STORAGE_MIGRATION_ERROR = -7
} db_storage_migration_result_t;

db_storage_migration_result_t db_storage_migration_create(
    uint64_t recording_id, const char *destination_target_uuid,
    int64_t owner_user_id, storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_create_operation(
    uint64_t recording_id, const char *destination_target_uuid,
    const char *operation, int64_t owner_user_id,
    storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_get(
    const char *uuid, storage_migration_job_t *job);
int db_storage_migration_list(storage_migration_job_t *jobs, int max_count);

/* Claim one queued, retry-due, or cleanup-due job. Returns 1, 0, or -1. */
int db_storage_migration_claim_due(storage_migration_job_t *job);
/* Reclaim an interrupted transfer only while holding the exclusive worker
 * lifecycle lock; active transfers must never enter this query. */
int db_storage_migration_claim_interrupted(storage_migration_job_t *job);
/* Capture a move source once; retries must keep the original inode identity. */
db_storage_migration_result_t db_storage_migration_bind_source_identity(
    const char *uuid, uint64_t dev, uint64_t ino,
    int64_t ctime_sec, int64_t ctime_nsec, storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_bind_source_etag(
    const char *uuid, const char *etag, storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_bind_staging(
    const char *uuid, const char *path, uint64_t dev, uint64_t ino);
db_storage_migration_result_t db_storage_migration_clear_staging(const char *uuid,
    const char *path, uint64_t dev, uint64_t ino);
/* Lexical resume point for bounded scans of pre-job-scoped reclaim directories. */
db_storage_migration_result_t db_storage_migration_legacy_scan_cursor(
    const storage_migration_job_t *job, const char *next, char cursor[64]);
/* Refresh ctime only after the same source inode was safely restored. */
db_storage_migration_result_t db_storage_migration_refresh_source_ctime(
    const storage_migration_job_t *job, int64_t ctime_sec, int64_t ctime_nsec);
db_storage_migration_result_t db_storage_migration_update_progress(
    const char *uuid, const char *state, uint64_t bytes_copied,
    uint64_t bytes_total);
db_storage_migration_result_t db_storage_migration_record_failure(
    const storage_migration_job_t *job, const char *error, bool retryable);
/* Return a claimed job to waiting without spending an attempt on source staging. */
db_storage_migration_result_t db_storage_migration_defer_source(const char *uuid);

/*
 * Atomically point the recording at the verified destination and advance the
 * job to cleanup_pending. The source identity is compared as a CAS guard.
 */
db_storage_migration_result_t db_storage_migration_commit_location(
    const storage_migration_job_t *job, const char *destination_path,
    const char *checksum);
db_storage_migration_result_t db_storage_migration_complete_cleanup(
    const char *uuid);
db_storage_migration_result_t db_storage_migration_defer_cleanup(
    const storage_migration_job_t *job, const char *error);

db_storage_migration_result_t db_storage_migration_commit_copy(
    const storage_migration_job_t *job, const char *checksum);
db_storage_migration_result_t db_storage_migration_request_cancel(
    const char *uuid, storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_mark_cancelled(
    const char *uuid, storage_migration_job_t *job);
db_storage_migration_result_t db_storage_migration_retry(
    const char *uuid, storage_migration_job_t *job);
bool db_storage_migration_cancel_requested(const char *uuid);

#endif /* LIGHTNVR_DB_STORAGE_MIGRATIONS_H */
