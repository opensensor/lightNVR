/*
 * @file test_authz_expiry_e2e.c
 * @brief End-to-end expiry coverage for grant/group/schedule authorization.
 *
 * Verifies, against a real SQLite database, that grant expiry
 * (not_before / not_after) and schedule windows are honored by the same
 * evaluator the HTTP handlers call: authorization_evaluate /
 * authorization_effective_action_mask for the API-style action check, and
 * authorization_earliest_grant_expiry + httpd_media_auth_cache_ttl for the
 * media cache path.
 *
 * Boundary semantics (from grant_effective_at in src/core/authorization.c):
 *   now < not_before  -> denied   (not_before is inclusive)
 *   now >= not_after  -> denied   (not_after is exclusive)
 *   schedule windows   -> start inclusive, end exclusive; overnight windows
 *                         (start >= end) cover the day the window starts and
 *                         the early morning of the following day.
 * The deterministic boundary tests drive the evaluator through
 * authorization_context_create_on_connection(..., observed_at) so the
 * comparison instant is exact instead of depending on the wall clock.
 */

#define _POSIX_C_SOURCE 200809L

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "unity.h"
#include "core/authorization.h"
#include "utils/strings.h"
#include "core/config.h"
#include "database/db_auth.h"
#include "database/db_authorization.h"
#include "database/db_core.h"
#include "web/httpd_utils.h"

#define EXPORT_ROLE_NAME "E2E Export Reviewer"

/* Fixed anchors: 2026-01-02 is a Friday (UTC). */
#define FRI_2026_01_02_1300 1767358800  /* 2026-01-02T13:00:00Z */
#define FRI_2026_01_02_1500 1767366000  /* 2026-01-02T15:00:00Z */
#define FRI_2026_01_02_1459 1767365940  /* 2026-01-02T14:59:00Z */
#define FRI_2026_01_02_1259 1767358740  /* 2026-01-02T12:59:00Z */
#define FRI_2026_01_02_2159 1767391140  /* 2026-01-02T21:59:00Z */
#define FRI_2026_01_02_2200 1767391200  /* 2026-01-02T22:00:00Z */
#define FRI_2026_01_02_2330 1767396600  /* 2026-01-02T23:30:00Z */
#define SAT_2026_01_03_0000 1767398400  /* 2026-01-03T00:00:00Z */
#define SAT_2026_01_03_0130 1767403800  /* 2026-01-03T01:30:00Z */
#define SAT_2026_01_03_0159 1767405540  /* 2026-01-03T01:59:00Z */
#define SAT_2026_01_03_0200 1767405600  /* 2026-01-03T02:00:00Z */
#define SAT_2026_01_03_0300 1767409200  /* 2026-01-03T03:00:00Z */
#define SUN_2026_01_04_0130 1767490200  /* 2026-01-04T01:30:00Z */
#define FRI_2026_01_02_1200 1767355200  /* 2026-01-02T12:00:00Z */

static char test_directory[] = "/tmp/lightnvr-authz-expiry-e2e-XXXXXX";
static char test_db_path[sizeof(test_directory) + sizeof("/expiry_e2e.db")];
static int saved_max_streams;
static char export_role_uuid[CAMERA_UUID_STRING_SIZE];

static void iso_utc(int64_t t, char out[21]) {
    time_t tt = (time_t)t;
    struct tm tm_value;
    gmtime_r(&tt, &tm_value);
    strftime(out, 21, "%Y-%m-%dT%H:%M:%SZ", &tm_value);
}

static int exec_sql(const char *sql) {
    sqlite3 *db = get_db_handle();
    return sqlite3_exec(db, sql, NULL, NULL, NULL);
}

static void ensure_export_role(void) {
    if (export_role_uuid[0]) return;
    int64_t version = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    authorization_role_t role;
    memset(&role, 0, sizeof(role));
    safe_strcpy(role.name, EXPORT_ROLE_NAME, sizeof(role.name), 0);
    safe_strcpy(role.description,
                "Export-only role for end-to-end expiry tests",
                sizeof(role.description), 0);
    role.action_mask = authorization_action_bit(AUTHZ_RECORDINGS_EXPORT);
    role.is_builtin = false;
    int64_t next_version = 0;
    TEST_ASSERT_EQUAL_INT(DB_AUTHORIZATION_OK,
                          db_authorization_role_create(&role, version,
                                                       &next_version));
    memcpy(export_role_uuid, role.uuid, sizeof(export_role_uuid));
}

