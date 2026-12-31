/*
 * @file test_authz_expiry_groups.c
 * @brief Grant expiry (not_before/not_after), schedules, and group grants.
 *
 * Covers the T-G8A acceptance surface: expired grants are denied, future
 * grants are denied, schedule windows honour in/out-of-window decisions,
 * group grants are inherited by members and not non-members, the
 * earliest-effective-expiry helper used by the media authorization cache,
 * and the simulator (shared evaluator) reflecting the same rules.
 */

#define _POSIX_C_SOURCE 200809L

#include <cjson/cJSON.h>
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
#include "web/api_handlers_authorization.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"

#define ADMIN_ROLE_UUID "00000000-0000-4000-8000-000000000001"
#define OPERATOR_ROLE_UUID "00000000-0000-4000-8000-000000000002"

static char test_directory[] = "/tmp/lightnvr-authz-expiry-XXXXXX";
static char test_db_path[sizeof(test_directory) + sizeof("/expiry.db")];
static int saved_max_streams;

static void iso_utc(time_t t, char out[21]) {
    struct tm tm_value;
    gmtime_r(&t, &tm_value);
    strftime(out, 21, "%Y-%m-%dT%H:%M:%SZ", &tm_value);
}

static void schedule_window_around_now(char *json, size_t json_size,
                                       int day_offset) {
    time_t now = time(NULL);
    struct tm day;
    gmtime_r(&now, &day);
    int weekday = (day.tm_wday + day_offset + 7) % 7;
    char start[6], end[6];
    time_t before = now - 1800, after = now + 1800;
    struct tm tb, ta;
    gmtime_r(&before, &tb);
    gmtime_r(&after, &ta);
    strftime(start, sizeof(start), "%H:%M", &tb);
    strftime(end, sizeof(end), "%H:%M", &ta);
    snprintf(json, json_size,
             "{\"version\":1,\"timezone\":\"UTC\",\"windows\":["
             "{\"days\":[%d],\"start\":\"%s\",\"end\":\"%s\"}]}",
             weekday, start, end);
}

static int exec_sql(const char *sql) {
    sqlite3 *db = get_db_handle();
    return sqlite3_exec(db, sql, NULL, NULL, NULL);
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

void setUp(void) {
    saved_max_streams = g_config.max_streams;
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    exec_sql("DELETE FROM authz_group_grants;");
    exec_sql("DELETE FROM authz_group_members;");
    exec_sql("DELETE FROM authz_groups;");
    /* Cascades into authz_grants / authz_group_members via user delete. */
    exec_sql("DELETE FROM authz_grants WHERE user_id NOT IN "
             "(SELECT id FROM users WHERE username='admin');");
    exec_sql("DELETE FROM authz_grants;");
    exec_sql("DELETE FROM authz_roles WHERE is_builtin=0;");
    exec_sql("DELETE FROM users WHERE username != 'admin';");
}

void tearDown(void) {
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    g_config.max_streams = saved_max_streams;
}

void test_expired_grant_is_denied_and_current_grant_allows(void) {
    char past[21], future[21];
    time_t now = time(NULL);
    iso_utc(now - 3600, past);
    iso_utc(now + 3600, future);

    int64_t expired_user = make_policy_user("expired_grant_user");
    insert_grant_full("grant-expired-1", expired_user, ADMIN_ROLE_UUID,
                      NULL, past, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(expired_user, AUTHZ_USERS_MANAGE));

    int64_t valid_user = make_policy_user("valid_grant_user");
    insert_grant_full("grant-valid-1", valid_user, ADMIN_ROLE_UUID,
                      past, future, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(valid_user, AUTHZ_USERS_MANAGE));
}

void test_future_grant_is_denied_until_not_before(void) {
    char future[21];
    iso_utc(time(NULL) + 3600, future);

    int64_t user_id = make_policy_user("future_grant_user");
    insert_grant_full("grant-future-1", user_id, ADMIN_ROLE_UUID,
                      future, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(user_id, AUTHZ_USERS_MANAGE));
}

void test_grant_outside_schedule_is_denied(void) {
    int64_t user_id = make_policy_user("schedule_user");
    char window[256];
    /* Window active only on tomorrow's weekday: outside now. */
    schedule_window_around_now(window, sizeof(window), 1);
    insert_grant_full("grant-sched-deny", user_id, ADMIN_ROLE_UUID,
                      NULL, NULL, window);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(user_id, AUTHZ_USERS_MANAGE));

    int64_t allowed_user = make_policy_user("schedule_user_ok");
    schedule_window_around_now(window, sizeof(window), 0);
    insert_grant_full("grant-sched-allow", allowed_user, ADMIN_ROLE_UUID,
                      NULL, NULL, window);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(allowed_user, AUTHZ_USERS_MANAGE));
}

