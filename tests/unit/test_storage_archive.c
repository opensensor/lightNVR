#define _XOPEN_SOURCE 700
#include <sqlite3.h>
#include <stdatomic.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <curl/curl.h>
#include <mbedtls/sha256.h>
#include "web/libuv_connection.h"
#include "web/recording_archive.h"

#include "core/config.h"
#include "database/db_core.h"
#include "database/db_auth.h"
#include "database/db_recordings.h"
#include "database/db_streams.h"
#include "database/db_storage_lifecycle.h"
#include "database/db_storage_policies.h"
#include "database/db_storage_migrations.h"
#include "database/db_storage_pools.h"
#include "database/db_storage_targets.h"
#include "storage/storage_deletion.h"
#include "storage/storage_migration.h"
#include "storage/storage_source.h"
#include "storage/storage_s3.h"
#include "utils/strings.h"
#include "web/api_handlers_recordings.h"
#include "web/api_handlers_recordings_download.h"
#include "web/api_handlers_recordings_batch_download.h"
#include "web/api_handlers_recordings_playback.h"
#include "web/api_handlers_recordings_thumbnail.h"
#include "web/api_handlers_storage_migrations.h"
#include "web/api_handlers_storage_targets.h"
#include "web/api_handlers_storage_policies.h"
#include "web/recording_source.h"
#include "unity.h"

static char root[] = "/tmp/lightnvr-archive-test-XXXXXX";
static char db_path[512], source_path[512], source_uuid[37];
static const char *payload = "a finalized recording preserved across storage tiers";
static char *saved_archive_cache_mb;
static char *saved_archive_credentials_dir;
static char *saved_storage_read_only;
static char isolated_attestation_dir[512];
static const char *fail_download_stat_path;
static const char *invalid_source_stat_path;
static char restore_stat_path[512];
static int fail_restore_stat_at, change_restore_stat_at, restore_stat_calls;
static const char *fail_download_fdopen_path;
static bool fail_final_s3_cleanup_verify;
static bool fail_restore_source_verify;
static char cancelled_restore_staging_path[512];
static bool conflict_restore_source_verify;
static int commit_reverify_failure, commit_reverify_calls;
static bool replace_destination_during_source_probe;
static char probe_destination_path[MAX_PATH_LENGTH];
static bool remove_s3_destination_during_source_probe;
static bool s3_probe_destination_removed;
static storage_target_t probe_s3_destination;
static char probe_s3_destination_key[512];
int __real_storage_s3_probe(const storage_target_t *, bool);
int __wrap_storage_s3_probe(const storage_target_t *target, bool writable) {
    int result = __real_storage_s3_probe(target, writable);
    if (result == 0 && !writable && replace_destination_during_source_probe &&
        strcmp(target->bucket, "probe-replace-destination") == 0) {
        replace_destination_during_source_probe = false;
        FILE *file = fopen(probe_destination_path, "wb");
        if (file) {
            size_t length = strlen(payload);
            for (size_t i = 0; i < length; i++) fputc('X', file);
            fclose(file);
        }
    }
    if (result == 0 && !writable && remove_s3_destination_during_source_probe &&
        strcmp(target->bucket, "recheck-s3-source") == 0) {
        remove_s3_destination_during_source_probe = false;
        char error[STORAGE_TARGET_ERROR_MAX] = {0};
        s3_probe_destination_removed = storage_s3_delete(&probe_s3_destination,
            probe_s3_destination_key, error) == STORAGE_S3_OK;
    }
    return result;
}
static bool cancel_restore_source_verify;
static int s3_cleanup_verify_calls;
int __real_storage_s3_verify(const storage_target_t *, const char *, uint64_t,
                             const char *, const storage_transfer_control_t *, char *);
int __wrap_storage_s3_verify(const storage_target_t *target, const char *key,
                             uint64_t size, const char *checksum,
                             const storage_transfer_control_t *control, char *error) {
    if (commit_reverify_failure && !strcmp(target->bucket, "commit-recheck")) {
        if (++commit_reverify_calls == 2) {
            snprintf(error, STORAGE_TARGET_ERROR_MAX,
                     "Injected destination change before catalog commit");
            return commit_reverify_failure;
        }
    }
    if (cancel_restore_source_verify &&
        !strcmp(target->bucket, "source-verify-cancel")) {
        cancel_restore_source_verify = false;
        storage_migration_job_t job;
        TEST_ASSERT_NOT_NULL(control);
        TEST_ASSERT_NOT_NULL(control->context);
        const storage_migration_job_t *active = control->context;
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
            db_storage_migration_request_cancel(active->uuid, &job));
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Injected archive source verification cancellation");
        return STORAGE_S3_CANCELLED;
    }
    if (fail_restore_source_verify &&
        !strcmp(target->bucket, "source-verify-retry")) {
        fail_restore_source_verify = false;
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Injected archive source verification failure");
        return STORAGE_S3_ERROR;
    }
    if (conflict_restore_source_verify &&
        !strcmp(target->bucket, "source-verify-conflict")) {
        conflict_restore_source_verify = false;
        snprintf(error, STORAGE_TARGET_ERROR_MAX,
                 "Injected archive source verification conflict");
        return STORAGE_S3_CONFLICT;
    }
    if (fail_final_s3_cleanup_verify && !strcmp(target->bucket, "cleanup-reverify")) {
        s3_cleanup_verify_calls++;
        if (s3_cleanup_verify_calls == 2) {
            snprintf(error, STORAGE_TARGET_ERROR_MAX, "Injected final S3 verification failure");
            return -1;
        }
    }
    return __real_storage_s3_verify(target, key, size, checksum, control, error);
}
FILE *__real_fdopen(int, const char *);
FILE *__wrap_fdopen(int descriptor, const char *mode) {
    if (fail_download_fdopen_path) {
        char link[64], path[512];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", descriptor);
        ssize_t length = readlink(link, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (!strcmp(path, fail_download_fdopen_path)) {
                fail_download_fdopen_path = NULL;
                errno = EIO;
                return NULL;
            }
        }
    }
    return __real_fdopen(descriptor, mode);
}
int __real_fstat(int, struct stat *);
int __wrap_fstat(int descriptor, struct stat *status) {
    if (fail_download_stat_path || invalid_source_stat_path ||
        fail_restore_stat_at || change_restore_stat_at) {
        char link[64], path[512];
        snprintf(link, sizeof(link), "/proc/self/fd/%d", descriptor);
        ssize_t length = readlink(link, path, sizeof(path) - 1);
        if (length > 0) {
            path[length] = '\0';
            if (fail_restore_stat_at && !strcmp(path, restore_stat_path) &&
                ++restore_stat_calls == fail_restore_stat_at) {
                fail_restore_stat_at = 0;
                errno = EIO;
                return -1;
            }
            if (change_restore_stat_at && !strcmp(path, restore_stat_path) &&
                ++restore_stat_calls == change_restore_stat_at) {
                change_restore_stat_at = 0;
                int result = __real_fstat(descriptor, status);
                if (result == 0) status->st_mtim.tv_nsec ^= 1;
                return result;
            }
            if (fail_download_stat_path && !strcmp(path, fail_download_stat_path)) {
                fail_download_stat_path = NULL;
                errno = EIO;
                return -1;
            }
            if (invalid_source_stat_path && !strcmp(path, invalid_source_stat_path)) {
                invalid_source_stat_path = NULL;
                int result = __real_fstat(descriptor, status);
                if (result == 0) status->st_mode = S_IFDIR | 0700;
                return result;
            }
        }
    }
    return __real_fstat(descriptor, status);
}
static int staging_bind_count;
static bool replace_restore_staging_on_bind;
static bool cancel_restore_after_bind;
static bool fail_restore_staging_bind;
static char failed_restore_staging_path[512];
static char replaced_restore_staging[512];
static char displaced_restore_staging[512];
db_storage_migration_result_t __real_db_storage_migration_bind_staging(
    const char *, const char *, uint64_t, uint64_t);
db_storage_migration_result_t __wrap_db_storage_migration_bind_staging(
    const char *uuid, const char *path, uint64_t dev, uint64_t ino) {
    staging_bind_count++;
    if (fail_restore_staging_bind) {
        fail_restore_staging_bind = false;
        safe_strcpy(failed_restore_staging_path, path,
                    sizeof(failed_restore_staging_path), 0);
        return DB_STORAGE_MIGRATION_ERROR;
    }
    if (replace_restore_staging_on_bind) {
        replace_restore_staging_on_bind = false;
        TEST_ASSERT_TRUE(strlen(path) < sizeof(replaced_restore_staging));
        snprintf(replaced_restore_staging, sizeof(replaced_restore_staging), "%s", path);
        int n = snprintf(displaced_restore_staging, sizeof(displaced_restore_staging),
                         "%s.displaced", path);
        TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(displaced_restore_staging));
        TEST_ASSERT_EQUAL_INT(0, rename(path, displaced_restore_staging));
        FILE *replacement = fopen(path, "wb");
        TEST_ASSERT_NOT_NULL(replacement);
        const char *marker = "unowned restore staging replacement";
        TEST_ASSERT_EQUAL_size_t(strlen(marker), fwrite(marker, 1, strlen(marker), replacement));
        TEST_ASSERT_EQUAL_INT(0, fclose(replacement));
    }
    db_storage_migration_result_t result =
        __real_db_storage_migration_bind_staging(uuid, path, dev, ino);
    if (result == DB_STORAGE_MIGRATION_OK &&
        (fail_restore_stat_at || change_restore_stat_at))
        safe_strcpy(restore_stat_path, path, sizeof(restore_stat_path), 0);
    if (result == DB_STORAGE_MIGRATION_OK && cancel_restore_after_bind) {
        safe_strcpy(cancelled_restore_staging_path, path,
                    sizeof(cancelled_restore_staging_path), 0);
        cancel_restore_after_bind = false;
        storage_migration_job_t job;
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
            db_storage_migration_request_cancel(uuid, &job));
    }
    return result;
}

static int remove_fixture_entry(const char *path, const struct stat *statbuf,
                                int typeflag, struct FTW *ftwbuf) {
    (void)statbuf;
    (void)typeflag;
    (void)ftwbuf;
    return remove(path);
}

/* Instrument private background readers, including instruction budgets and
 * a deterministic pause while a SELECT is in progress. */
static int (*reader_progress)(void *);
static void *reader_progress_context;
static bool deny_recording_reads;
static atomic_int private_readers;
static int reject_recordings(void *unused, int action, const char *table,
                              const char *column, const char *database,
                              const char *trigger) {
    (void)unused; (void)column; (void)database; (void)trigger;
    return action == SQLITE_READ && table && !strcmp(table, "recordings")
        ? SQLITE_DENY : SQLITE_OK;
}
int __real_db_open_readonly_connection(sqlite3 **);
int __wrap_db_open_readonly_connection(sqlite3 **db) {
    int result = __real_db_open_readonly_connection(db);
    if (result == 0) {
        private_readers++;
        if (reader_progress)
            sqlite3_progress_handler(*db, 1000, reader_progress,
                                      reader_progress_context);
        if (deny_recording_reads)
            sqlite3_set_authorizer(*db, reject_recordings, NULL);
    }
    return result;
}

// Capture only the archive renewal timer to exercise elapsed leases deterministically.
static bool capture_lease_timers;
static int captured_timer_count;
static uv_timer_t *captured_timers[2];
static uv_timer_cb captured_callbacks[2];
int __real_uv_timer_start(uv_timer_t *, uv_timer_cb, uint64_t, uint64_t);
int __wrap_uv_timer_start(uv_timer_t *timer, uv_timer_cb callback, uint64_t timeout, uint64_t repeat) {
    if (capture_lease_timers && timeout == 30000 && repeat == 30000 && captured_timer_count < 2) {
        captured_timers[captured_timer_count] = timer;
        captured_callbacks[captured_timer_count++] = callback;
    }
    return __real_uv_timer_start(timer, callback, timeout, repeat);
}

static cJSON *api_noassert(void (*handler)(const http_request_t *, http_response_t *),
                           http_method_t method, const char *path, const char *query,
                           const char *body, const char *api_key, int *status_code) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    request.method = method;
    safe_strcpy(request.method_str, method == HTTP_METHOD_GET ? "GET" :
        method == HTTP_METHOD_DELETE ? "DELETE" : "POST", sizeof(request.method_str), 0);
    safe_strcpy(request.path, path, sizeof(request.path), 0);
    safe_strcpy(request.uri, path, sizeof(request.uri), 0);
    safe_strcpy(request.query_string, query ? query : "", sizeof(request.query_string), 0);
    safe_strcpy(request.client_ip, "127.0.0.1", sizeof(request.client_ip), 0);
    request.body = (void *)body;
    request.body_len = body ? strlen(body) : 0;
    if (api_key) {
        safe_strcpy(request.headers[0].name, "X-API-Key", sizeof(request.headers[0].name), 0);
        safe_strcpy(request.headers[0].value, api_key, sizeof(request.headers[0].value), 0);
        request.num_headers = 1;
    }
    handler(&request, &response);
    cJSON *json = response.body ? cJSON_Parse(response.body) : NULL;
    *status_code = response.status_code;
    http_response_free(&response);
    return json;
}

static cJSON *api(void (*handler)(const http_request_t *, http_response_t *),
                  http_method_t method, const char *path, const char *query,
                  const char *body, const char *api_key, int expected) {
    int actual = 0;
    cJSON *json = api_noassert(handler, method, path, query, body, api_key, &actual);
    TEST_ASSERT_EQUAL_INT_MESSAGE(expected, actual, path);
    TEST_ASSERT_NOT_NULL(json);
    return json;
}

/* Status polling must not abort while the detached export worker is active. */
static cJSON *batch_status_noassert(const char *path, int *status_code) {
    return api_noassert(handle_batch_download_status, HTTP_METHOD_GET, path,
                        NULL, NULL, NULL, status_code);
}

static cJSON *field(cJSON *json, const char *name) {
    cJSON *value = cJSON_GetObjectItemCaseSensitive(json, name);
    TEST_ASSERT_NOT_NULL_MESSAGE(value, name);
    return value;
}

static void assert_storage_state(uint64_t id, const char *state, int copies,
                                 bool external, const char *retention) {
    cJSON *json = cJSON_CreateObject();
    recording_source_add_status(json, id);
    TEST_ASSERT_EQUAL_STRING(state, field(json, "storage_state")->valuestring);
    TEST_ASSERT_EQUAL_INT(copies, field(json, "durable_copy_count")->valueint);
    TEST_ASSERT_EQUAL_INT(external, cJSON_IsTrue(field(json, "external_source")));
    TEST_ASSERT_EQUAL_STRING(retention, field(json, "retention_mode")->valuestring);
    TEST_ASSERT_EQUAL_INT(!strcmp(state, "deletion_pending"), cJSON_IsTrue(field(json, "deletion_pending")));
    cJSON_Delete(json);
}

static int sql_noassert(const char *value) {
    char *error = NULL;
    pthread_mutex_lock(get_db_mutex());
    int result = sqlite3_exec(get_db_handle(), value, NULL, NULL, &error);
    pthread_mutex_unlock(get_db_mutex());
    if (error) fprintf(stderr, "SQL: %s\n", error);
    sqlite3_free(error);
    return result;
}

static void sql(const char *value) {
    int result = sql_noassert(value);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, result);
}

static int scalar(const char *value) {
    sqlite3_stmt *statement = NULL;
    pthread_mutex_lock(get_db_mutex());
    int prepared = sqlite3_prepare_v2(get_db_handle(), value, -1, &statement, NULL);
    int step = prepared == SQLITE_OK ? sqlite3_step(statement) : prepared;
    int result = step == SQLITE_ROW ? sqlite3_column_int(statement, 0) : 0;
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(get_db_mutex());
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, prepared);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, step);
    return result;
}

static bool database_text(const char *query, char *out, size_t capacity) {
    sqlite3_stmt *statement = NULL;
    bool found = false;
    pthread_mutex_lock(get_db_mutex());
    if (sqlite3_prepare_v2(get_db_handle(), query, -1, &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        const char *value = (const char *)sqlite3_column_text(statement, 0);
        if (value) {
            safe_strcpy(out, value, capacity, 0);
            found = true;
        }
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(get_db_mutex());
    return found;
}

static storage_target_t archive_target(const char *bucket, bool enabled) {
    storage_target_t target = {0};
    safe_strcpy(target.name, bucket, sizeof(target.name), 0);
    safe_strcpy(target.target_type, "s3", sizeof(target.target_type), 0);
    safe_strcpy(target.storage_class, "cold", sizeof(target.storage_class), 0);
    safe_strcpy(target.endpoint, getenv("LIGHTNVR_TEST_S3_ENDPOINT"), sizeof(target.endpoint), 0);
    safe_strcpy(target.region, "fixture-region", sizeof(target.region), 0);
    safe_strcpy(target.bucket, bucket, sizeof(target.bucket), 0);
    safe_strcpy(target.credential_ref, "fixture", sizeof(target.credential_ref), 0);
    snprintf(target.root_path, sizeof(target.root_path), "s3://%s/instance", bucket);
    target.enabled = enabled;
    target.high_watermark_pct = 90;
    target.low_watermark_pct = 80;
    return target;
}

static uint64_t recording(bool protect) {
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    fwrite(payload, 1, strlen(payload), file);
    fclose(file);
    recording_metadata_t metadata = {0};
    safe_strcpy(metadata.stream_name, "archive-camera", sizeof(metadata.stream_name), 0);
    safe_strcpy(metadata.file_path, source_path, sizeof(metadata.file_path), 0);
    safe_strcpy(metadata.storage_target_uuid, source_uuid, sizeof(metadata.storage_target_uuid), 0);
    safe_strcpy(metadata.object_key, "clip.mp4", sizeof(metadata.object_key), 0);
    safe_strcpy(metadata.codec, "h264", sizeof(metadata.codec), 0);
    safe_strcpy(metadata.trigger_type, "continuous", sizeof(metadata.trigger_type), 0);
    metadata.start_time = time(NULL) - 10 * 86400;
    metadata.end_time = metadata.start_time + 60;
    metadata.is_complete = true;
    metadata.size_bytes = strlen(payload);
    metadata.retention_override_days = -1;
    metadata.retention_tier = RETENTION_TIER_STANDARD;
    uint64_t id = add_recording_metadata(&metadata);
    TEST_ASSERT_NOT_EQUAL_UINT64(0, id);
    if (protect) TEST_ASSERT_EQUAL_INT(0, set_recording_protected(id, true));
    return id;
}

void setUp(void) {
    commit_reverify_failure = commit_reverify_calls = 0;
    fail_restore_source_verify = false;
    conflict_restore_source_verify = false;
    cancel_restore_source_verify = false;
    isolated_attestation_dir[0] = '\0';
    const char *archive_cache_mb = getenv("LIGHTNVR_ARCHIVE_CACHE_MB");
    saved_archive_cache_mb = archive_cache_mb ? strdup(archive_cache_mb) : NULL;
    if (archive_cache_mb) TEST_ASSERT_NOT_NULL(saved_archive_cache_mb);
    const char *credentials_dir = getenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR");
    saved_archive_credentials_dir = credentials_dir ? strdup(credentials_dir) : NULL;
    if (credentials_dir) TEST_ASSERT_NOT_NULL(saved_archive_credentials_dir);
    const char *storage_read_only = getenv("LIGHTNVR_STORAGE_READ_ONLY");
    saved_storage_read_only = storage_read_only ? strdup(storage_read_only) : NULL;
    if (storage_read_only) TEST_ASSERT_NOT_NULL(saved_storage_read_only);
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CACHE_MB", "64", 1));
    TEST_ASSERT_EQUAL_INT(0, unsetenv("LIGHTNVR_STORAGE_READ_ONLY"));
    reader_progress = NULL;
    reader_progress_context = NULL;
    deny_recording_reads = false;
    private_readers = 0;
    capture_lease_timers = false;
    captured_timer_count = 0;
    g_config.web_auth_enabled = false;
    g_config.generate_thumbnails = true;
    g_config.demo_mode = false;
    sql("DELETE FROM storage_deletion_objects;DELETE FROM storage_deletions;"
        "DELETE FROM storage_read_leases;DELETE FROM storage_retrieval_jobs;"
        "DELETE FROM storage_migration_jobs;DELETE FROM storage_recording_copies;"
        "DELETE FROM detections;DELETE FROM recordings;DELETE FROM storage_policies;DELETE FROM storage_policy_versions;"
        "DELETE FROM storage_pool_members;DELETE FROM storage_pools;"
        "DELETE FROM storage_targets;DELETE FROM audit_events;");
    unlink(source_path);
    TEST_ASSERT_EQUAL_INT(0, db_storage_target_bootstrap_default(root, source_uuid));
}
void tearDown(void) {
    fail_download_stat_path = NULL;
    fail_restore_stat_at = change_restore_stat_at = restore_stat_calls = 0;
    restore_stat_path[0] = '\0';
    invalid_source_stat_path = NULL;
    fail_download_fdopen_path = NULL;
    if (saved_archive_cache_mb) {
        TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CACHE_MB", saved_archive_cache_mb, 1));
        free(saved_archive_cache_mb);
        saved_archive_cache_mb = NULL;
    } else {
        TEST_ASSERT_EQUAL_INT(0, unsetenv("LIGHTNVR_ARCHIVE_CACHE_MB"));
    }
    if (saved_archive_credentials_dir) {
        TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", saved_archive_credentials_dir, 1));
        free(saved_archive_credentials_dir);
        saved_archive_credentials_dir = NULL;
    } else {
        TEST_ASSERT_EQUAL_INT(0, unsetenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR"));
    }
    if (saved_storage_read_only) {
        TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_STORAGE_READ_ONLY", saved_storage_read_only, 1));
        free(saved_storage_read_only);
        saved_storage_read_only = NULL;
    } else {
        TEST_ASSERT_EQUAL_INT(0, unsetenv("LIGHTNVR_STORAGE_READ_ONLY"));
    }
    if (isolated_attestation_dir[0]) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/fixture.lifecycle.json", isolated_attestation_dir);
        unlink(path);
        snprintf(path, sizeof(path), "%s/fixture", isolated_attestation_dir);
        unlink(path);
        TEST_ASSERT_EQUAL_INT(0, rmdir(isolated_attestation_dir));
        isolated_attestation_dir[0] = '\0';
    }
    reader_progress = NULL;
    reader_progress_context = NULL;
    deny_recording_reads = false;
    sqlite3_progress_handler(get_db_handle(), 0, NULL, NULL);
    unlink(source_path);
}

static storage_migration_job_t move_recording(uint64_t id, storage_target_t *target) {
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(target));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, target->uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    return job;
}

static void check_commit_reverification_failure(int failure, const char *expected_state) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("commit-recheck", true);
    commit_reverify_failure = failure;
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_INT(2, commit_reverify_calls);
    TEST_ASSERT_EQUAL_STRING(expected_state, job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(source_uuid, metadata.storage_target_uuid);
}

static void test_changed_s3_destination_blocks_catalog_commit(void) {
    check_commit_reverification_failure(STORAGE_S3_CONFLICT, "failed");
}

static void test_transient_s3_reverification_failure_remains_retryable(void) {
    check_commit_reverification_failure(STORAGE_S3_ERROR, "retry_wait");
}

static void test_interrupted_s3_reverification_without_operator_cancel_retries(void) {
    check_commit_reverification_failure(STORAGE_S3_CANCELLED, "retry_wait");
}

static void test_verified_archive_and_retrieval(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("archive", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING("", metadata.file_path);
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
    char path[512], error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    char content[128] = {0};
    TEST_ASSERT_EQUAL_UINT(strlen(payload), fread(content, 1, sizeof(content)-1, file));
    fclose(file);
    TEST_ASSERT_EQUAL_STRING(payload, content);
    unlink(path);
}

static void test_verification_failure_preserves_source(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("corrupt", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_NOT_EQUAL_INT(0, strcmp("completed", job.state));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(source_uuid, metadata.storage_target_uuid);
}

static void test_protected_recording_archives_after_ordinary_expiry(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("protected", true);
    TEST_ASSERT_EQUAL_INT(0, db_storage_target_create(&target));
    storage_policy_t policy = {0};
    safe_strcpy(policy.name, "protected archive", sizeof(policy.name), 0);
    safe_strcpy(policy.selector_json, "{\"version\":1,\"expression\":{\"op\":\"all\"}}", sizeof(policy.selector_json), 0);
    safe_strcpy(policy.primary_target_uuid, source_uuid, sizeof(policy.primary_target_uuid), 0);
    safe_strcpy(policy.migration_target_uuid, target.uuid, sizeof(policy.migration_target_uuid), 0);
    safe_strcpy(policy.fallback_mode, "pause", sizeof(policy.fallback_mode), 0);
    policy.enabled = true; policy.required_copy_count = 1;
    policy.maximum_retention_days = 1; policy.archive_protected = true;
    policy.archive_after_seconds = 0; policy.hot_residency_seconds = 0;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POLICY_OK, db_storage_policy_create(&policy));
    char query[512];
    snprintf(query, sizeof(query), "UPDATE recordings SET storage_policy_uuid='%s',placement_reason='policy-primary:%s' WHERE id=%llu;",
             policy.uuid, policy.uuid, (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_schedule(16));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE protected=1 AND file_path='';"));
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_delete(id, "retention", NULL));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings;"));
}

static void test_archive_budget_queues_only_needed_oldest_recordings(void) {
    storage_target_t target = archive_target("budget-cleanup", true);
    target.archive_budget_bytes = 220;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));

    uint64_t ids[4];
    for (int i = 0; i < 4; i++) {
        ids[i] = recording(i == 0);
        char query[1024];
        snprintf(query, sizeof(query),
            "UPDATE recordings SET storage_target_uuid='%s',file_path='',"
            "object_key='recordings/budget-%d.mp4',size_bytes=100,"
            "start_time=strftime('%%s','now')-%d*86400 WHERE id=%llu;",
            target.uuid, i, 20 - i, (unsigned long long)ids[i]);
        sql(query);
    }
    TEST_ASSERT_EQUAL_INT(400, scalar("SELECT recording_bytes FROM storage_targets WHERE target_type='s3';"));
    TEST_ASSERT_EQUAL_INT(2, db_storage_lifecycle_enforce_archive_budgets(4));
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_enforce_archive_budgets(4));

    char query[256];
    snprintf(query, sizeof(query), "SELECT deletion_pending FROM recordings WHERE id=%llu;",
             (unsigned long long)ids[0]);
    TEST_ASSERT_EQUAL_INT(0, scalar(query));
    snprintf(query, sizeof(query), "SELECT deletion_pending FROM recordings WHERE id=%llu;",
             (unsigned long long)ids[1]);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
    snprintf(query, sizeof(query), "SELECT deletion_pending FROM recordings WHERE id=%llu;",
             (unsigned long long)ids[2]);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
    snprintf(query, sizeof(query), "SELECT deletion_pending FROM recordings WHERE id=%llu;",
             (unsigned long long)ids[3]);
    TEST_ASSERT_EQUAL_INT(0, scalar(query));
}

