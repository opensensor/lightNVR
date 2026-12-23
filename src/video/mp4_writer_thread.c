/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * MP4 Writer Thread Implementation
 *
 * This module handles the thread-related functionality for MP4 recording.
 * It's responsible for:
 * - Managing RTSP recording threads
 * - Handling thread lifecycle (start, stop, etc.)
 * - Managing thread resources
 */

// Enable GNU extensions for pthread_timedjoin_np
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <stdbool.h>
#include <signal.h>
#include <pthread.h>
#include <sys/stat.h>
#include <errno.h>
#include <stdatomic.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/time.h>

#include "core/logger.h"
#include "core/config.h"
#include "core/shutdown_coordinator.h"
#include "utils/strings.h"
#include "video/mp4_writer.h"
#include "video/mp4_writer_internal.h"
#include "video/mp4_writer_thread.h"
#include "video/mp4_segment_recorder.h"
#include "video/recording_path.h"
#include "video/streams.h"
#include "database/database_manager.h"
#include "database/db_recordings.h"
#include "database/db_streams.h"
#include "storage/storage_manager_streams_cache.h"
#include "storage/storage_manager.h"
#include "telemetry/stream_metrics.h"
#include "video/go2rtc/go2rtc_integration.h"

static void update_writer_directory_from_path(mp4_writer_t *writer,
                                              const char *path) {
    safe_strcpy(writer->output_dir, path, sizeof(writer->output_dir), 0);
    char *last_slash = strrchr(writer->output_dir, '/');
    if (last_slash) {
        *last_slash = '\0';
    }
}


// Callback invoked by record_segment when the first keyframe is detected
// and the segment officially begins. We create the DB metadata here so
// start_time aligns with the actual playable start.
static void on_segment_started_cb(void *user_ctx) {
    mp4_writer_thread_t *thread_ctx = (mp4_writer_thread_t *)user_ctx;
    if (!thread_ctx || !thread_ctx->writer) return;

    // Avoid duplicate creation in case of any re-entry
    if (thread_ctx->writer->current_recording_id > 0) return;

    const char *stream_name = thread_ctx->writer->stream_name[0] ? thread_ctx->writer->stream_name : "unknown";

    if (thread_ctx->writer->output_path[0] != '\0') {
        recording_metadata_t metadata;
        memset(&metadata, 0, sizeof(recording_metadata_t));
        safe_strcpy(metadata.stream_name, stream_name, sizeof(metadata.stream_name), 0);
        safe_strcpy(metadata.camera_uuid, thread_ctx->writer->camera_uuid,
                    sizeof(metadata.camera_uuid), 0);
        safe_strcpy(metadata.file_path, thread_ctx->writer->output_path, sizeof(metadata.file_path), 0);
        safe_strcpy(metadata.storage_target_uuid,
                    thread_ctx->writer->placement.target_uuid,
                    sizeof(metadata.storage_target_uuid), 0);
        safe_strcpy(metadata.object_key,
                    thread_ctx->writer->placement.object_key,
                    sizeof(metadata.object_key), 0);
        safe_strcpy(metadata.placement_reason,
                    thread_ctx->writer->placement.reason,
                    sizeof(metadata.placement_reason), 0);
        metadata.storage_policy_version =
            thread_ctx->writer->placement.policy_version;
        metadata.start_time = time(NULL); // Align to keyframe time
        metadata.end_time = 0;
        metadata.size_bytes = 0;
        metadata.is_complete = false;
        // Continuous/scheduled segments are STANDARD tier and eligible for
        // disk-pressure eviction. Without these, memset() would leave the row
        // at tier CRITICAL (0) with disk_pressure_eligible = 0.
        metadata.retention_tier = RETENTION_TIER_STANDARD;
        metadata.disk_pressure_eligible = true;
        metadata.schedule_restricted = thread_ctx->writer->schedule_restricted;
        safe_strcpy(metadata.trigger_type, thread_ctx->writer->trigger_type, sizeof(metadata.trigger_type), 0);

        uint64_t recording_id = add_recording_metadata(&metadata);
        if (recording_id == 0) {
            log_error("Failed to add recording metadata at segment start for stream %s", stream_name);
        } else {
            log_info("Added recording at segment start (ID: %llu, trigger_type: %s) for file: %s",
                     (unsigned long long)recording_id, metadata.trigger_type, thread_ctx->writer->output_path);
            thread_ctx->writer->current_recording_id = recording_id;
        }
    }
}

static void on_segment_activity_cb(void *user_ctx) {
    mp4_writer_thread_t *thread_ctx = (mp4_writer_thread_t *)user_ctx;
    if (!thread_ctx || !thread_ctx->writer) return;

    atomic_store_explicit(&thread_ctx->writer->last_packet_time,
                          (int_fast64_t)time(NULL),
                          memory_order_relaxed);
}


/* Persist metadata after a successful segment, revisiting provisional rates
 * until enough arrivals have been measured across one or more segments. */
