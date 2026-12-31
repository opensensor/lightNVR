/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Acceptance fixtures for camera sight health (T-G4E, G4 PRD acceptance).
 *
 * These tests drive sight_health_state_sample() with synthesized 160x90
 * grayscale frames the same way the detection pipeline feeds real frames.
 * One SIGHT_HEALTH_DECISION_OBSTRUCTED decision corresponds to exactly one
 * io.lightnvr.camera.obstructed.v1 event in production
 * (sight_health_sample_frame in src/video/sight_health.c publishes exactly
 * one event per OBSTRUCTED decision and one per RESTORED decision), so
 * counting decisions here is equivalent to counting events.
 *
 * All fixtures are synthesized in-process; tests/fixtures/sight/generate.py
 * is a standalone Python twin of the C synthesis used for human inspection /
 * fixture dumping and is not required to run the tests.
 *
 * Scene model (shared with the Python generator):
 *   - "block scene": 240x90 canvas of pseudo-random 8px cells
 *     (deterministic hash), cropped to 160px width. Used for reference,
 *     moved, day/night, rain and frozen fixtures.
 *   - "PTZ scene": the block scene after a large-radius box blur, panned by
 *     cropping a 160px window at increasing offsets (a smooth, large pan).
 *
 * Measured fixture metrics (Python model of the same synthesis, x86_64,
 * default config; see plan-logs/G4F.md). Illumination invariance is done by
 * gain/offset (moment) matching the sampled frame to the reference before
 * computing MAD/changed-fraction, so day/night gamma switches do not
 * register as scene changes:
 *   block scene      var 1946, lap 1671
 *   defocused/blur2  var 1399, lap ~19  (floor = max(25, ref*0.35) = 585)
 *   moved (shift 16) MAD ~51, changed ~0.52 -> MOVED
 *   day/night g=1.5  MAD ~3.1, changed 0.000 -> no event
 *   day/night g=1.7  MAD ~4.2, changed 0.000 -> no event
 *   day/night g=2.0  MAD ~5.9, changed 0.000 -> no event
 *   rain 2%          MAD ~2.5, changed ~0.02 -> no event
 *   PTZ pan <= 56px  MAD ~31-37 (> moved_mad_min but changed ~0.30-0.41 < 0.5),
 *                    lap ~28 (> 25 floor) -> no event
 * Flat frames are classified as covered before any gain/offset work
 * (variance < variance_min).
 *
 * PTZ suppression: sight_health_note_ptz_activity() sets a per-stream quiet
 * window (default 15 s, clamped 5..120) during which no obstructed/
 * view_restored events are emitted; at window expiry the reference is
 * re-based to the current frame if it differs beyond the moved threshold.
 * See test_sight_health_ptz.c.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "unity.h"

#include "video/sight_health.h"

#define W SIGHT_HEALTH_WIDTH
#define H SIGHT_HEALTH_HEIGHT
#define PIXELS SIGHT_HEALTH_PIXELS
#define CANVAS_W 240

/* ---------- deterministic synthesis (mirrors tests/fixtures/sight/generate.py) ---------- */

static uint8_t canvas_block[CANVAS_W * H];   /* sharp block scene */
static uint8_t canvas_soft[CANVAS_W * H];    /* blurred (PTZ) scene */
static bool canvas_ready = false;

static uint32_t cell_hash(int bx, int by) {
    return (uint32_t)bx * 73856093u ^ (uint32_t)by * 19349663u;
}

