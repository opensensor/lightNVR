#define _POSIX_C_SOURCE 200809L

#include <sqlite3.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <unistd.h>

#include "core/path_utils.h"
#include "database/db_core.h"
#include "database/db_recordings.h"
#include "database/db_storage_migrations.h"
#include "database/db_storage_targets.h"
#include "storage/storage_migration.h"
#include "storage/storage_source.h"
#include "unity.h"
#include "utils/strings.h"

static char test_db_root[] = "/tmp/lightnvr_unit_storage_migration-XXXXXX";
static char test_db_path[MAX_PATH_LENGTH];

static char source_root[] = "/tmp/lightnvr-migration-source-XXXXXX";
static char destination_root[] = "/tmp/lightnvr-migration-destination-XXXXXX";
static char source_uuid[LIGHTNVR_UUID_STRING_SIZE];
static char destination_uuid[LIGHTNVR_UUID_STRING_SIZE];
static char source_path[MAX_PATH_LENGTH];
static char destination_path[MAX_PATH_LENGTH];
static int worker_lock_fd = -1;
static char worker_lock_path[MAX_PATH_LENGTH];
static bool shrink_budget_before_insert;
static int budget_change_result;
static enum { NO_PREPARE_FAULT, SOURCE_ETAG_PREPARE_FAULT,
              RETRY_UPDATE_PREPARE_FAULT, JOB_LOOKUP_PREPARE_FAULT,
              STAGING_UPDATE_PREPARE_FAULT, COPY_SOURCE_PREPARE_FAULT,
              MARK_CANCELLED_PREPARE_FAULT } prepare_fault;

int __real_sqlite3_prepare_v2(sqlite3 *, const char *, int, sqlite3_stmt **, const char **);

int __wrap_sqlite3_prepare_v2(sqlite3 *db, const char *sql, int length,
                              sqlite3_stmt **statement, const char **tail) {
    bool fail = (prepare_fault == SOURCE_ETAG_PREPARE_FAULT &&
                 strncmp(sql, "UPDATE storage_migration_jobs SET source_etag=", 46) == 0) ||
                (prepare_fault == RETRY_UPDATE_PREPARE_FAULT &&
                 strncmp(sql, "UPDATE storage_migration_jobs SET state='queued'", 48) == 0) ||
                (prepare_fault == JOB_LOOKUP_PREPARE_FAULT &&
                 strstr(sql, "FROM storage_migration_jobs j WHERE j.uuid=? LIMIT 1;") != NULL) ||
                (prepare_fault == STAGING_UPDATE_PREPARE_FAULT &&
                 strstr(sql, "UPDATE storage_migration_jobs SET staging_path=") != NULL) ||
                (prepare_fault == COPY_SOURCE_PREPARE_FAULT &&
                 strstr(sql, "SELECT count(*) FROM recordings WHERE id=? AND is_complete=1") != NULL) ||
                (prepare_fault == MARK_CANCELLED_PREPARE_FAULT &&
                 strstr(sql, "UPDATE storage_migration_jobs SET state='cancelled'") != NULL);
    if (fail) {
        prepare_fault = NO_PREPARE_FAULT;
        *statement = NULL;
        return SQLITE_IOERR;
    }
    if (shrink_budget_before_insert &&
        strncmp(sql, "INSERT INTO storage_migration_jobs(", 34) == 0) {
        shrink_budget_before_insert = false;
        char update[256];
        snprintf(update, sizeof(update),
                 "UPDATE storage_targets SET archive_budget_bytes=1 WHERE uuid='%s';",
                 destination_uuid);
        budget_change_result = sqlite3_exec(db, update, NULL, NULL, NULL);
    }
    return __real_sqlite3_prepare_v2(db, sql, length, statement, tail);
}