static void test_archive_budget_rechecks_current_eligibility(void) {
    storage_target_t target = archive_target("budget-recheck", true);
    target.archive_budget_bytes = 1;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    uint64_t id = recording(false);
    char query[512];
    snprintf(query, sizeof(query),
        "UPDATE recordings SET storage_target_uuid='%s',file_path='',"
        "object_key='recordings/recheck.mp4',size_bytes=100,"
        "start_time=strftime('%%s','now')-20*86400 WHERE id=%llu;",
        target.uuid, (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(100, scalar("SELECT recording_bytes FROM storage_targets WHERE target_type='s3';"));

    snprintf(query, sizeof(query),
        "UPDATE storage_targets SET archive_budget_bytes=200 WHERE uuid='%s';",
        target.uuid);
    sql(query);
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_delete_archive_budget(id));
    snprintf(query, sizeof(query),
        "UPDATE storage_targets SET archive_budget_bytes=1 WHERE uuid='%s';",
        target.uuid);
    sql(query);
    snprintf(query, sizeof(query),
        "UPDATE recordings SET retention_override_days=0 WHERE id=%llu;",
        (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_delete_archive_budget(id));
    snprintf(query, sizeof(query),
        "UPDATE recordings SET retention_override_days=-1 WHERE id=%llu;",
        (unsigned long long)id);
    sql(query);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, storage_recording_delete_archive_budget(id));
}

static void test_archive_budget_respects_policy_minimum_retention(void) {
    storage_target_t target = archive_target("budget-minimum", true);
    target.archive_budget_bytes = 1;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));

    storage_policy_t policy = {0};
    safe_strcpy(policy.name, "budget minimum", sizeof(policy.name), 0);
    safe_strcpy(policy.selector_json, "{\"version\":1,\"expression\":{\"op\":\"all\"}}",
                sizeof(policy.selector_json), 0);
    safe_strcpy(policy.primary_target_uuid, source_uuid,
                sizeof(policy.primary_target_uuid), 0);
    safe_strcpy(policy.migration_target_uuid, target.uuid,
                sizeof(policy.migration_target_uuid), 0);
    safe_strcpy(policy.fallback_mode, "pause", sizeof(policy.fallback_mode), 0);
    policy.enabled = true;
    policy.required_copy_count = 1;
    policy.minimum_retention_days = 30;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POLICY_OK, db_storage_policy_create(&policy));

    uint64_t id = recording(false);
    char query[1024];
    snprintf(query, sizeof(query),
        "UPDATE recordings SET storage_target_uuid='%s',file_path='',"
        "object_key='recordings/minimum.mp4',size_bytes=100,"
        "storage_policy_uuid='%s',storage_policy_version=%lld WHERE id=%llu;",
        target.uuid, policy.uuid, (long long)policy.revision,
        (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_enforce_archive_budgets(4));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=1;"));
}

static void test_archive_budget_does_not_delete_primary_for_replica_usage(void) {
    storage_target_t target = archive_target("budget-replica", true);
    target.archive_budget_bytes = 200;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    uint64_t id = recording(false);
    char query[512];
    snprintf(query, sizeof(query),
        "UPDATE recordings SET storage_target_uuid='%s',file_path='',"
        "object_key='recordings/primary.mp4',size_bytes=100 WHERE id=%llu;"
        "UPDATE storage_targets SET replica_bytes=500 WHERE uuid='%s';",
        target.uuid, (unsigned long long)id, target.uuid);
    sql(query);
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_enforce_archive_budgets(4));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=1;"));
}

static int stop_runaway_lifecycle_query(void *context) {
    int *callbacks = context;
    // Count SQLite instructions instead of wall time so slow CI machines use
    // the same budget. A recording-by-job nested scan exceeds this by far.
    return ++*callbacks > 2000;
}

static void test_lifecycle_scheduler_with_large_migration_backlog(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("backlog", true);
    TEST_ASSERT_EQUAL_INT(0, db_storage_target_create(&target));
    storage_policy_t policy = {0};
    safe_strcpy(policy.name, "backlog archive", sizeof(policy.name), 0);
    safe_strcpy(policy.selector_json, "{\"version\":1,\"expression\":{\"op\":\"all\"}}", sizeof(policy.selector_json), 0);
    safe_strcpy(policy.primary_target_uuid, source_uuid, sizeof(policy.primary_target_uuid), 0);
    safe_strcpy(policy.migration_target_uuid, target.uuid, sizeof(policy.migration_target_uuid), 0);
    safe_strcpy(policy.fallback_mode, "pause", sizeof(policy.fallback_mode), 0);
    policy.enabled = true;
    policy.required_copy_count = 1;
    policy.archive_after_seconds = 21600;
    policy.hot_residency_seconds = 21600;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POLICY_OK, db_storage_policy_create(&policy));

    char query[4096];
    snprintf(query, sizeof(query),
        "UPDATE recordings SET storage_policy_uuid='%s',storage_policy_version=%lld WHERE id=%llu;"
        "WITH RECURSIVE batch(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM batch WHERE n<2000) "
        "INSERT INTO recordings(stream_name,camera_uuid,file_path,start_time,end_time,size_bytes,"
        "is_complete,storage_target_uuid,object_key,storage_policy_uuid,storage_policy_version,"
        "retention_override_days,trigger_type) "
        "SELECT stream_name,camera_uuid,file_path||'.'||n,start_time,end_time,size_bytes,1,"
        "storage_target_uuid,'backlog/'||n,storage_policy_uuid,storage_policy_version,-1,trigger_type "
        "FROM recordings,batch WHERE id=%llu;"
        "INSERT INTO storage_migration_jobs(uuid,recording_id,source_target_uuid,source_object_key,"
        "destination_target_uuid,destination_object_key,state,bytes_total) "
        "SELECT printf('00000000-0000-4000-8000-%%012d',id),id,storage_target_uuid,object_key,"
        "'%s','archive/'||id,CASE id%%3 WHEN 0 THEN 'failed' WHEN 1 THEN 'cancelled' ELSE 'queued' END,"
        "size_bytes FROM recordings WHERE id<>%llu;",
        policy.uuid, (long long)policy.revision, (unsigned long long)id,
        (unsigned long long)id, target.uuid, (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(2000, scalar("SELECT count(*) FROM storage_migration_jobs;"));

    int callbacks = 0;
    reader_progress = stop_runaway_lifecycle_query;
    reader_progress_context = &callbacks;
    int scheduled = db_storage_lifecycle_schedule(16);
    reader_progress = NULL;
    reader_progress_context = NULL;
    TEST_ASSERT_GREATER_THAN(0, callbacks);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, scheduled,
        "Scheduling must not scan every migration job for each recording");
    // Failed/cancelled transfers remain excluded, just as queued transfers do.
    // Only the one recording without any existing job should be scheduled.
    TEST_ASSERT_EQUAL_INT(2001, scalar("SELECT count(*) FROM storage_migration_jobs;"));
    snprintf(query, sizeof(query), "SELECT count(*) FROM storage_migration_jobs WHERE recording_id=%llu;",
             (unsigned long long)id);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
}

static void populate_recording_history(void) {
    recording(false);
    sql("WITH RECURSIVE batch(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM batch WHERE n<50000) "
        "INSERT INTO recordings(stream_name,file_path,start_time,end_time,size_bytes,is_complete,"
        "storage_target_uuid,retention_override_days) SELECT stream_name,file_path||'.'||n,"
        "start_time,end_time,size_bytes,1,storage_target_uuid,-1 FROM recordings,batch WHERE id="
        "(SELECT min(id) FROM recordings);");
}

static void test_empty_policy_view_does_not_scan_recording_history(void) {
    populate_recording_history();
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policies;"));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policy_versions;"));
    int callbacks = 0;
    sqlite3_progress_handler(get_db_handle(), 1000, stop_runaway_lifecycle_query, &callbacks);
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_recording_policies;"));
    sqlite3_progress_handler(get_db_handle(), 0, NULL, NULL);
    TEST_ASSERT_LESS_THAN_MESSAGE(10, callbacks, "Empty policy view must do constant work");
    deny_recording_reads = true;
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_schedule(16));
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_expire(32));
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_reconcile());
    deny_recording_reads = false;
    TEST_ASSERT_EQUAL_INT(3, private_readers);
}

static void create_history_policy(void) {
    char query[1024];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_policies(uuid,name,selector_json,primary_target_uuid,enabled,"
        "required_copy_count,maximum_retention_days) VALUES("
        "'11111111-1111-4111-8111-111111111111','history','{}','%s',1,1,1);"
        "UPDATE recordings SET storage_policy_uuid='11111111-1111-4111-8111-111111111111',"
        "storage_policy_version=1;", source_uuid);
    sql(query);
    sql("UPDATE storage_targets SET health_status='healthy';");
}

static void test_policy_view_preserves_revision_and_legacy_fallback(void) {
    uint64_t id = recording(false);
    create_history_policy();
    sql("UPDATE storage_policies SET revision=2,maximum_retention_days=7;");
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT maximum_retention_days FROM storage_recording_policies;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_recording_policies;"));
    const double multipliers[] = {1.0, 1.0, 1.0, 1.0};
    recording_metadata_t candidate;
    TEST_ASSERT_EQUAL_INT(1, get_recordings_for_tiered_retention(
        "archive-camera", 30, multipliers, &candidate, 1));
    TEST_ASSERT_EQUAL_UINT64(id, candidate.id);
    TEST_ASSERT_EQUAL_INT(1, get_recordings_for_tiered_retention(
        NULL, 30, multipliers, &candidate, 1));
    TEST_ASSERT_EQUAL_UINT64(id, candidate.id);
    sql("UPDATE recordings SET storage_policy_version=NULL;");
    TEST_ASSERT_EQUAL_INT(7, scalar("SELECT maximum_retention_days FROM storage_recording_policies;"));
    sql("UPDATE recordings SET storage_policy_uuid=NULL,placement_reason='policy-primary:11111111-1111-4111-8111-111111111111';");
    TEST_ASSERT_EQUAL_INT(7, scalar("SELECT maximum_retention_days FROM storage_recording_policies;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_recording_policies;"));
}

static void test_historical_policy_survives_current_policy_deletion(void) {
    recording(false);
    create_history_policy();
    sql("DELETE FROM storage_policies;");
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policies;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_policy_versions;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_recording_policies;"));
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_expire(16));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
}

static void test_replica_round_robin_cursor_persists(void) {
    storage_target_t first = archive_target("replica-first", true);
    storage_target_t second = archive_target("replica-second", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&first));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&second));
    char query[512];
    snprintf(query, sizeof(query),
        "UPDATE storage_targets SET available_bytes=100000 WHERE uuid IN ('%s','%s');",
        first.uuid, second.uuid);
    sql(query);
    storage_pool_t pool = {0};
    safe_strcpy(pool.name, "replica round robin", sizeof(pool.name), 0);
    safe_strcpy(pool.strategy, "round_robin", sizeof(pool.strategy), 0);
    pool.enabled = true;
    pool.member_count = 2;
    safe_strcpy(pool.members[0].target_uuid, first.uuid,
                sizeof(pool.members[0].target_uuid), 0);
    safe_strcpy(pool.members[1].target_uuid, second.uuid,
                sizeof(pool.members[1].target_uuid), 0);
    pool.members[0].weight = pool.members[1].weight = 1;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POOL_OK, db_storage_pool_create(&pool));

    storage_policy_t policy = {0};
    safe_strcpy(policy.name, "replica cursor", sizeof(policy.name), 0);
    safe_strcpy(policy.selector_json, "{\"version\":1,\"expression\":{\"op\":\"all\"}}",
                sizeof(policy.selector_json), 0);
    safe_strcpy(policy.primary_target_uuid, source_uuid,
                sizeof(policy.primary_target_uuid), 0);
    safe_strcpy(policy.replication_pool_uuid, pool.uuid,
                sizeof(policy.replication_pool_uuid), 0);
    safe_strcpy(policy.fallback_mode, "pause", sizeof(policy.fallback_mode), 0);
    policy.enabled = true;
    policy.required_copy_count = 2;
    policy.archive_after_seconds = -1;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POLICY_OK, db_storage_policy_create(&policy));
    uint64_t ids[2] = {recording(false), recording(false)};
    for (int i = 0; i < 2; i++) {
        snprintf(query, sizeof(query),
            "UPDATE recordings SET storage_policy_uuid='%s',"
            "placement_reason='policy-primary:%s' WHERE id=%llu;",
            policy.uuid, policy.uuid, (unsigned long long)ids[i]);
        sql(query);
    }
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_schedule(1));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POOL_OK, db_storage_pool_get(pool.uuid, &pool));
    TEST_ASSERT_EQUAL_INT(1, pool.allocation_cursor);
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_schedule(1));
    snprintf(query, sizeof(query),
        "SELECT count(*) FROM storage_migration_jobs WHERE operation='copy' "
        "AND destination_target_uuid='%s';", first.uuid);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
    snprintf(query, sizeof(query),
        "SELECT count(*) FROM storage_migration_jobs WHERE operation='copy' "
        "AND destination_target_uuid='%s';", second.uuid);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POOL_OK, db_storage_pool_get(pool.uuid, &pool));
    TEST_ASSERT_EQUAL_INT(0, pool.allocation_cursor);
}

static void test_failed_migration_uses_recording_policy_uuid_for_violation(void) {
    uint64_t id = recording(false);
    create_history_policy();
    storage_target_t target = archive_target("failed-policy-job", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    char query[1024];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_migration_jobs(uuid,recording_id,source_target_uuid,"
        "source_object_key,destination_target_uuid,destination_object_key,state,"
        "bytes_total,last_error) VALUES('22222222-2222-4222-8222-222222222222',"
        "%llu,'%s','clip.mp4','%s','archive/clip.mp4','failed',100,'fixture failure');",
        (unsigned long long)id, source_uuid, target.uuid);
    sql(query);
    TEST_ASSERT_GREATER_THAN_INT(0, db_storage_lifecycle_reconcile());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_policy_violations "
        "WHERE violation_type='migration_failed' AND resolved_at IS NULL;"));

    storage_target_t other = archive_target("other-failed-policy-job", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&other));
    snprintf(query, sizeof(query),
        "INSERT INTO storage_migration_jobs(uuid,recording_id,operation,source_target_uuid,"
        "source_object_key,destination_target_uuid,destination_object_key,state,bytes_total) "
        "VALUES('33333333-3333-4333-8333-333333333333',%llu,'copy','%s','clip.mp4',"
        "'%s','archive/clip.mp4','completed',100),"
        "('44444444-4444-4444-8444-444444444444',%llu,'move','%s','clip.mp4',"
        "'%s','archive/clip.mp4','completed',100);",
        (unsigned long long)id, source_uuid, target.uuid,
        (unsigned long long)id, source_uuid, other.uuid);
    sql(query);
    TEST_ASSERT_GREATER_THAN_INT(0, db_storage_lifecycle_reconcile());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_policy_violations "
        "WHERE violation_type='migration_failed' AND resolved_at IS NULL;"));

    snprintf(query, sizeof(query),
        "INSERT INTO storage_migration_jobs(uuid,recording_id,operation,source_target_uuid,"
        "source_object_key,destination_target_uuid,destination_object_key,state,bytes_total) "
        "VALUES('55555555-5555-4555-8555-555555555555',%llu,'move','%s','clip.mp4',"
        "'%s','archive/clip.mp4','completed',100);",
        (unsigned long long)id, source_uuid, target.uuid);
    sql(query);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, db_storage_lifecycle_reconcile());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policy_violations "
        "WHERE violation_type='migration_failed' AND resolved_at IS NULL;"));
}

static pthread_mutex_t scan_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t scan_condition = PTHREAD_COND_INITIALIZER;
static bool scan_paused, release_scan, scan_finished;
static int pause_scan(void *unused) {
    (void)unused;
    pthread_mutex_lock(&scan_mutex);
    if (!scan_paused) {
        scan_paused = true;
        pthread_cond_broadcast(&scan_condition);
        while (!release_scan) pthread_cond_wait(&scan_condition, &scan_mutex);
    }
    pthread_mutex_unlock(&scan_mutex);
    return 0;
}