static void build_canvases(void) {
    if (canvas_ready) return;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < CANVAS_W; x++) {
            int bx = x / 8, by = y / 8; /* 8px cells: high-frequency blocks */
            uint32_t h = cell_hash(bx, by);
            canvas_block[y * CANVAS_W + x] = (uint8_t)(60 + (int)(h % 160u));
        }
    }
    /* 7x7 box blur for the smooth PTZ scene (lap variance ~28, above the
     * absolute defocus floor of 25 but with very low per-pixel delta under
     * translation). */
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < CANVAS_W; x++) {
            int acc = 0, n = 0;
            for (int dy = -3; dy <= 3; dy++) {
                int yy = y + dy;
                if (yy < 0 || yy >= H) continue;
                for (int dx = -3; dx <= 3; dx++) {
                    int xx = x + dx;
                    if (xx < 0 || xx >= CANVAS_W) continue;
                    acc += canvas_block[yy * CANVAS_W + xx];
                    n++;
                }
            }
            canvas_soft[y * CANVAS_W + x] = (uint8_t)(acc / n);
        }
    }
    canvas_ready = true;
}

/* Crop a 160px window starting at offset dx from a 240-wide canvas. */
static void crop_canvas(const uint8_t *canvas, int dx, uint8_t out[PIXELS]) {
    for (int y = 0; y < H; y++)
        memcpy(out + y * W, canvas + y * CANVAS_W + dx, W);
}

static void dither(uint8_t *buf, uint32_t seed, int amp) {
    uint32_t s = seed ? seed : 1;
    for (int i = 0; i < PIXELS; i++) {
        s = s * 1103515245u + 12345u;
        int d = (int)((s >> 16) & 0x7fffu) % (2 * amp + 1) - amp;
        int v = (int)buf[i] + d;
        buf[i] = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
    }
}

static void gamma_frame(const uint8_t *src, double gamma, uint8_t *dst,
                        uint32_t dither_seed, int dither_amp) {
    for (int i = 0; i < PIXELS; i++) {
        double v = 255.0 * pow((double)src[i] / 255.0, gamma);
        int iv = (int)(v + 0.5);
        if (iv < 0) iv = 0;
        if (iv > 255) iv = 255;
        dst[i] = (uint8_t)iv;
    }
    if (dither_seed) dither(dst, dither_seed, dither_amp);
}

static void rain_frame(const uint8_t *src, uint8_t *dst, uint32_t seed,
                       double density, uint8_t sparkle) {
    memcpy(dst, src, PIXELS);
    uint32_t s = seed ? seed : 1;
    for (int i = 0; i < PIXELS; i++) {
        s = s * 1103515245u + 12345u;
        uint32_t r = (s >> 16) & 0x7fffu;
        if ((double)r / 32768.0 < density) dst[i] = sparkle;
    }
    dither(dst, seed ^ 0x5bd1e995u, 1); /* slight per-frame noise so frames differ */
}

static void blur5x5(const uint8_t *src, uint8_t *dst) {
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int acc = 0, n = 0;
            for (int dy = -2; dy <= 2; dy++) {
                int yy = y + dy;
                if (yy < 0 || yy >= H) continue;
                for (int dx = -2; dx <= 2; dx++) {
                    int xx = x + dx;
                    if (xx < 0 || xx >= W) continue;
                    acc += src[yy * W + xx];
                    n++;
                }
            }
            dst[y * W + x] = (uint8_t)(acc / n);
        }
    }
}

/* ---------- helpers ---------- */

static sight_health_state_t *new_state(void) {
    sight_health_state_t *st = malloc(sizeof(*st));
    TEST_ASSERT_NOT_NULL(st);
    sight_health_state_init(st);
    return st;
}

static void free_state(sight_health_state_t *st) {
    if (!st) return;
    free(st->learning);
    free(st);
}

/* Learn the reference from dithered copies of the crop at dx_off (0 = the
 * reference scene). */
static void learn_reference(sight_health_state_t *st, const uint8_t *canvas,
                            int dx_off, time_t *t) {
    uint8_t crop[PIXELS], frame[PIXELS];
    crop_canvas(canvas, dx_off, crop);
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        memcpy(frame, crop, PIXELS);
        dither(frame, 1000u + (uint32_t)i, 3);
        sight_health_sample_t s = sight_health_state_sample(st, frame, (*t)++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_PHASE_REFERENCED, st->phase);
}

