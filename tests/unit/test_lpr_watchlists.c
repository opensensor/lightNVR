/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "unity.h"

#include <cjson/cJSON.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/config.h"
#include "core/event_bus.h"
#include "core/event_envelope.h"
#include "core/event_identity.h"
#include "database/db_core.h"
#include "database/db_lpr_reads.h"
#include "database/db_lpr_watchlists.h"
#include "utils/lpr_crypto.h"
#include "utils/strings.h"
#include "web/api_handlers_lpr_watchlists.h"
#include "web/request_response.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_lpr_watchlists.db"

static const char *test_key =
    "000102030405060708090a0b0c0d0e0f"
    "101112131415161718191a1b1c1d1e1f";

typedef struct {
    int calls;
    char types[8][EVENT_TYPE_MAX];
    char subjects[8][EVENT_SUBJECT_MAX];
    char payloads[8][1024];
} capture_t;

static capture_t capture;

static int capture_event(const event_envelope_t *event, void *context) {
    capture_t *c = context;
    if (c->calls >= 8) return 0;
    safe_strcpy(c->types[c->calls], event->type, EVENT_TYPE_MAX, 0);
    safe_strcpy(c->subjects[c->calls], event->subject, EVENT_SUBJECT_MAX, 0);
    char *json = event->data ? cJSON_PrintUnformatted(event->data) : NULL;
    if (json) {
        safe_strcpy(c->payloads[c->calls], json, sizeof(c->payloads[c->calls]), 0);
        free(json);
    } else {
        c->payloads[c->calls][0] = '\0';
    }
    c->calls++;
    return 0;
}

static void reset_capture(void) {
    memset(&capture, 0, sizeof(capture));
}

static void start_bus(void) {
    event_identity_init();
    event_bus_subscribe("watchlist-capture", capture_event, &capture);
    TEST_ASSERT_EQUAL_INT(0, event_bus_init(0, 0));
}

static void stop_bus(void) {
    event_bus_shutdown(false);
    event_bus_unsubscribe("watchlist-capture");
    event_identity_shutdown();
}

void setUp(void) {
    reset_capture();
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM lpr_watchlist_entries;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM lpr_watchlists;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM lpr_reads;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM audit_events;", NULL, NULL, NULL);
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    setenv("LIGHTNVR_LPR_MASTER_KEY_HEX", test_key, 1);
}

void tearDown(void) {
    stop_bus();
}

static const char *CAMERA_UUID = "11111111-1111-4111-8111-111111111111";

static lpr_read_input_t sample_read(const char *plate, int64_t observed_at_ms) {
    lpr_read_input_t input;
    memset(&input, 0, sizeof(input));
    snprintf(input.camera_uuid, sizeof(input.camera_uuid), "%s", CAMERA_UUID);
    snprintf(input.stream_name, sizeof(input.stream_name), "%s", "drive");
    input.observed_at_ms = observed_at_ms;
    snprintf(input.source, sizeof(input.source), "%s", "onvif_profile_m");
    snprintf(input.vendor_topic, sizeof(input.vendor_topic), "%s",
             "tns1:RuleEngine/Recognition/LicensePlate");
    snprintf(input.plate, sizeof(input.plate), "%s", plate);
    return input;
}

static void to_hex(const uint8_t *bytes, size_t size, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < size; i++) {
        out[i * 2] = hex[bytes[i] >> 4];
        out[i * 2 + 1] = hex[bytes[i] & 0x0f];
    }
    out[size * 2] = '\0';
}

