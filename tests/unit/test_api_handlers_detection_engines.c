#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include "unity.h"

#include <cjson/cJSON.h>
#include <ftw.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "core/config.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#include "web/api_handlers.h"
#include "web/api_handlers_detection_engines.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"

int __wrap_httpd_authorize_stream_action_with_context(
    const http_request_t *req, http_response_t *res,
    authorization_action_t action, const char *stream_name, user_t *user,
    fleet_camera_t *camera, authorization_evaluation_t *evaluation) {
    (void)req;
    (void)res;
    (void)action;
    (void)stream_name;
    memset(user, 0, sizeof(*user));
    memset(camera, 0, sizeof(*camera));
    memset(evaluation, 0, sizeof(*evaluation));
    safe_strcpy(camera->camera_uuid, "00000000-0000-0000-0000-000000000000",
                sizeof(camera->camera_uuid), 0);
    return 1;
}

void setUp(void) {
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    sqlite3_exec(get_db_handle(), "DELETE FROM streams;", NULL, NULL, NULL);
}
void tearDown(void) {}

static cJSON *call(void (*handler)(const http_request_t *, http_response_t *),
                   http_method_t method, const char *body, int status) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    request.method = method;
    safe_strcpy(request.method_str, method == HTTP_METHOD_GET ? "GET" : "PUT",
                sizeof(request.method_str), 0);
    safe_strcpy(request.path, "/api/streams/Gate/detection-engines",
                sizeof(request.path), 0);
    safe_strcpy(request.uri, request.path, sizeof(request.uri), 0);
    safe_strcpy(request.client_ip, "127.0.0.1", sizeof(request.client_ip), 0);
    if (body) {
        request.body = (void *)body;
        request.body_len = strlen(body);
    }
    handler(&request, &response);
    TEST_ASSERT_EQUAL_INT(status, response.status_code);
    cJSON *json = cJSON_Parse((const char *)response.body);
    TEST_ASSERT_NOT_NULL(json);
    http_response_free(&response);
    return json;
}

static void call_detection_results(const char *query, int status) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    request.method = HTTP_METHOD_GET;
    safe_strcpy(request.method_str, "GET", sizeof(request.method_str), 0);
    safe_strcpy(request.path, "/api/detection/results/Gate",
                sizeof(request.path), 0);
    safe_strcpy(request.uri, request.path, sizeof(request.uri), 0);
    safe_strcpy(request.query_string, query, sizeof(request.query_string), 0);
    safe_strcpy(request.client_ip, "127.0.0.1", sizeof(request.client_ip), 0);
    handle_get_detection_results(&request, &response);
    TEST_ASSERT_EQUAL_INT(status, response.status_code);
    http_response_free(&response);
}

static void test_detection_range_decodes_names_and_ignores_other_fields(void) {
    call_detection_results("other&st%61rt=10&end=11", 200);
    call_detection_results("other&end=11&start=10", 200);
    call_detection_results("other&st%61rt=12&end=11", 400);
}

static void test_detection_range_rejects_missing_recognized_values(void) {
    call_detection_results("other&end", 400);
    call_detection_results("other&start=", 400);
    call_detection_results("start=10&st%61rt=11", 400);
}