static void update_recording_video_params(mp4_writer_thread_t *thread_ctx,
                                           const char *stream_name) {
    if (!thread_ctx->video_params_detected && thread_ctx->input_ctx) {
        for (unsigned int i = 0; i < thread_ctx->input_ctx->nb_streams; i++) {
            AVStream *vs = thread_ctx->input_ctx->streams[i];
            if (vs->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
                int det_width = vs->codecpar->width;
                int det_height = vs->codecpar->height;
                const char *det_codec = NULL;
                bool fps_is_provisional;
                int det_fps = stream_frame_rate_round(stream_frame_rate_select(
                    vs->avg_frame_rate, vs->r_frame_rate, &fps_is_provisional));
                if (fps_is_provisional && thread_ctx->segment_info.fps_measurement.fps > 0) {
                    det_fps = thread_ctx->segment_info.fps_measurement.fps;
                    fps_is_provisional = false;
                }
                if (det_fps == 0) det_fps = STREAM_FRAME_RATE_DEFAULT;
                log_debug("[%s] Recording FPS probe: avg=%d/%d, nominal=%d/%d, "
                          "time_base=%d/%d; selected=%d%s",
                          stream_name, vs->avg_frame_rate.num, vs->avg_frame_rate.den,
                          vs->r_frame_rate.num, vs->r_frame_rate.den,
                          vs->time_base.num, vs->time_base.den, det_fps,
                          fps_is_provisional ? " (provisional)" : "");

                const AVCodecDescriptor *desc = avcodec_descriptor_get(vs->codecpar->codec_id);
                if (desc) {
                    det_codec = desc->name;
                }

                bool has_valid_dimensions = (det_width > 0 && det_height > 0);
                if (has_valid_dimensions) {
                    log_info("[%s] Recording thread detected video params: %dx%d @ %d fps, codec=%s",
                             stream_name, det_width, det_height, det_fps,
                             det_codec ? det_codec : "unknown");
                    update_stream_video_params(stream_name, det_width, det_height,
                                               det_fps, det_codec);
                    metrics_set_configured_fps(stream_name, det_fps);
                }
                // Short segments may finish before the measurement window.
                // Revisit provisional rates after the next segment.
                // Mark as detected only when FPS is final and dimensions are valid.
                thread_ctx->video_params_detected =
                    (!fps_is_provisional && has_valid_dimensions);
                break;
            }
        }
    }
}

/**
 * RTSP stream reading thread function
 * This function maintains a single RTSP connection across multiple segments
 * and handles self-management including retries and shutdown
 */