static void test_create_list_validation_and_kind_enforced(void) {
    char uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(-1, db_lpr_watchlist_create("", "deny", "tester", uuid));
    TEST_ASSERT_EQUAL_INT(-1,
                          db_lpr_watchlist_create("list", "block", "tester", uuid));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Deny List", "deny",
                                                      "tester", uuid));
    TEST_ASSERT_EQUAL_INT(36, (int)strlen(uuid));

    lpr_watchlist_t lists[4];
    size_t count = 0;
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlists_list(lists, 4, &count));
    TEST_ASSERT_EQUAL_UINT(1, count);
    TEST_ASSERT_EQUAL_STRING("Deny List", lists[0].name);
    TEST_ASSERT_EQUAL_STRING("deny", lists[0].kind);
    TEST_ASSERT_EQUAL_STRING("tester", lists[0].created_by);
    TEST_ASSERT_EQUAL_UINT(0, lists[0].entry_count);
}

static void test_entry_add_roundtrip_and_fingerprint(void) {
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Trip", "allow", "tester",
                                                      list_uuid));
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    char fingerprint[LPR_FINGERPRINT_HEX_SIZE];
    TEST_ASSERT_EQUAL_INT(
        0, db_lpr_watchlist_entry_add(list_uuid, "test-123", "suspect",
                                      entry_uuid, fingerprint));
    TEST_ASSERT_EQUAL_INT(64, (int)strlen(fingerprint));

    /* Fingerprint must equal lpr_crypto_fingerprint of the canonical plate. */
    char canonical[64];
    TEST_ASSERT_EQUAL_INT(7, lpr_canonicalize_plate("test-123", canonical,
                                                    sizeof(canonical)));
    uint8_t digest[LPR_CRYPTO_HMAC_SIZE];
    TEST_ASSERT_EQUAL_INT(0, lpr_crypto_fingerprint(canonical, strlen(canonical),
                                                     digest));
    char expected[LPR_FINGERPRINT_HEX_SIZE];
    to_hex(digest, sizeof(digest), expected);
    TEST_ASSERT_EQUAL_STRING(expected, fingerprint);

    /* Decrypt the stored row and verify the plate round-trips. */
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            db,
            "SELECT plate_nonce, plate_ciphertext, plate_tag, created_at "
            "FROM lpr_watchlist_entries WHERE uuid = ?;",
            -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, entry_uuid, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const uint8_t *nonce = sqlite3_column_blob(stmt, 0);
    const uint8_t *ciphertext = sqlite3_column_blob(stmt, 1);
    const uint8_t *tag = sqlite3_column_blob(stmt, 2);
    int ciphertext_len = sqlite3_column_bytes(stmt, 1);
    int64_t created_at = sqlite3_column_int64(stmt, 3);
    char aad[256];
    snprintf(aad, sizeof(aad), "%s|%lld|lpr_watchlist_entry", list_uuid,
             (long long)created_at);
    char plaintext[64] = {0};
    TEST_ASSERT_EQUAL_INT(0,
                          lpr_crypto_decrypt(ciphertext, (size_t)ciphertext_len,
                                             aad, strlen(aad), nonce, tag,
                                             plaintext, sizeof(plaintext)));
    TEST_ASSERT_EQUAL_STRING("TEST123", plaintext);
    /* The ciphertext blob must not contain the plate. */
    {
        const char *needle = "TEST123";
        bool found = false;
        for (int i = 0; i + 6 < ciphertext_len; i++) {
            if (memcmp(ciphertext + i, needle, 7) == 0) { found = true; break; }
        }
        TEST_ASSERT_FALSE(found);
    }
    sqlite3_finalize(stmt);

    /* Removing the entry returns the same fingerprint and deletes the row. */
    char removed_fingerprint[LPR_FINGERPRINT_HEX_SIZE] = {0};
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_remove(list_uuid, entry_uuid,
                                                           removed_fingerprint));
    TEST_ASSERT_EQUAL_STRING(fingerprint, removed_fingerprint);
    TEST_ASSERT_EQUAL_INT(1,
                          db_lpr_watchlist_entry_remove(list_uuid, entry_uuid,
                                                        NULL));
}

