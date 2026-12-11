/**
 * @file test_api_handlers_operator_floor_plans.c
 * @brief Operator building-plan API and authorization tests.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cjson/cJSON.h>
#include <sqlite3.h>

#include "unity.h"
#include "core/authorization.h"
#include "core/config.h"
#include "database/db_auth.h"
#include "database/db_authorization.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#include "web/api_handlers_operator_floor_plans.h"
#include "web/request_response.h"

static char test_storage_path[] = "/tmp/lightnvr-floor-plan-api-XXXXXX";
static char test_api_key[128];

static cJSON *call_raw(
    void (*handler)(const http_request_t *, http_response_t *),
    http_method_t method, const char *path, const void *body, size_t body_len,
    const char *content_type, int expected_status) {
    http_request_t request;
    http_response_t response;
    http_request_init(&request);
    http_response_init(&response);
    request.method = method;
    safe_strcpy(request.path, path, sizeof(request.path), 0);
    safe_strcpy(request.client_ip, "127.0.0.1",
                sizeof(request.client_ip), 0);
    request.body = (void *)body;
    request.body_len = body_len;
    if (content_type) {
        safe_strcpy(request.headers[0].name, "Content-Type",
                    sizeof(request.headers[0].name), 0);
        safe_strcpy(request.headers[0].value, content_type,
                    sizeof(request.headers[0].value), 0);
        request.num_headers = 1;
    }
    if (test_api_key[0]) {
        http_header_t *header = &request.headers[request.num_headers++];
        safe_strcpy(header->name, "X-API-Key", sizeof(header->name), 0);
        safe_strcpy(header->value, test_api_key, sizeof(header->value), 0);
    }
    handler(&request, &response);
    if (response.status_code != expected_status) {
        fprintf(stderr, "floor plan API expected %d, got %d: %s\n",
                expected_status, response.status_code,
                response.body ? (const char *)response.body : "(empty)");
    }
    TEST_ASSERT_EQUAL_INT(expected_status, response.status_code);
    cJSON *json = response.body
        ? cJSON_Parse((const char *)response.body) : NULL;
    TEST_ASSERT_NOT_NULL(json);
    http_response_free(&response);
    return json;
}

static cJSON *call(void (*handler)(const http_request_t *, http_response_t *),
                   http_method_t method, const char *path, const char *body,
                   int expected_status) {
    return call_raw(handler, method, path, body, body ? strlen(body) : 0,
                    body ? "application/json" : NULL, expected_status);
}

static stream_config_t create_camera(const char *name) {
    stream_config_t stream;
    memset(&stream, 0, sizeof(stream));
    safe_strcpy(stream.name, name, sizeof(stream.name), 0);
    safe_strcpy(stream.url, "rtsp://camera/rear", sizeof(stream.url), 0);
    safe_strcpy(stream.codec, "h264", sizeof(stream.codec), 0);
    stream.enabled = true;
    stream.streaming_enabled = true;
    stream.width = 1920;
    stream.height = 1080;
    stream.fps = 25;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name(stream.name, &stream));
    return stream;
}

void setUp(void) {
    test_api_key[0] = '\0';
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    sqlite3_exec(get_db_handle(), "DELETE FROM operator_floor_plans;",
                 NULL, NULL, NULL);
    sqlite3_exec(get_db_handle(), "DELETE FROM streams;", NULL, NULL, NULL);
}

void tearDown(void) {
    sqlite3_set_authorizer(get_db_handle(), NULL, NULL);
}

void test_create_list_update_and_delete_authorized_plan(void) {
    stream_config_t camera = create_camera("Rear door");
    char body[1024];
    snprintf(body, sizeof(body),
             "{\"name\":\"House\",\"canvas_width\":1000,"
             "\"canvas_height\":700,\"cameras\":[{"
             "\"camera_uuid\":\"%s\",\"x\":0.4,\"y\":0.8,"
             "\"rotation\":180,\"fov\":70}]}", camera.camera_uuid);
    cJSON *created = call(handle_post_operator_floor_plan,
                          HTTP_METHOD_POST, "/api/live/plans", body, 201);
    const char *uuid = cJSON_GetObjectItemCaseSensitive(
        created, "uuid")->valuestring;
    char plan_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(plan_uuid, uuid, sizeof(plan_uuid), 0);
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(created, "cameras")));
    cJSON_Delete(created);

    cJSON *listed = call(handle_get_operator_floor_plans,
                         HTTP_METHOD_GET, "/api/live/plans", NULL, 200);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(listed, "can_modify")));
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(listed, "plans")));
    cJSON_Delete(listed);

    snprintf(body, sizeof(body),
             "{\"name\":\"House\",\"canvas_width\":1000,"
             "\"canvas_height\":700,\"revision\":1,\"cameras\":[{"
             "\"camera_uuid\":\"%s\",\"x\":0.2,\"y\":0.8,"
             "\"rotation\":180,\"fov\":70}]}", camera.camera_uuid);
    char path[128];
    snprintf(path, sizeof(path), "/api/live/plans/%s", plan_uuid);
    cJSON *updated = call(handle_put_operator_floor_plan,
                          HTTP_METHOD_PUT, path, body, 200);
    TEST_ASSERT_EQUAL_INT64(2, (int64_t)cJSON_GetObjectItemCaseSensitive(
        updated, "revision")->valuedouble);
    cJSON_Delete(updated);

    cJSON *invalid_revision = call(handle_delete_operator_floor_plan,
        HTTP_METHOD_DELETE, path, "{\"revision\":9223372036854775808}", 400);
    TEST_ASSERT_EQUAL_STRING("Invalid revision", cJSON_GetObjectItemCaseSensitive(
        invalid_revision, "error")->valuestring);
    cJSON_Delete(invalid_revision);

    cJSON *stale_revision = call(handle_delete_operator_floor_plan,
        HTTP_METHOD_DELETE, path, "{\"revision\":9223372036854774784}", 409);
    cJSON_Delete(stale_revision);

    cJSON *deleted = call(handle_delete_operator_floor_plan,
                          HTTP_METHOD_DELETE, path, "{\"revision\":2}", 200);
    TEST_ASSERT_TRUE(cJSON_IsTrue(
        cJSON_GetObjectItemCaseSensitive(deleted, "deleted")));
    cJSON_Delete(deleted);
}

void test_sketch_round_trips_canonically_and_rejects_bad_shapes(void) {
    const char *body =
        "{\"name\":\"Sketched\",\"sketch\":{\"version\":1,\"shapes\":["
        "{\"id\":\"room-1\",\"type\":\"rect\",\"x\":0.10004,\"y\":0.2,"
        "\"w\":0.3,\"h\":0.25,\"label\":\"Lobby\",\"tone\":\"blue\","
        "\"ignored\":\"dropped\"},"
        "{\"id\":\"wall-1\",\"type\":\"wall\",\"points\":[[0,0.5],[1,0.5]]},"
        "{\"id\":\"area-1\",\"type\":\"area\",\"label\":\"Parking\","
        "\"points\":[[0.6,0.6],[0.9,0.6],[0.9,0.9]]},"
        "{\"id\":\"label-1\",\"type\":\"label\",\"x\":0.5,\"y\":0.05,"
        "\"text\":\"North entrance\",\"size\":\"lg\"}]}}";
    cJSON *created = call(handle_post_operator_floor_plan,
                          HTTP_METHOD_POST, "/api/live/plans", body, 201);
    cJSON *sketch = cJSON_GetObjectItemCaseSensitive(created, "sketch");
    TEST_ASSERT_TRUE(cJSON_IsObject(sketch));
    cJSON *shapes = cJSON_GetObjectItemCaseSensitive(sketch, "shapes");
    TEST_ASSERT_EQUAL_INT(4, cJSON_GetArraySize(shapes));
    cJSON *room = cJSON_GetArrayItem(shapes, 0);
    TEST_ASSERT_NULL(cJSON_GetObjectItemCaseSensitive(room, "ignored"));
    TEST_ASSERT_EQUAL_STRING("Lobby", cJSON_GetObjectItemCaseSensitive(
        room, "label")->valuestring);
    TEST_ASSERT_EQUAL_STRING("blue", cJSON_GetObjectItemCaseSensitive(
        room, "tone")->valuestring);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
        room, "filled")));
    TEST_ASSERT_EQUAL_INT(1000, (int)(cJSON_GetObjectItemCaseSensitive(
        room, "x")->valuedouble * 10000.0 + 0.5));
    TEST_ASSERT_EQUAL_STRING("slate", cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(shapes, 1), "tone")->valuestring);
    TEST_ASSERT_EQUAL_STRING("lg", cJSON_GetObjectItemCaseSensitive(
        cJSON_GetArrayItem(shapes, 3), "size")->valuestring);
    char plan_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(plan_uuid, cJSON_GetObjectItemCaseSensitive(
        created, "uuid")->valuestring, sizeof(plan_uuid), 0);
    cJSON_Delete(created);

    // The list endpoint carries the sketch too.
    cJSON *listed = call(handle_get_operator_floor_plans,
                         HTTP_METHOD_GET, "/api/live/plans", NULL, 200);
    cJSON *first = cJSON_GetArrayItem(
        cJSON_GetObjectItemCaseSensitive(listed, "plans"), 0);
    TEST_ASSERT_EQUAL_INT(4, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(first, "sketch"), "shapes")));
    cJSON_Delete(listed);

    char path[128];
    snprintf(path, sizeof(path), "/api/live/plans/%s", plan_uuid);

    // Updates without a sketch field keep the drawing.
    cJSON *renamed = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                          path, "{\"name\":\"Renamed\",\"revision\":1,"
                          "\"cameras\":[]}", 200);
    TEST_ASSERT_EQUAL_INT(4, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItemCaseSensitive(renamed, "sketch"), "shapes")));
    cJSON_Delete(renamed);

    // Invalid shapes are rejected as a whole.
    static const char *const invalid[] = {
        "{\"id\":\"bad\",\"type\":\"rect\",\"x\":0.9,\"y\":0.1,"
        "\"w\":0.3,\"h\":0.2}",
        "{\"id\":\"bad\",\"type\":\"wall\",\"points\":[[0,0]]}",
        "{\"id\":\"bad\",\"type\":\"area\",\"points\":[[0,0],[1,1]]}",
        "{\"id\":\"bad\",\"type\":\"label\",\"x\":0.5,\"y\":0.5,"
        "\"text\":\"\"}",
        "{\"id\":\"bad\",\"type\":\"label\",\"x\":0.5,\"y\":0.5,"
        "\"text\":\"line\\nbreak\"}",
        "{\"id\":\"bad id\",\"type\":\"wall\",\"points\":[[0,0],[1,1]]}",
        "{\"id\":\"bad\",\"type\":\"rect\",\"x\":0.1,\"y\":0.1,"
        "\"w\":0.2,\"h\":0.2,\"tone\":\"#ff0000\"}",
        "{\"id\":\"bad\",\"type\":\"circle\",\"x\":0.1,\"y\":0.1}",
        "{\"id\":\"dup\",\"type\":\"wall\",\"points\":[[0,0],[1,1]]},"
        "{\"id\":\"dup\",\"type\":\"wall\",\"points\":[[0,1],[1,0]]}",
    };
    for (size_t index = 0; index < sizeof(invalid) / sizeof(invalid[0]);
         index++) {
        char update[1024];
        snprintf(update, sizeof(update),
                 "{\"name\":\"Renamed\",\"revision\":2,\"cameras\":[],"
                 "\"sketch\":{\"version\":1,\"shapes\":[%s]}}",
                 invalid[index]);
        cJSON *rejected = call(handle_put_operator_floor_plan,
                               HTTP_METHOD_PUT, path, update, 400);
        cJSON_Delete(rejected);
    }

    const char *invalid_versions[] = {
        "{\"version\":1.5,\"shapes\":[{\"id\":\"wall\",\"type\":\"wall\",\"points\":[[0,0],[1,1]]}]}",
        "{\"version\":2,\"shapes\":[]}",
        "{\"version\":\"1\"}",
    };
    for (size_t index = 0; index < sizeof(invalid_versions) / sizeof(invalid_versions[0]); index++) {
        char update[256];
        snprintf(update, sizeof(update),
                 "{\"name\":\"Renamed\",\"revision\":2,\"cameras\":[],\"sketch\":%s}",
                 invalid_versions[index]);
        cJSON_Delete(call(handle_put_operator_floor_plan, HTTP_METHOD_PUT, path, update, 400));
    }

    // Explicit null clears the sketch.
    cJSON *cleared = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                          path, "{\"name\":\"Renamed\",\"revision\":2,"
                          "\"cameras\":[],\"sketch\":null}", 200);
    TEST_ASSERT_TRUE(cJSON_IsNull(
        cJSON_GetObjectItemCaseSensitive(cleared, "sketch")));
    cJSON_Delete(cleared);
}

void test_rejects_unknown_camera_placement(void) {
    const char *body =
        "{\"name\":\"Unknown\",\"cameras\":[{"
        "\"camera_uuid\":\"11111111-1111-4111-8111-111111111111\","
        "\"x\":0.5,\"y\":0.5}]}";
    cJSON *json = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                       "/api/live/plans", body, 403);
    cJSON_Delete(json);
}

static int deny_floor_plan_camera_reads(void *context, int action, const char *table,
                                       const char *column, const char *database,
                                       const char *trigger) {
    (void)context;
    (void)column;
    (void)database;
    (void)trigger;
    return action == SQLITE_READ && table && strcmp(table, "operator_floor_plan_cameras") == 0
        ? SQLITE_DENY : SQLITE_OK;
}

void test_floor_plan_list_rejects_failed_placement_read(void) {
    cJSON_Delete(call(handle_post_operator_floor_plan, HTTP_METHOD_POST, "/api/live/plans",
                      "{\"name\":\"Readable plan\"}", 201));
    sqlite3 *database = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_set_authorizer(database, deny_floor_plan_camera_reads, NULL));
    cJSON *failed = call(handle_get_operator_floor_plans, HTTP_METHOD_GET, "/api/live/plans", NULL, 500);
    sqlite3_set_authorizer(database, NULL, NULL);
    TEST_ASSERT_EQUAL_STRING("Failed to list floor plans",
        cJSON_GetObjectItemCaseSensitive(failed, "error")->valuestring);
    cJSON_Delete(failed);
}

void test_upload_replace_and_remove_background(void) {
    static const unsigned char png[] = {
        0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static const unsigned char jpeg[] = {0xFF, 0xD8, 0xFF, 0xE0};
    cJSON *created = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                          "/api/live/plans", "{\"name\":\"Background\"}",
                          201);
    char uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(uuid, cJSON_GetObjectItemCaseSensitive(
        created, "uuid")->valuestring, sizeof(uuid), 0);
    cJSON_Delete(created);

    char endpoint[128];
    snprintf(endpoint, sizeof(endpoint), "/api/live/plans/%s/background",
             uuid);
    cJSON *json = call_raw(handle_put_operator_floor_plan_background,
                           HTTP_METHOD_PUT, endpoint, jpeg, sizeof(jpeg),
                           "image/png", 400);
    cJSON_Delete(json);
    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT, endpoint, "<svg", 4,
                    "image/svg+xml", 415);
    cJSON_Delete(json);
    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT, endpoint, png, sizeof(png),
                    "image/png garbage", 415);
    cJSON_Delete(json);

    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT, endpoint, png, sizeof(png),
                    "image/png", 200);
    TEST_ASSERT_EQUAL_STRING("image/png",
        cJSON_GetObjectItemCaseSensitive(json, "background_mime")->valuestring);
    TEST_ASSERT_EQUAL_INT64(1, (int64_t)cJSON_GetObjectItemCaseSensitive(
        json, "revision")->valuedouble);
    cJSON_Delete(json);

    char png_path[MAX_PATH_LENGTH + 128];
    char jpeg_path[MAX_PATH_LENGTH + 128];
    snprintf(png_path, sizeof(png_path), "%s/floor_plans/%s.png",
             test_storage_path, uuid);
    snprintf(jpeg_path, sizeof(jpeg_path), "%s/floor_plans/%s.jpg",
             test_storage_path, uuid);
    TEST_ASSERT_EQUAL_INT(0, access(png_path, F_OK));

    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT, endpoint, jpeg, sizeof(jpeg),
                    "image/jpeg; charset=binary", 200);
    TEST_ASSERT_EQUAL_STRING("image/jpeg",
        cJSON_GetObjectItemCaseSensitive(json, "background_mime")->valuestring);
    TEST_ASSERT_EQUAL_INT64(1, (int64_t)cJSON_GetObjectItemCaseSensitive(
        json, "revision")->valuedouble);
    cJSON_Delete(json);
    TEST_ASSERT_NOT_EQUAL(0, access(png_path, F_OK));
    TEST_ASSERT_EQUAL_INT(0, access(jpeg_path, F_OK));

    json = call(handle_delete_operator_floor_plan_background,
                HTTP_METHOD_DELETE, endpoint, NULL, 200);
    TEST_ASSERT_TRUE(cJSON_IsNull(
        cJSON_GetObjectItemCaseSensitive(json, "background_mime")));
    TEST_ASSERT_EQUAL_INT64(1, (int64_t)cJSON_GetObjectItemCaseSensitive(
        json, "revision")->valuedouble);
    cJSON_Delete(json);
    TEST_ASSERT_NOT_EQUAL(0, access(jpeg_path, F_OK));

    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT,
                    "/api/live/plans/00000000-0000-4000-8000-000000000000/background",
                    png, sizeof(png), "image/png", 404);
    cJSON_Delete(json);

    json = call_raw(handle_put_operator_floor_plan_background,
                    HTTP_METHOD_PUT, endpoint, png, sizeof(png),
                    "image/png", 200);
    cJSON_Delete(json);
    TEST_ASSERT_EQUAL_INT(0, access(png_path, F_OK));

    char plan_endpoint[128];
    snprintf(plan_endpoint, sizeof(plan_endpoint), "/api/live/plans/%s", uuid);
    json = call(handle_delete_operator_floor_plan, HTTP_METHOD_DELETE,
                plan_endpoint, "{\"revision\":1}", 200);
    cJSON_Delete(json);
    TEST_ASSERT_NOT_EQUAL(0, access(png_path, F_OK));
}

void test_nested_plans_round_trip_and_reject_cycles(void) {
    cJSON *parent = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                         "/api/live/plans", "{\"name\":\"Site\"}", 201);
    char parent_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(parent_uuid, cJSON_GetObjectItemCaseSensitive(
        parent, "uuid")->valuestring, sizeof(parent_uuid), 0);
    TEST_ASSERT_TRUE(cJSON_IsNull(
        cJSON_GetObjectItemCaseSensitive(parent, "parent_plan_uuid")));
    TEST_ASSERT_EQUAL_INT(500, (int)(cJSON_GetObjectItemCaseSensitive(
        parent, "parent_x")->valuedouble * 1000.0 + 0.5));
    cJSON_Delete(parent);

    char body[512];
    snprintf(body, sizeof(body),
             "{\"name\":\"North wing\",\"parent_plan_uuid\":\"%s\","
             "\"parent_x\":0.25,\"parent_y\":0.75}", parent_uuid);
    cJSON *child = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                        "/api/live/plans", body, 201);
    char child_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(child_uuid, cJSON_GetObjectItemCaseSensitive(
        child, "uuid")->valuestring, sizeof(child_uuid), 0);
    TEST_ASSERT_EQUAL_STRING(parent_uuid, cJSON_GetObjectItemCaseSensitive(
        child, "parent_plan_uuid")->valuestring);
    TEST_ASSERT_EQUAL_INT(250, (int)(cJSON_GetObjectItemCaseSensitive(
        child, "parent_x")->valuedouble * 1000.0 + 0.5));
    cJSON_Delete(child);

    // Pointing the site at its child closes the parent chain and conflicts.
    char parent_path[128];
    snprintf(parent_path, sizeof(parent_path), "/api/live/plans/%s",
             parent_uuid);
    snprintf(body, sizeof(body),
             "{\"name\":\"Site\",\"parent_plan_uuid\":\"%s\","
             "\"revision\":1,\"cameras\":[]}", child_uuid);
    cJSON *conflict = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                           parent_path, body, 409);
    cJSON_Delete(conflict);

    snprintf(body, sizeof(body),
             "{\"name\":\"Site\",\"parent_plan_uuid\":\"%s\","
             "\"revision\":1,\"cameras\":[]}", parent_uuid);
    conflict = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                    parent_path, body, 409);
    cJSON_Delete(conflict);

    // Marker coordinates stay inside the unit square.
    char child_path[128];
    snprintf(child_path, sizeof(child_path), "/api/live/plans/%s",
             child_uuid);
    cJSON *invalid = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                          child_path, "{\"name\":\"North wing\","
                          "\"parent_x\":1.5,\"revision\":1,\"cameras\":[]}",
                          400);
    cJSON_Delete(invalid);

    // Unknown parents surface as a relationship conflict.
    snprintf(body, sizeof(body),
             "{\"name\":\"Orphan\",\"parent_plan_uuid\":"
             "\"00000000-0000-4000-8000-000000000000\"}");
    cJSON *orphan = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                         "/api/live/plans", body, 409);
    cJSON_Delete(orphan);
}

void test_scoped_editor_preserves_hidden_floor_plan_placements(void) {
    stream_config_t visible = create_camera("Rear door");
    stream_config_t hidden = create_camera("Hidden camera");
    char body[768];
    snprintf(body, sizeof(body),
             "{\"name\":\"Site\",\"cameras\":["
             "{\"camera_uuid\":\"%s\",\"x\":0.2,\"y\":0.3},"
             "{\"camera_uuid\":\"%s\",\"x\":0.75,\"y\":0.5}]}",
             visible.camera_uuid, hidden.camera_uuid);
    cJSON *created = call(handle_post_operator_floor_plan, HTTP_METHOD_POST,
                          "/api/live/plans", body, 201);
    char path[128];
    snprintf(path, sizeof(path), "/api/live/plans/%s",
             cJSON_GetObjectItemCaseSensitive(created, "uuid")->valuestring);
    TEST_ASSERT_EQUAL_INT(2, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(created, "cameras")));
    cJSON_Delete(created);

    int64_t user_id, version, next;
    TEST_ASSERT_EQUAL_INT(0, db_auth_create_user("scoped-plan-editor",
        "password123", NULL, USER_ROLE_USER, true, &user_id));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_set_user_mode(user_id, "policy"));
    authorization_role_t configure = {0};
    safe_strcpy(configure.name, "Floor plan configure", sizeof(configure.name), 0);
    configure.action_mask = authorization_action_bit(AUTHZ_CAMERA_CONFIGURE);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_role_create(&configure, version, &next));
    TEST_ASSERT_EQUAL_INT(0, db_authorization_create_user_grant(
        user_id, configure.uuid, "all", NULL, NULL, NULL));
    char selector[256];
    snprintf(selector, sizeof(selector), "{\"version\":1,\"expression\":"
             "{\"op\":\"camera_uuid\",\"values\":[\"%s\"]}}", visible.camera_uuid);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_create_user_grant(
        user_id, "00000000-0000-4000-8000-000000000003",
        "selector", selector, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(0, db_auth_generate_api_key(
        user_id, test_api_key, sizeof(test_api_key)));
    g_config.web_auth_enabled = true;

    snprintf(body, sizeof(body),
             "{\"name\":\"Site\",\"revision\":1,\"cameras\":["
             "{\"camera_uuid\":\"%s\",\"x\":0.5,\"y\":0.3}]}",
             visible.camera_uuid);
    cJSON *updated = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT,
                          path, body, 200);
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(updated, "cameras")));
    cJSON_Delete(updated);

    updated = call(handle_put_operator_floor_plan, HTTP_METHOD_PUT, path,
                   "{\"name\":\"Site\",\"revision\":2,\"cameras\":[]}", 200);
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetArraySize(
        cJSON_GetObjectItemCaseSensitive(updated, "cameras")));
    cJSON_Delete(updated);

    g_config.web_auth_enabled = false;
    test_api_key[0] = '\0';
    cJSON *stored = call(handle_get_operator_floor_plan, HTTP_METHOD_GET, path,
                         NULL, 200);
    cJSON *cameras = cJSON_GetObjectItemCaseSensitive(stored, "cameras");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(cameras));
    cJSON *camera = cJSON_GetArrayItem(cameras, 0);
    TEST_ASSERT_EQUAL_STRING(hidden.camera_uuid, cJSON_GetObjectItemCaseSensitive(
        camera, "camera_uuid")->valuestring);
    TEST_ASSERT_EQUAL_INT(750, (int)(cJSON_GetObjectItemCaseSensitive(
        camera, "x")->valuedouble * 1000.0 + 0.5));
    cJSON_Delete(stored);
}

int main(void) {
    if (!mkdtemp(test_storage_path)) {
        perror("mkdtemp");
        return 1;
    }
    char database_path[sizeof(test_storage_path) + sizeof("/plans.sqlite")];
    snprintf(database_path, sizeof(database_path), "%s/plans.sqlite", test_storage_path);
    if (init_database_ex(database_path, DB_INIT_NO_BACKUP) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        unlink(database_path);
        rmdir(test_storage_path);
        return 1;
    }
    safe_strcpy(g_config.storage_path, test_storage_path,
                sizeof(g_config.storage_path), 0);
    UNITY_BEGIN();
    RUN_TEST(test_create_list_update_and_delete_authorized_plan);
    RUN_TEST(test_rejects_unknown_camera_placement);
    RUN_TEST(test_sketch_round_trips_canonically_and_rejects_bad_shapes);
    RUN_TEST(test_floor_plan_list_rejects_failed_placement_read);
    RUN_TEST(test_upload_replace_and_remove_background);
    RUN_TEST(test_nested_plans_round_trip_and_reject_cycles);
    RUN_TEST(test_scoped_editor_preserves_hidden_floor_plan_placements);
    int result = UNITY_END();
    shutdown_database();
    unlink(database_path);
    char background_directory[MAX_PATH_LENGTH + 32];
    snprintf(background_directory, sizeof(background_directory),
             "%s/floor_plans", test_storage_path);
    rmdir(background_directory);
    rmdir(test_storage_path);
    return result;
}
