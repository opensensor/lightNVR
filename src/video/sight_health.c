/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Per-stream camera sight-health monitor. See include/video/sight_health.h
 * for the pipeline description and the meaning of the metrics.
 *
 * Design notes:
 *  - The gray-buffer core (sight_health_state_*) is self-contained and unit
 *    tested with synthetic buffers; it performs no I/O, no allocation after
 *    init, and no ffmpeg calls.
 *  - sight_health_sample_frame() is the production entry point. It checks
 *    streams.sight_health_enabled BEFORE doing any conversion work, so a
 *    disabled stream costs one indexed SELECT per detection-sampled frame.
 *  - Downscaling is done with a direct swscale pass to 160x90 GRAY8 (no full
 *    frame RGB buffer is materialised).
 *  - Per-stream state lives in a fixed-size slot table; a full table drops
 *    samples with a warning instead of growing without bound.
 */

#define _POSIX_C_SOURCE 200809L

#include "video/sight_health.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavutil/frame.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>

#include <cjson/cJSON.h>
#include <sqlite3.h>

#include "core/config.h"
#include "core/event_producers.h"
#include "core/logger.h"
#include "database/db_core.h"

#define SIGHT_HEALTH_MAX_STREAMS 64

void sight_health_config_defaults(sight_health_config_t *cfg) {
    if (!cfg) return;
    cfg->confirm_count = SIGHT_HEALTH_CONFIRM_COUNT;
    cfg->cooldown_sec = SIGHT_HEALTH_COOLDOWN_SECONDS;
    cfg->sample_interval_sec = 0;
    cfg->variance_min = 8.0;      /* below this a frame carries no usable detail */
    cfg->mad_covered_max = 110.0; /* MAD vs reference this large => not the same scene */
    cfg->moved_mad_min = 25.0;    /* MAD vs reference this large => relocated view */
    cfg->moved_pixel_fraction = 0.5;
    cfg->moved_pixel_delta = 40.0;
    cfg->laplacian_ratio = 0.35;  /* keep 35% of the learnt sharpness */
    cfg->laplacian_floor = 25.0;  /* absolute floor, must not dominate easy scenes */
    cfg->ptz_suppress_sec = 15.0; /* quiet window after a PTZ move command */
}

static double ptz_suppress_seconds(const sight_health_config_t *cfg) {
    double sec = cfg ? cfg->ptz_suppress_sec : 15.0;
    if (!isfinite(sec)) sec = 15.0;
    if (sec < 5.0) sec = 5.0;
    if (sec > 120.0) sec = 120.0;
    return sec;
}

const char *sight_health_reason_string(sight_health_reason_t reason) {
    switch (reason) {
        case SIGHT_HEALTH_REASON_COVERED: return "covered";
        case SIGHT_HEALTH_REASON_DEFOCUSED: return "defocused";
        case SIGHT_HEALTH_REASON_MOVED: return "moved";
        case SIGHT_HEALTH_REASON_FROZEN: return "frozen";
        default: return "none";
    }
}

void sight_health_state_init(sight_health_state_t *st) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->phase = SIGHT_HEALTH_PHASE_LEARNING;
    st->learning = malloc((size_t)SIGHT_HEALTH_LEARN_FRAMES * SIGHT_HEALTH_PIXELS);
    if (!st->learning) {
        st->phase = SIGHT_HEALTH_PHASE_DISABLED; /* no events, no reference */
    }
    st->learn_count = 0;
    st->reference_laplacian = 0.0;
    st->has_prev = false;
    st->identical_run = 0;
    st->bad_streak = 0;
    st->obstructed_active = false;
    st->obstructed_emitted = false;
    st->last_obstructed_emit = 0;
    st->obstruct_reason = SIGHT_HEALTH_REASON_NONE;
    sight_health_config_defaults(&st->config);
}