static void *mp4_writer_rtsp_thread(void *arg) {
    mp4_writer_thread_t *thread_ctx = (mp4_writer_thread_t *)arg;
    if (!thread_ctx || !thread_ctx->writer) {
        return NULL;
    }

    // Set running flag at start of thread
    thread_ctx->running = 1;

    int segment_duration;

    int ret;

    // BUGFIX: Initialize per-stream context and segment info
    // These are now stored in the thread context instead of global static variables
    thread_ctx->input_ctx = NULL;
    thread_ctx->segment_info.segment_index = 0;
    thread_ctx->segment_info.has_audio = false;
    thread_ctx->segment_info.last_frame_was_key = false;
    thread_ctx->segment_info.pending_video_keyframe = NULL;
    memset(thread_ctx->segment_info.stream_name, 0, sizeof(thread_ctx->segment_info.stream_name));
    if (thread_ctx->writer && thread_ctx->writer->stream_name[0] != '\0') {
        safe_strcpy(thread_ctx->segment_info.stream_name, thread_ctx->writer->stream_name,
                MAX_STREAM_NAME, 0);
    }
    thread_ctx->video_params_detected = false;
    pthread_mutex_init(&thread_ctx->context_mutex, NULL);

    // Initialize self-management fields
    thread_ctx->retry_count = 0;
    thread_ctx->last_retry_time = 0;

    // Make a local copy of the stream name for thread safety
    char stream_name[MAX_STREAM_NAME];
    if (thread_ctx->writer && thread_ctx->writer->stream_name[0] != '\0') {
        safe_strcpy(stream_name, thread_ctx->writer->stream_name, MAX_STREAM_NAME, 0);
    } else {
        safe_strcpy(stream_name, "unknown", MAX_STREAM_NAME, 0);
    }

    log_set_thread_context("MP4Writer", stream_name);
    log_info("Starting RTSP reading thread for stream %s", stream_name);

    // Defer DB creation until the first keyframe is seen so start_time aligns to a playable frame.

    // Check if we're still running (might have been stopped during initialization)
    if (!thread_ctx->running || thread_ctx->shutdown_requested) {
        log_info("RTSP reading thread for %s exiting early due to shutdown", stream_name);
        thread_ctx->running = false;
        goto thread_cleanup;
    }

    // BUGFIX: Segment info is already initialized in the thread context initialization above
    log_info("Initialized segment info: index=%d, has_audio=%d, last_frame_was_key=%d",
            thread_ctx->segment_info.segment_index, thread_ctx->segment_info.has_audio,
            thread_ctx->segment_info.last_frame_was_key);

    // Notify telemetry that recording is active for this stream
    metrics_set_recording_active(stream_name, true);

    // Main loop to record segments
    bool segment_attempted = false;
    time_t last_segment_end = 0;
    while (thread_ctx->running && !thread_ctx->shutdown_requested) {
        // Check if shutdown has been initiated
        if (is_shutdown_initiated()) {
            log_info("RTSP reading thread for %s stopping due to system shutdown", stream_name);
            thread_ctx->running = 0;
            break;
        }

        // Check if force reconnect was signaled (e.g., after go2rtc restart)
        if (atomic_exchange(&thread_ctx->force_reconnect, 0)) {
            log_info("Force reconnect signaled for stream %s, closing current connection", stream_name);

            // Close the current input context to force a fresh connection
            if (thread_ctx->input_ctx) {
                avformat_close_input(&thread_ctx->input_ctx);
                thread_ctx->input_ctx = NULL;
            }
            cleanup_audio_transcoder(stream_name);

            // If we were carrying a keyframe for overlap, it belongs to the old connection.
            if (thread_ctx->segment_info.pending_video_keyframe) {
                av_packet_unref(thread_ctx->segment_info.pending_video_keyframe);
                av_packet_free(&thread_ctx->segment_info.pending_video_keyframe);
                thread_ctx->segment_info.pending_video_keyframe = NULL;
                log_debug("Cleared pending keyframe due to forced reconnect for stream %s", stream_name);
            }

            // Reset retry count to give the reconnection a clean slate
            thread_ctx->retry_count = 0;

            // Re-detect video params after reconnect — stream characteristics
            // may have changed (e.g., camera firmware update, stream switch).
            thread_ctx->video_params_detected = false;

            // FPS measurement is connection-specific; discard any samples/finalized
            // value from the previous connection to avoid carrying stale FPS into
            // metadata updates for the new stream.
            memset(&thread_ctx->segment_info.fps_measurement, 0,
                   sizeof(thread_ctx->segment_info.fps_measurement));

            // Wait a moment for the upstream to be ready (go2rtc may still be initializing streams)
            // Check for shutdown every 500ms during the wait
            for (int wait_i = 0; wait_i < 6; wait_i++) {
                if (is_shutdown_initiated() || thread_ctx->shutdown_requested) {
                    log_info("Shutdown detected during force reconnect wait for %s, exiting", stream_name);
                    thread_ctx->running = 0;
                    goto thread_cleanup;
                }
                av_usleep(500000);  // 500ms
            }

            log_info("Force reconnect: will attempt fresh connection for stream %s", stream_name);
        }

        // Get current time
        time_t current_time = time(NULL);

        // Fetch the latest stream configuration from the database
        stream_config_t db_stream_config;
        int db_config_result = get_stream_config_by_name(stream_name, &db_stream_config);

        // Define segment_duration variable outside the if block
        segment_duration = atomic_load(&thread_ctx->writer->segment_duration);

        // Update configuration from database if available
        if (db_config_result == 0) {
            // Update segment duration if available
            if (db_stream_config.segment_duration > 0) {
                segment_duration = db_stream_config.segment_duration;

                // Update the writer's segment duration if it has changed
                int current_segment_duration = atomic_load(&thread_ctx->writer->segment_duration);
                if (current_segment_duration != segment_duration) {
                    log_info("Updating segment duration for stream %s from %d to %d seconds (from database)",
                            stream_name, current_segment_duration, segment_duration);
                    atomic_store(&thread_ctx->writer->segment_duration, segment_duration);
                }
            }

            // Update audio recording setting if it has changed
            int has_audio = (db_stream_config.record_audio && !g_config.audio_disabled) ? 1 : 0;
            if (thread_ctx->writer->has_audio != has_audio) {
                log_info("Updating audio recording setting for stream %s from %s to %s (from database)",
                        stream_name,
                        thread_ctx->writer->has_audio ? "enabled" : "disabled",
                        has_audio ? "enabled" : "disabled");
                thread_ctx->writer->has_audio = has_audio;

                // Update the RTSP URL to reflect the new audio setting so the
                // change takes effect immediately on the next segment without
                // requiring a manual stream restart.
                //
                // When recording via go2rtc (URL contains "localhost" or
                // "127.0.0.1") the URL has "?video" appended when audio is
                // disabled to request a video-only RTSP track.  We must
                // add/remove that suffix whenever the audio setting changes.
                size_t url_len = strlen(thread_ctx->rtsp_url);
                // Determine go2rtc usage from explicit integration state,
                // not by searching arbitrary URL text.
                bool is_go2rtc_url = go2rtc_is_enabled_for_stream(stream_name);

                const char *video_qmark = "?video";
                const char *video_amp = "&video";
                size_t video_qmark_len = strlen(video_qmark);
                size_t video_amp_len = strlen(video_amp);

                const char *query_start = strchr(thread_ctx->rtsp_url, '?');
                bool has_video_token = false;

                if (is_go2rtc_url) {
                    if (query_start != NULL) {
                        char rebuilt_url[sizeof(thread_ctx->rtsp_url)];
                        char query_buf[sizeof(thread_ctx->rtsp_url)];
                        size_t base_len = (size_t)(query_start - thread_ctx->rtsp_url);
                        bool changed = false;

                        if (base_len < sizeof(rebuilt_url)) {
                            memcpy(rebuilt_url, thread_ctx->rtsp_url, base_len);
                            rebuilt_url[base_len] = '\0';

                            safe_strcpy(query_buf, query_start + 1, sizeof(query_buf), 0);

                            char *saveptr = NULL;
                            char *token = strtok_r(query_buf, "&", &saveptr);
                            bool first_out = true;

                            while (token != NULL) {
                                bool is_video_token = (strcmp(token, "video") == 0);
                                if (is_video_token) {
                                    has_video_token = true;
                                }

                                if (!(has_audio && is_video_token)) {
                                    if (first_out) {
                                        if (strlen(rebuilt_url) + 1 < sizeof(rebuilt_url)) {
                                            safe_strcat(rebuilt_url, "?", sizeof(rebuilt_url));
                                        }
                                        first_out = false;
                                    } else {
                                        if (strlen(rebuilt_url) + 1 < sizeof(rebuilt_url)) {
                                            safe_strcat(rebuilt_url, "&", sizeof(rebuilt_url));
                                        }
                                    }

                                    if (strlen(rebuilt_url) + strlen(token) < sizeof(rebuilt_url)) {
                                        safe_strcat(rebuilt_url, token, sizeof(rebuilt_url));
                                    }
                                } else {
                                    changed = true;
                                }

                                token = strtok_r(NULL, "&", &saveptr);
                            }

                            if (!has_audio && !has_video_token) {
                                if (first_out) {
                                    if (strlen(rebuilt_url) + strlen("?video") < sizeof(rebuilt_url)) {
                                        safe_strcat(rebuilt_url, "?video", sizeof(rebuilt_url));
                                        changed = true;
                                    }
                                } else {
                                    if (strlen(rebuilt_url) + strlen("&video") < sizeof(rebuilt_url)) {
                                        safe_strcat(rebuilt_url, "&video", sizeof(rebuilt_url));
                                        changed = true;
                                    }
                                }
                            }

                            if (changed) {
                                safe_strcpy(thread_ctx->rtsp_url, rebuilt_url, sizeof(thread_ctx->rtsp_url), 0);
                                if (has_audio) {
                                    log_info("Removed video selector token from RTSP URL for stream %s (audio now enabled)",
                                             stream_name);
                                } else {
                                    log_info("Appended video selector token to RTSP URL for stream %s (audio now disabled)",
                                             stream_name);
                                }
                            }
                        }
                    } else if (!has_audio) {
                        if (url_len + strlen("?video") < sizeof(thread_ctx->rtsp_url)) {
                            safe_strcat(thread_ctx->rtsp_url, "?video", sizeof(thread_ctx->rtsp_url));
                            log_info("Appended video selector token to RTSP URL for stream %s (audio now disabled)",
                                     stream_name);
                        }
                    }
                }

                // Close the existing RTSP connection so the next call to
                // record_segment opens a fresh connection using the updated URL.
                // This is safe here because we are between segments (record_segment
                // is not currently executing).
                if (thread_ctx->input_ctx) {
                    avformat_close_input(&thread_ctx->input_ctx);
                    thread_ctx->input_ctx = NULL;

                    // Reset connection-derived video detection state so the next
                    // RTSP connection is fully re-probed.
                    thread_ctx->video_params_detected = false;
                    memset(&thread_ctx->segment_info.fps_measurement, 0,
                           sizeof(thread_ctx->segment_info.fps_measurement));

                    log_info("Closed RTSP connection for stream %s to apply audio setting change on next segment",
                             stream_name);
                }

                // A flushed encoder can outlive the input it belonged to.
                cleanup_audio_transcoder(stream_name);

                // Discard any pending keyframe carried from the old connection —
                // it belongs to the previous stream state and must not be reused
                // with a new connection that may have different stream indices.
                if (thread_ctx->segment_info.pending_video_keyframe) {
                    av_packet_unref(thread_ctx->segment_info.pending_video_keyframe);
                    av_packet_free(&thread_ctx->segment_info.pending_video_keyframe);
                    thread_ctx->segment_info.pending_video_keyframe = NULL;
                    log_debug("Cleared pending keyframe for stream %s due to audio setting change",
                              stream_name);
                }
            }

            // Cleanup also clears staged preferences. Apply this after any reset
            // so the next encoder inherits the current stream setting.
            set_audio_voice_enhancement(stream_name, db_stream_config.audio_voice_enhancement);
        }

        // Check if it's time to create a new segment based on segment duration
        // Force segment rotation every segment_duration seconds
        if (segment_duration > 0 || segment_attempted) {
            time_t elapsed_time = current_time - thread_ctx->writer->last_rotation_time;
            if (segment_attempted || elapsed_time >= segment_duration) {
                log_info("Time to create new segment for stream %s (elapsed time: %ld seconds, segment duration: %d seconds)",
                         stream_name, (long)elapsed_time, segment_duration);

                // Re-evaluate the configured directory for every segment so a
                // long-running stream rolls into the correct month/day.
                char new_path[MAX_PATH_LENGTH];
                storage_placement_t new_placement;
                if (prepare_placed_mp4_recording_path(
                        get_streaming_config(), stream_name, current_time,
                        new_path, sizeof(new_path), &new_placement) != 0) {
                    log_warn("Storage placement blocked rotated MP4 path for %s (reason: %s)",
                             stream_name, new_placement.reason);
                    /* The previous segment has already ended. Keep its ID
                     * from being attached to later detections while placement
                     * is blocked. */
                    if (thread_ctx->writer->current_recording_id > 0) {
                        struct stat st;
                        uint64_t size_bytes = 0;
                        if (stat(thread_ctx->writer->output_path, &st) == 0) {
                            size_bytes = (uint64_t)st.st_size;
                        }
                        update_recording_metadata(thread_ctx->writer->current_recording_id,
                                                  last_segment_end ? last_segment_end : current_time,
                                                  size_bytes, true);
                        update_stream_storage_cache_add_recording(stream_name, size_bytes);
                        thread_ctx->writer->current_recording_id = 0;
                    }
                    // Failed segments now retry through this branch too; don't spin.
                    // Placement backoff is deliberate activity, not a stalled stream.
                    thread_ctx->writer->last_packet_time = time(NULL);
                    av_usleep(1000000);
                    continue;
                }

                // Get the current output path before closing
                char current_path[MAX_PATH_LENGTH];
                safe_strcpy(current_path, thread_ctx->writer->output_path, MAX_PATH_LENGTH, 0);

                // Defer creation of DB metadata for the new file until first keyframe via callback
                // so that start_time aligns to a playable keyframe.

                // Mark the previous recording as complete
                if (thread_ctx->writer->current_recording_id > 0) {
                    // Get the file size before marking as complete
                    struct stat st;

                    if (stat(current_path, &st) == 0) {
                        uint64_t size_bytes = (uint64_t)st.st_size;
                        log_info("File size for %s: %llu bytes",
                                current_path, (unsigned long long)size_bytes);

                        // The previous segment ended when record_segment returned.
                        // Retry/backoff or path preparation can delay this loop.
                        time_t end_time = last_segment_end ? last_segment_end : current_time;

                        // Mark the recording as complete with the correct file size and end time
                        update_recording_metadata(thread_ctx->writer->current_recording_id, end_time, size_bytes, true);
                        log_info("Marked previous recording (ID: %llu) as complete for stream %s (size: %llu bytes)",
                                (unsigned long long)thread_ctx->writer->current_recording_id, stream_name, (unsigned long long)size_bytes);
                        // Keep stream storage cache current so System page stats are up-to-date.
                        update_stream_storage_cache_add_recording(stream_name, size_bytes);
                    } else {
                        log_warn("Failed to get file size for %s: %s",
                                current_path, strerror(errno));

                        // Still mark the recording as complete, but with size 0
                        update_recording_metadata(thread_ctx->writer->current_recording_id,
                                                  last_segment_end ? last_segment_end : current_time,
                                                  0, true);
                        log_info("Marked previous recording (ID: %llu) as complete for stream %s (size unknown)",
                                (unsigned long long)thread_ctx->writer->current_recording_id, stream_name);
                        update_stream_storage_cache_add_recording(stream_name, 0);
                    }
                }

                // Update the output path
                safe_strcpy(thread_ctx->writer->output_path, new_path, MAX_PATH_LENGTH, 0);
                update_writer_directory_from_path(thread_ctx->writer, new_path);
                thread_ctx->writer->placement = new_placement;

                // Reset current recording ID; new ID will be assigned on first keyframe of next segment
                thread_ctx->writer->current_recording_id = 0;

                // Reset creation_time to the rotation wall-clock time.
                // Note: mp4_writer_close() now derives end_time from st.st_mtime
                // (the file's last-modified timestamp after avio_closep), so
                // creation_time is no longer used as a baseline for end_time.
                // It is kept here for diagnostics and any future callers that
                // may still reference it.
                thread_ctx->writer->creation_time = current_time;

                // Reset the start_time_corrected flag for the new segment.
                thread_ctx->writer->start_time_corrected = false;

                // Update rotation time
                thread_ctx->writer->last_rotation_time = current_time;
            }
        }

        // Disk-pressure backpressure: at EMERGENCY pressure the volume is
        // effectively full. Rather than open a new segment and spin on ENOSPC
        // (retrying every 1-60s and leaving truncated partial files behind, which
        // is how the disk corrupts the database), wake the storage controller to
        // reclaim space and wait for recovery. Footage during this short window is
        // unavoidably lost, but the alternative is a wedged, self-corrupting disk.
        if (storage_should_pause_recording()) {
            log_warn("Stream %s: disk at EMERGENCY pressure, pausing recording and requesting cleanup",
                     stream_name);
            trigger_storage_cleanup(true);

            // Ensure recovery starts from fresh media after pressure pause:
            // drop current input/connection state so no pre-pause buffered packets
            // or pending overlap keyframe are carried into the resumed segment.
            if (thread_ctx->writer->input_ctx) {
                avformat_close_input(&thread_ctx->writer->input_ctx);
            }
            thread_ctx->writer->pending_keyframe = false;

            for (int w = 0; w < 30 && thread_ctx->running && !thread_ctx->shutdown_requested; w++) {
                if (!storage_should_pause_recording()) break;
                thread_ctx->writer->last_packet_time = time(NULL);
                av_usleep(1000000);  // 1s between pressure re-checks
            }
            continue;  // Re-evaluate connection/rotation state before recording.
        }

        // Record a segment using the record_segment function
        log_info("Recording segment for stream %s to %s", stream_name, thread_ctx->writer->output_path);
        // Use the segment duration from the database or writer
        if (segment_duration > 0) {
            log_info("Using segment duration: %d seconds (from %s)",
                    segment_duration,
                    (db_config_result == 0 && db_stream_config.segment_duration > 0) ? "database" : "writer context");
        } else {
            segment_duration = 30;
            log_info("No segment duration configured, using default: %d seconds", segment_duration);
        }

        // Variables for retry mechanism and resource management
        // Use per-thread context fields to avoid sharing state across streams
        // and to prevent race conditions between concurrent writer threads.

        // Initialize retry-related state at the beginning of each segment recording.
        // This ensures they have valid values even during shutdown.
        thread_ctx->segment_retry_count = 0;
        thread_ctx->last_segment_retry_time = 0;
        // Don't reset segment_count as it's used for logging purposes

        // Increment segment count and log it periodically to track memory usage
        thread_ctx->segment_count++;
        if (thread_ctx->segment_count % 10 == 0) {
            log_info("Stream %s has processed %d segments since startup", stream_name, thread_ctx->segment_count);
        }

        // Record the segment with timestamp continuity and keyframe handling
        // BUGFIX: Removed duplicate loop that was causing segments to be double the intended length
        log_info("Starting segment recording with info: index=%d, has_audio=%d, last_frame_was_key=%d",
                thread_ctx->segment_info.segment_index, thread_ctx->segment_info.has_audio,
                thread_ctx->segment_info.last_frame_was_key);

        // BUGFIX: Pass per-stream input context and segment info to record_segment
        // This prevents stream mixing when multiple streams are recording simultaneously
        // BUGFIX: Pass per-thread shutdown_requested flag so the FFmpeg interrupt callback
        // can interrupt blocking calls when this specific thread needs to be stopped
        // (e.g., during dead recording recovery), not just during global shutdown.
        time_t segment_start = time(NULL);
        on_segment_activity_cb(thread_ctx);
        ret = record_segment(thread_ctx->rtsp_url, thread_ctx->writer->output_path,
                           segment_duration, thread_ctx->writer->has_audio,
                           &thread_ctx->input_ctx, &thread_ctx->segment_info,
                           on_segment_started_cb, on_segment_activity_cb, thread_ctx,
                           &thread_ctx->shutdown_requested);
        time_t segment_end = time(NULL);
        last_segment_end = segment_end;
        // A completed or failed attempt always gets a new path on the next
        // iteration, including same-second retries and wall-clock rollback.
        segment_attempted = true;

        log_info("Finished segment recording with info: index=%d, has_audio=%d, last_frame_was_key=%d",
                thread_ctx->segment_info.segment_index, thread_ctx->segment_info.has_audio,
                thread_ctx->segment_info.last_frame_was_key);

        // Notify telemetry of completed segment (for gap detection and byte tracking)
        if (ret >= 0) {
            struct stat st;
            uint64_t seg_bytes = 0;
            if (stat(thread_ctx->writer->output_path, &st) == 0) {
                seg_bytes = (uint64_t)st.st_size;
            }
            metrics_record_segment_complete(stream_name, segment_start, segment_end, seg_bytes);
        }

        if (ret < 0) {
            log_error("Failed to record segment for stream %s (error: %d), implementing retry strategy...",
                     stream_name, ret);

            // A failed segment may discard/replace the current input connection.
            // Clear connection-scoped detection/measurement so the next
            // connection does not inherit stale parameters or finalized FPS.
            thread_ctx->video_params_detected = false;
            memset(&thread_ctx->segment_info.fps_measurement, 0,
                   sizeof(thread_ctx->segment_info.fps_measurement));
            // Reset connection-scoped audio transcoder state as well so retries
            // do not reuse encoder/session state from the failed connection.
            cleanup_audio_transcoder(stream_name);

            // "404 Not Found" from rtsp://localhost:<port>/<stream> means go2rtc
            // cannot produce media for this stream right now (missing entry or
            // producer cannot reach the camera). Retrying the open alone never
            // fixes that, so tell the health monitor; after repeated reports it
            // re-registers the stream with go2rtc (#620). Recording-only
            // streams have no other way to raise this.
            if (ret == AVERROR_HTTP_NOT_FOUND &&
                go2rtc_integration_is_using_go2rtc_for_recording(stream_name)) {
                go2rtc_integration_report_proxy_open_failure(stream_name);
            }

            // Tiered backoff: give the stream progressively more time to heal.
            // Exponential for the first few retries (1 s → 16 s), then hold at
            // 30 s, and finally 60 s once the failure is clearly persistent.
            // This replaces the previous aggressive-recovery override that was
            // incorrectly shrinking the wait down to 5 s after many retries,
            // which produced a tight 10 s probe + 5 s wait spin-loop.
            int backoff_seconds;
            if (thread_ctx->retry_count >= 10) {
                backoff_seconds = 60;   // stream clearly not ready — back off 1 min
            } else if (thread_ctx->retry_count >= 5) {
                backoff_seconds = 30;   // repeated failure — give it 30 s
            } else {
                backoff_seconds = 1 << thread_ctx->retry_count; // 1, 2, 4, 8, 16
            }

            // Record the retry attempt
            thread_ctx->retry_count++;
            thread_ctx->last_retry_time = time(NULL);

            // BUGFIX: Signal to the death detector that this thread is still
            // alive and actively retrying.  Without this, a stream whose
            // upstream (go2rtc) takes >60 s to connect to the camera will be
            // killed by mp4_writer_is_recording() ("never reported activity")
            // and restarted in an infinite death-loop.  Setting last_packet_time
            // resets the 45-second inactivity timer; the thread's own retry
            // backoff ensures we don't spin.
            if (thread_ctx->writer) {
                thread_ctx->writer->last_packet_time = time(NULL);
            }

            // Input context is always NULL after a record_segment failure — it is
            // closed and freed on every error path inside record_segment.  This is
            // expected: the next attempt will open a fresh RTSP connection.
            log_debug("Input context is NULL after segment failure for stream %s"
                      " (expected — will reopen on next attempt)", stream_name);

            // If we've had too many consecutive failures, force a full reconnect
            // so the next attempt gets a completely fresh RTSP connection.
            // The backoff is already lengthened by the tiered calculation above;
            // do NOT shorten it here.
            if (thread_ctx->retry_count > 5) {
                log_warn("Multiple segment recording failures for %s (%d retries), "
                         "forcing fresh connection and waiting %d s before next attempt",
                        stream_name, thread_ctx->retry_count, backoff_seconds);

                // Force input context to be recreated
                if (thread_ctx->input_ctx) {
                    avformat_close_input(&thread_ctx->input_ctx);
                    thread_ctx->input_ctx = NULL;
                    log_info("Closed stale input context for %s — will reopen on next attempt",
                             stream_name);
                }

                // Re-detect video params on next successful segment
                thread_ctx->video_params_detected = false;
            }

            log_info("Waiting %d seconds before retrying segment recording for %s (retry #%d)",
                    backoff_seconds, stream_name, thread_ctx->retry_count);

            // Wait before trying again, but check for shutdown every 500ms
            for (int wait_i = 0; wait_i < backoff_seconds * 2; wait_i++) {
                if (is_shutdown_initiated() || thread_ctx->shutdown_requested) {
                    log_info("Shutdown detected during retry backoff for %s, exiting", stream_name);
                    thread_ctx->running = 0;
                    goto thread_cleanup;
                }
                on_segment_activity_cb(thread_ctx);
                av_usleep(500000);  // 500ms
            }

            // Continue the loop to retry
            continue;
        } else {
            // Reset retry count on success
            if (thread_ctx->retry_count > 0) {
                log_info("Successfully recorded segment for %s after %d retries",
                        stream_name, thread_ctx->retry_count);
                thread_ctx->retry_count = 0;
            }

            update_recording_video_params(thread_ctx, stream_name);
        }

        // Update the last packet time for activity tracking
        thread_ctx->writer->last_packet_time = time(NULL);

        // Update the recording metadata with the current file size
        if (thread_ctx->writer->current_recording_id > 0) {
            struct stat st;
            if (stat(thread_ctx->writer->output_path, &st) == 0) {
                uint64_t size_bytes = st.st_size;
                // Update size but don't mark as complete yet
                update_recording_metadata(thread_ctx->writer->current_recording_id, 0, size_bytes, false);
                log_debug("Updated recording metadata for ID: %llu, size: %llu bytes",
                        (unsigned long long)thread_ctx->writer->current_recording_id,
                        (unsigned long long)size_bytes);
            }
        }
    }

thread_cleanup:
    // The continuous encoder survives segment rotation, but never the RTSP session.
    cleanup_audio_transcoder(stream_name);

    // MEMORY LEAK FIX: Aggressive cleanup of all FFmpeg resources
    log_info("Performing aggressive cleanup of all FFmpeg resources for stream %s", stream_name);

    // Always ensure per-stream input_ctx is properly closed to prevent memory leaks
    if (thread_ctx->input_ctx) {
        // Make a local copy of the context pointer and NULL out the original
        AVFormatContext *ctx_to_close = thread_ctx->input_ctx;
        thread_ctx->input_ctx = NULL;

        // Flush all buffers before closing
        if (ctx_to_close->pb) {
            avio_flush(ctx_to_close->pb);
            log_debug("Flushed input context buffers");
        }

        // Ensure all packets are properly reference counted before closing
        // This helps prevent use-after-free errors during shutdown
        for (unsigned int i = 0; i < ctx_to_close->nb_streams; i++) {
            if (ctx_to_close->streams[i] && ctx_to_close->streams[i]->codecpar) {
                // Clear any cached packets
                if (ctx_to_close->streams[i]->codecpar->extradata) {
                    log_debug("Clearing extradata for stream %d", i);
                    // av_freep(&ptr) passes uint8_t** → void* (multi-level implicit
                    // conversion). Use av_free + explicit NULL assignment instead.
                    av_free(ctx_to_close->streams[i]->codecpar->extradata);
                    ctx_to_close->streams[i]->codecpar->extradata = NULL;
                    ctx_to_close->streams[i]->codecpar->extradata_size = 0;
                }
            }
        }

        // Now safely close the input context
        avformat_close_input(&ctx_to_close);

        // Log that we've closed the input context to help with debugging
        log_info("Closed input context for stream %s to prevent memory leaks", stream_name);
    }

    // Free any carried-over packet and mark thread state as stopped
    // Free any carried-over packet to avoid leaking if the thread exits between segments
    if (thread_ctx->segment_info.pending_video_keyframe) {
        av_packet_unref(thread_ctx->segment_info.pending_video_keyframe);
        av_packet_free(&thread_ctx->segment_info.pending_video_keyframe);
        thread_ctx->segment_info.pending_video_keyframe = NULL;
        log_debug("Freed pending keyframe during thread cleanup for stream %s", stream_name);
    }

    // Every path through thread cleanup must publish the stopped state.
    thread_ctx->running = 0;

    pthread_mutex_destroy(&thread_ctx->context_mutex);

    // NOTE: Global FFmpeg network cleanup (avformat_network_deinit) is performed
    // once at backend shutdown via mp4_segment_recorder_cleanup(). It must not
    // be called from individual writer threads, otherwise other threads that
    // are still using FFmpeg network APIs can crash.

    // Log that we've completed cleanup
    log_info("Completed cleanup of FFmpeg resources for stream %s", stream_name);

    // Notify telemetry that recording has stopped
    metrics_set_recording_active(stream_name, false);

    log_info("RTSP reading thread for stream %s exited", stream_name);
    return NULL;
}

