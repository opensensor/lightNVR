/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file test_streams_export.c
 * @brief Layer 2 tests - CSV camera export (T-G7C): defaults, credential
 *        gate, audit rows and CSV injection guard.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "utils/secrets_crypto.h"
#include "web/api_handlers_streams_export.h"
#include "web/request_response.h"
#include "database/db_audit.h"
#include "database/db_auth.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#include "core/config.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_streams_export_test.db"

static bool saved_web_auth;

static void clear_streams(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

/* ===================================================================
 * Export (T-G7C)
 * =================================================================== */

static stream_config_t make_export_stream(const char *name, const char *url,
                                          const char *username,
                                          const char *password,
                                          bool enabled) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, url, sizeof(s.url), 0);
    safe_strcpy(s.codec, "h264", sizeof(s.codec), 0);
    safe_strcpy(s.onvif_username, username ? username : "", sizeof(s.onvif_username), 0);
    safe_strcpy(s.onvif_password, password ? password : "", sizeof(s.onvif_password), 0);
    s.enabled = enabled;
    s.streaming_enabled = true;
    s.width = 1920;
    s.height = 1080;
    s.fps = 25;
    s.priority = 5;
    s.segment_duration = 60;
    s.detection_threshold = 0.5f;
    s.detection_interval = 10;
    s.pre_detection_buffer = 5;
    s.post_detection_buffer = 10;
    s.storage_priority = 5;
    safe_strcpy(s.detection_object_filter, "none", sizeof(s.detection_object_filter), 0);
    return s;
}

static int export_all(bool include_credentials, const char *names_filter,
                      char **out_csv, int *out_rows, bool *out_omitted) {
    size_t max_streams = g_config.max_streams > 0 ? (size_t)g_config.max_streams : 32;
    stream_config_t *streams = calloc(max_streams, sizeof(stream_config_t));
    if (!streams) return -1;
    int count = get_all_stream_configs_readonly(streams, (int)max_streams);
    if (count < 0) {
        free(streams);
        return -1;
    }
    size_t out_len = 0;
    bool omitted = false;
    int rows = -1;
    int rc = streams_export_build_csv(streams, count, include_credentials,
                                      names_filter, out_csv, &out_len,
                                      &rows, &omitted);
    free(streams);
    if (out_rows) *out_rows = rows;
    if (out_omitted) *out_omitted = omitted;
    return rc;
}

static void clear_audit_events(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM audit_events;", NULL, NULL, NULL);
}