static void insert_grant_full(const char *id, int64_t user_id,
                              const char *role_uuid,
                              const char *not_before,
                              const char *not_after,
                              const char *schedule_json) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "INSERT INTO authz_grants "
        "(uuid, user_id, role_uuid, scope_type, selector_json, "
        " not_before, not_after, schedule_json) "
        "VALUES (?, ?, ?, 'all', NULL, ?, ?, ?);";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, user_id);
    sqlite3_bind_text(stmt, 3, role_uuid, -1, SQLITE_TRANSIENT);
    if (not_before) sqlite3_bind_text(stmt, 4, not_before, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 4);
    if (not_after) sqlite3_bind_text(stmt, 5, not_after, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 5);
    if (schedule_json) sqlite3_bind_text(stmt, 6, schedule_json, -1,
                                         SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 6);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
}

static void insert_group(const char *uuid, const char *name) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(db,
            "INSERT INTO authz_groups (uuid, name) VALUES (?, ?);",
            -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, uuid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
}

static void add_group_member(const char *group_uuid, int64_t user_id) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(db,
            "INSERT INTO authz_group_members (group_uuid, user_id) "
            "VALUES (?, ?);", -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, user_id);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
}

static void insert_group_grant(const char *group_uuid, const char *role_uuid,
                               const char *not_before,
                               const char *not_after,
                               const char *schedule_json) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(db,
            "INSERT INTO authz_group_grants "
            "(group_uuid, role_uuid, scope_type, selector_json, "
            " not_before, not_after, schedule_json) "
            "VALUES (?, ?, 'all', '{}', ?, ?, ?);", -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, group_uuid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, role_uuid, -1, SQLITE_TRANSIENT);
    if (not_before) sqlite3_bind_text(stmt, 3, not_before, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 3);
    if (not_after) sqlite3_bind_text(stmt, 4, not_after, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 4);
    if (schedule_json) sqlite3_bind_text(stmt, 5, schedule_json, -1,
                                         SQLITE_TRANSIENT);
    else sqlite3_bind_null(stmt, 5);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
}

static int64_t make_policy_user(const char *username) {
    int64_t user_id = 0;
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_create_user(username, "password123", NULL,
                               USER_ROLE_USER, true, &user_id));
    TEST_ASSERT_EQUAL_INT(0,
                          db_authorization_set_user_mode(user_id, "policy"));
    return user_id;
}

static authorization_decision_t evaluate(int64_t user_id,
                                         authorization_action_t action) {
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    authorization_evaluation_t evaluation;
    memset(&evaluation, 0, sizeof(evaluation));
    TEST_ASSERT_EQUAL_INT(
        0, authorization_evaluate(&user, action, NULL, &evaluation));
    return evaluation.decision;
}

/* Deterministic evaluation at an exact observed instant. */
static authorization_decision_t evaluate_at(int64_t user_id,
                                            authorization_action_t action,
                                            int64_t observed_at) {
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    sqlite3 *db = get_db_handle();
    authorization_context_t *context =
        authorization_context_create_on_connection(db, observed_at);
    TEST_ASSERT_NOT_NULL(context);
    authorization_evaluation_t evaluation;
    memset(&evaluation, 0, sizeof(evaluation));
    int rc = authorization_evaluate_in_context(context, &user, action, NULL,
                                               &evaluation);
    authorization_context_free(context);
    TEST_ASSERT_EQUAL_INT(0, rc);
    return evaluation.decision;
}

static bool mask_allows(int64_t user_id, authorization_action_t action) {
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    uint64_t mask = 0;
    TEST_ASSERT_EQUAL_INT(0, authorization_effective_action_mask(&user, &mask));
    return (mask & authorization_action_bit(action)) != 0;
}

void setUp(void) {
    saved_max_streams = g_config.max_streams;
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    exec_sql("DELETE FROM authz_group_grants;");
    exec_sql("DELETE FROM authz_group_members;");
    exec_sql("DELETE FROM authz_groups;");
    exec_sql("DELETE FROM authz_grants;");
    exec_sql("DELETE FROM users WHERE username != 'admin';");
    ensure_export_role();
}

void tearDown(void) {
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    g_config.max_streams = saved_max_streams;
}