typedef struct {
    int obstructed;       /* count of DECISION_OBSTRUCTED */
    int restored;         /* count of DECISION_RESTORED */
    sight_health_reason_t first_obstruct_reason;
    int obstruct_reason_seen[5]; /* indexed by reason */
} decision_counts;

static void count_decision(decision_counts *c, const sight_health_sample_t *s) {
    if (s->decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) {
        if (c->obstructed == 0) c->first_obstruct_reason = s->reason;
        c->obstructed++;
        if (s->reason >= 0 && s->reason < 5) c->obstruct_reason_seen[s->reason]++;
    } else if (s->decision == SIGHT_HEALTH_DECISION_RESTORED) {
        c->restored++;
    }
}

void setUp(void) { build_canvases(); }
void tearDown(void) {}

static decision_counts feed_frames(sight_health_state_t *st, const uint8_t *frame,
                                   int n, time_t *t) {
    decision_counts c;
    memset(&c, 0, sizeof(c));
    for (int i = 0; i < n; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, frame, (*t)++);
        count_decision(&c, &s);
    }
    return c;
}

static void good_frames(sight_health_state_t *st, const uint8_t *canvas, int dx_off,
                        int n, time_t *t, uint32_t dither_seed) {
    uint8_t crop[PIXELS], frame[PIXELS];
    crop_canvas(canvas, dx_off, crop);
    for (int i = 0; i < n; i++) {
        memcpy(frame, crop, PIXELS);
        dither(frame, dither_seed + (uint32_t)i, 3);
        sight_health_state_sample(st, frame, (*t)++);
    }
}

/* Feed one good reference frame and require exactly one RESTORED decision. */
static void expect_restored(sight_health_state_t *st, const uint8_t *canvas,
                            time_t *t, uint32_t seed) {
    uint8_t good[PIXELS];
    crop_canvas(canvas, 0, good);
    dither(good, seed, 3);
    sight_health_sample_t s = sight_health_state_sample(st, good, (*t)++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_RESTORED, s.decision);
}

/* ---------- the acceptance fixtures ---------- */

static void test_covered_flat_frame_obstructs_once_and_restores(void) {
    sight_health_state_t *st = new_state();
    time_t t = 1000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t flat[PIXELS];
    memset(flat, 100, PIXELS);
    decision_counts bad = feed_frames(st, flat, 6, &t);
    TEST_ASSERT_EQUAL_INT(1, bad.obstructed);            /* exactly one event */
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_COVERED, bad.first_obstruct_reason);

    /* Recovery: one frame of good footage restores exactly once. */
    expect_restored(st, canvas_block, &t, 777);
    free_state(st);
}

static void test_defocused_blurred_view_obstructs_once_and_restores(void) {
    sight_health_state_t *st = new_state();
    time_t t = 2000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t crop[PIXELS], blur1[PIXELS], blur2[PIXELS];
    crop_canvas(canvas_block, 0, crop);
    blur5x5(crop, blur1);
    blur5x5(blur1, blur2);

    decision_counts bad = feed_frames(st, blur2, 4, &t);
    TEST_ASSERT_EQUAL_INT(1, bad.obstructed);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_DEFOCUSED, bad.first_obstruct_reason);

    expect_restored(st, canvas_block, &t, 778);
    free_state(st);
}

static void test_moved_translated_block_scene_obstructs_once_and_restores(void) {
    sight_health_state_t *st = new_state();
    time_t t = 3000;
    learn_reference(st, canvas_block, 0, &t);

    /* Reference view re-acquired 16 px to the right: MAD ~51, changed ~0.50+. */
    uint8_t shifted[PIXELS];
    crop_canvas(canvas_block, 16, shifted);
    decision_counts bad = feed_frames(st, shifted, 4, &t);
    TEST_ASSERT_EQUAL_INT(1, bad.obstructed);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_MOVED, bad.first_obstruct_reason);

    expect_restored(st, canvas_block, &t, 779);
    free_state(st);
}

