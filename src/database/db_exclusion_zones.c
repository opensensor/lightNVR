/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#define _GNU_SOURCE

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sqlite3.h>
#include <stdbool.h>

#include "database/db_exclusion_zones.h"
#include "database/db_core.h"
#include "core/logger.h"
#include "utils/strings.h"
#include "utils/uuid.h"

/**
 * Serialize polygon to the same JSON format used by detection_zones.polygon:
 * [{"x":0.100000,"y":0.200000}, ...]
 */
static int polygon_to_json(const zone_point_t *polygon, int count, char *json_out, size_t max_len) {
    if (!polygon || count <= 0 || !json_out || max_len == 0) {
        return -1;
    }

    size_t offset = 0;
    int written;

    written = snprintf(json_out + offset, max_len - offset, "[");
    if (written < 0 || (size_t)written >= max_len - offset) { return -1; }
    offset += (size_t)written;

    for (int i = 0; i < count; i++) {
        if (i > 0) {
            written = snprintf(json_out + offset, max_len - offset, ",");
            if (written < 0 || (size_t)written >= max_len - offset) { return -1; }
            offset += (size_t)written;
        }
        written = snprintf(json_out + offset, max_len - offset,
                           "{\"x\":%.6f,\"y\":%.6f}",
                           polygon[i].x, polygon[i].y);
        if (written < 0 || (size_t)written >= max_len - offset) { return -1; }
        offset += (size_t)written;
    }

    written = snprintf(json_out + offset, max_len - offset, "]");
    if (written < 0 || (size_t)written >= max_len - offset) { return -1; }

    return 0;
}

/**
 * Parse JSON polygon string to points array (same format as detection_zones).
 */
static int json_to_polygon(const char *json, zone_point_t *polygon, int *count, int max_points) {
    if (!json || !polygon || !count) {
        return -1;
    }

    *count = 0;
    const char *p = json;

    while (*p && *p != '[') p++;
    if (*p != '[') return -1;
    p++;

    while (*p && *count < max_points) {
        while (*p && (*p == ' ' || *p == ',' || *p == '\n' || *p == '\r')) p++;
        if (*p == ']') break;
        if (*p != '{') return -1;

        float x, y;
        if (sscanf(p, "{\"x\":%f,\"y\":%f}", &x, &y) == 2) { // NOLINT(cert-err34-c)
            polygon[*count].x = x;
            polygon[*count].y = y;
            (*count)++;

            while (*p && *p != '}') p++;
            if (*p == '}') p++;
        } else {
            return -1;
        }
    }

    return 0;
}

/* Cross product of (b - a) x (c - a); >0 counter-clockwise, <0 clockwise. */
static double polygon_orient(const zone_point_t *a, const zone_point_t *b,
                             const zone_point_t *c) {
    return ((double)b->x - a->x) * ((double)c->y - a->y) -
           ((double)b->y - a->y) * ((double)c->x - a->x);
}

static int orientation_sign(double value) {
    const double eps = 1e-12;
    if (value > eps) return 1;
    if (value < -eps) return -1;
    return 0;
}

static bool on_segment(const zone_point_t *a, const zone_point_t *b,
                       const zone_point_t *p) {
    return p->x >= fmin((double)a->x, (double)b->x) &&
           p->x <= fmax((double)a->x, (double)b->x) &&
           p->y >= fmin((double)a->y, (double)b->y) &&
           p->y <= fmax((double)a->y, (double)b->y);
}

/* Note: inclusion zones (db_zones.c) do NOT check self-intersection; this
 * module does, because a self-intersecting polygon has no well-defined
 * interior for containment tests. */