/**
 * Start a recording thread that reads from the RTSP stream and writes to the MP4 file
 * This function creates a new thread that handles all the recording logic
 */
int mp4_writer_start_recording_thread(mp4_writer_t *writer, const char *rtsp_url) {
    if (!writer || !rtsp_url) {
        return -1;
    }

    pthread_mutex_lock(&writer->thread_mutex);
    if (writer->thread_closing || writer->thread_ctx) {
        pthread_mutex_unlock(&writer->thread_mutex);
        return -1;
    }

    // Allocate and initialize thread context
    writer->thread_ctx = (mp4_writer_thread_t *)calloc(1, sizeof(mp4_writer_thread_t));
    if (!writer->thread_ctx) {
        pthread_mutex_unlock(&writer->thread_mutex);
        return -1;
    }

    // Initialize thread context
    writer->thread_ctx->writer = writer;
    writer->thread_ctx->running = 0;
    atomic_store(&writer->thread_ctx->shutdown_requested, 0);
    atomic_store(&writer->thread_ctx->force_reconnect, 0);
    safe_strcpy(writer->thread_ctx->rtsp_url, rtsp_url, sizeof(writer->thread_ctx->rtsp_url), 0);

    // Create thread with proper error handling
    int ret = pthread_create(&writer->thread_ctx->thread, NULL, mp4_writer_rtsp_thread, writer->thread_ctx);
    if (ret != 0) {
        free(writer->thread_ctx);
        writer->thread_ctx = NULL;
        pthread_mutex_unlock(&writer->thread_mutex);
        return -1;
    }

    // Wait for thread to start, but avoid infinite blocking
    const int max_wait_ms = 5000;      // Maximum time to wait for startup (5 seconds)
    int waited_ms = 0;
    while (!writer->thread_ctx->running && waited_ms < max_wait_ms) {
        // Allow global shutdown to break the wait early if requested
        if (is_shutdown_initiated()) {
            break;
        }
        usleep(50000);  // Sleep for 50ms
        waited_ms += 50;
    }

    // If the thread did not report running within the timeout, treat as failure
    if (!writer->thread_ctx->running) {
        log_error("MP4 writer thread for %s failed to start within %d ms",
                  writer->stream_name, max_wait_ms);

        // Signal the thread to shut down, if it is still initializing
        atomic_store(&writer->thread_ctx->shutdown_requested, 1);

        // Best-effort join; ignore errors since the thread may have already exited
        pthread_join(writer->thread_ctx->thread, NULL);

        free(writer->thread_ctx);
        writer->thread_ctx = NULL;
        pthread_mutex_unlock(&writer->thread_mutex);
        return -1;
    }

    // Register with shutdown coordinator
    writer->shutdown_component_id = register_component(
        writer->stream_name,
        COMPONENT_MP4_WRITER,
        writer,
        10  // Medium priority
    );

    if (writer->shutdown_component_id >= 0) {
        log_info("Registered MP4 writer for %s with shutdown coordinator, component ID: %d",
                writer->stream_name, writer->shutdown_component_id);
    } else {
        log_warn("Failed to register MP4 writer for %s with shutdown coordinator", writer->stream_name);
    }

    log_info("Started self-managing RTSP reading thread for %s", writer->stream_name);

    pthread_mutex_unlock(&writer->thread_mutex);
    return 0;
}

