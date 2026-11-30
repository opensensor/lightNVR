/**
 * @file test_db_detections.c
 * @brief Layer 2 — detection storage and retrieval via SQLite
 *
 * Tests store_detections_in_db, get_detections_from_db,
 * get_detections_from_db_time_range, has_detections_in_time_range,
 * delete_old_detections, get_detection_labels_summary,
 * and update_detections_recording_id.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "utils/strings.h"
#include "database/db_core.h"
#include "database/db_detections.h"
#include "database/db_recordings.h"
#include "video/detection_result.h"

static char TEST_DB_PATH[] = "/tmp/lightnvr_unit_detections_test.XXXXXX.db";
static bool inject_step_interrupt, step_interrupt_hit;
static int inject_step_interrupt_countdown;

int __real_sqlite3_step(sqlite3_stmt *statement);
int __wrap_sqlite3_step(sqlite3_stmt *statement) {
    const char *sql = sqlite3_sql(statement);
    if (inject_step_interrupt && sql &&
        strstr(sql, "FROM detections WHERE stream_name = ?") &&
        strstr(sql, "ORDER BY timestamp DESC LIMIT ?")) {
        if (inject_step_interrupt_countdown > 0) {
            inject_step_interrupt_countdown--;
        }
        if (inject_step_interrupt_countdown <= 0) {
            inject_step_interrupt = false;
            step_interrupt_hit = true;
            return SQLITE_INTERRUPT;
        }
    }
    return __real_sqlite3_step(statement);
}

/* matching_step_to_interrupt is one-based: 1 interrupts the first matching
 * sqlite3_step, 2 the second. Nonpositive values disable injection.
 */
static void sqlite_test_inject_interrupt_on_matching_step(int matching_step_to_interrupt) {
    inject_step_interrupt = matching_step_to_interrupt > 0;
    inject_step_interrupt_countdown = matching_step_to_interrupt;
    step_interrupt_hit = false;
}

static void sqlite_test_inject_interrupt_on_step(int enabled) {
    sqlite_test_inject_interrupt_on_matching_step(enabled != 0 ? 1 : 0);
}

static bool sqlite_test_interrupt_on_step_was_hit(void) {
    return step_interrupt_hit;
}

static detection_result_t make_result(const char *label, float conf) {
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = 1;
    safe_strcpy(r.detections[0].label, label, MAX_LABEL_LENGTH, 0);
    r.detections[0].confidence = conf;
    r.detections[0].x = 0.1f; r.detections[0].y = 0.1f;
    r.detections[0].width = 0.2f; r.detections[0].height = 0.2f;
    r.detections[0].track_id = -1;
    return r;
}

static recording_metadata_t make_recording(const char *stream, const char *path,
                                           time_t start_time, time_t end_time) {
    recording_metadata_t recording;
    memset(&recording, 0, sizeof(recording));
    safe_strcpy(recording.stream_name, stream, sizeof(recording.stream_name), 0);
    safe_strcpy(recording.file_path, path, sizeof(recording.file_path), 0);
    safe_strcpy(recording.codec, "h264", sizeof(recording.codec), 0);
    safe_strcpy(recording.trigger_type, "scheduled",
                sizeof(recording.trigger_type), 0);
    recording.start_time = start_time;
    recording.end_time = end_time;
    recording.size_bytes = 1000;
    recording.width = 1920;
    recording.height = 1080;
    recording.fps = 30;
    recording.is_complete = true;
    recording.retention_tier = RETENTION_TIER_STANDARD;
    return recording;
}

static int summary_count_for_label(const recording_detection_summary_t *summary,
                                   const char *label) {
    for (int i = 0; i < summary->label_count; i++) {
        if (strcmp(summary->labels[i].label, label) == 0) {
            return summary->labels[i].count;
        }
    }
    return 0;
}

static int init_unique_test_db_path(void) {
    int fd = mkstemps(TEST_DB_PATH, 3);
    if (fd < 0) return -1;
    return close(fd);
}

static void cleanup_test_db_path(void) {
    char sidecar_path[sizeof(TEST_DB_PATH) + 16];

    unlink(TEST_DB_PATH);

    snprintf(sidecar_path, sizeof(sidecar_path), "%s-wal", TEST_DB_PATH);
    unlink(sidecar_path);

    snprintf(sidecar_path, sizeof(sidecar_path), "%s-shm", TEST_DB_PATH);
    unlink(sidecar_path);

    snprintf(sidecar_path, sizeof(sidecar_path), "%s-journal", TEST_DB_PATH);
    unlink(sidecar_path);

    snprintf(sidecar_path, sizeof(sidecar_path), "%s.bak", TEST_DB_PATH);
    unlink(sidecar_path);
    snprintf(sidecar_path, sizeof(sidecar_path), "%s.backups", TEST_DB_PATH);
    rmdir(sidecar_path);
}

static void clear_detections(void) {
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM detections;", NULL, NULL, NULL));
}

static sqlite3_stmt *g_fixture_stmt = NULL;

static void insert_raw_detection(const char *stream, const char *label,
                                 time_t timestamp) {
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "INSERT INTO detections (stream_name, timestamp, label, confidence, source) "
        "VALUES (?, ?, ?, 0.5, '');", -1, &g_fixture_stmt, NULL));
    sqlite3_bind_text(g_fixture_stmt, 1, stream, -1, SQLITE_STATIC);
    sqlite3_bind_int64(g_fixture_stmt, 2, (sqlite3_int64)timestamp);
    sqlite3_bind_text(g_fixture_stmt, 3, label, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
}

typedef struct {
    int calls;
    int abort_after;
} query_progress_t;

static int abort_runaway_query(void *context) {
    query_progress_t *progress = (query_progress_t *)context;
    progress->calls++;
    return progress->calls > progress->abort_after;
}

void setUp(void)    { inject_step_interrupt = step_interrupt_hit = false; clear_detections(); }
void tearDown(void) {
    inject_step_interrupt = false;
    if (g_fixture_stmt != NULL) {
        sqlite3_finalize(g_fixture_stmt);
        g_fixture_stmt = NULL;
    }

    sqlite3_exec(get_db_handle(), "ROLLBACK;", NULL, NULL, NULL);
}

/* store and retrieve */
void test_store_and_get_detections(void) {
    detection_result_t r = make_result("person", 0.9f);
    time_t now = time(NULL);
    int rc = store_detections_in_db("cam1", &r, now, 0);
    TEST_ASSERT_EQUAL_INT(0, rc);

    detection_result_t out;
    int n = get_detections_from_db("cam1", &out, 0);
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_EQUAL_INT(r.count, out.count);
    TEST_ASSERT_EQUAL_STRING(r.detections[0].label, out.detections[0].label);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, r.detections[0].confidence, out.detections[0].confidence);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, r.detections[0].x, out.detections[0].x);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, r.detections[0].y, out.detections[0].y);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, r.detections[0].width, out.detections[0].width);
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, r.detections[0].height, out.detections[0].height);
    TEST_ASSERT_EQUAL_INT(r.detections[0].track_id, out.detections[0].track_id);
}

