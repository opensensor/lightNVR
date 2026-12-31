/**
 * @file test_api_handlers_authorization_groups.c
 * @brief Groups API, group grants, and grant-expiry window handling.
 *
 * Covers T-G8B: group CRUD, membership, group grants with validity windows,
 * audit rows, and the user-policy grant endpoint accepting not_before /
 * not_after / schedule_json.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700

#include <cjson/cJSON.h>
#include <ftw.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "unity.h"
#include "core/authorization.h"
#include "core/config.h"
#include "database/db_auth.h"
#include "database/db_authorization.h"
#include "database/db_audit.h"
#include "database/db_authz_groups.h"
#include "database/db_core.h"
#include "utils/strings.h"
#include "web/api_handlers_authorization.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"

#define ADMIN_ROLE_UUID "00000000-0000-4000-8000-000000000001"
#define OPERATOR_ROLE_UUID "00000000-0000-4000-8000-000000000002"

static char test_directory[] = "/tmp/lightnvr-authz-groups-XXXXXX";
static char test_db_path[sizeof(test_directory) + sizeof("/groups.db")];
static int saved_max_streams;

static int remove_test_path(const char *path, const struct stat *status,
                            int type, struct FTW *walk) {
    (void)status;
    (void)type;
    (void)walk;
    return remove(path);
}

static void cleanup_test_db_path(void) {
    if (nftw(test_directory, remove_test_path, 16, FTW_DEPTH | FTW_PHYS) != 0)
        perror("Failed to remove authorization groups test directory");
}

static void iso_utc(time_t t, char out[21]) {
    struct tm tm_value;
    gmtime_r(&t, &tm_value);
    strftime(out, 21, "%Y-%m-%dT%H:%M:%SZ", &tm_value);
}

static cJSON *call_handler_path(
    void (*handler)(const http_request_t *, http_response_t *),
    http_method_t method, const char *path, const char *body,
    int expected_status) {
    http_request_t req;
    http_response_t res;
    http_request_init(&req);
    http_response_init(&res);
    req.method = method;
    if (path) {
        const char *query = strchr(path, '?');
        if (query) {
            size_t path_length = (size_t)(query - path);
            if (path_length >= sizeof(req.path)) path_length = sizeof(req.path) - 1;
            memcpy(req.path, path, path_length);
            req.path[path_length] = '\0';
            safe_strcpy(req.query_string, query + 1,
                        sizeof(req.query_string), 0);
        } else {
            safe_strcpy(req.path, path, sizeof(req.path), 0);
        }
    }
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    if (body) {
        req.body = (void *)body;
        req.body_len = strlen(body);
    }
    handler(&req, &res);
    if (res.status_code != expected_status) {
        fprintf(stderr, "handler returned %d (expected %d) for path %s body: %.*s\n",
                res.status_code, expected_status, path ? path : "(null)",
                (int)res.body_length, res.body ? (const char *)res.body : "");
    }
    TEST_ASSERT_EQUAL_INT(expected_status, res.status_code);
    cJSON *json = res.body ? cJSON_Parse((const char *)res.body) : NULL;
    TEST_ASSERT_NOT_NULL(json);
    http_response_free(&res);
    return json;
}

static int64_t lookup_user_id(const char *username) {
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(
        db, "SELECT id FROM users WHERE username = ?;", -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, username, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    int64_t id = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return id;
}

static int64_t make_user(const char *username) {
    int64_t user_id = 0;
    TEST_ASSERT_EQUAL_INT(
        0, db_auth_create_user(username, "password123", NULL,
                               USER_ROLE_USER, true, &user_id));
    return user_id;
}

static void make_policy_user(const char *username) {
    int64_t user_id = make_user(username);
    TEST_ASSERT_EQUAL_INT(0, db_authorization_set_user_mode(user_id, "policy"));
}

static void exec_sql(const char *sql) {
    sqlite3 *db = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_exec(db, sql, NULL, NULL, NULL));
}

void setUp(void) {
    saved_max_streams = g_config.max_streams;
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    exec_sql("DELETE FROM authz_group_grants;");
    exec_sql("DELETE FROM authz_group_members;");
    exec_sql("DELETE FROM authz_groups;");
    exec_sql("DELETE FROM authz_grants;");
    exec_sql("DELETE FROM users WHERE username != 'admin';");
    exec_sql("DELETE FROM audit_events;");
}

void tearDown(void) {
    g_config.web_auth_enabled = false;
    g_config.demo_mode = false;
    g_config.max_streams = saved_max_streams;
}

static bool audit_has_event(const char *action) {
    audit_query_t query = {.page = 1, .page_size = 100};
    safe_strcpy(query.action, action, sizeof(query.action), 0);
    safe_strcpy(query.outcome, "success", sizeof(query.outcome), 0);
    audit_page_t page;
    if (db_audit_query(&query, &page) != 0) return false;
    bool found = page.count > 0;
    db_audit_page_free(&page);
    return found;
}

void test_group_create_list_update_delete(void) {
    cJSON *created = call_handler_path(handle_post_authorization_group,
                                       HTTP_METHOD_POST,
                                       "/api/authorization/groups",
                                       "{\"name\":\"ops\",\"description\":\"Operators\"}",
                                       201);
    const cJSON *group = cJSON_GetObjectItemCaseSensitive(created, "group");
    const cJSON *uuid = cJSON_GetObjectItemCaseSensitive(group, "uuid");
    TEST_ASSERT_NOT_NULL(uuid);
    char uuid_copy[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(uuid_copy, uuid->valuestring, sizeof(uuid_copy), 0);
    cJSON_Delete(created);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.create"));

    /* Duplicate name conflicts. */
    cJSON *duplicate = call_handler_path(handle_post_authorization_group,
                                         HTTP_METHOD_POST,
                                         "/api/authorization/groups",
                                         "{\"name\":\"ops\"}",
                                         409);
    cJSON_Delete(duplicate);

    /* List includes the group with a member count. */
    cJSON *list = call_handler_path(handle_get_authorization_groups,
                                    HTTP_METHOD_GET,
                                    "/api/authorization/groups",
                                    NULL, 200);
    const cJSON *groups = cJSON_GetObjectItemCaseSensitive(list, "groups");
    TEST_ASSERT_TRUE(cJSON_IsArray(groups));
    bool saw_ops = false;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, groups) {
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (name && strcmp(name->valuestring, "ops") == 0) {
            saw_ops = true;
            TEST_ASSERT_EQUAL_INT(0,
                cJSON_GetObjectItemCaseSensitive(item, "member_count")->valueint);
        }
    }
    TEST_ASSERT_TRUE(saw_ops);
    cJSON_Delete(list);

    /* Rename. */
    char path[128];
    snprintf(path, sizeof(path), "/api/authorization/groups/%s", uuid_copy);
    cJSON *updated = call_handler_path(handle_put_authorization_group,
                                       HTTP_METHOD_PUT, path,
                                       "{\"name\":\"ops-renamed\"}",
                                       200);
    const cJSON *updated_group = cJSON_GetObjectItemCaseSensitive(updated, "group");
    TEST_ASSERT_EQUAL_STRING(
        "ops-renamed",
        cJSON_GetObjectItemCaseSensitive(updated_group, "name")->valuestring);
    cJSON_Delete(updated);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.update"));

    /* Unknown uuid 404. */
    cJSON *missing = call_handler_path(
        handle_put_authorization_group, HTTP_METHOD_PUT,
        "/api/authorization/groups/00000000-0000-4000-8000-000000000099",
        "{\"name\":\"nope\"}", 404);
    cJSON_Delete(missing);

    /* Delete. */
    cJSON *deleted = call_handler_path(handle_delete_authorization_group,
                                       HTTP_METHOD_DELETE, path,
                                       NULL, 200);
    cJSON_Delete(deleted);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.delete"));
    cJSON *after = call_handler_path(handle_get_authorization_groups,
                                     HTTP_METHOD_GET,
                                     "/api/authorization/groups",
                                     NULL, 200);
    cJSON_Delete(after); /* list must succeed even when empty */
    cJSON *gone = call_handler_path(handle_delete_authorization_group,
                                    HTTP_METHOD_DELETE, path, NULL, 404);
    cJSON_Delete(gone);
}

