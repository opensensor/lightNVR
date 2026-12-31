/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Unit tests for the G12B Home Assistant command path: scoped-token
 * authorization, payload validation, stream resolution, the audit trail and
 * the per-stream state publish. Uses a real SQLite database in /tmp and a
 * --wrap=mqtt_publish_raw capture instead of a broker.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sqlite3.h>
#include <cjson/cJSON.h>

#include "unity.h"

#include "core/authorization.h"
#include "core/config.h"
#include "core/ha_command.h"
#include "database/db_api_tokens.h"
#include "database/db_auth.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "database/db_system_settings.h"
#include "utils/strings.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_ha_command.db"

static char published_topic[512];
static char published_payload[1024];
static int publish_calls;

int __wrap_mqtt_publish_raw(const char *topic, const char *payload,
                            bool retain) {
    (void)retain;
    publish_calls++;
    if (topic) {
        safe_strcpy(published_topic, topic, sizeof(published_topic), 0);
    } else {
        published_topic[0] = '\0';
    }
    if (payload) {
        safe_strcpy(published_payload, payload, sizeof(published_payload), 0);
    } else {
        published_payload[0] = '\0';
    }
    return 0;
}

static int64_t admin_id;
static char admin_uuid_cache[CAMERA_UUID_STRING_SIZE];

static void create_admin(void) {
    memset(&admin_uuid_cache, 0, sizeof(admin_uuid_cache));
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("hacmd-admin", "password123",
                                                 NULL, USER_ROLE_ADMIN,
                                                 true, &admin_id));
}

static void create_stream(const char *name) {
    stream_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    safe_strcpy(cfg.name, name, sizeof(cfg.name), 0);
    safe_strcpy(cfg.url, "rtsp://127.0.0.1:9/stream", sizeof(cfg.url), 0);
    safe_strcpy(cfg.codec, "h264", sizeof(cfg.codec), 0);
    cfg.enabled = true;
    cfg.streaming_enabled = true;
    cfg.record = false;
    cfg.detection_based_recording = false;
    cfg.ptz_enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&cfg));
}

static void create_scoped_token(uint64_t mask) {
    api_token_create_t input;
    memset(&input, 0, sizeof(input));
    input.user_id = admin_id;
    input.created_by_user_id = admin_id;
    input.description = "home-assistant";
    input.action_mask = mask;
    input.scope_type = "all";
    input.selector_json = NULL;
    input.expires_at = (int64_t)time(NULL) + 3600;

    api_token_t token;
    char secret[API_TOKEN_SECRET_MAX];
    TEST_ASSERT_EQUAL_INT(DB_API_TOKEN_OK,
                          db_api_token_create(&input, &token, secret));
    TEST_ASSERT_EQUAL_INT(0,
        db_set_system_setting("ha_command_token_uuid", token.uuid));
    TEST_ASSERT_EQUAL_INT(0,
        db_set_system_setting("ha_commands_enabled", "1"));
    safe_strcpy(admin_uuid_cache, token.uuid, sizeof(admin_uuid_cache), 0);
}

static int read_stream_flag(const char *name, bool *record, bool *detection) {
    stream_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    if (get_stream_config_by_name(name, &cfg) != 0) return -1;
    if (record) *record = cfg.record;
    if (detection) *detection = cfg.detection_based_recording;
    return 0;
}

static int audit_count(const char *outcome, const char *operation) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT COUNT(*) FROM audit_events WHERE action='ha.command' "
        "AND outcome=? AND details_json LIKE ?;";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, outcome, -1, SQLITE_TRANSIENT);
    char needle[128];
    snprintf(needle, sizeof(needle), "%%\"operation\":\"%s\"%%", operation);
    sqlite3_bind_text(stmt, 2, needle, -1, SQLITE_TRANSIENT);
    int count = -1;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        count = sqlite3_column_int(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return count;
}

