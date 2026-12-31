/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file test_streams_import_apply.c
 * @brief Layer 2 tests — idempotent CSV camera import apply path (T-G7B).
 *
 * Covers: insert of missing streams, end-to-end idempotent re-import,
 * update of only the fields present in the row, streams absent from the
 * file never being touched or deleted, per-row failure isolation, and the
 * stream.import audit event emitted by the HTTP handler.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>

#include <cjson/cJSON.h>

#include "unity.h"
#include "web/api_handlers_streams_import.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "web/audit_log.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "database/db_auth.h"
#include "utils/strings.h"
#include "core/config.h"
#include "core/authorization.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_streams_import_apply_test.db"

/* ---- wrapped dependencies (handler-level tests) -------------------- */

int __wrap_httpd_authorize_global_action(const http_request_t *req,
                                         http_response_t *res,
                                         authorization_action_t action) {
    (void)req; (void)res; (void)action;
    return 1;
}

int __wrap_httpd_get_authenticated_user(const http_request_t *req, user_t *user) {
    (void)req;
    memset(user, 0, sizeof(*user));
    /* id 0 => audit stores NULL for principal_user_id (FK-safe in tests) */
    safe_strcpy(user->username, "tester", sizeof(user->username), 0);
    safe_strcpy(user->authentication_method, "session",
                sizeof(user->authentication_method), 0);
    return 1;
}

/* ---- helpers ------------------------------------------------------- */

static void clear_streams(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

static void clear_audit_events(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM audit_events;", NULL, NULL, NULL);
}

static stream_config_t make_stream(const char *name, bool enabled) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, "rtsp://cam/main", sizeof(s.url), 0);
    safe_strcpy(s.codec, "h264", sizeof(s.codec), 0);
    s.enabled  = enabled;
    s.width    = 1920;
    s.height   = 1080;
    s.fps      = 25;
    s.priority = 5;
    s.segment_duration = 60;
    s.streaming_enabled = true;
    s.detection_threshold = 0.5f;
    s.detection_interval  = 10;
    s.pre_detection_buffer  = 5;
    s.post_detection_buffer = 10;
    safe_strcpy(s.detection_object_filter, "none", sizeof(s.detection_object_filter), 0);
    s.tier_critical_multiplier  = 3.0;
    s.tier_important_multiplier = 2.0;
    s.tier_ephemeral_multiplier = 0.25;
    s.storage_priority = 5;
    return s;
}

static const streams_import_apply_row_t *find_apply_row(
    const streams_import_apply_report_t *report, int row_number) {
    for (size_t i = 0; i < report->count; i++) {
        if (report->rows[i].row == row_number) return &report->rows[i];
    }
    return NULL;
}

static int apply_csv(const char *csv, streams_import_apply_report_t *report,
                     char *err, size_t err_len) {
    memset(report, 0, sizeof(*report));
    memset(err, 0, err_len);
    int rc = streams_import_apply_buffer(csv, strlen(csv), report, err, err_len);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, err);
    return rc;
}