static void *run_background_lifecycle(void *context) {
    int *result = context;
    *result = db_storage_lifecycle_reconcile();
    pthread_mutex_lock(&scan_mutex);
    scan_finished = true;
    pthread_cond_broadcast(&scan_condition);
    pthread_mutex_unlock(&scan_mutex);
    return NULL;
}

static void test_api_responsive_during_lifecycle_scan(void) {
    populate_recording_history();
    create_history_policy();
    scan_paused = false;
    release_scan = false;
    scan_finished = false;
    reader_progress = pause_scan;
    reader_progress_context = NULL;
    int result = -1;
    pthread_t background;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&background, NULL, run_background_lifecycle, &result));
    struct timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += 10;
    pthread_mutex_lock(&scan_mutex);
    int wait_result = 0;
    while (!scan_paused && wait_result == 0)
        wait_result = pthread_cond_timedwait(&scan_condition, &scan_mutex, &deadline);
    bool paused = scan_paused;
    pthread_mutex_unlock(&scan_mutex);
    /* Avoid a deadlocked regression test if maintenance regains the mutex. */
    int lock_result = pthread_mutex_trylock(get_db_mutex());
    if (lock_result == 0) pthread_mutex_unlock(get_db_mutex());
    int status = 0;
    if (paused && lock_result == 0) {
        http_request_t request;
        http_response_t response;
        http_request_init(&request);
        http_response_init(&response);
        request.method = HTTP_METHOD_GET;
        handle_get_storage_policies(&request, &response);
        status = response.status_code;
        http_response_free(&response);
    }
    pthread_mutex_lock(&scan_mutex);
    release_scan = true;
    pthread_cond_broadcast(&scan_condition);
    pthread_mutex_unlock(&scan_mutex);
    struct timespec join_deadline;
    if (clock_gettime(CLOCK_REALTIME, &join_deadline) != 0) {
        perror("FATAL: starting lifecycle join timer");
        abort();
    }
    join_deadline.tv_sec += 10;
    pthread_mutex_lock(&scan_mutex);
    while (!scan_finished &&
           pthread_cond_timedwait(&scan_condition, &scan_mutex, &join_deadline) == 0) {}
    bool finished = scan_finished;
    pthread_mutex_unlock(&scan_mutex);
    if (!finished) {
        fprintf(stderr, "FATAL: timed out waiting for lifecycle thread completion\n");
        abort();
    }
    TEST_ASSERT_EQUAL_INT(0, pthread_join(background, NULL));
    reader_progress = NULL;
    TEST_ASSERT_TRUE_MESSAGE(paused, "Background read must run on a private connection");
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lock_result, "API mutex must remain available during scan");
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_INT(0, result);
}

static int batch_writes, largest_batch, write_commits;
static int trace_lifecycle_writes(unsigned event, void *context, void *statement,
                                  void *sql_text) {
    static const char insert_prefix[] = "INSERT INTO storage_policy_violations";
    static const char update_prefix[] = "UPDATE storage_policy_violations";
    (void)event; (void)context; (void)statement;
    const char *text = sql_text;
    if (!strncmp(text, "BEGIN", 5)) batch_writes = 0;
    if (!strncmp(text, insert_prefix, sizeof(insert_prefix) - 1) ||
        !strncmp(text, update_prefix, sizeof(update_prefix) - 1)) batch_writes++;
    if (!strncmp(text, "COMMIT", 6)) {
        write_commits++;
        if (batch_writes > largest_batch) largest_batch = batch_writes;
    }
    return 0;
}

static void test_reconcile_batches_violation_writes_and_resolutions(void) {
    recording(false);
    create_history_policy();
    sql("WITH RECURSIVE batch(n) AS (VALUES(1) UNION ALL SELECT n+1 FROM batch WHERE n<129) "
        "INSERT INTO recordings(stream_name,file_path,start_time,end_time,is_complete,"
        "storage_policy_uuid,storage_policy_version) SELECT stream_name,file_path||'.'||n,"
        "start_time,end_time,1,storage_policy_uuid,storage_policy_version FROM recordings,batch;"
        "UPDATE storage_policies SET revision=2,required_copy_count=2;"
        "UPDATE recordings SET storage_policy_version=2;");
    batch_writes = largest_batch = write_commits = 0;
    sqlite3_trace_v2(get_db_handle(), SQLITE_TRACE_STMT, trace_lifecycle_writes, NULL);
    int active = db_storage_lifecycle_reconcile();
    sqlite3_trace_v2(get_db_handle(), 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(130, active);
    TEST_ASSERT_EQUAL_INT(3, write_commits);
    TEST_ASSERT_EQUAL_INT(64, largest_batch);
    TEST_ASSERT_EQUAL_INT(130, scalar("SELECT count(*) FROM storage_policy_violations WHERE resolved_at IS NULL;"));
    sql("UPDATE recordings SET is_complete=0;");
    batch_writes = largest_batch = write_commits = 0;
    sqlite3_trace_v2(get_db_handle(), SQLITE_TRACE_STMT, trace_lifecycle_writes, NULL);
    active = db_storage_lifecycle_reconcile();
    sqlite3_trace_v2(get_db_handle(), 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(0, active);
    TEST_ASSERT_EQUAL_INT(3, write_commits);
    TEST_ASSERT_EQUAL_INT(64, largest_batch);
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policy_violations WHERE resolved_at IS NULL;"));
}

static void test_reconcile_read_failure_preserves_violations(void) {
    recording(false);
    create_history_policy();
    sql("INSERT INTO storage_policy_violations(uuid,policy_uuid,scope_key,violation_type) "
        "VALUES('old','11111111-1111-4111-8111-111111111111','policy','minimum_retention');");
    deny_recording_reads = true;
    TEST_ASSERT_EQUAL_INT(-1, db_storage_lifecycle_reconcile());
    TEST_ASSERT_EQUAL_INT(-1, db_storage_lifecycle_expire(16));
    TEST_ASSERT_EQUAL_INT(-1, db_storage_lifecycle_schedule(16));
    deny_recording_reads = false;
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_policy_violations WHERE resolved_at IS NULL;"));
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_reconcile());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_policy_violations WHERE resolved_at IS NULL;"));
}


static void test_failed_delete_retains_inventory_until_retry(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("delete-retry", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "retention", NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=1;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_deletion_objects WHERE state='retry_wait';"));
    TEST_ASSERT_NOT_EQUAL_INT(0, set_recording_protected(id, true));
    sql("UPDATE storage_deletion_objects SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_deletions WHERE completed_at IS NOT NULL;"));
}

static void test_unsafe_bucket_configuration_rejected(void) {
    char error[256];
    storage_target_t target = archive_target(".", false);
    TEST_ASSERT_FALSE(storage_s3_validate(&target, error, sizeof(error)));
    target = archive_target("..", false);
    TEST_ASSERT_FALSE(storage_s3_validate(&target, error, sizeof(error)));
    target = archive_target("valid.bucket", false);
    TEST_ASSERT_TRUE(storage_s3_validate(&target, error, sizeof(error)));
    target = archive_target("versioned", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_UNAVAILABLE, db_storage_target_create(&target));
    target = archive_target("expiry", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_UNAVAILABLE, db_storage_target_create(&target));
    target = archive_target("abort-only", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    target = archive_target("public", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_UNAVAILABLE, db_storage_target_create(&target));
    target = archive_target("archive", false);
    safe_strcpy(target.credential_ref, "../fixture", sizeof(target.credential_ref), 0);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_INVALID, db_storage_target_validate(&target, error, sizeof(error)));
}

/* Run the resume half in a new image so no inherited mutex or library state
 * can make a forked child look like a successful process restart. */
typedef struct {
    unsigned long init_calls;
    unsigned long part_uploads;
    unsigned long completed_part_reuploads;
    char last_part_upload_id[256];
} multipart_fixture_stats_t;

typedef struct { char data[512]; size_t used; } fixture_stats_response_t;
static size_t fixture_stats_write(char *data, size_t size, size_t count, void *context) {
    fixture_stats_response_t *response = context;
    size_t bytes = size * count;
    if (bytes >= sizeof(response->data) - response->used) return 0;
    memcpy(response->data + response->used, data, bytes);
    response->used += bytes;
    response->data[response->used] = '\0';
    return bytes;
}

static bool fixture_s3_stats(multipart_fixture_stats_t *stats) {
    const char *endpoint = getenv("LIGHTNVR_TEST_S3_ENDPOINT");
    if (!endpoint) return false;
    char url[512];
    int length = snprintf(url, sizeof(url), "%s/__fixture_stats?bucket=multipart-retry", endpoint);
    if (length <= 0 || (size_t)length >= sizeof(url)) return false;
    CURL *curl = curl_easy_init();
    if (!curl) return false;
    fixture_stats_response_t response = {{0}, 0};
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, fixture_stats_write);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);
    CURLcode result = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (result != CURLE_OK || status != 200) {
        fprintf(stderr, "Fixture stats request failed: curl=%d HTTP=%ld\n", (int)result, status);
        return false;
    }
    cJSON *json = cJSON_Parse(response.data);
    if (!json) {
        fprintf(stderr, "Fixture stats response invalid: %s\n", response.data);
        return false;
    }
    cJSON *init = cJSON_GetObjectItemCaseSensitive(json, "init_calls");
    cJSON *parts = cJSON_GetObjectItemCaseSensitive(json, "part_uploads");
    cJSON *reuploads = cJSON_GetObjectItemCaseSensitive(json, "completed_part_reuploads");
    cJSON *last = cJSON_GetObjectItemCaseSensitive(json, "last_part_upload_id");
    bool valid = cJSON_IsNumber(init) && cJSON_IsNumber(parts) &&
        cJSON_IsNumber(reuploads) && cJSON_IsString(last);
    if (valid) {
        stats->init_calls = (unsigned long)init->valuedouble;
        stats->part_uploads = (unsigned long)parts->valuedouble;
        stats->completed_part_reuploads = (unsigned long)reuploads->valuedouble;
        safe_strcpy(stats->last_part_upload_id, last->valuestring,
                    sizeof(stats->last_part_upload_id), 0);
    }
    cJSON_Delete(json);
    if (!valid) fprintf(stderr, "Fixture stats fields missing: %s\n", response.data);
    return valid;
}

static int multipart_resume_helper(char **args) {
    const char *catalog = args[2], *fixture_root = args[3];
    const char *recording_path = args[4], *job_uuid = args[5];
    const char *prior_upload_id = args[6];
    uint64_t expected_size = strtoull(args[7], NULL, 10);
    uint64_t expected_hash = strtoull(args[8], NULL, 10);
    safe_strcpy(g_config.storage_path, fixture_root, sizeof(g_config.storage_path), 0);
    if (init_database_ex(catalog, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK) != 0) return 1;

    char query[512], upload_id_after[256] = {0};
    snprintf(query, sizeof(query),
             "SELECT upload_id FROM storage_migration_jobs WHERE uuid='%s';", job_uuid);
    if (!database_text(query, upload_id_after, sizeof(upload_id_after)) ||
        strcmp(prior_upload_id, upload_id_after) != 0) return 3;
    if (sql_noassert("UPDATE storage_migration_jobs SET next_attempt_at=0;") != SQLITE_OK)
        return 4;

    /* Snapshot fixture-side multipart behavior before resume processing. */
    multipart_fixture_stats_t before, after;
    if (!fixture_s3_stats(&before)) return 12;

    if (storage_migration_process_one() != 1) return 5;
    storage_migration_job_t resumed_job;
    if (db_storage_migration_get(job_uuid, &resumed_job) != DB_STORAGE_MIGRATION_OK ||
        strcmp(resumed_job.state, "completed") != 0)
        return 6;

    /* Resume must not start a new multipart upload or resend already-finished parts. */
    if (!fixture_s3_stats(&after)) return 13;
    if (after.init_calls != before.init_calls) return 14;
    if (after.completed_part_reuploads != before.completed_part_reuploads) return 15;
    if (after.part_uploads <= before.part_uploads) return 16;

    /* During resume, requests must continue using the original upload id. */
    if (strcmp(after.last_part_upload_id, prior_upload_id) != 0) return 17;

    snprintf(query, sizeof(query),
             "SELECT upload_id FROM storage_migration_jobs WHERE uuid='%s';", job_uuid);
    char completed_upload_id[256] = {0};
    if (!database_text(query, completed_upload_id, sizeof(completed_upload_id)) ||
        completed_upload_id[0] != '\0') return 6;
    if (access(recording_path, F_OK) == 0) return 7;

    storage_target_t target;
    if (db_storage_target_get(resumed_job.destination_target_uuid, &target) != DB_STORAGE_TARGET_OK)
        return 8;
    char verified_path[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(verified_path, sizeof(verified_path), "%s/multipart-verified.bin", fixture_root);
    if (storage_s3_download(&target, resumed_job.destination_object_key, verified_path,
                            expected_size, resumed_job.checksum, NULL, error) != STORAGE_S3_OK)
        return 9;
    FILE *archived = fopen(verified_path, "rb");
    if (!archived) return 10;
    uint64_t archived_hash = 14695981039346656037ULL, archived_size = 0;
    unsigned char block[65536];
    size_t bytes_read;
    while ((bytes_read = fread(block, 1, sizeof(block), archived)) > 0) {
        archived_size += bytes_read;
        for (size_t i = 0; i < bytes_read; i++) {
            archived_hash ^= block[i];
            archived_hash *= 1099511628211ULL;
        }
    }
    int read_error = ferror(archived);
    fclose(archived);
    unlink(verified_path);
    shutdown_database();
    return read_error || archived_size != expected_size || archived_hash != expected_hash ? 11 : 0;
}

static void test_multipart_resume_after_restart(void) {
    uint64_t id = recording(false);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536];
    uint64_t expected_size = 0;
    uint64_t expected_hash = 14695981039346656037ULL; /* FNV-1a 64-bit offset basis */
    for (int i = 0; i < 144; i++) {
        for (size_t j = 0; j < sizeof(block); j++) block[j] = (unsigned char)(((unsigned)i * 131u + (unsigned)j * 13u) & 0xFFu);
        TEST_ASSERT_EQUAL_UINT(sizeof(block), fwrite(block, 1, sizeof(block), file));
        expected_size += sizeof(block);
        for (size_t j = 0; j < sizeof(block); j++) {
            expected_hash ^= block[j];
            expected_hash *= 1099511628211ULL;
        }
    }
    fclose(file);
    sql("UPDATE recordings SET size_bytes=9437184;");
    storage_target_t target = archive_target("multipart-retry", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_migration_jobs WHERE upload_id<>'' AND json_array_length(upload_parts,'$.parts')=1;"));
    char upload_id_before[256] = {0};
    char query[512];
    snprintf(query, sizeof(query),
             "SELECT upload_id FROM storage_migration_jobs WHERE uuid='%s';",
             job.uuid);
    TEST_ASSERT_TRUE(database_text(query, upload_id_before, sizeof(upload_id_before)));
    TEST_ASSERT_TRUE(upload_id_before[0] != '\0');
    shutdown_database();
    char expected_size_text[32], expected_hash_text[32];
    snprintf(expected_size_text, sizeof(expected_size_text), "%llu", (unsigned long long)expected_size);
    snprintf(expected_hash_text, sizeof(expected_hash_text), "%llu", (unsigned long long)expected_hash);
    pid_t pid = fork();
    TEST_ASSERT_TRUE(pid >= 0);
    if (pid == 0) {
        char *const argv_exec[] = { "/proc/self/exe", "--resume-helper", db_path, root,
            source_path, job.uuid, upload_id_before, expected_size_text, expected_hash_text, NULL };
        execv("/proc/self/exe", argv_exec);
        _exit(127);
    }
    int status = 0;
    pid_t waited;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(db_path, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK));
    TEST_ASSERT_EQUAL_INT(pid, waited);
    TEST_ASSERT_TRUE(WIFEXITED(status));
    TEST_ASSERT_EQUAL_INT(0, WEXITSTATUS(status));
}

static void test_existing_archive_promotion_and_pressure(void) {
    recording(false);
    storage_target_t target = archive_target("promotion", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    char query[2048];
    snprintf(query, sizeof(query), "INSERT INTO storage_policies(uuid,name,selector_json,primary_target_uuid,maximum_retention_days,"
        "migration_target_uuid,archive_after_seconds,hot_residency_seconds,archive_on_pressure) "
        "VALUES('aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa','archive','{}','%s',30,'%s',0,2000000,1);"
        "UPDATE recordings SET storage_policy_uuid='aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa',"
        "placement_reason='policy-primary:aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa';", source_uuid, target.uuid);
    sql(query);
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_schedule(16));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_recording_copies;"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, db_storage_lifecycle_schedule(16)); // Do not reschedule the same copy.
    recording_metadata_t candidates[8];
    TEST_ASSERT_EQUAL_INT(0, get_recordings_for_pressure_cleanup(candidates, 8));
    sql("UPDATE storage_targets SET capacity_bytes=1000,available_bytes=1 WHERE target_type='filesystem';");
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_schedule(16));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_recording_copies;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings;"));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    int checked = 0;
    TEST_ASSERT_EQUAL_INT(0, get_orphaned_db_entries(candidates, 8, &checked));
}

static void test_destination_loss_preserves_cleanup_source(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("cleanup-loss", true);
    char path[MAX_PATH_LENGTH], error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_EQUAL_INT(0, storage_s3_delete(&target, job.destination_object_key, error));
    sql("DELETE FROM storage_read_leases;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_migration_jobs WHERE state='cleanup_pending';"));
}

static void test_orphan_scan_excludes_unmounted_archive_target(void) {
    uint64_t archived_id = recording(false);
    char archive_root[512];
    snprintf(archive_root, sizeof(archive_root), "%s/archive-mount", root);
    TEST_ASSERT_EQUAL_INT(0, mkdir(archive_root, 0700));
    storage_target_t target = {0};
    safe_strcpy(target.name, "archive-mount", sizeof(target.name), 0);
    safe_strcpy(target.target_type, "filesystem", sizeof(target.target_type), 0);
    safe_strcpy(target.storage_class, "warm", sizeof(target.storage_class), 0);
    safe_strcpy(target.root_path, archive_root, sizeof(target.root_path), 0);
    target.enabled = true;
    target.high_watermark_pct = 90;
    target.low_watermark_pct = 80;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));

    char query[1024];
    snprintf(query, sizeof(query),
             "UPDATE recordings SET storage_target_uuid='%s',file_path='%s/clip.mp4' WHERE id=%llu;",
             target.uuid, archive_root, (unsigned long long)archived_id);
    sql(query);
    uint64_t local_id = recording(false);
    TEST_ASSERT_EQUAL_INT(0, unlink(source_path));

    recording_metadata_t candidates[2] = {0};
    int checked = -1;
    TEST_ASSERT_EQUAL_INT(1, get_orphaned_db_entries(candidates, 2, &checked));
    TEST_ASSERT_EQUAL_INT(1, checked);
    TEST_ASSERT_EQUAL_UINT64(local_id, candidates[0].id);
    recording(false);
    TEST_ASSERT_EQUAL_INT(0, unlink(source_path));
    checked = -1;
    TEST_ASSERT_EQUAL_INT(1, get_orphaned_db_entries(candidates, 1, &checked));
    TEST_ASSERT_EQUAL_INT(1, checked); // Ratio denominator is the bounded sample.
    TEST_ASSERT_EQUAL_INT(0, rmdir(archive_root));
}

