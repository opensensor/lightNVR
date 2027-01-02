/**
 * @file test_secrets_backfill.c
 * @brief Resumable secrets backfill + backup/restore preflight tests.
 */

#define _POSIX_C_SOURCE 200809L

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include "core/config.h"
#include "database/db_core.h"
#include "database/db_fleet_query.h"
#include "database/db_system_settings.h"
#include "database/db_backup.h"
#include "database/db_secrets_backfill.h"
#include "utils/secrets_crypto.h"
#include "unity.h"

/* Two well-formed 64-hex-char test keys (32 bytes each). */
static const char KEY_A[] = "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
static const char KEY_B[] = "ffeeddccbbaa99887766554433221100ffeeddccbbaa99887766554433221100";

static char root[128];
static char src_db[256];
static char dst_db[256];
static char dst_db2[256];

static void set_key(const char *hex) { setenv("LIGHTNVR_SECRETS_KEY_HEX", hex, 1); }
static void clear_key(void) { unsetenv("LIGHTNVR_SECRETS_KEY_HEX"); }
static void clear_override(void) { unsetenv("LIGHTNVR_RESTORE_WITHOUT_KEY"); }

static void rm_path(const char *path) {
    char extra[512];
    snprintf(extra, sizeof(extra), "%s", path);
    remove(extra);
    snprintf(extra, sizeof(extra), "%s.secrets", path);
    remove(extra);
    snprintf(extra, sizeof(extra), "%s-wal", path);
    remove(extra);
    snprintf(extra, sizeof(extra), "%s-shm", path);
    remove(extra);
}

static void reset_state(void) {
    clear_override();
    set_key(KEY_A);
    load_default_config(&g_config);
    /* Point the config at a key file that cannot exist so "no key" means
     * exactly that, regardless of the host. */
    snprintf(g_config.secrets_key_file, sizeof(g_config.secrets_key_file),
             "%s/nonexistent-secrets.key", root);
    g_config.secrets_decrypt_on_start = false;
    rm_path(src_db);
    rm_path(dst_db);
    rm_path(dst_db2);
}

void setUp(void) {
    snprintf(root, sizeof(root), "/tmp/lightnvr-secrets-test-XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(root));
    snprintf(src_db, sizeof(src_db), "%s/src.sqlite", root);
    snprintf(dst_db, sizeof(dst_db), "%s/dst.sqlite", root);
    snprintf(dst_db2, sizeof(dst_db2), "%s/dst2.sqlite", root);
    reset_state();
}

void tearDown(void) {
    shutdown_database();
    rm_path(src_db);
    rm_path(dst_db);
    rm_path(dst_db2);
    rmdir(root);
    clear_key();
    clear_override();
}

static void seed_plaintext(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_NOT_NULL(db);
    const char *sql =
        "INSERT INTO streams(name, url, sub_stream_url, publish_url, detection_url,"
        "                    go2rtc_source_override, onvif_password, camera_uuid)"
        " VALUES ('cam-test', 'rtsp://example/main', 'rtsp://example/sub',"
        "         'rtsp://example/pub', 'http://example/detect',"
        "         'rtsp://example/go2rtc', 'onvif-secret', '10000000-0000-4000-8000-000000000001');";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
    sql = "INSERT INTO users(username, password_hash, salt, role, totp_secret)"
          " VALUES ('tester', 'hash', 'salty', 'admin', 'TOTPSECRET123');";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
    sql = "INSERT INTO event_destinations(uuid, name, destination_type, broker_host,"
          "                               broker_port, client_id, topic_template, password)"
          " VALUES ('11111111-2222-3333-4444-555555555555', 'test-dest', 'mqtt',"
          "         'mqtt.example.com', 8883, 'client-1', 'events/{type}', 'destination-secret');";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
}

static int column_text_is_sentinel(sqlite3 *db, const char *sql, char *out, size_t out_len) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    int rc = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *v = (const char *)sqlite3_column_text(stmt, 0);
        const char *s = v ? v : "";
        if (out && out_len > 0) snprintf(out, out_len, "%s", s);
        rc = strncmp(s, "enc:v1:", 7) == 0 ? 1 : 0;
    }
    sqlite3_finalize(stmt);
    return rc;
}