void sight_health_state_set_config(sight_health_state_t *st,
                                   const sight_health_config_t *cfg) {
    if (!st || !cfg) return;
    st->config = *cfg;
    if (!isfinite(st->config.ptz_suppress_sec) ||
        st->config.ptz_suppress_sec < 5.0) {
        st->config.ptz_suppress_sec = 5.0;
    }
    if (st->config.ptz_suppress_sec > 120.0) {
        st->config.ptz_suppress_sec = 120.0;
    }
}

static uint8_t gray_u8(double v) {
    if (v < 0.0) return 0;
    if (v > 255.0) return 255;
    return (uint8_t)(v + 0.5);
}

static int compare_u8(const void *a, const void *b) {
    return (int)*(const uint8_t *)a - (int)*(const uint8_t *)b;
}

static double frame_variance(const uint8_t *g) {
    double sum = 0.0, sumsq = 0.0;
    for (int i = 0; i < SIGHT_HEALTH_PIXELS; i++) {
        double v = (double)g[i];
        sum += v;
        sumsq += v * v;
    }
    double mean = sum / (double)SIGHT_HEALTH_PIXELS;
    double var = sumsq / (double)SIGHT_HEALTH_PIXELS - mean * mean;
    return var < 0.0 ? 0.0 : var;
}

/* Gain/offset matching: remap the sampled frame to the reference's mean and
 * standard deviation before comparing. Monotonic global exposure changes
 * (day/night gain, gamma, auto-exposure) then contribute ~nothing to the
 * residual, while scene-structure changes (a pan/re-aim) survive, because no
 * single gain/offset can align two different scenes. Residual MAD/changed
 * stay in raw pixel units, so the configured thresholds keep their meaning.
 * Flat frames are caught by the variance check before this is used; a tiny
 * sigma is still guarded here. */
static void moment_matched_metrics(const uint8_t *a, const uint8_t *ref,
                                   double delta,
                                   double *mad_out, double *changed_out) {
    double sa = 0.0, sb = 0.0;
    for (int i = 0; i < SIGHT_HEALTH_PIXELS; i++) {
        sa += a[i];
        sb += ref[i];
    }
    double mean_a = sa / SIGHT_HEALTH_PIXELS;
    double mean_r = sb / SIGHT_HEALTH_PIXELS;
    double va = 0.0, vr = 0.0;
    for (int i = 0; i < SIGHT_HEALTH_PIXELS; i++) {
        double da = (double)a[i] - mean_a;
        double db = (double)ref[i] - mean_r;
        va += da * da;
        vr += db * db;
    }
    double sigma_a = sqrt(va / SIGHT_HEALTH_PIXELS);
    double sigma_r = sqrt(vr / SIGHT_HEALTH_PIXELS);
    double scale = (sigma_a > 1e-6) ? sigma_r / sigma_a : 1.0;
    double sum = 0.0;
    unsigned long changed = 0;
    for (int i = 0; i < SIGHT_HEALTH_PIXELS; i++) {
        double matched = ((double)a[i] - mean_a) * scale + mean_r;
        double d = fabs(matched - (double)ref[i]);
        sum += d;
        if (d > delta) changed++;
    }
    *mad_out = sum / (double)SIGHT_HEALTH_PIXELS;
    *changed_out = (double)changed / (double)SIGHT_HEALTH_PIXELS;
}

/* Variance of the 3x3 Laplacian response over interior pixels. */
static double laplacian_variance(const uint8_t *g) {
    const int w = SIGHT_HEALTH_WIDTH, h = SIGHT_HEALTH_HEIGHT;
    double sum = 0.0;
    int count = 0;
    for (int y = 1; y < h - 1; y++) {
        for (int x = 1; x < w - 1; x++) {
            int i = y * w + x;
            int lap = 4 * (int)g[i] - (int)g[i - 1] - (int)g[i + 1]
                      - (int)g[i - w] - (int)g[i + w];
            sum += (double)lap;
            count++;
        }
    }
    if (count == 0) return 0.0;
    double mean = sum / (double)count;
    double var_acc = 0.0;
    for (int y = 1; y < h - 1; y++) {
        for (int x = 1; x < w - 1; x++) {
            int i = y * w + x;
            int lap = 4 * (int)g[i] - (int)g[i - 1] - (int)g[i + 1]
                      - (int)g[i - w] - (int)g[i + w];
            double d = (double)lap - mean;
            var_acc += d * d;
        }
    }
    return var_acc / (double)count;
}

