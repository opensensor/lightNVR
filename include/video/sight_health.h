/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Sight-health monitor: detects obstructed/blocked/relocated/frozen cameras
 * from downscaled grayscale frames.
 *
 * Pipeline per sampled (detection-sampled) frame:
 *   1. AVFrame -> 160x90 grayscale (libswscale, single pass).
 *   2. Per-stream state machine: LEARNING (first 30 samples, median reference
 *      is built) -> REFERENCED (metrics computed every sample).
 *   3. Metrics: frame variance, exposure-compensated mean absolute
 *      difference (MAD) vs reference (frame gain/offset matched to the
 *      reference before comparison, so global illumination changes do not
 *      register), fraction of pixels differing by more than a delta,
 *      Laplacian variance. Flat frames are classified as covered before any
 *      gain/offset work (a zero-variance frame has no usable statistics).
 *   4. Classification (first match wins):
 *        covered   - variance < variance_min  OR  compensated MAD vs reference
 *                    exceeds mad_covered_max
 *                    (flat/low-information frame, e.g. lens cap / dark frame,
 *                    or a scene so far from reference it must be an obstruction)
 *        frozen    - last 5 consecutive frames byte-identical
 *        moved     - compensated MAD vs reference exceeds moved_mad_min AND
 *                    changed-pixel fraction exceeds moved_pixel_fraction
 *                    (scene structure differs broadly)
 *        defocused - Laplacian variance < max(floor, reference_laplacian * ratio)
 *   5. A reason must hold for SIGHT_HEALTH_CONFIRM_COUNT consecutive samples
 *      before an `io.lightnvr.camera.obstructed.v1` event is emitted (once).
 *      A subsequent good sample after an obstruction emits
 *      `io.lightnvr.camera.view_restored.v1`. A cooldown of
 *      SIGHT_HEALTH_COOLDOWN_SECONDS separates consecutive obstructed events.
 *
 * PTZ suppression: sight_health_note_ptz_activity() marks a stream as
 * mid-move; for ptz_suppress_sec (default 15, clamped to 5..120) after the
 * call the classifier emits no obstructed/view_restored events (the state
 * machine keeps running for internal metrics). When the window expires the
 * reference is re-based to the current frame if it differs from the old
 * reference beyond the moved threshold, pending confirmation counters are
 * cleared, and no event is emitted about the move itself.
 *
 * The pure gray-buffer core (sight_health_state_*) has no ffmpeg, DB or
 * network dependencies and is unit-testable with synthetic buffers. The
 * frame entry point (sight_health_sample_frame) does the DB enabled-check,
 * the ffmpeg conversion and event publication.
 *
 * Low-memory builds: there is no separate compile-time path. The feature is
 * off by default everywhere (streams.sight_health_enabled defaults to 0), so
 * low-memory deployments simply never enable it; a disabled stream does zero
 * work (one indexed SELECT per detection-sampled frame).
 */

#ifndef LIGHTNVR_VIDEO_SIGHT_HEALTH_H
#define LIGHTNVR_VIDEO_SIGHT_HEALTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define SIGHT_HEALTH_WIDTH 160
#define SIGHT_HEALTH_HEIGHT 90
#define SIGHT_HEALTH_PIXELS (SIGHT_HEALTH_WIDTH * SIGHT_HEALTH_HEIGHT)

#define SIGHT_HEALTH_LEARN_FRAMES 30
#define SIGHT_HEALTH_CONFIRM_COUNT 3
#define SIGHT_HEALTH_FROZEN_RUN 5
#define SIGHT_HEALTH_COOLDOWN_SECONDS 600

#define SIGHT_HEALTH_REASON_NONE      0
#define SIGHT_HEALTH_REASON_COVERED   1
#define SIGHT_HEALTH_REASON_DEFOCUSED 2
#define SIGHT_HEALTH_REASON_MOVED     3
#define SIGHT_HEALTH_REASON_FROZEN    4

typedef int sight_health_reason_t;