/**
 * Stop the recording thread
 * This function signals the recording thread to stop and waits for it to exit
 */
void mp4_writer_stop_recording_thread(mp4_writer_t *writer) {
    if (!writer) {
        return;
    }
    pthread_mutex_lock(&writer->thread_mutex);
    if (!writer->thread_ctx) {
        pthread_mutex_unlock(&writer->thread_mutex);
        return;
    }

    // SAFETY: Copy stream name to a local buffer immediately.
    // writer->stream_name is a char[] embedded in the struct so it can never
    // be NULL, but the struct itself may be freed/corrupted by another thread
    // racing with us (e.g. close_all_mp4_writers during shutdown).  A local
    // copy ensures we always have a safe string for logging.
    char sname[MAX_STREAM_NAME];
    if (writer->stream_name[0] > 0x1F && writer->stream_name[0] < 0x7F) {
        safe_strcpy(sname, writer->stream_name, MAX_STREAM_NAME, 0);
    } else {
        safe_strcpy(sname, "unknown", MAX_STREAM_NAME, 0);
    }

    // Keep the context published while joining. A concurrent stopper or
    // reader waits here until the worker has exited and the context is freed.
    mp4_writer_thread_t *tctx = writer->thread_ctx;
    pthread_t thread_handle = tctx->thread;

    // Signal thread to stop — the interrupt callback now checks this flag,
    // so any blocking FFmpeg call (av_read_frame, avformat_open_input) will
    // be interrupted promptly.
    atomic_store(&tctx->shutdown_requested, 1);

    // Use a timed join to prevent the main thread from blocking forever.
    // With the interrupt callback fix, the thread should exit quickly once
    // shutdown_requested is set. The timeout is a safety net.
    log_info("Joining recording thread for %s (running=%d)", sname, tctx->running);

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += 10;  // 10 second timeout

    int join_ret = pthread_timedjoin_np(thread_handle, NULL, &ts);
    if (join_ret == ETIMEDOUT) {
        // Do NOT use pthread_cancel() here: cancelling during FFmpeg calls can
        // corrupt internal allocator state. Also do NOT detach and return as
        // "stopped": the worker may still access tctx->writer.
        // The caller may close and free the writer immediately after this
        // function returns, so wait for the worker to finish before returning.
        log_warn("Recording thread for %s did not exit within 10 seconds; "
                 "waiting for cleanup to finish", sname);
        join_ret = pthread_join(thread_handle, NULL);
    }
    if (join_ret != 0) {
        log_error("Unable to join recording thread for %s (error %d)",
                  sname, join_ret);
        /* Continuing to close the writer would leave the worker with a
         * dangling pointer. Treat an unexpected join failure as fatal. */
        abort();
    } else {
        // Thread exited cleanly — safe to free resources
        tctx->running = 0;

        if (tctx->rtsp_url[0] != '\0') {
            memset(tctx->rtsp_url, 0, sizeof(tctx->rtsp_url));
        }

        free(tctx);
        writer->thread_ctx = NULL;
    }

    // Update component state in shutdown coordinator
    if (writer->shutdown_component_id >= 0) {
        update_component_state(writer->shutdown_component_id, COMPONENT_STOPPED);
        log_info("Updated MP4 writer component state to STOPPED for %s", sname);
    }

    log_info("Stopped RTSP reading thread for %s", sname);
    pthread_mutex_unlock(&writer->thread_mutex);
}