static void write_payload(const char *path, const char *payload) {
    TEST_ASSERT_EQUAL_INT(0, ensure_path(path));
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    size_t length = strlen(payload);
    TEST_ASSERT_EQUAL_size_t(length, fwrite(payload, 1, length, file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
}

static void assert_file_equals_payload(const char *path, const char *payload) {
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);

    TEST_ASSERT_EQUAL_INT(0, fseek(file, 0, SEEK_END));
    long size = ftell(file);
    TEST_ASSERT_TRUE(size >= 0);
    TEST_ASSERT_EQUAL_INT(0, fseek(file, 0, SEEK_SET));

    size_t payload_len = strlen(payload);
    TEST_ASSERT_EQUAL_size_t(payload_len, (size_t)size);

    char buffer[1024];
    TEST_ASSERT_TRUE(payload_len < sizeof(buffer));
    TEST_ASSERT_EQUAL_size_t(payload_len, fread(buffer, 1, payload_len, file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));

    TEST_ASSERT_EQUAL_MEMORY(payload, buffer, payload_len);
}

static uint64_t add_complete_recording(const char *payload) {
    write_payload(source_path, payload);
    recording_metadata_t recording;
    memset(&recording, 0, sizeof(recording));
    safe_strcpy(recording.stream_name, "migration-camera",
                sizeof(recording.stream_name), 0);
    safe_strcpy(recording.camera_uuid,
                "11111111-1111-4111-8111-111111111111",
                sizeof(recording.camera_uuid), 0);
    safe_strcpy(recording.file_path, source_path,
                sizeof(recording.file_path), 0);
    safe_strcpy(recording.storage_target_uuid, source_uuid,
                sizeof(recording.storage_target_uuid), 0);
    safe_strcpy(recording.object_key, "camera/clip.mp4",
                sizeof(recording.object_key), 0);
    safe_strcpy(recording.placement_reason, "test",
                sizeof(recording.placement_reason), 0);
    safe_strcpy(recording.codec, "h264", sizeof(recording.codec), 0);
    safe_strcpy(recording.trigger_type, "continuous",
                sizeof(recording.trigger_type), 0);
    recording.start_time = 100;
    recording.end_time = 200;
    recording.size_bytes = strlen(payload);
    recording.width = 1920;
    recording.height = 1080;
    recording.fps = 30;
    recording.is_complete = true;
    recording.retention_override_days = -1;
    recording.retention_tier = RETENTION_TIER_STANDARD;
    recording.disk_pressure_eligible = true;
    recording.schedule_restricted = 0;
    uint64_t id = add_recording_metadata(&recording);
    TEST_ASSERT_NOT_EQUAL_UINT64(0, id);
    return id;
}

static void configure_targets(void) {
    TEST_ASSERT_EQUAL_INT(
        0, db_storage_target_bootstrap_default(source_root, source_uuid));
    storage_target_t source;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_TARGET_OK,
        db_storage_target_probe(source_uuid, true, &source));

    storage_target_t destination;
    memset(&destination, 0, sizeof(destination));
    safe_strcpy(destination.name, "Migration destination",
                sizeof(destination.name), 0);
    safe_strcpy(destination.target_type, "filesystem",
                sizeof(destination.target_type), 0);
    safe_strcpy(destination.root_path, destination_root,
                sizeof(destination.root_path), 0);
    safe_strcpy(destination.storage_class, "warm",
                sizeof(destination.storage_class), 0);
    destination.enabled = true;
    destination.high_watermark_pct = 90.0;
    destination.low_watermark_pct = 80.0;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK,
                          db_storage_target_create(&destination));
    safe_strcpy(destination_uuid, destination.uuid,
                sizeof(destination_uuid), 0);
}

void setUp(void) {
    prepare_fault = NO_PREPARE_FAULT;
    shrink_budget_before_insert = false;
    budget_change_result = SQLITE_OK;
    worker_lock_fd = -1;
    worker_lock_path[0] = '\0';
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(
        db, "DELETE FROM storage_migration_jobs;DELETE FROM detections;"
            "DELETE FROM recordings;DELETE FROM storage_targets;",
        NULL, NULL, NULL));
    unlink(source_path);
    unlink(destination_path);
    configure_targets();
}

void tearDown(void) {
    if (worker_lock_fd >= 0) {
        (void)flock(worker_lock_fd, LOCK_UN);
        (void)close(worker_lock_fd);
        worker_lock_fd = -1;
    }
    if (worker_lock_path[0]) {
        (void)unlink(worker_lock_path);
        worker_lock_path[0] = '\0';
    }
    unlink(source_path);
    unlink(destination_path);
}

