/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <ctype.h>

#define LOG_COMPONENT "ExclusionZonesAPI"
#include "core/logger.h"
#include "web/api_handlers_exclusion_zones.h"
#include "web/api_handlers.h"
#include "web/request_response.h"
#include "web/httpd_utils.h"
#include "web/audit_log.h"
#include "core/config.h"
#include "utils/strings.h"
#include "utils/uuid.h"
#include "database/db_exclusion_zones.h"
#include <cjson/cJSON.h>

#define EXCLUSION_ZONES_SUFFIX "/exclusion-zones"

/**
 * Extract the stream name from /api/streams/<stream>/exclusion-zones[...].
 * The remainder ("/<id>"), if present, is copied to id_out.
 * Returns 0 on success, -1 on malformed paths.
 */
static int extract_stream_and_id(const http_request_t *req,
                                 char *stream_name, size_t stream_size,
                                 char *id_out, size_t id_out_size) {
    char path[MAX_PATH_LENGTH];
    if (http_request_extract_path_param(req, "/api/streams/", path, sizeof(path)) != 0) {
        return -1;
    }

    char *marker = strstr(path, EXCLUSION_ZONES_SUFFIX);
    if (!marker) return -1;

    size_t stream_len = (size_t)(marker - path);
    if (stream_len == 0 || stream_len >= stream_size) return -1;
    /* Stream names are single path segments. */
    if (memchr(path, '/', stream_len) != NULL) return -1;

    memcpy(stream_name, path, stream_len);
    stream_name[stream_len] = '\0';

    const char *remainder = marker + strlen(EXCLUSION_ZONES_SUFFIX);
    if (remainder[0] == '\0') {
        if (id_out) id_out[0] = '\0';
        return 0;
    }
    if (remainder[0] != '/' || remainder[1] == '\0') return -1;
    const char *id = remainder + 1;
    if (strchr(id, '/') != NULL) return -1;
    if (id_out) {
        if (strlen(id) >= id_out_size) return -1;
        safe_strcpy(id_out, id, id_out_size, 0);
    }
    return 0;
}

/**
 * Audit an exclusion-zone mutation. Uses the same principal resolution as
 * other stream-scoped handlers; when the principal cannot be resolved the
 * audit row is still written with a NULL principal.
 */
static void audit_exclusion_zone(const http_request_t *req,
                                 const char *operation,
                                 const char *zone_id,
                                 const char *stream_name,
                                 const char *name,
                                 const char *outcome) {
    user_t user;
    user_t *user_ptr = NULL;
    if (httpd_get_authenticated_user(req, &user) == 1) {
        user_ptr = &user;
    }
    cJSON *context = cJSON_CreateObject();
    if (context) {
        if (stream_name) cJSON_AddStringToObject(context, "stream_name", stream_name);
        if (name) cJSON_AddStringToObject(context, "name", name);
    }
    audit_log_operation(req, user_ptr, "camera.configure", "exclusion_zone",
                        zone_id, operation, outcome ? outcome : "success",
                        context);
    cJSON_Delete(context);
}

static cJSON *zone_to_json(const exclusion_zone_t *zone) {
    cJSON *obj = cJSON_CreateObject();
    if (!obj) return NULL;
    cJSON_AddStringToObject(obj, "id", zone->id);
    cJSON_AddStringToObject(obj, "stream_name", zone->stream_name);
    cJSON_AddStringToObject(obj, "name", zone->name);

    cJSON *polygon = cJSON_CreateArray();
    if (polygon) {
        for (int i = 0; i < zone->polygon_count; i++) {
            cJSON *point = cJSON_CreateObject();
            if (!point) continue;
            cJSON_AddNumberToObject(point, "x", zone->polygon[i].x);
            cJSON_AddNumberToObject(point, "y", zone->polygon[i].y);
            cJSON_AddItemToArray(polygon, point);
        }
        cJSON_AddItemToObject(obj, "polygon", polygon);
    }

    cJSON_AddNumberToObject(obj, "created_at", (double)zone->created_at);
    cJSON_AddNumberToObject(obj, "updated_at", (double)zone->updated_at);
    return obj;
}

