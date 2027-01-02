/**
 * @file test_db_auth.c
 * @brief Layer 2 — user authentication and session management via SQLite
 *
 * Tests db_auth_init, create/get user, authenticate, change_password,
 * create/validate/delete session, cleanup_sessions, role helpers,
 * generate_api_key, and TOTP set/get/enable round-trip.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>
#include <stdatomic.h>
#include "database/db_storage_lifecycle.h"
#include "storage/storage_deletion.h"

#include "unity.h"
#include "utils/strings.h"
#include "utils/setup_token.h"
#include "database/db_core.h"
#include "database/db_auth.h"
#include "core/config.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_auth_test.db"

static time_t security_time;
time_t __real_time(time_t *);
time_t __wrap_time(time_t *value) {
    if (!security_time) return __real_time(value);
    if (value) *value=security_time;
    return security_time;
}

static void clear_users(void) {
    sqlite3 *db = get_db_handle();
    /* Remove non-admin users to keep db_auth_init's default admin */
    sqlite3_exec(db, "DELETE FROM users WHERE username != 'admin';", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM sessions;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM trusted_devices;", NULL, NULL, NULL);
    sqlite3_exec(db, "UPDATE users SET must_change_password = 0;", NULL, NULL, NULL);
}

void setUp(void) {
    security_time=0;
    g_config.login_rate_limit_enabled=true;
    g_config.login_rate_limit_max_attempts=5;
    g_config.login_rate_limit_window_seconds=300;
    g_config.web_password[0] = '\0';
    g_config.demo_mode = false;
    clear_users();
}
void tearDown(void) {}

/* Fresh install (no users, no configured password): bootstrap must NOT
 * create an admin with a usable password. It issues a one-time setup token
 * instead; setup completion happens via /api/setup/complete. */
void test_auth_init_fresh_install_creates_no_admin(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(
        db, "DELETE FROM users;", NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(0, db_auth_init());

    user_t user;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &user));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_authenticate("admin", "admin", NULL));
    TEST_ASSERT_EQUAL_INT(0, db_auth_users_exist());
    TEST_ASSERT_TRUE(setup_token_active());

    /* Re-initializing while no users exist keeps the existing token and
     * still refuses to create an admin. */
    TEST_ASSERT_EQUAL_INT(0, db_auth_init());
    TEST_ASSERT_NOT_EQUAL(0, db_auth_get_user_by_username("admin", &user));
    TEST_ASSERT_TRUE(setup_token_active());
}

void test_auth_init_configured_password_skips_requirement(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(
        db, "DELETE FROM users WHERE username = 'admin';", NULL, NULL, NULL));
    safe_strcpy(g_config.web_password, "operator-password",
                sizeof(g_config.web_password), 0);

    TEST_ASSERT_EQUAL_INT(0, db_auth_init());

    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_username("admin", &user));
    TEST_ASSERT_FALSE(user.must_change_password);
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_authenticate("admin", "operator-password", NULL));
}

/* create_user and get_user_by_username round-trip */
void test_create_and_get_user(void) {
    int64_t uid = 0;
    int rc = db_auth_create_user("testuser", "password123", "test@example.com",
                                 USER_ROLE_USER, true, &uid);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_GREATER_THAN(0, uid);

    user_t user;
    rc = db_auth_get_user_by_username("testuser", &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("testuser", user.username);
    TEST_ASSERT_EQUAL_INT(USER_ROLE_USER, user.role);
    TEST_ASSERT_TRUE(user.is_active);
}

/* db_auth_authenticate success */
void test_authenticate_success(void) {
    db_auth_create_user("authuser", "secret", NULL, USER_ROLE_USER, true, NULL);
    int64_t uid = 0;
    int rc = db_auth_authenticate("authuser", "secret", &uid);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_GREATER_THAN(0, uid);
}

/* db_auth_authenticate failure */
void test_authenticate_wrong_password(void) {
    db_auth_create_user("authuser2", "correct", NULL, USER_ROLE_USER, true, NULL);
    int rc = db_auth_authenticate("authuser2", "wrong", NULL);
    TEST_ASSERT_NOT_EQUAL(0, rc);
}

/* db_auth_change_password */
void test_change_password(void) {
    int64_t uid = 0;
    db_auth_create_user("chgpwuser", "oldpass", NULL, USER_ROLE_USER, true, &uid);
    int rc = db_auth_change_password(uid, "newpass");
    TEST_ASSERT_EQUAL_INT(0, rc);

    /* New password works */
    rc = db_auth_authenticate("chgpwuser", "newpass", NULL);
    TEST_ASSERT_EQUAL_INT(0, rc);

    /* Old password fails */
    rc = db_auth_authenticate("chgpwuser", "oldpass", NULL);
    TEST_ASSERT_NOT_EQUAL(0, rc);
}

void test_required_password_change_rejects_default_and_clears_on_success(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user(
        "requiredpw", "oldpass", NULL, USER_ROLE_ADMIN, true, &uid));

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(
        db, "UPDATE users SET must_change_password = 1 WHERE id = ?;",
        -1, &stmt, NULL));
    sqlite3_bind_int64(stmt, 1, uid);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);

    TEST_ASSERT_EQUAL_INT(-3, db_auth_change_password(uid, "admin"));
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(uid, &user));
    TEST_ASSERT_TRUE(user.must_change_password);
    TEST_ASSERT_EQUAL_INT(0, db_auth_authenticate("requiredpw", "oldpass", NULL));

    TEST_ASSERT_EQUAL_INT(0, db_auth_change_password(uid, "replacement1"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(uid, &user));
    TEST_ASSERT_FALSE(user.must_change_password);
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_authenticate("requiredpw", "replacement1", NULL));
}