#define SIGHT_HEALTH_DECISION_NONE      0
#define SIGHT_HEALTH_DECISION_OBSTRUCTED 1
#define SIGHT_HEALTH_DECISION_RESTORED   2

typedef int sight_health_decision_t;

typedef struct {
    double variance_min;        /* covered if frame variance is below this */
    double mad_covered_max;     /* covered if MAD vs reference exceeds this */
    double moved_mad_min;       /* moved if MAD vs reference exceeds this */
    double moved_pixel_fraction;/* fraction of pixels differing > moved_pixel_delta */
    double moved_pixel_delta;   /* per-pixel absolute difference counted as changed */
    double laplacian_ratio;     /* defocused if lap var < baseline * ratio */
    double laplacian_floor;     /* defocused if lap var < floor (absolute) */
    double ptz_suppress_sec;    /* PTZ quiet window after a move command; 5..120 */
    int confirm_count;
    int cooldown_sec;
    int sample_interval_sec;   /* zero by default: every detection sample */
} sight_health_config_t;

typedef enum {
    SIGHT_HEALTH_PHASE_LEARNING = 0,
    SIGHT_HEALTH_PHASE_REFERENCED = 1,
    SIGHT_HEALTH_PHASE_DISABLED = 2   /* resource allocation failed; vent no events */
} sight_health_phase_t;

typedef struct {
    sight_health_phase_t phase;
    uint8_t *learning;          /* LEARN_FRAMES * PIXELS while learning, else NULL */
    int learn_count;
    uint8_t reference[SIGHT_HEALTH_PIXELS];
    double reference_laplacian;
    uint8_t prev[SIGHT_HEALTH_PIXELS];
    bool has_prev;
    int identical_run;
    int bad_streak;
    bool obstructed_active;
    bool obstructed_emitted;
    time_t last_obstructed_emit; /* 0 => never emitted */
    sight_health_reason_t obstruct_reason;
    sight_health_config_t config;
    time_t last_sample;
    time_t ptz_suppress_until;  /* 0 = no PTZ window pending; set by note_ptz_activity */
} sight_health_state_t;

typedef struct {
    sight_health_decision_t decision;
    sight_health_reason_t reason; /* only meaningful for DECISION_OBSTRUCTED */
    sight_health_phase_t phase;
    double variance;
    double mad;
    double laplacian_variance;
    int consecutive_bad;
} sight_health_sample_t;

void sight_health_config_defaults(sight_health_config_t *cfg);
const char *sight_health_reason_string(sight_health_reason_t reason);

void sight_health_state_init(sight_health_state_t *st);
void sight_health_state_set_config(sight_health_state_t *st,
                                   const sight_health_config_t *cfg);
/* Feed one 160x90 grayscale sample. Learning-phase samples never emit. */
sight_health_sample_t sight_health_state_sample(sight_health_state_t *st,
                                                const uint8_t gray[SIGHT_HEALTH_PIXELS],
                                                time_t now);

/* Mark a stream as mid-PTZ-move: suppresses obstructed/view_restored emission
 * for the configured ptz_suppress_sec window (default 15 s, clamped 5..120).
 * On window expiry the reference is re-based to the current frame if it
 * differs beyond the moved threshold. Safe to call from any thread; a no-op
 * for unknown/NULL stream names beyond state housekeeping. */
void sight_health_note_ptz_activity(const char *stream_name);

struct AVFrame;
/* Check the per-stream enable flag + optional JSON config, downscale the
 * frame to 160x90 gray, update the per-stream state machine and publish
 * obstructed/view_restored events through the durable outbox when the state
 * machine transitions. No-op (before any conversion work) when the stream is
 * not enabled. Returns 0 on success, -1 on error, 1 when disabled. */
int sight_health_sample_frame(const char *stream_name,
                              const struct AVFrame *frame,
                              time_t now);

#endif /* LIGHTNVR_VIDEO_SIGHT_HEALTH_H */
