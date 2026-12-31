/**
 * @file test_exclusion_zones.c
 * @brief Exclusion zones: DB CRUD, polygon validation, HTTP handlers, audit.
 */

#define _GNU_SOURCE

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sqlite3.h>

#include <cjson/cJSON.h>

#include "unity.h"
#include "core/authorization.h"
#include "database/db_core.h"
#include "database/db_auth.h"
#include "database/db_exclusion_zones.h"
#include "utils/strings.h"
#include "web/api_handlers_exclusion_zones.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_exclusion_zones.db"
#define STREAM "exc-cam"
#define OTHER_STREAM "exc-cam-2"

/* ---- wrapped dependencies --------------------------------------------- */

int __wrap_httpd_authorize_stream_action(const http_request_t *req,
                                         http_response_t *res,
                                         authorization_action_t action,
                                         const char *stream_name) {
    (void)req; (void)res; (void)action; (void)stream_name;
    return 1;
}

int __wrap_httpd_get_authenticated_user(const http_request_t *req, user_t *user) {
    (void)req;
    memset(user, 0, sizeof(*user));
    safe_strcpy(user->username, "tester", sizeof(user->username), 0);
    user->id = 42;
    return 1;
}

#define MAX_AUDIT_RECORDS 32
static char audit_actions[MAX_AUDIT_RECORDS][64];
static char audit_types[MAX_AUDIT_RECORDS][64];
static char audit_targets[MAX_AUDIT_RECORDS][128];
static char audit_operations[MAX_AUDIT_RECORDS][64];
static char audit_outcomes[MAX_AUDIT_RECORDS][32];
static int audit_count;

void __wrap_audit_log_operation(const http_request_t *req, const user_t *user,
                                const char *action, const char *target_type,
                                const char *target_uuid, const char *operation,
                                const char *outcome, const cJSON *context) {
    (void)req; (void)user; (void)context;
    if (audit_count >= MAX_AUDIT_RECORDS) return;
    safe_strcpy(audit_actions[audit_count], action ? action : "",
                sizeof(audit_actions[0]), 0);
    safe_strcpy(audit_types[audit_count], target_type ? target_type : "",
                sizeof(audit_types[0]), 0);
    safe_strcpy(audit_targets[audit_count], target_uuid ? target_uuid : "",
                sizeof(audit_targets[0]), 0);
    safe_strcpy(audit_operations[audit_count], operation ? operation : "",
                sizeof(audit_operations[0]), 0);
    safe_strcpy(audit_outcomes[audit_count], outcome ? outcome : "",
                sizeof(audit_outcomes[0]), 0);
    audit_count++;
}

static void reset_audit_log(void) {
    audit_count = 0;
}

/* ---- helpers ---------------------------------------------------------- */

static zone_point_t square_pts[4] = {
    {0.1f, 0.1f}, {0.9f, 0.1f}, {0.9f, 0.9f}, {0.1f, 0.9f}
};

static zone_point_t bowtie_pts[4] = {
    {0.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f}
};

static http_request_t make_request(const char *method, const char *path,
                                   const char *body) {
    http_request_t req;
    http_request_init(&req);
    req.method = HTTP_METHOD_POST;
    if (strcmp(method, "GET") == 0) req.method = HTTP_METHOD_GET;
    else if (strcmp(method, "PUT") == 0) req.method = HTTP_METHOD_PUT;
    else if (strcmp(method, "DELETE") == 0) req.method = HTTP_METHOD_DELETE;
    safe_strcpy(req.method_str, method, sizeof(req.method_str), 0);
    safe_strcpy(req.path, path, sizeof(req.path), 0);
    safe_strcpy(req.uri, path, sizeof(req.uri), 0);
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    req.body = (void *)body;
    req.body_len = body ? strlen(body) : 0;
    return req;
}

static int call_handler(void (*handler)(const http_request_t *, http_response_t *),
                        const char *method, const char *path, const char *body,
                        http_response_t *res) {
    http_request_t req = make_request(method, path, body);
    http_response_init(res);
    handler(&req, res);
    return res->status_code;
}