void test_verified_move_commits_location_then_removes_source(void) {
    const char *payload = "durable migration payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);

    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), job.bytes_copied);
    TEST_ASSERT_EQUAL_size_t(64, strlen(job.checksum));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, access(destination_path, R_OK));
    assert_file_equals_payload(destination_path, payload);
    TEST_ASSERT_EQUAL_STRING(
        "08422dd2358b206313c3545acd2bafe4374f5975a4898265880d42ecd889a111",
        job.checksum);

    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(
        0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_STRING(destination_uuid,
                             recording.storage_target_uuid);
    TEST_ASSERT_EQUAL_STRING(destination_path, recording.file_path);

    storage_target_t source;
    storage_target_t destination;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK,
                          db_storage_target_get(source_uuid, &source));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK,
                          db_storage_target_get(destination_uuid,
                                                &destination));
    TEST_ASSERT_EQUAL_UINT64(0, source.recording_count);
    TEST_ASSERT_EQUAL_UINT64(1, destination.recording_count);
}

void test_move_reconciles_stale_recording_size_at_commit(void) {
    const char *payload = "verified payload larger than its catalog size";
    uint64_t recording_id = add_complete_recording(payload);
    char sql[160];
    TEST_ASSERT_TRUE(snprintf(sql, sizeof(sql),
        "UPDATE recordings SET size_bytes=1 WHERE id=%llu;",
        (unsigned long long)recording_id) < (int)sizeof(sql));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_UINT64(1, job.bytes_total);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), job.bytes_total);
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), recording.size_bytes);
    storage_target_t source, destination;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_get(source_uuid, &source));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_get(destination_uuid, &destination));
    TEST_ASSERT_EQUAL_UINT64(0, source.recording_bytes);
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), destination.recording_bytes);
}

void test_long_destination_filename_uses_short_staging_name(void) {
    const char *payload = "long-filename migration payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char filename[220];
    memset(filename, 'a', 210);
    memcpy(filename + 210, ".mp4", 5);
    char key[240], path[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(key, sizeof(key), "camera/%s", filename) < (int)sizeof(key));
    TEST_ASSERT_TRUE(snprintf(path, sizeof(path), "%s/%s", destination_root, key) < (int)sizeof(path));
    char *sql = sqlite3_mprintf(
        "UPDATE storage_migration_jobs SET destination_object_key=%Q WHERE uuid=%Q;",
        key, job.uuid);
    TEST_ASSERT_NOT_NULL(sql);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    sqlite3_free(sql);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_file_equals_payload(path, payload);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
}

void test_creation_accepts_path_that_fits_short_staging_name(void) {
    uint64_t recording_id = add_complete_recording("path length payload");
    char long_root[451] = "/tmp";
    while (strlen(long_root) < 450) strcat(long_root, "/d");
    TEST_ASSERT_EQUAL_size_t(450, strlen(long_root));
    char *sql = sqlite3_mprintf(
        "UPDATE storage_targets SET root_path=%Q WHERE uuid=%Q;",
        long_root, destination_uuid);
    TEST_ASSERT_NOT_NULL(sql);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    sqlite3_free(sql);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
}