static http_request_t make_request(const char *method, const char *path,
                                   const char *query, const char *body) {
    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    safe_strcpy(req.method_str, method, sizeof(req.method_str), 0);
    safe_strcpy(req.path, path, sizeof(req.path), 0);
    safe_strcpy(req.uri, path, sizeof(req.uri), 0);
    if (query) safe_strcpy(req.query_string, query, sizeof(req.query_string), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    req.body = (void *)body;
    req.body_len = body ? strlen(body) : 0;
    return req;
}

/* ---- Unity boilerplate --------------------------------------------- */
void setUp(void) {
    clear_streams();
    clear_audit_events();
}
void tearDown(void) {}

/* ====================================================================
 * Apply: insert path
 * ==================================================================== */

void test_apply_inserts_new_streams(void) {
    const char *csv =
        "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n"
        "cam_apply1,rtsp://one/stream,,,alice,s3cret,1\n"
        "cam_apply2,https://two/stream,rtsp://two/low,,bob,pw2,0\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(2, (int)report.count);
    TEST_ASSERT_EQUAL_INT(2, (int)report.inserted_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.updated_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.skipped_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.failed_count);
    TEST_ASSERT_EQUAL_STRING("inserted", find_apply_row(&report, 1)->status);
    TEST_ASSERT_EQUAL_STRING("inserted", find_apply_row(&report, 2)->status);
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_apply1", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://one/stream", got.url);
    TEST_ASSERT_TRUE(got.enabled);
    TEST_ASSERT_EQUAL_STRING("alice", got.onvif_username);
    /* Stored as-is: G2C will migrate onvif_password at rest later. */
    TEST_ASSERT_EQUAL_STRING("s3cret", got.onvif_password);
    TEST_ASSERT_EQUAL_INT(-1, got.retention_days);
    TEST_ASSERT_EQUAL_INT(-1, got.detection_retention_days);

    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_apply2", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://two/low", got.sub_stream_url);
    TEST_ASSERT_FALSE(got.enabled);
}

void test_apply_reimport_is_noop(void) {
    const char *csv =
        "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n"
        "cam_re,rtsp://re/main,rtsp://re/low,rtsp://re/det,alice,s3cret,1\n";
    streams_import_apply_report_t first;
    char err[256];
    apply_csv(csv, &first, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, (int)first.inserted_count);
    streams_import_apply_report_free(&first);

    stream_config_t before;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_re", &before));

    streams_import_apply_report_t second;
    apply_csv(csv, &second, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(0, (int)second.inserted_count);
    TEST_ASSERT_EQUAL_INT(0, (int)second.updated_count);
    TEST_ASSERT_EQUAL_INT(1, (int)second.skipped_count);
    TEST_ASSERT_EQUAL_INT(0, (int)second.failed_count);
    TEST_ASSERT_EQUAL_STRING("skipped", find_apply_row(&second, 1)->status);
    streams_import_apply_report_free(&second);

    stream_config_t after;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_re", &after));
    TEST_ASSERT_EQUAL_STRING(before.url, after.url);
    TEST_ASSERT_EQUAL_STRING(before.sub_stream_url, after.sub_stream_url);
    TEST_ASSERT_EQUAL_STRING(before.detection_url, after.detection_url);
    TEST_ASSERT_EQUAL_STRING(before.onvif_username, after.onvif_username);
    TEST_ASSERT_EQUAL_STRING(before.onvif_password, after.onvif_password);
    TEST_ASSERT_TRUE(after.enabled == before.enabled);
}

/* ====================================================================
 * Apply: update path
 * ==================================================================== */

void test_apply_updates_only_specified_fields(void) {
    stream_config_t s = make_stream("cam_upd", false);
    safe_strcpy(s.sub_stream_url, "rtsp://cam_upd/low", sizeof(s.sub_stream_url), 0);
    safe_strcpy(s.detection_url, "rtsp://cam_upd/det", sizeof(s.detection_url), 0);
    safe_strcpy(s.onvif_username, "alice", sizeof(s.onvif_username), 0);
    safe_strcpy(s.onvif_password, "keeppw", sizeof(s.onvif_password), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    /* CSV changes url and enabled; leaves everything else unspecified. */
    const char *csv =
        "name,url,enabled\n"
        "cam_upd,rtsp://cam_upd/new,true\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(1, (int)report.updated_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.failed_count);
    TEST_ASSERT_EQUAL_STRING("updated", find_apply_row(&report, 1)->status);
    TEST_ASSERT_NOT_NULL(strstr(find_apply_row(&report, 1)->message, "url"));
    TEST_ASSERT_NOT_NULL(strstr(find_apply_row(&report, 1)->message, "enabled"));
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_upd", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_upd/new", got.url);
    TEST_ASSERT_TRUE(got.enabled);
    /* Unspecified fields untouched. */
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_upd/low", got.sub_stream_url);
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_upd/det", got.detection_url);
    TEST_ASSERT_EQUAL_STRING("alice", got.onvif_username);
    TEST_ASSERT_EQUAL_STRING("keeppw", got.onvif_password);
}

void test_apply_empty_optional_cells_leave_stored_values(void) {
    stream_config_t s = make_stream("cam_keep", true);
    safe_strcpy(s.sub_stream_url, "rtsp://cam_keep/low", sizeof(s.sub_stream_url), 0);
    safe_strcpy(s.detection_url, "rtsp://cam_keep/det", sizeof(s.detection_url), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    /* Identical url, but empty optional cells: nothing may change. */
    const char *csv =
        "name,url,sub_stream_url,detection_url,enabled\n"
        "cam_keep,rtsp://cam/main,,,\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(1, (int)report.skipped_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.updated_count);
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_keep", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_keep/low", got.sub_stream_url);
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_keep/det", got.detection_url);
}

void test_apply_redacted_url_preserves_credentials_on_update(void) {
    stream_config_t s = make_stream("cam_cred", true);
    safe_strcpy(s.url, "rtsp://user:pass@cam/main?token=value", sizeof(s.url), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));
    streams_import_apply_report_t report;
    char err[256];
    apply_csv("name,url,enabled\ncam_cred,rtsp://cam/main,0\n", &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, report.updated_count);
    streams_import_apply_report_free(&report);
    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_cred", &got));
    TEST_ASSERT_EQUAL_STRING(s.url, got.url);
    TEST_ASSERT_FALSE(got.enabled);
}

