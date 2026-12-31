/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * PTZ-suppression fixtures for sight health (PTZ-move false-positive fix).
 *
 * A PTZ camera panning across a sharp scene is indistinguishable from a
 * scene change for a MAD/changed-fraction detector, so pans must not be
 * reported as MOVED obstructions. sight_health_note_ptz_activity() sets a
 * per-stream quiet window; while it is open the state machine keeps the
 * metrics running but emits nothing, and at window expiry the reference is
 * re-based to the current frame when it differs beyond the moved threshold.
 *
 * These tests drive sight_health_state_sample() directly and arm the window
 * via the state field (unit scope) plus the public hook
 * sight_health_note_ptz_activity() (smoke check of the real entry point).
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

static uint8_t canvas_block[CANVAS_W * H];
static bool canvas_ready = false;

static uint32_t cell_hash(int bx, int by) {
    return (uint32_t)bx * 73856093u ^ (uint32_t)by * 19349663u;
}

static void build_canvas(void) {
    if (canvas_ready) return;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < CANVAS_W; x++) {
            int bx = x / 8, by = y / 8;
            uint32_t h = cell_hash(bx, by);
            canvas_block[y * CANVAS_W + x] = (uint8_t)(60 + (int)(h % 160u));
        }
    }
    canvas_ready = true;
}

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

static void learn_reference(sight_health_state_t *st, int dx_off, time_t *t) {
    uint8_t crop[PIXELS], frame[PIXELS];
    crop_canvas(canvas_block, dx_off, crop);
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        memcpy(frame, crop, PIXELS);
        dither(frame, 1000u + (uint32_t)i, 3);
        sight_health_state_sample(st, frame, (*t)++);
    }
}

/* Pan the sharp block scene across the reference view. */
void setUp(void) { build_canvas(); }
void tearDown(void) {}

/* Sanity: without any PTZ window, a sharp-scene pan is flagged MOVED.
 * Guards against a vacuous suppression test. */
static void test_sharp_pan_without_suppression_is_flagged(void) {
    sight_health_state_t *st = new_state();
    time_t t = 1000;
    learn_reference(st, 0, &t);

    uint8_t frame[PIXELS];
    int obstructed = 0;
    for (int i = 0; i < 6; i++) {
        crop_canvas(canvas_block, 16, frame);
        dither(frame, 5000u + (uint32_t)i, 3);
        sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) {
            obstructed++;
            TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_MOVED, s.reason);
        }
    }
    TEST_ASSERT_EQUAL_INT(1, obstructed);
    free_state(st);
}

/* A pan of >=60 px across several frames inside the quiet window must
 * produce zero obstructed/view_restored events. */
static void test_ptz_window_suppresses_sharp_pan(void) {
    sight_health_state_t *st = new_state();
    time_t t = 2000;
    learn_reference(st, 0, &t);

    st->ptz_suppress_until = t + 15; /* window covers the whole pan */
    int obstructed = 0, restored = 0;
    uint8_t frame[PIXELS];
    for (int i = 0; i < 10; i++) {           /* dx = 0,6,...,54: >= 54 px pan */
        crop_canvas(canvas_block, i * 6, frame);
        dither(frame, 6000u + (uint32_t)i, 3);
        sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_NONE, s.reason);
        TEST_ASSERT_EQUAL_INT(0, s.consecutive_bad);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
        if (s.decision == SIGHT_HEALTH_DECISION_RESTORED) restored++;
    }
    /* Finish the pan beyond 60 px inside the window. */
    crop_canvas(canvas_block, 60, frame);
    dither(frame, 6100u, 3);
    sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);

    TEST_ASSERT_EQUAL_INT(0, obstructed);
    TEST_ASSERT_EQUAL_INT(0, restored);
    free_state(st);
}

/* A covered (flat) frame during the window is also suppressed: the window
 * silences the detector wholesale, not just MOVED. */
static void test_ptz_window_suppresses_covered_too(void) {
    sight_health_state_t *st = new_state();
    time_t t = 3000;
    learn_reference(st, 0, &t);

    st->ptz_suppress_until = t + 15;
    uint8_t flat[PIXELS];
    memset(flat, 100, PIXELS);
    int obstructed = 0;
    for (int i = 0; i < 6; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, flat, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) obstructed++;
    }
    TEST_ASSERT_EQUAL_INT(0, obstructed);
    free_state(st);
}

/* After the window expires, a frame that differs from the old reference
 * beyond the moved threshold re-bases the reference: no MOVED event for the
 * re-framed view, and detection resumes against the new reference. */