void test_commit_failure_keeps_source_and_original_location(void) {
    const char *payload = "durable migration payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);

    /* Abort the location update at the commit boundary. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "CREATE TEMP TRIGGER fail_migration_commit BEFORE UPDATE OF storage_target_uuid "
        "ON recordings BEGIN SELECT RAISE(ABORT, 'injected commit failure'); END;",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "DROP TRIGGER fail_migration_commit;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);

    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(
        0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    TEST_ASSERT_EQUAL_STRING(source_path, recording.file_path);

    TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
    assert_file_equals_payload(source_path, payload);

    /* The temporary database failure is retryable after the trigger is removed. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET next_attempt_at=0 WHERE state='retry_wait';",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    assert_file_equals_payload(destination_path, payload);
}

void test_restart_interrupted_copy_is_reclaimed_and_completed(void) {
    const char *payload = "restart-safe payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char partial_path[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(partial_path, sizeof(partial_path),
        "%s/camera/.migration-%s.part", destination_root, job.uuid) < (int)sizeof(partial_path));
    write_payload(partial_path, "res");
    struct stat partial_identity;
    TEST_ASSERT_EQUAL_INT(0, stat(partial_path, &partial_identity));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, partial_path,
            (uint64_t)partial_identity.st_dev, (uint64_t)partial_identity.st_ino));
    char sql[256];
    snprintf(sql, sizeof(sql),
             "UPDATE storage_migration_jobs SET state='copying',"
             "bytes_copied=3 WHERE uuid='%s';", job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(1, job.attempt_count);
    assert_file_equals_payload(destination_path, payload);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(partial_path, F_OK));
    TEST_ASSERT_EQUAL_STRING("", job.staging_path);
}

void test_staging_reclamation_preserves_replacement_inode(void) {
    uint64_t recording_id = add_complete_recording("source remains");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char partial_path[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(partial_path, sizeof(partial_path),
        "%s/camera/.migration-%s.part", destination_root, job.uuid) < (int)sizeof(partial_path));
    write_payload(partial_path, "owned attempt");
    struct stat original;
    TEST_ASSERT_EQUAL_INT(0, stat(partial_path, &original));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, partial_path,
            (uint64_t)original.st_dev, (uint64_t)original.st_ino));
    int held = open(partial_path, O_RDONLY | O_NOFOLLOW);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, held);
    TEST_ASSERT_EQUAL_INT(0, unlink(partial_path));
    write_payload(partial_path, "replacement sentinel");
    char sql[256];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_migration_jobs SET state='failed' WHERE uuid='%s';", job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    assert_file_equals_payload(partial_path, "replacement sentinel");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING(partial_path, job.staging_path);
    TEST_ASSERT_EQUAL_INT(0, close(held));
    TEST_ASSERT_EQUAL_INT(0, unlink(partial_path));
}

void test_interrupted_copy_at_attempt_limit_is_reclaimed(void) {
    uint64_t recording_id = add_complete_recording("interrupted final attempt");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char sql[256];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_migration_jobs SET state='copying',attempt_count=max_attempts "
        "WHERE uuid='%s';", job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(job.max_attempts + 1, job.attempt_count);
}

void test_cancelled_interrupted_copy_is_reclaimed(void) {
    uint64_t recording_id = add_complete_recording("cancel interrupted copy");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));

    char partial_path[MAX_PATH_LENGTH];
    TEST_ASSERT_TRUE(snprintf(partial_path, sizeof(partial_path),
        "%s/camera/.migration-%s.part", destination_root, job.uuid) < (int)sizeof(partial_path));
    write_payload(partial_path, "partial payload");

    struct stat partial_stat;
    TEST_ASSERT_EQUAL_INT(0, stat(partial_path, &partial_stat));

    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, partial_path,
            (uint64_t)partial_stat.st_dev, (uint64_t)partial_stat.st_ino));
    char sql[256];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_migration_jobs SET state='copying',cancel_requested=1,"
        "attempt_count=max_attempts WHERE uuid='%s';", job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    storage_migration_job_t claimed;
    TEST_ASSERT_EQUAL_INT(0, db_storage_migration_claim_due(&claimed));
    /* The abandoned-artifact pass handles cancellation before another
     * transfer can be claimed. */
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cancelled", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(partial_path, F_OK));
    TEST_ASSERT_TRUE(job.staging_path[0] == '\0');
    TEST_ASSERT_EQUAL_UINT64(0, job.staging_dev);
    TEST_ASSERT_EQUAL_UINT64(0, job.staging_ino);
}

void test_active_transfer_is_not_claimed_again(void) {
    uint64_t recording_id = add_complete_recording("active claim payload");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    storage_migration_job_t claimed;
    TEST_ASSERT_EQUAL_INT(1, db_storage_migration_claim_due(&claimed));
    TEST_ASSERT_EQUAL_STRING("copying", claimed.state);
    TEST_ASSERT_EQUAL_INT(0, db_storage_migration_claim_due(&claimed));
}

void test_worker_lock_prevents_concurrent_recovery(void) {
    uint64_t recording_id = add_complete_recording("worker lock payload");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    const char *db_path = sqlite3_db_filename(get_db_handle(), "main");
    int n = snprintf(worker_lock_path, sizeof(worker_lock_path), "%s.migration-worker.lock", db_path);
    TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(worker_lock_path));
    worker_lock_fd = open(worker_lock_path, O_RDWR | O_CREAT, 0600);
    TEST_ASSERT_TRUE(worker_lock_fd >= 0);
    TEST_ASSERT_EQUAL_INT(0, flock(worker_lock_fd, LOCK_EX | LOCK_NB));
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
    TEST_ASSERT_EQUAL_INT(0, flock(worker_lock_fd, LOCK_UN));
    TEST_ASSERT_EQUAL_INT(0, close(worker_lock_fd));
    worker_lock_fd = -1;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
}