/* create_session and validate_session */
void test_create_and_validate_session(void) {
    int64_t uid = 0;
    db_auth_create_user("sessuser", "pass", NULL, USER_ROLE_USER, true, &uid);

    char token[128];
    int rc = db_auth_create_session(uid, "127.0.0.1", "TestAgent", 3600,
                                    token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_GREATER_THAN(0, strlen(token));

    int64_t out_uid = 0;
    rc = db_auth_validate_session(token, &out_uid);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(uid, out_uid);
}

void test_validate_session_throttles_tracking_updates(void) {
    int64_t uid = 0;
    db_auth_create_user("trackuser", "pass", NULL, USER_ROLE_USER, true, &uid);

    char token[128];
    int rc = db_auth_create_session(uid, "127.0.0.1", "TestAgent", 3600,
                                    token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(0, rc);

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(db,
                            "SELECT last_activity_at, idle_expires_at FROM sessions WHERE token = ?;",
                            -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    int64_t last_activity_before = sqlite3_column_int64(stmt, 0);
    int64_t idle_expires_before = sqlite3_column_int64(stmt, 1);
    sqlite3_finalize(stmt);

    rc = db_auth_validate_session(token, NULL);
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = sqlite3_prepare_v2(db,
                            "SELECT last_activity_at, idle_expires_at FROM sessions WHERE token = ?;",
                            -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT64(last_activity_before, sqlite3_column_int64(stmt, 0));
    TEST_ASSERT_EQUAL_INT64(idle_expires_before, sqlite3_column_int64(stmt, 1));
    sqlite3_finalize(stmt);
}

void test_validate_session_updates_client_context_when_changed(void) {
    int64_t uid = 0;
    db_auth_create_user("contextuser", "pass", NULL, USER_ROLE_USER, true, &uid);

    char token[128];
    int rc = db_auth_create_session(uid, "127.0.0.1", "TestAgent/1.0", 3600,
                                    token, sizeof(token));
    TEST_ASSERT_EQUAL_INT(0, rc);

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(db,
                            "SELECT last_activity_at, idle_expires_at, ip_address, user_agent FROM sessions WHERE token = ?;",
                            -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    int64_t last_activity_before = sqlite3_column_int64(stmt, 0);
    int64_t idle_expires_before = sqlite3_column_int64(stmt, 1);
    sqlite3_finalize(stmt);

    rc = db_auth_validate_session_with_context(token, NULL, "10.0.0.42", "TestAgent/2.0");
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = sqlite3_prepare_v2(db,
                            "SELECT last_activity_at, idle_expires_at, ip_address, user_agent FROM sessions WHERE token = ?;",
                            -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_text(stmt, 1, token, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT64(last_activity_before, sqlite3_column_int64(stmt, 0));
    TEST_ASSERT_EQUAL_INT64(idle_expires_before, sqlite3_column_int64(stmt, 1));
    TEST_ASSERT_EQUAL_STRING("10.0.0.42", (const char *)sqlite3_column_text(stmt, 2));
    TEST_ASSERT_EQUAL_STRING("TestAgent/2.0", (const char *)sqlite3_column_text(stmt, 3));
    sqlite3_finalize(stmt);
}

/* The request gate reads sessions and users on a private read-only snapshot
 * and only writes session tracking on the shared handle. Those reads must
 * return the committed state promptly while another thread holds a write
 * transaction on the shared handle (a retention DELETE, a bulk import), and
 * must never observe that transaction's uncommitted rows. */
void test_session_and_user_reads_use_committed_snapshot_and_do_not_block(void) {
    int64_t uid = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("snapuser", "pass", NULL,
                                                 USER_ROLE_USER, true, &uid));
    char api_key[64];
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(uid, api_key, sizeof(api_key)));

    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL));

    /* A session created inside the open transaction is invisible to the gate. */
    char token[128];
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(uid, "127.0.0.1", "SnapAgent",
                                                    3600, token, sizeof(token)));
    time_t started = time(NULL);
    int64_t out_uid = 0;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_session(token, &out_uid));

    /* Committed rows stay readable while the writer holds the transaction. */
    user_t user;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(uid, &user));
    TEST_ASSERT_EQUAL_STRING("snapuser", user.username);
    memset(&user, 0, sizeof(user));
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_api_key(api_key, &user));
    TEST_ASSERT_EQUAL_INT64(uid, user.id);
    /* busy_timeout on the read-only connection is 10 s; a reader queued
     * behind the writer would take at least that long. */
    TEST_ASSERT_TRUE(time(NULL) - started < 5);

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_session(token, &out_uid));
    TEST_ASSERT_EQUAL_INT64(uid, out_uid);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(db));
}

/* delete_session invalidates */
void test_delete_session(void) {
    int64_t uid = 0;
    db_auth_create_user("deluser", "pass", NULL, USER_ROLE_USER, true, &uid);

    char token[128];
    db_auth_create_session(uid, NULL, NULL, 3600, token, sizeof(token));

    int rc = db_auth_delete_session(token);
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = db_auth_validate_session(token, NULL);
    TEST_ASSERT_NOT_EQUAL(0, rc);
}