static bool segments_intersect(const zone_point_t *a, const zone_point_t *b,
                               const zone_point_t *c, const zone_point_t *d) {
    int s1 = orientation_sign(polygon_orient(a, b, c));
    int s2 = orientation_sign(polygon_orient(a, b, d));
    int s3 = orientation_sign(polygon_orient(c, d, a));
    int s4 = orientation_sign(polygon_orient(c, d, b));

    if (s1 != s2 && s3 != s4 && s1 && s2 && s3 && s4) {
        return true;  /* proper crossing */
    }
    if (s1 == 0 && on_segment(a, b, c)) return true;
    if (s2 == 0 && on_segment(a, b, d)) return true;
    if (s3 == 0 && on_segment(c, d, a)) return true;
    if (s4 == 0 && on_segment(c, d, b)) return true;
    return false;
}

static bool polygon_self_intersects(const zone_point_t *p, int n) {
    for (int i = 0; i < n; i++) {
        int i_next = (i + 1) % n;
        for (int j = i + 1; j < n; j++) {
            int j_next = (j + 1) % n;
            /* Skip adjacent edge pairs (they share a vertex by construction). */
            if (i == j || i_next == j || j_next == i) {
                continue;
            }
            if (segments_intersect(&p[i], &p[i_next], &p[j], &p[j_next])) {
                return true;
            }
        }
    }
    return false;
}

bool exclusion_zone_polygon_valid(const zone_point_t *polygon, int count) {
    if (!polygon) return false;
    if (count < MIN_ZONE_POINTS || count > MAX_ZONE_POINTS) return false;

    for (int i = 0; i < count; i++) {
        float x = polygon[i].x;
        float y = polygon[i].y;
        if (!isfinite(x) || !isfinite(y)) return false;
        if (x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f) return false;
    }

    /* Reject repeated vertices outright (also catches zero-length edges). */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (polygon[i].x == polygon[j].x && polygon[i].y == polygon[j].y) {
                return false;
            }
        }
    }

    if (polygon_self_intersects(polygon, count)) {
        return false;
    }

    return true;
}

static bool stream_name_valid(const char *stream_name) {
    if (!stream_name || !stream_name[0]) return false;
    size_t len = strlen(stream_name);
    if (len >= MAX_STREAM_NAME) return false;
    /* Stream names are single URL path segments. */
    for (size_t i = 0; i < len; i++) {
        if (stream_name[i] == '/' || stream_name[i] == '?' || stream_name[i] == '#') {
            return false;
        }
    }
    return true;
}

static bool name_valid(const char *name) {
    if (!name) return false;
    size_t len = strlen(name);
    return len > 0 && len < MAX_EXCLUSION_ZONE_NAME;
}

