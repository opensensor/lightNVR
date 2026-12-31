/**
 * @file test_setup_gate_more.c
 * @brief Layer 2 — setup gate hardening matrix (extends test_setup_gate.c)
 *
 * Complements tests/unit/test_setup_gate.c. Covers:
 *  - pre-setup: every non-exempt route class is refused by the gate
 *  - /api/setup/status and /api/health stay reachable pre-setup
 *  - token lifecycle: restart invalidates the pending token, wrong-token-then-
 *    right-token, single-use burn, token issued only when zero users AND no
 *    configured password
 *  - configured-password and legacy installs: gate stays inactive and the
 *    bootstrap leaves existing accounts alone
 *  - demo mode: gate is bypassed (explicit, documented G1A decision)
 *  - audit: completion emits a success row, denied attempts emit denial rows
 *    and never create users
 *
 * Test order matters: the shared database starts fresh and setup is completed
 * only by the token-completion test near the end of the run.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "utils/strings.h"
#include "utils/setup_token.h"
#include "database/db_core.h"
#include "database/db_auth.h"
#include "database/db_system_settings.h"
#include "core/config.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "web/api_handlers_setup.h"
#include "cjson/cJSON.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_setup_gate_more_test.db"

static void make_post(http_request_t *req, const char *path, const char *body) {
    http_request_init(req);
    req->method = HTTP_METHOD_POST;
    safe_strcpy(req->method_str, "POST", sizeof(req->method_str), 0);
    safe_strcpy(req->path, path, sizeof(req->path), 0);
    safe_strcpy(req->client_ip, "127.0.0.1", sizeof(req->client_ip), 0);
    req->body = (void *)body;
    req->body_len = body ? strlen(body) : 0;
}

static void make_get(http_request_t *req, const char *path) {
    http_request_init(req);
    req->method = HTTP_METHOD_GET;
    safe_strcpy(req->method_str, "GET", sizeof(req->method_str), 0);
    safe_strcpy(req->path, path, sizeof(req->path), 0);
    safe_strcpy(req->client_ip, "127.0.0.1", sizeof(req->client_ip), 0);
}

void setUp(void) {
    g_config.web_auth_enabled = true;
    g_config.demo_mode = false;
    g_config.web_password[0] = '\0';
}
void tearDown(void) {}

static void reset_to_fresh_install(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_NOT_NULL(db);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(db, "DELETE FROM users;", NULL, NULL, NULL));
    g_config.web_password[0] = '\0';
    setup_token_clear();
    TEST_ASSERT_EQUAL_INT(0, db_auth_init());
}

static int audit_setup_rows(const char *outcome) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    int count = -1;
    const char *sql =
        "SELECT COUNT(*) FROM audit_events "
        "WHERE action = 'system.admin' AND outcome = ? "
        "AND details_json LIKE '%setup.complete%'";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(stmt, 1, outcome, -1, SQLITE_STATIC);
    if (sqlite3_step(stmt) == SQLITE_ROW) count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

/* ---- Bootstrap: fresh install issues a token, no admin exists ---------- */

void test_fresh_install_bootstrap_issues_token(void) {
    /* main() has not called db_auth_init() yet at this point in a fresh DB. */
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_EQUAL_INT(0, db_auth_init());
    TEST_ASSERT_TRUE(setup_token_active());
    user_t admin;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &admin));
}

/* ---- Token lifecycle ----------------------------------------------------- */

void test_restart_invalidates_pending_token(void) {
    char token_a[SETUP_TOKEN_STRING_SIZE];
    TEST_ASSERT_EQUAL_INT(0, setup_token_generate(token_a));
    TEST_ASSERT_TRUE(setup_token_check(token_a));

    /* Simulate a process restart: in-memory token state is lost, bootstrap
     * runs again and issues a fresh token. The old one must not work. */
    setup_token_clear();
    TEST_ASSERT_EQUAL_INT(0, db_auth_init()); /* zero users, no password: re-issues */
    TEST_ASSERT_TRUE(setup_token_active());
    TEST_ASSERT_FALSE(setup_token_check(token_a));
}

void test_token_issued_only_without_users_and_password(void) {
    /* (a) Configured password: admin created from config, no token issued,
     *     gate inactive. */
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "0"));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(db, "DELETE FROM users;", NULL, NULL, NULL));
    safe_strcpy(g_config.web_password, "configured-secret",
                sizeof(g_config.web_password), 0);
    setup_token_clear();
    TEST_ASSERT_EQUAL_INT(0, db_auth_init());
    TEST_ASSERT_FALSE(setup_token_active());
    user_t admin;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_username("admin", &admin));
    TEST_ASSERT_FALSE(admin.must_change_password);
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate("admin", "configured-secret",
                                                  &uid));
    http_request_t req;
    make_get(&req, "/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));

    /* Existing installations must not gain a new default administrator. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(db, "DELETE FROM users;", NULL, NULL, NULL));
    g_config.web_password[0] = '\0';
    int64_t viewer_id = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("viewer", "viewer-password",
                                                 NULL, USER_ROLE_VIEWER,
                                                 true, &viewer_id));
    setup_token_clear();
    TEST_ASSERT_EQUAL_INT(0, db_auth_init());
    TEST_ASSERT_FALSE(setup_token_active());
    memset(&admin, 0, sizeof(admin));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &admin));
    make_get(&req, "/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));

    /* Restore a fresh-install state for the tests below. */
    g_config.web_password[0] = '\0';
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "0"));
    reset_to_fresh_install();
    TEST_ASSERT_TRUE(setup_token_active());
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
}

/* ---- Pre-setup gate matrix ----------------------------------------------- */

