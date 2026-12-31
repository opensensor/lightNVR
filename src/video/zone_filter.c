/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#include <string.h>
#include <math.h>

#include "video/zone_filter.h"
#include "database/db_zones.h"
#include "database/db_exclusion_zones.h"
#include "database/db_streams.h"
#include "core/logger.h"
#include "core/config.h"
#include "utils/strings.h"

/**
 * Check if a point is inside a polygon using ray casting algorithm
 */
static bool point_in_polygon(float x, float y, const zone_point_t *polygon, int polygon_count) {
    if (!polygon || polygon_count < 3) {
        return false;
    }

    bool inside = false;
    for (int i = 0, j = polygon_count - 1; i < polygon_count; j = i++) {
        float xi = polygon[i].x;
        float yi = polygon[i].y;
        float xj = polygon[j].x;
        float yj = polygon[j].y;

        bool intersect = ((yi > y) != (yj > y)) &&
                        (x < (xj - xi) * (y - yi) / (yj - yi) + xi);
        if (intersect) {
            inside = !inside;
        }
    }
    return inside;
}

/**
 * Check if a detection's center point is within a zone
 */
static bool detection_in_zone(const detection_t *detection, const detection_zone_t *zone) {
    if (!detection || !zone || !zone->enabled) {
        return false;
    }

    // Calculate center point of detection bounding box
    float center_x = detection->x + (detection->width / 2.0f);
    float center_y = detection->y + (detection->height / 2.0f);

    // Check if center is in polygon
    return point_in_polygon(center_x, center_y, zone->polygon, zone->polygon_count);
}

/**
 * Check if a detection's class matches the zone's filter
 */
static bool detection_class_matches(const detection_t *detection, const detection_zone_t *zone) {
    // If no filter is set, all classes match
    if (!zone->filter_classes || zone->filter_classes[0] == '\0') {
        return true;
    }

    // Check if detection label is in the comma-separated filter list
    char filter_copy[256];
    safe_strcpy(filter_copy, zone->filter_classes, sizeof(filter_copy), 0);

    char *saveptr = NULL;
    char *token = strtok_r(filter_copy, ",", &saveptr);
    while (token) {
        // Trim whitespace
        while (*token == ' ') token++;
        char *end = token + strlen(token) - 1;
        while (end > token && *end == ' ') {
            *end = '\0';
            end--;
        }

        // Check if it matches
        if (strcmp(token, detection->label) == 0) {
            return true;
        }

        token = strtok_r(NULL, ",", &saveptr);
    }

    return false;
}

/**
 * Check if a detection meets the zone's confidence threshold
 */
static bool detection_meets_confidence(const detection_t *detection, const detection_zone_t *zone) {
    // If no minimum confidence is set (0.0), accept all
    if (zone->min_confidence <= 0.0f) {
        return true;
    }

    return detection->confidence >= zone->min_confidence;
}

/**
 * Filter detections based on zones for a stream
 */
