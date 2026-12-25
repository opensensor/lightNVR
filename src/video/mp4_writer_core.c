/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2025-2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * Core implementation of MP4 writer for storing camera streams
 */

#include "video/recording_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <signal.h>

// Define PATH_MAX if not defined
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libavutil/time.h>
#include <pthread.h>

#include "database/database_manager.h"
#include "core/config.h"
#include "core/logger.h"
#include "utils/strings.h"
#include "video/stream_manager.h"
#include "video/streams.h"
#include "video/mp4_writer.h"
#include "video/mp4_writer_internal.h"
#include "storage/storage_manager_streams_cache.h"
#include "telemetry/recording_io_metrics.h"

extern active_recording_t active_recordings[MAX_STREAMS];

/* The packet-fed writer has no record_segment() shutdown path. Drain its
 * transcoder before the trailer, including recordings shorter than one frame. */
static int flush_writer_audio(mp4_writer_t *writer)
{
    if (writer->audio.stream_idx < 0 ||
        (unsigned)writer->audio.stream_idx >= writer->output_ctx->nb_streams) return 0;
    AVStream *stream = writer->output_ctx->streams[writer->audio.stream_idx];
    AVPacket **packets = NULL;
    int count = 0, padding = 0;
    int ret = mp4_writer_flush_audio(writer, &packets, &count, &padding);
    if (ret >= 0) {
        for (int i = 0; i < count; i++) {
            AVPacket *packet = packets[i];
            packet->stream_index = stream->index;
            if (i == count - 1 && padding > 0) {
                int effective_padding = padding;
                if (effective_padding > packet->duration) {
                    effective_padding = packet->duration;
                }
                if (effective_padding > 0) {
                    packet->duration -= effective_padding;
                    stream->codecpar->trailing_padding = effective_padding;
                }
            }
            av_packet_rescale_ts(packet, packet->time_base, stream->time_base);
            ret = av_interleaved_write_frame(writer->output_ctx, packet);
            if (ret < 0) break;
        }
    }
    for (int i = 0; i < count; i++) av_packet_free(&packets[i]);
    av_free(packets);
    if (ret < 0) {
        recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                    RECORDING_IO_OPERATION_PACKET, ret);
        log_error("Failed to drain AAC audio for %s: %d", writer->stream_name, ret);
    }
    return ret;
}

/**
 * Create a new MP4 writer
 */
mp4_writer_t *mp4_writer_create(const char *output_path, const char *stream_name) {
    mp4_writer_t *writer = calloc(1, sizeof(mp4_writer_t));
    if (!writer) {
        recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                    RECORDING_IO_OPERATION_ALLOCATE, ENOMEM);
        log_error("Failed to allocate memory for MP4 writer");
        return NULL;
    }

    // Initialize writer
    safe_strcpy(writer->output_path, output_path, sizeof(writer->output_path), 0);
    safe_strcpy(writer->stream_name, stream_name, sizeof(writer->stream_name), 0);
    writer->first_dts = AV_NOPTS_VALUE;
    writer->first_pts = AV_NOPTS_VALUE;
    writer->last_dts = AV_NOPTS_VALUE;
    writer->is_initialized = 0;
    writer->creation_time = time(NULL);
    writer->last_packet_time = 0;  // Initialize to 0 to indicate no packets written yet
    writer->has_audio = 1;         // Initialize to 1 to enable audio by default
    writer->current_recording_id = 0; // Initialize to 0 to indicate no recording ID yet
    safe_strcpy(writer->trigger_type, "scheduled", sizeof(writer->trigger_type), 0); // Default to scheduled
    writer->schedule_restricted = 0;

    // Initialize audio state
    writer->audio.stream_idx = -1; // Initialize to -1 to indicate no audio stream
    writer->audio.first_dts = AV_NOPTS_VALUE;
    writer->audio.last_pts = 0;
    writer->audio.last_dts = AV_NOPTS_VALUE;
    writer->audio.initialized = 0;
    writer->audio.time_base.num = 1;
    writer->audio.time_base.den = 48000; // Default to 48kHz
    writer->audio.frame_size = 1024;    // Default audio frame size for Opus

    // Initialize segment-related fields
    writer->segment_duration = 0;  // Default to 0 (no rotation)
    writer->last_rotation_time = time(NULL);
    writer->waiting_for_keyframe = 0;
    writer->is_rotating = 0;       // Initialize rotation flag
    writer->shutdown_component_id = -1; // Initialize to -1 to indicate not registered
    writer->pending_audio_codecpar = NULL; // Populated by udt_start_recording(), consumed by mp4_writer_initialize()
    writer->pending_audio_time_base = (AVRational){0, 1}; // Set alongside pending_audio_codecpar

    // Extract output directory from output path
    safe_strcpy(writer->output_dir, output_path, sizeof(writer->output_dir), 0);
    char *last_slash = strrchr(writer->output_dir, '/');
    if (!last_slash) {
        // No directory separator: use current directory
        safe_strcpy(writer->output_dir, ".", sizeof(writer->output_dir), 0);
    } else if (last_slash == writer->output_dir) {
        // Path like "/file.mp4": preserve root directory "/"
        writer->output_dir[1] = '\0';
    } else {
        *last_slash = '\0';  // Truncate at the last slash to get directory
    }

    // Initialize mutexes
    pthread_mutex_init(&writer->mutex, NULL);
    pthread_mutex_init(&writer->audio.mutex, NULL);
    pthread_mutex_init(&writer->thread_mutex, NULL);

    log_info("Created MP4 writer for stream %s at %s", stream_name, output_path);

    return writer;
}