void test_list_sessions_and_trusted_devices(void) {
    int64_t uid = 0;
    db_auth_create_user("deviceuser", "pass", NULL, USER_ROLE_USER, true, &uid);

    char session_token[128];
    int rc = db_auth_create_session(uid, "127.0.0.1", "TestAgent", 3600,
                                    session_token, sizeof(session_token));
    TEST_ASSERT_EQUAL_INT(0, rc);

    session_t sessions[8];
    int session_count = db_auth_list_user_sessions(uid, sessions, 8);
    TEST_ASSERT_GREATER_THAN_INT(0, session_count);
    TEST_ASSERT_EQUAL_INT(uid, sessions[0].user_id);
    TEST_ASSERT_TRUE(sessions[0].last_activity_at >= sessions[0].created_at);
    TEST_ASSERT_TRUE(sessions[0].idle_expires_at <= sessions[0].expires_at);
    TEST_ASSERT_EQUAL_INT(0, db_auth_delete_session_by_id(uid, sessions[0].id));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_delete_session_by_id(uid, sessions[0].id));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_session(session_token, NULL));

    char expired_session_token[128];
    rc = db_auth_create_session(uid, "127.0.0.1", "ExpiredAgent", 3600,
                                expired_session_token, sizeof(expired_session_token));
    TEST_ASSERT_EQUAL_INT(0, rc);

    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    rc = sqlite3_prepare_v2(db,
                            "UPDATE sessions SET expires_at = ?, idle_expires_at = ?, last_activity_at = ? WHERE token = ?;",
                            -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    int64_t expired_at = (int64_t)time(NULL) - 5;
    sqlite3_bind_int64(stmt, 1, expired_at);
    sqlite3_bind_int64(stmt, 2, expired_at);
    sqlite3_bind_int64(stmt, 3, expired_at);
    sqlite3_bind_text(stmt, 4, expired_session_token, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);

    session_count = db_auth_list_user_sessions(uid, sessions, 8);
    TEST_ASSERT_EQUAL_INT(0, session_count);

    char trusted_token[128];
    rc = db_auth_create_trusted_device(uid, "127.0.0.1", "TestAgent", 86400,
                                       trusted_token, sizeof(trusted_token));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_trusted_device(uid, trusted_token));

    trusted_device_t devices[8];
    int device_count = db_auth_list_trusted_devices(uid, devices, 8);
    TEST_ASSERT_GREATER_THAN_INT(0, device_count);
    TEST_ASSERT_EQUAL_INT(uid, devices[0].user_id);

    rc = sqlite3_prepare_v2(db, "SELECT token FROM trusted_devices WHERE id = ?;", -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_int64(stmt, 1, devices[0].id);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *stored_token = (const char *)sqlite3_column_text(stmt, 0);
    TEST_ASSERT_NOT_NULL(stored_token);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(stored_token, trusted_token));
    sqlite3_finalize(stmt);

    rc = db_auth_delete_trusted_device_by_id(uid, devices[0].id);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_NOT_EQUAL(0, db_auth_delete_trusted_device_by_id(uid, devices[0].id));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_trusted_device(uid, trusted_token));

    char expired_trusted_token[128];
    rc = db_auth_create_trusted_device(uid, "127.0.0.1", "ExpiredDevice", 86400,
                                       expired_trusted_token, sizeof(expired_trusted_token));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_trusted_device(uid, expired_trusted_token));

    device_count = db_auth_list_trusted_devices(uid, devices, 8);
    TEST_ASSERT_EQUAL_INT(1, device_count);

    rc = sqlite3_prepare_v2(db, "UPDATE trusted_devices SET expires_at = ? WHERE id = ?;", -1, &stmt, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
    sqlite3_bind_int64(stmt, 1, expired_at);
    sqlite3_bind_int64(stmt, 2, devices[0].id);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
    sqlite3_finalize(stmt);

    device_count = db_auth_list_trusted_devices(uid, devices, 8);
    TEST_ASSERT_EQUAL_INT(0, device_count);
}

/* role name / id conversions */
void test_role_name_conversions(void) {
    TEST_ASSERT_EQUAL_STRING("admin",  db_auth_get_role_name(USER_ROLE_ADMIN));
    TEST_ASSERT_EQUAL_STRING("user",   db_auth_get_role_name(USER_ROLE_USER));
    TEST_ASSERT_EQUAL_STRING("viewer", db_auth_get_role_name(USER_ROLE_VIEWER));

    TEST_ASSERT_EQUAL_INT(USER_ROLE_ADMIN,  db_auth_get_role_id("admin"));
    TEST_ASSERT_EQUAL_INT(USER_ROLE_USER,   db_auth_get_role_id("user"));
    TEST_ASSERT_EQUAL_INT(-1,               db_auth_get_role_id("unknown_role"));
}

/* generate_api_key and get_user_by_api_key */
void test_generate_and_use_api_key(void) {
    int64_t uid = 0;
    db_auth_create_user("apiuser", "pass", NULL, USER_ROLE_API, true, &uid);

    char api_key[64];
    int rc = db_auth_generate_api_key(uid, api_key, sizeof(api_key));
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_GREATER_THAN(0, strlen(api_key));

    user_t found;
    rc = db_auth_get_user_by_api_key(api_key, &found);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("apiuser", found.username);
}

/* TOTP set/get/enable round-trip */
void test_totp_set_get_enable(void) {
    int64_t uid = 0;
    db_auth_create_user("totpuser", "pass", NULL, USER_ROLE_USER, true, &uid);

    int rc = db_auth_set_totp_secret(uid, "JBSWY3DPEHPK3PXP");
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = db_auth_enable_totp(uid, true);
    TEST_ASSERT_EQUAL_INT(0, rc);

    char secret[64];
    bool enabled = false;
    rc = db_auth_get_totp_info(uid, secret, sizeof(secret), &enabled);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_TRUE(enabled);
    TEST_ASSERT_EQUAL_STRING("JBSWY3DPEHPK3PXP", secret);
}