static void build_reference(sight_health_state_t *st) {
    uint8_t vals[SIGHT_HEALTH_LEARN_FRAMES];
    for (int p = 0; p < SIGHT_HEALTH_PIXELS; p++) {
        for (int f = 0; f < SIGHT_HEALTH_LEARN_FRAMES; f++) {
            vals[f] = st->learning[f * SIGHT_HEALTH_PIXELS + p];
        }
        qsort(vals, SIGHT_HEALTH_LEARN_FRAMES, sizeof(uint8_t), compare_u8);
        int hi = vals[SIGHT_HEALTH_LEARN_FRAMES / 2];
        int lo = vals[SIGHT_HEALTH_LEARN_FRAMES / 2 - 1];
        st->reference[p] = gray_u8((hi + lo) / 2.0);
    }
    free(st->learning);
    st->learning = NULL;
    st->reference_laplacian = laplacian_variance(st->reference);
    st->phase = SIGHT_HEALTH_PHASE_REFERENCED;
}

static sight_health_sample_t make_sample(sight_health_sample_t *out,
                                         sight_health_decision_t decision,
                                         sight_health_reason_t reason,
                                         sight_health_phase_t phase,
                                         double variance, double mad,
                                         double lap, int bad) {
    out->decision = decision;
    out->reason = reason;
    out->phase = phase;
    out->variance = variance;
    out->mad = mad;
    out->laplacian_variance = lap;
    out->consecutive_bad = bad;
    return *out;
}