int save_exclusion_zone(const char *stream_name, const char *name,
                        const zone_point_t *polygon, int polygon_count,
                        const char *id_override, char *id_out, size_t id_out_size,
                        bool *created_out) {
    if (id_out && id_out_size > 0) id_out[0] = '\0';
    if (created_out) *created_out = false;

    if (!stream_name_valid(stream_name) || !name_valid(name) ||
        id_out_size == 0 || !id_out) {
        log_error("Invalid parameters for save_exclusion_zone");
        return -1;
    }
    if (!exclusion_zone_polygon_valid(polygon, polygon_count)) {
        log_error("Invalid exclusion zone polygon (count=%d)", polygon_count);
        return -1;
    }
    if (id_override && strlen(id_override) >= MAX_EXCLUSION_ZONE_ID) {
        log_error("Exclusion zone id override too long");
        return -1;
    }

    char polygon_json[2048];
    if (polygon_to_json(polygon, polygon_count, polygon_json, sizeof(polygon_json)) != 0) {
        log_error("Failed to serialize exclusion zone polygon");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    char existing_id[MAX_EXCLUSION_ZONE_ID] = {0};
    sqlite3_stmt *stmt = NULL;
    const char *find_sql =
        "SELECT id FROM exclusion_zones WHERE stream_name = ? AND name = ?;";
    int rc = sqlite3_prepare_v2(db, find_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone lookup: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, name, -1, SQLITE_STATIC);
    bool exists = false;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char *id = (const char *)sqlite3_column_text(stmt, 0);
        if (id) {
            safe_strcpy(existing_id, id, sizeof(existing_id), 0);
            exists = true;
        }
    }
    sqlite3_finalize(stmt);

    time_t now = time(NULL);

    if (exists) {
        const char *update_sql =
            "UPDATE exclusion_zones SET polygon = ?, updated_at = ? WHERE id = ?;";
        rc = sqlite3_prepare_v2(db, update_sql, -1, &stmt, NULL);
        if (rc != SQLITE_OK) {
            log_error("Failed to prepare exclusion zone update: %s", sqlite3_errmsg(db));
            return -1;
        }
        sqlite3_bind_text(stmt, 1, polygon_json, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(stmt, 2, (sqlite3_int64)now);
        sqlite3_bind_text(stmt, 3, existing_id, -1, SQLITE_STATIC);
        rc = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE) {
            log_error("Failed to update exclusion zone %s: %s", existing_id, sqlite3_errmsg(db));
            return -1;
        }
        safe_strcpy(id_out, existing_id, id_out_size, 0);
        if (created_out) *created_out = false;
        return 0;
    }

    char new_id[MAX_EXCLUSION_ZONE_ID];
    if (id_override && id_override[0] != '\0') {
        safe_strcpy(new_id, id_override, sizeof(new_id), 0);
    } else if (lightnvr_uuid_generate_v4(new_id) != 0) {
        log_error("Failed to generate exclusion zone id");
        return -1;
    }

    const char *insert_sql =
        "INSERT INTO exclusion_zones (id, stream_name, name, polygon, created_at, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?);";
    rc = sqlite3_prepare_v2(db, insert_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone insert: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, new_id, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, stream_name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 4, polygon_json, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, (sqlite3_int64)now);
    sqlite3_bind_int64(stmt, 6, (sqlite3_int64)now);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to insert exclusion zone %s: %s", new_id, sqlite3_errmsg(db));
        return -1;
    }

    safe_strcpy(id_out, new_id, id_out_size, 0);
    if (created_out) *created_out = true;
    return 1;
}

int update_exclusion_zone(const char *id, const char *stream_name,
                          const char *name, const zone_point_t *polygon,
                          int polygon_count) {
    if (!id || !id[0] || !stream_name_valid(stream_name) || !name_valid(name)) {
        log_error("Invalid parameters for update_exclusion_zone");
        return -1;
    }
    if (!exclusion_zone_polygon_valid(polygon, polygon_count)) {
        log_error("Invalid exclusion zone polygon (count=%d)", polygon_count);
        return -1;
    }

    char polygon_json[2048];
    if (polygon_to_json(polygon, polygon_count, polygon_json, sizeof(polygon_json)) != 0) {
        log_error("Failed to serialize exclusion zone polygon");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    const char *update_sql =
        "UPDATE exclusion_zones SET name = ?, polygon = ?, updated_at = ? "
        "WHERE id = ? AND stream_name = ?;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, update_sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone update: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, polygon_json, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 3, (sqlite3_int64)time(NULL));
    sqlite3_bind_text(stmt, 4, id, -1, SQLITE_STATIC);
    sqlite3_bind_text(stmt, 5, stream_name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    int extended = sqlite3_extended_errcode(db);
    sqlite3_finalize(stmt);

    if (rc == SQLITE_CONSTRAINT ||
        (rc != SQLITE_DONE && extended == SQLITE_CONSTRAINT_UNIQUE)) {
        return 2;  /* another zone in this stream already uses that name */
    }
    if (rc != SQLITE_DONE) {
        log_error("Failed to update exclusion zone %s: %s", id, sqlite3_errmsg(db));
        return -1;
    }
    int changed = sqlite3_changes(db);
    return changed > 0 ? 1 : 0;
}

static int row_to_exclusion_zone(sqlite3_stmt *stmt, exclusion_zone_t *zone) {
    memset(zone, 0, sizeof(*zone));

    const char *id = (const char *)sqlite3_column_text(stmt, 0);
    const char *stream = (const char *)sqlite3_column_text(stmt, 1);
    const char *name = (const char *)sqlite3_column_text(stmt, 2);
    const char *polygon_json = (const char *)sqlite3_column_text(stmt, 3);

    if (!id || !stream || !name || !polygon_json) return -1;

    safe_strcpy(zone->id, id, sizeof(zone->id), 0);
    safe_strcpy(zone->stream_name, stream, sizeof(zone->stream_name), 0);
    safe_strcpy(zone->name, name, sizeof(zone->name), 0);
    zone->created_at = sqlite3_column_int64(stmt, 4);
    zone->updated_at = sqlite3_column_int64(stmt, 5);

    int count = 0;
    if (json_to_polygon(polygon_json, zone->polygon, &count, MAX_ZONE_POINTS) != 0) {
        log_warn("Failed to parse polygon for exclusion zone %s", zone->id);
        return -1;
    }
    zone->polygon_count = count;
    return 0;
}

int get_exclusion_zone(const char *id, const char *stream_name,
                       exclusion_zone_t *zone) {
    if (!id || !id[0] || !zone) return -1;

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    const char *sql =
        "SELECT id, stream_name, name, polygon, created_at, updated_at "
        "FROM exclusion_zones WHERE id = ? AND (? IS NULL OR stream_name = ?);";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone select: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, id, -1, SQLITE_STATIC);
    if (stream_name) {
        sqlite3_bind_text(stmt, 2, stream_name, -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 3, stream_name, -1, SQLITE_STATIC);
    } else {
        sqlite3_bind_null(stmt, 2);
        sqlite3_bind_null(stmt, 3);
    }

    int result = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        if (row_to_exclusion_zone(stmt, zone) == 0) {
            result = 1;
        } else {
            result = -1;
        }
    }
    sqlite3_finalize(stmt);
    return result;
}