void test_group_members_roundtrip(void) {
    /* Create group via API. */
    cJSON *created = call_handler_path(handle_post_authorization_group,
                                       HTTP_METHOD_POST,
                                       "/api/authorization/groups",
                                       "{\"name\":\"viewers\"}", 201);
    const char *uuid = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(created, "group"), "uuid")->valuestring;
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(group_uuid, uuid, sizeof(group_uuid), 0);
    cJSON_Delete(created);

    int64_t user_id = make_user("alice");

    char path[128];
    snprintf(path, sizeof(path), "/api/authorization/groups/%s/members", group_uuid);
    char body[64];
    snprintf(body, sizeof(body), "{\"user_id\":%lld}", (long long)user_id);
    cJSON *added = call_handler_path(handle_post_authorization_group_member,
                                     HTTP_METHOD_POST, path, body, 201);
    cJSON_Delete(added);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.member_add"));

    /* Duplicate membership conflicts. */
    cJSON *again = call_handler_path(handle_post_authorization_group_member,
                                     HTTP_METHOD_POST, path, body, 409);
    cJSON_Delete(again);

    /* Unknown user. */
    cJSON *missing_user = call_handler_path(handle_post_authorization_group_member,
                                            HTTP_METHOD_POST, path,
                                            "{\"user_id\":999999}", 404);
    cJSON_Delete(missing_user);

    /* List shows the member. */
    cJSON *members = call_handler_path(handle_get_authorization_group_members,
                                       HTTP_METHOD_GET, path, NULL, 200);
    const cJSON *list = cJSON_GetObjectItemCaseSensitive(members, "members");
    TEST_ASSERT_TRUE(cJSON_IsArray(list));
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(list));
    cJSON_Delete(members);

    /* Remove. */
    char remove_path[160];
    snprintf(remove_path, sizeof(remove_path),
             "/api/authorization/groups/%s/members/%lld",
             group_uuid, (long long)user_id);
    cJSON *removed = call_handler_path(handle_delete_authorization_group_member,
                                       HTTP_METHOD_DELETE, remove_path,
                                       NULL, 200);
    cJSON_Delete(removed);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.member_remove"));

    cJSON *removed_again = call_handler_path(handle_delete_authorization_group_member,
                                             HTTP_METHOD_DELETE, remove_path,
                                             NULL, 404);
    cJSON_Delete(removed_again);

    /* Member count in list reflects removal. */
    members = call_handler_path(handle_get_authorization_group_members,
                                HTTP_METHOD_GET, path, NULL, 200);
    list = cJSON_GetObjectItemCaseSensitive(members, "members");
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetArraySize(list));
    cJSON_Delete(members);
}

