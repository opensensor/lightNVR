/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Unit tests for the sight-health core (src/video/sight_health.c).
 * Synthetic 160x90 grayscale buffers are generated in-process; no ffmpeg,
 * no database and no network access are required.
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "unity.h"

#include "video/sight_health.h"

#define PIXELS SIGHT_HEALTH_PIXELS

static uint32_t lcg_state;
static void lcg_seed(uint32_t seed) { lcg_state = seed ? seed : 1; }
static uint32_t lcg_next(void) {
    lcg_state = lcg_state * 1103515245u + 12345u;
    return (lcg_state >> 16) & 0x7fffu;
}

/* Vertical bars scene: strong edges, good laplacian baseline. */
static void fill_bars(uint8_t *buf, bool dither) {
    for (int y = 0; y < SIGHT_HEALTH_HEIGHT; y++) {
        for (int x = 0; x < SIGHT_HEALTH_WIDTH; x++) {
            int v = ((x / 8) % 2) ? 200 : 48;
            if (dither) {
                v += (int)(lcg_next() % 9) - 4; /* +-4 dither so frames differ */
                if (v < 0) v = 0;
                if (v > 255) v = 255;
            }
            buf[y * SIGHT_HEALTH_WIDTH + x] = (uint8_t)v;
        }
    }
}

static void fill_noise(uint8_t *buf, uint32_t seed) {
    lcg_seed(seed);
    for (int i = 0; i < PIXELS; i++) buf[i] = (uint8_t)(lcg_next() & 0xff);
}

static void fill_flat(uint8_t *buf, uint8_t value) {
    memset(buf, value, PIXELS);
}

/* Shift a frame right by `shift` pixels, wrapping around the right edge. */
static void shift_right(const uint8_t *src, uint8_t *dst, int shift) {
    for (int y = 0; y < SIGHT_HEALTH_HEIGHT; y++) {
        for (int x = 0; x < SIGHT_HEALTH_WIDTH; x++) {
            int sx = (x - shift + SIGHT_HEALTH_WIDTH) % SIGHT_HEALTH_WIDTH;
            dst[y * SIGHT_HEALTH_WIDTH + x] = src[y * SIGHT_HEALTH_WIDTH + sx];
        }
    }
}

/* 5x5 box blur */
static void blur5(const uint8_t *src, uint8_t *dst) {
    for (int y = 0; y < SIGHT_HEALTH_HEIGHT; y++) {
        for (int x = 0; x < SIGHT_HEALTH_WIDTH; x++) {
            int acc = 0, n = 0;
            for (int dy = -2; dy <= 2; dy++) {
                int yy = y + dy;
                if (yy < 0 || yy >= SIGHT_HEALTH_HEIGHT) continue;
                for (int dx = -2; dx <= 2; dx++) {
                    int xx = x + dx;
                    if (xx < 0 || xx >= SIGHT_HEALTH_WIDTH) continue;
                    acc += src[yy * SIGHT_HEALTH_WIDTH + xx];
                    n++;
                }
            }
            dst[y * SIGHT_HEALTH_WIDTH + x] = (uint8_t)(acc / n);
        }
    }
}

/* Feed n copies of `frame`; returns the last sample. */
static sight_health_sample_t feed_n(sight_health_state_t *st, const uint8_t *frame,
                                    int n, time_t *t) {
    sight_health_sample_t s = {0};
    for (int i = 0; i < n; i++) {
        s = sight_health_state_sample(st, frame, *t);
        (*t)++;
    }
    return s;
}