int filter_detections_by_zones(const char *stream_name, detection_result_t *result) {
    if (!stream_name || !result) {
        log_error("Invalid parameters for filter_detections_by_zones");
        return -1;
    }

    // If no detections, nothing to filter
    if (result->count == 0) {
        return 0;
    }

    // Get zones for this stream
    detection_zone_t zones[MAX_ZONES_PER_STREAM];
    int zone_count = get_detection_zones(stream_name, zones, MAX_ZONES_PER_STREAM);

    if (zone_count < 0) {
        log_error("Failed to get detection zones for stream %s", stream_name);
        return -1;
    }

    // If no zones are configured, don't filter (allow all detections)
    if (zone_count == 0) {
        log_debug("No zones configured for stream %s, allowing all detections", stream_name);
        return 0;
    }

    // Count enabled zones
    int enabled_zone_count = 0;
    for (int i = 0; i < zone_count; i++) {
        if (zones[i].enabled) {
            enabled_zone_count++;
        }
    }

    // If no enabled zones, don't filter (allow all detections)
    if (enabled_zone_count == 0) {
        log_debug("No enabled zones for stream %s, allowing all detections", stream_name);
        return 0;
    }

    log_info("Filtering %d detections using %d enabled zones for stream %s",
             result->count, enabled_zone_count, stream_name);

    // Create a filtered result
    detection_result_t filtered;
    memset(&filtered, 0, sizeof(detection_result_t));

    // Check each detection against all zones
    for (int i = 0; i < result->count; i++) {
        detection_t *det = &result->detections[i];
        bool detection_accepted = false;
        const char *matched_zone_id = NULL;

        // Check if detection is in any enabled zone
        for (int j = 0; j < zone_count; j++) {
            detection_zone_t *zone = &zones[j];

            if (!zone->enabled) {
                continue;
            }

            // Check if detection is in this zone
            if (!detection_in_zone(det, zone)) {
                continue;
            }

            // Check if detection class matches zone filter
            if (!detection_class_matches(det, zone)) {
                log_debug("Detection %s rejected by zone %s (class filter)",
                         det->label, zone->name);
                continue;
            }

            // Check if detection meets zone confidence threshold
            if (!detection_meets_confidence(det, zone)) {
                log_debug("Detection %s rejected by zone %s (confidence %.2f < %.2f)",
                         det->label, zone->name, det->confidence, zone->min_confidence);
                continue;
            }

            // Detection passed all checks for this zone
            detection_accepted = true;
            matched_zone_id = zone->id;
            log_info("Detection %s (%.2f%%) accepted by zone %s",
                    det->label, det->confidence * 100.0f, zone->name);
            break;
        }

        // If detection was accepted by at least one zone, add it to filtered result
        if (detection_accepted) {
            memcpy(&filtered.detections[filtered.count], det, sizeof(detection_t));

            // Set the zone_id for this detection
            if (matched_zone_id) {
                safe_strcpy(filtered.detections[filtered.count].zone_id, matched_zone_id,
                       sizeof(filtered.detections[filtered.count].zone_id), 0);
            }

            filtered.count++;
        } else {
            log_debug("Detection %s (%.2f%%) at [%.2f, %.2f] rejected (not in any enabled zone)",
                     det->label, det->confidence * 100.0f,
                     det->x + det->width / 2.0f, det->y + det->height / 2.0f);
        }
    }

    log_info("Zone filtering: %d detections -> %d detections (filtered out %d)",
             result->count, filtered.count, result->count - filtered.count);

    // Replace original result with filtered result
    memcpy(result, &filtered, sizeof(detection_result_t));

    return 0;
}


/**
 * Check if a detection label is in a comma-separated list of class names
 */
static bool label_in_list(const char *label, const char *class_list) {
    if (!label || !class_list || class_list[0] == '\0') {
        return false;
    }

    char list_copy[256];
    safe_strcpy(list_copy, class_list, sizeof(list_copy), 0);

    char *saveptr = NULL;
    char *token = strtok_r(list_copy, ",", &saveptr);
    while (token) {
        // Trim leading whitespace
        while (*token == ' ') token++;
        // Trim trailing whitespace
        char *end = token + strlen(token) - 1;
        while (end > token && *end == ' ') {
            *end = '\0';
            end--;
        }

        if (strcmp(token, label) == 0) {
            return true;
        }

        token = strtok_r(NULL, ",", &saveptr);
    }

    return false;
}

/**
 * Filter detections based on per-stream object include/exclude lists
 */
int filter_detections_by_stream_objects(const char *stream_name, detection_result_t *result) {
    if (!stream_name || !result) {
        log_error("Invalid parameters for filter_detections_by_stream_objects");
        return -1;
    }

    // If no detections, nothing to filter
    if (result->count == 0) {
        return 0;
    }

    // Get stream configuration
    stream_config_t config;
    memset(&config, 0, sizeof(config));
    if (get_stream_config_by_name(stream_name, &config) != 0) {
        log_warn("Could not get stream config for '%s', skipping object filter", stream_name);
        return 0;
    }

    // Check filter mode
    if (config.detection_object_filter[0] == '\0' ||
        strcmp(config.detection_object_filter, "none") == 0) {
        log_debug("No object filter configured for stream '%s'", stream_name);
        return 0;
    }

    // Need a non-empty list for include/exclude to work
    if (config.detection_object_filter_list[0] == '\0') {
        log_debug("Object filter mode is '%s' but list is empty for stream '%s', skipping",
                 config.detection_object_filter, stream_name);
        return 0;
    }

    bool is_include = (strcmp(config.detection_object_filter, "include") == 0);
    bool is_exclude = (strcmp(config.detection_object_filter, "exclude") == 0);

    if (!is_include && !is_exclude) {
        log_warn("Unknown object filter mode '%s' for stream '%s'",
                config.detection_object_filter, stream_name);
        return 0;
    }

    // Filter detections
    detection_result_t filtered;
    memset(&filtered, 0, sizeof(filtered));

    for (int i = 0; i < result->count && filtered.count < MAX_DETECTIONS; i++) {
        const detection_t *det = &result->detections[i];
        bool in_list = label_in_list(det->label, config.detection_object_filter_list);

        bool keep = false;
        if (is_include) {
            keep = in_list;  // Only keep if in the include list
        } else {
            keep = !in_list; // Keep if NOT in the exclude list
        }

        if (keep) {
            memcpy(&filtered.detections[filtered.count], det, sizeof(detection_t));
            filtered.count++;
        } else {
            log_debug("Object filter (%s): rejected detection '%s' for stream '%s'",
                     config.detection_object_filter, det->label, stream_name);
        }
    }

    log_info("Object filtering (%s): %d detections -> %d detections for stream '%s'",
             config.detection_object_filter, result->count, filtered.count, stream_name);

    // Replace original result with filtered result
    memcpy(result, &filtered, sizeof(detection_result_t));

    return 0;
}