static void put_and_verify_engines(const char *body, const char *motion_key,
                                   float threshold, int interval, int sort_order) {
    cJSON *json = call(handle_put_detection_engines, HTTP_METHOD_PUT, body, 200);
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetObjectItemCaseSensitive(json, "count")->valueint);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(json, "restart_required")));
    cJSON_Delete(json);

    json = call(handle_get_detection_engines, HTTP_METHOD_GET, NULL, 200);
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetObjectItemCaseSensitive(json, "count")->valueint);
    TEST_ASSERT_EQUAL_STRING("any_of",
        cJSON_GetObjectItemCaseSensitive(json, "trigger_policy")->valuestring);

    cJSON *engines = cJSON_GetObjectItemCaseSensitive(json, "engines");
    TEST_ASSERT_NOT_NULL(engines);
    TEST_ASSERT_TRUE(cJSON_IsArray(engines));
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetArraySize(engines));

    cJSON *motion = NULL;
    cJSON *object = NULL;
    cJSON *engine = NULL;
    cJSON_ArrayForEach(engine, engines) {
        cJSON *key = cJSON_GetObjectItemCaseSensitive(engine, "key");
        TEST_ASSERT_TRUE(cJSON_IsString(key));
        TEST_ASSERT_NOT_NULL(key->valuestring);
        if (strcmp(key->valuestring, "legacy-primary") == 0) {
            object = engine;
        } else {
            // Any leftover motion key must fail the replacement check.
            TEST_ASSERT_EQUAL_STRING(motion_key, key->valuestring);
            motion = engine;
        }
    }

    TEST_ASSERT_NOT_NULL(motion);
    TEST_ASSERT_EQUAL_STRING(
        "motion", cJSON_GetObjectItemCaseSensitive(motion, "type")->valuestring);
    TEST_ASSERT_EQUAL_STRING(
        "motion", cJSON_GetObjectItemCaseSensitive(motion, "model_path")->valuestring);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(motion, "enabled")));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, threshold,
        (float)cJSON_GetObjectItemCaseSensitive(motion, "threshold")->valuedouble);
    TEST_ASSERT_EQUAL_INT(interval,
        cJSON_GetObjectItemCaseSensitive(motion, "interval_seconds")->valueint);
    TEST_ASSERT_EQUAL_INT(sort_order,
        cJSON_GetObjectItemCaseSensitive(motion, "sort_order")->valueint);

    TEST_ASSERT_NOT_NULL(object);
    TEST_ASSERT_EQUAL_STRING(
        "object", cJSON_GetObjectItemCaseSensitive(object, "type")->valuestring);
    TEST_ASSERT_EQUAL_STRING("object.tflite",
        cJSON_GetObjectItemCaseSensitive(object, "model_path")->valuestring);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(object, "enabled")));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.7f,
        (float)cJSON_GetObjectItemCaseSensitive(object, "threshold")->valuedouble);
    TEST_ASSERT_EQUAL_INT(5,
        cJSON_GetObjectItemCaseSensitive(object, "interval_seconds")->valueint);
    TEST_ASSERT_EQUAL_INT(0,
        cJSON_GetObjectItemCaseSensitive(object, "sort_order")->valueint);

    cJSON_Delete(json);
}

static void test_get_and_replace_motion_plus_object_configuration(void) {
    stream_config_t stream;
    memset(&stream, 0, sizeof(stream));
    safe_strcpy(stream.name, "Gate", sizeof(stream.name), 0);
    safe_strcpy(stream.url, "rtsp://camera/live", sizeof(stream.url), 0);
    safe_strcpy(stream.codec, "h264", sizeof(stream.codec), 0);
    safe_strcpy(stream.detection_model, "object.tflite",
                sizeof(stream.detection_model), 0);
    stream.detection_threshold = 0.7f;
    stream.detection_interval = 5;
    stream.enabled = true;
    stream.streaming_enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));

    const char *body =
        "{\"engines\":[{\"key\":\"motion-fast\",\"type\":\"motion\","
        "\"model_path\":\"motion\",\"enabled\":true,\"threshold\":0.2,"
        "\"interval_seconds\":1,\"sort_order\":-10,\"config\":{}}]}";
    put_and_verify_engines(body, "motion-fast", 0.2f, 1, -10);

    body =
        "{\"engines\":[{\"key\":\"motion-slow\",\"type\":\"motion\","
        "\"model_path\":\"motion\",\"enabled\":true,\"threshold\":0.35,"
        "\"interval_seconds\":3,\"sort_order\":7,\"config\":{}}]}";
    put_and_verify_engines(body, "motion-slow", 0.35f, 3, 7);
}

static int remove_test_path(const char *path, const struct stat *status,
                            int type, struct FTW *walk) {
    (void)status; (void)type; (void)walk;
    return remove(path);
}

int main(void) {
    char directory[] = "/tmp/lightnvr_unit_api_detection_engines.XXXXXX";
    char db_path[sizeof(directory) + sizeof("/test.db")];
    if (!mkdtemp(directory)) {
        perror("mkdtemp");
        return 1;
    }
    snprintf(db_path, sizeof(db_path), "%s/test.db", directory);
    int result = 1;
    setenv("LIGHTNVR_MIGRATIONS_DIR", "./db/migrations", 1);
    if (init_database(db_path) != 0) goto cleanup;
    UNITY_BEGIN();
    RUN_TEST(test_get_and_replace_motion_plus_object_configuration);
    RUN_TEST(test_detection_range_decodes_names_and_ignores_other_fields);
    RUN_TEST(test_detection_range_rejects_missing_recognized_values);
    result = UNITY_END();
    shutdown_database();
cleanup:
    // Include SQLite sidecars and the backup directory, without following links.
    if (nftw(directory, remove_test_path, 16, FTW_DEPTH | FTW_PHYS) != 0) {
        perror("remove detection engine test directory");
        return 1;
    }
    return result;
}