void test_expired_grant_denies_api_action_check(void) {
    char past[21];
    iso_utc((int64_t)time(NULL) - 3600, past);

    int64_t user_id = make_policy_user("e2e_expired_grant");
    insert_grant_full("e2e-expired-1", user_id, export_role_uuid,
                      NULL, past, NULL);

    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(user_id, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_FALSE(mask_allows(user_id, AUTHZ_RECORDINGS_EXPORT));
}

void test_future_not_after_allows_api_action_check(void) {
    char future[21];
    iso_utc((int64_t)time(NULL) + 3600, future);

    int64_t user_id = make_policy_user("e2e_future_grant");
    insert_grant_full("e2e-future-1", user_id, export_role_uuid,
                      NULL, future, NULL);

    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(user_id, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_TRUE(mask_allows(user_id, AUTHZ_RECORDINGS_EXPORT));
}

void test_future_not_before_denies_until_window_opens(void) {
    int64_t opens_at = FRI_2026_01_02_1300;
    char opens_iso[21];
    iso_utc(opens_at, opens_iso);

    int64_t user_id = make_policy_user("e2e_not_before_user");
    insert_grant_full("e2e-not-before-1", user_id, export_role_uuid,
                      opens_iso, NULL, NULL);

    /* Before the window opens the grant is not in force. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, opens_at - 1));
    /* not_before is inclusive: at the exact opening instant it allows. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, opens_at));
}

void test_schedule_window_allows_inside_denies_outside(void) {
    /* Friday (day 5) 13:00-15:00 UTC. */
    const char *schedule =
        "{\"version\":1,\"timezone\":\"UTC\",\"windows\":["
        "{\"days\":[5],\"start\":\"13:00\",\"end\":\"15:00\"}]}";

    int64_t user_id = make_policy_user("e2e_schedule_window_user");
    insert_grant_full("e2e-sched-window", user_id, export_role_uuid,
                      NULL, NULL, schedule);

    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_1259));
    /* Start inclusive. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_1300));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_1459));
    /* End exclusive. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_1500));
}

void test_overnight_schedule_window_crosses_midnight(void) {
    /* Friday (day 5) 22:00 -> 02:00: covers Friday evening and the early
     * Saturday morning, not Saturday evening or Sunday morning. */
    const char *schedule =
        "{\"version\":1,\"timezone\":\"UTC\",\"windows\":["
        "{\"days\":[5],\"start\":\"22:00\",\"end\":\"02:00\"}]}";

    int64_t user_id = make_policy_user("e2e_overnight_user");
    insert_grant_full("e2e-overnight-window", user_id, export_role_uuid,
                      NULL, NULL, schedule);

    /* Friday 21:59: not yet. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_2159));
    /* Friday 22:00: window opens (start inclusive). */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_2200));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_2330));
    /* Saturday 00:00 and 01:30/01:59: early-morning leg of the Friday
     * window. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SAT_2026_01_03_0000));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SAT_2026_01_03_0130));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SAT_2026_01_03_0159));
    /* Saturday 02:00: end exclusive; Saturday 03:00: well past the window. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SAT_2026_01_03_0200));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SAT_2026_01_03_0300));
    /* Sunday 01:30: previous day is Saturday, not Friday; no window. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      SUN_2026_01_04_0130));
    /* Friday midday: day matches but not inside 22:00-02:00 either leg. */
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT,
                                      FRI_2026_01_02_1200));
}