sight_health_sample_t sight_health_state_sample(sight_health_state_t *st,
                                                const uint8_t gray[SIGHT_HEALTH_PIXELS],
                                                time_t now) {
    sight_health_sample_t out;
    memset(&out, 0, sizeof(out));
    if (!st || !gray) {
        out.phase = SIGHT_HEALTH_PHASE_DISABLED;
        return out;
    }
    if (st->phase == SIGHT_HEALTH_PHASE_DISABLED) {
        return make_sample(&out, SIGHT_HEALTH_DECISION_NONE,
                           SIGHT_HEALTH_REASON_NONE, st->phase, 0, 0, 0, 0);
    }

    if (st->has_prev && now >= st->last_sample &&
        now - st->last_sample < st->config.sample_interval_sec) {
        return make_sample(&out, SIGHT_HEALTH_DECISION_NONE,
                           SIGHT_HEALTH_REASON_NONE, st->phase, 0, 0, 0, st->bad_streak);
    }
    st->last_sample = now;
    bool identical = st->has_prev &&
        memcmp(st->prev, gray, SIGHT_HEALTH_PIXELS) == 0;
    st->identical_run = identical ? st->identical_run + 1 : 1;

    if (st->phase == SIGHT_HEALTH_PHASE_LEARNING) {
        if (st->learning) {
            memcpy(st->learning + (size_t)st->learn_count * SIGHT_HEALTH_PIXELS,
                   gray, SIGHT_HEALTH_PIXELS);
            st->learn_count++;
            if (st->learn_count >= SIGHT_HEALTH_LEARN_FRAMES) {
                build_reference(st);
            }
        }
        memcpy(st->prev, gray, SIGHT_HEALTH_PIXELS);
        st->has_prev = true;
        return make_sample(&out, SIGHT_HEALTH_DECISION_NONE,
                           SIGHT_HEALTH_REASON_NONE, st->phase,
                           0.0, 0.0, 0.0, 0);
    }

    double variance = frame_variance(gray);
    double mad = 0.0, changed = 0.0;
    moment_matched_metrics(gray, st->reference, st->config.moved_pixel_delta,
                            &mad, &changed);
    double lap = laplacian_variance(gray);

    /* PTZ quiet window: suppress classification/emission entirely, then
     * re-baseline the reference at expiry if the view actually changed. */
    bool ptz_active = false;
    if (st->ptz_suppress_until != 0) {
        if (now < st->ptz_suppress_until) {
            ptz_active = true;
        } else {
            if (mad > st->config.moved_mad_min &&
                changed > st->config.moved_pixel_fraction) {
                /* Re-base to the new view; the move itself never emits. */
                memcpy(st->reference, gray, SIGHT_HEALTH_PIXELS);
                st->reference_laplacian = lap;
                mad = 0.0;
                changed = 0.0;
                st->identical_run = 1;
                st->obstructed_active = false;
                st->obstructed_emitted = false;
                st->obstruct_reason = SIGHT_HEALTH_REASON_NONE;
            }
            st->bad_streak = 0;
            st->ptz_suppress_until = 0;
        }
    }

    sight_health_reason_t reason = SIGHT_HEALTH_REASON_NONE;
    if (ptz_active) {
        /* keep internal metrics (variance/mad/lap), but emit nothing,
         * accumulate no confirmation, and don't let frozen accumulate */
        st->bad_streak = 0;
        st->identical_run = 0;
    } else if (variance < st->config.variance_min || mad > st->config.mad_covered_max) {
        reason = SIGHT_HEALTH_REASON_COVERED;
    } else if (st->identical_run >= SIGHT_HEALTH_FROZEN_RUN) {
        reason = SIGHT_HEALTH_REASON_FROZEN;
    } else if (mad > st->config.moved_mad_min &&
               changed > st->config.moved_pixel_fraction) {
        reason = SIGHT_HEALTH_REASON_MOVED;
    } else {
        double lap_floor = fmax(st->config.laplacian_floor,
                                st->reference_laplacian * st->config.laplacian_ratio);
        if (lap < lap_floor) {
            reason = SIGHT_HEALTH_REASON_DEFOCUSED;
        }
    }

    sight_health_decision_t decision = SIGHT_HEALTH_DECISION_NONE;

    if (ptz_active) {
        /* No events, no state transitions; metrics still reported above. */
    } else if (reason != SIGHT_HEALTH_REASON_NONE) {
        st->bad_streak++;
        if (st->bad_streak >= st->config.confirm_count && !st->obstructed_active) {
            if (st->last_obstructed_emit == 0 ||
                (now - st->last_obstructed_emit) >= st->config.cooldown_sec) {
                decision = SIGHT_HEALTH_DECISION_OBSTRUCTED;
                st->last_obstructed_emit = now;
                st->obstructed_emitted = true;
            } else {
                /* Cooldown in effect: mark active but suppress the event. */
                st->obstructed_emitted = false;
            }
            st->obstructed_active = true;
            st->obstruct_reason = reason;
        }
    } else {
        st->bad_streak = 0;
        if (st->obstructed_active) {
            if (st->obstructed_emitted) {
                decision = SIGHT_HEALTH_DECISION_RESTORED;
            }
            st->obstructed_active = false;
            st->obstructed_emitted = false;
        }
    }

    memcpy(st->prev, gray, SIGHT_HEALTH_PIXELS);
    st->has_prev = true;
    return make_sample(&out, decision, reason, st->phase, variance, mad, lap,
                       st->bad_streak);
}

/* ---- production entry point: enabled check + ffmpeg conversion + publish ---- */

typedef struct {
    char name[MAX_STREAM_NAME];
    sight_health_state_t state;
    bool used;
} sight_health_slot_t;

static sight_health_slot_t slots[SIGHT_HEALTH_MAX_STREAMS];
static pthread_mutex_t slots_mutex = PTHREAD_MUTEX_INITIALIZER;