int list_exclusion_zones(const char *stream_name, exclusion_zone_t *zones,
                         int max_zones) {
    if (!stream_name || !stream_name[0] || !zones || max_zones <= 0) {
        log_error("Invalid parameters for list_exclusion_zones");
        return -1;
    }

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    const char *sql =
        "SELECT id, stream_name, name, polygon, created_at, updated_at "
        "FROM exclusion_zones WHERE stream_name = ? ORDER BY created_at, rowid;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone list: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);

    int count = 0;
    while (count < max_zones && sqlite3_step(stmt) == SQLITE_ROW) {
        if (row_to_exclusion_zone(stmt, &zones[count]) == 0) {
            count++;
        }
    }

    sqlite3_finalize(stmt);
    return count;
}

int delete_exclusion_zone(const char *id, const char *stream_name) {
    if (!id || !id[0]) return -1;

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    const char *sql = stream_name && stream_name[0]
        ? "DELETE FROM exclusion_zones WHERE id = ? AND stream_name = ?;"
        : "DELETE FROM exclusion_zones WHERE id = ?;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone delete: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, id, -1, SQLITE_STATIC);
    if (stream_name && stream_name[0]) {
        sqlite3_bind_text(stmt, 2, stream_name, -1, SQLITE_STATIC);
    }
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete exclusion zone %s", id);
        return -1;
    }
    return sqlite3_changes(db) > 0 ? 1 : 0;
}

int delete_exclusion_zones_for_stream(const char *stream_name) {
    if (!stream_name || !stream_name[0]) return -1;

    sqlite3 *db = get_db_handle();
    if (!db) {
        log_error("Database not initialized");
        return -1;
    }

    const char *sql = "DELETE FROM exclusion_zones WHERE stream_name = ?;";
    sqlite3_stmt *stmt = NULL;
    int rc = sqlite3_prepare_v2(db, sql, -1, &stmt, NULL);
    if (rc != SQLITE_OK) {
        log_error("Failed to prepare exclusion zone stream delete: %s", sqlite3_errmsg(db));
        return -1;
    }
    sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_STATIC);
    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (rc != SQLITE_DONE) {
        log_error("Failed to delete exclusion zones for stream %s", stream_name);
        return -1;
    }
    return sqlite3_changes(db);
}
