/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/config.h"
#include "database/db_core.h"
#include "database/db_system_settings.h"
#include "telemetry/system_health_policy.h"
#include "unity.h"
#include "web/api_handlers_settings.h"

static char test_root[sizeof("/tmp/lightnvr-health-settings-XXXXXX")];
static char ini_path[MAX_PATH_LENGTH];

static const char cpu_disabled[] =
    "{\"version\":1,\"conditions\":[{\"code\":\"cpu.saturation\",\"profile\":\"disabled\"}]}";

void setUp(void) {
    strcpy(test_root, "/tmp/lightnvr-health-settings-XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(test_root));
    snprintf(ini_path, sizeof(ini_path), "%s/lightnvr.ini", test_root);

    load_default_config(&g_config);
    g_config.web_auth_enabled = false;
    snprintf(g_config.storage_path, sizeof(g_config.storage_path), "%s", test_root);
    snprintf(g_config.models_path, sizeof(g_config.models_path), "%s", test_root);
    snprintf(g_config.web_root, sizeof(g_config.web_root), "%s", test_root);
    snprintf(g_config.log_file, sizeof(g_config.log_file), "%s/lightnvr.log", test_root);
    snprintf(g_config.db_path, sizeof(g_config.db_path), "%s/lightnvr.db", test_root);
    set_custom_config_path(ini_path);
    TEST_ASSERT_EQUAL_INT(0, save_config(&g_config, ini_path));
    TEST_ASSERT_EQUAL_INT(0, load_config(&g_config));
    TEST_ASSERT_EQUAL_INT(0, init_database_ex(g_config.db_path, DB_INIT_NO_BACKUP));

    system_health_policy_t defaults;
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_build(
        &g_config.health, NULL, &defaults, NULL, 0, NULL));
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_replace(&defaults, NULL));
}

void tearDown(void) {
    shutdown_database();

    char sidecar[MAX_PATH_LENGTH + sizeof("-wal")];
    snprintf(sidecar, sizeof(sidecar), "%s-wal", g_config.db_path);
    unlink(sidecar);
    snprintf(sidecar, sizeof(sidecar), "%s-shm", g_config.db_path);
    unlink(sidecar);
    unlink(g_config.db_path);
    unlink(g_config.log_file);
    unlink(ini_path);
    set_custom_config_path(NULL);
    free(g_config.streams);
    g_config.streams = NULL;
    TEST_ASSERT_EQUAL_INT(0, rmdir(test_root));
}

static cJSON *request_settings(const char *body, int expected_status) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    if (body) {
        request.method = HTTP_METHOD_POST;
        request.body = (void *)body;
        request.body_len = strlen(body);
        handle_post_settings(&request, &response);
    } else {
        request.method = HTTP_METHOD_GET;
        handle_get_settings(&request, &response);
    }
    int status = response.status_code;
    cJSON *json = response.body ? cJSON_Parse((const char *)response.body) : NULL;
    http_response_free(&response);
    TEST_ASSERT_EQUAL_INT(expected_status, status);
    TEST_ASSERT_TRUE(cJSON_IsObject(json));
    return json;
}

static void assert_saved_interval(unsigned expected) {
    config_t saved = {0};
    int result = load_config(&saved);
    free(saved.streams);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_UINT32(expected, saved.health.fast_interval_seconds);
}

static void assert_stored_overrides(const char *expected) {
    char *stored = NULL;
    size_t length = 0;
    TEST_ASSERT_EQUAL_INT(0, db_get_system_setting_alloc(
        SYSTEM_HEALTH_OVERRIDES_SETTING_KEY, &stored, &length));
    TEST_ASSERT_EQUAL_STRING(expected, stored);
    free(stored);
}

static void test_update_persists_and_activates_health_policy(void) {
    char body[256];
    snprintf(body, sizeof(body),
             "{\"health_fast_interval_seconds\":15,\"health_condition_overrides\":%s}",
             cpu_disabled);
    cJSON *json = request_settings(body, 200);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json, "success")));
    cJSON_Delete(json);

    cJSON *settings = request_settings(NULL, 200);
    TEST_ASSERT_EQUAL_INT(15, cJSON_GetNumberValue(
        cJSON_GetObjectItemCaseSensitive(settings, "health_fast_interval_seconds")));
    cJSON *overrides = cJSON_GetObjectItemCaseSensitive(settings, "health_condition_overrides");
    cJSON *conditions = cJSON_GetObjectItemCaseSensitive(overrides, "conditions");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(conditions));
    TEST_ASSERT_EQUAL_STRING("cpu.saturation", cJSON_GetStringValue(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(conditions, 0), "code")));
    TEST_ASSERT_TRUE(cJSON_IsObject(cJSON_GetObjectItemCaseSensitive(settings, "health_effective_policy")));
    cJSON_Delete(settings);
    assert_saved_interval(15U);
    assert_stored_overrides(cpu_disabled);
    system_health_policy_t active;
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&active));
    TEST_ASSERT_EQUAL_UINT32(15U, active.settings.fast_interval_seconds);
    TEST_ASSERT_FALSE(active.conditions[SYSTEM_HEALTH_CONDITION_CPU_SATURATION].enabled);

    cJSON_Delete(request_settings("{\"health_fast_interval_seconds\":20}", 200));
    assert_saved_interval(20U);
    assert_stored_overrides(cpu_disabled);
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&active));
    TEST_ASSERT_EQUAL_UINT32(20U, active.settings.fast_interval_seconds);
    TEST_ASSERT_FALSE(active.conditions[SYSTEM_HEALTH_CONDITION_CPU_SATURATION].enabled);
}