static void assert_all_encrypted(sqlite3 *db) {
    const char *cols[] = {
        "SELECT url FROM streams WHERE name='cam-test'",
        "SELECT sub_stream_url FROM streams WHERE name='cam-test'",
        "SELECT publish_url FROM streams WHERE name='cam-test'",
        "SELECT detection_url FROM streams WHERE name='cam-test'",
        "SELECT go2rtc_source_override FROM streams WHERE name='cam-test'",
        "SELECT onvif_password FROM streams WHERE name='cam-test'",
        "SELECT totp_secret FROM users WHERE username='tester'",
        "SELECT password FROM event_destinations WHERE name='test-dest'",
    };
    for (size_t i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
        TEST_ASSERT_EQUAL_INT(1, column_text_is_sentinel(db, cols[i], NULL, 0));
    }
}

static void assert_decrypts(sqlite3 *db) {
    const char *cases[][3] = {
        { "SELECT url FROM streams WHERE name='cam-test'", "streams.url", "rtsp://example/main" },
        { "SELECT sub_stream_url FROM streams WHERE name='cam-test'", "streams.sub_stream_url", "rtsp://example/sub" },
        { "SELECT publish_url FROM streams WHERE name='cam-test'", "streams.publish_url", "rtsp://example/pub" },
        { "SELECT detection_url FROM streams WHERE name='cam-test'", "streams.detection_url", "http://example/detect" },
        { "SELECT go2rtc_source_override FROM streams WHERE name='cam-test'", "streams.go2rtc_source_override", "rtsp://example/go2rtc" },
        { "SELECT onvif_password FROM streams WHERE name='cam-test'", "streams.onvif_password", "onvif-secret" },
        { "SELECT totp_secret FROM users WHERE username='tester'", "users.totp_secret", "TOTPSECRET123" },
        { "SELECT password FROM event_destinations WHERE name='test-dest'", "event_destinations.password", "destination-secret" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db, cases[i][0], -1, &stmt, NULL));
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        const char *enc = (const char *)sqlite3_column_text(stmt, 0);
        char plain[512];
        TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(plain, sizeof(plain), enc, cases[i][1]));
        TEST_ASSERT_EQUAL_STRING(cases[i][2], plain);
        memset(plain, 0, sizeof(plain));
        sqlite3_finalize(stmt);
    }
}

static void open_fresh_db(void) {
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(src_db, DB_INIT_NO_BACKUP));
}

static void test_backfill_encrypts_and_is_idempotent(void) {
    open_fresh_db();
    seed_plaintext();

    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());

    sqlite3 *db = get_db_handle();
    assert_all_encrypted(db);
    assert_decrypts(db);

    char marker[512] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_backfill_version", marker, sizeof(marker)));
    TEST_ASSERT_NOT_NULL(strstr(marker, "\"complete\":true"));
    char blocked[8] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_backfill_blocked", blocked, sizeof(blocked)));
    TEST_ASSERT_EQUAL_STRING("0", blocked);

    /* Snapshot encrypted values, re-run, verify byte-identical (idempotent). */
    char before[8][512];
    const char *cols[] = {
        "SELECT url FROM streams WHERE name='cam-test'",
        "SELECT sub_stream_url FROM streams WHERE name='cam-test'",
        "SELECT publish_url FROM streams WHERE name='cam-test'",
        "SELECT detection_url FROM streams WHERE name='cam-test'",
        "SELECT go2rtc_source_override FROM streams WHERE name='cam-test'",
        "SELECT onvif_password FROM streams WHERE name='cam-test'",
        "SELECT totp_secret FROM users WHERE username='tester'",
        "SELECT password FROM event_destinations WHERE name='test-dest'",
    };
    for (int i = 0; i < 8; i++) {
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db, cols[i], -1, &stmt, NULL));
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        snprintf(before[i], sizeof(before[i]), "%s", (const char *)sqlite3_column_text(stmt, 0));
        sqlite3_finalize(stmt);
    }
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    for (int i = 0; i < 8; i++) {
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db, cols[i], -1, &stmt, NULL));
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        TEST_ASSERT_EQUAL_STRING(before[i], (const char *)sqlite3_column_text(stmt, 0));
        sqlite3_finalize(stmt);
    }

    shutdown_database();
}

static void test_backfill_revisits_rewritten_rows(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "UPDATE streams SET url='rtsp://example/main';", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    assert_all_encrypted(db);
    assert_decrypts(db);
    db_secrets_scan_result_t scan;
    TEST_ASSERT_EQUAL_INT(0, db_secrets_scan_file(src_db, &scan));
    TEST_ASSERT_EQUAL_INT(0, scan.plaintext_count);
}