static cJSON *response_json(http_response_t *res) {
    if (!res->body) return NULL;
    return cJSON_ParseWithLength((const char *)res->body, res->body_length);
}

static const char *valid_body(void) {
    return "{\"name\":\"Doorway\",\"polygon\":[{\"x\":0.1,\"y\":0.1},"
           "{\"x\":0.9,\"y\":0.1},{\"x\":0.9,\"y\":0.9},{\"x\":0.1,\"y\":0.9}]}";
}

static void clear_zones(void) {
    sqlite3_exec(get_db_handle(), "DELETE FROM exclusion_zones;", NULL, NULL, NULL);
    reset_audit_log();
}

void setUp(void) {
    clear_zones();
}

void tearDown(void) {}

/* ---- polygon validation ----------------------------------------------- */

void test_polygon_validation_accepts_valid_square(void) {
    TEST_ASSERT_TRUE(exclusion_zone_polygon_valid(square_pts, 4));
}

void test_polygon_validation_rejects_self_intersecting(void) {
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(bowtie_pts, 4));
}

void test_polygon_validation_rejects_too_few_or_too_many_points(void) {
    zone_point_t tiny[2] = {{0.0f, 0.0f}, {1.0f, 1.0f}};
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(tiny, 2));

    zone_point_t big[33];
    for (int i = 0; i < 33; i++) {
        big[i].x = (float)i / 32.0f;
        big[i].y = (i % 2) ? 1.0f : 0.0f;
    }
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(big, 33));
}

void test_polygon_validation_rejects_out_of_range_and_nan(void) {
    zone_point_t pts[3] = {{0.0f, 0.0f}, {1.5f, 0.0f}, {0.5f, 1.0f}};
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(pts, 3));

    pts[1].x = -0.1f;
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(pts, 3));

    pts[1].x = NAN;
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(pts, 3));

    pts[1].x = 1.0f;
    pts[1].y = NAN;
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(pts, 3));
}

void test_polygon_validation_rejects_repeated_vertices(void) {
    zone_point_t pts[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.5f, 0.5f}, {0.0f, 0.0f}};
    TEST_ASSERT_FALSE(exclusion_zone_polygon_valid(pts, 4));
}

/* ---- DB-layer CRUD --------------------------------------------------- */

void test_save_and_get_roundtrip(void) {
    char id[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    int rc = save_exclusion_zone(STREAM, "Doorway", square_pts, 4, NULL,
                                 id, sizeof(id), &created);
    TEST_ASSERT_EQUAL_INT(1, rc);
    TEST_ASSERT_TRUE(created);
    TEST_ASSERT_TRUE(strlen(id) > 0);

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id, STREAM, &zone));
    TEST_ASSERT_EQUAL_STRING(STREAM, zone.stream_name);
    TEST_ASSERT_EQUAL_STRING("Doorway", zone.name);
    TEST_ASSERT_EQUAL_INT(4, zone.polygon_count);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.9f, zone.polygon[1].x);
    TEST_ASSERT_TRUE(zone.created_at > 0);
    TEST_ASSERT_TRUE(zone.updated_at >= zone.created_at);
}

void test_save_upserts_by_stream_and_name(void) {
    char id1[MAX_EXCLUSION_ZONE_ID], id2[MAX_EXCLUSION_ZONE_ID];
    bool created = false;

    TEST_ASSERT_EQUAL_INT(1, save_exclusion_zone(STREAM, "Zone A", square_pts, 4,
                                                 NULL, id1, sizeof(id1), &created));
    TEST_ASSERT_TRUE(created);

    zone_point_t smaller[3] = {{0.2f, 0.2f}, {0.8f, 0.2f}, {0.5f, 0.8f}};
    TEST_ASSERT_EQUAL_INT(0, save_exclusion_zone(STREAM, "Zone A", smaller, 3,
                                                 NULL, id2, sizeof(id2), &created));
    TEST_ASSERT_FALSE(created);
    TEST_ASSERT_EQUAL_STRING(id1, id2);

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id1, STREAM, &zone));
    TEST_ASSERT_EQUAL_INT(3, zone.polygon_count);
}