static void test_duplicate_entry_rejected_and_cascade_delete(void) {
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Dup", "deny", "tester",
                                                      list_uuid));
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_add(list_uuid, "TEST123",
                                                        NULL, entry_uuid, NULL));
    TEST_ASSERT_EQUAL_INT(2, db_lpr_watchlist_entry_add(list_uuid, "test 123",
                                                        NULL, entry_uuid, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_delete(list_uuid));
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(),
                           "SELECT COUNT(*) FROM lpr_watchlist_entries;", -1,
                           &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
}

static void test_match_emits_one_event_per_matching_list(void) {
    start_bus();
    char deny_uuid[LPR_WATCHLIST_UUID_SIZE];
    char allow_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("DenyList", "deny",
                                                      "tester", deny_uuid));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("AllowList", "allow",
                                                      "tester", allow_uuid));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_add(deny_uuid, "TEST123",
                                                        NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_add(allow_uuid, "test-123",
                                                        NULL, NULL, NULL));

    lpr_read_input_t input = sample_read("test 123", 1787920496789LL);
    char read_uuid[LPR_READ_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_read_insert(&input, read_uuid));
    TEST_ASSERT_EQUAL_INT(0, event_bus_wait_until_idle(2000));

    TEST_ASSERT_EQUAL_INT(2, capture.calls);
    char expected_subject[EVENT_SUBJECT_MAX];
    snprintf(expected_subject, sizeof(expected_subject), "camera/%s", CAMERA_UUID);
    int deny_seen = 0, allow_seen = 0;
    for (int i = 0; i < capture.calls; i++) {
        TEST_ASSERT_EQUAL_STRING("io.lightnvr.recognition.plate_watchlist_match.v1",
                                 capture.types[i]);
        TEST_ASSERT_EQUAL_STRING(expected_subject, capture.subjects[i]);
        cJSON *data = cJSON_Parse(capture.payloads[i]);
        TEST_ASSERT_NOT_NULL(data);
        /* The plate itself must never appear in the event payload. */
        TEST_ASSERT_NULL(strstr(capture.payloads[i], "TEST123"));
        TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(data, "plate"));
        const cJSON *list_uuid = cJSON_GetObjectItemCaseSensitive(data, "list_uuid");
        const cJSON *read_id = cJSON_GetObjectItemCaseSensitive(data, "read_id");
        const cJSON *camera_uuid = cJSON_GetObjectItemCaseSensitive(data, "camera_uuid");
        const cJSON *kind = cJSON_GetObjectItemCaseSensitive(data, "kind");
        const cJSON *fingerprint = cJSON_GetObjectItemCaseSensitive(data, "fingerprint");
        const cJSON *list_name = cJSON_GetObjectItemCaseSensitive(data, "list_name");
        TEST_ASSERT_NOT_NULL(list_uuid);
        TEST_ASSERT_NOT_NULL(read_id);
        TEST_ASSERT_NOT_NULL(camera_uuid);
        TEST_ASSERT_NOT_NULL(kind);
        TEST_ASSERT_NOT_NULL(fingerprint);
        TEST_ASSERT_NOT_NULL(list_name);
        TEST_ASSERT_EQUAL_STRING(read_uuid, read_id->valuestring);
        TEST_ASSERT_EQUAL_STRING(CAMERA_UUID, camera_uuid->valuestring);
        TEST_ASSERT_EQUAL_INT(64, (int)strlen(fingerprint->valuestring));
        if (strcmp(list_uuid->valuestring, deny_uuid) == 0) {
            deny_seen = 1;
            TEST_ASSERT_EQUAL_STRING("deny", kind->valuestring);
            TEST_ASSERT_EQUAL_STRING("DenyList", list_name->valuestring);
        } else if (strcmp(list_uuid->valuestring, allow_uuid) == 0) {
            allow_seen = 1;
            TEST_ASSERT_EQUAL_STRING("allow", kind->valuestring);
            TEST_ASSERT_EQUAL_STRING("AllowList", list_name->valuestring);
        } else {
            TEST_FAIL_MESSAGE("unexpected list uuid in match event");
        }
        cJSON_Delete(data);
    }
    TEST_ASSERT_EQUAL_INT(1, deny_seen);
    TEST_ASSERT_EQUAL_INT(1, allow_seen);
}