void test_allowed_login_cidrs_validation_and_storage(void) {
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_allowed_login_cidrs(NULL));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_allowed_login_cidrs("  \n  "));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_allowed_login_cidrs("192.0.2.0/24, 2001:db8::/32"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_allowed_login_cidrs("192.0.2.15"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_allowed_login_cidrs("2001:db8::10"));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_allowed_login_cidrs("2001:db8::/129"));

    int64_t uid = 0;
    int rc = db_auth_create_user("cidruser", "password123", NULL, USER_ROLE_USER, true, &uid);
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24, 2001:db8::/32");
    TEST_ASSERT_EQUAL_INT(0, rc);

    user_t user;
    rc = db_auth_get_user_by_id(uid, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_TRUE(user.has_login_cidr_restriction);
    TEST_ASSERT_EQUAL_STRING("192.0.2.0/24\n2001:db8::/32", user.allowed_login_cidrs);

    rc = db_auth_set_allowed_login_cidrs(uid, "192.0.2.15, 2001:db8::10");
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = db_auth_get_user_by_id(uid, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_TRUE(user.has_login_cidr_restriction);
    TEST_ASSERT_EQUAL_STRING("192.0.2.15/32\n2001:db8::10/128", user.allowed_login_cidrs);

    rc = db_auth_set_allowed_login_cidrs(uid, NULL);
    TEST_ASSERT_EQUAL_INT(0, rc);
    rc = db_auth_get_user_by_id(uid, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_FALSE(user.has_login_cidr_restriction);
}

void test_ip_allowed_for_user_matches_cidrs(void) {
    int64_t uid = 0;
    int rc = db_auth_create_user("cidrmatch", "password123", NULL, USER_ROLE_USER, true, &uid);
    TEST_ASSERT_EQUAL_INT(0, rc);

    rc = db_auth_set_allowed_login_cidrs(uid, "192.0.2.0/24\n2001:db8::/32");
    TEST_ASSERT_EQUAL_INT(0, rc);

    user_t user;
    rc = db_auth_get_user_by_id(uid, &user);
    TEST_ASSERT_EQUAL_INT(0, rc);

    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "192.0.2.55"));
    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "2001:db8::1"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, "198.51.100.10"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, "2001:db9::1"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, NULL));
}

void test_ip_allowed_for_user_accepts_comma_separated_cidrs(void) {
    user_t user;
    memset(&user, 0, sizeof(user));
    user.has_login_cidr_restriction = true;
    safe_strcpy(user.allowed_login_cidrs, "127.0.0.1/32, ::1/128",
            sizeof(user.allowed_login_cidrs), 0);

    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "127.0.0.1"));
    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "::1"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, "192.0.2.10"));
}

void test_ip_allowed_for_user_accepts_single_host_ip_entries(void) {
    user_t user;
    memset(&user, 0, sizeof(user));
    user.has_login_cidr_restriction = true;
    safe_strcpy(user.allowed_login_cidrs, "127.0.0.1\n2001:db8::1",
            sizeof(user.allowed_login_cidrs), 0);

    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "127.0.0.1"));
    TEST_ASSERT_TRUE(db_auth_ip_allowed_for_user(&user, "2001:db8::1"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, "127.0.0.2"));
    TEST_ASSERT_FALSE(db_auth_ip_allowed_for_user(&user, "2001:db8::2"));
}

static atomic_bool bootstrap_worker_stop;
static atomic_uint bootstrap_worker_runs;
static int bootstrap_worker_errors;

static void *bootstrap_storage_worker(void *unused) {
    (void)unused;
    while (!atomic_load(&bootstrap_worker_stop)) {
        if (db_storage_lifecycle_reconcile() < 0) bootstrap_worker_errors++;
        if (storage_deletion_process_one() < 0) bootstrap_worker_errors++;
        atomic_fetch_add(&bootstrap_worker_runs, 1);
        struct timespec pause = {.tv_nsec = 1000000};
        nanosleep(&pause, NULL);
    }
    return NULL;
}

static void test_admin_bootstrap_serializes_with_storage_transactions(void) {
    /* Use a configured password so the re-created bootstrap admin can
     * authenticate (fresh installs no longer create a default credential). */
    safe_strcpy(g_config.web_password, "bootstrap-secret", sizeof(g_config.web_password), 0);
    atomic_store(&bootstrap_worker_stop, false);
    atomic_store(&bootstrap_worker_runs, 0);
    bootstrap_worker_errors = 0;
    pthread_t worker;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&worker, NULL, bootstrap_storage_worker, NULL));
    while (!atomic_load(&bootstrap_worker_runs)) {
        struct timespec pause = {.tv_nsec = 1000000};
        nanosleep(&pause, NULL);
    }
    bool succeeded = true;
    for (int attempt = 0; attempt < 12; attempt++) {
        pthread_mutex_lock(get_db_mutex());
        int deleted = sqlite3_exec(get_db_handle(), "DELETE FROM users WHERE username='admin';", NULL, NULL, NULL);
        pthread_mutex_unlock(get_db_mutex());
        if (deleted != SQLITE_OK || db_auth_init() != 0 || db_auth_authenticate("admin", "bootstrap-secret", NULL) != 0) {
            succeeded = false;
            break;
        }
    }
    atomic_store(&bootstrap_worker_stop, true);
    pthread_join(worker, NULL);
    TEST_ASSERT_TRUE(succeeded);
    TEST_ASSERT_EQUAL_INT(0, bootstrap_worker_errors);
    g_config.web_password[0] = '\0';
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(get_db_handle()));
}

static int64_t challenge_user(char token[33]) {
    int64_t user_id;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("challenge", "password", NULL, USER_ROLE_USER, true, &user_id));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_totp_secret(user_id, "JBSWY3DPEHPK3PXP"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_enable_totp(user_id, true));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_mfa_challenge(user_id, "127.0.0.1", "fixture", token, 33));
    return user_id;
}

void test_mfa_challenge_is_not_a_session_and_is_consumed_once(void) {
    char pending[33], session[33];
    int64_t owner = challenge_user(pending), found = 0;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_session(pending, &found));
    session_t sessions[32];
    TEST_ASSERT_EQUAL_INT(0, db_auth_list_user_sessions(owner, sessions, 32));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));
    TEST_ASSERT_EQUAL_INT64(owner, found);
    TEST_ASSERT_NOT_EQUAL(0, db_auth_consume_mfa_challenge(pending, owner + 1));
    TEST_ASSERT_EQUAL_INT(0, db_auth_consume_mfa_challenge(pending, owner));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_consume_mfa_challenge(pending, owner));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(owner, "127.0.0.1", "fixture", 300, session, sizeof(session)));
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_session(session, &found));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(session, &found, "127.0.0.1", "fixture"));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_consume_mfa_challenge(session, owner));
    TEST_ASSERT_EQUAL_INT(1, db_auth_list_user_sessions(owner, sessions, 32));
}