static void test_backfill_resumes_after_partial_batch(void) {
    open_fresh_db();
    sqlite3 *db = get_db_handle();

    /* Seed 5 stream rows; manually encrypt the first two and plant a marker
     * as if the first batch had committed but the process died before the
     * rest ran. */
    const char *plaintexts[] = {"rtsp://a/1", "rtsp://a/2", "rtsp://a/3", "rtsp://a/4", "rtsp://a/5"};
    long rowids[5];
    for (int i = 0; i < 5; i++) {
        char sql[256];
        snprintf(sql, sizeof(sql),
                 "INSERT INTO streams(name, url, camera_uuid) VALUES ('resume-%d', '%s', '10000000-0000-4000-8000-%012x');", i, plaintexts[i], i + 2);
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK,
            sqlite3_prepare_v2(db, "SELECT rowid FROM streams WHERE name = ?;", -1, &stmt, NULL));
        char name[32];
        snprintf(name, sizeof(name), "resume-%d", i);
        sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        rowids[i] = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
    }
    for (int i = 0; i < 2; i++) {
        char enc[512];
        TEST_ASSERT_EQUAL_INT(0, secrets_encrypt_string(enc, sizeof(enc), plaintexts[i], "streams.url"));
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK,
            sqlite3_prepare_v2(db, "UPDATE streams SET url = ? WHERE rowid = ?;", -1, &stmt, NULL));
        sqlite3_bind_text(stmt, 1, enc, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)rowids[i]);
        TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(stmt));
        sqlite3_finalize(stmt);
    }
    char marker[256];
    snprintf(marker, sizeof(marker), "{\"complete\":false,\"targets\":{\"streams.url\":%lld}}", (long long)rowids[1]);
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("secrets_backfill_version", marker));

    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());

    for (int i = 0; i < 5; i++) {
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK,
            sqlite3_prepare_v2(db, "SELECT url FROM streams WHERE rowid = ?;", -1, &stmt, NULL));
        sqlite3_bind_int64(stmt, 1, (sqlite3_int64)rowids[i]);
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        const char *value = (const char *)sqlite3_column_text(stmt, 0);
        TEST_ASSERT_TRUE(strncmp(value, "enc:v1:", 7) == 0);
        char dec[512];
        TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(dec, sizeof(dec), value, "streams.url"));
        TEST_ASSERT_EQUAL_STRING(plaintexts[i], dec);
        sqlite3_finalize(stmt);
    }
    shutdown_database();
}

static void test_fleet_address_survives_long_encrypted_url(void) {
    open_fresh_db();
    seed_plaintext();
    /* The URL fits stream_config_t, but its encrypted representation does not. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "UPDATE streams SET url='rtsp://example/' || hex(zeroblob(230));",
        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    fleet_camera_t camera;
    TEST_ASSERT_EQUAL_INT(0, db_fleet_camera_find_by_name("cam-test", &camera));
    TEST_ASSERT_EQUAL_STRING("rtsp://example", camera.address);
}

static void test_scan_distinguishes_legacy_schema_from_invalid_database(void) {
    sqlite3 *legacy = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_open(src_db, &legacy));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(legacy,
        "CREATE TABLE streams(url TEXT); INSERT INTO streams VALUES('rtsp://example');",
        NULL, NULL, NULL));
    sqlite3_close(legacy);
    db_secrets_scan_result_t scan;
    TEST_ASSERT_EQUAL_INT(0, db_secrets_scan_file(src_db, &scan));
    TEST_ASSERT_EQUAL_INT(1, scan.plaintext_count);
    FILE *invalid = fopen(dst_db, "w");
    TEST_ASSERT_NOT_NULL(invalid);
    fputs("This is not a SQLite database.", invalid);
    fclose(invalid);
    TEST_ASSERT_EQUAL_INT(-1, db_secrets_scan_file(dst_db, &scan));
}

static void test_backfill_retries_ignored_update(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "UPDATE streams SET url='rtsp://example/main';"
        "CREATE TEMP TRIGGER skip_url BEFORE UPDATE OF url ON streams "
        "BEGIN SELECT RAISE(IGNORE); END;", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(-1, db_secrets_backfill_run_startup());
    char marker[512];
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_backfill_version", marker, sizeof(marker)));
    TEST_ASSERT_NOT_NULL(strstr(marker, "\"complete\":false"));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "DROP TRIGGER skip_url", NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    assert_all_encrypted(db);
}

static void test_backfill_large_batch(void) {
    open_fresh_db();
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "BEGIN;", NULL, NULL, NULL));
    for (int i = 0; i < 450; i++) {
        char sql[256];
        snprintf(sql, sizeof(sql),
                 "INSERT INTO streams(name, url, camera_uuid) VALUES ('bulk-%d', 'rtsp://bulk/%d', '20000000-0000-4000-8000-%012x');", i, i, i);
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, "COMMIT;", NULL, NULL, NULL));

    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, "SELECT count(*) FROM streams WHERE substr(url,1,7) != 'enc:v1:';", -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
    shutdown_database();
}

static void test_backfill_blocked_without_key(void) {
    clear_key();
    open_fresh_db();
    seed_plaintext();

    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());

    sqlite3 *db = get_db_handle();
    char value[512];
    TEST_ASSERT_EQUAL_INT(0, column_text_is_sentinel(db,
        "SELECT url FROM streams WHERE name='cam-test'", value, sizeof(value)));
    TEST_ASSERT_EQUAL_STRING("rtsp://example/main", value);

    char blocked[8] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_backfill_blocked", blocked, sizeof(blocked)));
    TEST_ASSERT_EQUAL_STRING("1", blocked);
    shutdown_database();

    /* Provide the key: re-run should encrypt and clear the block. */
    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(src_db, DB_INIT_NO_BACKUP));
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(1, column_text_is_sentinel(db,
        "SELECT url FROM streams WHERE name='cam-test'", value, sizeof(value)));
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_backfill_blocked", blocked, sizeof(blocked)));
    TEST_ASSERT_EQUAL_STRING("0", blocked);
    shutdown_database();
}