void test_retry_rechecks_object_destination_budget(void) {
    const char *payload = "retry budget payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char sql[512];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_migration_jobs SET state='failed',artifacts_cleaned=1 "
        "WHERE uuid='%s';", job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET target_type='s3',archive_budget_bytes=%zu "
        "WHERE uuid='%s';", strlen(payload) - 1, destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_retry(job.uuid, &job));
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET archive_budget_bytes=%zu WHERE uuid='%s';",
        strlen(payload), destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_retry(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
}

void test_retry_reserves_the_job_total_when_it_differs_from_recording_size(void) {
    const char *payload = "retry reservation payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    char sql[512];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_migration_jobs SET state='failed',artifacts_cleaned=1,"
        "bytes_total=%zu WHERE uuid='%s';",
        strlen(payload) + 10, job.uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET target_type='s3',archive_budget_bytes=%zu "
        "WHERE uuid='%s';", strlen(payload) + 5, destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_retry(job.uuid, &job));
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET archive_budget_bytes=%zu WHERE uuid='%s';",
        strlen(payload) + 10, destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_retry(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
    TEST_ASSERT_EQUAL_UINT64(strlen(payload) + 10, job.bytes_total);
}

void test_create_rechecks_budget_at_insert(void) {
    uint64_t recording_id = add_complete_recording("budget reservation payload");
    char sql[512];
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET target_type='s3',archive_budget_bytes=1000 WHERE uuid='%s';",
        destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    storage_migration_job_t job;
    shrink_budget_before_insert = true;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_TARGET_UNAVAILABLE,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_FALSE(shrink_budget_before_insert);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, budget_change_result);
    TEST_ASSERT_EQUAL_INT(1, sqlite3_get_autocommit(get_db_handle()));
    snprintf(sql, sizeof(sql),
        "UPDATE storage_targets SET archive_budget_bytes=1000 WHERE uuid='%s';",
        destination_uuid);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), sql, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_get_autocommit(get_db_handle()));
}

void test_source_etag_bind_reports_database_error(void) {
    uint64_t recording_id = add_complete_recording("source etag database error");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    prepare_fault = SOURCE_ETAG_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_bind_source_etag(job.uuid, "etag", &job));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_SOURCE_CHANGED,
        db_storage_migration_bind_source_etag(job.uuid, "etag", &job));
}

void test_retry_reports_update_and_lookup_errors(void) {
    uint64_t recording_id = add_complete_recording("retry database error");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    prepare_fault = RETRY_UPDATE_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_retry(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
    prepare_fault = JOB_LOOKUP_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_retry(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_retry(job.uuid, &job));
}

void test_staging_prepare_failure_is_database_error(void) {
    uint64_t recording_id = add_complete_recording("staging database error");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    prepare_fault = STAGING_UPDATE_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_bind_staging(job.uuid, destination_path, 1, 2));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_bind_staging(job.uuid, destination_path, 1, 2));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_bind_staging(job.uuid, destination_path, 1, 2));
}

void test_copy_source_prepare_failure_is_database_error(void) {
    uint64_t recording_id = add_complete_recording("copy source database error");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    safe_strcpy(job.operation, "copy", sizeof(job.operation), 0);
    prepare_fault = COPY_SOURCE_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_commit_copy(&job,
            "0000000000000000000000000000000000000000000000000000000000000000"));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
}

void test_move_commit_requires_committing_state(void) {
    uint64_t recording_id = add_complete_recording("move state guard");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    const char *checksum = "0000000000000000000000000000000000000000000000000000000000000000";
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_commit_location(&job, destination_path, checksum));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
}

void test_copy_commit_rolls_back_when_job_is_not_committing(void) {
    uint64_t recording_id = add_complete_recording("copy state guard");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create_operation(
            recording_id, destination_uuid, "copy", 0, &job));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_commit_copy(&job,
            "0000000000000000000000000000000000000000000000000000000000000000"));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
    storage_target_t destination;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK,
        db_storage_target_get(destination_uuid, &destination));
    TEST_ASSERT_EQUAL_UINT64(0, destination.replica_count);
}

void test_mark_cancelled_distinguishes_database_error_and_conflict(void) {
    uint64_t recording_id = add_complete_recording("cancel database error");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='copying',cancel_requested=1;",
        NULL, NULL, NULL));
    prepare_fault = MARK_CANCELLED_PREPARE_FAULT;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_mark_cancelled(job.uuid, &job));
    TEST_ASSERT_EQUAL_INT(NO_PREPARE_FAULT, prepare_fault);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_mark_cancelled(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cancelled", job.state);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_CONFLICT,
        db_storage_migration_mark_cancelled(job.uuid, &job));
}