static void test_archive_range_proxy_and_disconnect(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("range-proxy", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    for (int mode = 0; mode < 4; mode++) {
        bool disconnect = mode == 1, download = mode == 2, unavailable = mode == 3;
        int listener = socket(AF_INET, SOCK_STREAM, 0);
        TEST_ASSERT_GREATER_OR_EQUAL_INT(0, listener);
        struct sockaddr_in address = {.sin_family=AF_INET, .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
        TEST_ASSERT_EQUAL_INT(0, bind(listener, (struct sockaddr *)&address, sizeof(address)));
        TEST_ASSERT_EQUAL_INT(0, listen(listener, 1));
        socklen_t length = sizeof(address);
        TEST_ASSERT_EQUAL_INT(0, getsockname(listener, (struct sockaddr *)&address, &length));
        int client = socket(AF_INET, SOCK_STREAM, 0);
        TEST_ASSERT_EQUAL_INT(0, connect(client, (struct sockaddr *)&address, length));
        int peer = accept(listener, NULL, NULL);
        TEST_ASSERT_GREATER_OR_EQUAL_INT(0, peer);
        close(listener);
        uv_loop_t loop;
        TEST_ASSERT_EQUAL_INT(0, uv_loop_init(&loop));
        libuv_server_t server = {.loop = &loop};
        libuv_connection_t *conn = libuv_connection_create(&server);
        TEST_ASSERT_NOT_NULL(conn);
        TEST_ASSERT_EQUAL_INT(0, uv_tcp_open(&conn->handle, peer));
        conn->keep_alive = false;
        conn->request.user_data = conn;
        conn->request.method = HTTP_METHOD_GET;
        safe_strcpy(conn->request.path, "/api/recordings/play/1", sizeof(conn->request.path), 0);
        safe_strcpy(conn->request.headers[0].name, "Range", sizeof(conn->request.headers[0].name), 0);
        safe_strcpy(conn->request.headers[0].value, "bytes=2-15", sizeof(conn->request.headers[0].value), 0);
        conn->request.num_headers = download ? 0 : 1;
        if (unavailable) {
            char error[256];
            TEST_ASSERT_EQUAL_INT(0, storage_s3_delete(&target, job.destination_object_key, error));
        }
        TEST_ASSERT_TRUE(recording_archive_serve(&conn->request, &conn->response, id, download));
        if (disconnect) {
            // Teardown may detach an archive while its worker still owns the
            // stream. Completion must not access the freed connection.
            recording_archive_disconnected(conn);
            close(client);
            libuv_connection_close(conn);
        }
        if (!disconnect) {
            char response[2048] = {0};
            size_t total = 0;
            ssize_t count;
            bool timed_out = false;
            struct timespec start_ts, now_ts;
            const long timeout_ms = 5000;
            int flags = fcntl(client, F_GETFL, 0);
            if (flags < 0 || fcntl(client, F_SETFL, flags | O_NONBLOCK) != 0) {
                perror("FATAL: setting archive test client nonblocking");
                abort();
            }
            if (clock_gettime(CLOCK_MONOTONIC, &start_ts) != 0) {
                perror("FATAL: starting archive response timer");
                abort();
            }

            while (1) {
                (void)uv_run(&loop, UV_RUN_NOWAIT);
                while (1) {
                    size_t remaining = (sizeof(response) - 1) - total;
                    if (remaining == 0) {
                        fprintf(stderr, "FATAL: archive response exceeded test buffer; aborting\n");
                        abort();
                    }
                    count = recv(client, response + total, remaining, 0);
                    if (count <= 0) break;
                    total += (size_t)count;
                }
                if (count == 0) break;
                if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    /* The async stream may still own this stack loop and connection. */
                    perror("FATAL: recv() failed while waiting for archive response");
                    abort();
                }
                if (clock_gettime(CLOCK_MONOTONIC, &now_ts) != 0) {
                    perror("FATAL: reading archive response timer");
                    abort();
                }
                long elapsed_ms = (now_ts.tv_sec - start_ts.tv_sec) * 1000L +
                                  (now_ts.tv_nsec - start_ts.tv_nsec) / 1000000L;
                if (elapsed_ms >= timeout_ms) {
                    timed_out = true;
                    break;
                }
                struct timespec pause = {.tv_nsec = 1000000};
                nanosleep(&pause, NULL);
            }

            if (timed_out) {
                /* The async stream may still own this stack loop and connection. */
                fprintf(stderr, "FATAL: timed out waiting for archive response; aborting before fixture teardown\n");
                abort();
            }

            close(client);
            if (clock_gettime(CLOCK_MONOTONIC, &start_ts) != 0) {
                perror("FATAL: starting archive loop drain timer");
                abort();
            }
            while (uv_run(&loop, UV_RUN_NOWAIT) != 0) {
                if (clock_gettime(CLOCK_MONOTONIC, &now_ts) != 0) {
                    perror("FATAL: reading archive loop drain timer");
                    abort();
                }
                long drain_elapsed_ms = (now_ts.tv_sec - start_ts.tv_sec) * 1000L +
                                        (now_ts.tv_nsec - start_ts.tv_nsec) / 1000000L;
                if (drain_elapsed_ms >= timeout_ms) {
                    fprintf(stderr, "FATAL: timed out draining archive loop; aborting before fixture teardown\n");
                    abort();
                }
                struct timespec drain_pause = {.tv_nsec = 1000000};
                nanosleep(&drain_pause, NULL);
            }
            TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
            char *body = strstr(response, "\r\n\r\n");
            TEST_ASSERT_NOT_NULL(body);
            if (unavailable) {
                TEST_ASSERT_NOT_NULL(strstr(response, "503 Service Unavailable"));
                TEST_ASSERT_NOT_NULL(strstr(response, "Retry-After: 5"));
                TEST_ASSERT_NOT_NULL(strstr(body, "Archive source is unavailable"));
            } else if (download) {
                TEST_ASSERT_NOT_NULL(strstr(response, "200 OK"));
                TEST_ASSERT_NOT_NULL(strstr(response, "Content-Disposition: attachment;"));
                TEST_ASSERT_EQUAL_STRING(payload, body + 4);
            } else {
                TEST_ASSERT_NOT_NULL(strstr(response, "206 Partial Content"));
                TEST_ASSERT_NOT_NULL(strstr(response, "Content-Range: bytes 2-15/"));
                TEST_ASSERT_EQUAL_UINT(14, strlen(body+4));
                TEST_ASSERT_EQUAL_MEMORY(payload+2, body+4, 14);
            }
        } else {
            uint64_t deadline = uv_hrtime() + 5000000000ULL;
            while (uv_loop_alive(&loop) && uv_hrtime() < deadline) {
                uv_run(&loop, UV_RUN_NOWAIT);
                struct timespec pause = {.tv_nsec = 1000000};
                nanosleep(&pause, NULL);
            }
            if (uv_loop_alive(&loop)) {
                fprintf(stderr, "FATAL: timed out waiting for disconnect cleanup; aborting before fixture teardown\n");
                abort();
            }
            TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
        }
    }
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
}

static void test_retention_after_archive_and_indefinite_override(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("retention", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    recording_metadata_t expired[4];
    TEST_ASSERT_EQUAL_INT(1, get_recordings_for_retention("archive-camera", 1, 1, expired, 4));
    TEST_ASSERT_EQUAL_UINT64(id, expired[0].id);
    sql("UPDATE recordings SET retention_override_days=0;");
    TEST_ASSERT_EQUAL_INT(0, get_recordings_for_retention("archive-camera", 1, 1, expired, 4));
    sql("UPDATE recordings SET retention_override_days=-1;");
    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "retention", NULL));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
}

static void test_policy_expiry_rechecks_override(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("policy-expiry", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_policy_t policy = {0};
    safe_strcpy(policy.name, "retention", sizeof(policy.name), 0);
    safe_strcpy(policy.selector_json, "{\"version\":1,\"expression\":{\"op\":\"all\"}}", sizeof(policy.selector_json), 0);
    safe_strcpy(policy.primary_target_uuid, source_uuid, sizeof(policy.primary_target_uuid), 0);
    safe_strcpy(policy.fallback_mode, "pause", sizeof(policy.fallback_mode), 0);
    policy.enabled = true; policy.required_copy_count = 1;
    policy.maximum_retention_days = 1;
    policy.archive_after_seconds = -1; policy.hot_residency_seconds = -1;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_POLICY_OK, db_storage_policy_create(&policy));
    char query[256];
    snprintf(query, sizeof(query), "UPDATE recordings SET storage_policy_uuid='%s',storage_policy_version=%lld,retention_override_days=0;",
             policy.uuid, (long long)policy.revision);
    sql(query);
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_expire_policy(id));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_deletions;"));
    sql("UPDATE recordings SET retention_override_days=30;");
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_expire_policy(id));
    sql("UPDATE recordings SET retention_override_days=-1;");
    TEST_ASSERT_EQUAL_INT(1, db_storage_lifecycle_expire(16));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=1;"));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
}

static void test_retrieval_wait_does_not_exhaust_migration_attempts(void) {
    uint64_t id = recording(false);
    storage_target_t origin = archive_target("waiting-origin", true);
    storage_migration_job_t archived = move_recording(id, &origin);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_target_t destination = archive_target("waiting-destination", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&destination));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, destination.uuid, 0, &job));
    for (int i = 0; i < 7; i++) {
        sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
        TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
        TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
        TEST_ASSERT_EQUAL_INT(0, job.attempt_count);
    }
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    sql("UPDATE storage_read_leases SET expires_at=0;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
}

static void test_s3_destination_loss_during_source_probe_retains_source(void) {
    uint64_t id = recording(false);
    storage_target_t origin = archive_target("recheck-s3-source", true);
    storage_migration_job_t archived = move_recording(id, &origin);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_target_t destination = archive_target("recheck-s3-destination", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&destination));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, destination.uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    probe_s3_destination = destination;
    safe_strcpy(probe_s3_destination_key, job.destination_object_key,
                sizeof(probe_s3_destination_key), 0);
    s3_probe_destination_removed = false;
    remove_s3_destination_during_source_probe = true;
    sql("UPDATE storage_read_leases SET expires_at=0;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(remove_s3_destination_during_source_probe);
    TEST_ASSERT_TRUE(s3_probe_destination_removed);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&origin, job.source_object_key, job.bytes_total,
                          job.checksum, NULL, error));
}

static void test_cache_preserves_shared_target_reserve(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("reserve", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    sql("UPDATE storage_targets SET reserve_bytes=9223372036854775807 WHERE target_type='filesystem';");
    char path[MAX_PATH_LENGTH], error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_ERROR, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
    TEST_ASSERT_NOT_NULL(strstr(error, "reserve"));
}

static void test_ambiguous_multipart_completion_recovers(void) {
    uint64_t id = recording(false);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536];
    uint64_t expected_checksum = 14695981039346656037ULL;
    uint64_t expected_size = 0;
    for (int i = 0; i < 144; i++) {
        for (size_t j = 0; j < sizeof(block); j++) {
            block[j] = (unsigned char)((i * 131 + (int)j * 17 + (i ^ (int)j)) & 0xff);
        }
        TEST_ASSERT_EQUAL_UINT(sizeof(block), fwrite(block, 1, sizeof(block), file));
        for (size_t j = 0; j < sizeof(block); j++) {
            expected_checksum ^= block[j];
            expected_checksum *= 1099511628211ULL;
        }
        expected_size += sizeof(block);
    }
    fclose(file);
    sql("UPDATE recordings SET size_bytes=9437184;");
    storage_target_t target = archive_target("multipart-ambiguous", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    shutdown_database();
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(db_path, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK));
    sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(0, storage_migration_process_one());
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));

    char recovered_path[MAX_PATH_LENGTH], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(recovered_path, sizeof(recovered_path), "%s/ambiguous-verified.bin", root);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_download(&target, job.destination_object_key, recovered_path,
                            expected_size, job.checksum, NULL, error));
    FILE *recovered = fopen(recovered_path, "rb");
    TEST_ASSERT_NOT_NULL(recovered);
    uint64_t actual_checksum = 14695981039346656037ULL;
    uint64_t actual_size = 0;
    while (1) {
        size_t n = fread(block, 1, sizeof(block), recovered);
        actual_size += n;
        for (size_t j = 0; j < n; j++) {
            actual_checksum ^= block[j];
            actual_checksum *= 1099511628211ULL;
        }
        if (n < sizeof(block)) break;
    }
    int read_error = ferror(recovered);
    fclose(recovered);
    unlink(recovered_path);
    TEST_ASSERT_EQUAL_INT(0, read_error);
    TEST_ASSERT_EQUAL_UINT64(expected_size, actual_size);
    TEST_ASSERT_EQUAL_UINT64(expected_checksum, actual_checksum);
    uint64_t object_size = 0;
    char etag[192] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_stat_etag(&target, job.destination_object_key, &object_size, etag, error));
    TEST_ASSERT_EQUAL_UINT64(expected_size, object_size);
    TEST_ASSERT_NOT_NULL(strstr(etag, "-2\""));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CONFLICT,
        storage_s3_delete_if_match(&target, job.destination_object_key, "\"wrong-etag\"", error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_delete_if_match(&target, job.destination_object_key, etag, error));
}

static void test_multipart_conditional_conflict_restarts_upload(void) {
    uint64_t id = recording(false);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536] = {0};
    for (int i = 0; i < 144; i++)
        TEST_ASSERT_EQUAL_size_t(sizeof(block), fwrite(block, 1, sizeof(block), file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    sql("UPDATE recordings SET size_bytes=9437184;");
    storage_target_t target = archive_target("multipart-conflict", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_migration_jobs WHERE upload_id<>'';"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
}

static void test_final_s3_cleanup_verify_failure_retains_source(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("cleanup-reverify", true);
    char query[256];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_read_leases(recording_id,expires_at) VALUES(%llu,strftime('%%s','now')+3600);",
        (unsigned long long)id);
    sql(query);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    sql("DELETE FROM storage_read_leases;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    s3_cleanup_verify_calls = 0;
    fail_final_s3_cleanup_verify = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    fail_final_s3_cleanup_verify = false;
    TEST_ASSERT_EQUAL_INT(2, s3_cleanup_verify_calls);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
}

static void test_archive_restore_without_retrieval_cache(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CACHE_MB", "0", 1));
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, source_uuid, 0, &restore));
    staging_bind_count = 0;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(1, staging_bind_count);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("completed", restore.state);
    TEST_ASSERT_EQUAL_STRING("", restore.staging_path);
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_TRUE(metadata.protected);
    TEST_ASSERT_EQUAL_STRING(source_uuid, metadata.storage_target_uuid);
    TEST_ASSERT_EQUAL_INT(0, access(metadata.file_path, F_OK));
    uint64_t size;
    char error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, storage_s3_stat(&target, archived.destination_object_key, &size, error));
    unlink(metadata.file_path);
}

static void test_restore_retains_s3_source_if_destination_changes_during_probe(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("probe-replace-destination", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    char query[256];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_read_leases(recording_id,expires_at) VALUES(%llu,strftime('%%s','now')+3600);",
        (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", restore.state);
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    safe_strcpy(probe_destination_path, metadata.file_path,
                sizeof(probe_destination_path), 0);
    replace_destination_during_source_probe = true;
    sql("DELETE FROM storage_read_leases;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_destination_during_source_probe);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", restore.state);
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, restore.source_object_key, strlen(payload),
                          restore.checksum, NULL, error));
}

static void test_archive_restore_cancelled_after_bind_keeps_source(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore-after-download-cancel", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    cancelled_restore_staging_path[0] = '\0';
    cancel_restore_after_bind = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(cancel_restore_after_bind);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cancelled", restore.state);
    TEST_ASSERT_EQUAL_STRING("", restore.staging_path);
    TEST_ASSERT_NOT_EQUAL('\0', cancelled_restore_staging_path[0]);
    TEST_ASSERT_EQUAL_INT(-1, access(cancelled_restore_staging_path, F_OK));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
    TEST_ASSERT_EQUAL_INT(-1, access(metadata.file_path, F_OK));
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, archived.destination_object_key, strlen(payload),
                          archived.checksum, NULL, error));
}

static void test_restore_postverification_stat_error_remains_retryable(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore-posthash-stat", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    fail_restore_stat_at = 4;
    restore_stat_calls = 0;
    restore_stat_path[0] = '\0';
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, fail_restore_stat_at);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("retry_wait", restore.state);
    TEST_ASSERT_NOT_NULL(strstr(restore.last_error,
        "Cannot stat restore staging after verification"));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, archived.destination_object_key, strlen(payload),
                          archived.checksum, NULL, error));
}

static void test_restore_postverification_identity_change_is_permanent(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore-posthash-identity", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    change_restore_stat_at = 4;
    restore_stat_calls = 0;
    restore_stat_path[0] = '\0';
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(0, change_restore_stat_at);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("failed", restore.state);
    TEST_ASSERT_NOT_NULL(strstr(restore.last_error,
        "Restore staging identity changed after verification"));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
}

static void test_archive_restore_bind_failure_cleans_owned_staging(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore-bind-failure", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    failed_restore_staging_path[0] = '\0';
    fail_restore_staging_bind = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(fail_restore_staging_bind);
    TEST_ASSERT_TRUE(failed_restore_staging_path[0]);
    TEST_ASSERT_EQUAL_INT(-1, access(failed_restore_staging_path, F_OK));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("", restore.staging_path);
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
}

static void test_archive_source_verify_failure_remains_retryable(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("source-verify-retry", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    fail_restore_source_verify = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(fail_restore_source_verify);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("retry_wait", restore.state);
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);

    sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("completed", restore.state);

    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(source_uuid, metadata.storage_target_uuid);
    FILE *restored = fopen(metadata.file_path, "rb");
    TEST_ASSERT_NOT_NULL(restored);
    char bytes[128] = {0};
    TEST_ASSERT_EQUAL_size_t(strlen(payload), fread(bytes, 1, sizeof(bytes) - 1, restored));
    TEST_ASSERT_EQUAL_STRING(payload, bytes);
    TEST_ASSERT_EQUAL_INT(0, fclose(restored));
}

static void test_archive_source_verify_conflict_is_permanent(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("source-verify-conflict", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    conflict_restore_source_verify = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(conflict_restore_source_verify);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("failed", restore.state);
    TEST_ASSERT_NOT_NULL(strstr(restore.last_error, "source content does not match"));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, archived.destination_object_key, strlen(payload),
                          archived.checksum, NULL, error));
}

static void test_archive_source_descriptor_stat_errors_are_reported(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("source-stat-error", true);
    fail_download_stat_path = source_path;
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_NULL(fail_download_stat_path);
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Input/output error"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
}

static void test_archive_source_nonregular_descriptor_is_rejected(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("source-nonregular", true);
    invalid_source_stat_path = source_path;
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_NULL(invalid_source_stat_path);
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_NOT_NULL(strstr(job.last_error, "Invalid argument"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
}

static void test_archive_source_verify_cancel_preserves_source(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("source-verify-cancel", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    cancel_restore_source_verify = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(cancel_restore_source_verify);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cancelled", restore.state);
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);

    char recovered_path[MAX_PATH_LENGTH], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(recovered_path, sizeof(recovered_path), "%s/cancelled-restore-source.mp4", root);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_download(&target, restore.source_object_key, recovered_path,
                            strlen(payload), archived.checksum, NULL, error));
    FILE *archived_file = fopen(recovered_path, "rb");
    TEST_ASSERT_NOT_NULL(archived_file);
    char bytes[128] = {0};
    size_t length = fread(bytes, 1, sizeof(bytes) - 1, archived_file);
    TEST_ASSERT_EQUAL_INT(0, fclose(archived_file));
    TEST_ASSERT_EQUAL_size_t(strlen(payload), length);
    TEST_ASSERT_EQUAL_STRING(payload, bytes);

    TEST_ASSERT_EQUAL_INT(0, unlink(recovered_path));
}

static void test_restore_staging_replacement_is_preserved(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("restore-replacement", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    replace_restore_staging_on_bind = true;
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_FALSE(replace_restore_staging_on_bind);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_NOT_EQUAL_INT(0, strcmp("completed", restore.state));
    recording_metadata_t metadata;
    TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
    TEST_ASSERT_EQUAL_STRING(target.uuid, metadata.storage_target_uuid);
    FILE *replacement = fopen(replaced_restore_staging, "rb");
    TEST_ASSERT_NOT_NULL(replacement);
    char bytes[64] = {0};
    size_t length = fread(bytes, 1, sizeof(bytes) - 1, replacement);
    TEST_ASSERT_EQUAL_INT(0, fclose(replacement));
    TEST_ASSERT_EQUAL_size_t(strlen("unowned restore staging replacement"), length);
    TEST_ASSERT_EQUAL_STRING("unowned restore staging replacement", bytes);
    TEST_ASSERT_EQUAL_INT(0, unlink(replaced_restore_staging));
    TEST_ASSERT_EQUAL_INT(0, unlink(displaced_restore_staging));
}

static void test_replaced_s3_source_survives_migration_and_recording_cleanup(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("source-replaced", true);
    storage_migration_job_t archived = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", archived.state);
    storage_migration_job_t restore;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, source_uuid, 0, &restore));
    char query[256];
    snprintf(query, sizeof(query),
        "INSERT INTO storage_read_leases(recording_id,expires_at) VALUES(%llu,strftime('%%s','now')+3600);",
        (unsigned long long)id);
    sql(query);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", restore.state);
    TEST_ASSERT_TRUE(restore.source_etag[0]);

    const char *replacement = "replacement archive object";
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(strlen(replacement), fwrite(replacement, 1,
                                                        strlen(replacement), file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    unsigned char digest[32];
    char checksum[65], error[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((const unsigned char *)replacement,
                                             strlen(replacement), digest, 0));
    for (int i = 0; i < 32; i++) snprintf(checksum + i * 2, 3, "%02x", digest[i]);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_upload(&target, restore.source_object_key, source_path,
                          checksum, NULL, error));
    sql("DELETE FROM storage_read_leases;UPDATE storage_migration_jobs SET next_attempt_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(restore.uuid, &restore));
    TEST_ASSERT_EQUAL_STRING("cleanup_pending", restore.state);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, restore.source_object_key, strlen(replacement),
                          checksum, NULL, error));

    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "unit", NULL));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_deletion_objects "
                                    "WHERE deletion_kind='verified_source' AND source_etag<>'';"));
    int deletion_work_count = 0;
    for (int i = 0; i < 4; i++) {
        deletion_work_count += storage_deletion_process_one();
    }
    TEST_ASSERT_GREATER_THAN_INT(0, deletion_work_count);
    /* The mismatched source remains pending with its ETag binding; retrying
     * must not convert it into an unconditional delete of the replacement. */
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_deletion_objects "
                                    "WHERE deletion_kind='verified_source' AND source_etag<>'' "
                                    "AND state='retry_wait';"));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, restore.source_object_key, strlen(replacement),
                          checksum, NULL, error));
}