static bool parse_config_json(const char *json, sight_health_config_t *cfg) {
    bool ok = false;
    cJSON *root = cJSON_Parse(json);
    if (!root) return false;
    if (cJSON_IsObject(root)) {
        cJSON *item;
        #define READ_NUM(key, field)                                            \
            do {                                                                \
                item = cJSON_GetObjectItemCaseSensitive(root, key);             \
                if (cJSON_IsNumber(item) && isfinite(item->valuedouble) &&      \
                    item->valuedouble >= 0.0) {                                  \
                    cfg->field = item->valuedouble;                             \
                }                                                               \
            } while (0)
        READ_NUM("variance_min", variance_min);
        READ_NUM("mad_covered_max", mad_covered_max);
        READ_NUM("moved_mad_min", moved_mad_min);
        READ_NUM("moved_pixel_fraction", moved_pixel_fraction);
        READ_NUM("moved_pixel_delta", moved_pixel_delta);
        READ_NUM("laplacian_ratio", laplacian_ratio);
        READ_NUM("laplacian_floor", laplacian_floor);
        READ_NUM("ptz_suppress_sec", ptz_suppress_sec);
        #undef READ_NUM
        item = cJSON_GetObjectItemCaseSensitive(root, "confirm_count");
        if (cJSON_IsNumber(item) && item->valueint >= 1 && item->valueint <= 10)
            cfg->confirm_count = item->valueint;
        item = cJSON_GetObjectItemCaseSensitive(root, "cooldown_sec");
        if (cJSON_IsNumber(item) && item->valueint >= 0 && item->valueint <= 86400)
            cfg->cooldown_sec = item->valueint;
        item = cJSON_GetObjectItemCaseSensitive(root, "sample_interval_sec");
        if (cJSON_IsNumber(item) && item->valueint >= 1 && item->valueint <= 60)
            cfg->sample_interval_sec = item->valueint;
        ok = true;
    }
    cJSON_Delete(root);
    return ok;
}

/* Returns true when the stream has opted in; fills *cfg with effective config. */
static bool sight_health_stream_settings(const char *stream_name,
                                         sight_health_config_t *cfg) {
    sight_health_config_defaults(cfg);
    sqlite3 *db = get_db_handle();
    if (!db) return false; /* DB not ready: stay disabled */
    pthread_mutex_t *db_mutex = get_db_mutex();
    if (db_mutex) pthread_mutex_lock(db_mutex);
    sqlite3_stmt *stmt = NULL;
    bool enabled = false;
    if (sqlite3_prepare_v2(db,
            "SELECT sight_health_enabled, sight_health_config FROM streams WHERE name = ?;",
            -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, stream_name, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            if (sqlite3_column_int(stmt, 0) != 0) {
                enabled = true;
                const unsigned char *json = sqlite3_column_text(stmt, 1);
                if (json && json[0] != '\0') {
                    sight_health_config_t overrides;
                    sight_health_config_defaults(&overrides);
                    if (parse_config_json((const char *)json, &overrides)) {
                        *cfg = overrides;
                    } else {
                        log_warn("[%s] invalid sight_health_config JSON; using defaults",
                                 stream_name);
                    }
                }
            }
        }
    } else {
        /* Column/migration missing (e.g. migration not yet applied): stay disabled. */
        log_debug("sight health lookup failed for stream %s; treating as disabled",
                  stream_name);
    }
    if (stmt) sqlite3_finalize(stmt);
    if (db_mutex) pthread_mutex_unlock(db_mutex);
    return enabled;
}