static bool audit_details_contain(const char *outcome, const char *needle) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    const char *sql =
        "SELECT 1 FROM audit_events WHERE action='ha.command' "
        "AND outcome=? AND details_json LIKE ? LIMIT 1;";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, outcome, -1, SQLITE_TRANSIENT);
    char pattern[256];
    snprintf(pattern, sizeof(pattern), "%%%s%%", needle);
    sqlite3_bind_text(stmt, 2, pattern, -1, SQLITE_TRANSIENT);
    int found = sqlite3_step(stmt) == SQLITE_ROW ? 1 : 0;
    sqlite3_finalize(stmt);
    return found != 0;
}

void setUp(void) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db,
        "DELETE FROM audit_events;"
        "DELETE FROM authz_api_tokens;"
        "DELETE FROM authz_grants;"
        "DELETE FROM streams;"
        "DELETE FROM users;"
        "DELETE FROM system_settings WHERE key IN "
        "('ha_commands_enabled','ha_command_token_uuid');",
        NULL, NULL, NULL));
    publish_calls = 0;
    published_topic[0] = '\0';
    published_payload[0] = '\0';
    safe_strcpy(g_config.mqtt_topic_prefix, "lightnvr",
                sizeof(g_config.mqtt_topic_prefix), 0);
    g_config.max_streams = 16;
    create_admin();
    create_stream("Front Door");
}

void tearDown(void) {}

static void send(const char *topic, const char *payload) {
    size_t len = payload ? strlen(payload) : 0;
    TEST_ASSERT_TRUE(ha_command_handle_message(topic, payload, len));
}

void test_recording_toggle_publishes_state(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = false, detection = false;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, &detection));
    TEST_ASSERT_TRUE(record);
    TEST_ASSERT_EQUAL_INT(1, publish_calls);
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/state", published_topic);
    TEST_ASSERT_EQUAL_STRING("{\"recording\":\"ON\",\"detection\":\"OFF\"}",
                             published_payload);
    TEST_ASSERT_EQUAL_INT(1, audit_count("success", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("success", "front_door"));

    send("lightnvr/lightnvr/front_door/recording/set", "OFF");
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, &detection));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_EQUAL_INT(2, publish_calls);
    TEST_ASSERT_EQUAL_STRING("{\"recording\":\"OFF\",\"detection\":\"OFF\"}",
                             published_payload);
}

void test_detection_toggle_publishes_state(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/front_door/detection/set", "on");  /* case-insensitive */
    bool record = false, detection = false;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, &detection));
    TEST_ASSERT_TRUE(detection);
    TEST_ASSERT_EQUAL_STRING("{\"recording\":\"OFF\",\"detection\":\"ON\"}",
                             published_payload);
    TEST_ASSERT_EQUAL_INT(1, audit_count("success", "detection.set"));
}

void test_invalid_switch_payload_rejected(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/front_door/recording/set", "yes");
    bool record = true, detection = true;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, &detection));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_FALSE(detection);
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "invalid_payload"));

    /* Empty payloads are rejected for switches. */
    send("lightnvr/lightnvr/front_door/detection/set", "");
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "detection.set"));
}

void test_disabled_rejects_and_audits(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("ha_commands_enabled", "0"));

    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = true;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, NULL));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "ha_commands_disabled"));
}

void test_missing_token_rejected(void) {
    TEST_ASSERT_EQUAL_INT(0,
        db_set_system_setting("ha_commands_enabled", "1"));
    /* No token provisioned. */
    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = true;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, NULL));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "token_unavailable"));
}

void test_revoked_token_rejected(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));
    TEST_ASSERT_EQUAL_INT(DB_API_TOKEN_OK,
        db_api_token_revoke(admin_id, admin_uuid_cache));

    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = true;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, NULL));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
}

void test_token_without_camera_configure_denied(void) {
    /* Only PTZ control: switch commands must be denied by the token mask. */
    create_scoped_token(authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = true;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, NULL));
    TEST_ASSERT_FALSE(record);
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "action_denied"));
}

void test_ptz_command_denied_without_ptz_action(void) {
    /* Only camera.configure: PTZ preset presses must be denied before any
     * network access to the camera. */
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE));

    send("lightnvr/lightnvr/front_door/preset/lobby/press", "PRESS");
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "ptz.goto_preset"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "action_denied"));
}