static void test_archive_admin_summary_retry_and_permissions(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("delete-retry", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_STORAGE_READ_ONLY", "1", 1));
    cJSON *json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_TRUE(cJSON_IsTrue(field(json, "recovery_read_only")));
    TEST_ASSERT_TRUE(cJSON_IsTrue(field(json, "s3_enabled")));
    TEST_ASSERT_EQUAL_UINT(strlen(payload), field(json, "archive_bytes")->valueint);
    TEST_ASSERT_EQUAL_INT(0, field(json, "pending_deletion_count")->valueint);
    cJSON_Delete(json);
    TEST_ASSERT_EQUAL_INT(0, unsetenv("LIGHTNVR_STORAGE_READ_ONLY"));

    char path[128], body[128];
    snprintf(path, sizeof(path), "/api/recordings/%llu", (unsigned long long)id);
    TEST_ASSERT_EQUAL_INT(0, set_recording_protected(id, true));
    cJSON_Delete(api(handle_delete_recording, HTTP_METHOD_DELETE, path, NULL, NULL, NULL, 409));
    TEST_ASSERT_EQUAL_INT(0, set_recording_protected(id, false));
    cJSON_Delete(api(handle_delete_recording, HTTP_METHOD_DELETE, path, NULL, NULL, NULL, 202));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one()); // The provider rejects the first DELETE.
    json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_EQUAL_INT(1, field(json, "pending_deletion_count")->valueint);
    cJSON *pending = field(json, "pending_deletions");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(pending));
    cJSON *item = cJSON_GetArrayItem(pending, 0);
    TEST_ASSERT_EQUAL_UINT64(id, (uint64_t)field(item, "recording_id")->valuedouble);
    TEST_ASSERT_EQUAL_INT(1, field(item, "remaining_objects")->valueint);
    TEST_ASSERT_EQUAL_INT(1, field(item, "attempts")->valueint);
    TEST_ASSERT_NOT_EQUAL(0, strlen(field(item, "last_error")->valuestring));
    snprintf(body, sizeof(body), "{\"deletion_uuid\":\"%s\"}", field(item, "uuid")->valuestring);
    cJSON_Delete(json);

    const char *retry = "/api/storage-archive/retry";
    cJSON_Delete(api(handle_post_storage_archive_retry, HTTP_METHOD_POST, retry, NULL, "{}", NULL, 400));
    cJSON_Delete(api(handle_post_storage_archive_retry, HTTP_METHOD_POST, retry, NULL, "{", NULL, 400));
    cJSON_Delete(api(handle_post_storage_archive_retry, HTTP_METHOD_POST, retry, NULL,
        "{\"deletion_uuid\":\"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa\"}", NULL, 404));

    int64_t user_id;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("archiveviewer", "password123", NULL, USER_ROLE_VIEWER, true, &user_id));
    char api_key[128];
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(user_id, api_key, sizeof(api_key)));
    g_config.web_auth_enabled = true;
    cJSON_Delete(api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 401));
    cJSON_Delete(api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, api_key, 403));
    cJSON_Delete(api(handle_post_storage_archive_retry, HTTP_METHOD_POST, retry, NULL, body, api_key, 403));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_deletion_objects WHERE next_attempt_at>0;"));
    g_config.web_auth_enabled = false;
    g_config.generate_thumbnails = true;
    cJSON_Delete(api(handle_post_storage_archive_retry, HTTP_METHOD_POST, retry, NULL, body, NULL, 202));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_deletion_objects WHERE next_attempt_at>0;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM audit_events WHERE action='storage.configure' AND json_extract(details_json,'$.operation')='retry' AND outcome='success';"));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_EQUAL_INT(0, field(json, "pending_deletion_count")->valueint);
    TEST_ASSERT_EQUAL_INT(0, field(json, "archive_bytes")->valueint);
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetArraySize(field(json, "pending_deletions")));
    cJSON_Delete(json);
}

static void test_archive_http_rejects_invalid_ranges_and_bounds_concurrency(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("http-limits", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    uv_loop_t loop;
    int loop_init_rc = uv_loop_init(&loop);
    TEST_ASSERT_EQUAL_INT(0, loop_init_rc);
    libuv_server_t server = {.loop = &loop};
    const char *invalid[] = {"bytes=5-2", "bytes=0-1,2-3", "bytes=99999-", "bytes=-", "items=0-1"};
    int invalid_conn_created[sizeof(invalid) / sizeof(invalid[0])];
    int invalid_serve_ok[sizeof(invalid) / sizeof(invalid[0])];
    int invalid_status[sizeof(invalid) / sizeof(invalid[0])];
    int invalid_stream_null[sizeof(invalid) / sizeof(invalid[0])];
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        libuv_connection_t *conn = libuv_connection_create(&server);
        invalid_conn_created[i] = (conn != NULL);
        invalid_serve_ok[i] = 0;
        invalid_status[i] = -1;
        invalid_stream_null[i] = 0;
        if (conn) {
            conn->request.user_data = conn;
            safe_strcpy(conn->request.headers[0].name, "Range", sizeof(conn->request.headers[0].name), 0);
            safe_strcpy(conn->request.headers[0].value, invalid[i], sizeof(conn->request.headers[0].value), 0);
            conn->request.num_headers = 1;
            invalid_serve_ok[i] = recording_archive_serve(&conn->request, &conn->response, id, false);
            invalid_status[i] = conn->response.status_code;
            invalid_stream_null[i] = (conn->archive_stream == NULL);
            libuv_connection_close(conn);
        }
        {
            const uint64_t drain_timeout_ns = 5ULL * 1000ULL * 1000ULL * 1000ULL;  // 5s
            const uint64_t drain_deadline = uv_hrtime() + drain_timeout_ns;
            while (uv_loop_alive(&loop)) {
                uv_run(&loop, UV_RUN_NOWAIT);
                if (uv_loop_alive(&loop) && uv_hrtime() >= drain_deadline) {
                    fprintf(stderr, "FATAL: timed out draining invalid-range connection; aborting before fixture teardown\n");
                    abort();
                }
                struct timespec pause = {.tv_nsec = 1000000};
                nanosleep(&pause, NULL);
            }
        }
    }
    // Repeat after cancellation to verify that closed streams release capacity.
    int pass_conn_created[2][3] = {{0}};
    int pass_serve_ok[2][3] = {{0}};
    int pass_async_pending[2][3] = {{0}};
    int pass_status[2][3] = {{0}};
    int pass_stream_null[2][3] = {{0}};
    for (int pass = 0; pass < 2; pass++) {
        libuv_connection_t *connections[3] = {0};
        for (int i = 0; i < 3; i++) {
            connections[i] = libuv_connection_create(&server);
            pass_conn_created[pass][i] = (connections[i] != NULL);
            pass_serve_ok[pass][i] = 0;
            pass_async_pending[pass][i] = 0;
            pass_status[pass][i] = -1;
            pass_stream_null[pass][i] = 0;
            if (connections[i]) {
                connections[i]->request.user_data = connections[i];
                pass_serve_ok[pass][i] =
                    recording_archive_serve(&connections[i]->request, &connections[i]->response, id, false);
                pass_async_pending[pass][i] = connections[i]->async_response_pending;
                pass_status[pass][i] = connections[i]->response.status_code;
                pass_stream_null[pass][i] = (connections[i]->archive_stream == NULL);
            }
        }
        for (int i = 0; i < 3; i++) {
            if (connections[i]) libuv_connection_close(connections[i]);
        }
        {
            const uint64_t drain_timeout_ns = 5ULL * 1000ULL * 1000ULL * 1000ULL;  // 5s
            const uint64_t drain_deadline = uv_hrtime() + drain_timeout_ns;
            while (uv_loop_alive(&loop)) {
                uv_run(&loop, UV_RUN_NOWAIT);
                if (uv_loop_alive(&loop) && uv_hrtime() >= drain_deadline) {
                    fprintf(stderr, "FATAL: timed out draining cancelled connections; aborting before fixture teardown\n");
                    abort();
                }
                struct timespec pause = {.tv_nsec = 1000000};
                nanosleep(&pause, NULL);
            }
        }
    }
    TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        TEST_ASSERT_TRUE(invalid_conn_created[i]);
        TEST_ASSERT_TRUE(invalid_serve_ok[i]);
        TEST_ASSERT_EQUAL_INT(416, invalid_status[i]);
        TEST_ASSERT_TRUE(invalid_stream_null[i]);
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < 3; i++) {
            TEST_ASSERT_TRUE(pass_conn_created[pass][i]);
            TEST_ASSERT_TRUE(pass_serve_ok[pass][i]);
            if (i < 2) {
                TEST_ASSERT_TRUE(pass_async_pending[pass][i]);
            } else {
                TEST_ASSERT_EQUAL_INT(503, pass_status[pass][i]);
                TEST_ASSERT_TRUE(pass_stream_null[pass][i]);
            }
        }
    }
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
}

static void test_cache_eviction_preserves_archive_and_active_reader(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("cache-eviction", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    char path[MAX_PATH_LENGTH], error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    sql("UPDATE storage_retrieval_jobs SET last_access_at=0;");
    TEST_ASSERT_EQUAL_UINT64(0, storage_source_trim(strlen(payload)));
    TEST_ASSERT_EQUAL_INT(0, access(path, F_OK));
    sql("UPDATE storage_read_leases SET expires_at=0;");
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), storage_source_trim(strlen(payload)));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=0;"));
    uint64_t bytes;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK, storage_s3_stat(&target, job.destination_object_key, &bytes, error));
    TEST_ASSERT_EQUAL_UINT64(strlen(payload), bytes);
}

static void test_corrupt_retrieval_never_publishes_cache(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("corrupt-retrieval", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    // Simulate out-of-band modification after a successfully verified archival.
    char tampered[128], hash[65];
    unsigned char digest[32];
    safe_strcpy(tampered, payload, sizeof(tampered), 0);
    tampered[0] = '!';
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((unsigned char *)tampered, strlen(tampered), digest, 0));
    for (size_t i = 0; i < sizeof(digest); i++) snprintf(hash + i*2, 3, "%02x", digest[i]);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_UINT(strlen(tampered), fwrite(tampered, 1, strlen(tampered), file));
    fclose(file);
    char path[MAX_PATH_LENGTH], expected_path[MAX_PATH_LENGTH], partial_path[MAX_PATH_LENGTH], error[256];
    TEST_ASSERT_EQUAL_INT(0, storage_s3_upload(&target, job.destination_object_key, source_path, hash, NULL, error));
    unlink(source_path);
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    safe_strcpy(expected_path, path, sizeof(expected_path), 0);
    int partial_length = snprintf(partial_path, sizeof(partial_path), "%s.part", expected_path);
    TEST_ASSERT_TRUE(partial_length > 0 && (size_t)partial_length < sizeof(partial_path));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_ERROR, storage_source_resolve(id, path, error));
    TEST_ASSERT_NOT_EQUAL(0, strlen(error));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(expected_path, F_OK));
    TEST_ASSERT_NOT_EQUAL_INT(0, access(partial_path, F_OK));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_retrieval_jobs WHERE state='failed';"));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE protected=1 AND deletion_pending=0;"));
}

static void test_s3_configuration_api_and_archive_budget(void) {
    char body[1400];
    snprintf(body, sizeof(body), "{\"name\":\"API archive\",\"target_type\":\"s3\",\"storage_class\":\"cold\","
        "\"enabled\":true,\"root_path\":\"s3://api-config/instance\",\"endpoint\":\"%s\","
        "\"region\":\"fixture-region\",\"bucket\":\"api-config\",\"credential_ref\":\"fixture\",\"archive_budget_bytes\":1}",
        getenv("LIGHTNVR_TEST_S3_ENDPOINT"));
    cJSON *json = api(handle_post_storage_target, HTTP_METHOD_POST, "/api/storage-targets", NULL, body, NULL, 201);
    char uuid[37];
    safe_strcpy(uuid, field(json, "uuid")->valuestring, sizeof(uuid), 0);
    TEST_ASSERT_EQUAL_STRING("s3", field(json, "target_type")->valuestring);
    TEST_ASSERT_EQUAL_STRING("fixture", field(json, "credential_ref")->valuestring);
    TEST_ASSERT_EQUAL_INT(1, field(json, "archive_budget_bytes")->valueint);
    TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(json, "secret_access_key"));
    cJSON_Delete(json);
    uint64_t id = recording(false);
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_TARGET_UNAVAILABLE, db_storage_migration_create(id, uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_migration_jobs;"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    snprintf(body, sizeof(body), "{\"name\":\"Archive policy\",\"selector\":{\"version\":1,\"expression\":{\"op\":\"all\"}},"
        "\"primary_target_uuid\":\"%s\",\"migration_target_uuid\":\"%s\",\"archive_after_seconds\":60,"
        "\"hot_residency_seconds\":120,\"archive_protected\":true,\"archive_on_pressure\":true}", source_uuid, uuid);
    json = api(handle_post_storage_policy, HTTP_METHOD_POST, "/api/storage-policies", NULL, body, NULL, 201);
    TEST_ASSERT_EQUAL_INT(60, field(json, "archive_after_seconds")->valueint);
    TEST_ASSERT_EQUAL_INT(120, field(json, "hot_residency_seconds")->valueint);
    TEST_ASSERT_TRUE(cJSON_IsTrue(field(json, "archive_protected")));
    TEST_ASSERT_TRUE(cJSON_IsTrue(field(json, "archive_on_pressure")));
    cJSON_Delete(json);
}

static void test_recording_status_follows_archive_and_retrieval_lifecycle(void) {
    uint64_t id = recording(false);
    assert_storage_state(id, "hot", 1, false, "inherit");
    sql("UPDATE recordings SET retention_override_days=0;");
    assert_storage_state(id, "hot", 1, false, "indefinite");
    sql("UPDATE recordings SET retention_override_days=30;");
    storage_target_t target = archive_target("status", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create_operation(id, target.uuid, "copy", 0, &job));
    assert_storage_state(id, "archiving", 1, false, "finite");
    cJSON *json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_EQUAL_UINT(strlen(payload), field(json, "transfer_backlog_bytes")->valueint);
    cJSON_Delete(json);
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_storage_state(id, "hot_and_archive", 2, false, "finite");
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, target.uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    assert_storage_state(id, "archived", 1, true, "finite");
    sql("UPDATE storage_targets SET health_status='unavailable' WHERE target_type='s3';");
    assert_storage_state(id, "unavailable", 1, true, "finite");
    sql("UPDATE storage_targets SET health_status='healthy' WHERE target_type='s3';");

    char path[128];
    snprintf(path, sizeof(path), "/api/recordings/download/%llu", (unsigned long long)id);
    json = api(handle_recordings_download, HTTP_METHOD_GET, path, "prepare=1", NULL, NULL, 200);
    TEST_ASSERT_EQUAL_STRING("ready", field(json, "status")->valuestring);
    TEST_ASSERT_EQUAL_STRING("archive", field(json, "source")->valuestring);
    cJSON_Delete(json);
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_retrieval_jobs;"));
    snprintf(path, sizeof(path), "/api/recordings/play/%llu", (unsigned long long)id);
    cJSON_Delete(api(handle_recordings_playback, HTTP_METHOD_GET, path, "prepare=1&transcode=0", NULL, NULL, 200));
    json = api(handle_recordings_playback, HTTP_METHOD_GET, path, "prepare=1&transcode=1", NULL, NULL, 202);
    TEST_ASSERT_EQUAL_STRING("preparing", field(json, "status")->valuestring);
    cJSON_Delete(json);
    assert_storage_state(id, "preparing", 1, true, "finite");
    char thumbnail_path[128];
    snprintf(thumbnail_path, sizeof(thumbnail_path), "/api/recordings/thumbnail/%llu/0", (unsigned long long)id);
    cJSON_Delete(api(handle_recordings_thumbnail, HTTP_METHOD_GET, thumbnail_path, "prepare=1", NULL, NULL, 202));
    json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_EQUAL_INT(1, field(json, "retrieval_jobs")->valueint);
    cJSON_Delete(json);
    sql("UPDATE storage_retrieval_jobs SET state='failed',last_error='Provider unavailable',next_attempt_at=0;");
    assert_storage_state(id, "unavailable", 1, true, "finite");
    cJSON_Delete(api(handle_recordings_playback, HTTP_METHOD_GET, path, "prepare=1&transcode=1", NULL, NULL, 202));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    assert_storage_state(id, "archived", 1, true, "finite");
    json = api(handle_get_storage_archive, HTTP_METHOD_GET, "/api/storage-archive", NULL, NULL, NULL, 200);
    TEST_ASSERT_EQUAL_UINT(strlen(payload), field(json, "retrieval_cache_bytes")->valueint);
    cJSON_Delete(json);
    TEST_ASSERT_EQUAL_INT(1, storage_recording_delete(id, "status test", NULL));
    assert_storage_state(id, "deletion_pending", 1, true, "finite");
    cJSON_Delete(api(handle_recordings_playback, HTTP_METHOD_GET, path, "prepare=1&transcode=0", NULL, NULL, 409));
    cJSON_Delete(api(handle_recordings_playback, HTTP_METHOD_GET, path, "prepare=1&transcode=1", NULL, NULL, 409));
    cJSON_Delete(api(handle_recordings_thumbnail, HTTP_METHOD_GET, thumbnail_path, NULL, NULL, NULL, 409));
    json = cJSON_CreateObject();
    recording_source_add_status(json, UINT64_MAX);
    TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(json, "storage_state"));
    cJSON_Delete(json);
}

static void test_multipart_cancellation_aborts_owned_upload_and_preserves_source(void) {
    uint64_t id = recording(false);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536] = {0};
    for (int i = 0; i < 144; i++) TEST_ASSERT_EQUAL_UINT(sizeof(block), fwrite(block, 1, sizeof(block), file));
    fclose(file);
    sql("UPDATE recordings SET size_bytes=9437184;");
    storage_target_t target = archive_target("multipart-retry", true);
    storage_migration_job_t job = move_recording(id, &target);
    char original_upload_id[128] = {0};
    sqlite3_stmt *statement = NULL;
    int prepare_rc = sqlite3_prepare_v2(get_db_handle(),
        "SELECT upload_id FROM storage_migration_jobs WHERE uuid=?", -1, &statement, NULL);
    int bind_rc = SQLITE_ERROR;
    int step_rc = SQLITE_ERROR;
    int upload_id_not_null = 0;
    int finalize_rc = SQLITE_OK;
    if (prepare_rc == SQLITE_OK) {
        bind_rc = sqlite3_bind_text(statement, 1, job.uuid, -1, SQLITE_TRANSIENT);
        if (bind_rc == SQLITE_OK) {
            step_rc = sqlite3_step(statement);
            if (step_rc == SQLITE_ROW) {
                const unsigned char *upload_id = sqlite3_column_text(statement, 0);
                upload_id_not_null = (upload_id != NULL);
                if (upload_id_not_null) {
                    safe_strcpy(original_upload_id, (const char *)upload_id, sizeof(original_upload_id), 0);
                }
            }
        }
    }
    if (statement != NULL) {
        finalize_rc = sqlite3_finalize(statement);
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, prepare_rc);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, bind_rc);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, step_rc);
    TEST_ASSERT_TRUE(upload_id_not_null);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, finalize_rc);
    TEST_ASSERT_TRUE(original_upload_id[0] != '\0');
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_migration_jobs WHERE upload_id<>'';"));
    char error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK, storage_s3_upload_status(
        &target, job.destination_object_key, original_upload_id, error));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_request_cancel(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("cancelled", job.state);
    storage_migration_process_one();
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_migration_jobs WHERE state='cancelled' AND artifacts_cleaned=1 AND upload_id='';"));
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    uint64_t bytes;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, storage_s3_stat(&target, job.destination_object_key, &bytes, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, storage_s3_upload_status(
        &target, job.destination_object_key, original_upload_id, error));
    /* Do not issue an extra abort here: it can mask a worker-side failure to abort multipart upload. */
}

static void test_archive_credentials_require_private_regular_files(void) {
    storage_target_t target = archive_target("credentials", true);
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", root, 1));
    char path[512], link[512], error[256];
    snprintf(path, sizeof(path), "%s/test-credential", root);
    snprintf(link, sizeof(link), "%s/test-credential-link", root);
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs("{\"access_key_id\":\"fixture-access\",\"secret_access_key\":\"fixture-secret\"}", file);
    fclose(file);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0644));
    safe_strcpy(target.credential_ref, "test-credential", sizeof(target.credential_ref), 0);
    uint64_t bytes;
    int unsafe_mode = storage_s3_stat(&target, "missing", &bytes, error);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0600));
    int safe_mode = storage_s3_stat(&target, "missing", &bytes, error);
    TEST_ASSERT_EQUAL_INT(0, symlink(path, link));
    safe_strcpy(target.credential_ref, "test-credential-link", sizeof(target.credential_ref), 0);
    int symlinked = storage_s3_stat(&target, "missing", &bytes, error);
    unlink(link);
    unlink(path);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR, unsafe_mode);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, safe_mode);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR, symlinked);
}

static void test_archive_credentials_reject_symlinked_directory_components(void) {
    storage_target_t target = archive_target("credentials-path", true);
    char real[512], nested[512], link[512], indirect[512], path[512], error[256];
    snprintf(real, sizeof(real), "%s/credentials-real", root);
    snprintf(nested, sizeof(nested), "%s/credentials-real/nested", root);
    snprintf(link, sizeof(link), "%s/credentials-link", root);
    snprintf(indirect, sizeof(indirect), "%s/credentials-link/nested", root);
    snprintf(path, sizeof(path), "%s/credentials-real/nested/test-credential", root);
    TEST_ASSERT_EQUAL_INT(0, mkdir(real, 0700));
    TEST_ASSERT_EQUAL_INT(0, mkdir(nested, 0700));
    TEST_ASSERT_EQUAL_INT(0, symlink(real, link));
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs("{\"access_key_id\":\"fixture-access\",\"secret_access_key\":\"fixture-secret\"}", file);
    fclose(file);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0600));
    safe_strcpy(target.credential_ref, "test-credential", sizeof(target.credential_ref), 0);
    uint64_t bytes;
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", nested, 1));
    int direct = storage_s3_stat(&target, "missing", &bytes, error);
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", indirect, 1));
    int intermediate = storage_s3_stat(&target, "missing", &bytes, error);
    /* Point the final component at the same usable directory as well. */
    unlink(link);
    TEST_ASSERT_EQUAL_INT(0, symlink(nested, link));
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", link, 1));
    int final = storage_s3_stat(&target, "missing", &bytes, error);
    unlink(link);
    unlink(path);
    rmdir(nested);
    rmdir(real);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, direct);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR, intermediate);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR, final);
}