static void test_non_matching_plate_emits_nothing(void) {
    start_bus();
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Nope", "deny",
                                                      "tester", list_uuid));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_add(list_uuid, "ZZZ999",
                                                        NULL, NULL, NULL));
    lpr_read_input_t input = sample_read("TEST123", 1787920496789LL);
    char read_uuid[LPR_READ_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_read_insert(&input, read_uuid));
    TEST_ASSERT_EQUAL_INT(0, event_bus_wait_until_idle(2000));
    TEST_ASSERT_EQUAL_INT(0, capture.calls);
}

static void test_duplicate_read_emits_match_events_once(void) {
    start_bus();
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Dup", "deny",
                                                      "tester", list_uuid));
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_entry_add(list_uuid, "TEST123",
                                                        NULL, NULL, NULL));
    lpr_read_input_t input = sample_read("TEST123", 1787920496789LL);
    TEST_ASSERT_EQUAL_INT(0, db_lpr_read_insert(&input, NULL));
    TEST_ASSERT_EQUAL_INT(1, db_lpr_read_insert(&input, NULL)); /* dedupe */
    TEST_ASSERT_EQUAL_INT(0, event_bus_wait_until_idle(2000));
    TEST_ASSERT_EQUAL_INT(1, capture.calls);
}

static cJSON *call_watchlist_handler(
    void (*handler)(const http_request_t *, http_response_t *),
    http_method_t method, const char *path, const char *body,
    int expected_status) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    request.method = method;
    safe_strcpy(request.method_str,
                method == HTTP_METHOD_DELETE ? "DELETE"
                : method == HTTP_METHOD_POST ? "POST" : "GET",
                sizeof(request.method_str), 0);
    safe_strcpy(request.path, path, sizeof(request.path), 0);
    safe_strcpy(request.uri, path, sizeof(request.uri), 0);
    safe_strcpy(request.client_ip, "127.0.0.1", sizeof(request.client_ip), 0);
    request.body = (void *)body;
    request.body_len = body ? strlen(body) : 0;
    handler(&request, &response);
    TEST_ASSERT_EQUAL_INT(expected_status, response.status_code);
    cJSON *json = cJSON_Parse((const char *)response.body);
    http_response_free(&response);
    return json;
}