void test_group_grant_crud_and_window_validation(void) {
    cJSON *created = call_handler_path(handle_post_authorization_group,
                                       HTTP_METHOD_POST,
                                       "/api/authorization/groups",
                                       "{\"name\":\"grants-test\"}", 201);
    const char *uuid = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(created, "group"), "uuid")->valuestring;
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(group_uuid, uuid, sizeof(group_uuid), 0);
    cJSON_Delete(created);

    char grants_path[128];
    snprintf(grants_path, sizeof(grants_path),
             "/api/authorization/groups/%s/grants", group_uuid);

    /* Missing role. */
    cJSON *missing = call_handler_path(handle_post_authorization_group_grant,
                                       HTTP_METHOD_POST, grants_path,
                                       "{\"scope_type\":\"all\"}", 400);
    cJSON_Delete(missing);

    /* Unknown role UUID (well-formed but absent). */
    cJSON *unknown = call_handler_path(handle_post_authorization_group_grant,
                                       HTTP_METHOD_POST, grants_path,
                                       "{\"role_uuid\":\"00000000-0000-4000-8000-000000000099\","
                                       "\"scope_type\":\"all\"}", 400);
    cJSON_Delete(unknown);

    /* Selector scope without a selector. */
    char body[512];
    snprintf(body, sizeof(body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"selector\"}",
             OPERATOR_ROLE_UUID);
    cJSON *no_selector = call_handler_path(handle_post_authorization_group_grant,
                                           HTTP_METHOD_POST, grants_path,
                                           body, 400);
    cJSON_Delete(no_selector);

    /* Malformed not_before. */
    snprintf(body, sizeof(body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"all\","
             "\"not_before\":\"tomorrow\"}",
             OPERATOR_ROLE_UUID);
    cJSON *bad_window = call_handler_path(handle_post_authorization_group_grant,
                                          HTTP_METHOD_POST, grants_path,
                                          body, 400);
    cJSON_Delete(bad_window);

    /* not_before >= not_after. */
    snprintf(body, sizeof(body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"all\","
             "\"not_before\":\"2030-01-02T00:00:00Z\","
             "\"not_after\":\"2030-01-01T00:00:00Z\"}",
             OPERATOR_ROLE_UUID);
    cJSON *inverted = call_handler_path(handle_post_authorization_group_grant,
                                        HTTP_METHOD_POST, grants_path,
                                        body, 400);
    cJSON_Delete(inverted);

    /* Invalid schedule_json. */
    snprintf(body, sizeof(body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"all\","
             "\"schedule_json\":\"{not-json\"}",
             OPERATOR_ROLE_UUID);
    cJSON *bad_schedule = call_handler_path(handle_post_authorization_group_grant,
                                            HTTP_METHOD_POST, grants_path,
                                            body, 400);
    cJSON_Delete(bad_schedule);

    /* Valid grant with a window and a schedule. */
    time_t future = time(NULL) + 7 * 24 * 3600;
    char not_after[21];
    iso_utc(future, not_after);
    snprintf(body, sizeof(body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"all\","
             "\"not_after\":\"%s\","
             "\"schedule_json\":{\"version\":1,\"timezone\":\"UTC\","
             "\"windows\":[{\"days\":[0,1,2,3,4,5,6],"
             "\"start\":\"00:00\",\"end\":\"23:59\"}]}}",
             OPERATOR_ROLE_UUID, not_after);
    cJSON *created_grant = call_handler_path(handle_post_authorization_group_grant,
                                             HTTP_METHOD_POST, grants_path,
                                             body, 201);
    const cJSON *grant = cJSON_GetObjectItemCaseSensitive(
        created_grant, "grant");
    const char *grant_uuid = cJSON_GetObjectItemCaseSensitive(grant, "uuid")->valuestring;
    TEST_ASSERT_NOT_NULL(grant_uuid);
    char grant_uuid_copy[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(grant_uuid_copy, grant_uuid, sizeof(grant_uuid_copy), 0);
    TEST_ASSERT_EQUAL_STRING(not_after,
        cJSON_GetObjectItemCaseSensitive(grant, "not_after")->valuestring);
    cJSON_Delete(created_grant);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.grant_create"));

    /* Duplicate grant conflicts. */
    cJSON *dup = call_handler_path(handle_post_authorization_group_grant,
                                   HTTP_METHOD_POST, grants_path,
                                   body, 409);
    cJSON_Delete(dup);

    /* Grant appears in list. */
    cJSON *list = call_handler_path(handle_get_authorization_group_grants,
                                    HTTP_METHOD_GET, grants_path, NULL, 200);
    cJSON *grants = cJSON_GetObjectItemCaseSensitive(list, "grants");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(grants));
    cJSON_Delete(list);

    /* Delete grant. */
    char delete_path[160];
    snprintf(delete_path, sizeof(delete_path),
             "/api/authorization/groups/%s/grants/%s", group_uuid,
             grant_uuid_copy);
    cJSON *deleted = call_handler_path(handle_delete_authorization_group_grant,
                                       HTTP_METHOD_DELETE, delete_path,
                                       NULL, 200);
    cJSON_Delete(deleted);
    TEST_ASSERT_TRUE(audit_has_event("authorization.groups.grant_delete"));

    cJSON *deleted_again = call_handler_path(handle_delete_authorization_group_grant,
                                             HTTP_METHOD_DELETE, delete_path,
                                             NULL, 404);
    cJSON_Delete(deleted_again);
}

void test_group_grant_drives_evaluation(void) {
    /* Group granted OPERATOR; member inherits, non-member does not. */
    make_policy_user("grp-member");
    make_policy_user("grp-outsider");

    cJSON *created = call_handler_path(handle_post_authorization_group,
                                       HTTP_METHOD_POST,
                                       "/api/authorization/groups",
                                       "{\"name\":\"eval-group\"}", 201);
    const char *uuid = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(created, "group"), "uuid")->valuestring;
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(group_uuid, uuid, sizeof(group_uuid), 0);
    cJSON_Delete(created);

    const int64_t member_id = lookup_user_id("grp-member");
    const int64_t outsider_id = lookup_user_id("grp-outsider");

    /* Add member. */
    char path[128];
    snprintf(path, sizeof(path), "/api/authorization/groups/%s/members",
             group_uuid);
    char body[64];
    snprintf(body, sizeof(body), "{\"user_id\":%lld}", (long long)member_id);
    cJSON *added = call_handler_path(handle_post_authorization_group_member,
                                     HTTP_METHOD_POST, path, body, 201);
    cJSON_Delete(added);

    /* Grant the admin role (carries users.manage) to the group, unexpired. */
    char grants_path[128];
    snprintf(grants_path, sizeof(grants_path),
             "/api/authorization/groups/%s/grants", group_uuid);
    char grant_body[256];
    snprintf(grant_body, sizeof(grant_body),
             "{\"role_uuid\":\"%s\",\"scope_type\":\"all\"}",
             ADMIN_ROLE_UUID);
    cJSON *grant_created = call_handler_path(handle_post_authorization_group_grant,
                                             HTTP_METHOD_POST, grants_path,
                                             grant_body, 201);
    cJSON_Delete(grant_created);

    /* Both the simulator and the evaluator agree the member is allowed. */
    char simulate_body[128];
    snprintf(simulate_body, sizeof(simulate_body),
             "{\"user_id\":%lld,\"action\":\"users.manage\"}",
             (long long)member_id);
    cJSON *sim = call_handler_path(handle_post_authorization_simulate,
                                   HTTP_METHOD_POST,
                                   "/api/authorization/simulate",
                                   simulate_body, 200);
    TEST_ASSERT_TRUE(cJSON_GetObjectItemCaseSensitive(sim, "allowed")->valueint != 0);
    cJSON_Delete(sim);

    snprintf(simulate_body, sizeof(simulate_body),
             "{\"user_id\":%lld,\"action\":\"users.manage\"}",
             (long long)outsider_id);
    sim = call_handler_path(handle_post_authorization_simulate,
                            HTTP_METHOD_POST,
                            "/api/authorization/simulate",
                            simulate_body, 200);
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetObjectItemCaseSensitive(sim, "allowed")->valueint);
    cJSON_Delete(sim);

    /* Cascade delete removes the group grant. */
    char delete_path[128];
    snprintf(delete_path, sizeof(delete_path),
             "/api/authorization/groups/%s", group_uuid);
    cJSON *deleted = call_handler_path(handle_delete_authorization_group,
                                       HTTP_METHOD_DELETE, delete_path,
                                       NULL, 200);
    TEST_ASSERT_EQUAL_INT(1,
        cJSON_GetObjectItemCaseSensitive(deleted, "deleted_grants")->valueint);
    TEST_ASSERT_EQUAL_INT(1,
        cJSON_GetObjectItemCaseSensitive(deleted, "deleted_members")->valueint);
    cJSON_Delete(deleted);

    sim = call_handler_path(handle_post_authorization_simulate,
                            HTTP_METHOD_POST,
                            "/api/authorization/simulate",
                            simulate_body, 200);
    /* outsider is not a member; behavior unchanged */
    cJSON_Delete(sim);
    /* member loses the group-derived access */
    snprintf(simulate_body, sizeof(simulate_body),
             "{\"user_id\":%lld,\"action\":\"users.manage\"}",
             (long long)member_id);
    sim = call_handler_path(handle_post_authorization_simulate,
                            HTTP_METHOD_POST,
                            "/api/authorization/simulate",
                            simulate_body, 200);
    TEST_ASSERT_EQUAL_INT(0, cJSON_GetObjectItemCaseSensitive(sim, "allowed")->valueint);
    cJSON_Delete(sim);
}

void test_user_grant_expiry_roundtrip(void) {
    int64_t user_id = make_user("expiry-user");
    TEST_ASSERT_EQUAL_INT(0, db_authorization_set_user_mode(user_id, "policy"));

    int64_t version = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version));

    /* Empty grant set first. */
    char path[128];
    snprintf(path, sizeof(path), "/api/authorization/users/%lld",
             (long long)user_id);
    char body[1024];
    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\",\"grants\":[]}",
             (long long)version);
    cJSON *resp = call_handler_path(handle_put_user_authorization,
                                    HTTP_METHOD_PUT, path, body, 200);
    cJSON_Delete(resp);

    int64_t version2 = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version2));

    /* Grant with a future expiry + schedule round-trips through GET. */
    time_t future = time(NULL) + 24 * 3600;
    char not_after[21];
    iso_utc(future, not_after);
    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\","
             "\"grants\":[{\"role_uuid\":\"%s\",\"scope\":{\"type\":\"all\"},"
             "\"not_after\":\"%s\","
             "\"schedule_json\":{\"version\":1,\"timezone\":\"UTC\","
             "\"windows\":[{\"days\":[0,1,2,3,4,5,6],"
             "\"start\":\"00:00\",\"end\":\"23:59\"}]}}]}",
             (long long)version2, ADMIN_ROLE_UUID, not_after);
    resp = call_handler_path(handle_put_user_authorization,
                             HTTP_METHOD_PUT, path, body, 200);
    cJSON_Delete(resp);

    cJSON *policy = call_handler_path(handle_get_user_authorization,
                                      HTTP_METHOD_GET, path, NULL, 200);
    const cJSON *grants = cJSON_GetObjectItemCaseSensitive(policy, "grants");
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(grants));
    const cJSON *grant = cJSON_GetArrayItem(grants, 0);
    TEST_ASSERT_EQUAL_STRING(
        not_after,
        cJSON_GetObjectItemCaseSensitive(grant, "not_after")->valuestring);
    cJSON *schedule = cJSON_GetObjectItemCaseSensitive(grant, "schedule_json");
    TEST_ASSERT_TRUE(cJSON_IsObject(schedule));
    cJSON_Delete(policy);

    /* Window boundaries are validated. */
    int64_t version3 = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version3));
    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\","
             "\"grants\":[{\"role_uuid\":\"%s\",\"scope\":{\"type\":\"all\"},"
             "\"not_before\":\"2030-06-01T00:00:00Z\","
             "\"not_after\":\"2030-05-01T00:00:00Z\"}]}",
             (long long)version3, ADMIN_ROLE_UUID);
    resp = call_handler_path(handle_put_user_authorization,
                             HTTP_METHOD_PUT, path, body, 400);
    cJSON_Delete(resp);

    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\","
             "\"grants\":[{\"role_uuid\":\"%s\",\"scope\":{\"type\":\"all\"},"
             "\"not_before\":\"next week\"}]}",
             (long long)version3, ADMIN_ROLE_UUID);
    resp = call_handler_path(handle_put_user_authorization,
                             HTTP_METHOD_PUT, path, body, 400);
    cJSON_Delete(resp);

    /* Malformed schedule rejected. */
    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\","
             "\"grants\":[{\"role_uuid\":\"%s\",\"scope\":{\"type\":\"all\"},"
             "\"schedule_json\":\"{nope\"}]}",
             (long long)version3, ADMIN_ROLE_UUID);
    resp = call_handler_path(handle_put_user_authorization,
                             HTTP_METHOD_PUT, path, body, 400);
    cJSON_Delete(resp);

    /* A past not_after makes the grant inert for the evaluator. */
    int64_t version4 = 0;
    TEST_ASSERT_EQUAL_INT(0, db_authorization_get_policy_version(&version4));
    char past[21];
    iso_utc(time(NULL) - 3600, past);
    snprintf(body, sizeof(body),
             "{\"expected_policy_version\":%lld,\"mode\":\"policy\","
             "\"grants\":[{\"role_uuid\":\"%s\",\"scope\":{\"type\":\"all\"},"
             "\"not_after\":\"%s\"}]}",
             (long long)version4, ADMIN_ROLE_UUID, past);
    resp = call_handler_path(handle_put_user_authorization,
                             HTTP_METHOD_PUT, path, body, 200);
    cJSON_Delete(resp);

    char simulate_body[128];
    snprintf(simulate_body, sizeof(simulate_body),
             "{\"user_id\":%lld,\"action\":\"users.manage\"}",
             (long long)user_id);
    cJSON *sim = call_handler_path(handle_post_authorization_simulate,
                                   HTTP_METHOD_POST,
                                   "/api/authorization/simulate",
                                   simulate_body, 200);
    TEST_ASSERT_EQUAL_INT(0,
        cJSON_GetObjectItemCaseSensitive(sim, "allowed")->valueint);
    cJSON_Delete(sim);
}