static void copy_fixture_credential_into_isolated_dir(const char *source_dir,
                                                      const char *dest_dir,
                                                      const char *credential_ref) {
    char source_path_local[1024], dest_path_local[1024];
    snprintf(source_path_local, sizeof(source_path_local), "%s/%s", source_dir, credential_ref);
    snprintf(dest_path_local, sizeof(dest_path_local), "%s/%s", dest_dir, credential_ref);

    FILE *src = fopen(source_path_local, "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(src, "failed to open source credential fixture");
    FILE *dst = fopen(dest_path_local, "w");
    TEST_ASSERT_NOT_NULL_MESSAGE(dst, "failed to create isolated credential fixture");

    char buffer[4096];
    size_t nread;
    while ((nread = fread(buffer, 1, sizeof(buffer), src)) > 0) {
        TEST_ASSERT_EQUAL_UINT64(nread, fwrite(buffer, 1, nread, dst));
    }

    fclose(dst);
    fclose(src);
    TEST_ASSERT_EQUAL_INT(0, chmod(dest_path_local, 0600));
}

static void write_lifecycle_attestation(const storage_target_t *target, double checked_at,
                                        const char *xml, char path[1024]) {
    const char *original_credentials_dir = getenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR");
    TEST_ASSERT_NOT_NULL_MESSAGE(original_credentials_dir, "archive credentials directory is required");
    TEST_ASSERT_TRUE_MESSAGE(original_credentials_dir[0] != '\0', "archive credentials directory is empty");

    if (!isolated_attestation_dir[0]) {
        char isolated_template[512];
        snprintf(isolated_template, sizeof(isolated_template), "%s/attestation-creds-XXXXXX", root);
        TEST_ASSERT_NOT_NULL(mkdtemp(isolated_template));
        safe_strcpy(isolated_attestation_dir, isolated_template, sizeof(isolated_attestation_dir), 0);
        copy_fixture_credential_into_isolated_dir(original_credentials_dir,
                                                  isolated_attestation_dir,
                                                  target->credential_ref);
        TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR",
                                        isolated_attestation_dir, 1));
    }
    snprintf(path, 1024, "%s/%s.lifecycle.json", isolated_attestation_dir, target->credential_ref);
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "endpoint", target->endpoint);
    cJSON_AddStringToObject(json, "region", target->region);
    cJSON_AddStringToObject(json, "bucket", target->bucket);
    cJSON_AddNumberToObject(json, "checked_at", checked_at);
    cJSON_AddStringToObject(json, "lifecycle_configuration_xml", xml);
    char *encoded = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    FILE *file = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(file);
    fputs(encoded, file);
    fclose(file);
    free(encoded);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0600));
}

static void test_scoped_credentials_use_fresh_operator_lifecycle_inspection(void) {
    char isolated_template[512], *original_dir;
    snprintf(isolated_template, sizeof(isolated_template), "%s/credentials-attestation-XXXXXX", root);
    char *isolated_dir = mkdtemp(isolated_template);
    TEST_ASSERT_NOT_NULL(isolated_dir);
    safe_strcpy(isolated_attestation_dir, isolated_dir, sizeof(isolated_attestation_dir), 0);
    original_dir = getenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR");
    TEST_ASSERT_NOT_NULL(original_dir);
    /* Copy required fixture credential into isolated dir for this test. */
    {
        storage_target_t setup_target = archive_target("credentials-path", true);
        copy_fixture_credential_into_isolated_dir(original_dir,
                                                  isolated_dir,
                                                  setup_target.credential_ref);
    }
    TEST_ASSERT_EQUAL_INT(0, setenv("LIGHTNVR_ARCHIVE_CREDENTIALS_DIR", isolated_dir, 1));
    storage_target_t target = archive_target("scoped-lifecycle", true);
    TEST_ASSERT_NOT_EQUAL_INT(0, storage_s3_probe(&target, true));
    TEST_ASSERT_NOT_NULL(strstr(target.last_error, "operator-verified"));
    char path[1024];
    write_lifecycle_attestation(&target, time(NULL),
        "<LifecycleConfiguration><Rule><ID>abort</ID><Status>Enabled</Status>"
        "<AbortIncompleteMultipartUpload><DaysAfterInitiation>7</DaysAfterInitiation>"
        "</AbortIncompleteMultipartUpload></Rule></LifecycleConfiguration>", path);
    uint64_t id = recording(true);
    storage_migration_job_t job = move_recording(id, &target);
    unlink(path);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
    assert_storage_state(id, "archived", 1, true, "inherit");
    TEST_ASSERT_NOT_EQUAL_INT(0, storage_s3_probe(&target, false));
    TEST_ASSERT_EQUAL_STRING("unavailable", target.health_status);
}

static void test_lifecycle_attestation_rejects_stale_mismatched_and_unsafe_files(void) {
    storage_target_t target = archive_target("scoped-lifecycle", true);
    const char *empty = "<LifecycleConfiguration/>";
    char path[1024];
    write_lifecycle_attestation(&target, time(NULL), empty, path);
    int baseline = storage_s3_probe(&target, false);
    unlink(path);
    TEST_ASSERT_EQUAL_INT(0, baseline);
    const double ages[] = {3601, -60, 86400};
    for (size_t i = 0; i < sizeof(ages)/sizeof(ages[0]); i++) {
        write_lifecycle_attestation(&target, (double)time(NULL) - ages[i], empty, path);
        int result = storage_s3_probe(&target, false);
        unlink(path);
        TEST_ASSERT_NOT_EQUAL_INT(0, result);
    }
    for (int field = 0; field < 3; field++) {
        storage_target_t other = target;
        if (field == 0) safe_strcpy(other.bucket, "another-bucket", sizeof(other.bucket), 0);
        if (field == 1) safe_strcpy(other.region, "another-region", sizeof(other.region), 0);
        if (field == 2) safe_strcpy(other.endpoint, "https://another-provider.invalid", sizeof(other.endpoint), 0);
        write_lifecycle_attestation(&other, time(NULL), empty, path);
        int result = storage_s3_probe(&target, false);
        unlink(path);
        TEST_ASSERT_NOT_EQUAL_INT(0, result);
    }
    const char *unsafe[] = {"garbage", "<WrongRoot/>",
        "<LifecycleConfiguration><Rule><Status>Enabled</Status><Expiration><Days>1</Days></Expiration></Rule></LifecycleConfiguration>",
        "<LifecycleConfiguration>unexpected text<Rule><Status>Enabled</Status><AbortIncompleteMultipartUpload><DaysAfterInitiation>7</DaysAfterInitiation></AbortIncompleteMultipartUpload></Rule></LifecycleConfiguration>",
        "<LifecycleConfiguration><Rule><Status>Enabled</Status><AbortIncompleteMultipartUpload><DaysAfterInitiation>8</DaysAfterInitiation></AbortIncompleteMultipartUpload></Rule></LifecycleConfiguration>",
        "<LifecycleConfiguration><Rule><Status>Enabled</Status><AbortIncompleteMultipartUpload><DaysAfterInitiation>0</DaysAfterInitiation></AbortIncompleteMultipartUpload></Rule></LifecycleConfiguration>"};
    for (size_t i = 0; i < sizeof(unsafe)/sizeof(unsafe[0]); i++) {
        write_lifecycle_attestation(&target, time(NULL), unsafe[i], path);
        int result = storage_s3_probe(&target, false);
        unlink(path);
        TEST_ASSERT_NOT_EQUAL_INT(0, result);
    }
    write_lifecycle_attestation(&target, time(NULL), empty, path);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0644));
    int public_mode = storage_s3_probe(&target, false);
    TEST_ASSERT_EQUAL_INT(0, chmod(path, 0600));
    char moved[1100];
    snprintf(moved, sizeof(moved), "%s.actual", path);
    TEST_ASSERT_EQUAL_INT(0, rename(path, moved));
    TEST_ASSERT_EQUAL_INT(0, symlink(moved, path));
    int symlinked = storage_s3_probe(&target, false);
    unlink(path);
    unlink(moved);
    TEST_ASSERT_NOT_EQUAL_INT(0, public_mode);
    TEST_ASSERT_NOT_EQUAL_INT(0, symlinked);
}

static void test_failed_download_stat_retains_unverified_staging_entry(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char staging[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(staging, sizeof(staging), "%s/stat-failure-stage.bin", root);
    fail_download_stat_path = staging;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_download(&target, "not-requested", staging, 0, NULL, NULL, error));
    TEST_ASSERT_NULL(fail_download_stat_path);
    TEST_ASSERT_NOT_NULL(strstr(error, "retained for inspection"));
    struct stat status;
    TEST_ASSERT_EQUAL_INT(0, stat(staging, &status));
    TEST_ASSERT_EQUAL_INT64(0, status.st_size);
    TEST_ASSERT_EQUAL_INT(0, unlink(staging));
}

static void test_failed_download_stream_cleans_owned_staging_entry(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char staging[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(staging, sizeof(staging), "%s/stream-failure-stage.bin", root);
    fail_download_fdopen_path = staging;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_download(&target, "not-requested", staging, 0, NULL, NULL, error));
    TEST_ASSERT_NULL(fail_download_fdopen_path);
    TEST_ASSERT_NOT_NULL(strstr(error, "Cannot open archive staging stream"));
    TEST_ASSERT_EQUAL_INT(-1, access(staging, F_OK));
    TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

typedef struct {
    const char *path;
    bool called;
} staging_created_probe_t;

static int reject_created_staging(int fd, void *context) {
    staging_created_probe_t *probe = context;
    struct stat held, named;
    probe->called = true;
    TEST_ASSERT_EQUAL_INT(0, fstat(fd, &held));
    TEST_ASSERT_EQUAL_INT(0, stat(probe->path, &named));
    TEST_ASSERT_EQUAL_INT64(held.st_dev, named.st_dev);
    TEST_ASSERT_EQUAL_INT64(held.st_ino, named.st_ino);
    TEST_ASSERT_EQUAL_INT64(0, held.st_size);
    return -1;
}

static void test_download_binds_created_staging_before_transfer(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char staging[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(staging, sizeof(staging), "%s/early-bound-stage.bin", root);
    staging_created_probe_t probe = {.path = staging};
    int owned_fd = -1;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_download_with_fd(&target, "not-requested", staging, 0, NULL,
            NULL, reject_created_staging, &probe, &owned_fd, error));
    TEST_ASSERT_TRUE(probe.called);
    TEST_ASSERT_EQUAL_INT(-1, owned_fd);
    TEST_ASSERT_EQUAL_INT(-1, access(staging, F_OK));
    TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

static void test_s3_nested_keys_preserve_slashes_and_escape_literal_percent(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char checksum[65], error[256];
    unsigned char digest[32];
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((const unsigned char *)payload, strlen(payload), digest, 0));
    for (int i = 0; i < 32; i++) snprintf(checksum + i * 2, 3, "%02x", digest[i]);
    recording(false);
    const char *key = "folder with spaces/literal%2F-plus+question?.mp4";
    TEST_ASSERT_EQUAL_INT(0, storage_s3_upload(&target, key, source_path, checksum, NULL, error));
    TEST_ASSERT_EQUAL_INT(0, storage_s3_verify(&target, key, strlen(payload), checksum, NULL, error));
    char uppercase_checksum[65];
    for (size_t i = 0; i < sizeof(checksum); i++)
        uppercase_checksum[i] = (char)toupper((unsigned char)checksum[i]);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, key, strlen(payload), uppercase_checksum, NULL, error));
    uint64_t bytes;
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, storage_s3_stat(&target,
        "folder with spaces/literal/-plus+question?.mp4", &bytes, error));
    char etag[192] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_stat_etag(&target, key, &bytes, etag, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CONFLICT,
        storage_s3_delete_if_match(&target, key, "\"wrong-etag\"", error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK, storage_s3_stat(&target, key, &bytes, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_delete_if_match(&target, key, etag, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CONFLICT,
        storage_s3_delete_if_match(&target, key, "*", error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_upload(&target, key, source_path, checksum, NULL, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_delete_if_match(&target, key, "*", error));
}

static void test_s3_upload_rejects_invalid_checksum_format(void) {
    recording(false);
    storage_target_t target = archive_target("invalid-checksum", true);
    char error[STORAGE_TARGET_ERROR_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_upload(&target, "invalid-checksum", source_path, "short", NULL, error));
    TEST_ASSERT_NOT_NULL(strstr(error, "Invalid checksum format"));
    char invalid_hex[65];
    memset(invalid_hex, 'g', 64);
    invalid_hex[64] = '\0';
    error[0] = '\0';
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_upload(&target, "invalid-checksum", source_path, invalid_hex, NULL, error));
    TEST_ASSERT_NOT_NULL(strstr(error, "Invalid checksum format"));
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_INT(0, ftruncate(fileno(file), 8 * 1024 * 1024));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    storage_transfer_control_t control = {.job_uuid = "invalid-checksum-test"};
    error[0] = '\0';
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_upload(&target, "invalid-multipart-checksum", source_path,
                          invalid_hex, &control, error));
    TEST_ASSERT_NOT_NULL(strstr(error, "invalid checksum format"));
}

static void test_range_read_rejects_replaced_archive_object(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char path[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(path, sizeof(path), "%s/range-identity.bin", root);
    FILE *file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(8, fwrite("ABCDEFGH", 1, 8, file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_upload(&target, "range-identity", path, NULL, NULL, error));
    uint64_t size = 0;
    char old_etag[192] = {0}, new_etag[192] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_stat_etag(&target, "range-identity", &size, old_etag, error));
    TEST_ASSERT_EQUAL_UINT64(8, size);
    file = fopen(path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(8, fwrite("abcdefgh", 1, 8, file));
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_upload(&target, "range-identity", path, NULL, NULL, error));
    char bytes[9] = {0};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_read_range(&target, "range-identity", 0, 8, 8,
                              "\"bad\"\r\nX-Injected: yes", bytes, NULL, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CONFLICT,
        storage_s3_read_range(&target, "range-identity", 0, 8, 8,
                              old_etag, bytes, NULL, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_stat_etag(&target, "range-identity", &size, new_etag, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_read_range(&target, "range-identity", 0, 8, 8,
                              new_etag, bytes, NULL, error));
    TEST_ASSERT_EQUAL_STRING("abcdefgh", bytes);
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
}

typedef struct {
    const char *path;
    const char *displaced;
    bool cancel;
    bool replaced;
    bool failed;
} download_replacement_t;

static bool replace_download_before_cancel(void *context) {
    download_replacement_t *replacement = context;
    if (!replacement->replaced) {
        replacement->replaced = true;
        if (rename(replacement->path, replacement->displaced) != 0) {
            replacement->failed = true;
        } else {
            FILE *file = fopen(replacement->path, "wb");
            if (!file) replacement->failed = true;
            else {
                if (fputs("replacement sentinel", file) < 0) replacement->failed = true;
                if (fclose(file) != 0) replacement->failed = true;
            }
        }
    }
    return replacement->cancel;
}

static void test_cancelled_download_preserves_replacement_staging_path(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("download-replacement", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    char path[MAX_PATH_LENGTH], displaced[MAX_PATH_LENGTH], error[256] = {0};
    snprintf(path, sizeof(path), "%s/download.part", root);
    snprintf(displaced, sizeof(displaced), "%s/original-download.part", root);
    download_replacement_t replacement = {.path = path, .displaced = displaced, .cancel = true};
    storage_transfer_control_t control = {
        .cancelled = replace_download_before_cancel, .context = &replacement,
    };
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CANCELLED,
        storage_s3_download(&target, job.destination_object_key, path,
                            strlen(payload), job.checksum, &control, error));
    TEST_ASSERT_TRUE(replacement.replaced);
    TEST_ASSERT_FALSE(replacement.failed);
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    char contents[32] = {0};
    TEST_ASSERT_EQUAL_size_t(strlen("replacement sentinel"),
        fread(contents, 1, sizeof(contents) - 1, file));
    TEST_ASSERT_EQUAL_STRING("replacement sentinel", contents);
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
    TEST_ASSERT_EQUAL_INT(0, unlink(displaced));
}

static void test_successful_download_rejects_replaced_staging_path(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("download-replacement", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    char path[MAX_PATH_LENGTH], displaced[MAX_PATH_LENGTH], error[256] = {0};
    snprintf(path, sizeof(path), "%s/success-download.part", root);
    snprintf(displaced, sizeof(displaced), "%s/original-success-download.part", root);
    download_replacement_t replacement = {.path = path, .displaced = displaced};
    storage_transfer_control_t control = {
        .cancelled = replace_download_before_cancel, .context = &replacement,
    };
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_download(&target, job.destination_object_key, path,
                            strlen(payload), job.checksum, &control, error));
    TEST_ASSERT_TRUE(replacement.replaced);
    TEST_ASSERT_FALSE(replacement.failed);
    FILE *file = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    char contents[32] = {0};
    TEST_ASSERT_EQUAL_size_t(strlen("replacement sentinel"),
        fread(contents, 1, sizeof(contents) - 1, file));
    TEST_ASSERT_EQUAL_STRING("replacement sentinel", contents);
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
    TEST_ASSERT_EQUAL_INT(0, unlink(displaced));
}

static void test_s3_destination_appearing_after_head_is_not_overwritten(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("put-race", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, target.uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    const char *competitor = "concurrent destination";
    unsigned char digest[32];
    char checksum[65], error[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((const unsigned char *)competitor,
                                             strlen(competitor), digest, 0));
    for (int i = 0; i < 32; i++) snprintf(checksum + i * 2, 3, "%02x", digest[i]);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, job.destination_object_key,
                          strlen(competitor), checksum, NULL, error));
}

static void test_conditional_multipart_completion_preserves_existing_object(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("multipart-condition", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK,
        db_storage_migration_create(id, target.uuid, 0, &job));
    unsigned char digest[32];
    char original_checksum[65], large_checksum[65], error[256] = {0};
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((const unsigned char *)payload,
                                             strlen(payload), digest, 0));
    for (int i = 0; i < 32; i++)
        snprintf(original_checksum + i * 2, 3, "%02x", digest[i]);
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_upload(&target, job.destination_object_key, source_path,
                          original_checksum, NULL, error));

    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536] = {0};
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_starts(&hash, 0));
    for (int i = 0; i < 144; i++) {
        TEST_ASSERT_EQUAL_size_t(sizeof(block), fwrite(block, 1, sizeof(block), file));
        TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_update(&hash, block, sizeof(block)));
    }
    TEST_ASSERT_EQUAL_INT(0, fclose(file));
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_finish(&hash, digest));
    mbedtls_sha256_free(&hash);
    for (int i = 0; i < 32; i++)
        snprintf(large_checksum + i * 2, 3, "%02x", digest[i]);
    storage_transfer_control_t control = {.job_uuid = job.uuid};
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_CONFLICT,
        storage_s3_upload_if_absent(&target, job.destination_object_key,
                                    source_path, large_checksum, &control, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
        storage_s3_verify(&target, job.destination_object_key,
                          strlen(payload), original_checksum, NULL, error));
}

static void test_s3_single_put_rejects_oversized_source_without_job(void) {
    storage_target_t target = archive_target("key-encoding", true);
    char path[512], error[STORAGE_TARGET_ERROR_MAX] = {0};
    snprintf(path, sizeof(path), "%s/oversized-source.bin", root);
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
    TEST_ASSERT_EQUAL_INT(0, ftruncate(fd, (off_t)(5ULL * 1024 * 1024 * 1024 + 1)));
    TEST_ASSERT_EQUAL_INT(0, close(fd));
    TEST_ASSERT_EQUAL_INT(STORAGE_S3_ERROR,
        storage_s3_upload(&target, "oversized-source", path, NULL, NULL, error));
    TEST_ASSERT_NOT_NULL(strstr(error, "job UUID is required"));
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
}

static void test_lifecycle_attestation_cannot_override_provider_checks(void) {
    const char *buckets[] = {"versioned", "expiry", "lifecycle-unavailable", "public"};
    for (size_t i = 0; i < sizeof(buckets)/sizeof(buckets[0]); i++) {
        storage_target_t target = archive_target(buckets[i], true);
        char path[1024];
        write_lifecycle_attestation(&target, time(NULL), "<LifecycleConfiguration/>", path);
        int result = storage_s3_probe(&target, true);
        unlink(path);
        TEST_ASSERT_NOT_EQUAL_INT(0, result);
    }
}