void test_ptz_press_invalid_payload_denied(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/front_door/preset/lobby/press", "bogus-payload");
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "ptz.goto_preset"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "invalid_payload"));
}

void test_unknown_stream_denied_and_audited(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    send("lightnvr/lightnvr/no_such_camera/recording/set", "ON");
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
    TEST_ASSERT_TRUE(audit_details_contain("denied", "stream_not_found"));
}

void test_state_payload_round_trips_as_json(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    /* Exact contract strings the discovery value_template relies on. */
    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/state",
                             published_topic);

    cJSON *state = cJSON_Parse(published_payload);
    TEST_ASSERT_NOT_NULL(state);

    int key_count = 0;
    for (cJSON *item = state->child; item; item = item->next) {
        key_count++;
    }
    TEST_ASSERT_EQUAL_INT(2, key_count);

    const cJSON *rec = cJSON_GetObjectItemCaseSensitive(state, "recording");
    const cJSON *det = cJSON_GetObjectItemCaseSensitive(state, "detection");
    TEST_ASSERT_TRUE(cJSON_IsString(rec));
    TEST_ASSERT_TRUE(cJSON_IsString(det));
    TEST_ASSERT_EQUAL_STRING("ON", rec->valuestring);
    TEST_ASSERT_EQUAL_STRING("OFF", det->valuestring);
    cJSON_Delete(state);

    /* Flip detection only; the recording value must survive the round trip. */
    send("lightnvr/lightnvr/front_door/detection/set", "ON");
    state = cJSON_Parse(published_payload);
    TEST_ASSERT_NOT_NULL(state);
    rec = cJSON_GetObjectItemCaseSensitive(state, "recording");
    det = cJSON_GetObjectItemCaseSensitive(state, "detection");
    TEST_ASSERT_TRUE(cJSON_IsString(rec));
    TEST_ASSERT_TRUE(cJSON_IsString(det));
    TEST_ASSERT_EQUAL_STRING("ON", rec->valuestring);
    TEST_ASSERT_EQUAL_STRING("ON", det->valuestring);
    cJSON_Delete(state);
}

void test_non_command_topic_not_consumed(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE));

    TEST_ASSERT_FALSE(ha_command_handle_message(
        "lightnvr/lightnvr/front_door/recording/notify", "ON", 2));
    TEST_ASSERT_FALSE(ha_command_handle_message(
        "homeassistant/status", "online", 6));
    TEST_ASSERT_EQUAL_INT(0, audit_count("success", "recording.set"));
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
}

void test_malformed_preset_topic_not_consumed(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    /* Slug with characters outside [a-z0-9_] is not a command topic. */
    TEST_ASSERT_FALSE(ha_command_handle_message(
        "lightnvr/lightnvr/front_door/preset/Bad Preset!/press", "PRESS", 5));
    TEST_ASSERT_EQUAL_INT(0, publish_calls);
}

void test_authorize_helper_reflects_token_state(void) {
    create_scoped_token(authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL));

    user_t user;
    fleet_camera_t camera;
    authorization_evaluation_t evaluation;

    TEST_ASSERT_EQUAL_INT(HA_AUTHZ_OK,
        ha_command_authorize(AUTHZ_CAMERA_CONFIGURE, "Front Door",
                             &user, &camera, &evaluation));
    TEST_ASSERT_TRUE(user.authenticated_via_scoped_token);
    TEST_ASSERT_EQUAL_STRING("scoped_token", user.authentication_method);
    TEST_ASSERT_EQUAL_INT(AUTHZ_DECISION_ALLOW, evaluation.decision);

    TEST_ASSERT_EQUAL_INT(HA_AUTHZ_UNKNOWN_STREAM,
        ha_command_authorize(AUTHZ_CAMERA_CONFIGURE, "No Such Camera",
                             &user, &camera, &evaluation));

    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting("ha_commands_enabled", "0"));
    TEST_ASSERT_EQUAL_INT(HA_AUTHZ_DISABLED,
        ha_command_authorize(AUTHZ_CAMERA_CONFIGURE, "Front Door",
                             &user, &camera, &evaluation));
}