static void test_api_watchlist_crud_and_audit(void) {
    char path[256];
    char body[512];

    cJSON *created = call_watchlist_handler(
        handle_post_lpr_watchlists, HTTP_METHOD_POST,
        "/api/lpr/watchlists",
        "{\"name\":\"Driveway\",\"kind\":\"deny\"}", 201);
    TEST_ASSERT_NOT_NULL(created);
    const char *list_uuid =
        cJSON_GetObjectItemCaseSensitive(created, "uuid")->valuestring;
    snprintf(path, sizeof(path), "/api/lpr/watchlists/%s", list_uuid);

    /* Bad kind rejected. */
    cJSON *bad = call_watchlist_handler(
        handle_post_lpr_watchlists, HTTP_METHOD_POST,
        "/api/lpr/watchlists", "{\"name\":\"X\",\"kind\":\"block\"}", 400);
    cJSON_Delete(bad);

    /* Add an entry; response must carry a fingerprint, never the plate. */
    snprintf(body, sizeof(body), "{\"plate\":\"TEST123\",\"label\":\"watch\"}");
    char entries_path[256];
    snprintf(entries_path, sizeof(entries_path), "%.240s/entries", path);
    cJSON *entry = call_watchlist_handler(
        handle_post_lpr_watchlist_entry, HTTP_METHOD_POST,
        entries_path, body, 201);
    TEST_ASSERT_NOT_NULL(entry);
    const char *entry_uuid =
        cJSON_GetObjectItemCaseSensitive(entry, "uuid")->valuestring;
    const char *fingerprint =
        cJSON_GetObjectItemCaseSensitive(entry, "fingerprint")->valuestring;
    TEST_ASSERT_EQUAL_INT(64, (int)strlen(fingerprint));
    char *entry_json = cJSON_PrintUnformatted(entry);
    TEST_ASSERT_NOT_NULL(entry_json);
    TEST_ASSERT_NULL(strstr(entry_json, "TEST123"));
    free(entry_json);

    /* Duplicate entry rejected. */
    cJSON *dup = call_watchlist_handler(
        handle_post_lpr_watchlist_entry, HTTP_METHOD_POST,
        entries_path, "{\"plate\":\"test 123\"}", 409);
    cJSON_Delete(dup);

    /* List shows the entry count. */
    cJSON *lists = call_watchlist_handler(
        handle_get_lpr_watchlists, HTTP_METHOD_GET,
        "/api/lpr/watchlists", NULL, 200);
    cJSON *items = cJSON_GetObjectItemCaseSensitive(lists, "watchlists");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(items));
    cJSON *first = cJSON_GetArrayItem(items, 0);
    TEST_ASSERT_EQUAL_STRING(list_uuid,
        cJSON_GetObjectItemCaseSensitive(first, "uuid")->valuestring);
    TEST_ASSERT_EQUAL_INT(1,
        cJSON_GetObjectItemCaseSensitive(first, "entry_count")->valueint);

    /* Audit trail: fingerprint present, plate absent. */
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(),
                           "SELECT details_json FROM audit_events "
                           "WHERE action='lpr.watchlist.entry_add' "
                           "ORDER BY id DESC LIMIT 1;",
                           -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *details = (const char *)sqlite3_column_text(stmt, 0);
    TEST_ASSERT_NOT_NULL(strstr(details, "fingerprint"));
    TEST_ASSERT_NULL(strstr(details, "TEST123"));
    TEST_ASSERT_NULL(strstr(details, "test 123"));
    sqlite3_finalize(stmt);

    /* Remove the entry. */
    char entry_path[512];
    snprintf(entry_path, sizeof(entry_path), "%s/entries/%s", path, entry_uuid);
    cJSON *removed = call_watchlist_handler(
        handle_delete_lpr_watchlist_entry, HTTP_METHOD_DELETE,
        entry_path, NULL, 200);
    cJSON_Delete(removed);

    /* Delete the list. */
    cJSON *deleted = call_watchlist_handler(
        handle_delete_lpr_watchlist, HTTP_METHOD_DELETE, path, NULL, 200);
    cJSON_Delete(deleted);

    /* List is empty again. */
    cJSON *empty = call_watchlist_handler(
        handle_get_lpr_watchlists, HTTP_METHOD_GET,
        "/api/lpr/watchlists", NULL, 200);
    TEST_ASSERT_EQUAL_INT(
        0, cJSON_GetObjectItemCaseSensitive(empty, "count")->valueint);
    cJSON_Delete(empty);
    cJSON_Delete(lists);
    cJSON_Delete(created);
    cJSON_Delete(entry);
}

static void test_api_authz_denies_demo_viewer(void) {
    g_config.web_auth_enabled = true;
    g_config.demo_mode = true;

    cJSON *denied = call_watchlist_handler(
        handle_get_lpr_watchlists, HTTP_METHOD_GET,
        "/api/lpr/watchlists", NULL, 403);
    cJSON_Delete(denied);
    denied = call_watchlist_handler(
        handle_post_lpr_watchlists, HTTP_METHOD_POST,
        "/api/lpr/watchlists", "{\"name\":\"X\",\"kind\":\"allow\"}", 403);
    cJSON_Delete(denied);
    denied = call_watchlist_handler(
        handle_delete_lpr_watchlist, HTTP_METHOD_DELETE,
        "/api/lpr/watchlists/11111111-1111-4111-8111-111111111111",
        NULL, 403);
    cJSON_Delete(denied);
    denied = call_watchlist_handler(
        handle_post_lpr_watchlist_entry, HTTP_METHOD_POST,
        "/api/lpr/watchlists/11111111-1111-4111-8111-111111111111/entries",
        "{\"plate\":\"TEST123\"}", 403);
    cJSON_Delete(denied);
    denied = call_watchlist_handler(
        handle_delete_lpr_watchlist_entry, HTTP_METHOD_DELETE,
        "/api/lpr/watchlists/11111111-1111-4111-8111-111111111111"
        "/entries/22222222-2222-4222-8222-222222222222",
        NULL, 403);
    cJSON_Delete(denied);

    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
}