void test_same_name_allowed_in_different_streams(void) {
    char id1[MAX_EXCLUSION_ZONE_ID], id2[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    TEST_ASSERT_EQUAL_INT(1, save_exclusion_zone(STREAM, "Zone A", square_pts, 4,
                                                 NULL, id1, sizeof(id1), &created));
    TEST_ASSERT_EQUAL_INT(1, save_exclusion_zone(OTHER_STREAM, "Zone A", square_pts, 4,
                                                 NULL, id2, sizeof(id2), &created));
    TEST_ASSERT_NOT_EQUAL(0, strcmp(id1, id2));
}

void test_update_by_id_and_name_conflict(void) {
    char id_a[MAX_EXCLUSION_ZONE_ID], id_b[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    TEST_ASSERT_EQUAL_INT(1, save_exclusion_zone(STREAM, "Alpha", square_pts, 4,
                                                 NULL, id_a, sizeof(id_a), &created));
    zone_point_t tri[3] = {{0.1f, 0.1f}, {0.9f, 0.1f}, {0.5f, 0.9f}};
    TEST_ASSERT_EQUAL_INT(1, save_exclusion_zone(STREAM, "Beta", tri, 3,
                                                 NULL, id_b, sizeof(id_b), &created));

    /* Rename Alpha -> Gamma succeeds. */
    TEST_ASSERT_EQUAL_INT(1, update_exclusion_zone(id_a, STREAM, "Gamma", square_pts, 4));

    /* Rename Gamma -> Beta conflicts with the existing zone. */
    TEST_ASSERT_EQUAL_INT(2, update_exclusion_zone(id_a, STREAM, "Beta", square_pts, 4));

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id_a, STREAM, &zone));
    TEST_ASSERT_EQUAL_STRING("Gamma", zone.name);

    /* Wrong stream scope: not found. */
    TEST_ASSERT_EQUAL_INT(0, update_exclusion_zone(id_a, OTHER_STREAM, "Delta",
                                                   square_pts, 4));
    TEST_ASSERT_EQUAL_INT(0, get_exclusion_zone(id_a, OTHER_STREAM, &zone));
}

void test_list_orders_by_created_at(void) {
    bool created = false;
    char id[MAX_EXCLUSION_ZONE_ID];
    save_exclusion_zone(STREAM, "One", square_pts, 4, NULL, id, sizeof(id), &created);
    save_exclusion_zone(STREAM, "Two", square_pts, 4, NULL, id, sizeof(id), &created);

    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    int n = list_exclusion_zones(STREAM, zones, MAX_EXCLUSION_ZONES_PER_STREAM);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING("One", zones[0].name);
    TEST_ASSERT_EQUAL_STRING("Two", zones[1].name);
}

void test_delete_scoped_to_stream(void) {
    bool created = false;
    char id[MAX_EXCLUSION_ZONE_ID];
    save_exclusion_zone(STREAM, "Zone", square_pts, 4, NULL, id, sizeof(id), &created);

    /* Same id, wrong stream: not deleted. */
    TEST_ASSERT_EQUAL_INT(0, delete_exclusion_zone(id, OTHER_STREAM));
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id, STREAM, &(exclusion_zone_t){0}));

    TEST_ASSERT_EQUAL_INT(1, delete_exclusion_zone(id, STREAM));
    TEST_ASSERT_EQUAL_INT(0, get_exclusion_zone(id, STREAM, &(exclusion_zone_t){0}));
}