void test_enable_then_disable_provisions_and_revokes_token(void) {
    user_t admin;
    TEST_ASSERT_EQUAL_INT(0, db_auth_get_user_by_id(admin_id, &admin));

    /* Clean slate: nothing configured. */
    TEST_ASSERT_FALSE(ha_command_enabled());

    TEST_ASSERT_EQUAL_INT(0, ha_command_enable(&admin));
    TEST_ASSERT_TRUE(ha_command_enabled());

    char uuid[CAMERA_UUID_STRING_SIZE] = {0};
    char value[CAMERA_UUID_STRING_SIZE] = {0};
    TEST_ASSERT_EQUAL_INT(0,
        db_get_system_setting("ha_command_token_uuid", value, sizeof(value)));
    safe_strcpy(uuid, value, sizeof(uuid), 0);
    TEST_ASSERT_TRUE(uuid[0] != '\0');

    /* Enabling twice is idempotent. */
    TEST_ASSERT_EQUAL_INT(0, ha_command_enable(&admin));
    char again[CAMERA_UUID_STRING_SIZE] = {0};
    TEST_ASSERT_EQUAL_INT(0,
        db_get_system_setting("ha_command_token_uuid", again, sizeof(again)));
    TEST_ASSERT_EQUAL_STRING(uuid, again);

    /* Command now flows through. */
    send("lightnvr/lightnvr/front_door/recording/set", "ON");
    bool record = false;
    TEST_ASSERT_EQUAL_INT(0, read_stream_flag("Front Door", &record, NULL));
    TEST_ASSERT_TRUE(record);

    TEST_ASSERT_EQUAL_INT(0, ha_command_disable(&admin));
    TEST_ASSERT_FALSE(ha_command_enabled());
    api_token_t token;
    TEST_ASSERT_EQUAL_INT(DB_API_TOKEN_NOT_FOUND,
                          db_api_token_get_active(uuid, &token));

    /* After disable, commands are rejected and audited. */
    send("lightnvr/lightnvr/front_door/recording/set", "OFF");
    TEST_ASSERT_EQUAL_INT(1, audit_count("denied", "recording.set"));
}

int main(void) {
    char source_path[1024];
    snprintf(source_path, sizeof(source_path), "%s", __FILE__);
    char *unit_dir = strrchr(source_path, '/');
    if (unit_dir) {
        *unit_dir = '\0'; /* .../tests/unit */
        char *tests_dir = strrchr(source_path, '/');
        if (tests_dir) *tests_dir = '\0'; /* .../tests */
        char *root = strrchr(source_path, '/');
        if (root) {
            *root = '\0'; /* repo root */
            char migrations_dir[1024];
            snprintf(migrations_dir, sizeof(migrations_dir),
                     "%s/db/migrations", source_path);
            setenv("LIGHTNVR_MIGRATIONS_DIR", migrations_dir, 1);
        }
    }

    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_recording_toggle_publishes_state);
    RUN_TEST(test_detection_toggle_publishes_state);
    RUN_TEST(test_invalid_switch_payload_rejected);
    RUN_TEST(test_disabled_rejects_and_audits);
    RUN_TEST(test_missing_token_rejected);
    RUN_TEST(test_revoked_token_rejected);
    RUN_TEST(test_token_without_camera_configure_denied);
    RUN_TEST(test_ptz_command_denied_without_ptz_action);
    RUN_TEST(test_ptz_press_invalid_payload_denied);
    RUN_TEST(test_unknown_stream_denied_and_audited);
    RUN_TEST(test_state_payload_round_trips_as_json);
    RUN_TEST(test_non_command_topic_not_consumed);
    RUN_TEST(test_malformed_preset_topic_not_consumed);
    RUN_TEST(test_authorize_helper_reflects_token_state);
    RUN_TEST(test_enable_then_disable_provisions_and_revokes_token);
    int result = UNITY_END();

    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