static void test_match_fingerprint_is_stable_across_reads(void) {
    start_bus();
    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_watchlist_create("Stable", "deny",
                                                      "tester", list_uuid));
    char fingerprint[LPR_FINGERPRINT_HEX_SIZE];
    TEST_ASSERT_EQUAL_INT(0,
                          db_lpr_watchlist_entry_add(list_uuid, "TEST123",
                                                     NULL, NULL, fingerprint));
    lpr_read_input_t input = sample_read("TEST123", 1787920496789LL);
    char read_uuid[LPR_READ_UUID_SIZE];
    TEST_ASSERT_EQUAL_INT(0, db_lpr_read_insert(&input, read_uuid));
    TEST_ASSERT_EQUAL_INT(0, event_bus_wait_until_idle(2000));
    TEST_ASSERT_EQUAL_INT(1, capture.calls);
    cJSON *data = cJSON_Parse(capture.payloads[0]);
    TEST_ASSERT_NOT_NULL(data);
    TEST_ASSERT_EQUAL_STRING(
        fingerprint,
        cJSON_GetObjectItemCaseSensitive(data, "fingerprint")->valuestring);
    cJSON_Delete(data);
}

int main(void) {
    unlink(TEST_DB_PATH);
    /* Prefer the repository migration dir regardless of the working
     * directory the test is launched from. */
    char migrations_dir[512];
    snprintf(migrations_dir, sizeof(migrations_dir), "%.200s", __FILE__);
    char *slash = strrchr(migrations_dir, '/');
    if (slash) {
        slash[0] = '\0'; /* tests/unit */
        slash = strrchr(migrations_dir, '/');
        if (slash) {
            slash[0] = '\0'; /* tests */
            slash = strrchr(migrations_dir, '/');
            if (slash) slash[0] = '\0'; /* repo root */
        }
    }
    char migrations_path[600];
    snprintf(migrations_path, sizeof(migrations_path), "%s/db/migrations",
             migrations_dir);
    if (access(migrations_path, R_OK) == 0)
        setenv("LIGHTNVR_MIGRATIONS_DIR", migrations_path, 1);
    else if (access("../../db/migrations", R_OK) == 0)
        setenv("LIGHTNVR_MIGRATIONS_DIR", "../../db/migrations", 1);
    else
        setenv("LIGHTNVR_MIGRATIONS_DIR", "./db/migrations", 1);
    setenv("LIGHTNVR_LPR_MASTER_KEY_HEX", test_key, 1);
    if (init_database(TEST_DB_PATH) != 0) return 1;

    UNITY_BEGIN();
    RUN_TEST(test_create_list_validation_and_kind_enforced);
    RUN_TEST(test_entry_add_roundtrip_and_fingerprint);
    RUN_TEST(test_duplicate_entry_rejected_and_cascade_delete);
    RUN_TEST(test_match_emits_one_event_per_matching_list);
    RUN_TEST(test_non_matching_plate_emits_nothing);
    RUN_TEST(test_duplicate_read_emits_match_events_once);
    RUN_TEST(test_match_fingerprint_is_stable_across_reads);
    RUN_TEST(test_api_watchlist_crud_and_audit);
    RUN_TEST(test_api_authz_denies_demo_viewer);
    int result = UNITY_END();

    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