void test_progress_update_requires_active_worker_state(void) {
    uint64_t recording_id = add_complete_recording("progress state guard");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_update_progress(job.uuid, "verifying", 1, 2));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
    TEST_ASSERT_EQUAL_UINT64(0, job.bytes_copied);

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='copying';", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_update_progress(job.uuid, "verifying", 1, 2));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("verifying", job.state);
    TEST_ASSERT_EQUAL_UINT64(1, job.bytes_copied);

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='retry_wait';", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_update_progress(job.uuid, "committing", 2, 2));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_UINT64(1, job.bytes_copied);
}

void test_progress_growth_rechecks_s3_archive_budget(void) {
    uint64_t recording_id = add_complete_recording("abc");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='copying';"
        "UPDATE storage_targets SET target_type='s3',archive_budget_bytes=10,recording_bytes=8 "
        "WHERE uuid=(SELECT destination_target_uuid FROM storage_migration_jobs LIMIT 1);",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_update_progress(job.uuid, "copying", 3, 4));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_UINT64(3, job.bytes_total);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_targets SET archive_budget_bytes=12;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_update_progress(job.uuid, "copying", 4, 4));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_UINT64(4, job.bytes_total);
}

void test_progress_growth_counts_other_migration_reservations(void) {
    uint64_t first_id = add_complete_recording("abc");
    storage_migration_job_t first;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(first_id, destination_uuid, 0, &first));
    uint64_t second_id = add_complete_recording("xy");
    storage_migration_job_t second;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(second_id, destination_uuid, 0, &second));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE storage_migration_jobs SET state='copying' WHERE bytes_total=3;"
        "UPDATE storage_targets SET target_type='s3',archive_budget_bytes=10,recording_bytes=4 "
        "WHERE uuid=(SELECT destination_target_uuid FROM storage_migration_jobs LIMIT 1);",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_update_progress(first.uuid, "copying", 4, 4));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_ERROR,
        db_storage_migration_update_progress(first.uuid, "copying", 4, 5));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(first.uuid, &first));
    TEST_ASSERT_EQUAL_UINT64(4, first.bytes_total);
}

void test_destination_collision_fails_without_changing_source(void) {
    const char *source_payload = "source payload";
    const char *destination_payload = "different destination payload";
    uint64_t recording_id = add_complete_recording(source_payload);
    write_payload(destination_path, destination_payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));

    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("failed", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(
        0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);

    assert_file_equals_payload(source_path, source_payload);
    assert_file_equals_payload(destination_path, destination_payload);
}

void test_verified_copy_retains_source_and_registers_replica(void) {
    const char *payload = "replicated payload";
    uint64_t recording_id = add_complete_recording(payload);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create_operation(
            recording_id, destination_uuid, "copy", 0, &job));
    TEST_ASSERT_EQUAL_STRING("copy", job.operation);

    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
    TEST_ASSERT_EQUAL_INT(0, access(destination_path, R_OK));
    assert_file_equals_payload(source_path, payload);
    assert_file_equals_payload(destination_path, payload);

    recording_metadata_t recording;
    TEST_ASSERT_EQUAL_INT(
        0, get_recording_metadata_by_id(recording_id, &recording));
    TEST_ASSERT_EQUAL_STRING(source_uuid, recording.storage_target_uuid);
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(
        get_db_handle(),
        "SELECT count(*),checksum,size_bytes FROM storage_recording_copies "
        "WHERE recording_id=? AND target_uuid=?;", -1, &statement, NULL));
    sqlite3_bind_int64(statement, 1, (sqlite3_int64)recording_id);
    sqlite3_bind_text(statement, 2, destination_uuid, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_column_int(statement, 0));
    TEST_ASSERT_EQUAL_size_t(64, strlen(
        (const char *)sqlite3_column_text(statement, 1)));
    TEST_ASSERT_EQUAL_UINT64(strlen(payload),
                             (uint64_t)sqlite3_column_int64(statement, 2));
    sqlite3_finalize(statement);

    storage_target_t destination;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK,
                          db_storage_target_get(destination_uuid,
                                                &destination));
    TEST_ASSERT_EQUAL_UINT64(1, destination.replica_count);
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), destination.replica_bytes);
    TEST_ASSERT_EQUAL_INT(0, delete_recording_metadata(recording_id));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(destination_path, F_OK));
}