static void test_ptz_window_expiry_rebaselines_reference(void) {
    sight_health_state_t *st = new_state();
    time_t t = 4000;
    learn_reference(st, 0, &t);

    st->ptz_suppress_until = t + 10;
    /* Pan to a 64 px offset inside the window (10 frames). */
    uint8_t frame[PIXELS];
    for (int i = 0; i < 10; i++) {
        crop_canvas(canvas_block, i * 7, frame); /* 0..63 */
        dither(frame, 7000u + (uint32_t)i, 3);
        sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }

    /* Window expired: the very next sample must re-baseline, not emit. */
    t = st->ptz_suppress_until + 1;
    crop_canvas(canvas_block, 63, frame);
    dither(frame, 7100u, 3);
    sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    TEST_ASSERT_EQUAL_INT(0, st->bad_streak);
    TEST_ASSERT_EQUAL_INT(0, (int)st->ptz_suppress_until);

    /* The re-based view is now the reference: sitting still must be quiet. */
    for (int i = 0; i < 6; i++) {
        crop_canvas(canvas_block, 63, frame);
        dither(frame, 7200u + (uint32_t)i, 3);
        s = sight_health_state_sample(st, frame, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }

    /* A further real scene change beyond the new reference is still caught:
     * shift +16 px, three consecutive samples -> exactly one MOVED. */
    int obstructed = 0;
    for (int i = 0; i < 4; i++) {
        crop_canvas(canvas_block, 63 + 16, frame);
        dither(frame, 7300u + (uint32_t)i, 3);
        s = sight_health_state_sample(st, frame, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) {
            obstructed++;
            TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_MOVED, s.reason);
        }
    }
    TEST_ASSERT_EQUAL_INT(1, obstructed);
    free_state(st);
}

/* After expiry with no significant view change, no re-baseline happens and
 * no events are emitted for the unchanged view. */
static void test_ptz_window_expiry_without_rebaseline(void) {
    sight_health_state_t *st = new_state();
    time_t t = 5000;
    learn_reference(st, 0, &t);

    st->ptz_suppress_until = t + 5;
    /* One in-window sample, then let the window lapse. */
    uint8_t frame[PIXELS];
    crop_canvas(canvas_block, 0, frame);
    dither(frame, 8000u, 3);
    sight_health_state_sample(st, frame, t++);

    t = st->ptz_suppress_until + 1;
    crop_canvas(canvas_block, 0, frame);
    dither(frame, 8001u, 3);
    sight_health_sample_t s = sight_health_state_sample(st, frame, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    TEST_ASSERT_EQUAL_INT(0, st->bad_streak);
    /* Reference unchanged: still the original scene, still no events. */
    for (int i = 0; i < 4; i++) {
        crop_canvas(canvas_block, 0, frame);
        dither(frame, 8100u + (uint32_t)i, 3);
        s = sight_health_state_sample(st, frame, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }
    free_state(st);
}

/* The public hook: callable without a DB/config backend (falls back to
 * defaults) and with NULL, and arms the suppression window on the slot. */
static void test_note_ptz_activity_hook(void) {
    sight_health_note_ptz_activity(NULL); /* must not crash */
    sight_health_note_ptz_activity("ptz-hook-unit-test-stream");
    /* Second call refreshes/extends without error. */
    sight_health_note_ptz_activity("ptz-hook-unit-test-stream");
}

/* Config clamping: ptz_suppress_sec is clamped to [5, 120]. */
static void test_ptz_suppress_sec_clamped(void) {
    sight_health_state_t *st = new_state();
    sight_health_config_t cfg;
    sight_health_config_defaults(&cfg);
    TEST_ASSERT_EQUAL_INT(15, (int)cfg.ptz_suppress_sec);

    cfg.ptz_suppress_sec = 1000.0;
    sight_health_state_set_config(st, &cfg);
    TEST_ASSERT_EQUAL_INT(120, (int)st->config.ptz_suppress_sec);

    cfg.ptz_suppress_sec = 1.0;
    sight_health_state_set_config(st, &cfg);
    TEST_ASSERT_EQUAL_INT(5, (int)st->config.ptz_suppress_sec);

    cfg.ptz_suppress_sec = 30.0;
    sight_health_state_set_config(st, &cfg);
    TEST_ASSERT_EQUAL_INT(30, (int)st->config.ptz_suppress_sec);
    free_state(st);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_sharp_pan_without_suppression_is_flagged);
    RUN_TEST(test_ptz_window_suppresses_sharp_pan);
    RUN_TEST(test_ptz_window_suppresses_covered_too);
    RUN_TEST(test_ptz_window_expiry_rebaselines_reference);
    RUN_TEST(test_ptz_window_expiry_without_rebaseline);
    RUN_TEST(test_note_ptz_activity_hook);
    RUN_TEST(test_ptz_suppress_sec_clamped);
    return UNITY_END();
}