/* Drive the state machine through learning with dithered bars. */
static void learn_bars(sight_health_state_t *st, time_t *t) {
    uint8_t frame[PIXELS];
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        fill_bars(frame, true);
        sight_health_sample_t s = sight_health_state_sample(st, frame, *t);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
        TEST_ASSERT_EQUAL_INT(i + 1 < SIGHT_HEALTH_LEARN_FRAMES ?
            SIGHT_HEALTH_PHASE_LEARNING : SIGHT_HEALTH_PHASE_REFERENCED,
            s.phase);
        (*t)++;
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

void setUp(void) {}
void tearDown(void) {}

static void test_learning_phase_emits_nothing_and_completes(void) {
    sight_health_state_t *st = new_state();
    time_t t = 1000;
    uint8_t flat[PIXELS];
    fill_flat(flat, 7); /* would be "covered" if learning leaked decisions */
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, flat, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_NONE, s.reason);
    }
    /* One more sample after learning completes: phase is now REFERENCED. */
    sight_health_sample_t s = sight_health_state_sample(st, flat, t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_PHASE_REFERENCED, s.phase);
    free_state(st);
}

static void test_covered_flat_frame_emits_after_confirmation(void) {
    sight_health_state_t *st = new_state();
    time_t t = 2000;
    learn_bars(st, &t);

    uint8_t flat[PIXELS];
    fill_flat(flat, 20);
    sight_health_sample_t s1 = sight_health_state_sample(st, flat, t++);
    sight_health_sample_t s2 = sight_health_state_sample(st, flat, t++);
    sight_health_sample_t s3 = sight_health_state_sample(st, flat, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s1.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s2.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, s3.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_COVERED, s3.reason);
    TEST_ASSERT_EQUAL_INT(3, s3.consecutive_bad);
    free_state(st);
}

static void test_defocused_blurred_frame_detected(void) {
    sight_health_state_t *st = new_state();
    time_t t = 3000;
    uint8_t sharp[PIXELS];
    fill_bars(sharp, false);
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, sharp, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }
    uint8_t blurred[PIXELS];
    blur5(sharp, blurred);
    sight_health_sample_t s = feed_n(st, blurred, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, s.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_DEFOCUSED, s.reason);
    free_state(st);
}

static void test_moved_shifted_scene_detected(void) {
    sight_health_state_t *st = new_state();
    time_t t = 4000;
    uint8_t noise[PIXELS], shifted[PIXELS];
    fill_noise(noise, 42);
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, noise, t++);
        TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    }
    shift_right(noise, shifted, 21);
    sight_health_sample_t s = feed_n(st, shifted, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, s.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_MOVED, s.reason);
    free_state(st);
}

static void test_frozen_identical_frames_detected(void) {
    sight_health_state_t *st = new_state();
    time_t t = 5000;
    learn_bars(st, &t); /* learning frames differ (dithered) -> no run */

    uint8_t static_frame[PIXELS];
    fill_bars(static_frame, false);
    /* Frozen requires SIGHT_HEALTH_FROZEN_RUN consecutive identical frames;
     * the ensuing 3 consecutive bad samples confirm the obstruction.
     * Track decisions sample-by-sample: obstruction fires exactly once,
     * so inspect the run for the OBSTRUCTED sample rather than the last. */
    bool saw_obstructed = false;
    for (int i = 0; i < SIGHT_HEALTH_FROZEN_RUN + SIGHT_HEALTH_CONFIRM_COUNT + 2; i++) {
        sight_health_sample_t s = sight_health_state_sample(st, static_frame, t++);
        if (s.decision == SIGHT_HEALTH_DECISION_OBSTRUCTED) {
            TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_FROZEN, s.reason);
            saw_obstructed = true;
            break;
        }
    }
    TEST_ASSERT_TRUE(saw_obstructed);
    free_state(st);
}

static void test_recovery_emits_view_restored(void) {
    sight_health_state_t *st = new_state();
    time_t t = 6000;
    learn_bars(st, &t);

    uint8_t flat[PIXELS];
    fill_flat(flat, 20);
    sight_health_sample_t s3 = feed_n(st, flat, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, s3.decision);

    uint8_t good[PIXELS];
    fill_bars(good, false);
    sight_health_sample_t s = sight_health_state_sample(st, good, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_RESTORED, s.decision);

    /* A healthy feed must not emit restored again. */
    s = sight_health_state_sample(st, good, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, s.decision);
    free_state(st);
}