void test_invalid_schedule_window_fails_closed(void) {
    int64_t user_id = make_policy_user("bad_schedule_user");
    insert_grant_full("grant-bad-sched", user_id, ADMIN_ROLE_UUID,
                      NULL, NULL, "{\"version\":1,\"timezone\":\"UTC\","
                                  "\"windows\":[{\"days\":[0],"
                                  "\"start\":\"99:99\",\"end\":\"00:00\"}]}");
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(user_id, AUTHZ_USERS_MANAGE));

    int64_t malformed = make_policy_user("malformed_schedule_user");
    insert_grant_full("grant-malformed", malformed, ADMIN_ROLE_UUID,
                      NULL, NULL, "not json");
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(malformed, AUTHZ_USERS_MANAGE));

    int64_t malformed_date = make_policy_user("malformed_date_user");
    insert_grant_full("grant-bad-date", malformed_date, ADMIN_ROLE_UUID,
                      "2026-13-40T00:00:00Z", NULL, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(malformed_date, AUTHZ_USERS_MANAGE));
}

void test_group_grant_inherited_by_members_only(void) {
    int64_t member = make_policy_user("group_member");
    int64_t outsider = make_policy_user("group_outsider");
    insert_group("11111111-1111-4111-8111-111111111111", "cameras");
    add_group_member("11111111-1111-4111-8111-111111111111", member);
    insert_group_grant("11111111-1111-4111-8111-111111111111",
                       ADMIN_ROLE_UUID, NULL, NULL, NULL);

    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(member, AUTHZ_USERS_MANAGE));
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(outsider, AUTHZ_USERS_MANAGE));
}

void test_group_grant_expiry_blocks_members(void) {
    char past[21], future[21];
    time_t now = time(NULL);
    iso_utc(now - 600, past);
    iso_utc(now + 600, future);

    int64_t member = make_policy_user("group_expiry_member");
    insert_group("22222222-2222-4222-8222-222222222222", "expiring");
    add_group_member("22222222-2222-4222-8222-222222222222", member);
    insert_group_grant("22222222-2222-4222-8222-222222222222",
                       ADMIN_ROLE_UUID, past, past, NULL);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(member, AUTHZ_USERS_MANAGE));

    /* Point the group grant into the future and observe recovery. */
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(db,
            "UPDATE authz_group_grants SET not_before = NULL, "
            "not_after = ? WHERE group_uuid = ?;", -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, future, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, "22222222-2222-4222-8222-222222222222",
                      -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW,
                          evaluate(member, AUTHZ_USERS_MANAGE));
}

void test_group_grant_schedule_applies_to_members(void) {
    int64_t member = make_policy_user("group_schedule_member");
    char window[256];
    schedule_window_around_now(window, sizeof(window), 1); /* other day */
    insert_group("33333333-3333-4333-8333-333333333333", "scheduled");
    add_group_member("33333333-3333-4333-8333-333333333333", member);
    insert_group_grant("33333333-3333-4333-8333-333333333333",
                       ADMIN_ROLE_UUID, NULL, NULL, window);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_DENY,
                          evaluate(member, AUTHZ_USERS_MANAGE));
}