/**
 * Check if the recording thread is running and actively producing recordings
 *
 * This function checks not only if the thread is running, but also if it has
 * observed packet/retry activity recently. A thread that is "running" but has
 * not made progress in a long time is considered dead and should be restarted.
 */
int mp4_writer_is_recording(mp4_writer_t *writer) {
    int is_recording = 0;

    if (!writer) {
        return 0;
    }

    pthread_mutex_lock(&writer->thread_mutex);

    // If the writer is in the process of rotating, consider it as still recording
    if (writer->is_rotating) {
        is_recording = 1;
        goto done;
    }

    const mp4_writer_thread_t *thread_ctx = (const mp4_writer_thread_t *)writer->thread_ctx;
    if (!thread_ctx) {
        is_recording = 0;
        goto done;
    }

    // Check if the thread is running
    if (!thread_ctx->running) {
        is_recording = 0;
        goto done;
    }

    // CRITICAL FIX: Check if the recording is actually making progress.
    // A thread can be "running" but stuck in FFmpeg or not receiving packets.
    // Use at least 45 seconds, and extend the allowance for installations with
    // longer MP4 segments so a valid in-progress segment is not interrupted.
    time_t now = time(NULL);
    time_t last_packet = writer->last_packet_time;
    int inactivity_timeout = 45;
    if (writer->segment_duration > 0 && writer->segment_duration + 15 > inactivity_timeout) {
        inactivity_timeout = writer->segment_duration + 15;
    }

    // If last_packet_time is 0, the recording just started - give it time to initialize
    // Allow up to 60 seconds for initial connection and first packet
    if (last_packet == 0) {
        time_t creation_time = writer->creation_time;
        if (creation_time > 0 && (now - creation_time) > 60) {
            log_debug("MP4 recording for stream %s has been running for %ld seconds but never reported activity - considering it dead",
                    writer->stream_name, (long)(now - creation_time));
            is_recording = 0;
            goto done;
        }
        // Still initializing, consider it running
        is_recording = 1;
        goto done;
    }

    // Check if packet/retry activity has been observed recently
    long seconds_since_last_packet = (long)(now - last_packet);
    if (seconds_since_last_packet > inactivity_timeout) {
        log_debug("MP4 recording for stream %s has had no activity in %ld seconds (timeout %d) - considering it dead",
                writer->stream_name, seconds_since_last_packet, inactivity_timeout);
        is_recording = 0;
        goto done;
    }

    is_recording = 1;

done:
    pthread_mutex_unlock(&writer->thread_mutex);
    return is_recording;
}

/**
 * Signal the recording thread to force a reconnection
 * This is useful when the upstream source (e.g., go2rtc) has restarted
 */
void mp4_writer_signal_reconnect(mp4_writer_t *writer) {
    if (!writer) {
        return;
    }

    pthread_mutex_lock(&writer->thread_mutex);

    mp4_writer_thread_t *thread_ctx = (mp4_writer_thread_t *)writer->thread_ctx;
    if (thread_ctx && thread_ctx->running) {
        log_info("Signaling force reconnect for recording thread: %s", writer->stream_name);
        atomic_store(&thread_ctx->force_reconnect, 1);
    }

    pthread_mutex_unlock(&writer->thread_mutex);
}