void test_group_grant_expiry_revokes_member_access(void) {
    char past[21], future[21], group_uuid[] = "66666666-6666-4666-8666-666666666666";
    const time_t now = time(NULL);
    const time_t future_epoch = now + 3600;
    iso_utc((int64_t)now - 3600, past);
    iso_utc((int64_t)future_epoch, future);

    int64_t member = make_policy_user("e2e_group_member");
    int64_t outsider = make_policy_user("e2e_group_outsider");
    insert_group(group_uuid, "e2e-export-group");
    add_group_member(group_uuid, member);

    /* Group grant valid for the next hour. */
    insert_group_grant(group_uuid, export_role_uuid, past, future, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(member, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(outsider, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_TRUE(mask_allows(member, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_FALSE(mask_allows(outsider, AUTHZ_RECORDINGS_EXPORT));

    /* Boundary: at exactly the group grant's not_after the member loses
     * access; one second before, access remains. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(member, AUTHZ_RECORDINGS_EXPORT,
                    (int64_t)future_epoch - 1));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate_at(member, AUTHZ_RECORDINGS_EXPORT,
                                      (int64_t)future_epoch));

    /* Move the group grant's not_after into the past: member loses the
     * grant everywhere, including the mask. */
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(db,
            "UPDATE authz_group_grants SET not_after = ? "
            "WHERE group_uuid = ?;", -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, past, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, group_uuid, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);

    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(member, AUTHZ_RECORDINGS_EXPORT));
    TEST_ASSERT_FALSE(mask_allows(member, AUTHZ_RECORDINGS_EXPORT));
}

void test_schedule_caps_media_cache_at_minute_boundary(void) {
    const char *schedule =
        "{\"version\":1,\"timezone\":\"UTC\",\"windows\":["
        "{\"days\":[0,1,2,3,4,5,6],\"start\":\"00:00\",\"end\":\"12:00\"},"
        "{\"days\":[0,1,2,3,4,5,6],\"start\":\"12:00\",\"end\":\"00:00\"}]}";
    int64_t id = make_policy_user("e2e_schedule_cache");
    insert_grant_full("e2e-sched-cache", id, export_role_uuid, NULL, NULL, schedule);
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(id, &user));
    int64_t earliest = 0;
    time_t before = time(NULL);
    TEST_ASSERT_EQUAL_INT(0, authorization_earliest_grant_expiry(&user, AUTHZ_RECORDINGS_EXPORT, &earliest));
    TEST_ASSERT_TRUE(earliest > before && earliest <= time(NULL) + 60);
    TEST_ASSERT_EQUAL_INT64(0, earliest % 60);
}

void test_media_cache_ttl_reflects_earliest_grant_expiry(void) {
    const int64_t default_ttl = 30;

    /* No grants at all: earliest expiry reports 0 and the cache keeps the
     * default TTL. */
    int64_t user_id = make_policy_user("e2e_ttl_no_grants");
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    int64_t earliest = -1;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_RECORDINGS_EXPORT,
                                               &earliest));
    TEST_ASSERT_EQUAL_INT64(0, earliest);
    time_t now = time(NULL);
    TEST_ASSERT_EQUAL_INT(default_ttl,
                          (int)httpd_media_auth_cache_ttl(now, earliest));

    /* A grant expiring ~10s from now caps the cache TTL at <= 10 and >= 1. */
    int64_t expiring_user = make_policy_user("e2e_ttl_expiring");
    time_t start = time(NULL);
    char not_after[21];
    iso_utc((int64_t)start + 10, not_after);
    insert_grant_full("e2e-ttl-expiring", expiring_user, export_role_uuid,
                      NULL, not_after, NULL);
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(expiring_user, &user));
    earliest = 0;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_RECORDINGS_EXPORT,
                                               &earliest));
    TEST_ASSERT_TRUE(earliest > 0);
    TEST_ASSERT_TRUE(earliest <= (int64_t)start + 10);
    int ttl = (int)httpd_media_auth_cache_ttl(time(NULL), earliest);
    TEST_ASSERT_TRUE(ttl >= 1);
    TEST_ASSERT_TRUE(ttl <= 10);

    /* A grant expired in the past is not "in effect", so it does not cap
     * the cache: earliest is 0 and the default TTL applies. */
    int64_t expired_user = make_policy_user("e2e_ttl_expired");
    char past[21];
    iso_utc((int64_t)time(NULL) - 60, past);
    insert_grant_full("e2e-ttl-expired", expired_user, export_role_uuid,
                      NULL, past, NULL);
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(expired_user, &user));
    earliest = -1;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_RECORDINGS_EXPORT,
                                               &earliest));
    TEST_ASSERT_EQUAL_INT64(0, earliest);
    TEST_ASSERT_EQUAL_INT(default_ttl,
                          (int)httpd_media_auth_cache_ttl(time(NULL),
                                                          earliest));
}