/**
 * Parse and validate the "polygon" member of a zone JSON object.
 * Rejects non-numeric, non-finite, out-of-range and self-intersecting input.
 */
static bool parse_polygon(const cJSON *polygon, zone_point_t *points, int *count) {
    if (!polygon || !cJSON_IsArray(polygon)) return false;

    int n = cJSON_GetArraySize(polygon);
    if (n < MIN_ZONE_POINTS || n > MAX_ZONE_POINTS) return false;

    *count = 0;
    for (int i = 0; i < n; i++) {
        cJSON *point = cJSON_GetArrayItem(polygon, i);
        cJSON *x = point ? cJSON_GetObjectItem(point, "x") : NULL;
        cJSON *y = point ? cJSON_GetObjectItem(point, "y") : NULL;

        if (!x || !cJSON_IsNumber(x) || !y || !cJSON_IsNumber(y)) return false;

        /* Validate before narrowing: out-of-range doubles can round to 0/1
         * as floats, and very large finite values can overflow. */
        double x_val = x->valuedouble;
        double y_val = y->valuedouble;
        if (!isfinite(x_val) || !isfinite(y_val) ||
            x_val < 0.0 || x_val > 1.0 ||
            y_val < 0.0 || y_val > 1.0) {
            return false;
        }

        points[*count].x = (float)x_val;
        points[*count].y = (float)y_val;
        (*count)++;
    }

    return exclusion_zone_polygon_valid(points, *count);
}

static bool parse_common_fields(cJSON *json, char *name, size_t name_size,
                                zone_point_t *points, int *point_count,
                                http_response_t *res) {
    cJSON *name_json = cJSON_GetObjectItem(json, "name");
    if (!name_json || !cJSON_IsString(name_json) || !name_json->valuestring ||
        name_json->valuestring[0] == '\0' ||
        strlen(name_json->valuestring) >= name_size) {
        http_response_set_json_error(res, 400,
            "Zone name must be a non-empty string shorter than 64 characters");
        return false;
    }
    safe_strcpy(name, name_json->valuestring, name_size, 0);

    cJSON *polygon = cJSON_GetObjectItem(json, "polygon");
    if (!polygon || !cJSON_IsArray(polygon)) {
        http_response_set_json_error(res, 400,
            "Zone polygon must be an array of 3 to 32 points");
        return false;
    }
    if (!parse_polygon(polygon, points, point_count)) {
        http_response_set_json_error(res, 400,
            "Zone polygon must have 3 to 32 points with coordinates in [0.0, 1.0], "
            "no repeated vertices and no self-intersections");
        return false;
    }
    return true;
}

/**
 * Handler for GET /api/streams/:stream_name/exclusion-zones
 */
void handle_get_exclusion_zones(const http_request_t *req, http_response_t *res) {
    char stream_name[MAX_STREAM_NAME];
    if (extract_stream_and_id(req, stream_name, sizeof(stream_name), NULL, 0) != 0) {
        http_response_set_json_error(res, 400, "Invalid stream name");
        return;
    }
    if (!httpd_authorize_stream_action(req, res, AUTHZ_CAMERA_CONFIGURE,
                                       stream_name)) return;

    log_info("GET /api/streams/%s/exclusion-zones", stream_name);

    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    int count = list_exclusion_zones(stream_name, zones, MAX_EXCLUSION_ZONES_PER_STREAM);
    if (count < 0) {
        http_response_set_json_error(res, 500, "Failed to list exclusion zones");
        return;
    }

    cJSON *response = cJSON_CreateObject();
    if (!response) {
        http_response_set_json_error(res, 500, "Failed to create JSON response");
        return;
    }

    cJSON *zones_array = cJSON_CreateArray();
    if (!zones_array) {
        cJSON_Delete(response);
        http_response_set_json_error(res, 500, "Failed to create exclusion zones array");
        return;
    }

    for (int i = 0; i < count; i++) {
        cJSON *item = zone_to_json(&zones[i]);
        if (item) {
            cJSON_AddItemToArray(zones_array, item);
        }
    }
    cJSON_AddItemToObject(response, "exclusion_zones", zones_array);

    char *json_str = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);

    if (json_str) {
        http_response_set_json(res, 200, json_str);
        free(json_str);
    } else {
        http_response_set_json_error(res, 500, "Failed to serialize JSON");
    }
}