void test_mfa_challenge_attempt_limit_expiry_and_context(void) {
    char pending[33];
    int64_t owner = challenge_user(pending), found = 0;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.2", "fixture"));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "other"));
    for (int attempt = 0; attempt < 5; ++attempt)
        TEST_ASSERT_EQUAL_INT(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));
    TEST_ASSERT_EQUAL_INT64(owner, found);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE sessions SET expires_at=0 WHERE mfa_pending=1;", NULL, NULL, NULL));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_consume_mfa_challenge(pending, owner));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_mfa_challenge(owner, "127.0.0.1", "fixture", pending, sizeof(pending)));
    TEST_ASSERT_EQUAL_INT(0, db_auth_delete_user_sessions(owner));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));
}

void test_missing_mfa_discriminator_fails_closed(void) {
    char pending[33], authenticated[33];
    int64_t owner = challenge_user(pending), found = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(owner, "127.0.0.1", "fixture", 300,
                                                  authenticated, sizeof(authenticated)));
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "ALTER TABLE sessions RENAME COLUMN mfa_pending TO unavailable_pending;", NULL, NULL, NULL));
    int pending_result = db_auth_validate_session(pending, &found);
    int full_result = db_auth_validate_session(authenticated, &found);
    session_t sessions[4];
    int listed = db_auth_list_user_sessions(owner, sessions, 4);
    int restored = sqlite3_exec(db,
        "ALTER TABLE sessions RENAME COLUMN unavailable_pending TO mfa_pending;", NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, restored);
    TEST_ASSERT_NOT_EQUAL(0, pending_result);
    TEST_ASSERT_NOT_EQUAL(0, full_result);
    TEST_ASSERT_EQUAL_INT(-1, listed);
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_session(authenticated, &found));
}

void test_mfa_database_failures_leave_no_partial_credentials_or_transaction(void) {
    char pending[33], rejected[33] = "unchanged";
    int64_t owner = challenge_user(pending), found = 0;
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "CREATE TRIGGER reject_challenge_check BEFORE UPDATE ON sessions "
        "BEGIN SELECT RAISE(ABORT,'fixture update failure'); END;", NULL, NULL, NULL));
    int checked = db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture");
    bool autocommit = sqlite3_get_autocommit(db);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER reject_challenge_check;", NULL, NULL, NULL));
    TEST_ASSERT_NOT_EQUAL(0, checked);
    TEST_ASSERT_TRUE(autocommit);
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_mfa_challenge(pending, &found, "127.0.0.1", "fixture"));

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "CREATE TRIGGER reject_challenge_delete BEFORE DELETE ON sessions "
        "BEGIN SELECT RAISE(ABORT,'fixture delete failure'); END;", NULL, NULL, NULL));
    int consumed = db_auth_consume_mfa_challenge(pending, owner);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER reject_challenge_delete;", NULL, NULL, NULL));
    TEST_ASSERT_NOT_EQUAL(0, consumed);
    TEST_ASSERT_EQUAL_INT(0, db_auth_consume_mfa_challenge(pending, owner));

    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "CREATE TRIGGER reject_challenge_insert BEFORE INSERT ON sessions "
        "BEGIN SELECT RAISE(ABORT,'fixture insert failure'); END;", NULL, NULL, NULL));
    int created = db_auth_create_mfa_challenge(owner, "127.0.0.1", "fixture", rejected, sizeof(rejected));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER reject_challenge_insert;", NULL, NULL, NULL));
    TEST_ASSERT_NOT_EQUAL(0, created);
    TEST_ASSERT_EQUAL_STRING("", rejected);
    session_t sessions[4];
    TEST_ASSERT_EQUAL_INT(0, db_auth_list_user_sessions(owner, sessions, 4));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(db));
}

static char concurrent_challenge[33];
static int64_t concurrent_owner;
static void *consume_challenge(void *argument) {
    int *result = argument;
    *result = db_auth_consume_mfa_challenge(concurrent_challenge, concurrent_owner);
    return NULL;
}
void test_concurrent_mfa_completion_has_exactly_one_winner(void) {
    concurrent_owner = challenge_user(concurrent_challenge);
    int64_t found;
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_mfa_challenge(concurrent_challenge, &found, "127.0.0.1", "fixture"));
    pthread_t threads[2];
    int results[2];
    for (int i = 0; i < 2; ++i)
        TEST_ASSERT_EQUAL_INT(0, pthread_create(&threads[i], NULL, consume_challenge, &results[i]));
    for (int i = 0; i < 2; ++i) pthread_join(threads[i], NULL);
    TEST_ASSERT_EQUAL_INT(1, (results[0] == 0) + (results[1] == 0));
}

static void test_owned_revocation_identifies_cookie_and_preserves_other_credentials(void) {
    int64_t owner;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("revoker", "password", NULL, USER_ROLE_USER, true, &owner));
    char token[33];
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(owner, "127.0.0.1", "fixture", 300, token, sizeof(token)));
    session_t row[1];
    TEST_ASSERT_EQUAL_INT(1, db_auth_list_user_sessions(owner, row, 1));
    bool current = true;
    TEST_ASSERT_EQUAL_INT(1, db_auth_revoke_session(owner + 1, row[0].id, token, &current));
    TEST_ASSERT_FALSE(current);
    TEST_ASSERT_EQUAL_INT(0, db_auth_revoke_session(owner, row[0].id, token, &current));
    TEST_ASSERT_TRUE(current);
    int64_t found;
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_session(token, &found));
    TEST_ASSERT_EQUAL_INT(1, db_auth_revoke_session(owner, row[0].id, token, &current));
    TEST_ASSERT_FALSE(current);

    TEST_ASSERT_EQUAL_INT(0, db_auth_create_trusted_device(owner, "127.0.0.1", "fixture", 300, token, sizeof(token)));
    trusted_device_t device[1];
    TEST_ASSERT_EQUAL_INT(1, db_auth_list_trusted_devices(owner, device, 1));
    TEST_ASSERT_EQUAL_INT(1, db_auth_revoke_trusted_device(owner + 1, device[0].id, token, &current));
    TEST_ASSERT_FALSE(current);
    TEST_ASSERT_EQUAL_INT(0, db_auth_revoke_trusted_device(owner, device[0].id, "another-cookie", &current));
    TEST_ASSERT_FALSE(current);
    TEST_ASSERT_NOT_EQUAL(0, db_auth_validate_trusted_device(owner, token));
}