void test_gate_matrix_blocks_non_exempt_routes(void) {
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_FALSE(db_is_setup_complete());

    const char *blocked[] = {
        "/api/streams",
        "/api/recordings",
        "/api/audit/events",
        "/api/authorization/simulate",
        "/api/auth/login",
        "/api/settings",
        "/api/streams/camera1",
        "/hls/camera1/index.m3u8",
        "/hls/camera1/seg_000123.ts",   /* segment path, not just the playlist */
        "/go2rtc/api/streams",
        "/logout",
    };
    http_request_t req;
    for (size_t i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) {
        make_get(&req, blocked[i]);
        TEST_ASSERT_TRUE_MESSAGE(httpd_setup_gate_blocks(&req), blocked[i]);
    }

    /* Handler-level: the admin check refuses with 403 as well. */
    make_get(&req, "/api/audit/events");
    http_response_t res;
    http_response_init(&res);
    user_t user;
    memset(&user, 0, sizeof(user));
    TEST_ASSERT_EQUAL_INT(0, httpd_check_admin_privileges(&req, &res));
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
}

void test_gate_matrix_allows_setup_health_and_static(void) {
    const char *allowed[] = {
        "/api/setup/status",
        "/api/setup/complete",
        "/api/health",
        "/api/health/hls",
        "/api/healthz",
        "/",
        "/index.html",
        "/assets/app.js",
    };
    http_request_t req;
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        make_get(&req, allowed[i]);
        TEST_ASSERT_FALSE_MESSAGE(httpd_setup_gate_blocks(&req), allowed[i]);
    }

    /* /api/setup/status answers before setup and reports the pending token. */
    make_get(&req, "/api/setup/status");
    http_response_t res;
    http_response_init(&res);
    handle_get_setup_status(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    TEST_ASSERT_NOT_NULL(res.body);
    TEST_ASSERT_NOT_NULL(strstr(res.body, "\"setup_token_required\":true"));
    http_response_free(&res);
}

/* ---- Demo mode exemption (documented G1A decision) ----------------------- */

void test_demo_mode_bypasses_gate(void) {
    /* G1A decision: demo mode is an explicit operator opt-in to anonymous
     * browsing; like the pre-existing demo carve-outs in the auth helpers,
     * the setup gate is bypassed so a demo instance keeps working before
     * setup completes. Demo viewers are still constrained by what the
     * evaluator grants them. */
    g_config.demo_mode = true;
    http_request_t req;
    const char *paths[] = {
        "/api/streams", "/api/recordings", "/api/audit/events",
        "/api/authorization/simulate", "/hls/camera1/index.m3u8",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        make_get(&req, paths[i]);
        TEST_ASSERT_FALSE_MESSAGE(httpd_setup_gate_blocks(&req), paths[i]);
    }
    g_config.demo_mode = false;
    make_get(&req, "/api/streams");
    TEST_ASSERT_TRUE(httpd_setup_gate_blocks(&req));
}

/* ---- Completion flow: audit + failed attempts ---------------------------- */

void test_wrong_token_then_right_token(void) {
    char token[SETUP_TOKEN_STRING_SIZE];
    TEST_ASSERT_EQUAL_INT(0, setup_token_generate(token));

    /* Failed attempts: wrong token, then garbage — no users may be created. */
    http_request_t req;
    http_response_t res;
    http_response_init(&res);
    const char *wrong =
        "{\"token\":\"0000000000000000000000000000000000000000000000000000000000000000\","
        "\"password\":\"operator-chosen-password\"}";
    make_post(&req, "/api/setup/complete", wrong);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);

    http_response_init(&res);
    make_post(&req, "/api/setup/complete",
              "{\"token\":\"nope\",\"password\":\"x\"}");
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);

    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_FALSE(db_is_setup_complete());
    TEST_ASSERT_GREATER_OR_EQUAL(2, audit_setup_rows("denied"));

    /* The right token succeeds after the failures. */
    char body[512];
    snprintf(body, sizeof(body),
             "{\"token\":\"%s\",\"password\":\"operator-chosen-password\"}", token);
    http_response_init(&res);
    make_post(&req, "/api/setup/complete", body);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    http_response_free(&res);

    TEST_ASSERT_FALSE(setup_token_active());
    TEST_ASSERT_EQUAL_INT(1, db_auth_users_exist());
    TEST_ASSERT_TRUE(db_is_setup_complete());
    user_t admin;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_username("admin", &admin));
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0,
                          db_auth_authenticate("admin", "operator-chosen-password", &uid));
    TEST_ASSERT_EQUAL_INT(admin.id, uid);
}

void test_setup_completion_emits_audit_row(void) {
    TEST_ASSERT_TRUE(db_is_setup_complete());
    TEST_ASSERT_GREATER_OR_EQUAL(1, audit_setup_rows("success"));
    /* Failed attempts before completion were denied and recorded too. */
    TEST_ASSERT_GREATER_OR_EQUAL(2, audit_setup_rows("denied"));
    /* Exactly one user was created by the whole flow. */
    TEST_ASSERT_EQUAL_INT(1, db_auth_users_exist());
}

int main(void) {
    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    /* NOTE: db_auth_init() is deliberately NOT called here; the first test
     * bootstraps so the fresh-install token path can be observed. */

    UNITY_BEGIN();
    RUN_TEST(test_fresh_install_bootstrap_issues_token);
    RUN_TEST(test_restart_invalidates_pending_token);
    RUN_TEST(test_token_issued_only_without_users_and_password);
    RUN_TEST(test_gate_matrix_blocks_non_exempt_routes);
    RUN_TEST(test_gate_matrix_allows_setup_health_and_static);
    RUN_TEST(test_demo_mode_bypasses_gate);
    RUN_TEST(test_wrong_token_then_right_token);
    RUN_TEST(test_setup_completion_emits_audit_row);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