/**
 * Check if a point lies on a polygon edge (within tolerance).
 * Exclusion zones treat boundary anchors as inside, so detection anchors
 * that sit exactly on an edge are suppressed.
 */
static bool point_on_segment(float px, float py,
                             float ax, float ay, float bx, float by) {
    float abx = bx - ax;
    float aby = by - ay;
    float len = sqrtf(abx * abx + aby * aby);
    if (len == 0.0f) {
        return false;
    }
    float apx = px - ax;
    float apy = py - ay;
    /* Perpendicular distance from the point to the line through a-b. */
    float cross = abx * apy - aby * apx;
    if (fabsf(cross) / len > 1e-6f) {
        return false;
    }
    /* Reject points on the line but beyond the segment ends. */
    float min_x = fminf(ax, bx) - 1e-6f, max_x = fmaxf(ax, bx) + 1e-6f;
    float min_y = fminf(ay, by) - 1e-6f, max_y = fmaxf(ay, by) + 1e-6f;
    return px >= min_x && px <= max_x && py >= min_y && py <= max_y;
}

/**
 * Like point_in_polygon, but points on the polygon boundary count as inside.
 * Used by the exclusion-zone path so that boundary anchors are suppressed.
 */
static bool point_in_exclusion_polygon(float x, float y,
                                       const zone_point_t *polygon,
                                       int polygon_count) {
    if (!polygon || polygon_count < 3) {
        return false;
    }

    for (int i = 0, j = polygon_count - 1; i < polygon_count; j = i++) {
        if (point_on_segment(x, y,
                             polygon[j].x, polygon[j].y,
                             polygon[i].x, polygon[i].y)) {
            return true;
        }
    }
    return point_in_polygon(x, y, polygon, polygon_count);
}

/**
 * Check if a detection's anchor point (bounding-box center) is within an
 * exclusion zone.
 */
static bool detection_in_exclusion_zone(const detection_t *detection,
                                        const exclusion_zone_t *zone) {
    if (!detection || !zone) {
        return false;
    }

    float center_x = detection->x + (detection->width / 2.0f);
    float center_y = detection->y + (detection->height / 2.0f);

    return point_in_exclusion_polygon(center_x, center_y,
                                      zone->polygon, zone->polygon_count);
}

/**
 * Suppress detections whose anchor point lies inside any exclusion zone.
 * See zone_filter.h for the full contract. Bounding-box center is the anchor;
 * boundary anchors count as inside.
 */
int filter_detections_by_exclusion_zones(detection_t *detections, int *count,
                                         const exclusion_zone_t *exclusion_zones,
                                         int max_zones) {
    if (!detections || !count || (max_zones > 0 && !exclusion_zones)) {
        log_error("Invalid parameters for filter_detections_by_exclusion_zones");
        return -1;
    }

    if (*count <= 0) {
        return 0;
    }

    /* No exclusion zones -> zero behavior change. */
    if (!exclusion_zones || max_zones <= 0) {
        return 0;
    }

    int kept = 0;
    for (int i = 0; i < *count; i++) {
        detection_t *det = &detections[i];
        const exclusion_zone_t *hit = NULL;

        for (int z = 0; z < max_zones; z++) {
            if (detection_in_exclusion_zone(det, &exclusion_zones[z])) {
                hit = &exclusion_zones[z];
                break;
            }
        }

        if (hit) {
            log_debug("Detection %s (%.2f%%) suppressed by exclusion zone %s at [%.2f, %.2f]",
                     det->label, det->confidence * 100.0f, hit->name,
                     det->x + det->width / 2.0f, det->y + det->height / 2.0f);
            continue;
        }

        if (kept != i) {
            detections[kept] = detections[i];
        }
        kept++;
    }

    log_debug("Exclusion zone filtering: %d detections -> %d detections",
              *count, kept);
    *count = kept;
    return 0;
}

/**
 * Filter detections for a stream using its configured exclusion zones.
 * Fetches zones per call (same pattern as filter_detections_by_zones).
 */