static void test_legacy_age_cleanup_honors_archive_retention_override(void) {
    uint64_t id = recording(true);
    storage_target_t target = archive_target("legacy-retention", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    TEST_ASSERT_EQUAL_INT(0, set_recording_protected(id, false));
    sql("UPDATE recordings SET retention_override_days=0;");
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=0;"));
    sql("UPDATE recordings SET retention_override_days=30;");
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=0;"));
    sql("UPDATE recordings SET retention_override_days=-1,is_complete=0;");
    TEST_ASSERT_EQUAL_INT(-2, storage_recording_expire_age(id, time(NULL)-86400));
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=0;"));
    sql("UPDATE recordings SET is_complete=1;");
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=1;"));
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
}

static void test_policy_retention_overrides_global_age_cutoff(void) {
    uint64_t first = recording(false);
    create_history_policy();
    TEST_ASSERT_EQUAL_INT(1, delete_old_recording_metadata(30 * 86400));
    char query[256];
    snprintf(query, sizeof(query),
        "SELECT count(*) FROM recordings WHERE id=%llu;", (unsigned long long)first);
    TEST_ASSERT_EQUAL_INT(0, scalar(query));

    uint64_t second = recording(false);
    sql("UPDATE storage_policies SET maximum_retention_days=0;"
        "UPDATE recordings SET storage_policy_uuid='11111111-1111-4111-8111-111111111111',"
        "storage_policy_version=NULL;");
    TEST_ASSERT_EQUAL_INT(0, delete_old_recording_metadata(86400));
    snprintf(query, sizeof(query),
        "SELECT count(*) FROM recordings WHERE id=%llu AND deletion_pending=0;",
        (unsigned long long)second);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
}

static void test_batch_export_waits_for_verified_archive_source(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("batch-export", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    char body[128], token[64], path[160];
    snprintf(body, sizeof(body), "{\"ids\":[%llu],\"filename\":\"archive-export.zip\"}", (unsigned long long)id);
    int submit_status = 0;
    bool submit_failed = false;
    bool have_status_path = false;
    cJSON *json = api_noassert(handle_batch_download_recordings, HTTP_METHOD_POST,
                              "/api/recordings/batch-download", NULL, body, NULL, &submit_status);
    bool accepted_submission = submit_status == 202;
    if (submit_status != 202 || !json) {
        submit_failed = true;
    } else {
        cJSON *tok = cJSON_GetObjectItemCaseSensitive(json, "token");
        if (!cJSON_IsString(tok) || !tok->valuestring ||
            safe_strcpy(token, tok->valuestring, sizeof(token), 0) != 0) {
            submit_failed = true;
        } else {
            snprintf(path, sizeof(path), "/api/recordings/batch-download/status/%s", token);
            have_status_path = true;
        }
    }
    cJSON_Delete(json);
    if (accepted_submission && !have_status_path) {
        fprintf(stderr,
                "FATAL: batch export accepted without usable status token; "
                "cannot safely wait for detached worker before fixture teardown\n");
        abort();
    }
    bool completed = false, retrieved = false, failed = false, poll_failed = false;
    for (int i = 0; i < 500 && have_status_path; i++) {
        if (storage_source_process_one() == 1) retrieved = true;
        int status_code = 0;
        json = batch_status_noassert(path, &status_code);
        cJSON *status = json ? cJSON_GetObjectItemCaseSensitive(json, "status") : NULL;
        if (status_code != 200 || !cJSON_IsString(status)) {
            poll_failed = true;
            cJSON_Delete(json);
            break;
        }
        completed = !strcmp(status->valuestring, "complete");
        failed = !strcmp(status->valuestring, "error");
        cJSON_Delete(json);
        if (completed || failed) break;
        struct timespec delay = {.tv_nsec = 10000000};
        nanosleep(&delay, NULL);
    }
    bool timed_out = have_status_path ? !completed : true;
    if (timed_out && have_status_path) {
        // Do not abort immediately: first wait for a terminal worker state so
        // fixture teardown cannot race a detached export worker.
        bool terminal = failed;
        for (int drain = 0; drain < 1000 && !terminal; drain++) {
            (void)storage_source_process_one();
            int status_code = 0;
            json = batch_status_noassert(path, &status_code);
            cJSON *status = json ? cJSON_GetObjectItemCaseSensitive(json, "status") : NULL;
            if (status_code == 200 && cJSON_IsString(status)) {
                terminal = !strcmp(status->valuestring, "complete") ||
                           !strcmp(status->valuestring, "error");
            }
            cJSON_Delete(json);
            if (terminal) break;
            struct timespec delay = {.tv_nsec = 10000000};
            nanosleep(&delay, NULL);
        }
        if (!terminal) {
            fprintf(stderr,
                    "FATAL: batch export worker did not reach terminal state before fixture release; "
                    "aborting to avoid teardown race with detached worker\n");
            abort();
        }
    }
    TEST_ASSERT_FALSE_MESSAGE(submit_failed, "batch export submission failed or token missing");
    TEST_ASSERT_FALSE_MESSAGE(poll_failed, "batch export status was unavailable while polling");
    TEST_ASSERT_FALSE_MESSAGE(failed, "batch export worker reported an error");
    TEST_ASSERT_FALSE_MESSAGE(timed_out, "batch export did not complete before polling deadline");
    TEST_ASSERT_TRUE(retrieved);
    // Inspect the ZIP produced through the real handler's deferred-file contract.
    uv_loop_t loop;
    int loop_init_rc = uv_loop_init(&loop);
    int loop_close_rc = -1;
    libuv_server_t server = {.loop = &loop};
    bool conn_created = false;
    bool got_200 = false;
    bool deferred_file_serve = false;
    bool zip_opened = false;
    bool header_read_ok = false;
    bool header_magic_ok = false;
    bool fseek_ok = false;
    bool payload_read_ok = false;
    bool payload_match_ok = false;
    FILE *zip = NULL;
    libuv_connection_t *conn = NULL;
    unsigned char header[30], content[128];
    memset(header, 0, sizeof(header));
    memset(content, 0, sizeof(content));

    if (loop_init_rc == 0) {
        conn = libuv_connection_create(&server);
        conn_created = (conn != NULL);
        if (conn != NULL) {
            conn->handler_on_worker = true;
            conn->request.user_data = conn;
            conn->request.method = HTTP_METHOD_GET;
            snprintf(conn->request.path, sizeof(conn->request.path), "/api/recordings/batch-download/result/%s", token);
            handle_batch_download_result(&conn->request, &conn->response);
            got_200 = (conn->response.status_code == 200);
            deferred_file_serve = conn->deferred_file_serve;
            if (deferred_file_serve) {
                zip = fopen(conn->deferred_file_path, "rb");
                zip_opened = (zip != NULL);
                if (zip != NULL) {
                    header_read_ok = (fread(header, 1, sizeof(header), zip) == sizeof(header));
                    header_magic_ok = (memcmp(header, "PK\003\004", 4) == 0);
                    if (header_read_ok) {
                        unsigned name_length = header[26] | (header[27] << 8);
                        unsigned extra_length = header[28] | (header[29] << 8);
                        fseek_ok = (fseek(zip, name_length + extra_length, SEEK_CUR) == 0);
                    }
                    if (fseek_ok) {
                        size_t payload_len = strlen(payload);
                        payload_read_ok = (fread(content, 1, payload_len, zip) == payload_len);
                        payload_match_ok = payload_read_ok && (memcmp(content, payload, payload_len) == 0);
                    }
                }
            }
        }
    }

    if (zip != NULL) fclose(zip);
    if (conn != NULL) {
        if (conn->deferred_file_serve) unlink(conn->deferred_file_path);
        conn->handler_on_worker = false;
        libuv_connection_close(conn);
    }
    if (loop_init_rc == 0) {
        uv_run(&loop, UV_RUN_DEFAULT);
        loop_close_rc = uv_loop_close(&loop);
    }

    TEST_ASSERT_EQUAL_INT(0, loop_init_rc);
    TEST_ASSERT_EQUAL_INT(0, loop_close_rc);
    TEST_ASSERT_TRUE(conn_created);
    TEST_ASSERT_TRUE(got_200);
    TEST_ASSERT_TRUE(deferred_file_serve);
    TEST_ASSERT_TRUE(zip_opened);
    TEST_ASSERT_TRUE(header_read_ok);
    TEST_ASSERT_TRUE(header_magic_ok);
    TEST_ASSERT_TRUE(fseek_ok);
    TEST_ASSERT_TRUE(payload_read_ok);
    TEST_ASSERT_TRUE(payload_match_ok);
}

static void test_expired_multipart_upload_restarts_from_source(void) {
    const char *buckets[] = {"multipart-expired", "multipart-expired-200", "multipart-part-expired"};
    for (int mode = 0; mode < 3; mode++) {
        uint64_t id = recording(false);
        FILE *file = fopen(source_path, "wb");
        TEST_ASSERT_NOT_NULL(file);
        unsigned char block[65536];
        unsigned char expected_hash[32];
        mbedtls_sha256_context expected_ctx;
        mbedtls_sha256_init(&expected_ctx);
        TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_starts(&expected_ctx, 0));
        for (int i = 0; i < 144; i++) {
            for (size_t j = 0; j < sizeof(block); j++) block[j] = (unsigned char)((i + j) & 0xff);
            TEST_ASSERT_EQUAL_UINT(sizeof(block), fwrite(block, 1, sizeof(block), file));
            TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_update(&expected_ctx, block, sizeof(block)));
        }
        TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_finish(&expected_ctx, expected_hash));
        mbedtls_sha256_free(&expected_ctx);
        fclose(file);
        char query[128];
        snprintf(query, sizeof(query), "UPDATE recordings SET size_bytes=9437184 WHERE id=%llu;", (unsigned long long)id);
        sql(query);
        storage_target_t target = archive_target(buckets[mode], true);
        storage_migration_job_t job = move_recording(id, &target);
        TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
        TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
        TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_migration_jobs WHERE upload_id<>'';"));
        TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM storage_migration_jobs WHERE state='retry_wait' AND json_array_length(upload_parts,'$.parts')<>0;"));
        shutdown_database();
        TEST_ASSERT_EQUAL_INT(0, init_database_ex(db_path, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK));
        sql("UPDATE storage_migration_jobs SET next_attempt_at=0;");
        TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
        TEST_ASSERT_EQUAL_STRING("completed", job.state);
        TEST_ASSERT_NOT_EQUAL_INT(0, access(source_path, F_OK));
        char recovered_path[MAX_PATH_LENGTH], error[STORAGE_TARGET_ERROR_MAX] = {0};
        snprintf(recovered_path, sizeof(recovered_path), "%s/expired-verified-%d.bin", root, mode);
        TEST_ASSERT_EQUAL_INT(STORAGE_S3_OK,
            storage_s3_download(&target, job.destination_object_key, recovered_path,
                                9437184, job.checksum, NULL, error));
        FILE *recovered = fopen(recovered_path, "rb");
        TEST_ASSERT_NOT_NULL(recovered);
        unsigned char actual_hash[32];
        mbedtls_sha256_context actual_ctx;
        mbedtls_sha256_init(&actual_ctx);
        TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_starts(&actual_ctx, 0));
        size_t bytes_read;
        uint64_t actual_size = 0;
        while ((bytes_read = fread(block, 1, sizeof(block), recovered)) > 0) {
            actual_size += bytes_read;
            TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_update(&actual_ctx, block, bytes_read));
        }
        TEST_ASSERT_EQUAL_INT(0, ferror(recovered));
        TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256_finish(&actual_ctx, actual_hash));
        mbedtls_sha256_free(&actual_ctx);
        fclose(recovered);
        unlink(recovered_path);
        TEST_ASSERT_EQUAL_UINT64(9437184, actual_size);
        TEST_ASSERT_EQUAL_MEMORY(expected_hash, actual_hash, sizeof(expected_hash));
    }
}

typedef enum {
    CORRUPT_DEST_SIZE_MISMATCH = 0,
    CORRUPT_DEST_HASH_MISMATCH = 1,
    CORRUPT_DEST_EXISTING_COPY = 2
} corrupt_destination_scenario_t;

static void run_unpublished_corrupt_destination_is_retained_case(corrupt_destination_scenario_t scenario) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target(
        scenario == CORRUPT_DEST_EXISTING_COPY ? "retained-corrupt"
                                               : (scenario == CORRUPT_DEST_HASH_MISMATCH ? "stale-hash" : "stale-size"),
        true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
    storage_migration_job_t job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, target.uuid, 0, &job));
    char corrupt[512], error[256], hash[65];
    unsigned char digest[32];
    snprintf(corrupt, sizeof(corrupt), "%s/stale.mp4", root);
    FILE *file = fopen(corrupt, "wb");
    TEST_ASSERT_NOT_NULL(file);
    size_t bytes = scenario == CORRUPT_DEST_SIZE_MISMATCH ? 3 : strlen(payload);
    char data[128];
    memset(data, '!', bytes);
    TEST_ASSERT_EQUAL_UINT(bytes, fwrite(data, 1, bytes, file));
    fclose(file);
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((unsigned char *)data, bytes, digest, 0));
    for (int i = 0; i < 32; i++) snprintf(hash + i * 2, 3, "%02x", digest[i]);
    TEST_ASSERT_EQUAL_INT(0, storage_s3_upload(&target, job.destination_object_key, corrupt, hash, NULL, error));
    unlink(corrupt);
    if (scenario == CORRUPT_DEST_EXISTING_COPY) {
        char query[1500];
        snprintf(query, sizeof(query), "INSERT INTO storage_recording_copies(recording_id,target_uuid,object_key,checksum,size_bytes) VALUES(%llu,'%s','%s','%s',%zu);",
                 (unsigned long long)id, target.uuid, job.destination_object_key, hash, bytes);
        sql(query);
    }
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
    TEST_ASSERT_EQUAL_INT(0, access(source_path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, storage_s3_verify(&target, job.destination_object_key, bytes, hash, NULL, error));
}

static void test_unpublished_corrupt_destination_is_retained_size_mismatch(void) {
    run_unpublished_corrupt_destination_is_retained_case(0);
}

static void test_unpublished_corrupt_destination_is_retained_hash_mismatch(void) {
    run_unpublished_corrupt_destination_is_retained_case(1);
}

static void test_unpublished_corrupt_destination_is_retained_existing_copy(void) {
    run_unpublished_corrupt_destination_is_retained_case(2);
}

static void test_archive_replica_failover_and_local_status(void) {
    uint64_t id = recording(false);
    storage_target_t primary = archive_target("failover-primary", true);
    storage_target_t replica = archive_target("failover-replica", true);
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&primary));
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&replica));
    storage_migration_job_t copy, job;
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create_operation(id, replica.uuid, "copy", 0, &copy));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, primary.uuid, 0, &job));
    TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
    TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    char path[MAX_PATH_LENGTH], error[256], query[1600];
    TEST_ASSERT_EQUAL_INT(0, storage_s3_delete(&primary, job.destination_object_key, error));
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM storage_retrieval_jobs WHERE state='failed';"));
    // A failed job must not mask the other healthy, verified replica.
    assert_storage_state(id, "archived", 2, true, "inherit");
    storage_remote_source_t remote;
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_remote(id, &remote));
    TEST_ASSERT_EQUAL_STRING(replica.uuid, remote.target.uuid);
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    snprintf(query, sizeof(query), "SELECT count(*) FROM storage_retrieval_jobs WHERE target_uuid='%s' AND state='queued';", replica.uuid);
    TEST_ASSERT_EQUAL_INT(1, scalar(query));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    {
        char recovered[256] = {0};
        FILE *retrieved = fopen(path, "rb");
        size_t expected_len = strlen(payload);
        TEST_ASSERT_NOT_NULL(retrieved);
        TEST_ASSERT_EQUAL_UINT64(expected_len, fread(recovered, 1, expected_len, retrieved));
        fclose(retrieved);
        TEST_ASSERT_EQUAL_STRING_LEN(payload, recovered, expected_len);
    }
    sql("UPDATE storage_targets SET health_status='unavailable' WHERE target_type='s3';");
    // A completed verified cache can serve playback even with both providers down.
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_MISSING, storage_source_remote(id, &remote));
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    assert_storage_state(id, "archived", 2, true, "inherit");
    TEST_ASSERT_EQUAL_INT(0, unlink(path));
    sql("DELETE FROM storage_retrieval_jobs;");
    FILE *local = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(local);
    fwrite(payload, 1, strlen(payload), local);
    fclose(local);
    snprintf(query, sizeof(query), "INSERT INTO storage_recording_copies(recording_id,target_uuid,object_key,checksum,size_bytes) VALUES(%llu,'%s','clip.mp4','%s',%zu);",
             (unsigned long long)id, source_uuid, job.checksum, strlen(payload));
    sql(query);
    assert_storage_state(id, "archived", 3, true, "inherit");
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_MISSING, storage_source_remote(id, &remote));
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_STRING(source_path, path);
}

static void test_retrieval_queue_counts_only_active_work(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("queue", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    for (int i = 0; i < 16; i++) {
        uint64_t other = recording(false);
        char query[1500];
        snprintf(query, sizeof(query), "INSERT INTO storage_retrieval_jobs(recording_id,target_uuid,object_key,checksum,size_bytes,file_path) VALUES(%llu,'%s','unused','%s',1,'%s/unused');",
                 (unsigned long long)other, target.uuid, job.checksum, root);
        sql(query);
    }
    char path[MAX_PATH_LENGTH], error[256];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_ERROR, storage_source_resolve(id, path, error));
    sql("UPDATE storage_retrieval_jobs SET state=CASE WHEN recording_id%2=0 THEN 'ready' ELSE 'failed' END;");
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
}

static void test_catalog_failure_only_reclaims_idle_owned_cache(void) {
    uint64_t id = recording(false);
    storage_target_t target = archive_target("cache-fallback", true);
    storage_migration_job_t job = move_recording(id, &target);
    char path[MAX_PATH_LENGTH], error[256], recent[MAX_PATH_LENGTH], other[MAX_PATH_LENGTH], link[MAX_PATH_LENGTH];
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_READY, storage_source_resolve(id, path, error));
    snprintf(recent, sizeof(recent), "%s/archive-cache/999-%s.mp4", root, job.checksum);
    snprintf(link, sizeof(link), "%s/archive-cache/998-%s.mp4", root, job.checksum);
    snprintf(other, sizeof(other), "%s/archive-cache/operator-file.mp4", root);
    FILE *file = fopen(recent, "wb"); TEST_ASSERT_NOT_NULL(file); fputs("recent", file); fclose(file);
    file = fopen(other, "wb"); TEST_ASSERT_NOT_NULL(file); fputs("preserve", file); fclose(file);
    TEST_ASSERT_EQUAL_INT(0, symlink(other, link));
    struct timespec old[2] = {{.tv_sec = time(NULL)-7200}, {.tv_sec = time(NULL)-7200}};
    TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, path, old, 0));
    TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, other, old, 0));
    shutdown_database();
    uint64_t removed = storage_source_trim(strlen(payload));
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(db_path, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK));
    TEST_ASSERT_EQUAL_UINT(strlen(payload), removed);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, access(recent, F_OK));
    TEST_ASSERT_EQUAL_INT(0, access(other, F_OK));
    TEST_ASSERT_EQUAL_INT(0, access(link, F_OK));
    TEST_ASSERT_EQUAL_INT(0, storage_s3_verify(&target, job.destination_object_key, strlen(payload), job.checksum, NULL, error));
    unlink(recent); unlink(other); unlink(link);
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_PREPARING, storage_source_resolve(id, path, error));
    TEST_ASSERT_EQUAL_INT(1, storage_source_process_one());
    TEST_ASSERT_EQUAL_INT(0, utimensat(AT_FDCWD, path, old, 0));
    // An open database with an unusable cache catalog must use the same safe scan.
    sql("ALTER TABLE storage_retrieval_jobs RENAME TO inaccessible_retrieval_jobs;");
    removed = storage_source_trim(strlen(payload));
    sql("ALTER TABLE inaccessible_retrieval_jobs RENAME TO storage_retrieval_jobs;");
    TEST_ASSERT_EQUAL_UINT(strlen(payload), removed);
    TEST_ASSERT_NOT_EQUAL_INT(0, access(path, F_OK));
    TEST_ASSERT_EQUAL_INT(1, scalar("SELECT count(*) FROM recordings WHERE deletion_pending=0;"));
    TEST_ASSERT_EQUAL_INT(1, delete_recording_metadata(id));
    TEST_ASSERT_EQUAL_INT(1, delete_recording_metadata(id));
    sql("UPDATE storage_read_leases SET expires_at=0;");
    TEST_ASSERT_EQUAL_INT(1, storage_deletion_process_one());
    for (int i = 0; i < 16 && scalar("SELECT count(*) FROM recordings;"); i++) storage_deletion_process_one();
    TEST_ASSERT_EQUAL_INT(0, delete_recording_metadata(id));
}

static void test_missing_source_mount_defers_archive_and_filesystem_moves(void) {
    for (int filesystem = 0; filesystem < 2; filesystem++) {
        uint64_t id = recording(false);
        storage_target_t target = archive_target(filesystem ? "mount-fs" : "mount-s3", true);
        if (filesystem) {
            safe_strcpy(target.target_type, "filesystem", sizeof(target.target_type), 0);
            snprintf(target.root_path, sizeof(target.root_path), "%s/mounted-destination", root);
            TEST_ASSERT_EQUAL_INT(0, mkdir(target.root_path, 0700));
        }
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_TARGET_OK, db_storage_target_create(&target));
        storage_migration_job_t job;
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_create(id, target.uuid, 0, &job));
        char query[1600], path[MAX_PATH_LENGTH], error[256];
        // Simulate an unmounted target whose underlying directory/file remain.
        snprintf(query, sizeof(query), "UPDATE storage_targets SET mount_required=1,mount_guard_path='%s' WHERE uuid='%s';", root, source_uuid);
        sql(query);
        TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
        TEST_ASSERT_EQUAL_STRING("retry_wait", job.state);
        TEST_ASSERT_EQUAL_UINT64(0, job.bytes_copied);
        TEST_ASSERT_EQUAL_INT(0, access(source_path, R_OK));
        if (filesystem) {
            TEST_ASSERT_EQUAL_INT(0, db_storage_target_resolve_path(target.uuid, job.destination_object_key, path));
            TEST_ASSERT_NOT_EQUAL_INT(0, access(path, F_OK));
        } else {
            uint64_t bytes;
            TEST_ASSERT_EQUAL_INT(STORAGE_S3_MISSING, storage_s3_stat(&target, job.destination_object_key, &bytes, error));
        }
        recording_metadata_t metadata;
        TEST_ASSERT_EQUAL_INT(0, get_recording_metadata_by_id(id, &metadata));
        TEST_ASSERT_EQUAL_STRING(source_uuid, metadata.storage_target_uuid);
        // Restore the fixture's original local target. CI containers need not
        // have a separate mount beneath /, and mount detection excludes /.
        snprintf(query, sizeof(query), "UPDATE storage_targets SET mount_required=0,mount_guard_path='' WHERE uuid='%s';UPDATE storage_migration_jobs SET next_attempt_at=0;", source_uuid);
        sql(query);
        TEST_ASSERT_EQUAL_INT(1, storage_migration_process_one());
        TEST_ASSERT_EQUAL_INT(DB_STORAGE_MIGRATION_OK, db_storage_migration_get(job.uuid, &job));
        TEST_ASSERT_EQUAL_STRING("completed", job.state);
    }
}