/**
 * Handler for POST /api/streams/:stream_name/exclusion-zones
 * Creates a new exclusion zone or updates the existing zone with the same
 * name for this stream (save-by-name semantics).
 */
void handle_post_exclusion_zones(const http_request_t *req, http_response_t *res) {
    char stream_name[MAX_STREAM_NAME];
    if (extract_stream_and_id(req, stream_name, sizeof(stream_name), NULL, 0) != 0) {
        http_response_set_json_error(res, 400, "Invalid stream name");
        return;
    }
    if (!httpd_authorize_stream_action(req, res, AUTHZ_CAMERA_CONFIGURE,
                                       stream_name)) return;

    log_info("POST /api/streams/%s/exclusion-zones", stream_name);

    cJSON *json = httpd_parse_json_body(req);
    if (!json) {
        http_response_set_json_error(res, 400, "Invalid JSON in request body");
        return;
    }

    char name[MAX_EXCLUSION_ZONE_NAME];
    zone_point_t points[MAX_ZONE_POINTS];
    int point_count = 0;
    if (!parse_common_fields(json, name, sizeof(name), points, &point_count, res)) {
        cJSON_Delete(json);
        return;
    }

    /* Optional client-provided id; otherwise one is generated. */
    char id_override[MAX_EXCLUSION_ZONE_ID] = {0};
    cJSON *id_json = cJSON_GetObjectItem(json, "id");
    if (id_json) {
        if (!cJSON_IsString(id_json) || !id_json->valuestring ||
            id_json->valuestring[0] == '\0' ||
            strlen(id_json->valuestring) >= MAX_EXCLUSION_ZONE_ID) {
            cJSON_Delete(json);
            http_response_set_json_error(res, 400, "Invalid zone id");
            return;
        }
        safe_strcpy(id_override, id_json->valuestring, sizeof(id_override), 0);
    }
    cJSON_Delete(json);

    if (id_override[0] != '\0') {
        exclusion_zone_t existing;
        int found = get_exclusion_zone(id_override, NULL, &existing);
        if (found < 0) {
            http_response_set_json_error(res, 500, "Failed to look up exclusion zone");
            return;
        }
        if (found == 1) {
            http_response_set_json_error(res, 409, "Exclusion zone id already exists");
            return;
        }
    }

    char id_out[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    int rc = save_exclusion_zone(stream_name, name, points, point_count,
                                 id_override[0] ? id_override : NULL,
                                 id_out, sizeof(id_out), &created);
    if (rc < 0) {
        audit_exclusion_zone(req, "exclusion_zone.create", id_override[0] ? id_override : "",
                             stream_name, name, "failure");
        http_response_set_json_error(res, 500, "Failed to save exclusion zone");
        return;
    }

    audit_exclusion_zone(req, created ? "exclusion_zone.create" : "exclusion_zone.update",
                         id_out, stream_name, name, "success");

    cJSON *response = cJSON_CreateObject();
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddStringToObject(response, "id", id_out);
    cJSON_AddBoolToObject(response, "created", created);
    cJSON_AddStringToObject(response, "message",
                            created ? "Exclusion zone created" : "Exclusion zone updated");

    char *json_str = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);

    if (json_str) {
        http_response_set_json(res, 200, json_str);
        free(json_str);
    } else {
        http_response_set_json_error(res, 500, "Failed to serialize JSON");
    }
}

/**
 * Handler for PUT /api/streams/:stream_name/exclusion-zones/:id
 */