void test_earliest_grant_expiry_helper(void) {
    char within[21];
    iso_utc(time(NULL) + 3600, within);

    int64_t user_id = make_policy_user("expiry_helper_user");
    insert_grant_full("grant-helper-1", user_id, OPERATOR_ROLE_UUID,
                      NULL, within, NULL);
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    int64_t earliest = -1;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_LIVE_VIEW,
                                               &earliest));
    TEST_ASSERT_TRUE(earliest > (int64_t)time(NULL));
    TEST_ASSERT_TRUE(earliest <= (int64_t)time(NULL) + 3700);

    /* Expired grants and unbounded grants do not produce an expiry. */
    int64_t unbounded = make_policy_user("expiry_helper_unbounded");
    insert_grant_full("grant-helper-2", unbounded, ADMIN_ROLE_UUID,
                      NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(unbounded, &user));
    earliest = -1;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_USERS_MANAGE,
                                               &earliest));
    TEST_ASSERT_EQUAL_INT64(0, earliest);

    /* Group grants with expiry are honoured too. */
    int64_t group_user = make_policy_user("expiry_helper_group");
    insert_group("44444444-4444-4444-8444-444444444444", "expiring-group");
    add_group_member("44444444-4444-4444-8444-444444444444", group_user);
    insert_group_grant("44444444-4444-4444-8444-444444444444",
                       OPERATOR_ROLE_UUID, NULL, within, NULL);
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(group_user, &user));
    earliest = -1;
    TEST_ASSERT_EQUAL_INT(
        0, authorization_earliest_grant_expiry(&user, AUTHZ_LIVE_VIEW,
                                               &earliest));
    TEST_ASSERT_TRUE(earliest > 0);

    /* Legacy-mode principals carry no expiring grants. */
    int64_t legacy_id = 0;
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_create_user("expiry_helper_legacy", "password123", NULL,
                               USER_ROLE_USER, true, &legacy_id));
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(legacy_id, &user));
    TEST_ASSERT_EQUAL_INT(0,
        authorization_earliest_grant_expiry(&user, AUTHZ_LIVE_VIEW,
                                            &earliest));
    TEST_ASSERT_EQUAL_INT64(0, earliest);
}

void test_media_cache_ttl_shrinks_with_grant_expiry(void) {
    time_t now = 1700000000;
    TEST_ASSERT_EQUAL_INT(30, (int)httpd_media_auth_cache_ttl(now, 0));
    TEST_ASSERT_EQUAL_INT(
        30, (int)httpd_media_auth_cache_ttl(now, (int64_t)now + 120));
    TEST_ASSERT_EQUAL_INT(
        10, (int)httpd_media_auth_cache_ttl(now, (int64_t)now + 10));
    TEST_ASSERT_EQUAL_INT(
        1, (int)httpd_media_auth_cache_ttl(now, (int64_t)now + 1));
    TEST_ASSERT_EQUAL_INT(
        0, (int)httpd_media_auth_cache_ttl(now, (int64_t)now - 1));
    TEST_ASSERT_EQUAL_INT(
        0, (int)httpd_media_auth_cache_ttl(now, (int64_t)now));
}

static cJSON *call_handler(
    void (*handler)(const http_request_t *, http_response_t *),
    http_method_t method, const char *body, const char *api_key,
    int expected_status) {
    http_request_t req;
    http_response_t res;
    http_request_init(&req);
    http_response_init(&res);
    req.method = method;
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    if (body) {
        req.body = (void *)body;
        req.body_len = strlen(body);
    }
    if (api_key) {
        safe_strcpy(req.headers[0].name, "X-API-Key",
                    sizeof(req.headers[0].name), 0);
        safe_strcpy(req.headers[0].value, api_key,
                    sizeof(req.headers[0].value), 0);
        req.num_headers = 1;
    }
    handler(&req, &res);
    TEST_ASSERT_EQUAL_INT(expected_status, res.status_code);
    cJSON *json = res.body ? cJSON_Parse((const char *)res.body) : NULL;
    TEST_ASSERT_NOT_NULL(json);
    http_response_free(&res);
    return json;
}

