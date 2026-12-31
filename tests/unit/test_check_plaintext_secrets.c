/**
 * @file test_check_plaintext_secrets.c
 * @brief Layer 2 — scripts/check_plaintext_secrets.sh fixture coverage
 *
 * Verifies the plaintext-secrets scanner exits 0 on an encrypted/clean
 * database, 1 on a database containing plaintext fixtures, and 2 when the
 * database is missing. Skipped when no sqlite3 CLI is available.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"

static char g_root[900];
static char g_script[1100];

static void script_path(void) {
    static int computed = 0;
    if (computed) return;
    char source[600];
    snprintf(source, sizeof(source), "%.500s", __FILE__);
    char *slash = strrchr(source, '/');
    if (!slash) return;
    *slash = '\0';           /* tests/unit */
    slash = strrchr(source, '/');
    if (!slash) return;
    *slash = '\0';           /* tests */
    slash = strrchr(source, '/');
    if (!slash) return;
    *slash = '\0';           /* repo root */
    snprintf(g_root, sizeof(g_root), "%s", source);
    snprintf(g_script, sizeof(g_script), "%s/scripts/check_plaintext_secrets.sh", g_root);
    computed = 1;
}

static void make_fixture(const char *path, int plaintext) {
    unlink(path);
    sqlite3 *db = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_open(path, &db));
    const char *ddl =
        "CREATE TABLE streams (url TEXT, sub_stream_url TEXT, publish_url TEXT,"
        " detection_url TEXT, go2rtc_source_override TEXT, onvif_password TEXT);"
        "CREATE TABLE users (totp_secret TEXT);"
        "CREATE TABLE event_destinations (password TEXT, webhook_secret TEXT);";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, ddl, NULL, NULL, NULL));
    if (plaintext) {
        const char *sql =
            "INSERT INTO streams VALUES ('rtsp://user:pass@host/cam', 'rtsp://h/sub',"
            " 'rtmp://user:pass@rtmp/app', 'rtsp://detect@host/x', 'plain-override', 'plain-pass');"
            "INSERT INTO users VALUES ('JBSWY3DPEHPK3PXP');"
            "INSERT INTO event_destinations VALUES ('mqtt-plain', 'webhook-plain');";
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
    } else {
        const char *sql =
            "INSERT INTO streams VALUES ('enc:v1:AAAA', 'enc:v1:BBBB', 'enc:v1:CCCC',"
            " 'enc:v1:DDDD', 'enc:v1:EEEE', 'enc:v1:FFFF');"
            "INSERT INTO users VALUES ('enc:v1:TOTP'), ('');"
            "INSERT INTO event_destinations VALUES ('enc:v1:MQTT', 'enc:v1:HOOK'), ('', NULL);";
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
    }
    sqlite3_close(db);
}

static int run_scanner(const char *db_path) {
    char cmd[2048];
    snprintf(cmd, sizeof(cmd), "%s '%s' >/dev/null 2>&1", g_script, db_path);
    int rc = system(cmd);
    if (rc < 0) return -1;
    if (WIFEXITED(rc)) return WEXITSTATUS(rc);
    return -1;
}

void setUp(void) {}
void tearDown(void) {}

static void test_clean_database_exits_zero(void) {
    script_path();
    const char *fixture = "/tmp/lightnvr_g2c_clean.db";
    make_fixture(fixture, 0);
    int rc = run_scanner(fixture);
    if (rc == 2) TEST_IGNORE_MESSAGE("sqlite3 CLI not available");
    TEST_ASSERT_EQUAL_INT(0, rc);
    unlink(fixture);
}

static void test_plaintext_database_exits_one(void) {
    script_path();
    const char *fixture = "/tmp/lightnvr_g2c_plaintext.db";
    make_fixture(fixture, 1);
    int rc = run_scanner(fixture);
    if (rc == 2) TEST_IGNORE_MESSAGE("sqlite3 CLI not available");
    TEST_ASSERT_EQUAL_INT(1, rc);
    unlink(fixture);
}

static void test_missing_database_exits_two(void) {
    script_path();
    TEST_ASSERT_EQUAL_INT(2, run_scanner("/tmp/lightnvr_g2c_does_not_exist.db"));
}

int main(void) {
    unlink("/tmp/lightnvr_g2c_clean.db");
    unlink("/tmp/lightnvr_g2c_plaintext.db");
    UNITY_BEGIN();
    RUN_TEST(test_clean_database_exits_zero);
    RUN_TEST(test_plaintext_database_exits_one);
    RUN_TEST(test_missing_database_exits_two);
    int result = UNITY_END();
    unlink("/tmp/lightnvr_g2c_clean.db");
    unlink("/tmp/lightnvr_g2c_plaintext.db");
    return result;
}