void test_apply_enabled_empty_cell_preserves_disabled(void) {
    stream_config_t s = make_stream("cam_dis", false);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *csv =
        "name,url,enabled\n"
        "cam_dis,rtsp://cam/main,\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(1, (int)report.skipped_count);
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_dis", &got));
    TEST_ASSERT_FALSE(got.enabled);
}

void test_apply_can_disable_and_reenable(void) {
    stream_config_t s = make_stream("cam_toggle", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *off = "name,url,enabled\ncam_toggle,rtsp://cam/main,0\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(off, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, (int)report.updated_count);
    streams_import_apply_report_free(&report);
    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_toggle", &got));
    TEST_ASSERT_FALSE(got.enabled);

    const char *on = "name,url,enabled\ncam_toggle,rtsp://cam/main,1\n";
    apply_csv(on, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, (int)report.updated_count);
    streams_import_apply_report_free(&report);
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_toggle", &got));
    TEST_ASSERT_TRUE(got.enabled);
}

/* ====================================================================
 * Apply: never deletes
 * ==================================================================== */

void test_apply_never_deletes_absent_streams(void) {
    stream_config_t a = make_stream("cam_keep_a", true);
    stream_config_t b = make_stream("cam_keep_b", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&a));
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&b));

    /* CSV mentions only cam_keep_a, identical to what is stored. */
    const char *csv =
        "name,url,enabled\n"
        "cam_keep_a,rtsp://cam/main,1\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, (int)report.skipped_count);
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_keep_a", &got));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_keep_b", &got));

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM streams", -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT(2, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
}

/* ====================================================================
 * Apply: per-row failure isolation
 * ==================================================================== */