static void test_obstructed_cooldown_suppresses_reemission(void) {
    sight_health_state_t *st = new_state();
    time_t t = 7000;
    learn_bars(st, &t);

    uint8_t flat[PIXELS];
    fill_flat(flat, 20);

    /* First obstruction emitted at t = 7030-ish. */
    sight_health_sample_t first = feed_n(st, flat, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, first.decision);
    time_t first_emit = t - 1;

    /* Recovery. */
    uint8_t good[PIXELS];
    fill_bars(good, false);
    sight_health_sample_t rec = sight_health_state_sample(st, good, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_RESTORED, rec.decision);

    /* Re-obstruct within the 10-minute cooldown: no event may be emitted. */
    sight_health_sample_t suppressed = feed_n(st, flat, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, suppressed.decision);
    /* A good sample after a suppressed episode must not emit "restored". */
    sight_health_sample_t rec2 = sight_health_state_sample(st, good, t++);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, rec2.decision);

    /* Jump past the cooldown and obstruct again: event must fire again. */
    t = first_emit + SIGHT_HEALTH_COOLDOWN_SECONDS + 1;
    sight_health_sample_t again = feed_n(st, flat, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, again.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_COVERED, again.reason);
    free_state(st);
}

static void test_config_override_forces_covered(void) {
    sight_health_state_t *st = new_state();
    time_t t = 8000;
    sight_health_config_t cfg;
    sight_health_config_defaults(&cfg);
    cfg.variance_min = 1e9; /* everything looks "flat" */
    sight_health_state_set_config(st, &cfg);

    uint8_t noise[PIXELS];
    fill_noise(noise, 99);
    for (int i = 0; i < SIGHT_HEALTH_LEARN_FRAMES; i++) {
        sight_health_state_sample(st, noise, t++);
    }
    sight_health_sample_t s = feed_n(st, noise, 3, &t);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, s.decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_REASON_COVERED, s.reason);
    free_state(st);
}

static void test_custom_sampling_confirmation_and_cooldown(void) {
    sight_health_state_t *st = new_state();
    time_t t = 100;
    learn_bars(st, &t);
    st->config.sample_interval_sec = 5;
    st->config.confirm_count = 1;
    st->config.cooldown_sec = 0;
    uint8_t frame[PIXELS];
    fill_flat(frame, 0);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_NONE, sight_health_state_sample(st, frame, t).decision);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, sight_health_state_sample(st, frame, t+4).decision);
    fill_bars(frame, true);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_RESTORED, sight_health_state_sample(st, frame, t+9).decision);
    fill_flat(frame, 0);
    TEST_ASSERT_EQUAL_INT(SIGHT_HEALTH_DECISION_OBSTRUCTED, sight_health_state_sample(st, frame, t+14).decision);
    free_state(st);
}

static void test_reason_strings(void) {
    TEST_ASSERT_EQUAL_STRING("covered", sight_health_reason_string(SIGHT_HEALTH_REASON_COVERED));
    TEST_ASSERT_EQUAL_STRING("defocused", sight_health_reason_string(SIGHT_HEALTH_REASON_DEFOCUSED));
    TEST_ASSERT_EQUAL_STRING("moved", sight_health_reason_string(SIGHT_HEALTH_REASON_MOVED));
    TEST_ASSERT_EQUAL_STRING("frozen", sight_health_reason_string(SIGHT_HEALTH_REASON_FROZEN));
    TEST_ASSERT_EQUAL_STRING("none", sight_health_reason_string(SIGHT_HEALTH_REASON_NONE));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_learning_phase_emits_nothing_and_completes);
    RUN_TEST(test_covered_flat_frame_emits_after_confirmation);
    RUN_TEST(test_defocused_blurred_frame_detected);
    RUN_TEST(test_moved_shifted_scene_detected);
    RUN_TEST(test_frozen_identical_frames_detected);
    RUN_TEST(test_recovery_emits_view_restored);
    RUN_TEST(test_obstructed_cooldown_suppresses_reemission);
    RUN_TEST(test_config_override_forces_covered);
    RUN_TEST(test_custom_sampling_confirmation_and_cooldown);
    RUN_TEST(test_reason_strings);
    return UNITY_END();
}