void test_delete_all_for_stream(void) {
    bool created = false;
    char id[MAX_EXCLUSION_ZONE_ID];
    save_exclusion_zone(STREAM, "One", square_pts, 4, NULL, id, sizeof(id), &created);
    save_exclusion_zone(STREAM, "Two", square_pts, 4, NULL, id, sizeof(id), &created);
    save_exclusion_zone(OTHER_STREAM, "Three", square_pts, 4, NULL, id, sizeof(id), &created);

    TEST_ASSERT_EQUAL_INT(2, delete_exclusion_zones_for_stream(STREAM));
    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    TEST_ASSERT_EQUAL_INT(0, list_exclusion_zones(STREAM, zones, MAX_EXCLUSION_ZONES_PER_STREAM));
    TEST_ASSERT_EQUAL_INT(1, list_exclusion_zones(OTHER_STREAM, zones, MAX_EXCLUSION_ZONES_PER_STREAM));
}

void test_save_rejects_invalid_polygon(void) {
    char id[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    TEST_ASSERT_EQUAL_INT(-1, save_exclusion_zone(STREAM, "Bad", bowtie_pts, 4,
                                                  NULL, id, sizeof(id), &created));
    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    TEST_ASSERT_EQUAL_INT(0, list_exclusion_zones(STREAM, zones, MAX_EXCLUSION_ZONES_PER_STREAM));
}

/* ---- HTTP handlers + audit ------------------------------------------- */

void test_post_creates_zone_and_audits_create(void) {
    http_response_t res;
    int status = call_handler(handle_post_exclusion_zones, "POST",
                              "/api/streams/" STREAM "/exclusion-zones",
                              valid_body(), &res);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_INT(1, audit_count);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone.create", audit_operations[0]);
    TEST_ASSERT_EQUAL_STRING("success", audit_outcomes[0]);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone", audit_types[0]);

    cJSON *body = response_json(&res);
    TEST_ASSERT_NOT_NULL(body);
    TEST_ASSERT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(body, "success")));
    char id[MAX_EXCLUSION_ZONE_ID];
    safe_strcpy(id, cJSON_GetObjectItem(body, "id")->valuestring,
                sizeof(id), 0);
    cJSON_Delete(body);
    TEST_ASSERT_TRUE(strlen(id) > 0);

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id, STREAM, &zone));

    http_response_free(&res);
}

void test_post_upserts_same_name_and_audits_update(void) {
    http_response_t res1, res2;
    call_handler(handle_post_exclusion_zones, "POST",
                 "/api/streams/" STREAM "/exclusion-zones", valid_body(), &res1);
    call_handler(handle_post_exclusion_zones, "POST",
                 "/api/streams/" STREAM "/exclusion-zones", valid_body(), &res2);
    TEST_ASSERT_EQUAL_INT(200, res1.status_code);
    TEST_ASSERT_EQUAL_INT(200, res2.status_code);

    /* One row only — the upsert must not duplicate. */
    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    TEST_ASSERT_EQUAL_INT(1, list_exclusion_zones(STREAM, zones, MAX_EXCLUSION_ZONES_PER_STREAM));

    TEST_ASSERT_EQUAL_INT(2, audit_count);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone.create", audit_operations[0]);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone.update", audit_operations[1]);

    http_response_free(&res1);
    http_response_free(&res2);
}

void test_post_rejects_self_intersecting_polygon(void) {
    const char *body =
        "{\"name\":\"Bad\",\"polygon\":[{\"x\":0.0,\"y\":0.0},{\"x\":1.0,\"y\":1.0},"
        "{\"x\":0.0,\"y\":1.0},{\"x\":1.0,\"y\":0.0}]}";
    http_response_t res;
    int status = call_handler(handle_post_exclusion_zones, "POST",
                              "/api/streams/" STREAM "/exclusion-zones",
                              body, &res);
    TEST_ASSERT_EQUAL_INT(400, status);
    TEST_ASSERT_EQUAL_INT(0, audit_count);
    http_response_free(&res);
}

void test_post_rejects_out_of_range_point(void) {
    const char *body =
        "{\"name\":\"Bad\",\"polygon\":[{\"x\":0.0,\"y\":0.0},{\"x\":1.5,\"y\":0.0},"
        "{\"x\":0.5,\"y\":1.0}]}";
    http_response_t res;
    int status = call_handler(handle_post_exclusion_zones, "POST",
                              "/api/streams/" STREAM "/exclusion-zones",
                              body, &res);
    TEST_ASSERT_EQUAL_INT(400, status);
    TEST_ASSERT_EQUAL_INT(0, audit_count);
    http_response_free(&res);
}