void handle_put_exclusion_zone(const http_request_t *req, http_response_t *res) {
    char stream_name[MAX_STREAM_NAME];
    char id[MAX_EXCLUSION_ZONE_ID];
    if (extract_stream_and_id(req, stream_name, sizeof(stream_name),
                              id, sizeof(id)) != 0 || id[0] == '\0') {
        http_response_set_json_error(res, 400, "Invalid stream name or zone id");
        return;
    }
    if (!httpd_authorize_stream_action(req, res, AUTHZ_CAMERA_CONFIGURE,
                                       stream_name)) return;

    log_info("PUT /api/streams/%s/exclusion-zones/%s", stream_name, id);

    exclusion_zone_t existing;
    int found = get_exclusion_zone(id, stream_name, &existing);
    if (found < 0) {
        http_response_set_json_error(res, 500, "Failed to look up exclusion zone");
        return;
    }
    if (found == 0) {
        http_response_set_json_error(res, 404, "Exclusion zone not found");
        return;
    }

    cJSON *json = httpd_parse_json_body(req);
    if (!json) {
        http_response_set_json_error(res, 400, "Invalid JSON in request body");
        return;
    }

    char name[MAX_EXCLUSION_ZONE_NAME];
    zone_point_t points[MAX_ZONE_POINTS];
    int point_count = 0;
    if (!parse_common_fields(json, name, sizeof(name), points, &point_count, res)) {
        cJSON_Delete(json);
        return;
    }
    cJSON_Delete(json);

    int rc = update_exclusion_zone(id, stream_name, name, points, point_count);
    if (rc == 2) {
        audit_exclusion_zone(req, "exclusion_zone.update", id, stream_name, name, "failure");
        http_response_set_json_error(res, 409,
                                     "Another exclusion zone with this name already exists");
        return;
    }
    if (rc == 0) {
        http_response_set_json_error(res, 404, "Exclusion zone not found");
        return;
    }
    if (rc < 0) {
        audit_exclusion_zone(req, "exclusion_zone.update", id, stream_name, name, "failure");
        http_response_set_json_error(res, 500, "Failed to update exclusion zone");
        return;
    }

    audit_exclusion_zone(req, "exclusion_zone.update", id, stream_name, name, "success");

    cJSON *response = cJSON_CreateObject();
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddStringToObject(response, "id", id);
    cJSON_AddStringToObject(response, "message", "Exclusion zone updated");

    char *json_str = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);

    if (json_str) {
        http_response_set_json(res, 200, json_str);
        free(json_str);
    } else {
        http_response_set_json_error(res, 500, "Failed to serialize JSON");
    }
}

/**
 * Handler for DELETE /api/streams/:stream_name/exclusion-zones/:id
 */
void handle_delete_exclusion_zone(const http_request_t *req, http_response_t *res) {
    char stream_name[MAX_STREAM_NAME];
    char id[MAX_EXCLUSION_ZONE_ID];
    if (extract_stream_and_id(req, stream_name, sizeof(stream_name),
                              id, sizeof(id)) != 0 || id[0] == '\0') {
        http_response_set_json_error(res, 400, "Invalid stream name or zone id");
        return;
    }
    if (!httpd_authorize_stream_action(req, res, AUTHZ_CAMERA_CONFIGURE,
                                       stream_name)) return;

    log_info("DELETE /api/streams/%s/exclusion-zones/%s", stream_name, id);

    exclusion_zone_t existing;
    if (get_exclusion_zone(id, stream_name, &existing) != 1) {
        http_response_set_json_error(res, 404, "Exclusion zone not found");
        return;
    }

    int rc = delete_exclusion_zone(id, stream_name);
    if (rc <= 0) {
        audit_exclusion_zone(req, "exclusion_zone.delete", id, stream_name,
                             existing.name, "failure");
        http_response_set_json_error(res, rc == 0 ? 404 : 500,
                                     rc == 0 ? "Exclusion zone not found"
                                             : "Failed to delete exclusion zone");
        return;
    }

    audit_exclusion_zone(req, "exclusion_zone.delete", id, stream_name,
                         existing.name, "success");

    cJSON *response = cJSON_CreateObject();
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddStringToObject(response, "message", "Exclusion zone deleted");

    char *json_str = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);

    if (json_str) {
        http_response_set_json(res, 200, json_str);
        free(json_str);
    } else {
        http_response_set_json_error(res, 500, "Failed to serialize JSON");
    }
}
