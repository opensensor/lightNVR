/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef DB_EXCLUSION_ZONES_H
#define DB_EXCLUSION_ZONES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "database/db_zones.h"

#define MAX_EXCLUSION_ZONE_ID   64
#define MAX_EXCLUSION_ZONE_NAME 64
#define MAX_EXCLUSION_ZONES_PER_STREAM 64

/**
 * Exclusion zone: a polygon that suppresses detection events.
 * Pixels remain visible; only analytics are filtered.
 */
typedef struct {
    char id[MAX_EXCLUSION_ZONE_ID];
    char stream_name[MAX_STREAM_NAME];
    char name[MAX_EXCLUSION_ZONE_NAME];
    zone_point_t polygon[MAX_ZONE_POINTS];
    int polygon_count;
    int64_t created_at;
    int64_t updated_at;
} exclusion_zone_t;

/**
 * Validate a polygon: 3..MAX_ZONE_POINTS vertices, all coordinates finite
 * and within [0.0, 1.0], no repeated vertices, no zero-length edges, and no
 * self-intersections (non-adjacent edges may not touch). Returns true when
 * the polygon is valid.
 */
bool exclusion_zone_polygon_valid(const zone_point_t *polygon, int count);

/**
 * Create or update an exclusion zone, keyed by (stream_name, name).
 * If a row exists for (stream_name, name), its polygon is replaced and
 * updated_at is bumped; its id is preserved. Otherwise a new row is created.
 * @param id_override optional id to use for a new zone (must be non-NULL,
 *        non-empty, and fit the id column); a random UUID is generated when
 *        NULL or empty. Ignored when updating.
 * @param id_out receives the zone id (out param, never truncated)
 * @param created_out receives true when a new row was inserted (may be NULL)
 * @return 1 when created, 0 when updated, -1 on error
 */
int save_exclusion_zone(const char *stream_name, const char *name,
                        const zone_point_t *polygon, int polygon_count,
                        const char *id_override, char *id_out, size_t id_out_size,
                        bool *created_out);

/**
 * Update a zone in place by id, scoped to stream_name.
 * @return 1 updated, 0 not found (or wrong stream), 2 on name conflict with
 *         another zone in the same stream, -1 on error
 */
int update_exclusion_zone(const char *id, const char *stream_name,
                          const char *name, const zone_point_t *polygon,
                          int polygon_count);

/**
 * List zones for a stream, ordered by created_at then id.
 * @return number of zones copied, or -1 on error
 */
int list_exclusion_zones(const char *stream_name, exclusion_zone_t *zones,
                         int max_zones);

/**
 * Fetch one zone by id.
 * @return 1 found, 0 not found, -1 on error
 */
int get_exclusion_zone(const char *id, const char *stream_name,
                       exclusion_zone_t *zone);

/**
 * Delete one zone by id, scoped to stream_name.
 * @return 1 deleted, 0 not found, -1 on error
 */
int delete_exclusion_zone(const char *id, const char *stream_name);

/**
 * Delete all zones for a stream.
 * @return number of rows deleted, -1 on error
 */
int delete_exclusion_zones_for_stream(const char *stream_name);

#endif /* DB_EXCLUSION_ZONES_H */