void test_boundary_semantics_match_evaluator(void) {
    char not_before[21], not_after[21];
    const int64_t window_start = FRI_2026_01_02_1300;
    const int64_t window_end = FRI_2026_01_02_1500;
    iso_utc(window_start, not_before);
    iso_utc(window_end, not_after);

    int64_t user_id = make_policy_user("e2e_boundary_user");
    insert_grant_full("e2e-boundary-1", user_id, export_role_uuid,
                      not_before, not_after, NULL);

    /* not_before is inclusive: one second before denies, the exact second
     * allows. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, window_start - 1));
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, window_start));

    /* not_after is exclusive: the exact instant denies. This is the
     * evaluator's boundary (now >= not_after -> deny), not a hypothetical. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, window_end - 1));
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, window_end));
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(user_id, AUTHZ_RECORDINGS_EXPORT, window_end + 1));
}

void test_group_grant_boundary_semantics_match_evaluator(void) {
    const char *group_uuid = "77777777-7777-4777-8777-777777777777";
    int64_t not_before = FRI_2026_01_02_1300;
    int64_t not_after = FRI_2026_01_02_1500;
    char not_before_iso[21], not_after_iso[21];
    iso_utc(not_before, not_before_iso);
    iso_utc(not_after, not_after_iso);

    int64_t member = make_policy_user("e2e_group_boundary_member");
    insert_group(group_uuid, "e2e-boundary-group");
    add_group_member(group_uuid, member);
    insert_group_grant(group_uuid, export_role_uuid,
                       not_before_iso, not_after_iso, NULL);

    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(member, AUTHZ_RECORDINGS_EXPORT, not_before - 1));
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(member, AUTHZ_RECORDINGS_EXPORT, not_before));
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_ALLOW,
        evaluate_at(member, AUTHZ_RECORDINGS_EXPORT, not_after - 1));
    /* not_after is exclusive for group grants too. */
    TEST_ASSERT_EQUAL_INT(
        AUTHZ_DECISION_DENY,
        evaluate_at(member, AUTHZ_RECORDINGS_EXPORT, not_after));
}

static void cleanup_test_db_path(void) {
    if (test_db_path[0]) {
        char path[sizeof(test_db_path) + 8];
        snprintf(path, sizeof(path), "%s", test_db_path);
        unlink(path);
        snprintf(path, sizeof(path), "%s-wal", test_db_path);
        unlink(path);
        snprintf(path, sizeof(path), "%s-shm", test_db_path);
        unlink(path);
        rmdir(test_directory);
    }
}

int main(void) {
    /* Point the migration runner at the source tree so this test applies
     * 0106_authz_expiry_groups.sql even when invoked from a build dir. */
    char source_path[1024];
    snprintf(source_path, sizeof(source_path), "%s", __FILE__);
    char *unit_dir = strrchr(source_path, '/');
    if (unit_dir) {
        *unit_dir = '\0';              /* .../tests/unit */
        char *tests_dir = strrchr(source_path, '/');
        if (tests_dir) *tests_dir = '\0'; /* .../tests */
        char *root = strrchr(source_path, '/');
        if (root) {
            *root = '\0';                /* repo root */
            char migrations_dir[1024];
            snprintf(migrations_dir, sizeof(migrations_dir),
                     "%s/db/migrations", source_path);
            setenv("LIGHTNVR_MIGRATIONS_DIR", migrations_dir, 1);
        }
    }

    if (mkdtemp(test_directory) == NULL) {
        fprintf(stderr, "FATAL: temporary directory setup failed\n");
        return 1;
    }
    snprintf(test_db_path, sizeof(test_db_path), "%s/expiry_e2e.db",
             test_directory);
    if (atexit(cleanup_test_db_path) != 0) {
        fprintf(stderr, "FATAL: atexit registration failed\n");
        return 1;
    }
    if (init_database(test_db_path) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    if (db_auth_init() != 0) {
        fprintf(stderr, "FATAL: db_auth_init failed\n");
        shutdown_database();
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_expired_grant_denies_api_action_check);
    RUN_TEST(test_future_not_after_allows_api_action_check);
    RUN_TEST(test_future_not_before_denies_until_window_opens);
    RUN_TEST(test_schedule_window_allows_inside_denies_outside);
    RUN_TEST(test_overnight_schedule_window_crosses_midnight);
    RUN_TEST(test_group_grant_expiry_revokes_member_access);
    RUN_TEST(test_schedule_caps_media_cache_at_minute_boundary);
    RUN_TEST(test_media_cache_ttl_reflects_earliest_grant_expiry);
    RUN_TEST(test_boundary_semantics_match_evaluator);
    RUN_TEST(test_group_grant_boundary_semantics_match_evaluator);
    int result = UNITY_END();
    shutdown_database();
    return result;
}