void test_apply_bad_row_does_not_abort_batch(void) {
    const char *csv =
        "name,url,enabled\n"
        "cam_ok_1,rtsp://ok1/stream,1\n"
        "cam_bad,ftp://not-allowed/stream,1\n"
        "cam_ok_2,rtsp://ok2/stream,0\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(3, (int)report.count);
    TEST_ASSERT_EQUAL_INT(2, (int)report.inserted_count);
    TEST_ASSERT_EQUAL_INT(1, (int)report.failed_count);
    TEST_ASSERT_EQUAL_STRING("inserted", find_apply_row(&report, 1)->status);
    TEST_ASSERT_EQUAL_STRING("failed", find_apply_row(&report, 2)->status);
    TEST_ASSERT_NOT_NULL(strstr(find_apply_row(&report, 2)->message, "url"));
    TEST_ASSERT_EQUAL_STRING("inserted", find_apply_row(&report, 3)->status);
    streams_import_apply_report_free(&report);

    /* The two good rows landed; the bad row did not. */
    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_ok_1", &got));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_ok_2", &got));
    TEST_ASSERT_EQUAL_INT(-1, get_stream_config_by_name("cam_bad", &got));
}

void test_apply_row_failure_in_middle_preserves_earlier_writes(void) {
    stream_config_t seed = make_stream("cam_seed", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&seed));

    /* Valid update, then an invalid row, then another valid insert. */
    const char *csv =
        "name,url,enabled\n"
        "cam_seed,rtsp://cam_seed/v2,0\n"
        "cam_broken,not-a-url,1\n"
        "cam_new,rtsp://new/stream,1\n";
    streams_import_apply_report_t report;
    char err[256];
    apply_csv(csv, &report, err, sizeof(err));

    TEST_ASSERT_EQUAL_INT(3, (int)report.count);
    TEST_ASSERT_EQUAL_INT(1, (int)report.updated_count);
    TEST_ASSERT_EQUAL_INT(1, (int)report.inserted_count);
    TEST_ASSERT_EQUAL_INT(1, (int)report.failed_count);
    streams_import_apply_report_free(&report);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_seed", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://cam_seed/v2", got.url);
    TEST_ASSERT_FALSE(got.enabled);
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_new", &got));
    TEST_ASSERT_EQUAL_INT(-1, get_stream_config_by_name("cam_broken", &got));
}

/* ====================================================================
 * Apply: handler-level behavior + audit
 * ==================================================================== */

static http_response_t *call_import_handler(const char *query, const char *body) {
    http_request_t req = make_request("POST", "/api/streams/import", query, body);
    http_response_t *res = calloc(1, sizeof(*res));
    http_response_init(res);
    handle_post_streams_import(&req, res);
    return res;
}

static cJSON *parse_response_json(http_response_t *res) {
    if (!res->body) return NULL;
    return cJSON_ParseWithLength((const char *)res->body, res->body_length);
}

void test_apply_handler_returns_summary_and_audits(void) {
    const char *csv =
        "name,url,enabled\n"
        "cam_audit1,rtsp://a/one,1\n"
        "cam_audit2,rtsp://a/two,0\n";
    http_response_t *res = call_import_handler("", csv);
    TEST_ASSERT_EQUAL_INT(200, res->status_code);

    cJSON *json = parse_response_json(res);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_FALSE(cJSON_IsTrue(cJSON_GetObjectItem(json, "dry_run")));
    cJSON *summary = cJSON_GetObjectItem(json, "summary");
    TEST_ASSERT_NOT_NULL(summary);
    TEST_ASSERT_EQUAL_INT(2, (int)cJSON_GetObjectItem(summary, "rows")->valuedouble);
    TEST_ASSERT_EQUAL_INT(2, (int)cJSON_GetObjectItem(summary, "inserted")->valuedouble);
    TEST_ASSERT_EQUAL_INT(0, (int)cJSON_GetObjectItem(summary, "failed")->valuedouble);
    cJSON *rows = cJSON_GetObjectItem(json, "rows");
    TEST_ASSERT_NOT_NULL(rows);
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetArraySize(rows));
    cJSON_Delete(json);

    /* Audit row written with the documented shape; no secrets in details. */
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT action, outcome, details_json FROM audit_events "
        "WHERE action = 'camera.configure' AND details_json LIKE '%\"operation\":\"stream.import\"%' "
        "ORDER BY id DESC LIMIT 1";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *outcome = (const char *)sqlite3_column_text(stmt, 1);
    const char *details = (const char *)sqlite3_column_text(stmt, 2);
    TEST_ASSERT_NOT_NULL(details);
    TEST_ASSERT_EQUAL_STRING("success", outcome);
    TEST_ASSERT_NOT_NULL(strstr(details, "\"rows\":2"));
    TEST_ASSERT_NOT_NULL(strstr(details, "\"inserted\":2"));
    TEST_ASSERT_NOT_NULL(strstr(details, "\"updated\":0"));
    TEST_ASSERT_NOT_NULL(strstr(details, "\"skipped\":0"));
    TEST_ASSERT_NOT_NULL(strstr(details, "\"failed\":0"));
    TEST_ASSERT_NULL(strstr(details, "cam_audit"));
    sqlite3_finalize(stmt);

    free(res->body);
    free(res);
}