void test_store_preserves_explicit_camera_uuid(void) {
    detection_result_t r = make_result("person", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db_for_camera(
        "capture-camera", "renamed-stream", &r, time(NULL), 0));

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT camera_uuid FROM detections WHERE stream_name = ? LIMIT 1;",
        -1, &g_fixture_stmt, NULL));
    sqlite3_bind_text(g_fixture_stmt, 1, "renamed-stream", -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("capture-camera", sqlite3_column_text(g_fixture_stmt, 0));
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
}

/* Invalid counts must fail before a transaction or any array access. */
void test_store_rejects_invalid_detection_counts(void) {
    detection_result_t r = make_result("person", 0.9f);
    const int invalid_counts[] = {-1, MAX_DETECTIONS + 1};
    for (size_t i = 0; i < sizeof(invalid_counts) / sizeof(invalid_counts[0]); i++) {
        r.count = invalid_counts[i];
        TEST_ASSERT_EQUAL_INT(-1, store_detections_in_db("cam1", &r, 100, 0));
        TEST_ASSERT_EQUAL_INT(-1, store_detections_in_db_for_camera(
            "00000000-0000-4000-8000-000000000001", "cam1", &r, 100, 0));
        TEST_ASSERT_EQUAL_INT(-1, store_external_motion_detections("cam1", &r, 100, 0));
        TEST_ASSERT_TRUE(sqlite3_get_autocommit(get_db_handle()));
        detection_result_t out;
        TEST_ASSERT_EQUAL_INT(0, get_detections_from_db("cam1", &out, 0));
    }
    r.count = 0;
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam1", &r, 100, 0));
    r.count = 1;
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam1", &r, 100, 0));
    detection_result_t out;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db("cam1", &out, 0));
}

/* time range filter */
void test_get_detections_time_range(void) {
    time_t now = time(NULL);
    time_t start = now - 200;
    time_t end = now;

    detection_result_t before = make_result("before", 0.8f);
    detection_result_t at_start = make_result("at_start", 0.8f);
    detection_result_t inside = make_result("inside", 0.8f);
    detection_result_t at_end = make_result("at_end", 0.8f);
    detection_result_t after = make_result("after", 0.8f);

    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2", &before, start - 1, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2", &at_start, start, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2", &inside, now - 100, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2", &at_end, end, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2", &after, end + 1, 0));

    detection_result_t out;
    int n = get_detections_from_db_time_range("cam2", &out, 0, start, end);
    TEST_ASSERT_EQUAL_INT(3, n);
    TEST_ASSERT_EQUAL_STRING("at_end", out.detections[0].label);
    TEST_ASSERT_EQUAL_STRING("inside", out.detections[1].label);
    TEST_ASSERT_EQUAL_STRING("at_start", out.detections[2].label);
}

void test_get_detections_time_range_with_max_age(void) {
    time_t now = time(NULL);
    time_t start = now - 120;
    time_t end = now;
    int max_age = 30;

    detection_result_t old_in_range = make_result("old_in_range", 0.8f);
    detection_result_t recent_in_range = make_result("recent_in_range", 0.8f);

    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2_max_age", &old_in_range, now - 90, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam2_max_age", &recent_in_range, now - 10, 0));

    detection_result_t out;
    int n = get_detections_from_db_time_range("cam2_max_age", &out, max_age, start, end);
    TEST_ASSERT_EQUAL_INT(1, n);
    TEST_ASSERT_EQUAL_STRING("recent_in_range", out.detections[0].label);
}

void test_time_range_preserves_track_and_zone(void) {
    detection_result_t row = make_result("person", 0.9f);
    row.detections[0].track_id = 42;
    safe_strcpy(row.detections[0].zone_id, "entry", MAX_ZONE_ID_LENGTH, 0);
    time_t now = time(NULL);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_metadata", &row, now, 0));
    detection_result_t out;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db_time_range(
        "cam_metadata", &out, 0, now - 1, now + 1));
    TEST_ASSERT_EQUAL_INT(42, out.detections[0].track_id);
    TEST_ASSERT_EQUAL_STRING("entry", out.detections[0].zone_id);
}

void test_readonly_detections_preserve_track_and_zone(void) {
    time_t now = time(NULL);

    detection_result_t included = make_result("tracked", 0.9f);
    included.detections[0].track_id = 17;
    safe_strcpy(included.detections[0].zone_id, "front", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_readonly_meta", &included, now, 0));

    detection_result_t too_old = make_result("too_old", 0.9f);
    too_old.detections[0].track_id = 99;
    safe_strcpy(too_old.detections[0].zone_id, "old", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_readonly_meta", &too_old, now - 1000, 0));

    detection_result_t before_start = make_result("before_start", 0.9f);
    before_start.detections[0].track_id = 98;
    safe_strcpy(before_start.detections[0].zone_id, "before", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_readonly_meta", &before_start, now - 10, 0));

    detection_result_t after_end = make_result("after_end", 0.9f);
    after_end.detections[0].track_id = 97;
    safe_strcpy(after_end.detections[0].zone_id, "after", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_readonly_meta", &after_end, now + 10, 0));

    const struct {
        uint64_t max_age;
        time_t start, end;
        int count;
        const char *labels[3];
    } cases[] = {
        {120, 0, 0, 3, {"after_end", "tracked", "before_start"}},
        {0, now - 1, 0, 2, {"after_end", "tracked"}},
        {0, 0, now + 1, 3, {"tracked", "before_start", "too_old"}},
        {0, now - 1, now + 1, 1, {"tracked"}},
        {5, now - 20, now + 1, 1, {"tracked"}},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        detection_result_t out;
        time_t timestamps[MAX_DETECTIONS];
        TEST_ASSERT_EQUAL_INT(cases[i].count, get_detection_results_readonly(
            "cam_readonly_meta", &out, timestamps, NULL,
            cases[i].max_age, cases[i].start, cases[i].end));
        for (int j = 0; j < cases[i].count; j++) {
            TEST_ASSERT_EQUAL_STRING(cases[i].labels[j], out.detections[j].label);
            if (strcmp(cases[i].labels[j], "tracked") == 0) {
                TEST_ASSERT_EQUAL_INT(17, out.detections[j].track_id);
                TEST_ASSERT_EQUAL_STRING("front", out.detections[j].zone_id);
            }
        }
    }
}

void test_camera_readonly_detections_preserve_track_and_zone(void) {
    time_t now = time(NULL);
    detection_result_t row = make_result("tracked-camera", 0.9f);
    row.detections[0].track_id = 23;
    safe_strcpy(row.detections[0].zone_id, "side", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db_for_camera(
        "camera-readonly", "cam_readonly_scope", &row, now, 0));

    detection_result_t other = make_result("tracked-other-camera", 0.8f);
    other.detections[0].track_id = 99;
    safe_strcpy(other.detections[0].zone_id, "other-zone", MAX_ZONE_ID_LENGTH, 0);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db_for_camera(
        "camera-other", "cam_readonly_scope", &other, now, 0));

    detection_result_t out;
    time_t timestamps[MAX_DETECTIONS];
    TEST_ASSERT_EQUAL_INT(1, get_detection_results_for_camera_readonly(
        "camera-readonly", "cam_readonly_scope", &out, timestamps, NULL,
        0, now - 1, now + 1));
    TEST_ASSERT_EQUAL_INT(23, out.detections[0].track_id);
    TEST_ASSERT_EQUAL_STRING("side", out.detections[0].zone_id);

    detection_result_t old = make_result("old-camera", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db_for_camera(
        "camera-readonly", "cam_readonly_scope", &old, now - 10, 0));
    TEST_ASSERT_EQUAL_INT(1, get_detection_results_for_camera_readonly(
        "camera-readonly", "cam_readonly_scope", &out, timestamps, NULL,
        5, now - 20, now + 1));
    TEST_ASSERT_EQUAL_STRING("tracked-camera", out.detections[0].label);
}

void test_camera_labels_keep_smallest_across_cameras(void) {
    insert_raw_detection("cam_labels", "zebra", 100);
    insert_raw_detection("cam_labels", "yak", 101);
    insert_raw_detection("cam_labels", "ant", 102);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE detections SET camera_uuid = CASE label "
        "WHEN 'ant' THEN 'camera-b' ELSE 'camera-a' END "
        "WHERE stream_name = 'cam_labels';", NULL, NULL, NULL));
    const char *cameras[] = {"camera-a", "camera-b"};
    char labels[2][MAX_LABEL_LENGTH];
    TEST_ASSERT_EQUAL_INT(2, get_unique_detection_labels_for_cameras_on_connection(
        get_db_handle(), cameras, 2, labels, 2));
    TEST_ASSERT_EQUAL_STRING("ant", labels[0]);
    TEST_ASSERT_EQUAL_STRING("yak", labels[1]);
}

/* An interrupted SQLite step must be reported as a query failure. */
void test_get_detections_time_range_reports_step_error(void) {
    sqlite3 *db = get_db_handle();
    time_t now = time(NULL);
    detection_result_t row = make_result("car", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_step_error", &row, now, 0));

    detection_result_t out;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db_time_range(
        "cam_step_error", &out, 0, now - 1, now + 1));

    /* Inject SQLITE_INTERRUPT specifically at sqlite3_step so this test
     * exercises step-error handling rather than prepare-time interruption. */
    sqlite_test_inject_interrupt_on_step(1);
    int result = get_detections_from_db_time_range(
        "cam_step_error", &out, 0, now - 1, now + 1);
    TEST_ASSERT_TRUE(sqlite_test_interrupt_on_step_was_hit());
    TEST_ASSERT_EQUAL_INT(-1, result);
    sqlite_test_inject_interrupt_on_step(0);
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db_time_range(
        "cam_step_error", &out, 0, now - 1, now + 1));

    /* Also fail after one row has been read, on the next sqlite3_step. */
    sqlite_test_inject_interrupt_on_matching_step(2);
    result = get_detections_from_db_time_range(
        "cam_step_error", &out, 0, now - 1, now + 1);
    TEST_ASSERT_TRUE(sqlite_test_interrupt_on_step_was_hit());
    TEST_ASSERT_EQUAL_INT(-1, result);
    sqlite_test_inject_interrupt_on_step(0);
}