static void test_backup_refuses_without_key_and_writes_sidecar(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    shutdown_database();

    /* No key available: backup must be refused; no file created. */
    clear_key();
    TEST_ASSERT_EQUAL_INT(-1, backup_database(src_db, dst_db, false));
    TEST_ASSERT_EQUAL_INT(-1, access(dst_db, F_OK));

    /* With the key: backup succeeds and a .secrets sidecar appears. */
    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, backup_database(src_db, dst_db, false));
    TEST_ASSERT_EQUAL_INT(0, access(dst_db, F_OK));
    char sidecar[512];
    snprintf(sidecar, sizeof(sidecar), "%s.secrets", dst_db);
    TEST_ASSERT_EQUAL_INT(0, access(sidecar, F_OK));
    FILE *f = fopen(sidecar, "r");
    TEST_ASSERT_NOT_NULL(f);
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"created\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"key_fingerprint\":\""));
    TEST_ASSERT_NOT_NULL(strstr(buf, "streams.url"));
    /* Fingerprint must match the actual key. */
    uint8_t fp[SECRETS_CRYPTO_FINGERPRINT_SIZE];
    TEST_ASSERT_EQUAL_INT(0, secrets_crypto_key_fingerprint(fp, sizeof(fp)));
    char fp_hex[65];
    for (int i = 0; i < 32; i++) snprintf(fp_hex + i * 2, 3, "%02x", fp[i]);
    TEST_ASSERT_NOT_NULL(strstr(buf, fp_hex));
}

static void test_restore_fingerprint_mismatch_refuses(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    shutdown_database();

    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, backup_database(src_db, dst_db, false));

    /* Wrong key: fingerprint mismatch -> refuse, target not created. */
    set_key(KEY_B);
    clear_override();
    TEST_ASSERT_EQUAL_INT(-1, restore_database_from_backup(dst_db, dst_db2));
    TEST_ASSERT_EQUAL_INT(-1, access(dst_db2, F_OK));

    /* Correct key: restore succeeds and secrets remain decryptable. */
    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, restore_database_from_backup(dst_db, dst_db2));
    TEST_ASSERT_EQUAL_INT(0, access(dst_db2, F_OK));
    sqlite3 *db = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_open_v2(dst_db2, &db, SQLITE_OPEN_READONLY, NULL));
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db,
        "SELECT totp_secret FROM users WHERE username='tester';", -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *enc = (const char *)sqlite3_column_text(stmt, 0);
    TEST_ASSERT_TRUE(strncmp(enc, "enc:v1:", 7) == 0);
    char plain[256];
    TEST_ASSERT_EQUAL_INT(0, secrets_decrypt_string(plain, sizeof(plain), enc, "users.totp_secret"));
    TEST_ASSERT_EQUAL_STRING("TOTPSECRET123", plain);
    sqlite3_finalize(stmt);
    sqlite3_close(db);

    /* No key at all: refuse (sidecar present). */
    rm_path(dst_db2);
    clear_key();
    clear_override();
    TEST_ASSERT_EQUAL_INT(-1, restore_database_from_backup(dst_db, dst_db2));
    TEST_ASSERT_EQUAL_INT(-1, access(dst_db2, F_OK));

    /* Operator override: proceed knowingly. */
    setenv("LIGHTNVR_RESTORE_WITHOUT_KEY", "1", 1);
    TEST_ASSERT_EQUAL_INT(0, restore_database_from_backup(dst_db, dst_db2));
    clear_override();
}