static void test_revocation_database_error_never_clears_cookie(void) {
    int64_t owner;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("revoker", "password", NULL, USER_ROLE_USER, true, &owner));
    char token[33];
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(owner, "127.0.0.1", "fixture", 300, token, sizeof(token)));
    session_t row[1];
    TEST_ASSERT_EQUAL_INT(1, db_auth_list_user_sessions(owner, row, 1));
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "CREATE TRIGGER block_revoke BEFORE DELETE ON sessions BEGIN SELECT RAISE(ABORT,'fixture'); END;",
        NULL, NULL, NULL));
    bool current = true;
    int revoked = db_auth_revoke_session(owner, row[0].id, token, &current);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER block_revoke;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, revoked);
    TEST_ASSERT_FALSE(current);
    int64_t found;
    TEST_ASSERT_EQUAL_INT(0, db_auth_validate_session(token, &found));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(db));
}

static int64_t security_scalar(int64_t user_id, const char *sql) {
    sqlite3_stmt *stmt=NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,sqlite3_prepare_v2(get_db_handle(),sql,-1,&stmt,NULL));
    sqlite3_bind_int64(stmt,1,user_id);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW,sqlite3_step(stmt));
    int64_t value=sqlite3_column_int64(stmt,0);
    sqlite3_finalize(stmt);return value;
}
static int64_t security_user(bool enabled) {
    security_time=1111111111;
    int64_t id=0;
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_user("security","password123",NULL,USER_ROLE_USER,true,&id));
    TEST_ASSERT_EQUAL_INT(0,db_auth_set_totp_secret(id,"GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"));
    if(enabled) TEST_ASSERT_EQUAL_INT(0,db_auth_enable_totp(id,true));
    return id;
}
static void security_sql(const char *sql) {
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,sqlite3_exec(get_db_handle(),sql,NULL,NULL,NULL));
}
static void test_totp_session_failure_rolls_back_code_and_challenge(void) {
    int64_t id=security_user(true),found;
    char pending[33],session[33],trusted[33];
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_mfa_challenge(id,"127.0.0.1","fixture",pending,sizeof(pending)));
    TEST_ASSERT_EQUAL_INT(0,db_auth_validate_mfa_challenge(pending,&found,"127.0.0.1","fixture"));
    security_sql("CREATE TRIGGER fail_security_insert BEFORE INSERT ON trusted_devices BEGIN SELECT RAISE(ABORT,'fixture'); END");
    int result=db_auth_complete_totp_login(id,"050471",pending,NULL,"127.0.0.1","fixture",300,session,trusted);
    security_sql("DROP TRIGGER fail_security_insert");
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_ERROR,result);
    TEST_ASSERT_EQUAL_STRING("",session);TEST_ASSERT_EQUAL_STRING("",trusted);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(get_db_handle()));
    TEST_ASSERT_EQUAL_INT64(-1,security_scalar(id,"SELECT totp_last_used_step FROM users WHERE id=?"));
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=? AND mfa_pending=1"));
    TEST_ASSERT_EQUAL_INT64(0,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=? AND mfa_pending=0"));
    TEST_ASSERT_EQUAL_INT(0,db_auth_complete_totp_login(id,"050471",pending,NULL,"127.0.0.1","fixture",300,session,trusted));
}
static void test_totp_enable_and_disable_roll_back_when_revocation_fails(void) {
    int64_t id=security_user(false);
    char session[33],trusted[33];
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_session(id,"127.0.0.1","fixture",300,session,sizeof(session)));
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_trusted_device(id,"127.0.0.1","fixture",300,trusted,sizeof(trusted)));
    security_sql("CREATE TRIGGER fail_security_delete BEFORE DELETE ON trusted_devices BEGIN SELECT RAISE(ABORT,'fixture'); END");
    int enabled=db_auth_verify_totp_enrollment(id,"050471",session);
    security_sql("DROP TRIGGER fail_security_delete");
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_ERROR,enabled);
    TEST_ASSERT_EQUAL_INT64(0,security_scalar(id,"SELECT totp_enabled FROM users WHERE id=?"));
    TEST_ASSERT_EQUAL_INT64(-1,security_scalar(id,"SELECT totp_last_used_step FROM users WHERE id=?"));
    TEST_ASSERT_EQUAL_INT(0,db_auth_verify_totp_enrollment(id,"050471",session));
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_session(id,"127.0.0.1","other",300,trusted,sizeof(trusted)));
    security_sql("CREATE TRIGGER fail_security_disable BEFORE DELETE ON sessions BEGIN SELECT RAISE(ABORT,'fixture'); END");
    int disabled=db_auth_disable_totp(id,session);
    security_sql("DROP TRIGGER fail_security_disable");
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_ERROR,disabled);
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT totp_enabled FROM users WHERE id=?"));
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(get_db_handle()));
    TEST_ASSERT_EQUAL_INT(0,db_auth_disable_totp(id,session));
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=?"));
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT totp_secret IS NULL FROM users WHERE id=?"));
}
static void test_password_verification_and_revocation_are_atomic(void) {
    int64_t id=security_user(true);
    char session[33],trusted[33],pending[33];
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_session(id,"127.0.0.1","fixture",300,session,sizeof(session)));
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_trusted_device(id,"127.0.0.1","fixture",300,trusted,sizeof(trusted)));
    TEST_ASSERT_EQUAL_INT(0,db_auth_create_mfa_challenge(id,"127.0.0.1","fixture",pending,sizeof(pending)));
    security_sql("CREATE TRIGGER fail_security_revoke BEFORE DELETE ON trusted_devices BEGIN SELECT RAISE(ABORT,'fixture'); END");
    int result=db_auth_change_password_verified(id,"newpassword123","password123");
    security_sql("DROP TRIGGER fail_security_revoke");
    TEST_ASSERT_EQUAL_INT(-1,result);
    TEST_ASSERT_EQUAL_INT(0,db_auth_verify_password(id,"password123"));
    TEST_ASSERT_EQUAL_INT64(2,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=?"));
    TEST_ASSERT_EQUAL_INT(0,db_auth_change_password_verified(id,"newpassword123","password123"));
    TEST_ASSERT_EQUAL_INT(-4,db_auth_change_password_verified(id,"anotherpassword","password123"));
    TEST_ASSERT_EQUAL_INT64(0,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=?"));
    TEST_ASSERT_EQUAL_INT64(0,security_scalar(id,"SELECT count(*) FROM trusted_devices WHERE user_id=?"));
    TEST_ASSERT_NOT_EQUAL(0,db_auth_create_mfa_challenge_verified(id,"password123","127.0.0.1","fixture",pending,sizeof(pending)));
    TEST_ASSERT_EQUAL_STRING("",pending);
}
typedef struct {int64_t id;char challenge[33];int result;} security_completion_t;
static void *security_complete(void *arg) {
    security_completion_t *request=arg;char session[33],trusted[33];
    request->result=db_auth_complete_totp_login(request->id,"050471",request->challenge,NULL,"127.0.0.1","fixture",300,session,trusted);
    return NULL;
}
static void test_two_challenges_cannot_consume_one_totp_step(void) {
    int64_t id=security_user(true),found;
    security_completion_t requests[2]={{.id=id},{.id=id}};
    pthread_t threads[2];
    for(int i=0;i<2;++i) {
        TEST_ASSERT_EQUAL_INT(0,db_auth_create_mfa_challenge(id,"127.0.0.1","fixture",requests[i].challenge,33));
        TEST_ASSERT_EQUAL_INT(0,db_auth_validate_mfa_challenge(requests[i].challenge,&found,"127.0.0.1","fixture"));
    }
    for(int i=0;i<2;++i) TEST_ASSERT_EQUAL_INT(0,pthread_create(&threads[i],NULL,security_complete,&requests[i]));
    for(int i=0;i<2;++i) pthread_join(threads[i],NULL);
    TEST_ASSERT_EQUAL_INT(1,(requests[0].result==0)+(requests[1].result==0));
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=? AND mfa_pending=0"));
    TEST_ASSERT_EQUAL_INT64(1,security_scalar(id,"SELECT count(*) FROM trusted_devices WHERE user_id=?"));
}
static void test_totp_window_and_replay_survive_database_reopen(void) {
    int64_t id=security_user(true);
    char session[33],trusted[33];
    g_config.login_rate_limit_enabled=true;g_config.login_rate_limit_max_attempts=2;g_config.login_rate_limit_window_seconds=300;
    for(int i=0;i<2;++i) TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_INVALID,
        db_auth_complete_totp_login(id,"000000",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
    shutdown_database();
    TEST_ASSERT_EQUAL_INT(0,init_database_ex(TEST_DB_PATH,DB_INIT_NO_BACKUP));
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_LIMITED,
        db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
    security_sql("UPDATE users SET totp_window_started_at=0");
    TEST_ASSERT_EQUAL_INT(0,db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
    shutdown_database();
    TEST_ASSERT_EQUAL_INT(0,init_database_ex(TEST_DB_PATH,DB_INIT_NO_BACKUP));
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_INVALID,
        db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
}

static void test_missing_replay_column_cannot_issue_credentials(void) {
    int64_t id=security_user(true);
    char session[33],trusted[33];
    security_sql("ALTER TABLE users RENAME COLUMN totp_last_used_step TO hidden_replay_step");
    int result=db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",300,session,trusted);
    security_sql("ALTER TABLE users RENAME COLUMN hidden_replay_step TO totp_last_used_step");
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_ERROR,result);
    TEST_ASSERT_EQUAL_STRING("",session);TEST_ASSERT_EQUAL_STRING("",trusted);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(get_db_handle()));
    TEST_ASSERT_EQUAL_INT64(0,security_scalar(id,"SELECT count(*) FROM sessions WHERE user_id=?"));
}
static void test_disabling_rate_limit_does_not_disable_replay_protection(void) {
    int64_t id=security_user(true);
    char session[33],trusted[33];
    g_config.login_rate_limit_enabled=false;
    for(int i=0;i<6;++i) TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_INVALID,
        db_auth_complete_totp_login(id,"000000",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
    TEST_ASSERT_EQUAL_INT(0,db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
    TEST_ASSERT_EQUAL_INT(DB_AUTH_IDENTITY_INVALID,
        db_auth_complete_totp_login(id,"050471",NULL,"password123","127.0.0.1","fixture",0,session,trusted));
}


static void test_totp_secret_encrypted_at_rest_and_decrypted_on_use(void) {
    const char *hex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    setenv("LIGHTNVR_SECRETS_KEY_HEX", hex, 1);
    security_time = 1111111111;

    /* user A: enrollment round-trip through the encrypted store */
    int64_t ida = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("totp_enc_a", "password123", NULL, USER_ROLE_USER, true, &ida));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_totp_secret(ida, "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"));

    /* at rest the secret is ciphertext */
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(), "SELECT totp_secret FROM users WHERE id=?", -1, &stmt, NULL));
    sqlite3_bind_int64(stmt, 1, ida);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *raw = (const char *)sqlite3_column_text(stmt, 0);
    TEST_ASSERT_TRUE(raw != NULL);
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    TEST_ASSERT_TRUE(strstr(raw, "GEZDGNBVGY") == NULL);
    sqlite3_finalize(stmt);

    /* readback returns the plaintext secret */
    char secret[128] = {0};
    bool enabled = true;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_totp_info(ida, secret, sizeof(secret), &enabled));
    TEST_ASSERT_EQUAL_STRING("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", secret);
    TEST_ASSERT_FALSE(enabled);

    /* the verify path decrypts transparently and accepts the code */
    char session_a[33] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(ida, "127.0.0.1", "fixture", 300, session_a, sizeof(session_a)));
    TEST_ASSERT_EQUAL_INT(0, db_auth_verify_totp_enrollment(ida, "050471", session_a));
    memset(secret, 0, sizeof(secret));
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_totp_info(ida, secret, sizeof(secret), &enabled));
    TEST_ASSERT_EQUAL_STRING("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ", secret);
    TEST_ASSERT_TRUE(enabled);

    /* user B: no key available -> encrypted rows fail closed */
    int64_t idb = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("totp_enc_b", "password123", NULL, USER_ROLE_USER, true, &idb));
    TEST_ASSERT_EQUAL_INT(0, db_auth_set_totp_secret(idb, "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"));
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    /* user A (already enabled): MFA stays enforced, no ciphertext leaked */
    memset(secret, 0, sizeof(secret));
    enabled = false;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_totp_info(ida, secret, sizeof(secret), &enabled));
    TEST_ASSERT_EQUAL_STRING("", secret);
    TEST_ASSERT_TRUE(enabled);
    /* user B: enrollment cannot complete without the key */
    char session_b[33] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(idb, "127.0.0.1", "fixture", 300, session_b, sizeof(session_b)));
    TEST_ASSERT_NOT_EQUAL(0, db_auth_verify_totp_enrollment(idb, "050471", session_b));
    setenv("LIGHTNVR_SECRETS_KEY_HEX", hex, 1);
    /* with the key back, enrollment succeeds */
    TEST_ASSERT_EQUAL_INT(0, db_auth_verify_totp_enrollment(idb, "050471", session_b));

    /* user C: legacy plaintext row (pre-backfill) still verifies with key present */
    int64_t idc = 0;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("totp_enc_c", "password123", NULL, USER_ROLE_USER, true, &idc));
    char upd[128];
    snprintf(upd, sizeof(upd), "UPDATE users SET totp_secret='GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ', totp_setup_expires_at=%lld WHERE id=%lld", (long long)(security_time + 600), (long long)idc);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(), upd, NULL, NULL, NULL));
    char session_c[33] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_session(idc, "127.0.0.1", "fixture", 300, session_c, sizeof(session_c)));
    TEST_ASSERT_EQUAL_INT(0, db_auth_verify_totp_enrollment(idc, "050471", session_c));

    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    security_time = 0;
}