/* A point detection with no stored end stays a point; only an open
 * external-motion interval extends to the current time. */
void test_null_detection_end_respects_source_in_unbounded_queries(void) {
    time_t now = time(NULL);
    time_t point_time = now - 60;
    insert_raw_detection("cam_null_end", "point", point_time);
    insert_raw_detection("cam_null_end", "motion", point_time - 1);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE detections SET source = 'external_motion' "
        "WHERE stream_name = 'cam_null_end' AND label = 'motion';",
        NULL, NULL, NULL));

    for (int with_end_filter = 0; with_end_filter < 2; with_end_filter++) {
        detection_result_t result;
        time_t starts[MAX_DETECTIONS] = {0};
        time_t ends[MAX_DETECTIONS] = {0};
        int count = get_detection_results_readonly(
            "cam_null_end", &result, starts, ends, 0, 0,
            with_end_filter ? now : 0);
        time_t after_query = time(NULL);
        TEST_ASSERT_EQUAL_INT(2, count);
        TEST_ASSERT_EQUAL_STRING("point", result.detections[0].label);
        TEST_ASSERT_EQUAL_INT64(point_time, starts[0]);
        TEST_ASSERT_EQUAL_INT64(point_time, ends[0]);
        TEST_ASSERT_EQUAL_STRING("motion", result.detections[1].label);
        TEST_ASSERT_EQUAL_INT64(point_time - 1, starts[1]);
        TEST_ASSERT_GREATER_OR_EQUAL_INT64(now - 2, ends[1]);
        TEST_ASSERT_LESS_OR_EQUAL_INT64(after_query, ends[1]);
    }
}

/* has_detections_in_time_range positive */
void test_has_detections_in_time_range_found(void) {
    time_t now = time(NULL);
    detection_result_t r = make_result("dog", 0.7f);
    store_detections_in_db("cam3", &r, now - 50, 0);

    int rc = has_detections_in_time_range("cam3", now - 100, now);
    TEST_ASSERT_EQUAL_INT(1, rc);
}

/* has_detections_in_time_range negative */
void test_has_detections_in_time_range_not_found(void) {
    int rc = has_detections_in_time_range("cam_empty", time(NULL) - 100, time(NULL));
    TEST_ASSERT_EQUAL_INT(0, rc);
}