static void test_frozen_static_view_emits_exactly_one_obstructed(void) {
    sight_health_state_t *st = new_state();
    time_t t = 4000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t frame[PIXELS];
    crop_canvas(canvas_block, 0, frame); /* no dither: byte-identical frames */
    decision_counts c = feed_frames(st, frame, 12, &t);
    TEST_ASSERT_EQUAL_INT(1, c.obstructed);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_FROZEN, c.first_obstruct_reason);
    TEST_ASSERT_EQUAL_INT(0, c.restored);

    /* Recovery emits view_restored exactly once. */
    uint8_t good[PIXELS];
    crop_canvas(canvas_block, 0, good);
    dither(good, 780, 3);
    sight_health_sample_t s = sight_health_state_sample(st, good, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_RESTORED, s.decision);
    good_frames(st, canvas_block, 0, 2, &t, 781);
    free_state(st);
}

static void test_day_night_switch_moderate_gamma_no_events(void) {
    /* Gamma 1.5 darkening of the reference view: MAD ~33 but
     * changed-fraction 0.000 (< 0.5), and lap variance unchanged.
     * Spec: day/night switch must not alert. */
    sight_health_state_t *st = new_state();
    time_t t = 5000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t crop[PIXELS], shifted[PIXELS];
    crop_canvas(canvas_block, 0, crop);
    int obstructed = 0, restored = 0;
    for (int i = 0; i < 40; i++) {
        gamma_frame(crop, 1.5, shifted, 2000u + (uint32_t)i, 1);
        sight_health_sample_t s = sight_health_state_sample(st, shifted, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
        if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
    }
    TEST_ASSERT_EQUAL_INT(0, obstructed);
    TEST_ASSERT_EQUAL_INT(0, restored);
    free_state(st);
}

/* Strong day/night gamma switches (1.7 / 2.0) darken the whole frame in a
 * monotonic, exposure-like way. With percentile-normalized comparison these
 * must produce zero events (spec: day/night switch => no obstruction). */
static void test_strong_day_night_gamma_no_events(void) {
    const double gammas[3] = { 1.5, 1.7, 2.0 };
    for (int g = 0; g < 3; g++) {
        sight_health_state_t *st = new_state();
        time_t t = 6000 + (time_t)g * 100;
        learn_reference(st, canvas_block, 0, &t);

        uint8_t crop[PIXELS], shifted[PIXELS];
        crop_canvas(canvas_block, 0, crop);
        int obstructed = 0, restored = 0;
        for (int i = 0; i < 10; i++) {
            gamma_frame(crop, gammas[g], shifted, 3000u + (uint32_t)i, 1);
            sight_health_sample_t s = sight_health_state_sample(st, shifted, t++);
            if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
            if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
        }
        TEST_ASSERT_EQUAL_INT(0, obstructed);
        TEST_ASSERT_EQUAL_INT(0, restored);
        free_state(st);
    }
}

static void test_rain_noise_no_events(void) {
    /* Sparse bright speckles (2%) over the reference view, fresh randomness
     * per frame: MAD ~2, changed fraction ~0.02, lap variance rises, no
     * identical consecutive frames. Spec: rain must not alert. */
    sight_health_state_t *st = new_state();
    time_t t = 7000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t crop[PIXELS], rainy[PIXELS];
    crop_canvas(canvas_block, 0, crop);
    int obstructed = 0, restored = 0;
    for (int i = 0; i < 40; i++) {
        rain_frame(crop, rainy, 4000u + (uint32_t)i, 0.02, 235);
        sight_health_sample_t s = sight_health_state_sample(st, rainy, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
        if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
    }
    TEST_ASSERT_EQUAL_INT(0, obstructed);
    TEST_ASSERT_EQUAL_INT(0, restored);
    free_state(st);
}

static void test_ptz_pan_no_events(void) {
    /* Large, smooth pan: the smooth (heavily blurred) canvas panned by
     * cropping at 2 px/frame up to 56 px. Per-pixel deltas stay far below
     * the 40-level moved delta (changed fraction 0.000), laplacian variance
     * stays above the absolute defocus floor (~28 > 25), and frames are
     * never byte-identical. Spec: PTZ move must not alert.
     *
     * Note: panning the *sharp* block scene past ~16 px crosses the moved
     * thresholds when evaluated cold; the PTZ suppression window set via
     * sight_health_note_ptz_activity() covers real pan commands (see
     * test_sight_health_ptz.c). */
    sight_health_state_t *st = new_state();
    time_t t = 8000;
    learn_reference(st, canvas_soft, 0, &t);

    int obstructed = 0, restored = 0;
    uint8_t frame[PIXELS];
    for (int dx = 0; dx <= 56; dx += 2) {
        crop_canvas(canvas_soft, dx, frame);
        sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
        if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
    }
    /* Hold the final position for a while: identical frames must not trip
     * the frozen detector before 5 consecutive identicals... it does require
     * 5 identical frames, so hold conservatively with dither. */
    for (int i = 0; i < 4; i++) {
        crop_canvas(canvas_soft, 56, frame);
        dither(frame, 5000u + (uint32_t)i, 1);
        sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
        if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
    }
    TEST_ASSERT_EQUAL_INT(0, obstructed);
    TEST_ASSERT_EQUAL_INT(0, restored);
    free_state(st);
}

static void test_obstructed_then_restored_exactly_once_full_cycle(void) {
    /* Full cycle for the block scene: covered -> restored -> moved -> restored */
    sight_health_state_t *st = new_state();
    time_t t = 9000;
    learn_reference(st, canvas_block, 0, &t);

    uint8_t flat[PIXELS];
    memset(flat, 100, PIXELS);
    decision_counts c1 = feed_frames(st, flat, 3, &t);
    TEST_ASSERT_EQUAL_INT(1, c1.obstructed);

    decision_counts c2 = (decision_counts){0};
    {
        uint8_t good[PIXELS];
        crop_canvas(canvas_block, 0, good);
        dither(good, 6000, 3);
        sight_health_sample_t s = sight_health_state_sample(st, good, t++);
        count_decision(&c2, &s);
    }
    TEST_ASSERT_EQUAL_INT(1, c2.restored);

    /* The 10-minute cooldown suppresses a second obstruction shortly after
     * the first, so jump the clock past it before re-obstructing. */
    t += SIGHT_HEALTH_COOLDOWN_SECONDS + 1;
    uint8_t shifted[PIXELS];
    crop_canvas(canvas_block, 16, shifted);
    decision_counts c3 = feed_frames(st, shifted, 3, &t);
    TEST_ASSERT_EQUAL_INT(1, c3.obstructed);

    decision_counts c4 = (decision_counts){0};
    {
        uint8_t good[PIXELS];
        crop_canvas(canvas_block, 0, good);
        dither(good, 6001, 3);
        sight_health_sample_t s = sight_health_state_sample(st, good, t++);
        count_decision(&c4, &s);
    }
    TEST_ASSERT_EQUAL_INT(1, c4.restored);
    free_state(st);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_covered_flat_frame_obstructs_once_and_restores);
    RUN_TEST(test_defocused_blurred_view_obstructs_once_and_restores);
    RUN_TEST(test_moved_translated_block_scene_obstructs_once_and_restores);
    RUN_TEST(test_frozen_static_view_emits_exactly_one_obstructed);
    RUN_TEST(test_day_night_switch_moderate_gamma_no_events);
    RUN_TEST(test_strong_day_night_gamma_no_events);
    RUN_TEST(test_rain_noise_no_events);
    RUN_TEST(test_ptz_pan_no_events);
    RUN_TEST(test_obstructed_then_restored_exactly_once_full_cycle);
    return UNITY_END();
}