/**
 * Set the segment duration for MP4 rotation
 */
void mp4_writer_set_segment_duration(mp4_writer_t *writer, int segment_duration) {
    if (!writer) {
        log_error("NULL writer passed to mp4_writer_set_segment_duration");
        return;
    }

    writer->segment_duration = segment_duration;
    writer->last_rotation_time = time(NULL);
    writer->waiting_for_keyframe = 0;

    log_info("Set segment duration to %d seconds for stream %s",
             segment_duration, writer->stream_name ? writer->stream_name : "unknown");
}

/**
 * Get the actual end time of a recording based on its start time and video duration
 */
/**
 * Return the actual encoded duration of a finalized MP4 file by reading its
 * container metadata.  Must only be called after the file has been fully
 * written (av_write_trailer + avio_closep already called).
 *
 * @param path  Full path to the closed MP4 file
 * @return      Duration in seconds (>= 0.0), or -1.0 on error
 */
double get_mp4_file_duration_seconds(const char *path) {
    if (!path || path[0] == '\0') return -1.0;

    AVFormatContext *fmt = NULL;
    if (avformat_open_input(&fmt, path, NULL, NULL) != 0) {
        log_warn("get_mp4_file_duration_seconds: cannot open '%s'", path);
        return -1.0;
    }

    double duration = -1.0;
    if (avformat_find_stream_info(fmt, NULL) >= 0 &&
        fmt->duration != AV_NOPTS_VALUE) {
        duration = (double)fmt->duration / (double)AV_TIME_BASE;
    }

    avformat_close_input(&fmt);
    return duration;
}

/**
 * Close the MP4 writer and release all resources.
 *
 * Close sequence (order matters):
 *  1. Stop the RTSP recording thread (if running)
 *  2. Write the MP4 trailer and close the AVIOContext  ← file is now complete
 *  3. Free stream codec parameters and the AVFormatContext
 *  4. Stat the file for its final size
 *  5. Read the actual duration from the closed MP4 container
 *  6. Update the database record with accurate end_time and size
 *  7. Destroy mutexes, cleanup audio transcoder, free writer struct
 *
 * The old code did step 6 before steps 1-3, which meant the MP4 container
 * was not yet finalized when avformat_open_input was called inside
 * get_recording_end_time(), producing inaccurate durations.
 */