/* delete_old_detections */
void test_delete_old_detections(void) {
    time_t now = time(NULL);
    detection_result_t r = make_result("cat", 0.6f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam4", &r, now - 10000, 0));
    detection_result_t recent = make_result("dog", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam4", &recent, now, 0));

    int deleted = delete_old_detections(100); /* max_age = 100 seconds */
    TEST_ASSERT_EQUAL_INT(1, deleted);
    detection_result_t remaining;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db("cam4", &remaining, 0));
    TEST_ASSERT_EQUAL_STRING("dog", remaining.detections[0].label);
}

void test_global_prune_batches_and_preserves_open_motion(void) {
    sqlite3 *db = get_db_handle();
    time_t now = time(NULL);
    int rc = sqlite3_exec(db, "BEGIN TRANSACTION;", NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    rc = sqlite3_prepare_v2(db,
        "INSERT INTO detections (stream_name, timestamp, label, confidence, source) "
        "VALUES ('prune_many', ?, 'old-point', 0.5, '');",
        -1, &g_fixture_stmt, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    int insert_rc = SQLITE_OK;
    for (int i = 0; i < 1001; i++) {
        insert_rc = sqlite3_bind_int64(g_fixture_stmt, 1, (sqlite3_int64)(now - 500));
        if (insert_rc != SQLITE_OK) break;
        insert_rc = sqlite3_step(g_fixture_stmt);
        if (insert_rc != SQLITE_DONE) break;
        insert_rc = sqlite3_reset(g_fixture_stmt);
        if (insert_rc != SQLITE_OK) break;
        insert_rc = sqlite3_clear_bindings(g_fixture_stmt);
        if (insert_rc != SQLITE_OK) break;
    }
    rc = sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
    if (insert_rc != SQLITE_OK || rc != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, insert_rc);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    rc = sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "INSERT INTO detections (stream_name, timestamp, label, confidence, source, event_end_time) "
        "VALUES ('prune_many', strftime('%s','now')-500, 'closed-motion', 0.5, 'external_motion', strftime('%s','now')-200),"
        "('prune_many', strftime('%s','now')-500, 'open-motion', 0.5, 'external_motion', NULL),"
        "('prune_many', strftime('%s','now'), 'recent-point', 0.5, '', NULL);",
        NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(1002, delete_old_detections(100));
    TEST_ASSERT_EQUAL_INT(0, delete_old_detections(100));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db,
        "SELECT COUNT(*) FROM detections WHERE stream_name='prune_many' "
        "AND label IN ('open-motion', 'recent-point');", -1, &g_fixture_stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_INT(2, sqlite3_column_int(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(g_fixture_stmt));
    g_fixture_stmt = NULL;
}

void test_stream_prune_keeps_open_motion_and_respects_batch_limit(void) {
    time_t now = time(NULL);
    insert_raw_detection("prune_cam", "old-point", now - 500);
    insert_raw_detection("prune_cam", "old-closed", now - 500);
    insert_raw_detection("prune_cam", "open-motion", now - 500);
    insert_raw_detection("prune_cam", "recent-closed", now - 500);
    insert_raw_detection("other_cam", "other-old-point", now - 500);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE detections SET source='external_motion' "
        "WHERE stream_name='prune_cam' AND label!='old-point';"
        "UPDATE detections SET event_end_time=CAST(strftime('%s','now') AS INTEGER)-200 "
        "WHERE stream_name='prune_cam' AND label='old-closed';"
        "UPDATE detections SET event_end_time=CAST(strftime('%s','now') AS INTEGER)-10 "
        "WHERE stream_name='prune_cam' AND label='recent-closed';",
        NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(1, delete_old_detections_for_stream("prune_cam", 100, 1));
    TEST_ASSERT_EQUAL_INT(1, delete_old_detections_for_stream("prune_cam", 100, 1));
    TEST_ASSERT_EQUAL_INT(0, delete_old_detections_for_stream("prune_cam", 100, 1));

    detection_result_t remaining;
    TEST_ASSERT_EQUAL_INT(2, get_detections_from_db("prune_cam", &remaining, 0));
    int saw_open_motion = 0;
    int saw_recent_closed = 0;
    for (int i = 0; i < remaining.count; i++) {
        if (strcmp(remaining.detections[i].label, "open-motion") == 0) {
            saw_open_motion = 1;
        } else if (strcmp(remaining.detections[i].label, "recent-closed") == 0) {
            saw_recent_closed = 1;
        } else {
            TEST_FAIL_MESSAGE("Unexpected remaining label for prune_cam");
        }
    }
    TEST_ASSERT_EQUAL_INT(1, saw_open_motion);
    TEST_ASSERT_EQUAL_INT(1, saw_recent_closed);

    detection_result_t other_remaining;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db("other_cam", &other_remaining, 0));
    TEST_ASSERT_EQUAL_STRING("other-old-point", other_remaining.detections[0].label);
}

/* get_detection_labels_summary */
void test_get_detection_labels_summary(void) {
    time_t now = time(NULL);
    detection_result_t r1 = make_result("person", 0.9f);
    detection_result_t r2 = make_result("car",    0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam5", &r1, now - 10, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam5", &r2, now - 5, 0));
    /* Repeat one label so the test verifies aggregation, not just retrieval. */
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam5", &r1, now - 1, 0));

    detection_label_summary_t labels[MAX_DETECTION_LABELS];
    int n = get_detection_labels_summary("cam5", now - 100, now,
                                         labels, MAX_DETECTION_LABELS);
    TEST_ASSERT_EQUAL_INT(2, n);

    int person_count = -1;
    int car_count = -1;
    for (int i = 0; i < n; i++) {
        if (strcmp(labels[i].label, "person") == 0) {
            person_count = labels[i].count;
        } else if (strcmp(labels[i].label, "car") == 0) {
            car_count = labels[i].count;
        } else {
            TEST_FAIL_MESSAGE("Unexpected label in summary");
        }
    }

    TEST_ASSERT_EQUAL_INT(2, person_count);
    TEST_ASSERT_EQUAL_INT(1, car_count);
}

void test_get_unique_detection_labels_for_streams(void) {
    time_t now = time(NULL);
    detection_result_t person = make_result("person", 0.9f);
    detection_result_t car = make_result("car", 0.8f);
    detection_result_t dog = make_result("dog", 0.7f);

    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "authorized-camera", &person, now - 3, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "authorized-camera", &car, now - 2, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "authorized-camera", &car, now - 1, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "other-camera", &dog, now - 1, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "other-camera", &car, now, 0));
    /* Blank labels never reach the filter list. */
    insert_raw_detection("authorized-camera", "", now);
    insert_raw_detection("authorized-camera", "   ", now);

    const char *one_stream[] = {"authorized-camera"};
    char labels[MAX_UNIQUE_DETECTION_LABELS][MAX_LABEL_LENGTH];
    int count = get_unique_detection_labels_for_streams(
        one_stream, 1, labels, MAX_UNIQUE_DETECTION_LABELS);
    TEST_ASSERT_EQUAL_INT(2, count);
    TEST_ASSERT_EQUAL_STRING("car", labels[0]);
    TEST_ASSERT_EQUAL_STRING("person", labels[1]);

    /* Labels shared by several streams appear once, sorted across streams. */
    const char *two_streams[] = {"other-camera", "authorized-camera"};
    count = get_unique_detection_labels_for_streams(
        two_streams, 2, labels, MAX_UNIQUE_DETECTION_LABELS);
    TEST_ASSERT_EQUAL_INT(3, count);
    TEST_ASSERT_EQUAL_STRING("car", labels[0]);
    TEST_ASSERT_EQUAL_STRING("dog", labels[1]);
    TEST_ASSERT_EQUAL_STRING("person", labels[2]);

    /* max_labels keeps the smallest labels, as the old LIMIT did. */
    char two_labels[2][MAX_LABEL_LENGTH];
    count = get_unique_detection_labels_for_streams(
        two_streams, 2, two_labels, 2);
    TEST_ASSERT_EQUAL_INT(2, count);
    TEST_ASSERT_EQUAL_STRING("car", two_labels[0]);
    TEST_ASSERT_EQUAL_STRING("dog", two_labels[1]);

    /* Unknown or empty stream lists yield nothing rather than an error. */
    const char *unknown[] = {"missing-camera", ""};
    TEST_ASSERT_EQUAL_INT(0, get_unique_detection_labels_for_streams(
        unknown, 2, labels, MAX_UNIQUE_DETECTION_LABELS));
    TEST_ASSERT_EQUAL_INT(0, get_unique_detection_labels_for_streams(
        one_stream, 0, labels, MAX_UNIQUE_DETECTION_LABELS));
}

/* Regression for the recordings filter timing out on large databases: the
 * label list must come from index seeks, not from a DISTINCT that visits
 * every detection row of every authorized stream. */
