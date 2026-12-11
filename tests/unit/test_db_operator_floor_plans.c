/**
 * @file test_db_operator_floor_plans.c
 * @brief Shared operator building-plan persistence tests.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sqlite3.h>

#include "unity.h"
#include "database/db_core.h"
#include "database/db_operator_floor_plans.h"
#include "database/db_streams.h"
#include "utils/strings.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_operator_floor_plans.db"

static stream_config_t create_camera(const char *name) {
    stream_config_t camera;
    memset(&camera, 0, sizeof(camera));
    safe_strcpy(camera.name, name, sizeof(camera.name), 0);
    safe_strcpy(camera.url, "rtsp://camera/plan", sizeof(camera.url), 0);
    safe_strcpy(camera.codec, "h264", sizeof(camera.codec), 0);
    camera.enabled = true;
    camera.streaming_enabled = true;
    camera.width = 1920;
    camera.height = 1080;
    camera.fps = 25;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&camera));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name(name, &camera));
    return camera;
}

static operator_floor_plan_t make_plan(const char *name) {
    operator_floor_plan_t plan;
    memset(&plan, 0, sizeof(plan));
    safe_strcpy(plan.name, name, sizeof(plan.name), 0);
    plan.canvas_width = 1200;
    plan.canvas_height = 800;
    return plan;
}

void setUp(void) {
    sqlite3_exec(get_db_handle(), "DELETE FROM operator_floor_plans;",
                 NULL, NULL, NULL);
    sqlite3_exec(get_db_handle(), "DELETE FROM streams;", NULL, NULL, NULL);
}

void tearDown(void) {}

void test_create_update_and_delete_plan_camera_placements(void) {
    stream_config_t camera = create_camera("Front entrance");
    operator_floor_plan_t plan = make_plan("Main building");
    operator_floor_plan_camera_t marker = {0};
    safe_strcpy(marker.camera_uuid, camera.camera_uuid,
                sizeof(marker.camera_uuid), 0);
    marker.x = 0.5;
    marker.y = 0.9;
    marker.rotation = 180.0;
    marker.fov = 70.0;

    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&plan, &marker, 1, NULL));
    TEST_ASSERT_EQUAL_INT64(1, plan.revision);

    operator_floor_plan_t plans[4];
    TEST_ASSERT_EQUAL_INT(1, db_operator_floor_plan_list(plans, 4));
    operator_floor_plan_camera_t loaded[4];
    TEST_ASSERT_EQUAL_INT(1, db_operator_floor_plan_camera_list(
        plan.uuid, loaded, 4));
    TEST_ASSERT_EQUAL_STRING(camera.camera_uuid, loaded[0].camera_uuid);
    TEST_ASSERT_EQUAL_INT(900, (int)(loaded[0].y * 1000.0 + 0.5));

    marker.x = 0.2;
    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_update(&plan, &marker, 1, plan.revision, NULL));
    TEST_ASSERT_EQUAL_INT64(2, plan.revision);
    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_STALE,
        db_operator_floor_plan_delete(plan.uuid, 1));
    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_delete(plan.uuid, plan.revision));
}

static int reject_commit(void *context) {
    (void)context;
    return 1;
}

void test_plan_writes_require_a_successful_transaction(void) {
    sqlite3 *database = get_db_handle();
    operator_floor_plan_t existing = make_plan("Existing plan");
    operator_floor_plan_t new_plan = make_plan("New plan");
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&existing, NULL, 0, NULL));

    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_exec(database, "BEGIN;", NULL, NULL, NULL));
    db_operator_floor_plan_result_t create_result =
        db_operator_floor_plan_create(&new_plan, NULL, 0, NULL);
    db_operator_floor_plan_result_t update_result =
        db_operator_floor_plan_update(&existing, NULL, 0, 1, NULL);
    int outer_transaction_active = !sqlite3_get_autocommit(database);
    sqlite3_exec(database, "ROLLBACK;", NULL, NULL, NULL);
    TEST_ASSERT_TRUE(outer_transaction_active);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_ERROR, create_result);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_ERROR, update_result);

    sqlite3_commit_hook(database, reject_commit, NULL);
    create_result = db_operator_floor_plan_create(&new_plan, NULL, 0, NULL);
    update_result = db_operator_floor_plan_update(&existing, NULL, 0, 1, NULL);
    sqlite3_commit_hook(database, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_ERROR, create_result);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_ERROR, update_result);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(database));
    operator_floor_plan_t loaded;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_NOT_FOUND,
        db_operator_floor_plan_get(new_plan.uuid, &loaded));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(existing.uuid, &loaded));
    TEST_ASSERT_EQUAL_INT64(1, loaded.revision);
}

static int deny_recursive_query(void *context, int action, const char *first,
                                const char *second, const char *database,
                                const char *trigger) {
    (void)context;
    (void)first;
    (void)second;
    (void)database;
    (void)trigger;
    return action == SQLITE_RECURSIVE ? SQLITE_DENY : SQLITE_OK;
}

void test_parent_lookup_failure_rolls_back_update(void) {
    operator_floor_plan_t parent = make_plan("Parent");
    operator_floor_plan_t child = make_plan("Child");
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&parent, NULL, 0, NULL));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&child, NULL, 0, NULL));
    safe_strcpy(child.parent_plan_uuid, parent.uuid, sizeof(child.parent_plan_uuid), 0);

    sqlite3 *database = get_db_handle();
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_set_authorizer(database, deny_recursive_query, NULL));
    db_operator_floor_plan_result_t result =
        db_operator_floor_plan_update(&child, NULL, 0, 1, NULL);
    sqlite3_set_authorizer(database, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_ERROR, result);
    TEST_ASSERT_TRUE(sqlite3_get_autocommit(database));

    operator_floor_plan_t stored;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK, db_operator_floor_plan_get(child.uuid, &stored));
    TEST_ASSERT_EQUAL_STRING("", stored.parent_plan_uuid);
    TEST_ASSERT_EQUAL_INT64(1, stored.revision);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_update(&child, NULL, 0, 1, NULL));
}

void test_rejects_duplicate_or_out_of_bounds_placements(void) {
    stream_config_t camera = create_camera("Hallway");
    operator_floor_plan_t plan = make_plan("Invalid plan");
    operator_floor_plan_camera_t markers[2] = {0};
    for (int index = 0; index < 2; index++) {
        safe_strcpy(markers[index].camera_uuid, camera.camera_uuid,
                    sizeof(markers[index].camera_uuid), 0);
        markers[index].x = 0.5;
        markers[index].y = 0.5;
        markers[index].fov = 65.0;
    }
    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_INVALID,
        db_operator_floor_plan_create(&plan, markers, 2, NULL));
    plan = make_plan("Outside canvas");
    markers[0].x = 1.1;
    TEST_ASSERT_EQUAL_INT(
        DB_OPERATOR_FLOOR_PLAN_INVALID,
        db_operator_floor_plan_create(&plan, markers, 1, NULL));
}

void test_set_and_clear_background_without_revision_bump(void) {
    operator_floor_plan_t plan = make_plan("Warehouse");
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&plan, NULL, 0, NULL));
    TEST_ASSERT_EQUAL_STRING("", plan.background_mime);

    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_set_background(plan.uuid, "image/png"));
    operator_floor_plan_t current;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(plan.uuid, &current));
    TEST_ASSERT_EQUAL_STRING("image/png", current.background_mime);
    TEST_ASSERT_EQUAL_INT64(1, current.revision);

    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_INVALID,
        db_operator_floor_plan_set_background(plan.uuid, "image/svg+xml"));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_NOT_FOUND,
        db_operator_floor_plan_set_background(
            "00000000-0000-4000-8000-000000000000", "image/jpeg"));

    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_set_background(plan.uuid, NULL));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(plan.uuid, &current));
    TEST_ASSERT_EQUAL_STRING("", current.background_mime);
    TEST_ASSERT_EQUAL_INT64(1, current.revision);

    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_set_background(plan.uuid, "image/jpeg"));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_set_background(plan.uuid, ""));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(plan.uuid, &current));
    TEST_ASSERT_EQUAL_STRING("", current.background_mime);
    TEST_ASSERT_EQUAL_INT64(1, current.revision);
}

void test_sketch_is_stored_kept_and_cleared_with_revision(void) {
    operator_floor_plan_t plan = make_plan("Sketched");
    const char *sketch =
        "{\"version\":1,\"shapes\":[{\"id\":\"a\",\"type\":\"rect\","
        "\"tone\":\"slate\",\"x\":0.1,\"y\":0.1,\"w\":0.2,\"h\":0.2,"
        "\"filled\":true}]}";
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&plan, NULL, 0, sketch));
    TEST_ASSERT_EQUAL_INT((int)strlen(sketch), plan.sketch_bytes);

    char *loaded = NULL;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_sketch_load(plan.uuid, &loaded));
    TEST_ASSERT_NOT_NULL(loaded);
    TEST_ASSERT_EQUAL_STRING(sketch, loaded);
    free(loaded);

    // NULL leaves the sketch alone while other fields and the revision move.
    plan.canvas_width = 1600;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_update(&plan, NULL, 0, plan.revision, NULL));
    TEST_ASSERT_EQUAL_INT64(2, plan.revision);
    TEST_ASSERT_EQUAL_INT((int)strlen(sketch), plan.sketch_bytes);

    // An empty string clears it.
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_update(&plan, NULL, 0, plan.revision, ""));
    TEST_ASSERT_EQUAL_INT(0, plan.sketch_bytes);
    loaded = (char *)"stale";
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_sketch_load(plan.uuid, &loaded));
    TEST_ASSERT_NULL(loaded);

    // Oversized sketches never reach the row.
    char *huge = malloc(OPERATOR_FLOOR_PLAN_SKETCH_MAX + 2);
    TEST_ASSERT_NOT_NULL(huge);
    memset(huge, 'x', OPERATOR_FLOOR_PLAN_SKETCH_MAX + 1);
    huge[OPERATOR_FLOOR_PLAN_SKETCH_MAX + 1] = '\0';
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_INVALID,
        db_operator_floor_plan_update(&plan, NULL, 0, plan.revision, huge));
    free(huge);

    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_NOT_FOUND,
        db_operator_floor_plan_sketch_load(
            "00000000-0000-4000-8000-000000000000", &loaded));
}

void test_nests_plans_with_marker_position_and_rejects_cycles(void) {
    operator_floor_plan_t parent = make_plan("Site");
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&parent, NULL, 0, NULL));

    operator_floor_plan_t child = make_plan("North wing");
    safe_strcpy(child.parent_plan_uuid, parent.uuid,
                sizeof(child.parent_plan_uuid), 0);
    child.parent_x = 0.25;
    child.parent_y = 0.75;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_create(&child, NULL, 0, NULL));

    operator_floor_plan_t loaded;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(child.uuid, &loaded));
    TEST_ASSERT_EQUAL_STRING(parent.uuid, loaded.parent_plan_uuid);
    TEST_ASSERT_EQUAL_INT(250, (int)(loaded.parent_x * 1000.0 + 0.5));
    TEST_ASSERT_EQUAL_INT(750, (int)(loaded.parent_y * 1000.0 + 0.5));

    // Repositioning the marker is an ordinary update.
    child.parent_x = 0.7;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_update(&child, NULL, 0, child.revision, NULL));
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_OK,
        db_operator_floor_plan_get(child.uuid, &loaded));
    TEST_ASSERT_EQUAL_INT(700, (int)(loaded.parent_x * 1000.0 + 0.5));

    // Pointing the site at its own child closes a cycle.
    safe_strcpy(parent.parent_plan_uuid, child.uuid,
                sizeof(parent.parent_plan_uuid), 0);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_CONFLICT,
        db_operator_floor_plan_update(&parent, NULL, 0, parent.revision, NULL));

    // A plan cannot be its own parent.
    safe_strcpy(parent.parent_plan_uuid, parent.uuid,
                sizeof(parent.parent_plan_uuid), 0);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_CONFLICT,
        db_operator_floor_plan_update(&parent, NULL, 0, parent.revision, NULL));

    // Unknown parents fail through the foreign key.
    operator_floor_plan_t orphan = make_plan("Orphan");
    safe_strcpy(orphan.parent_plan_uuid,
                "00000000-0000-4000-8000-000000000000",
                sizeof(orphan.parent_plan_uuid), 0);
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_CONFLICT,
        db_operator_floor_plan_create(&orphan, NULL, 0, NULL));

    // Out-of-range marker positions are rejected before storage.
    orphan.parent_x = 1.5;
    TEST_ASSERT_EQUAL_INT(DB_OPERATOR_FLOOR_PLAN_INVALID,
        db_operator_floor_plan_create(&orphan, NULL, 0, NULL));
}

int main(void) {
    unlink(TEST_DB_PATH);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_create_update_and_delete_plan_camera_placements);
    RUN_TEST(test_plan_writes_require_a_successful_transaction);
    RUN_TEST(test_parent_lookup_failure_rolls_back_update);
    RUN_TEST(test_rejects_duplicate_or_out_of_bounds_placements);
    RUN_TEST(test_set_and_clear_background_without_revision_bump);
    RUN_TEST(test_sketch_is_stored_kept_and_cleared_with_revision);
    RUN_TEST(test_nests_plans_with_marker_position_and_rejects_cycles);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
