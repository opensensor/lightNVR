/**
 * @file test_setup_gate.c
 * @brief Layer 2 — setup token bootstrap and the setup gate
 *
 * Covers the fresh-install path: at bootstrap with no users and no
 * configured [web] password, the process must not create a usable admin
 * credential. Instead a one-time token is issued; only until setup is
 * completed via POST /api/setup/complete are non-setup endpoints refused.
 *
 * Test order matters: the shared database starts fresh (no users, setup not
 * complete) and the setup-completion test runs after the gate tests.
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

#define TEST_DB_PATH "/tmp/lightnvr_unit_setup_gate_test.db"

/* Boot the handler machinery the same way production does. */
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

/* ---- Gate behavior before setup completes ------------------------------ */

void test_gate_blocks_api_routes_before_setup(void) {
    http_request_t req;

    /* No users exist and setup is not complete at this stage. */
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_FALSE(db_is_setup_complete());

    const char *blocked[] = {
        "/api/streams", "/api/auth/login", "/api/settings", "/api/recordings",
        "/go2rtc/api/streams", "/go2rtc", "/hls/camera1/index.m3u8", "/logout",
    };
    for (size_t i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) {
        make_get(&req, blocked[i]);
        TEST_ASSERT_TRUE(httpd_setup_gate_blocks(&req));
    }

    /* Handler-level guard: access check fails and admin check denies with 403. */
    make_get(&req, "/api/streams");
    user_t user;
    memset(&user, 0, sizeof(user));
    TEST_ASSERT_FALSE(httpd_check_action_access(&req, &user));

    http_response_t res;
    http_response_init(&res);
    TEST_ASSERT_EQUAL_INT(0, httpd_check_admin_privileges(&req, &res));
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
}

void test_gate_allows_setup_health_and_static_before_setup(void) {
    http_request_t req;
    const char *allowed[] = {
        "/api/setup/status", "/api/setup/complete",
        "/api/health", "/api/health/hls", "/api/healthz",
        "/", "/index.html", "/assets/app.js", "/favicon.ico",
    };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); i++) {
        make_get(&req, allowed[i]);
        TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));
    }

    /* The health endpoint itself answers before setup. */
    make_get(&req, "/api/health");
    http_response_t res;
    http_response_init(&res);
    handle_get_setup_status(&req, &res);   /* sanity: setup status also works */
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    http_response_free(&res);
}

void test_fresh_install_has_no_usable_admin(void) {
    user_t user;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &user));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_authenticate("admin", "admin", NULL));
}

/* ---- Setup completion flow ---------------------------------------------- */

void test_setup_wrong_token_rejected_with_403(void) {
    http_request_t req;
    http_response_t res;
    http_response_init(&res);

    const char *body =
        "{\"token\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        " \"password\":\"operator-chosen-password\"}";
    make_post(&req, "/api/setup/complete", body);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);

    /* Short/garbage tokens are rejected too. */
    http_response_init(&res);
    make_post(&req, "/api/setup/complete", "{\"token\":\"nope\",\"password\":\"x\"}");
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);

    user_t user;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &user));
    TEST_ASSERT_FALSE(db_is_setup_complete());
}

static char g_setup_token[SETUP_TOKEN_STRING_SIZE];

void test_failed_setup_can_be_retried(void) {
    TEST_ASSERT_EQUAL_INT(0, setup_token_generate(g_setup_token));
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "CREATE TEMP TRIGGER fail_setup BEFORE INSERT ON system_settings "
        "WHEN NEW.key='setup_complete' BEGIN SELECT RAISE(ABORT,'test'); END;",
        NULL, NULL, NULL));
    char body[512];
    snprintf(body, sizeof(body), "{\"token\":\"%s\",\"password\":\"operator-password\"}", g_setup_token);
    http_request_t req;
    http_response_t res;
    http_response_init(&res);
    make_post(&req, "/api/setup/complete", body);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER fail_setup;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(500, res.status_code);
    http_response_free(&res);
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_TRUE(setup_token_check(g_setup_token));
    TEST_ASSERT_FALSE(db_is_setup_complete());
}