void test_post_rejects_too_few_points(void) {
    const char *body =
        "{\"name\":\"Bad\",\"polygon\":[{\"x\":0.0,\"y\":0.0},{\"x\":1.0,\"y\":0.0}]}";
    http_response_t res;
    int status = call_handler(handle_post_exclusion_zones, "POST",
                              "/api/streams/" STREAM "/exclusion-zones",
                              body, &res);
    TEST_ASSERT_EQUAL_INT(400, status);
    http_response_free(&res);
}

static char *create_zone_via_api(void) {
    http_response_t res;
    call_handler(handle_post_exclusion_zones, "POST",
                 "/api/streams/" STREAM "/exclusion-zones", valid_body(), &res);
    cJSON *body = response_json(&res);
    char *id = strdup(cJSON_GetObjectItem(body, "id")->valuestring);
    cJSON_Delete(body);
    http_response_free(&res);
    reset_audit_log();
    return id;
}

void test_put_updates_and_audits(void) {
    char *id = create_zone_via_api();
    const char *body =
        "{\"name\":\"Renamed\",\"polygon\":[{\"x\":0.2,\"y\":0.2},"
        "{\"x\":0.8,\"y\":0.2},{\"x\":0.5,\"y\":0.8}]}";
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/%s", STREAM, id);

    http_response_t res;
    int status = call_handler(handle_put_exclusion_zone, "PUT", path, body, &res);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_INT(1, audit_count);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone.update", audit_operations[0]);

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(1, get_exclusion_zone(id, STREAM, &zone));
    TEST_ASSERT_EQUAL_STRING("Renamed", zone.name);
    TEST_ASSERT_EQUAL_INT(3, zone.polygon_count);

    http_response_free(&res);
    free(id);
}

void test_put_missing_zone_returns_404(void) {
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/does-not-exist", STREAM);
    http_response_t res;
    int status = call_handler(handle_put_exclusion_zone, "PUT", path, valid_body(), &res);
    TEST_ASSERT_EQUAL_INT(404, status);
    TEST_ASSERT_EQUAL_INT(0, audit_count);
    http_response_free(&res);
}

void test_put_name_conflict_returns_409(void) {
    char *id = create_zone_via_api();

    /* Create a second zone named "Other". */
    http_response_t res2;
    const char *other =
        "{\"name\":\"Other\",\"polygon\":[{\"x\":0.1,\"y\":0.1},"
        "{\"x\":0.9,\"y\":0.1},{\"x\":0.5,\"y\":0.9}]}";
    call_handler(handle_post_exclusion_zones, "POST",
                 "/api/streams/" STREAM "/exclusion-zones", other, &res2);
    http_response_free(&res2);
    reset_audit_log();

    /* Rename the first zone to "Other" -> conflict. */
    const char *rename =
        "{\"name\":\"Other\",\"polygon\":[{\"x\":0.2,\"y\":0.2},"
        "{\"x\":0.8,\"y\":0.2},{\"x\":0.5,\"y\":0.8}]}";
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/%s", STREAM, id);
    http_response_t res;
    int status = call_handler(handle_put_exclusion_zone, "PUT", path, rename, &res);
    TEST_ASSERT_EQUAL_INT(409, status);
    TEST_ASSERT_EQUAL_INT(1, audit_count);
    TEST_ASSERT_EQUAL_STRING("failure", audit_outcomes[0]);

    http_response_free(&res);
    free(id);
}

void test_delete_removes_and_audits(void) {
    char *id = create_zone_via_api();
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/%s", STREAM, id);

    http_response_t res;
    int status = call_handler(handle_delete_exclusion_zone, "DELETE", path, NULL, &res);
    TEST_ASSERT_EQUAL_INT(200, status);
    TEST_ASSERT_EQUAL_INT(1, audit_count);
    TEST_ASSERT_EQUAL_STRING("exclusion_zone.delete", audit_operations[0]);
    TEST_ASSERT_EQUAL_STRING("success", audit_outcomes[0]);

    exclusion_zone_t zone;
    TEST_ASSERT_EQUAL_INT(0, get_exclusion_zone(id, STREAM, &zone));

    http_response_free(&res);
    free(id);
}