static sight_health_slot_t *slot_for_stream(const char *stream_name) {
    int free_slot = -1;
    for (int i = 0; i < SIGHT_HEALTH_MAX_STREAMS; i++) {
        if (slots[i].used &&
            strncmp(slots[i].name, stream_name, MAX_STREAM_NAME) == 0) {
            return &slots[i];
        }
        if (!slots[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return NULL;
    sight_health_slot_t *slot = &slots[free_slot];
    memset(slot->name, 0, sizeof(slot->name));
    snprintf(slot->name, sizeof(slot->name), "%s", stream_name);
    sight_health_state_init(&slot->state);
    slot->used = true;
    return slot;
}

void sight_health_note_ptz_activity(const char *stream_name) {
    if (!stream_name) return;
    sight_health_config_t cfg;
    /* fills cfg with defaults (plus any stored overrides) in all cases */
    if (!sight_health_stream_settings(stream_name, &cfg)) return;
    time_t until = time(NULL) + (time_t)ptz_suppress_seconds(&cfg);
    pthread_mutex_lock(&slots_mutex);
    sight_health_slot_t *slot = slot_for_stream(stream_name);
    if (slot) {
        slot->state.ptz_suppress_until = until;
    } else {
        log_warn("[%s] sight health: slot table full, PTZ suppression not recorded",
                 stream_name);
    }
    pthread_mutex_unlock(&slots_mutex);
}

static int frame_to_gray160(const struct AVFrame *frame, uint8_t out[SIGHT_HEALTH_PIXELS]) {
    if (!frame || frame->width <= 0 || frame->height <= 0 ||
        frame->format == AV_PIX_FMT_NONE || frame->hw_frames_ctx || !frame->data[0]) {
        return -1;
    }
    struct SwsContext *sws = sws_getContext(frame->width, frame->height, frame->format,
                                            SIGHT_HEALTH_WIDTH, SIGHT_HEALTH_HEIGHT,
                                            AV_PIX_FMT_GRAY8, SWS_BILINEAR,
                                            NULL, NULL, NULL);
    if (!sws) return -1;
    uint8_t *dst[4] = { out, NULL, NULL, NULL };
    int linesize[4] = { SIGHT_HEALTH_WIDTH, 0, 0, 0 };
    int rows = sws_scale(sws, (const uint8_t * const *)frame->data, frame->linesize,
                         0, frame->height, dst, linesize);
    sws_freeContext(sws);
    return rows == SIGHT_HEALTH_HEIGHT ? 0 : -1;
}

int sight_health_sample_frame(const char *stream_name,
                              const struct AVFrame *frame,
                              time_t now) {
    if (!stream_name || !frame) return -1;

    /* Enabled check first: a disabled stream costs one indexed query here and
     * no conversion work at all. */
    sight_health_config_t cfg;
    if (!sight_health_stream_settings(stream_name, &cfg)) {
        return 1; /* disabled */
    }

    uint8_t gray[SIGHT_HEALTH_PIXELS];
    if (frame_to_gray160(frame, gray) != 0) {
        log_warn("[%s] sight health: frame conversion failed, skipping sample",
                 stream_name);
        return -1;
    }

    pthread_mutex_lock(&slots_mutex);
    sight_health_slot_t *slot = slot_for_stream(stream_name);
    if (!slot) {
        pthread_mutex_unlock(&slots_mutex);
        log_warn("[%s] sight health: slot table full (%d streams), dropping sample",
                 stream_name, SIGHT_HEALTH_MAX_STREAMS);
        return -1;
    }
    sight_health_state_set_config(&slot->state, &cfg);
    sight_health_sample_t sample = sight_health_state_sample(&slot->state, gray, now);
    /* Copy out before unlocking so the producers run outside the lock. */
    sight_health_reason_t emit_reason = slot->state.obstruct_reason;
    int bad_streak = slot->state.bad_streak;
    pthread_mutex_unlock(&slots_mutex);

    char error[256] = {0};
    if (sample.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) {
        log_warn("[%s] camera obstructed (reason=%s, streak=%d)",
                 stream_name, sight_health_reason_string(emit_reason), bad_streak);
        if (event_producer_publish_camera_obstructed_for_stream(
                stream_name, sight_health_reason_string(emit_reason),
                bad_streak, now, error, sizeof(error)) != 0) {
            log_warn("[%s] failed to enqueue obstructed event: %s", stream_name,
                     error[0] ? error : "unknown error");
        }
    } else if (sample.decision == SIGHT_HEALTH_DECISION_RESTORED) {
        log_info("[%s] camera view restored (previous obstruction cleared)",
                 stream_name);
        if (event_producer_publish_camera_view_restored_for_stream(
                stream_name, sight_health_reason_string(emit_reason),
                now, error, sizeof(error)) != 0) {
            log_warn("[%s] failed to enqueue view_restored event: %s", stream_name,
                     error[0] ? error : "unknown error");
        }
    }
    return 0;
}