int main(void) {
    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    db_auth_init();

    UNITY_BEGIN();
    RUN_TEST(test_missing_replay_column_cannot_issue_credentials);
    RUN_TEST(test_disabling_rate_limit_does_not_disable_replay_protection);
    RUN_TEST(test_totp_session_failure_rolls_back_code_and_challenge);
    RUN_TEST(test_totp_enable_and_disable_roll_back_when_revocation_fails);
    RUN_TEST(test_password_verification_and_revocation_are_atomic);
    RUN_TEST(test_two_challenges_cannot_consume_one_totp_step);
    RUN_TEST(test_totp_window_and_replay_survive_database_reopen);
    RUN_TEST(test_owned_revocation_identifies_cookie_and_preserves_other_credentials);
    RUN_TEST(test_revocation_database_error_never_clears_cookie);
    RUN_TEST(test_admin_bootstrap_serializes_with_storage_transactions);
    RUN_TEST(test_mfa_challenge_is_not_a_session_and_is_consumed_once);
    RUN_TEST(test_mfa_challenge_attempt_limit_expiry_and_context);
    RUN_TEST(test_concurrent_mfa_completion_has_exactly_one_winner);
    RUN_TEST(test_missing_mfa_discriminator_fails_closed);
    RUN_TEST(test_mfa_database_failures_leave_no_partial_credentials_or_transaction);
    RUN_TEST(test_auth_init_fresh_install_creates_no_admin);
    RUN_TEST(test_auth_init_configured_password_skips_requirement);
    RUN_TEST(test_create_and_get_user);
    RUN_TEST(test_authenticate_success);
    RUN_TEST(test_authenticate_wrong_password);
    RUN_TEST(test_change_password);
    RUN_TEST(test_required_password_change_rejects_default_and_clears_on_success);
    RUN_TEST(test_create_and_validate_session);
    RUN_TEST(test_validate_session_throttles_tracking_updates);
    RUN_TEST(test_validate_session_updates_client_context_when_changed);
    RUN_TEST(test_session_and_user_reads_use_committed_snapshot_and_do_not_block);
    RUN_TEST(test_delete_session);
    RUN_TEST(test_list_sessions_and_trusted_devices);
    RUN_TEST(test_role_name_conversions);
    RUN_TEST(test_generate_and_use_api_key);
    RUN_TEST(test_totp_set_get_enable);
    RUN_TEST(test_totp_secret_encrypted_at_rest_and_decrypted_on_use);
    RUN_TEST(test_allowed_login_cidrs_validation_and_storage);
    RUN_TEST(test_ip_allowed_for_user_matches_cidrs);
    RUN_TEST(test_ip_allowed_for_user_accepts_comma_separated_cidrs);
    RUN_TEST(test_ip_allowed_for_user_accepts_single_host_ip_entries);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