static void test_restore_without_sidecar_and_key(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    shutdown_database();
    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, backup_database(src_db, dst_db, false));
    /* Drop the sidecar to exercise the legacy path. */
    char sidecar[512];
    snprintf(sidecar, sizeof(sidecar), "%s.secrets", dst_db);
    TEST_ASSERT_EQUAL_INT(0, remove(sidecar));

    /* No key, no sidecar, encrypted values present: refuse. */
    clear_key();
    clear_override();
    TEST_ASSERT_EQUAL_INT(-1, restore_database_from_backup(dst_db, dst_db2));
    TEST_ASSERT_EQUAL_INT(-1, access(dst_db2, F_OK));

    /* Key present: proceed. */
    set_key(KEY_A);
    TEST_ASSERT_EQUAL_INT(0, restore_database_from_backup(dst_db, dst_db2));
    clear_key();
}

static void test_restore_plaintext_backup_without_key(void) {
    /* A backup of a DB with no enc:v1: values must restore fine without a key. */
    open_fresh_db();
    seed_plaintext(); /* NOT encrypted yet */
    shutdown_database();
    clear_key();
    TEST_ASSERT_EQUAL_INT(0, backup_database(src_db, dst_db, false));
    char sidecar[512];
    snprintf(sidecar, sizeof(sidecar), "%s.secrets", dst_db);
    /* Plaintext backup with no key: no sidecar is written, so restore
     * proceeds without a key. */
    TEST_ASSERT_EQUAL_INT(-1, access(sidecar, F_OK));
    TEST_ASSERT_EQUAL_INT(0, restore_database_from_backup(dst_db, dst_db2));
}

static void test_downgrade_roundtrip(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());

    sqlite3 *db = get_db_handle();
    assert_all_encrypted(db);

    g_config.secrets_decrypt_on_start = true;
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());

    const char *cols[] = {
        "SELECT url FROM streams WHERE name='cam-test'",
        "SELECT onvif_password FROM streams WHERE name='cam-test'",
        "SELECT totp_secret FROM users WHERE username='tester'",
        "SELECT password FROM event_destinations WHERE name='test-dest'",
    };
    const char *expected[] = {
        "rtsp://example/main", "onvif-secret", "TOTPSECRET123", "destination-secret",
    };
    for (size_t i = 0; i < sizeof(cols) / sizeof(cols[0]); i++) {
        sqlite3_stmt *stmt = NULL;
        TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db, cols[i], -1, &stmt, NULL));
        TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
        TEST_ASSERT_EQUAL_STRING(expected[i], (const char *)sqlite3_column_text(stmt, 0));
        sqlite3_finalize(stmt);
    }
    char marker[16] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting("secrets_decrypt_done", marker, sizeof(marker)));
    TEST_ASSERT_EQUAL_STRING("1", marker);
    g_config.secrets_decrypt_on_start = false;
    shutdown_database();
}

static void test_downgrade_without_key_fails_closed(void) {
    open_fresh_db();
    seed_plaintext();
    TEST_ASSERT_EQUAL_INT(0, db_secrets_backfill_run_startup());
    shutdown_database();

    clear_key();
    g_config.secrets_decrypt_on_start = true;
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(src_db, DB_INIT_NO_BACKUP)); /* reopen; same file, already encrypted */
    TEST_ASSERT_EQUAL_INT(-1, db_secrets_backfill_run_startup());
    sqlite3 *db = get_db_handle();
    assert_all_encrypted(db);
    g_config.secrets_decrypt_on_start = false;
    shutdown_database();
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_backfill_encrypts_and_is_idempotent);
    RUN_TEST(test_backfill_resumes_after_partial_batch);
    RUN_TEST(test_backfill_revisits_rewritten_rows);
    RUN_TEST(test_fleet_address_survives_long_encrypted_url);
    RUN_TEST(test_scan_distinguishes_legacy_schema_from_invalid_database);
    RUN_TEST(test_backfill_retries_ignored_update);
    RUN_TEST(test_backfill_large_batch);
    RUN_TEST(test_backfill_blocked_without_key);
    RUN_TEST(test_backup_refuses_without_key_and_writes_sidecar);
    RUN_TEST(test_restore_fingerprint_mismatch_refuses);
    RUN_TEST(test_restore_without_sidecar_and_key);
    RUN_TEST(test_restore_plaintext_backup_without_key);
    RUN_TEST(test_downgrade_roundtrip);
    RUN_TEST(test_downgrade_without_key_fails_closed);
    return UNITY_END();
}
