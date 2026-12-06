/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_DB_OPERATOR_FLOOR_PLANS_H
#define LIGHTNVR_DB_OPERATOR_FLOOR_PLANS_H

#include <stdint.h>

#include "core/config.h"

#define OPERATOR_FLOOR_PLAN_NAME_MAX 128
#define OPERATOR_FLOOR_PLAN_MAX_VISIBLE 256
#define OPERATOR_FLOOR_PLAN_MAX_CAMERAS 1000
// Canonical sketch JSON is produced by the API layer; the database only
// bounds its size so a plan row can never approach the request cap.
#define OPERATOR_FLOOR_PLAN_SKETCH_MAX (256 * 1024)

typedef struct {
    char uuid[CAMERA_UUID_STRING_SIZE];
    char name[OPERATOR_FLOOR_PLAN_NAME_MAX];
    char location_uuid[CAMERA_UUID_STRING_SIZE];
    char parent_plan_uuid[CAMERA_UUID_STRING_SIZE];
    // Marker position of this plan on its parent, normalized 0..1.
    double parent_x;
    double parent_y;
    int canvas_width;
    int canvas_height;
    char background_mime[16];
    int sketch_bytes;
    int64_t revision;
    int64_t created_at;
    int64_t updated_at;
} operator_floor_plan_t;

typedef struct {
    char camera_uuid[CAMERA_UUID_STRING_SIZE];
    double x;
    double y;
    double rotation;
    double fov;
} operator_floor_plan_camera_t;

typedef enum {
    DB_OPERATOR_FLOOR_PLAN_OK = 0,
    DB_OPERATOR_FLOOR_PLAN_NOT_FOUND = -1,
    DB_OPERATOR_FLOOR_PLAN_INVALID = -2,
    DB_OPERATOR_FLOOR_PLAN_CONFLICT = -3,
    DB_OPERATOR_FLOOR_PLAN_STALE = -4,
    DB_OPERATOR_FLOOR_PLAN_LIMIT = -5,
    DB_OPERATOR_FLOOR_PLAN_ERROR = -6
} db_operator_floor_plan_result_t;

int db_operator_floor_plan_list(operator_floor_plan_t *plans, int max_count);
db_operator_floor_plan_result_t db_operator_floor_plan_get(
    const char *uuid, operator_floor_plan_t *plan);
int db_operator_floor_plan_camera_list(
    const char *plan_uuid, operator_floor_plan_camera_t *cameras,
    int max_count);
/**
 * sketch_json is the canonical layout sketch: NULL leaves the stored sketch
 * untouched on update (and stores none on create), an empty string clears
 * it, anything else replaces it. It must be at most
 * OPERATOR_FLOOR_PLAN_SKETCH_MAX bytes.
 */
db_operator_floor_plan_result_t db_operator_floor_plan_create(
    operator_floor_plan_t *plan,
    const operator_floor_plan_camera_t *cameras, int camera_count,
    const char *sketch_json);
db_operator_floor_plan_result_t db_operator_floor_plan_update(
    operator_floor_plan_t *plan,
    const operator_floor_plan_camera_t *cameras, int camera_count,
    int64_t expected_revision, const char *sketch_json);
/**
 * Load the stored sketch JSON into a malloc'd string owned by the caller.
 * *sketch_json is NULL when the plan has no sketch. Returns NOT_FOUND for an
 * unknown plan.
 */
db_operator_floor_plan_result_t db_operator_floor_plan_sketch_load(
    const char *uuid, char **sketch_json);
db_operator_floor_plan_result_t db_operator_floor_plan_delete(
    const char *uuid, int64_t expected_revision);
db_operator_floor_plan_result_t db_operator_floor_plan_set_background(
    const char *uuid, const char *background_mime);

#endif /* LIGHTNVR_DB_OPERATOR_FLOOR_PLANS_H */