static void test_storage_workers_do_not_rollback_an_unowned_transaction(void) {
    uint64_t id = recording(false);
    create_history_policy();
    sql("UPDATE storage_targets SET health_status='unknown';");
    sql("BEGIN IMMEDIATE;");
    char query[256];
    snprintf(query, sizeof(query),
             "INSERT INTO storage_read_leases(recording_id,expires_at) VALUES(%llu,0);",
             (unsigned long long)id);
    sql(query);
    int reconciled = db_storage_lifecycle_reconcile();
    bool reconcile_preserved = !sqlite3_get_autocommit(get_db_handle());
    storage_deletion_process_one();
    bool deletion_preserved = !sqlite3_get_autocommit(get_db_handle());
    int lease_preserved = -1;
    bool lease_query_ok = false;
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(get_db_handle(),
                           "SELECT count(*) FROM storage_read_leases;",
                           -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            lease_preserved = sqlite3_column_int(stmt, 0);
            lease_query_ok = true;
        }
    }
    if (stmt != NULL) sqlite3_finalize(stmt);

    if (!sqlite3_get_autocommit(get_db_handle())) {
        (void)sqlite3_exec(get_db_handle(), "ROLLBACK;", NULL, NULL, NULL);
    }

    TEST_ASSERT_EQUAL_INT(-1, reconciled);
    TEST_ASSERT_TRUE(reconcile_preserved);
    TEST_ASSERT_TRUE(deletion_preserved);
    TEST_ASSERT_TRUE(lease_query_ok);
    TEST_ASSERT_EQUAL_INT(1, lease_preserved);
}

static libuv_connection_t *stalled_archive_connection(libuv_server_t *server, int *client, uint64_t id) {
    int listener = -1;
    int peer = -1;
    libuv_connection_t *conn = NULL;
    int small = 4096;
    struct sockaddr_in address = {.sin_family=AF_INET, .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t length = sizeof(address);

    *client = -1;

    listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) goto fail;
    if (bind(listener, (struct sockaddr *)&address, sizeof(address)) != 0) goto fail;
    if (listen(listener, 1) != 0) goto fail;
    if (getsockname(listener, (struct sockaddr *)&address, &length) != 0) goto fail;

    *client = socket(AF_INET, SOCK_STREAM, 0);
    if (*client < 0) goto fail;
    // Keep the unread client's advertised window small so both archive
    // responses reliably remain queued while their leases are renewed.
    if (setsockopt(*client, SOL_SOCKET, SO_RCVBUF, &small, sizeof(small)) != 0) goto fail;
    if (connect(*client, (struct sockaddr *)&address, length) != 0) goto fail;

    peer = accept(listener, NULL, NULL);
    close(listener);
    listener = -1;
    if (peer < 0) goto fail;
    if (setsockopt(peer, SOL_SOCKET, SO_SNDBUF, &small, sizeof(small)) != 0) goto fail;

    conn = libuv_connection_create(server);
    if (conn == NULL) goto fail;
    if (uv_tcp_open(&conn->handle, peer) != 0) goto fail;
    peer = -1;

    conn->keep_alive = false;
    conn->request.user_data = conn;
    conn->request.method = HTTP_METHOD_GET;
    if (!recording_archive_serve(&conn->request, &conn->response, id, false)) goto fail;
    return conn;

fail:
    if (conn != NULL) libuv_connection_close(conn);
    if (peer >= 0) close(peer);
    if (listener >= 0) close(listener);
    if (*client >= 0) {
        close(*client);
        *client = -1;
    }
    return NULL;
}

typedef struct {
    uv_handle_t *first;
    uv_handle_t *second;
    bool first_open;
    bool second_open;
} stalled_archive_handles_t;

static void find_stalled_archive_handles(uv_handle_t *handle, void *context) {
    stalled_archive_handles_t *state = context;
    if (uv_is_closing(handle)) return;
    if (handle == state->first) state->first_open = true;
    if (handle == state->second) state->second_open = true;
}

static void test_stalled_archive_writes_renew_lease_until_completion(void) {
    uint64_t id = recording(false);
    FILE *file = fopen(source_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    unsigned char block[65536] = {0};
    for (int i = 0; i < 48; i++) TEST_ASSERT_EQUAL_UINT(sizeof(block), fwrite(block, 1, sizeof(block), file));
    fclose(file);
    sql("UPDATE recordings SET size_bytes=3145728;");
    storage_target_t target = archive_target("stalled-reader", true);
    storage_migration_job_t job = move_recording(id, &target);
    TEST_ASSERT_EQUAL_STRING("completed", job.state);
    uv_loop_t loop;
    TEST_ASSERT_EQUAL_INT(0, uv_loop_init(&loop));
    libuv_server_t server = {.loop = &loop};
    int clients[2] = {-1, -1};
    capture_lease_timers = true;
    libuv_connection_t *first = stalled_archive_connection(&server, &clients[0], id);
    libuv_connection_t *second = stalled_archive_connection(&server, &clients[1], id);
    stalled_archive_handles_t handles = {
        .first = first ? (uv_handle_t *)&first->handle : NULL,
        .second = second ? (uv_handle_t *)&second->handle : NULL
    };
    capture_lease_timers = false;

    if (first == NULL || second == NULL || clients[0] < 0 || clients[1] < 0) {
        if (first != NULL) libuv_connection_close(first);
        if (second != NULL) libuv_connection_close(second);
        if (clients[0] >= 0) close(clients[0]);
        if (clients[1] >= 0) close(clients[1]);
        bool drained = false;
        for (int i = 0; i < 5000; i++) {
            uv_run(&loop, UV_RUN_NOWAIT);
            if (!uv_loop_alive(&loop)) {
                drained = true;
                break;
            }
            struct timespec pause = {.tv_nsec = 1000000};
            nanosleep(&pause, NULL);
        }
        if (!drained && uv_loop_alive(&loop)) {
            fprintf(stderr, "Timed out draining loop after stalled archive setup failure\n");
            abort();
        }
        TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
        TEST_FAIL_MESSAGE("Failed to establish stalled archive connections");
    }

    bool stalled = false;
    if (captured_timer_count == 2) for (int i = 0; i < 5000; i++) {
        uv_run(&loop, UV_RUN_NOWAIT);
        handles.first_open = handles.second_open = false;
        uv_walk(&loop, find_stalled_archive_handles, &handles);
        if (!handles.first_open || !handles.second_open || clients[0] < 0 || clients[1] < 0) {
            stalled = false;
            break;
        }
        stalled = uv_stream_get_write_queue_size((uv_stream_t *)handles.first) > 0 &&
                  uv_stream_get_write_queue_size((uv_stream_t *)handles.second) > 0;
        if (stalled) break;
        struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
    }
    if (captured_timer_count != 2 || !stalled) {
        handles.first_open = handles.second_open = false;
        uv_walk(&loop, find_stalled_archive_handles, &handles);
        if (handles.first_open) {
            libuv_connection_close(first);
        }
        if (handles.second_open) {
            libuv_connection_close(second);
        }
        for (int i = 0; i < 2; i++) {
            if (clients[i] >= 0) {
                close(clients[i]);
                clients[i] = -1;
            }
        }
        bool drained = false;
        for (int i = 0; i < 5000; i++) {
            uv_run(&loop, UV_RUN_NOWAIT);
            if (!uv_loop_alive(&loop)) {
                drained = true;
                break;
            }
            struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
        }
        if (!drained) {
            fputs("timed out draining loop in failure cleanup\n", stderr);
            abort();
        }
        TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
        TEST_FAIL_MESSAGE(captured_timer_count != 2
            ? "expected two captured lease timers"
            : "expected both archive streams to stall with queued writes");
    }
    // Advance the database's lease clock without a two-minute wall-clock sleep.
    int lease_update1_result = sql_noassert("UPDATE storage_read_leases SET expires_at=0;");
    captured_callbacks[0](captured_timers[0]);
    bool has_lease_after_first = storage_source_has_lease(id);
    int delete_result = storage_recording_delete(id, "delete during stalled playback", NULL);
    int deletion_first = storage_deletion_process_one();
    // Exercise server shutdown's timer close callback while a write is pending.
    bool close_timer_first_handle = recording_archive_close_timer((uv_handle_t *)&first->handle);
    bool close_timer_first_lease = recording_archive_close_timer((uv_handle_t *)captured_timers[0]);
    if (clients[0] >= 0) {
        close(clients[0]);
        clients[0] = -1;
    }
    libuv_connection_close(first);
    for (int i = 0; i < 10; i++) uv_run(&loop, UV_RUN_NOWAIT);
    int lease_update2_result = sql_noassert("UPDATE storage_read_leases SET expires_at=0;");
    captured_callbacks[1](captured_timers[1]);
    bool has_lease_after_second = storage_source_has_lease(id);
    int deletion_second = storage_deletion_process_one();
    storage_remote_source_t rejected;
    int remote_state = storage_source_remote(id, &rejected);

    // The remaining reader may finish even though new readers are excluded.
    int set_nonblock_result = fcntl(clients[1], F_SETFL, O_NONBLOCK);
    const size_t capacity = 3145728 + 2048;
    char *response = calloc(1, capacity);
    bool response_alloc_ok = (response != NULL);
    int recv_unexpected_errno = 0;
    bool response_buffer_full = false;
    size_t total = 0;
    bool ended = false;
    if (response_alloc_ok && set_nonblock_result == 0) {
        for (int i = 0; i < 15000; i++) {
            uv_run(&loop, UV_RUN_NOWAIT);
            size_t remaining = capacity - total - 1;
            if (remaining == 0) {
                response_buffer_full = true;
                break;
            }
            ssize_t count = recv(clients[1], response + total, remaining, 0);
            if (count > 0) total += (size_t)count;
            else if (count == 0) { ended = true; break; }
            else if (!(errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                recv_unexpected_errno = errno;
                break;
            }
            struct timespec pause = {.tv_nsec = 1000000}; nanosleep(&pause, NULL);
        }
    }
    if (!ended) {
        // Wake the server side of the remaining stream before draining libuv.
        // Its connection may already have been released, so use the owned
        // client socket instead of dereferencing the server pointer.
        shutdown(clients[1], SHUT_RDWR);
    }
    close(clients[1]);
    struct timespec drain_start;
    if (clock_gettime(CLOCK_MONOTONIC, &drain_start) != 0) {
        perror("clock_gettime(CLOCK_MONOTONIC, &drain_start)");
        abort();
    }
    const long drain_timeout_ms = 5000;
    bool drain_timed_out = false;
    for (;;) {
        int drain_result = uv_run(&loop, UV_RUN_NOWAIT);
        if (drain_result == 0) break;

        struct timespec drain_now;
        if (clock_gettime(CLOCK_MONOTONIC, &drain_now) != 0) {
            perror("clock_gettime(CLOCK_MONOTONIC, &drain_now)");
            abort();
        }
        long elapsed_ms = (drain_now.tv_sec - drain_start.tv_sec) * 1000L +
                          (drain_now.tv_nsec - drain_start.tv_nsec) / 1000000L;
        if (elapsed_ms >= drain_timeout_ms) {
            drain_timed_out = true;
            break;
        }

        struct timespec drain_pause = {.tv_nsec = 1000000};
        nanosleep(&drain_pause, NULL);
    }
    if (drain_timed_out) {
        fprintf(stderr, "FATAL: timed out draining archive loop; aborting before fixture teardown\n");
        abort();
    }
    TEST_ASSERT_EQUAL_INT(0, uv_loop_close(&loop));
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, lease_update1_result, "first lease expiry update failed");
    TEST_ASSERT_EQUAL_INT_MESSAGE(SQLITE_OK, lease_update2_result, "second lease expiry update failed");
    TEST_ASSERT_EQUAL_INT(0, set_nonblock_result);
    TEST_ASSERT_TRUE(response_alloc_ok);
    TEST_ASSERT_EQUAL_INT(0, recv_unexpected_errno);
    TEST_ASSERT_FALSE_MESSAGE(response_buffer_full, "archive response exceeded test buffer");
    TEST_ASSERT_TRUE(has_lease_after_first);
    TEST_ASSERT_EQUAL_INT(1, delete_result);
    TEST_ASSERT_EQUAL_INT(0, deletion_first);
    TEST_ASSERT_FALSE(close_timer_first_handle);
    TEST_ASSERT_TRUE(close_timer_first_lease);
    TEST_ASSERT_TRUE(has_lease_after_second);
    TEST_ASSERT_EQUAL_INT(0, deletion_second);
    TEST_ASSERT_EQUAL_INT(STORAGE_SOURCE_DELETING, remote_state);
    TEST_ASSERT_TRUE(ended);
    char *body = strstr(response, "\r\n\r\n");
    TEST_ASSERT_NOT_NULL(body);
    body += 4;
    TEST_ASSERT_EQUAL_UINT(3145728, total - (size_t)(body - response));
    unsigned char digest[32]; char hash[65];
    TEST_ASSERT_EQUAL_INT(0, mbedtls_sha256((unsigned char *)body, 3145728, digest, 0));
    for (int i = 0; i < 32; i++) snprintf(hash + i * 2, 3, "%02x", digest[i]);
    free(response);
    TEST_ASSERT_EQUAL_STRING(job.checksum, hash);
    // Once both responses finish, renewal stops and normal expiry permits cleanup.
    sql("UPDATE storage_read_leases SET expires_at=0;");
    for (int i = 0; i < 16 && scalar("SELECT count(*) FROM recordings;"); i++) storage_deletion_process_one();
    TEST_ASSERT_EQUAL_INT(0, scalar("SELECT count(*) FROM recordings;"));
}

int main(int argc, char **argv) {
    if (argc == 9 && strcmp(argv[1], "--resume-helper") == 0)
        return multipart_resume_helper(argv);
    if (!getenv("LIGHTNVR_TEST_S3_ENDPOINT") || !mkdtemp(root)) return 2;
    snprintf(db_path, sizeof(db_path), "%s/catalog.sqlite", root);
    snprintf(source_path, sizeof(source_path), "%s/clip.mp4", root);
    safe_strcpy(g_config.storage_path, root, sizeof(g_config.storage_path), 0);
    if (init_database_ex(db_path, DB_INIT_NO_BACKUP | DB_INIT_NO_CHECK)) return 2;
    stream_config_t camera = {0};
    safe_strcpy(camera.name, "archive-camera", sizeof(camera.name), 0);
    safe_strcpy(camera.url, "rtsp://fixture/live", sizeof(camera.url), 0);
    camera.enabled = true;
    if (!add_stream_config(&camera)) return 2;
    UNITY_BEGIN();
    RUN_TEST(test_verified_archive_and_retrieval);
    RUN_TEST(test_changed_s3_destination_blocks_catalog_commit);
    RUN_TEST(test_transient_s3_reverification_failure_remains_retryable);
    RUN_TEST(test_interrupted_s3_reverification_without_operator_cancel_retries);
    RUN_TEST(test_verification_failure_preserves_source);
    RUN_TEST(test_protected_recording_archives_after_ordinary_expiry);
    RUN_TEST(test_archive_budget_queues_only_needed_oldest_recordings);
    RUN_TEST(test_archive_budget_respects_policy_minimum_retention);
    RUN_TEST(test_archive_budget_rechecks_current_eligibility);
    RUN_TEST(test_archive_budget_does_not_delete_primary_for_replica_usage);
    RUN_TEST(test_lifecycle_scheduler_with_large_migration_backlog);
    RUN_TEST(test_empty_policy_view_does_not_scan_recording_history);
    RUN_TEST(test_policy_view_preserves_revision_and_legacy_fallback);
    RUN_TEST(test_historical_policy_survives_current_policy_deletion);
    RUN_TEST(test_failed_migration_uses_recording_policy_uuid_for_violation);
    RUN_TEST(test_replica_round_robin_cursor_persists);
    RUN_TEST(test_api_responsive_during_lifecycle_scan);
    RUN_TEST(test_reconcile_read_failure_preserves_violations);
    RUN_TEST(test_reconcile_batches_violation_writes_and_resolutions);
    RUN_TEST(test_failed_delete_retains_inventory_until_retry);
    RUN_TEST(test_unsafe_bucket_configuration_rejected);
    RUN_TEST(test_multipart_resume_after_restart);
    RUN_TEST(test_existing_archive_promotion_and_pressure);
    RUN_TEST(test_destination_loss_preserves_cleanup_source);
    RUN_TEST(test_orphan_scan_excludes_unmounted_archive_target);
    RUN_TEST(test_archive_range_proxy_and_disconnect);
    RUN_TEST(test_retention_after_archive_and_indefinite_override);
    RUN_TEST(test_final_s3_cleanup_verify_failure_retains_source);
    RUN_TEST(test_archive_restore_without_retrieval_cache);
    RUN_TEST(test_restore_retains_s3_source_if_destination_changes_during_probe);
    RUN_TEST(test_archive_restore_cancelled_after_bind_keeps_source);
    RUN_TEST(test_restore_postverification_stat_error_remains_retryable);
    RUN_TEST(test_restore_postverification_identity_change_is_permanent);
    RUN_TEST(test_archive_restore_bind_failure_cleans_owned_staging);
    RUN_TEST(test_archive_source_verify_failure_remains_retryable);
    RUN_TEST(test_archive_source_verify_conflict_is_permanent);
    RUN_TEST(test_archive_source_descriptor_stat_errors_are_reported);
    RUN_TEST(test_archive_source_nonregular_descriptor_is_rejected);
    RUN_TEST(test_archive_source_verify_cancel_preserves_source);
    RUN_TEST(test_restore_staging_replacement_is_preserved);
    RUN_TEST(test_replaced_s3_source_survives_migration_and_recording_cleanup);
    RUN_TEST(test_policy_expiry_rechecks_override);
    RUN_TEST(test_retrieval_wait_does_not_exhaust_migration_attempts);
    RUN_TEST(test_s3_destination_loss_during_source_probe_retains_source);
    RUN_TEST(test_cache_preserves_shared_target_reserve);
    RUN_TEST(test_ambiguous_multipart_completion_recovers);
    RUN_TEST(test_multipart_conditional_conflict_restarts_upload);
    RUN_TEST(test_archive_admin_summary_retry_and_permissions);
    RUN_TEST(test_recording_status_follows_archive_and_retrieval_lifecycle);
    RUN_TEST(test_archive_http_rejects_invalid_ranges_and_bounds_concurrency);
    RUN_TEST(test_cache_eviction_preserves_archive_and_active_reader);
    RUN_TEST(test_corrupt_retrieval_never_publishes_cache);
    RUN_TEST(test_s3_configuration_api_and_archive_budget);
    RUN_TEST(test_multipart_cancellation_aborts_owned_upload_and_preserves_source);
    RUN_TEST(test_archive_credentials_require_private_regular_files);
    RUN_TEST(test_archive_credentials_reject_symlinked_directory_components);
    RUN_TEST(test_scoped_credentials_use_fresh_operator_lifecycle_inspection);
    RUN_TEST(test_lifecycle_attestation_rejects_stale_mismatched_and_unsafe_files);
    RUN_TEST(test_lifecycle_attestation_cannot_override_provider_checks);
    RUN_TEST(test_failed_download_stat_retains_unverified_staging_entry);
    RUN_TEST(test_failed_download_stream_cleans_owned_staging_entry);
    RUN_TEST(test_download_binds_created_staging_before_transfer);
    RUN_TEST(test_s3_nested_keys_preserve_slashes_and_escape_literal_percent);
    RUN_TEST(test_s3_upload_rejects_invalid_checksum_format);
    RUN_TEST(test_range_read_rejects_replaced_archive_object);
    RUN_TEST(test_cancelled_download_preserves_replacement_staging_path);
    RUN_TEST(test_successful_download_rejects_replaced_staging_path);
    RUN_TEST(test_s3_destination_appearing_after_head_is_not_overwritten);
    RUN_TEST(test_conditional_multipart_completion_preserves_existing_object);
    RUN_TEST(test_s3_single_put_rejects_oversized_source_without_job);
    RUN_TEST(test_batch_export_waits_for_verified_archive_source);
    RUN_TEST(test_legacy_age_cleanup_honors_archive_retention_override);
    RUN_TEST(test_policy_retention_overrides_global_age_cutoff);
    RUN_TEST(test_expired_multipart_upload_restarts_from_source);
    RUN_TEST(test_unpublished_corrupt_destination_is_retained_size_mismatch);
    RUN_TEST(test_unpublished_corrupt_destination_is_retained_hash_mismatch);
    RUN_TEST(test_unpublished_corrupt_destination_is_retained_existing_copy);
    RUN_TEST(test_archive_replica_failover_and_local_status);
    RUN_TEST(test_retrieval_queue_counts_only_active_work);
    RUN_TEST(test_catalog_failure_only_reclaims_idle_owned_cache);
    RUN_TEST(test_missing_source_mount_defers_archive_and_filesystem_moves);
    RUN_TEST(test_storage_workers_do_not_rollback_an_unowned_transaction);
    RUN_TEST(test_stalled_archive_writes_renew_lease_until_completion);
    int result = UNITY_END();
    shutdown_database();
    if (nftw(root, remove_fixture_entry, 16, FTW_DEPTH | FTW_PHYS) != 0) {
        fprintf(stderr, "failed to remove archive test fixture: %s\n", root);
        return 1;
    }
    return result;
}