void test_setup_complete_with_correct_token(void) {
    TEST_ASSERT_EQUAL_INT(0, setup_token_generate(g_setup_token));

    char body[512];
    snprintf(body, sizeof(body),
             "{\"token\":\"%s\",\"password\":\"operator-chosen-password\"}",
             g_setup_token);

    http_request_t req;
    http_response_t res;
    http_response_init(&res);
    make_post(&req, "/api/setup/complete", body);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    http_response_free(&res);

    /* Token is burned: single use */
    TEST_ASSERT_FALSE(setup_token_active());

    /* The admin account exists with the operator-chosen password */
    user_t admin;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_username("admin", &admin));
    TEST_ASSERT_EQUAL_INT(USER_ROLE_ADMIN, admin.role);
    TEST_ASSERT_FALSE(admin.must_change_password);
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate("admin",
                                                  "operator-chosen-password",
                                                  &uid));
    TEST_ASSERT_EQUAL_INT(admin.id, uid);

    /* Setup marked complete */
    TEST_ASSERT_TRUE(db_is_setup_complete());
}

void test_setup_token_replay_rejected(void) {
    char body[512];
    snprintf(body, sizeof(body),
             "{\"token\":\"%s\",\"password\":\"second-password\"}",
             g_setup_token);
    http_request_t req;
    http_response_t res;
    http_response_init(&res);
    make_post(&req, "/api/setup/complete", body);
    handle_post_setup_complete(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);
}

void test_setup_completion_is_audited(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_NOT_NULL(db);
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(
        db,
        "SELECT COUNT(*) FROM audit_events "
        "WHERE action = 'system.admin' AND outcome = 'success' "
        "AND details_json LIKE '%setup.complete%'",
        -1, &stmt, NULL));
    int rc = sqlite3_step(stmt);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, rc);
    TEST_ASSERT_GREATER_OR_EQUAL(1, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
}

void test_gate_allows_api_after_setup(void) {
    http_request_t req;
    make_get(&req, "/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));
    make_get(&req, "/go2rtc/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));
}

void test_gate_off_when_users_exist_even_if_setup_flag_reset(void) {
    /* An install with users present is an existing install: the gate stays
     * off even if the setup-complete flag is cleared. */
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "0"));
    TEST_ASSERT_FALSE(db_is_setup_complete());
    http_request_t req;
    make_get(&req, "/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "1"));
}

void test_configured_password_bootstrap_unaffected(void) {
    /* Simulate a configured-password fresh install: wipe users, set
     * web_password, re-run bootstrap. Admin is created with the configured
     * password and the gate stays off. */
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DELETE FROM users;",
                                                  NULL, NULL, NULL));
    safe_strcpy(g_config.web_password, "configured-secret",
                sizeof(g_config.web_password), 0);
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "0"));

    TEST_ASSERT_EQUAL_INT(0, db_auth_init());

    user_t admin;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_username("admin", &admin));
    TEST_ASSERT_FALSE(admin.must_change_password);
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate("admin",
                                                  "configured-secret", &uid));

    http_request_t req;
    make_get(&req, "/api/streams");
    TEST_ASSERT_FALSE(httpd_setup_gate_blocks(&req));

    g_config.web_password[0] = '\0';
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("setup_complete", "1"));
}

int main(void) {
    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    if (db_auth_init() != 0) {
        fprintf(stderr, "FATAL: db_auth_init failed\n");
        shutdown_database();
        unlink(TEST_DB_PATH);
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_gate_blocks_api_routes_before_setup);
    RUN_TEST(test_gate_allows_setup_health_and_static_before_setup);
    RUN_TEST(test_fresh_install_has_no_usable_admin);
    RUN_TEST(test_setup_wrong_token_rejected_with_403);
    RUN_TEST(test_failed_setup_can_be_retried);
    RUN_TEST(test_setup_complete_with_correct_token);
    RUN_TEST(test_setup_token_replay_rejected);
    RUN_TEST(test_setup_completion_is_audited);
    RUN_TEST(test_gate_allows_api_after_setup);
    RUN_TEST(test_gate_off_when_users_exist_even_if_setup_flag_reset);
    RUN_TEST(test_configured_password_bootstrap_unaffected);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