void test_cancelled_job_can_be_manually_retried(void) {
    uint64_t recording_id = add_complete_recording("cancel and retry payload");
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(recording_id, destination_uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cancelled", job.state);
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(destination_path, F_OK));

    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_retry(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("queued", job.state);
    TEST_ASSERT_FALSE(job.cancel_requested);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(
        DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
}

void test_migration_list_returns_more_than_one_job(void) {
    uint64_t first_id = add_complete_recording("first list payload");
    storage_migration_job_t first;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(first_id, destination_uuid, 0, &first));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_request_cancel(first.uuid, &first));

    uint64_t second_id = add_complete_recording("second list payload");
    storage_migration_job_t second;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(second_id, destination_uuid, 0, &second));
    storage_migration_job_t jobs[4];
    TEST_ASSERT_EQUAL_INT(2, db_storage_migration_list(jobs, 4));
}

static void add_retrieval_history(void) {
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "WITH RECURSIVE history(n) AS (VALUES(1) UNION ALL "
        "SELECT n+1 FROM history WHERE n<20000) "
        "INSERT INTO recordings(stream_name,file_path,start_time,end_time,"
        "size_bytes,is_complete) SELECT 'retrieval-history',"
        "'/tmp/retrieval-history/'||n,100,200,16,1 FROM history;",
        NULL, NULL, NULL));
}

static int stop_recording_history_scan(void *context) {
    int *callbacks = context;
    return ++*callbacks > 20;
}

static void assert_idle_retrieval_is_bounded(void) {
    int callbacks = 0;
    /* Bound SQLite instructions instead of elapsed time, so this regression
     * test does not depend on CPU speed or filesystem cache state. */
    sqlite3_progress_handler(get_db_handle(), 1000,
                             stop_recording_history_scan, &callbacks);
    int result = storage_source_process_one();
    sqlite3_progress_handler(get_db_handle(), 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_TRUE_MESSAGE(callbacks <= 20,
        "Idle retrieval must not scan recording history while holding the writer mutex");
}

static void add_retrieval_job(uint64_t recording_id, const char *state) {
    char query[1024];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_retrieval_jobs(recording_id,target_uuid,"
        "object_key,checksum,size_bytes,file_path,state,last_access_at) "
        "VALUES(%llu,'%s','camera/clip.mp4','',16,'/tmp/retrieval-cache.mp4','%s',100);",
        (unsigned long long)recording_id, source_uuid, state);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), query, NULL, NULL, NULL));
}

static void assert_retrieval_job_still_queued_and_unchanged(uint64_t recording_id) {
    const char *sql =
        "SELECT target_uuid, object_key, size_bytes, file_path, state, last_access_at "
        "FROM storage_retrieval_jobs WHERE recording_id=?;";
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(), sql, -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_bind_int64(stmt, 1, (sqlite3_int64)recording_id));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_STRING(source_uuid, (const char *)sqlite3_column_text(stmt, 0));
    TEST_ASSERT_EQUAL_STRING("camera/clip.mp4", (const char *)sqlite3_column_text(stmt, 1));
    TEST_ASSERT_EQUAL_INT64(16, sqlite3_column_int64(stmt, 2));
    TEST_ASSERT_EQUAL_STRING("/tmp/retrieval-cache.mp4", (const char *)sqlite3_column_text(stmt, 3));
    TEST_ASSERT_EQUAL_STRING("queued", (const char *)sqlite3_column_text(stmt, 4));
    TEST_ASSERT_EQUAL_INT64(100, sqlite3_column_int64(stmt, 5));
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(stmt));
}

void test_empty_retrieval_queue_does_not_scan_recordings(void) {
    add_retrieval_history();
    assert_idle_retrieval_is_bounded();
}

void test_ready_retrieval_job_does_not_scan_recordings(void) {
    uint64_t id = add_complete_recording("cached retrieval");
    add_retrieval_job(id, "ready");
    add_retrieval_history();
    assert_idle_retrieval_is_bounded();
}