static void test_invalid_updates_leave_health_policy_unchanged(void) {
    static const struct { const char *body; const char *error; } cases[] = {
        {"{\"health_fast_interval_seconds\":12.5}", "non-negative whole number"},
        {"{\"health_enabled\":0}", "must be boolean"},
        {"{\"health_profile\":false}", "must be a bounded string"},
        {"{\"health_unrecognized\":true}", "unknown health setting"},
        {"{\"health_condition_overrides\":[]}", "must be an object"},
        {"{\"health_fast_interval_seconds\":30,\"health_normal_interval_seconds\":20}", "ordered"},
    };
    system_health_policy_t before, current;
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&before));
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        cJSON *json = request_settings(cases[i].body, 400);
        const char *error = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(json, "error"));
        TEST_ASSERT_NOT_NULL(error);
        TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error, cases[i].error), cases[i].body);
        cJSON_Delete(json);

        TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&current));
        TEST_ASSERT_EQUAL_UINT64(before.generation, current.generation);
        TEST_ASSERT_EQUAL(before.settings.enabled, current.settings.enabled);
        TEST_ASSERT_EQUAL_STRING(before.settings.profile, current.settings.profile);
        TEST_ASSERT_EQUAL_UINT32(before.settings.fast_interval_seconds, current.settings.fast_interval_seconds);
        TEST_ASSERT_EQUAL_UINT32(before.settings.normal_interval_seconds, current.settings.normal_interval_seconds);

        TEST_ASSERT_EQUAL(before.settings.enabled, g_config.health.enabled);
        TEST_ASSERT_EQUAL_STRING(before.settings.profile, g_config.health.profile);
        TEST_ASSERT_EQUAL_UINT32(before.settings.fast_interval_seconds, g_config.health.fast_interval_seconds);
        TEST_ASSERT_EQUAL_UINT32(before.settings.normal_interval_seconds, g_config.health.normal_interval_seconds);
        assert_saved_interval(before.settings.fast_interval_seconds);
    }
}

static void test_override_db_failure_restores_saved_and_active_policy(void) {
    static const char empty_overrides[] = "{\"version\":1,\"conditions\":[]}";
    TEST_ASSERT_EQUAL_INT(0, db_set_system_setting(SYSTEM_HEALTH_OVERRIDES_SETTING_KEY, empty_overrides));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(get_db_handle(),
        "CREATE TRIGGER reject_health_overrides BEFORE UPDATE ON system_settings "
        "WHEN NEW.key = '" SYSTEM_HEALTH_OVERRIDES_SETTING_KEY "' "
        "BEGIN SELECT RAISE(ABORT, 'test write failure'); END;", NULL, NULL, NULL));

    system_health_policy_t before, after;
    TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&before));
    char body[256];
    snprintf(body, sizeof(body),
             "{\"health_fast_interval_seconds\":15,\"health_condition_overrides\":%s}",
             cpu_disabled);
    cJSON *json = request_settings(body, 500);
    TEST_ASSERT_EQUAL_STRING("Failed to persist health overrides", cJSON_GetStringValue(
        cJSON_GetObjectItemCaseSensitive(json, "error")));
    cJSON_Delete(json);

    TEST_ASSERT_EQUAL_INT(0, system_health_policy_snapshot(&after));
    TEST_ASSERT_EQUAL_UINT64(before.generation, after.generation);
    TEST_ASSERT_EQUAL_UINT32(before.settings.fast_interval_seconds, g_config.health.fast_interval_seconds);
    assert_saved_interval(before.settings.fast_interval_seconds);
    assert_stored_overrides(empty_overrides);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_update_persists_and_activates_health_policy);
    RUN_TEST(test_invalid_updates_leave_health_policy_unchanged);
    RUN_TEST(test_override_db_failure_restores_saved_and_active_policy);
    return UNITY_END();
}