void test_apply_handler_audit_failure_outcome_when_a_row_fails(void) {
    const char *csv =
        "name,url\n"
        "cam_ok_audit,rtsp://ok/audit\n"
        "cam_bad_audit,https://bad url with spaces\n"; /* space in URL -> invalid */
    http_response_t *res = call_import_handler("", csv);
    TEST_ASSERT_EQUAL_INT(200, res->status_code);

    cJSON *json = parse_response_json(res);
    TEST_ASSERT_NOT_NULL(json);
    TEST_ASSERT_EQUAL_INT(1, (int)cJSON_GetObjectItem(cJSON_GetObjectItem(json, "summary"), "failed")->valuedouble);
    cJSON_Delete(json);

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT outcome, details_json FROM audit_events "
        "WHERE action = 'camera.configure' AND details_json LIKE '%\"operation\":\"stream.import\"%' "
        "ORDER BY id DESC LIMIT 1";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *outcome = (const char *)sqlite3_column_text(stmt, 0);
    const char *details = (const char *)sqlite3_column_text(stmt, 1);
    TEST_ASSERT_EQUAL_STRING("failure", outcome);
    TEST_ASSERT_NOT_NULL(strstr(details, "\"failed\":1"));
    TEST_ASSERT_NOT_NULL(strstr(details, "\"inserted\":1"));
    sqlite3_finalize(stmt);

    free(res->body);
    free(res);
}

void test_dry_run_does_not_audit(void) {
    const char *csv =
        "name,url\n"
        "cam_dryrun,rtsp://dry/run\n";
    http_response_t *res = call_import_handler("dry_run=true", csv);
    TEST_ASSERT_EQUAL_INT(200, res->status_code);
    free(res->body);
    free(res);

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT COUNT(*) FROM audit_events "
        "WHERE details_json LIKE '%\"operation\":\"stream.import\"%'";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
}

/* ---- main ---- */

int main(void) {
    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database() failed\n");
        return 1;
    }
    UNITY_BEGIN();

    RUN_TEST(test_apply_inserts_new_streams);
    RUN_TEST(test_apply_reimport_is_noop);
    RUN_TEST(test_apply_updates_only_specified_fields);
    RUN_TEST(test_apply_empty_optional_cells_leave_stored_values);
    RUN_TEST(test_apply_redacted_url_preserves_credentials_on_update);
    RUN_TEST(test_apply_enabled_empty_cell_preserves_disabled);
    RUN_TEST(test_apply_can_disable_and_reenable);
    RUN_TEST(test_apply_never_deletes_absent_streams);
    RUN_TEST(test_apply_bad_row_does_not_abort_batch);
    RUN_TEST(test_apply_row_failure_in_middle_preserves_earlier_writes);
    RUN_TEST(test_apply_handler_returns_summary_and_audits);
    RUN_TEST(test_apply_handler_audit_failure_outcome_when_a_row_fails);
    RUN_TEST(test_dry_run_does_not_audit);

    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