void test_delete_missing_zone_returns_404(void) {
    char path[256];
    snprintf(path, sizeof(path), "/api/streams/%s/exclusion-zones/nope", STREAM);
    http_response_t res;
    int status = call_handler(handle_delete_exclusion_zone, "DELETE", path, NULL, &res);
    TEST_ASSERT_EQUAL_INT(404, status);
    TEST_ASSERT_EQUAL_INT(0, audit_count);
    http_response_free(&res);
}

void test_get_lists_zones(void) {
    http_response_t res1;
    call_handler(handle_post_exclusion_zones, "POST",
                 "/api/streams/" STREAM "/exclusion-zones", valid_body(), &res1);
    http_response_free(&res1);

    http_response_t res;
    int status = call_handler(handle_get_exclusion_zones, "GET",
                              "/api/streams/" STREAM "/exclusion-zones", NULL, &res);
    TEST_ASSERT_EQUAL_INT(200, status);

    cJSON *body = response_json(&res);
    TEST_ASSERT_NOT_NULL(body);
    cJSON *zones = cJSON_GetObjectItem(body, "exclusion_zones");
    TEST_ASSERT_TRUE(cJSON_IsArray(zones));
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(zones));

    cJSON *zone = cJSON_GetArrayItem(zones, 0);
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItem(zone, "id"));
    TEST_ASSERT_EQUAL_STRING("Doorway",
                             cJSON_GetObjectItem(zone, "name")->valuestring);
    TEST_ASSERT_EQUAL_STRING(STREAM,
                             cJSON_GetObjectItem(zone, "stream_name")->valuestring);
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItem(zone, "created_at"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItem(zone, "updated_at"));
    cJSON_Delete(body);
    http_response_free(&res);
}

int main(void) {
    unlink(TEST_DB_PATH);
#ifdef LIGHTNVR_SOURCE_DIR
    setenv("LIGHTNVR_MIGRATIONS_DIR", LIGHTNVR_SOURCE_DIR "/db/migrations", 1);
#else
    setenv("LIGHTNVR_MIGRATIONS_DIR", "./db/migrations", 1);
#endif
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_polygon_validation_accepts_valid_square);
    RUN_TEST(test_polygon_validation_rejects_self_intersecting);
    RUN_TEST(test_polygon_validation_rejects_too_few_or_too_many_points);
    RUN_TEST(test_polygon_validation_rejects_out_of_range_and_nan);
    RUN_TEST(test_polygon_validation_rejects_repeated_vertices);
    RUN_TEST(test_save_and_get_roundtrip);
    RUN_TEST(test_save_upserts_by_stream_and_name);
    RUN_TEST(test_same_name_allowed_in_different_streams);
    RUN_TEST(test_update_by_id_and_name_conflict);
    RUN_TEST(test_list_orders_by_created_at);
    RUN_TEST(test_delete_scoped_to_stream);
    RUN_TEST(test_delete_all_for_stream);
    RUN_TEST(test_save_rejects_invalid_polygon);
    RUN_TEST(test_post_creates_zone_and_audits_create);
    RUN_TEST(test_post_upserts_same_name_and_audits_update);
    RUN_TEST(test_post_rejects_self_intersecting_polygon);
    RUN_TEST(test_post_rejects_out_of_range_point);
    RUN_TEST(test_post_rejects_too_few_points);
    RUN_TEST(test_put_updates_and_audits);
    RUN_TEST(test_put_missing_zone_returns_404);
    RUN_TEST(test_put_name_conflict_returns_409);
    RUN_TEST(test_delete_removes_and_audits);
    RUN_TEST(test_delete_missing_zone_returns_404);
    RUN_TEST(test_get_lists_zones);
    int result = UNITY_END();

    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