void test_simulator_reflects_grant_expiry(void) {
    int64_t admin_id = 0;
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_create_user("simulator_admin", "password123", NULL,
                               USER_ROLE_ADMIN, true, &admin_id));
    char api_key[128] = {0};
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_generate_api_key(admin_id, api_key, sizeof(api_key)));
    g_config.web_auth_enabled = true;

    int64_t target = make_policy_user("simulator_target");
    char past[21], future[21];
    time_t now = time(NULL);
    iso_utc(now - 3600, past);
    iso_utc(now + 3600, future);
    insert_grant_full("grant-sim-expired", target, ADMIN_ROLE_UUID,
                      NULL, past, NULL);

    char body[256];
    snprintf(body, sizeof(body),
             "{\"user_id\":%lld,\"action\":\"users.manage\"}",
             (long long)target);
    cJSON *json = call_handler(handle_post_authorization_simulate,
                               HTTP_METHOD_POST, body, api_key, 200);
    TEST_ASSERT_FALSE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(json, "allowed")));
    cJSON_Delete(json);

    insert_grant_full("grant-sim-valid", target, ADMIN_ROLE_UUID,
                      NULL, future, NULL);
    json = call_handler(handle_post_authorization_simulate,
                        HTTP_METHOD_POST, body, api_key, 200);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(json, "allowed")));
    cJSON_Delete(json);

    g_config.web_auth_enabled = false;
}

void test_effective_action_mask_ignores_expired_grants(void) {
    char past[21];
    iso_utc(time(NULL) - 3600, past);

    int64_t user_id = make_policy_user("mask_expiry_user");
    insert_grant_full("grant-mask-expired", user_id, OPERATOR_ROLE_UUID,
                      NULL, past, NULL);
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(user_id, &user));
    uint64_t mask = ~0ULL;
    TEST_ASSERT_EQUAL_INT(0, authorization_effective_action_mask(&user,
                                                                 &mask));
    TEST_ASSERT_EQUAL_UINT64(0, mask);

    /* A group-derived grant restores the mask for members. */
    insert_group("55555555-5555-4555-8555-555555555555", "mask-group");
    add_group_member("55555555-5555-4555-8555-555555555555", user_id);
    insert_group_grant("55555555-5555-4555-8555-555555555555",
                       OPERATOR_ROLE_UUID, NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(0, authorization_effective_action_mask(&user,
                                                                 &mask));
    TEST_ASSERT_TRUE((mask & authorization_action_bit(AUTHZ_LIVE_VIEW)) != 0);
    /* Operator deliberately excludes policy administration. */
    TEST_ASSERT_TRUE((mask & authorization_action_bit(AUTHZ_USERS_MANAGE)) ==
                     0);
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
    snprintf(test_db_path, sizeof(test_db_path), "%s/expiry.db",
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
    RUN_TEST(test_expired_grant_is_denied_and_current_grant_allows);
    RUN_TEST(test_future_grant_is_denied_until_not_before);
    RUN_TEST(test_grant_outside_schedule_is_denied);
    RUN_TEST(test_invalid_schedule_window_fails_closed);
    RUN_TEST(test_group_grant_inherited_by_members_only);
    RUN_TEST(test_group_grant_expiry_blocks_members);
    RUN_TEST(test_group_grant_schedule_applies_to_members);
    RUN_TEST(test_earliest_grant_expiry_helper);
    RUN_TEST(test_media_cache_ttl_shrinks_with_grant_expiry);
    RUN_TEST(test_simulator_reflects_grant_expiry);
    RUN_TEST(test_effective_action_mask_ignores_expired_grants);
    int result = UNITY_END();
    shutdown_database();
    return result;
}
