/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_ZONE_FILTER_H
#define LIGHTNVR_ZONE_FILTER_H

#include "video/detection.h"
#include "database/db_exclusion_zones.h"

/**
 * Filter detections based on configured zones for a stream
 *
 * This function:
 * 1. Loads zones for the stream from the database
 * 2. Filters detections to only include those within enabled zones
 * 3. Applies per-zone class filters and confidence thresholds
 * 4. Sets the zone_id field for each accepted detection
 *
 * If no zones are configured or no zones are enabled, all detections are allowed.
 *
 * @param stream_name The name of the stream
 * @param result Pointer to detection_result_t to filter (modified in place)
 * @return 0 on success, -1 on error
 */
int filter_detections_by_zones(const char *stream_name, detection_result_t *result);

/**
 * Filter detections based on per-stream object include/exclude lists
 *
 * This function checks the stream's detection_object_filter and
 * detection_object_filter_list settings to filter detections:
 * - "none": No filtering, all detections pass through
 * - "include": Only keep detections whose labels are in the list
 * - "exclude": Remove detections whose labels are in the list
 *
 * @param stream_name The name of the stream
 * @param result Pointer to detection_result_t to filter (modified in place)
 * @return 0 on success, -1 on error
 */
int filter_detections_by_stream_objects(const char *stream_name, detection_result_t *result);

/**
 * Build a zone mask for a motion detection grid.
 *
 * For each grid cell, checks whether the cell center (in normalized 0-1
 * coordinates) falls inside any enabled zone polygon for the given stream.
 *
 * If no zones are configured or no zones are enabled, all mask entries are
 * set to true (i.e. the entire frame is considered active).
 *
 * @param stream_name Stream name to load zones for
 * @param grid_size   Size of the grid (grid_size x grid_size cells)
 * @param zone_mask   Output array of size grid_size*grid_size.  true = cell
 *                    is inside at least one enabled zone.
 * @return Number of enabled zones found (0 means no filtering), -1 on error
 */
int build_motion_zone_mask(const char *stream_name, int grid_size, bool *zone_mask);

/**
 * Suppress detections whose anchor point lies inside any exclusion zone.
 *
 * Exclusion zones are privacy/suppression polygons: pixels stay visible, but
 * detections anchored inside them must not produce evidence or events.
 *
 * Anchor point: the detection bounding-box center, ((x + width/2),
 * (y + height/2)) in normalized coordinates — the same anchor used by the
 * inclusion filter. A detection is suppressed when its anchor lies inside
 * ANY of the supplied exclusion polygons. Inclusion and exclusion are
 * independent; when a detection is inside both, exclusion wins (callers run
 * this filter after the inclusion filter).
 *
 * Points lying exactly on a polygon edge count as INSIDE (suppress). This
 * matches the inclusion filter's boundary behaviour and is documented so
 * callers and tests can rely on it.
 *
 * Exclusion zones have no enabled flag: every zone in the array suppresses.
 *
 * @param detections In/out array of detections to compact in place
 * @param count      In/out: number of valid detections on entry; set to the
 *                   number of surviving detections on return
 * @param exclusion_zones Array of exclusion zones to test against
 * @param max_zones  Number of zones in the array (<= MAX_EXCLUSION_ZONES_PER_STREAM)
 * @return 0 on success, -1 on invalid parameters
 */
int filter_detections_by_exclusion_zones(detection_t *detections, int *count,
                                         const exclusion_zone_t *exclusion_zones,
                                         int max_zones);

/**
 * Suppress detections for a stream using its configured exclusion zones.
 *
 * Fetches the stream's exclusion zones from the database (same per-frame
 * fetch pattern as filter_detections_by_zones) and suppresses any detection
 * whose anchor point lies inside one of them.
 *
 * With zero exclusion zones configured this is a no-op (returns 0 and leaves
 * the result untouched). On database error the result is left unchanged and
 * -1 is returned (fail-open, mirroring the inclusion filter).
 *
 * @param stream_name The name of the stream
 * @param result Pointer to detection_result_t to filter (modified in place)
 * @return 0 on success, -1 on error
 */
int filter_detections_by_exclusion_zones_stream(const char *stream_name,
                                                detection_result_t *result);

/**
 * Build an exclusion mask for a motion detection grid.
 *
 * For each grid cell, checks whether the cell center (normalized 0-1
 * coordinates, same convention as build_motion_zone_mask) falls inside any
 * exclusion zone polygon for the given stream.
 *
 * Cells inside an exclusion zone must never contribute motion evidence,
 * even if they are inside an inclusion zone. Callers should clear the
 * corresponding entries of the inclusion zone mask (exclusion wins).
 *
 * If no exclusion zones are configured, all mask entries are set to false
 * (nothing excluded). On database error all entries are set to false and
 * -1 is returned (motion detection is unaffected).
 *
 * @param stream_name    Stream name to load exclusion zones for
 * @param grid_size      Size of the grid (grid_size x grid_size cells)
 * @param exclusion_mask Output array of size grid_size*grid_size.  true =
 *                       cell center is inside at least one exclusion zone.
 * @return Number of exclusion zones found (0 means nothing excluded), -1 on error
 */
int build_motion_exclusion_mask(const char *stream_name, int grid_size,
                                bool *exclusion_mask);

#endif /* LIGHTNVR_ZONE_FILTER_H */