void test_unique_detection_label_walk_seeks_instead_of_scanning(void) {
    sqlite3 *db = get_db_handle();
    time_t now = time(NULL);
    static const char *const cycle[] = {"vehicle", "person", "animal"};
    /* A label longer than MAX_LABEL_LENGTH must neither stall the walk on
     * its truncated prefix nor be lost. */
    char long_label[MAX_LABEL_LENGTH + 16];
    memset(long_label, 'z', sizeof(long_label) - 1);
    long_label[sizeof(long_label) - 1] = '\0';

    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(db, "BEGIN TRANSACTION;", NULL, NULL, NULL));
    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db,
        "INSERT INTO detections (stream_name, timestamp, label, confidence, source) "
        "VALUES ('walk_cam', ?, ?, 0.5, '');", -1, &g_fixture_stmt, NULL));
    for (int i = 0; i < 20000; i++) {
        sqlite3_bind_int64(g_fixture_stmt, 1, (sqlite3_int64)(now - 100000 + i));
        sqlite3_bind_text(g_fixture_stmt, 2, i == 777 ? long_label : cycle[i % 3], -1,
                          SQLITE_STATIC);
        TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
        sqlite3_reset(g_fixture_stmt);
        sqlite3_clear_bindings(g_fixture_stmt);
    }
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL));

    /* The DISTINCT query the handler used to run blows through this budget
     * on the same rows, so the budget catches a regression back to a scan. */
    query_progress_t progress = {.calls = 0, .abort_after = 20};
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);
    int scan_rc = sqlite3_exec(db,
        "SELECT DISTINCT label FROM detections WHERE label IS NOT NULL "
        "AND TRIM(label)<>'' AND stream_name IN ('walk_cam') "
        "ORDER BY label ASC LIMIT 128;", NULL, NULL, NULL);
    sqlite3_progress_handler(db, 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_INTERRUPT, scan_rc);

    progress.calls = 0;
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);
    const char *stream_names[] = {"walk_cam", "walk_cam_without_rows"};
    char labels[MAX_UNIQUE_DETECTION_LABELS][MAX_LABEL_LENGTH];
    int count = get_unique_detection_labels_for_streams_on_connection(
        db, stream_names, 2, labels, MAX_UNIQUE_DETECTION_LABELS);
    sqlite3_progress_handler(db, 0, NULL, NULL);

    TEST_ASSERT_EQUAL_INT(4, count);
    TEST_ASSERT_EQUAL_STRING("animal", labels[0]);
    TEST_ASSERT_EQUAL_STRING("person", labels[1]);
    TEST_ASSERT_EQUAL_STRING("vehicle", labels[2]);
    TEST_ASSERT_EQUAL_INT(MAX_LABEL_LENGTH - 1, (int)strlen(labels[3]));
    TEST_ASSERT_EQUAL_STRING_LEN(long_label, labels[3], MAX_LABEL_LENGTH - 1);
    TEST_ASSERT_LESS_OR_EQUAL_INT(progress.abort_after, progress.calls);

    /* The public entry point (private read-only connection) agrees. */
    count = get_unique_detection_labels_for_streams(
        stream_names, 2, labels, MAX_UNIQUE_DETECTION_LABELS);
    TEST_ASSERT_EQUAL_INT(4, count);
    TEST_ASSERT_EQUAL_STRING("animal", labels[0]);
    TEST_ASSERT_EQUAL_STRING_LEN(long_label, labels[3], MAX_LABEL_LENGTH - 1);
}

void test_get_recording_detection_summaries_batches_linked_and_fallback_rows(void) {
    time_t now = time(NULL);
    recording_metadata_t recordings[2];
    recordings[0] = make_recording("batch_cam", "/tmp/batch-1.mp4",
                                   now - 120, now - 61);
    recordings[1] = make_recording("batch_cam", "/tmp/batch-2.mp4",
                                   now - 60, now);
    recordings[0].id = add_recording_metadata(&recordings[0]);
    recordings[1].id = add_recording_metadata(&recordings[1]);
    TEST_ASSERT_NOT_EQUAL(0, recordings[0].id);
    TEST_ASSERT_NOT_EQUAL(0, recordings[1].id);

    detection_result_t linked = make_result("person", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_cam", &linked, now - 90, recordings[0].id));

    detection_result_t wrong_stream = make_result("foreign-stream", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "other_cam", &wrong_stream, now - 90, recordings[0].id));

    detection_result_t unlinked = make_result("vehicle", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_cam", &unlinked, now - 30, 0));

    /*
     * Annotation detections can retain the preceding segment's ID across a
     * writer rotation/reconnect. The recording list must preserve the legacy
     * time-range behavior and show the object on the segment that contains its
     * timestamp, even though the foreign key points at another recording.
     */
    detection_result_t stale_link = make_result("bottle", 0.7f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_cam", &stale_link, now - 20, recordings[0].id));

    detection_result_t interval = make_result("motion", 1.0f);
    TEST_ASSERT_EQUAL_INT(0, store_external_motion_detections(
        "batch_cam", &interval, now - 100, recordings[0].id));
    TEST_ASSERT_EQUAL_INT(1, close_external_motion_detections(
        "11111111-1111-4111-8111-111111111111", "batch_cam", now - 20));

    recording_detection_summary_t summaries[2];
    TEST_ASSERT_EQUAL_INT(0, get_recording_detection_summaries(
        recordings, 2, summaries));

    TEST_ASSERT_TRUE(summaries[0].has_detection);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[0], "person"));
    TEST_ASSERT_EQUAL_INT(0, summary_count_for_label(&summaries[0], "foreign-stream"));
    TEST_ASSERT_EQUAL_INT(0, summary_count_for_label(&summaries[0], "bottle"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[0], "motion"));
    TEST_ASSERT_EQUAL_INT(0, summary_count_for_label(&summaries[0], "vehicle"));

    TEST_ASSERT_TRUE(summaries[1].has_detection);
    TEST_ASSERT_EQUAL_INT(0, summary_count_for_label(&summaries[1], "person"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[1], "vehicle"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[1], "bottle"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[1], "motion"));
}

void test_get_recording_detection_summaries_batches_over_100_recordings(void) {
    enum { RECORDING_COUNT = 120 };
    time_t now = time(NULL);
    recording_metadata_t *recordings =
        (recording_metadata_t *)calloc(RECORDING_COUNT, sizeof(*recordings));
    recording_detection_summary_t *summaries =
        (recording_detection_summary_t *)calloc(RECORDING_COUNT, sizeof(*summaries));

    TEST_ASSERT_NOT_NULL(recordings);
    TEST_ASSERT_NOT_NULL(summaries);

    for (int i = 0; i < RECORDING_COUNT; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/tmp/batch-many-%03d.mp4", i);
        recordings[i] = make_recording("batch_many_cam", path,
                                       now - ((RECORDING_COUNT - i) * 10),
                                       now - ((RECORDING_COUNT - i) * 10) + 9);
        recordings[i].id = add_recording_metadata(&recordings[i]);
        TEST_ASSERT_NOT_EQUAL(0, recordings[i].id);
    }

    detection_result_t d99 = make_result("edge99", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_many_cam", &d99, recordings[99].start_time + 1, recordings[99].id));

    detection_result_t d100 = make_result("edge100", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_many_cam", &d100, recordings[100].start_time + 1, recordings[100].id));

    detection_result_t d101 = make_result("edge101", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_many_cam", &d101, recordings[101].start_time + 1, recordings[101].id));

    detection_result_t d99_unlinked = make_result("edge99_unlinked", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_many_cam", &d99_unlinked, recordings[99].start_time + 2, 0));

    detection_result_t d100_unlinked = make_result("edge100_unlinked", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "batch_many_cam", &d100_unlinked, recordings[100].start_time + 2, 0));

    TEST_ASSERT_EQUAL_INT(0, get_recording_detection_summaries(
        recordings, RECORDING_COUNT, summaries));

    for (int i = 0; i < RECORDING_COUNT; i++) {
        if (i == 99 || i == 100 || i == 101) {
            continue;
        }
        TEST_ASSERT_FALSE(summaries[i].has_detection);
        TEST_ASSERT_EQUAL_INT(0, summaries[i].label_count);
    }

    TEST_ASSERT_TRUE(summaries[99].has_detection);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[99], "edge99"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[99], "edge99_unlinked"));

    TEST_ASSERT_TRUE(summaries[100].has_detection);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[100], "edge100"));
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[100], "edge100_unlinked"));

    TEST_ASSERT_TRUE(summaries[101].has_detection);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summaries[101], "edge101"));

    free(summaries);
    free(recordings);
}

