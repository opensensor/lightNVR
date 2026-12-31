/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_DB_STREAMS_H
#define LIGHTNVR_DB_STREAMS_H

#include <stdint.h>
#include <stdbool.h>
#include "core/config.h"

/**
 * Stream retention configuration structure
 * Used for per-stream recording retention policies
 */
typedef struct {
    int retention_days;              // -1 = global, 0 = unlimited, >0 = days
    int detection_retention_days;    // -1 = global, 0 = unlimited, >0 = days
    uint64_t max_storage_mb;         // Storage quota in MB (0 = unlimited)
} stream_retention_config_t;

/**
 * Add a stream configuration to the database
 *
 * @param stream Stream configuration to add
 * @return Stream ID on success, 0 on failure
 */
uint64_t add_stream_config(const stream_config_t *stream);

/**
 * Update a stream configuration in the database
 *
 * @param name Stream name to update
 * @param stream Updated stream configuration
 * @return 0 on success, non-zero on failure
 */
int update_stream_config(const char *name, const stream_config_t *stream);

/**
 * Set a stream's privacy mode (the only writer of privacy_mode for an
 * existing stream; update_stream_config() preserves the stored value).
 *
 * @return 0 on success, -1 on error or if the stream does not exist
 */
int set_stream_privacy_mode(const char *name, bool privacy_mode);

/**
 * Delete a stream configuration from the database (soft delete by disabling)
 *
 * @param name Stream name to delete
 * @return 0 on success, non-zero on failure
 */
int delete_stream_config(const char *name);

/**
 * Delete a stream configuration from the database with option for permanent deletion
 *
 * @param name Stream name to delete
 * @param permanent If true, permanently delete the stream; if false, just disable it
 * @return 0 on success, non-zero on failure
 */
int delete_stream_config_internal(const char *name, bool permanent);

/**
 * Get a stream configuration from the database
 *
 * @param name Stream name to get
 * @param stream Stream configuration to fill
 * @return 0 on success, non-zero on failure
 */
int get_stream_config_by_name(const char *name, stream_config_t *stream);

/**
 * Get a stream configuration by its immutable camera UUID.
 *
 * @param camera_uuid Camera UUID to look up
 * @param stream Stream configuration to fill
 * @return 0 on success, non-zero on failure
 */
int get_stream_config_by_uuid(const char *camera_uuid, stream_config_t *stream);

/**
 * Get all stream configurations from the database
 *
 * @param streams Array to fill with stream configurations
 * @param max_count Maximum number of streams to return
 * @return Number of streams found, or -1 on error
 */
int get_all_stream_configs(stream_config_t *streams, int max_count);

/* Read committed configurations on a private read-only connection, without
 * waiting for the application's writer mutex. Intended for HTTP inventory. */
int get_all_stream_configs_readonly(stream_config_t *streams, int max_count);

/**
 * Count the number of stream configurations in the database
 *
 * @return Number of streams, or -1 on error
 */
int count_stream_configs(void);

/**
 * Count the number of enabled stream configurations in the database
 *
 * @return Number of enabled streams, or -1 on error
 */
int get_enabled_stream_count(void);

/**
 * Check if a stream is eligible for live streaming
 *
 * @param stream_name Name of the stream to check
 * @return 1 if eligible, 0 if not eligible, -1 on error
 */
int is_stream_eligible_for_live_streaming(const char *stream_name);

/**
 * Get retention configuration for a stream
 *
 * @param stream_name Stream name
 * @param config Pointer to retention config structure to fill
 * @return 0 on success, non-zero on failure
 */
int get_stream_retention_config(const char *stream_name, stream_retention_config_t *config);

/**
 * Set retention configuration for a stream
 *
 * @param stream_name Stream name
 * @param config Pointer to retention config structure with new values
 * @return 0 on success, non-zero on failure
 */
int set_stream_retention_config(const char *stream_name, const stream_retention_config_t *config);

/**
 * Get all stream names for retention policy processing
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of streams found, or -1 on error
 */
int get_all_stream_names(char names[][MAX_STREAM_NAME], int max_count);

/**
 * Get every configured stream name, enabled or not, for retention processing
 *
 * Enabled streams are listed first (each group sorted by name) so a cleanup
 * pass working under a time budget reaches the live cameras before it works
 * through a backlog on disabled ones.
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of streams found, or -1 on error
 */
int get_all_stream_names_including_disabled(char names[][MAX_STREAM_NAME], int max_count);

/**
 * Get stream names that still own rows in `recordings` but no longer have a
 * row in `streams` (cameras that were permanently deleted)
 *
 * @param names Array of stream name buffers (each should be MAX_STREAM_NAME chars)
 * @param max_count Maximum number of stream names to return
 * @return Number of orphaned stream names found (sorted by name), or -1 on error
 */
int get_orphaned_recording_stream_names(char names[][MAX_STREAM_NAME], int max_count);

/**
 * Get storage usage for a stream in bytes
 *
 * @param stream_name Stream name
 * @return Total size in bytes, or 0 on error
 */
uint64_t get_stream_storage_usage_db(const char *stream_name);

/**
 * Update auto-detected video parameters (width, height, fps, codec) for a stream.
 * Always overwrites the stored values with the freshly detected ones so the
 * database stays in sync with the actual stream (resolution may change after
 * camera firmware updates, stream switches, etc.).  Skips the write if the
 * values are already identical.
 *
 * @param stream_name Stream name to update
 * @param width Detected video width
 * @param height Detected video height
 * @param fps Detected frames per second
 * @param codec Detected codec name (e.g. "h264", "hevc")
 * @return 0 on success, non-zero on failure
 */
int update_stream_video_params(const char *stream_name, int width, int height, int fps, const char *codec);

/**
 * Read the per-stream sight-health opt-in flags (migration 0108).
 * Used by the Prometheus metrics endpoint.
 *
 * @param names Output array of stream names (caller-allocated, max_entries entries)
 * @param enabled Output array of 0/1 flags (same indexing as names)
 * @param max_entries Capacity of both arrays
 * @return number of entries written, or -1 on error
 */
int db_streams_list_sight_health_enabled(char names[][MAX_STREAM_NAME],
                                         uint8_t *enabled,
                                         size_t max_entries);

#endif // LIGHTNVR_DB_STREAMS_H