int filter_detections_by_exclusion_zones_stream(const char *stream_name,
                                                detection_result_t *result) {
    if (!stream_name || !result) {
        log_error("Invalid parameters for filter_detections_by_exclusion_zones_stream");
        return -1;
    }

    if (result->count == 0) {
        return 0;
    }

    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    int zone_count = list_exclusion_zones(stream_name, zones, MAX_EXCLUSION_ZONES_PER_STREAM);

    if (zone_count < 0) {
        log_error("Failed to get exclusion zones for stream %s", stream_name);
        /* Fail open (leave result unchanged), mirroring the inclusion filter */
        return -1;
    }

    if (zone_count == 0) {
        return 0;
    }

    int count = result->count;
    int rc = filter_detections_by_exclusion_zones(result->detections, &count,
                                                  zones, zone_count);
    result->count = count;
    return rc;
}

/**
 * Suppress detections based on exclusion zones configured for a stream.
 *
 * Exclusion zones suppress detections whose anchor point (bounding-box
 * center) lies inside the polygon. Pixels remain visible; only analytics
 * are filtered. Exclusion wins over inclusion: a detection inside both an
 * inclusion zone and an exclusion zone is dropped.
 */
int build_motion_exclusion_mask(const char *stream_name, int grid_size,
                                bool *exclusion_mask) {
    if (!stream_name || grid_size <= 0 || !exclusion_mask) {
        return -1;
    }

    int total_cells = grid_size * grid_size;
    for (int i = 0; i < total_cells; i++) {
        exclusion_mask[i] = false;
    }

    exclusion_zone_t zones[MAX_EXCLUSION_ZONES_PER_STREAM];
    int zone_count = list_exclusion_zones(stream_name, zones, MAX_EXCLUSION_ZONES_PER_STREAM);

    if (zone_count < 0) {
        log_error("Failed to get exclusion zones for stream %s", stream_name);
        /* Leave all cells unexcluded so motion detection is unaffected */
        return -1;
    }

    if (zone_count == 0) {
        return 0;
    }

    for (int gy = 0; gy < grid_size; gy++) {
        for (int gx = 0; gx < grid_size; gx++) {
            float center_x = ((float)gx + 0.5f) / (float)grid_size;
            float center_y = ((float)gy + 0.5f) / (float)grid_size;

            bool excluded = false;
            for (int z = 0; z < zone_count; z++) {
                if (point_in_exclusion_polygon(center_x, center_y,
                                               zones[z].polygon,
                                               zones[z].polygon_count)) {
                    excluded = true;
                    break;
                }
            }
            exclusion_mask[gy * grid_size + gx] = excluded;
        }
    }

    return zone_count;
}

/**
 * Build a zone mask for a motion detection grid.
 */
int build_motion_zone_mask(const char *stream_name, int grid_size, bool *zone_mask) {
    if (!stream_name || grid_size <= 0 || !zone_mask) {
        return -1;
    }

    int total_cells = grid_size * grid_size;

    // Get zones for this stream
    detection_zone_t zones[MAX_ZONES_PER_STREAM];
    int zone_count = get_detection_zones(stream_name, zones, MAX_ZONES_PER_STREAM);

    if (zone_count < 0) {
        log_error("Failed to get detection zones for stream %s", stream_name);
        // On error, allow all cells (don't block motion detection)
        for (int i = 0; i < total_cells; i++) {
            zone_mask[i] = true;
        }
        return -1;
    }

    // Count enabled zones
    int enabled_zone_count = 0;
    for (int i = 0; i < zone_count; i++) {
        if (zones[i].enabled) {
            enabled_zone_count++;
        }
    }

    // If no zones configured or none enabled, all cells are active
    if (zone_count == 0 || enabled_zone_count == 0) {
        for (int i = 0; i < total_cells; i++) {
            zone_mask[i] = true;
        }
        return 0;
    }

    // For each grid cell, check if its center is inside any enabled zone
    for (int gy = 0; gy < grid_size; gy++) {
        for (int gx = 0; gx < grid_size; gx++) {
            // Compute normalized center of this cell (0.0 - 1.0)
            float center_x = ((float)gx + 0.5f) / (float)grid_size;
            float center_y = ((float)gy + 0.5f) / (float)grid_size;

            bool in_any_zone = false;
            for (int z = 0; z < zone_count; z++) {
                if (!zones[z].enabled) continue;
                if (point_in_polygon(center_x, center_y,
                                     zones[z].polygon, zones[z].polygon_count)) {
                    in_any_zone = true;
                    break;
                }
            }

            zone_mask[gy * grid_size + gx] = in_any_zone;
        }
    }

    log_debug("Built zone mask for stream %s: %d/%d cells active (%d enabled zones)",
              stream_name, enabled_zone_count, total_cells, enabled_zone_count);

    return enabled_zone_count;
}