int main(void) {
    char source_path[1024];
    snprintf(source_path, sizeof(source_path), "%s", __FILE__);
    char *unit_dir = strrchr(source_path, '/');
    if (unit_dir) {
        *unit_dir = '\0';
        char *tests_dir = strrchr(source_path, '/');
        if (tests_dir) *tests_dir = '\0';
        char *root = strrchr(source_path, '/');
        if (root) {
            *root = '\0';
            char migrations_dir[1024];
            snprintf(migrations_dir, sizeof(migrations_dir),
                     "%s/db/migrations", source_path);
            setenv("LIGHTNVR_MIGRATIONS_DIR", migrations_dir, 1);
        }
    }

    if (mkdtemp(test_directory) == NULL) {
        fprintf(stderr, "FATAL: temporary directory setup failed\n");
        return 1;
    }
    snprintf(test_db_path, sizeof(test_db_path), "%s/groups.db",
             test_directory);
    if (atexit(cleanup_test_db_path) != 0) {
        cleanup_test_db_path();
        return 1;
    }
    if (init_database(test_db_path) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    if (db_auth_init() != 0) {
        fprintf(stderr, "FATAL: db_auth_init failed\n");
        shutdown_database();
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_group_create_list_update_delete);
    RUN_TEST(test_group_members_roundtrip);
    RUN_TEST(test_group_grant_crud_and_window_validation);
    RUN_TEST(test_group_grant_drives_evaluation);
    RUN_TEST(test_user_grant_expiry_roundtrip);
    int result = UNITY_END();
    shutdown_database();
    return result;
}