void test_export_default_has_empty_credential_cells(void) {
    stream_config_t s = make_export_stream("exportcam", "rtsp://alice:secretpw@cam/main?token=private",
                                           "alice", "secretpw", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    char *csv = NULL;
    int rows = -1;
    TEST_ASSERT_EQUAL_INT(0, export_all(false, NULL, &csv, &rows, NULL));
    TEST_ASSERT_EQUAL_INT(1, rows);
    TEST_ASSERT_NOT_NULL(csv);
    /* Credentials must be absent entirely. */
    TEST_ASSERT_NULL(strstr(csv, "secretpw"));
    TEST_ASSERT_NULL(strstr(csv, "alice"));
    TEST_ASSERT_NULL(strstr(csv, "private"));
    TEST_ASSERT_NOT_NULL(strstr(csv, "rtsp://cam/main"));
    /* Header matches the import template layout. */
    TEST_ASSERT_NOT_NULL(strstr(csv,
        "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n"));
    /* Trailing empty credential cells: ...,"","","1" */
    TEST_ASSERT_NOT_NULL(strstr(csv, "\"\",\"\",\"1\""));
    free(csv);
}

void test_export_include_credentials_returns_plaintext_when_stored_plain(void) {
    stream_config_t s = make_export_stream("plaincred", "rtsp://cam/main",
                                           "bob", "plainpw123", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    char *csv = NULL;
    int rows = -1;
    bool omitted = true;
    TEST_ASSERT_EQUAL_INT(0, export_all(true, NULL, &csv, &rows, &omitted));
    TEST_ASSERT_EQUAL_INT(1, rows);
    TEST_ASSERT_FALSE(omitted);
    TEST_ASSERT_NOT_NULL(strstr(csv, "bob"));
    TEST_ASSERT_NOT_NULL(strstr(csv, "plainpw123"));
    free(csv);
}

void test_export_include_credentials_decrypts_enc_v1(void) {
    const char *key =
        "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key, 1);

    char encrypted[128];
    memset(encrypted, 0, sizeof(encrypted));
    TEST_ASSERT_EQUAL_INT(0,
        secrets_encrypt_string(encrypted, sizeof(encrypted),
                               "topsecret123", "streams.onvif_password"));
    TEST_ASSERT_TRUE(secrets_is_encrypted(encrypted));

    stream_config_t s = make_export_stream("enccam", "rtsp://cam/main",
                                           "carol", encrypted, true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    char *csv = NULL;
    int rows = -1;
    bool omitted = true;
    TEST_ASSERT_EQUAL_INT(0, export_all(true, NULL, &csv, &rows, &omitted));
    TEST_ASSERT_EQUAL_INT(1, rows);
    TEST_ASSERT_FALSE(omitted);
    TEST_ASSERT_NOT_NULL(strstr(csv, "topsecret123"));
    TEST_ASSERT_NULL(strstr(csv, "enc:v1:"));
    free(csv);
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
}

void test_export_include_credentials_without_key_omits_and_notes(void) {
    const char *key =
        "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key, 1);

    char encrypted[128];
    memset(encrypted, 0, sizeof(encrypted));
    TEST_ASSERT_EQUAL_INT(0,
        secrets_encrypt_string(encrypted, sizeof(encrypted),
                               "topsecret123", "streams.onvif_password"));

    stream_config_t s = make_export_stream("lockedcam", "rtsp://cam/main",
                                           "dave", encrypted, true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    /* Simulate a missing/unusable key: env set to an invalid value makes
     * secrets_crypto_available() return 0. */
    setenv("LIGHTNVR_SECRETS_KEY_HEX", "not-a-hex-key", 1);

    char *csv = NULL;
    int rows = -1;
    bool omitted = false;
    TEST_ASSERT_EQUAL_INT(0, export_all(true, NULL, &csv, &rows, &omitted));
    TEST_ASSERT_EQUAL_INT(1, rows);
    TEST_ASSERT_TRUE(omitted);
    TEST_ASSERT_NOT_NULL(strstr(csv, "# credentials_omitted: key unavailable\n"));
    TEST_ASSERT_NULL(strstr(csv, "topsecret123"));
    free(csv);
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
}

void test_export_names_filter_selects_subset(void) {
    stream_config_t a = make_export_stream("filter_a", "rtsp://a/main", NULL, NULL, true);
    stream_config_t b = make_export_stream("filter_b", "rtsp://b/main", NULL, NULL, true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&a));
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&b));

    char *csv = NULL;
    int rows = -1;
    TEST_ASSERT_EQUAL_INT(0, export_all(false, "filter_b", &csv, &rows, NULL));
    TEST_ASSERT_EQUAL_INT(1, rows);
    TEST_ASSERT_NOT_NULL(strstr(csv, "filter_b"));
    TEST_ASSERT_NULL(strstr(csv, "filter_a"));
    free(csv);

    TEST_ASSERT_EQUAL_INT(0, export_all(false, "filter_a,filter_b", &csv, &rows, NULL));
    TEST_ASSERT_EQUAL_INT(2, rows);
    free(csv);
}

void test_export_injection_guard_prefixes_formula_cells(void) {
    stream_config_t s = make_export_stream("injcam",
        "=cmd|'/c/c calc'!A1", NULL, NULL, true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    char *csv = NULL;
    int rows = -1;
    TEST_ASSERT_EQUAL_INT(0, export_all(false, NULL, &csv, &rows, NULL));
    TEST_ASSERT_EQUAL_INT(1, rows);
    /* The default export omits malformed URLs. Raw exports still escape cells. */
    TEST_ASSERT_NULL(strstr(csv, "cmd|"));
    free(csv);
    TEST_ASSERT_EQUAL_INT(0, export_all(true, NULL, &csv, &rows, NULL));
    TEST_ASSERT_NOT_NULL(strstr(csv, "\"'=cmd|"));
    free(csv);
}

void test_export_handler_defaults_and_audits(void) {
    clear_audit_events();
    bool auth_was = g_config.web_auth_enabled;
    g_config.web_auth_enabled = false;

    stream_config_t s = make_export_stream("auditcam", "rtsp://cam/main",
                                           "erin", "topsecret123", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    http_request_t req;
    http_response_t res;
    http_request_init(&req);
    http_response_init(&res);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.method_str, "GET", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/api/streams/export", sizeof(req.path), 0);
    safe_strcpy(req.uri, "/api/streams/export", sizeof(req.uri), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);

    handle_get_streams_export(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    TEST_ASSERT_EQUAL_STRING("text/csv; charset=utf-8", res.content_type);
    bool has_disposition = false;
    for (int i = 0; i < res.num_headers; i++) {
        if (strcmp(res.headers[i].name, "Content-Disposition") == 0 &&
            strstr(res.headers[i].value, "lightnvr-cameras.csv") != NULL) {
            has_disposition = true;
        }
    }
    TEST_ASSERT_TRUE(has_disposition);
    TEST_ASSERT_NULL(strstr(res.body, "topsecret123"));
    TEST_ASSERT_NULL(strstr(res.body, "erin"));
    http_response_free(&res);

    audit_query_t query;
    memset(&query, 0, sizeof(query));
    query.page = 1;
    query.page_size = 10;
    safe_strcpy(query.action, "stream.export", sizeof(query.action), 0);
    audit_page_t page;
    memset(&page, 0, sizeof(page));
    TEST_ASSERT_EQUAL_INT(0, db_audit_query(&query, &page));
    TEST_ASSERT_TRUE(page.total >= 1);
    bool found = false;
    for (int i = 0; i < page.count; i++) {
        if (strcmp(page.events[i].action, "stream.export") == 0 &&
            strstr(page.events[i].details_json,
                   "\"include_credentials\"") != NULL &&
            strstr(page.events[i].details_json, "\"count\":1") != NULL) {
            found = true;
        }
        /* Never log secret material. */
        TEST_ASSERT_NULL(strstr(page.events[i].details_json, "topsecret123"));
    }
    TEST_ASSERT_TRUE(found);
    db_audit_page_free(&page);
    g_config.web_auth_enabled = auth_was;
}

void test_export_handler_credentials_require_admin(void) {
    clear_audit_events();
    bool auth_was = g_config.web_auth_enabled;

    int64_t user_id = 0;
    TEST_ASSERT_EQUAL_INT(0,
        db_auth_create_user("exportuser", "password123", NULL,
                            USER_ROLE_USER, true, &user_id));
    char api_key[128];
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(user_id, api_key,
                                                      sizeof(api_key)));
    g_config.web_auth_enabled = true;

    stream_config_t s = make_export_stream("gatecam", "rtsp://cam/main",
                                           "frank", "gatesecret", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    /* Non-admin with camera.configure may export without credentials... */
    http_request_t req;
    http_response_t res;
    http_request_init(&req);
    http_response_init(&res);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.method_str, "GET", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/api/streams/export", sizeof(req.path), 0);
    safe_strcpy(req.uri, "/api/streams/export", sizeof(req.uri), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.headers[0].name, "X-API-Key", sizeof(req.headers[0].name), 0);
    safe_strcpy(req.headers[0].value, api_key, sizeof(req.headers[0].value), 0);
    req.num_headers = 1;

    handle_get_streams_export(&req, &res);
    TEST_ASSERT_EQUAL_INT(200, res.status_code);
    TEST_ASSERT_NULL(strstr(res.body, "gatesecret"));
    http_response_free(&res);

    /* ...but must be rejected with include_credentials=1. */
    http_request_init(&req);
    http_response_init(&res);
    req.method = HTTP_METHOD_GET;
    safe_strcpy(req.method_str, "GET", sizeof(req.method_str), 0);
    safe_strcpy(req.path, "/api/streams/export", sizeof(req.path), 0);
    safe_strcpy(req.uri, "/api/streams/export?include_credentials=1",
                sizeof(req.uri), 0);
    safe_strcpy(req.query_string, "include_credentials=1",
                sizeof(req.query_string), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    safe_strcpy(req.headers[0].name, "X-API-Key", sizeof(req.headers[0].name), 0);
    safe_strcpy(req.headers[0].value, api_key, sizeof(req.headers[0].value), 0);
    req.num_headers = 1;

    handle_get_streams_export(&req, &res);
    TEST_ASSERT_EQUAL_INT(403, res.status_code);
    http_response_free(&res);

    audit_query_t query;
    memset(&query, 0, sizeof(query));
    query.page = 1;
    query.page_size = 10;
    safe_strcpy(query.action, "stream.export", sizeof(query.action), 0);
    audit_page_t page;
    memset(&page, 0, sizeof(page));
    TEST_ASSERT_EQUAL_INT(0, db_audit_query(&query, &page));
    bool denied_found = false;
    for (int i = 0; i < page.count; i++) {
        if (strcmp(page.events[i].outcome, "denied") == 0 &&
            strstr(page.events[i].details_json,
                   "\"include_credentials\"") != NULL) {
            denied_found = true;
        }
    }
    TEST_ASSERT_TRUE(denied_found);
    db_audit_page_free(&page);

    user_t export_user;
    if (db_auth_get_user_by_username("exportuser", &export_user) == 0) {
        db_auth_delete_user(export_user.id);
    }
    g_config.web_auth_enabled = auth_was;
}


void setUp(void) {
    clear_streams();
    saved_web_auth = g_config.web_auth_enabled;
    g_config.web_auth_enabled = false;
}

void tearDown(void) {
    g_config.web_auth_enabled = saved_web_auth;
}

static const char *migrations_dir_path(void) {
    static char path[900];
    char source[600];
    snprintf(source, sizeof(source), "%.500s", __FILE__);
    char *slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests/unit */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* repo root */
    snprintf(path, sizeof(path), "%s/db/migrations", source);
    return path;
}

int main(void) {
    unlink(TEST_DB_PATH);
    unlink(TEST_DB_PATH "-wal");
    unlink(TEST_DB_PATH "-shm");
    const char *migrations = migrations_dir_path();
    if (migrations) setenv("LIGHTNVR_MIGRATIONS_DIR", migrations, 1);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database() failed\n");
        return 1;
    }
    UNITY_BEGIN();

    RUN_TEST(test_export_default_has_empty_credential_cells);
    RUN_TEST(test_export_include_credentials_returns_plaintext_when_stored_plain);
    RUN_TEST(test_export_include_credentials_decrypts_enc_v1);
    RUN_TEST(test_export_include_credentials_without_key_omits_and_notes);
    RUN_TEST(test_export_names_filter_selects_subset);
    RUN_TEST(test_export_injection_guard_prefixes_formula_cells);
    RUN_TEST(test_export_handler_defaults_and_audits);
    RUN_TEST(test_export_handler_credentials_require_admin);

    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    unlink(TEST_DB_PATH "-wal");
    unlink(TEST_DB_PATH "-shm");
    return result;
}