void test_retrieval_skips_recordings_pending_deletion(void) {
    uint64_t id = add_complete_recording("pending deletion");
    add_retrieval_job(id, "queued");
    char query[128];
    snprintf(query, sizeof(query),
        "UPDATE recordings SET deletion_pending=1 WHERE id=%llu;",
        (unsigned long long)id);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(get_db_handle(), query, NULL, NULL, NULL));
    add_retrieval_history();
    assert_idle_retrieval_is_bounded();
    assert_retrieval_job_still_queued_and_unchanged(id);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
}

int main(void) {
    if (!mkdtemp(test_db_root)) return 2;
    if (!mkdtemp(source_root)) {
        rmdir(test_db_root);
        return 3;
    }
    if (!mkdtemp(destination_root)) {
        rmdir(source_root);
        rmdir(test_db_root);
        return 4;
    }
    snprintf(source_path, sizeof(source_path), "%s/camera/clip.mp4",
             source_root);
    snprintf(destination_path, sizeof(destination_path), "%s/camera/clip.mp4",
             destination_root);
    snprintf(test_db_path, sizeof(test_db_path), "%s/migration.db", test_db_root);
    if (init_database_ex(test_db_path, DB_INIT_NO_BACKUP) != 0) {
        fprintf(stderr, "FATAL: failed to initialize migration test database\n");
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_verified_move_commits_location_then_removes_source);
    RUN_TEST(test_move_reconciles_stale_recording_size_at_commit);
    RUN_TEST(test_long_destination_filename_uses_short_staging_name);
    RUN_TEST(test_creation_accepts_path_that_fits_short_staging_name);
    RUN_TEST(test_commit_failure_keeps_source_and_original_location);
    RUN_TEST(test_restart_interrupted_copy_is_reclaimed_and_completed);
    RUN_TEST(test_staging_reclamation_preserves_replacement_inode);
    RUN_TEST(test_interrupted_copy_at_attempt_limit_is_reclaimed);
    RUN_TEST(test_cancelled_interrupted_copy_is_reclaimed);
    RUN_TEST(test_active_transfer_is_not_claimed_again);
    RUN_TEST(test_worker_lock_prevents_concurrent_recovery);
    RUN_TEST(test_retry_rechecks_object_destination_budget);
    RUN_TEST(test_retry_reserves_the_job_total_when_it_differs_from_recording_size);
    RUN_TEST(test_create_rechecks_budget_at_insert);
    RUN_TEST(test_source_etag_bind_reports_database_error);
    RUN_TEST(test_retry_reports_update_and_lookup_errors);
    RUN_TEST(test_staging_prepare_failure_is_database_error);
    RUN_TEST(test_copy_source_prepare_failure_is_database_error);
    RUN_TEST(test_move_commit_requires_committing_state);
    RUN_TEST(test_copy_commit_rolls_back_when_job_is_not_committing);
    RUN_TEST(test_mark_cancelled_distinguishes_database_error_and_conflict);
    RUN_TEST(test_progress_update_requires_active_worker_state);
    RUN_TEST(test_progress_growth_rechecks_s3_archive_budget);
    RUN_TEST(test_progress_growth_counts_other_migration_reservations);
    RUN_TEST(test_destination_collision_fails_without_changing_source);
    RUN_TEST(test_verified_copy_retains_source_and_registers_replica);
    RUN_TEST(test_cancelled_job_can_be_manually_retried);
    RUN_TEST(test_migration_list_returns_more_than_one_job);
    RUN_TEST(test_empty_retrieval_queue_does_not_scan_recordings);
    RUN_TEST(test_ready_retrieval_job_does_not_scan_recordings);
    RUN_TEST(test_retrieval_skips_recordings_pending_deletion);
    int result = UNITY_END();
    shutdown_database();
    char lock_path[MAX_PATH_LENGTH];
    snprintf(lock_path, sizeof(lock_path), "%s.migration-worker.lock", test_db_path);
    unlink(lock_path);
    unlink(test_db_path);
    rmdir(test_db_root);
    unlink(source_path);
    unlink(destination_path);
    char source_camera[MAX_PATH_LENGTH];
    char destination_camera[MAX_PATH_LENGTH];
    snprintf(source_camera, sizeof(source_camera), "%s/camera", source_root);
    snprintf(destination_camera, sizeof(destination_camera), "%s/camera",
             destination_root);
    rmdir(source_camera);
    rmdir(destination_camera);
    rmdir(source_root);
    rmdir(destination_root);
    return result;
}