int mp4_writer_close(mp4_writer_t *writer) {
    if (!writer) {
        log_warn("NULL writer passed to mp4_writer_close");
        return -1;
    }
    int status = 0;

    log_info("Closing MP4 writer for stream %s at %s",
             writer->stream_name ? writer->stream_name : "unknown",
             writer->output_path ? writer->output_path : "unknown");

    /* ------------------------------------------------------------------ *
     * 1. Stop the RTSP recording thread so it no longer writes packets.  *
     * ------------------------------------------------------------------ */
    pthread_mutex_lock(&writer->thread_mutex);
    writer->thread_closing = true;
    pthread_mutex_unlock(&writer->thread_mutex);
    mp4_writer_stop_recording_thread(writer);

    /* ------------------------------------------------------------------ *
     * 2-3. Write trailer, close AVIOContext, free FFmpeg resources.      *
     *      The file is complete and readable on disk after this block.   *
     * ------------------------------------------------------------------ */
    if (writer->output_ctx) {
        if (writer->is_initialized && writer->output_ctx->pb) {
            int flush_ret = flush_writer_audio(writer);
            if (flush_ret < 0 && status == 0) status = flush_ret;

            int ret = av_write_trailer(writer->output_ctx);
            if (ret < 0) {
                status = ret;
                recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                            RECORDING_IO_OPERATION_TRAILER, ret);
                char error_buf[AV_ERROR_MAX_STRING_SIZE] = {0};
                av_strerror(ret, error_buf, AV_ERROR_MAX_STRING_SIZE);
                log_warn("Failed to write trailer for MP4 writer: %s", error_buf);
            }
        }

        if (writer->output_ctx->pb) {
            int close_ret = recording_file_close(&writer->output_ctx->pb);
            if (close_ret < 0) {
                if (status == 0) status = close_ret;
                recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                            RECORDING_IO_OPERATION_CLOSE,
                                            close_ret);
            }
        }

        /* Free codec parameters for every stream in the output context */
        for (unsigned int i = 0; i < writer->output_ctx->nb_streams; i++) {
            if (writer->output_ctx->streams[i] &&
                writer->output_ctx->streams[i]->codecpar) {
                avcodec_parameters_free(&writer->output_ctx->streams[i]->codecpar);
            }
        }

        avformat_free_context(writer->output_ctx);
        writer->output_ctx = NULL;
    }

    // A detection clip may stop before its first keyframe initializes the muxer.
    if (writer->reserved_output && !writer->is_initialized && status == 0) {
        log_warn("Recording stopped before muxer initialization: %s", writer->output_path);
        status = AVERROR_INVALIDDATA;
    }
    int reserved_close = recording_file_close(&writer->reserved_output);
    if (reserved_close < 0) {
        if (status == 0) status = reserved_close;
        recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                    RECORDING_IO_OPERATION_CLOSE, reserved_close);
    }

    /* ------------------------------------------------------------------ *
     * 4-6. Now that the file is closed: stat size, read actual duration, *
     *      then update the database with accurate values.                *
     * ------------------------------------------------------------------ */
    if (status == 0 &&
        writer->current_recording_id > 0 &&
        writer->output_path[0] != '\0') {
        struct stat st;
        // Continuous recording uses record_segment's own muxer, so the
        // packet writer's is_initialized flag cannot establish completion.
        if (stat(writer->output_path, &st) != 0) {
            int stat_error = errno;
            recording_io_report_failure(RECORDING_IO_RESOURCE_RECORDING,
                                        RECORDING_IO_OPERATION_FILESYSTEM,
                                        stat_error);
            log_warn("Failed to stat '%s' during close: %s",
                     writer->output_path, strerror(stat_error));
            status = AVERROR(stat_error);
        } else if (st.st_size <= 0) {
            log_warn("Leaving empty recording incomplete: %s", writer->output_path);
            status = AVERROR_INVALIDDATA;
        } else {
            uint64_t size_bytes = (uint64_t)st.st_size;
            time_t end_time = st.st_mtime;
            double dur = get_mp4_file_duration_seconds(writer->output_path);
            if (dur < 0) {
                log_error("Failed to probe duration for '%s'; leaving recording (ID: %llu) incomplete",
                          writer->output_path, (unsigned long long)writer->current_recording_id);
                status = AVERROR_INVALIDDATA;
            } else {
                recording_metadata_t metadata;
                // A delayed trailer can move mtime past the last frame. Round up
                // fractional seconds so short clips retain a nonzero interval.
                if (dur > 0 && get_recording_metadata_by_id(writer->current_recording_id, &metadata) == 0 &&
                    metadata.start_time > 0) {
                    // The container duration comes from int64 microseconds.
                    // Check the sum before narrowing to the platform's time_t.
                    int64_t seconds = (int64_t)ceil(dur);
                    int64_t max_time = sizeof(time_t) == 4 ? INT32_MAX : INT64_MAX;
                    if (seconds <= max_time - metadata.start_time) {
                        end_time = metadata.start_time + (time_t)seconds;
                    }
                }

                int metadata_ret =
                    update_recording_metadata(writer->current_recording_id, end_time, size_bytes, true);
                if (metadata_ret == 0) {
                    log_info("Marked recording (ID: %llu) as complete (dur=%.1fs, size=%llu bytes)",
                             (unsigned long long)writer->current_recording_id, dur,
                             (unsigned long long)size_bytes);
                    update_stream_storage_cache_add_recording(writer->stream_name, size_bytes);
                } else {
                    log_error("Failed to mark recording (ID: %llu) complete; update result=%d",
                              (unsigned long long)writer->current_recording_id, metadata_ret);
                    status = metadata_ret;
                }
            }
        }
    }

    if (writer->is_rotating) {
        log_warn("MP4 writer was still rotating during close, forcing rotation to complete");
        writer->is_rotating = 0;
        writer->waiting_for_keyframe = 0;
    }

    /* ------------------------------------------------------------------ *
     * 7. Destroy mutexes, cleanup audio transcoder, free struct.         *
     * ------------------------------------------------------------------ */
    int mutex_result = pthread_mutex_destroy(&writer->mutex);
    if (mutex_result != 0) {
        log_warn("Failed to destroy writer mutex: %s", strerror(mutex_result));
    }

    mutex_result = pthread_mutex_destroy(&writer->audio.mutex);
    if (mutex_result != 0) {
        log_warn("Failed to destroy audio mutex: %s", strerror(mutex_result));
    }

    mp4_writer_free_audio(writer);

    if (writer->pending_audio_codecpar) {
        avcodec_parameters_free(&writer->pending_audio_codecpar);
        writer->pending_audio_codecpar = NULL;
    }

    pthread_mutex_destroy(&writer->thread_mutex);
    free(writer);

    log_info("MP4 writer closed and resources freed");
    return status;
}