/* update_detections_recording_id */
void test_update_detections_recording_id(void) {
    time_t now = time(NULL);
    time_t det_ts = now - 5;
    detection_result_t r = make_result("person", 0.95f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam6", &r, det_ts, 0));

    /* Create a real recording entry to satisfy the FK constraint */
    recording_metadata_t rec;
    memset(&rec, 0, sizeof(rec));
    safe_strcpy(rec.stream_name, "cam6",        sizeof(rec.stream_name),  0);
    safe_strcpy(rec.file_path,   "/tmp/t.mp4",  sizeof(rec.file_path),    0);
    safe_strcpy(rec.codec,       "h264",        sizeof(rec.codec),        0);
    safe_strcpy(rec.trigger_type,"detection",   sizeof(rec.trigger_type), 0);
    rec.start_time   = now - 10;
    rec.end_time     = now;
    rec.size_bytes   = 1000;
    rec.width        = 1920;
    rec.height       = 1080;
    rec.fps          = 30;
    rec.is_complete  = true;
    rec.retention_tier = RETENTION_TIER_STANDARD;

    uint64_t rec_id = add_recording_metadata(&rec);
    TEST_ASSERT_NOT_EQUAL(0, rec_id);

    int updated = update_detections_recording_id("cam6", rec_id, now - 10);
    TEST_ASSERT_EQUAL_INT(1, updated);

    g_fixture_stmt = NULL;
    int rc = sqlite3_prepare_v2(
        get_db_handle(),
        "SELECT recording_id FROM detections WHERE stream_name = ? AND timestamp = ? LIMIT 1;",
        -1, &g_fixture_stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    TEST_ASSERT_NOT_NULL(g_fixture_stmt);

    rc = sqlite3_bind_text(g_fixture_stmt, 1, "cam6", -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    rc = sqlite3_bind_int64(g_fixture_stmt, 2, (sqlite3_int64)det_ts);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);

    rc = sqlite3_step(g_fixture_stmt);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, rc);
    TEST_ASSERT_EQUAL_UINT64(rec_id, (uint64_t)sqlite3_column_int64(g_fixture_stmt, 0));

    rc = sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
}

void test_update_detections_recording_id_preserves_captured_camera(void) {
    time_t now = time(NULL);
    detection_result_t old_detection = make_result("person", 0.9f);
    detection_result_t legacy_detection = make_result("car", 0.8f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_uuid_reuse", &old_detection, now - 2, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("cam_uuid_reuse", &legacy_detection, now - 1, 0));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE detections SET camera_uuid = 'old-camera' "
        "WHERE stream_name = 'cam_uuid_reuse' AND label = 'person'; "
        "UPDATE detections SET camera_uuid = '' "
        "WHERE stream_name = 'cam_uuid_reuse' AND label = 'car';",
        NULL, NULL, NULL));

    recording_metadata_t rec = make_recording(
        "cam_uuid_reuse", "/tmp/cam-uuid-reuse.mp4", now - 5, now);
    safe_strcpy(rec.camera_uuid, "new-camera", sizeof(rec.camera_uuid), 0);
    uint64_t rec_id = add_recording_metadata(&rec);
    TEST_ASSERT_NOT_EQUAL(0, rec_id);
    TEST_ASSERT_EQUAL_INT(1, update_detections_recording_id(
        "cam_uuid_reuse", rec_id, now - 5));

    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT label, camera_uuid, recording_id FROM detections "
        "WHERE stream_name = 'cam_uuid_reuse' ORDER BY label;",
        -1, &g_fixture_stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("car", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_STRING("new-camera", sqlite3_column_text(g_fixture_stmt, 1));
    TEST_ASSERT_EQUAL_UINT64(rec_id, (uint64_t)sqlite3_column_int64(g_fixture_stmt, 2));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("person", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_STRING("old-camera", sqlite3_column_text(g_fixture_stmt, 1));
    TEST_ASSERT_EQUAL_INT(SQLITE_NULL, sqlite3_column_type(g_fixture_stmt, 2));
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_finalize(g_fixture_stmt));
    g_fixture_stmt = NULL;
}

/* Regression for #547: a detection can arrive after the continuous writer
 * closes one segment but before the next segment publishes its database ID.
 * Finalizing the segment must repair every unlinked detection whose timestamp
 * is actually contained by that recording, without capturing adjacent rows. */
void test_completed_recording_backfills_contained_detection_links(void) {
    time_t now = time(NULL);

    recording_metadata_t recording = make_recording(
        "cam_rotation", "/tmp/cam-rotation.mp4", now - 20, 0);
    recording.is_complete = false;
    recording.id = add_recording_metadata(&recording);
    TEST_ASSERT_NOT_EQUAL_UINT64(0, recording.id);

    recording_metadata_t other_recording = make_recording(
        "cam_rotation", "/tmp/cam-rotation-other.mp4", now - 100, now - 50);
    other_recording.is_complete = true;
    other_recording.id = add_recording_metadata(&other_recording);
    TEST_ASSERT_NOT_EQUAL_UINT64(0, other_recording.id);

    detection_result_t contained = make_result("person", 0.95f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &contained, now - 10, 0));

    detection_result_t boundary_start = make_result("boundary_start", 0.88f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &boundary_start, now - 20, 0));

    detection_result_t boundary_end = make_result("boundary_end", 0.89f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &boundary_end, now, 0));

    detection_result_t preserved_link = make_result("preserved_link", 0.91f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &preserved_link, now - 10, 0));

    TEST_ASSERT_EQUAL_INT(0, sqlite3_exec(get_db_handle(),
        "UPDATE detections SET recording_id = ("
        "SELECT id FROM recordings WHERE file_path = '/tmp/cam-rotation-other.mp4' LIMIT 1"
        ") WHERE label = 'preserved_link';",
        NULL, NULL, NULL));

    detection_result_t before_segment = make_result("before", 0.92f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &before_segment, now - 30, 0));

    detection_result_t after_segment = make_result("vehicle", 0.90f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation", &after_segment, now + 10, 0));

    detection_result_t other_stream = make_result("animal", 0.85f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_rotation_other", &other_stream, now - 10, 0));

    TEST_ASSERT_EQUAL_INT(0, update_recording_metadata(
        recording.id, now, 4096, true));

    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT label, COALESCE(recording_id, 0) FROM detections "
        "WHERE label IN ('person', 'vehicle', 'animal', 'before', "
        "'boundary_start', 'boundary_end', 'preserved_link') ORDER BY label;",
        -1, &g_fixture_stmt, NULL));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("animal", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("before", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("boundary_end", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(recording.id,
                             (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("boundary_start", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(recording.id,
                             (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("person", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(recording.id,
                             (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("preserved_link", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(other_recording.id,
                             (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
    TEST_ASSERT_EQUAL_STRING("vehicle", sqlite3_column_text(g_fixture_stmt, 0));
    TEST_ASSERT_EQUAL_UINT64(0, (uint64_t)sqlite3_column_int64(g_fixture_stmt, 1));

    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
}

/* max detections boundary */
void test_store_max_detections(void) {
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = MAX_DETECTIONS;
    for (int i = 0; i < MAX_DETECTIONS; i++) {
        snprintf(r.detections[i].label, MAX_LABEL_LENGTH, "obj%d", i);
        r.detections[i].confidence = 0.5f;
        r.detections[i].track_id = -1;
    }
    time_t ts = time(NULL);
    int rc = store_detections_in_db("cam7", &r, ts, 0);
    TEST_ASSERT_EQUAL_INT(0, rc);

    detection_result_t out;
    memset(&out, 0, sizeof(out));
    int count = get_detections_from_db_time_range("cam7", &out, 0, ts - 1, ts + 1);
    TEST_ASSERT_EQUAL_INT(MAX_DETECTIONS, count);
    TEST_ASSERT_EQUAL_INT(MAX_DETECTIONS, out.count);

    /* Overflow coverage: insert one more (newer) row in a separate valid call. */
    detection_result_t extra;
    memset(&extra, 0, sizeof(extra));
    extra.count = 1;
    snprintf(extra.detections[0].label, MAX_LABEL_LENGTH, "overflow_newest");
    extra.detections[0].confidence = 0.9f;
    extra.detections[0].track_id = -1;
    rc = store_detections_in_db("cam7", &extra, ts + 1, 0);
    TEST_ASSERT_EQUAL_INT(0, rc);

    memset(&out, 0, sizeof(out));
    count = get_detections_from_db_time_range("cam7", &out, 0, ts - 1, ts + 2);
    TEST_ASSERT_EQUAL_INT(MAX_DETECTIONS, count);
    TEST_ASSERT_EQUAL_INT(MAX_DETECTIONS, out.count);
    TEST_ASSERT_EQUAL_STRING("overflow_newest", out.detections[0].label);
}

void test_external_motion_interval_spans_later_recording_segment(void) {
    time_t now = time(NULL);
    detection_result_t r = make_result("person", 1.0f);
    TEST_ASSERT_EQUAL_INT(0, store_external_motion_detections(
        "cam_interval", &r, now - 120, 0));

    detection_interval_t active_intervals[4];
    int active_count = get_external_motion_detection_intervals(
        "cam_interval", now - 60, now, active_intervals, 4);
    TEST_ASSERT_EQUAL_INT(1, active_count);
    TEST_ASSERT_TRUE(active_intervals[0].end_time >= now);

    TEST_ASSERT_EQUAL_INT(1, close_external_motion_detections(
        "11111111-1111-4111-8111-111111111111", "cam_interval", now - 10));

    /* The detection began before this segment but remained active inside it. */
    TEST_ASSERT_EQUAL_INT(1, has_detections_in_time_range(
        "cam_interval", now - 60, now));

    detection_result_t out;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db_time_range(
        "cam_interval", &out, 0, now - 60, now));
    TEST_ASSERT_EQUAL_STRING("person", out.detections[0].label);

    detection_label_summary_t labels[4];
    TEST_ASSERT_EQUAL_INT(1, get_detection_labels_summary(
        "cam_interval", now - 60, now, labels, 4));
    TEST_ASSERT_EQUAL_STRING("person", labels[0].label);

    time_t starts[MAX_DETECTIONS] = {0};
    time_t ends[MAX_DETECTIONS] = {0};
    TEST_ASSERT_EQUAL_INT(1, get_detection_results_readonly(
        "cam_interval", &out, starts, ends, 0, now - 60, now));
    TEST_ASSERT_EQUAL_STRING("person", out.detections[0].label);
    TEST_ASSERT_EQUAL_INT64(now - 120, starts[0]);
    TEST_ASSERT_EQUAL_INT64(now - 10, ends[0]);

    detection_interval_t intervals[4];
    int count = get_external_motion_detection_intervals(
        "cam_interval", now - 60, now, intervals, 4);
    TEST_ASSERT_EQUAL_INT(1, count);
    TEST_ASSERT_EQUAL_INT64(now - 120, intervals[0].start_time);
    TEST_ASSERT_EQUAL_INT64(now - 10, intervals[0].end_time);
}

/* A stop follows immutable identity across renames and must not close a
 * replacement camera's interval just because it reused the display name. */
void test_close_external_motion_uses_captured_identity(void) {
    const char *uuid = "11111111-1111-4111-8111-111111111111";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "INSERT INTO detections "
        "(stream_name, camera_uuid, timestamp, confidence, label, source, event_end_time) VALUES "
        "('old_name', '11111111-1111-4111-8111-111111111111', 100, 1.0, 'renamed', 'external_motion', NULL),"
        "('reused', '11111111-1111-4111-8111-111111111111', 300, 1.0, 'clamped', 'external_motion', NULL),"
        "('reused', '22222222-2222-4222-8222-222222222222', 100, 1.0, 'replacement', 'external_motion', NULL),"
        "('reused', NULL, 100, 1.0, 'legacy_null', 'external_motion', NULL),"
        "('reused', '', 100, 1.0, 'legacy_empty', 'external_motion', NULL),"
        "('elsewhere', NULL, 100, 1.0, 'other_legacy', 'external_motion', NULL),"
        "('reused', '11111111-1111-4111-8111-111111111111', 100, 1.0, 'closed', 'external_motion', 150),"
        "('reused', '11111111-1111-4111-8111-111111111111', 100, 1.0, 'point', '', NULL);",
        NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(-1, close_external_motion_detections(NULL, "reused", 200));
    TEST_ASSERT_EQUAL_INT(-1, close_external_motion_detections("", "reused", 200));
    TEST_ASSERT_EQUAL_INT(-1, close_external_motion_detections(uuid, NULL, 200));
    TEST_ASSERT_EQUAL_INT(-1, close_external_motion_detections(uuid, "", 200));
    TEST_ASSERT_EQUAL_INT(4, close_external_motion_detections(uuid, "reused", 200));
    TEST_ASSERT_EQUAL_INT(0, close_external_motion_detections(uuid, "reused", 400));

    const char *labels[] = {"clamped", "closed", "legacy_empty", "legacy_null",
                            "other_legacy", "point", "renamed", "replacement"};
    const int ends[] = {300, 150, 200, 200, 0, 0, 200, 0};
    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(get_db_handle(),
        "SELECT label, event_end_time FROM detections ORDER BY label;", -1, &g_fixture_stmt, NULL));
    for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++) {
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(g_fixture_stmt));
        TEST_ASSERT_EQUAL_STRING(labels[i], sqlite3_column_text(g_fixture_stmt, 0));
        if (ends[i] == 0) {
            TEST_ASSERT_EQUAL_INT(SQLITE_NULL, sqlite3_column_type(g_fixture_stmt, 1));
        } else {
            TEST_ASSERT_EQUAL_INT64(ends[i], sqlite3_column_int64(g_fixture_stmt, 1));
        }
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
}

void test_store_detection_treats_quoted_stream_name_as_data(void) {
    const char *stream = "cam'; DELETE FROM detections; --";
    detection_result_t r = make_result("person", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db("existing", &r, 100, 0));
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(stream, &r, 100, 0));
    detection_result_t out;
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db(stream, &out, 0));
    TEST_ASSERT_EQUAL_INT(1, get_detections_from_db("existing", &out, 0));
}

/* Regression for #491: point-detection lookups must seek to the beginning of
 * the requested range instead of scanning the stream's entire history. */
void test_recent_detection_queries_do_not_scan_full_stream_history(void) {
    sqlite3 *db = get_db_handle();
    time_t now = time(NULL);

    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(db, "BEGIN TRANSACTION;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db,
        "INSERT INTO detections "
        "(stream_name, timestamp, label, confidence, source, event_end_time) "
        "VALUES ('cam_large', ?, 'old', 0.5, '', ?);",
        -1, &g_fixture_stmt, NULL));

    for (int i = 0; i < 20000; i++) {
        sqlite3_int64 timestamp = (sqlite3_int64)(now - 100000 - i);
        sqlite3_bind_int64(g_fixture_stmt, 1, timestamp);
        sqlite3_bind_int64(g_fixture_stmt, 2, timestamp);
        TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
        sqlite3_reset(g_fixture_stmt);
        sqlite3_clear_bindings(g_fixture_stmt);
    }
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db,
        "INSERT INTO detections "
        "(stream_name, timestamp, label, confidence, source, event_end_time) "
        "VALUES ('cam_large_null', ?, 'old', 0.5, '', NULL);",
        -1, &g_fixture_stmt, NULL));

    for (int i = 0; i < 20000; i++) {
        sqlite3_int64 timestamp = (sqlite3_int64)(now - 100000 - i);
        sqlite3_bind_int64(g_fixture_stmt, 1, timestamp);
        TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(g_fixture_stmt));
        sqlite3_reset(g_fixture_stmt);
        sqlite3_clear_bindings(g_fixture_stmt);
    }
    sqlite3_finalize(g_fixture_stmt);
    g_fixture_stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL));

    detection_result_t recent = make_result("person", 0.9f);
    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_large", &recent, now - 5, 0));

    query_progress_t progress = {.calls = 0, .abort_after = 200};
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);

    detection_label_summary_t labels[4];
    int label_count = get_detection_labels_summary(
        "cam_large", now - 30, now, labels, 4);

    sqlite3_progress_handler(db, 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(1, label_count);
    TEST_ASSERT_EQUAL_STRING("person", labels[0].label);
    TEST_ASSERT_LESS_OR_EQUAL_INT(progress.abort_after, progress.calls);

    progress.calls = 0;
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);

    detection_result_t out;
    int detection_count = get_detections_from_db(
        "cam_large", &out, 30);

    sqlite3_progress_handler(db, 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(1, detection_count);
    TEST_ASSERT_EQUAL_STRING("person", out.detections[0].label);
    TEST_ASSERT_LESS_OR_EQUAL_INT(progress.abort_after, progress.calls);

    TEST_ASSERT_EQUAL_INT(0, store_detections_in_db(
        "cam_large_null", &recent, now - 5, 0));
    progress.calls = 0;
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);
    detection_count = get_detections_from_db("cam_large_null", &out, 30);
    sqlite3_progress_handler(db, 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(1, detection_count);
    TEST_ASSERT_EQUAL_STRING("person", out.detections[0].label);
    TEST_ASSERT_LESS_OR_EQUAL_INT(progress.abort_after, progress.calls);

    recording_metadata_t recording = make_recording(
        "cam_large", "/tmp/cam-large-recent.mp4", now - 30, now);
    recording.id = add_recording_metadata(&recording);
    TEST_ASSERT_NOT_EQUAL(0, recording.id);

    progress.calls = 0;
    sqlite3_progress_handler(db, 100, abort_runaway_query, &progress);

    /* The public entry point runs on a private read-only connection where
     * this progress handler cannot see it, so instrument the query through
     * the connection-taking variant on the shared handle... */
    recording_detection_summary_t summary;
    int summary_result = get_recording_detection_summaries_on_connection(
        db, &recording, 1, &summary);

    sqlite3_progress_handler(db, 0, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(0, summary_result);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&summary, "person"));
    TEST_ASSERT_LESS_OR_EQUAL_INT(progress.abort_after, progress.calls);

    /* ...and check the snapshot-backed public call agrees with it. */
    recording_detection_summary_t snapshot_summary;
    TEST_ASSERT_EQUAL_INT(0, get_recording_detection_summaries(
        &recording, 1, &snapshot_summary));
    TEST_ASSERT_TRUE(snapshot_summary.has_detection);
    TEST_ASSERT_EQUAL_INT(1, summary_count_for_label(&snapshot_summary, "person"));
}

int main(void) {
    if (init_unique_test_db_path() != 0) {
        perror("Failed to reserve unique detection test database");
        return 1;
    }
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        cleanup_test_db_path();
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_store_and_get_detections);
    RUN_TEST(test_store_preserves_explicit_camera_uuid);
    RUN_TEST(test_store_rejects_invalid_detection_counts);
    RUN_TEST(test_get_detections_time_range);
    RUN_TEST(test_get_detections_time_range_with_max_age);
    RUN_TEST(test_time_range_preserves_track_and_zone);
    RUN_TEST(test_readonly_detections_preserve_track_and_zone);
    RUN_TEST(test_camera_readonly_detections_preserve_track_and_zone);
    RUN_TEST(test_camera_labels_keep_smallest_across_cameras);
    RUN_TEST(test_get_detections_time_range_reports_step_error);
    RUN_TEST(test_null_detection_end_respects_source_in_unbounded_queries);
    RUN_TEST(test_has_detections_in_time_range_found);
    RUN_TEST(test_has_detections_in_time_range_not_found);
    RUN_TEST(test_delete_old_detections);
    RUN_TEST(test_global_prune_batches_and_preserves_open_motion);
    RUN_TEST(test_stream_prune_keeps_open_motion_and_respects_batch_limit);
    RUN_TEST(test_get_detection_labels_summary);
    RUN_TEST(test_get_unique_detection_labels_for_streams);
    RUN_TEST(test_unique_detection_label_walk_seeks_instead_of_scanning);
    RUN_TEST(test_get_recording_detection_summaries_batches_linked_and_fallback_rows);
    RUN_TEST(test_get_recording_detection_summaries_batches_over_100_recordings);
    RUN_TEST(test_update_detections_recording_id);
    RUN_TEST(test_update_detections_recording_id_preserves_captured_camera);
    RUN_TEST(test_completed_recording_backfills_contained_detection_links);
    RUN_TEST(test_store_max_detections);
    RUN_TEST(test_external_motion_interval_spans_later_recording_segment);
    RUN_TEST(test_close_external_motion_uses_captured_identity);
    RUN_TEST(test_store_detection_treats_quoted_stream_name_as_data);
    RUN_TEST(test_recent_detection_queries_do_not_scan_full_stream_history);
    int result = UNITY_END();
    shutdown_database();
    cleanup_test_db_path();
    return result;
}
