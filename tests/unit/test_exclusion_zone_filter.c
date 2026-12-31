/**
 * @file test_exclusion_zone_filter.c
 * @brief Unit tests for exclusion-zone suppression in the detection pipeline
 *
 * Covers:
 *   filter_detections_by_exclusion_zones        — core in-place filter
 *   filter_detections_by_exclusion_zones_stream — DB-backed wrapper (used by
 *                                                 unified_detection_thread,
 *                                                 onvif_detection)
 *   build_motion_exclusion_mask                 — motion grid exclusion overlay
 *
 * Exclusion zones suppress a detection when its anchor point (bounding-box
 * center) lies inside any exclusion polygon. A point exactly on a polygon
 * edge counts as INSIDE (suppressed). When a detection is inside both an
 * inclusion zone and an exclusion zone, exclusion wins. With zero exclusion
 * zones configured the filters are a no-op.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "core/config.h"
#include "utils/strings.h"
#include "database/db_core.h"
#include "database/db_zones.h"
#include "database/db_exclusion_zones.h"
#include "database/db_streams.h"
#include "video/zone_filter.h"
#include "video/detection_result.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_exclusion_zone_filter_test.db"
#define STREAM "cam_excl"

/* ---- helpers ---- */

static detection_result_t make_result_1det(const char *label, float x, float y,
                                           float w, float h, float conf) {
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = 1;
    safe_strcpy(r.detections[0].label, label, MAX_LABEL_LENGTH, 0);
    r.detections[0].x          = x;
    r.detections[0].y          = y;
    r.detections[0].width      = w;
    r.detections[0].height     = h;
    r.detections[0].confidence = conf;
    r.detections[0].track_id   = -1;
    return r;
}

/* Square exclusion zone covering [0,0.5] x [0,0.5] */
static zone_point_t square_pts[4] = {
    {0.0f, 0.0f}, {0.5f, 0.0f}, {0.5f, 0.5f}, {0.0f, 0.5f}
};

static zone_point_t far_square_pts[4] = {
    {0.6f, 0.6f}, {0.9f, 0.6f}, {0.9f, 0.9f}, {0.6f, 0.9f}
};

static exclusion_zone_t make_exclusion_zone(const char *name,
                                            const zone_point_t *pts,
                                            int count) {
    exclusion_zone_t z;
    memset(&z, 0, sizeof(z));
    safe_strcpy(z.id, "exc-test-1", sizeof(z.id), 0);
    safe_strcpy(z.stream_name, STREAM, sizeof(z.stream_name), 0);
    safe_strcpy(z.name, name, sizeof(z.name), 0);
    memcpy(z.polygon, pts, sizeof(zone_point_t) * (size_t)count);
    z.polygon_count = count;
    return z;
}

static void save_exclusion(const char *stream, const char *name,
                           const zone_point_t *pts, int count) {
    char id[MAX_EXCLUSION_ZONE_ID];
    bool created = false;
    int rc = save_exclusion_zone(stream, name, pts, count,
                                 NULL, id, sizeof(id), &created);
    (void)rc;
}

static void ensure_stream(const char *name) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, "rtsp://localhost/test", sizeof(s.url), 0);
    s.enabled  = true;
    s.width    = 1920;
    s.height   = 1080;
    s.fps      = 30;
    s.protocol = STREAM_PROTOCOL_TCP;
    add_stream_config(&s);
}

static void clear_all(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM exclusion_zones;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM detection_zones;", NULL, NULL, NULL);
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

/* ---- Unity boilerplate ---- */
void setUp(void)    { clear_all(); }
void tearDown(void) {}

/* ---- core filter: inside is suppressed ---- */

void test_detection_inside_exclusion_zone_suppressed(void) {
    exclusion_zone_t z = make_exclusion_zone("zone", square_pts, 4);
    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    int count = r.count;
    int rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, count);
}

/* ---- core filter: outside is kept ---- */

void test_detection_outside_exclusion_zone_kept(void) {
    exclusion_zone_t z = make_exclusion_zone("zone", square_pts, 4);
    detection_result_t r = make_result_1det("person", 0.75f, 0.75f, 0.1f, 0.1f, 0.9f);
    int count = r.count;
    int rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, count);
}

/* ---- anchor exactly on a polygon edge counts as inside ---- */

void test_anchor_on_edge_suppressed(void) {
    exclusion_zone_t z = make_exclusion_zone("zone", square_pts, 4);

    /* Anchor (0.5, 0.25): exactly on the right edge x=0.5 */
    detection_result_t r = make_result_1det("car", 0.25f, 0.125f, 0.5f, 0.25f, 0.9f);
    int count = r.count;
    TEST_ASSERT_EQUAL_FLOAT(0.5f, r.detections[0].x + r.detections[0].width / 2.0f);
    int rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, count);

    /* Anchor (0.25, 0.0): exactly on the top edge y=0.0 */
    r = make_result_1det("car", 0.125f, -0.125f, 0.25f, 0.25f, 0.9f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, r.detections[0].y + r.detections[0].height / 2.0f);
    count = r.count;
    rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, count);

    /* Anchor (0.0, 0.5): exactly on a corner of the polygon */
    r = make_result_1det("car", -0.25f, 0.375f, 0.5f, 0.25f, 0.9f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, r.detections[0].x + r.detections[0].width / 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, r.detections[0].y + r.detections[0].height / 2.0f);
    count = r.count;
    rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, count);
}

/* ---- multiple detections: mixed results compact in place ---- */

void test_mixed_detections_compacted(void) {
    exclusion_zone_t zones[2] = {
        make_exclusion_zone("a", square_pts, 4),
        make_exclusion_zone("b", far_square_pts, 4),
    };
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = 3;
    /* Inside zone a */
    r.detections[0] = (detection_t){0};
    safe_strcpy(r.detections[0].label, "person", MAX_LABEL_LENGTH, 0);
    r.detections[0].x = 0.1f; r.detections[0].y = 0.1f;
    r.detections[0].width = 0.1f; r.detections[0].height = 0.1f;
    r.detections[0].confidence = 0.9f;
    /* Outside both */
    safe_strcpy(r.detections[1].label, "dog", MAX_LABEL_LENGTH, 0);
    r.detections[1].x = 0.52f; r.detections[1].y = 0.52f;
    r.detections[1].width = 0.05f; r.detections[1].height = 0.05f;
    r.detections[1].confidence = 0.9f;
    /* Inside zone b */
    safe_strcpy(r.detections[2].label, "car", MAX_LABEL_LENGTH, 0);
    r.detections[2].x = 0.65f; r.detections[2].y = 0.65f;
    r.detections[2].width = 0.1f; r.detections[2].height = 0.1f;
    r.detections[2].confidence = 0.9f;

    int count = r.count;
    int rc = filter_detections_by_exclusion_zones(r.detections, &count, zones, 2);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, count);
    TEST_ASSERT_EQUAL_STRING("dog", r.detections[0].label);
}

/* ---- invalid parameters ---- */

void test_invalid_params_return_error(void) {
    exclusion_zone_t z = make_exclusion_zone("zone", square_pts, 4);
    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    int count = r.count;
    TEST_ASSERT_EQUAL_INT(-1, filter_detections_by_exclusion_zones(NULL, &count, &z, 1));
    TEST_ASSERT_EQUAL_INT(-1, filter_detections_by_exclusion_zones(r.detections, NULL, &z, 1));
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones(r.detections, &count, NULL, 0));
}

/* ---- zero exclusion zones -> zero behavior change ---- */

void test_stream_wrapper_no_exclusion_zones_keeps_all(void) {
    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, r.count);
}

/* ---- DB-backed stream wrapper: suppresses via configured exclusion zone ---- */

void test_stream_wrapper_suppresses_inside_zone(void) {
    save_exclusion(STREAM, "Doorway", square_pts, 4);

    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

void test_stream_wrapper_keeps_outside_zone(void) {
    save_exclusion(STREAM, "Doorway", square_pts, 4);

    detection_result_t r = make_result_1det("person", 0.7f, 0.7f, 0.1f, 0.1f, 0.9f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, r.count);
}

/* ---- full-frame (ONVIF-style) detection suppressed when center is excluded ---- */

void test_fullframe_detection_suppressed_when_center_excluded(void) {
    /* ONVIF creates a single detection covering the whole frame; its anchor
     * is frame center (0.5, 0.5). */
    zone_point_t center_pts[4] = {
        {0.25f, 0.25f}, {0.75f, 0.25f}, {0.75f, 0.75f}, {0.25f, 0.75f}
    };
    save_exclusion(STREAM, "Center", center_pts, 4);

    detection_result_t r = make_result_1det("motion", 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

void test_fullframe_detection_kept_when_center_not_excluded(void) {
    /* Corner exclusion far from frame center: anchor (0.5, 0.5) is outside it */
    save_exclusion(STREAM, "Far", far_square_pts, 4);

    detection_result_t r = make_result_1det("motion", 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, r.count);
}

/* ---- inclusion ∩ exclusion overlap: exclusion wins ---- */

void test_exclusion_wins_over_inclusion(void) {
    ensure_stream(STREAM);
    /* Inclusion zone: square [0,0.5]^2 (detection is inside it) */
    detection_zone_t includer;
    memset(&includer, 0, sizeof(includer));
    safe_strcpy(includer.id, "incl-1", sizeof(includer.id), 0);
    safe_strcpy(includer.stream_name, STREAM, sizeof(includer.stream_name), 0);
    safe_strcpy(includer.name, "incl", sizeof(includer.name), 0);
    includer.enabled = true;
    memcpy(includer.polygon, square_pts, sizeof(square_pts));
    includer.polygon_count = 4;
    TEST_ASSERT_EQUAL_INT(0, save_detection_zones(STREAM, &includer, 1));

    /* Exclusion zone: same square — exclusion must win */
    save_exclusion(STREAM, "excl", square_pts, 4);

    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_zones(STREAM, &r));
    TEST_ASSERT_EQUAL_INT(1, r.count); /* inclusion keeps it */

    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count); /* exclusion suppresses it */
}

/* ---- zero behavior change: exclusion configured but far away ---- */

void test_exclusion_zone_elsewhere_keeps_detection(void) {
    save_exclusion(STREAM, "Far", far_square_pts, 4);

    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    int rc = filter_detections_by_exclusion_zones_stream(STREAM, &r);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(1, r.count);
}

/* ---- motion grid exclusion mask ---- */

void test_motion_exclusion_mask_marks_cells_inside(void) {
    save_exclusion(STREAM, "Quarter", square_pts, 4);

    bool mask[16]; /* 4x4 grid */
    int n = build_motion_exclusion_mask(STREAM, 4, mask);
    TEST_ASSERT_EQUAL_INT(1, n);

    /* Cell centers: (gx+0.5)/4 — cells (0,0),(1,0),(0,1),(1,1) are at 0.125/0.375 */
    TEST_ASSERT_TRUE(mask[0]);  /* (0,0) */
    TEST_ASSERT_TRUE(mask[1]);  /* (1,0) */
    TEST_ASSERT_TRUE(mask[4]);  /* (0,1) */
    TEST_ASSERT_TRUE(mask[5]);  /* (1,1) */
    for (int i = 0; i < 16; i++) {
        if (i == 0 || i == 1 || i == 4 || i == 5) continue;
        TEST_ASSERT_FALSE(mask[i]);
    }
}

void test_motion_exclusion_mask_no_zones_all_false(void) {
    bool mask[16];
    memset(mask, 0x7F, sizeof(mask));
    int n = build_motion_exclusion_mask(STREAM, 4, mask);
    TEST_ASSERT_EQUAL_INT(0, n);
    for (int i = 0; i < 16; i++) {
        TEST_ASSERT_FALSE(mask[i]);
    }
}

void test_motion_exclusion_mask_invalid_args(void) {
    bool mask[16];
    TEST_ASSERT_EQUAL_INT(-1, build_motion_exclusion_mask(NULL, 4, mask));
    TEST_ASSERT_EQUAL_INT(-1, build_motion_exclusion_mask(STREAM, 0, mask));
    TEST_ASSERT_EQUAL_INT(-1, build_motion_exclusion_mask(STREAM, 4, NULL));
}

void test_motion_exclusion_overrides_inclusion_cell(void) {
    /* Replicate the call-site overlay: exclusion clears an inclusion-marked
     * cell. Inclusion mask all-true (no inclusion zones); exclusion clears
     * the [0,0.5)^2 quadrant. */
    save_exclusion(STREAM, "Quarter", square_pts, 4);

    bool zone_mask[16];
    bool excl_mask[16];
    memset(zone_mask, 1, sizeof(zone_mask));
    int n = build_motion_exclusion_mask(STREAM, 4, excl_mask);
    TEST_ASSERT_EQUAL_INT(1, n);
    for (int i = 0; i < 16; i++) {
        if (excl_mask[i]) zone_mask[i] = false;
    }

    TEST_ASSERT_FALSE(zone_mask[0]);
    TEST_ASSERT_FALSE(zone_mask[1]);
    TEST_ASSERT_FALSE(zone_mask[4]);
    TEST_ASSERT_FALSE(zone_mask[5]);
    TEST_ASSERT_TRUE(zone_mask[15]);
}

/* ---- wrapper with zero zones: count=0 result untouched ---- */

void test_stream_wrapper_empty_result_ok(void) {
    detection_result_t r;
    memset(&r, 0, sizeof(r));
    r.count = 0;
    TEST_ASSERT_EQUAL_INT(0, filter_detections_by_exclusion_zones_stream(STREAM, &r));
    TEST_ASSERT_EQUAL_INT(0, r.count);
}

void test_stream_wrapper_null_args(void) {
    detection_result_t r = make_result_1det("person", 0.1f, 0.1f, 0.1f, 0.1f, 0.9f);
    TEST_ASSERT_EQUAL_INT(-1, filter_detections_by_exclusion_zones_stream(NULL, &r));
    TEST_ASSERT_EQUAL_INT(-1, filter_detections_by_exclusion_zones_stream(STREAM, NULL));
}

/* ---- exclusion applies regardless of label/confidence ---- */

void test_exclusion_ignores_label_and_confidence(void) {
    exclusion_zone_t z = make_exclusion_zone("zone", square_pts, 4);
    detection_result_t r = make_result_1det("dog", 0.1f, 0.1f, 0.1f, 0.1f, 0.01f);
    int count = r.count;
    int rc = filter_detections_by_exclusion_zones(r.detections, &count, &z, 1);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(0, count);
}

int main(void) {
    unlink(TEST_DB_PATH);
#ifdef LIGHTNVR_SOURCE_DIR
    setenv("LIGHTNVR_MIGRATIONS_DIR", LIGHTNVR_SOURCE_DIR "/db/migrations", 1);
#else
    setenv("LIGHTNVR_MIGRATIONS_DIR", "./db/migrations", 1);
#endif
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_detection_inside_exclusion_zone_suppressed);
    RUN_TEST(test_detection_outside_exclusion_zone_kept);
    RUN_TEST(test_anchor_on_edge_suppressed);
    RUN_TEST(test_mixed_detections_compacted);
    RUN_TEST(test_invalid_params_return_error);
    RUN_TEST(test_stream_wrapper_no_exclusion_zones_keeps_all);
    RUN_TEST(test_stream_wrapper_suppresses_inside_zone);
    RUN_TEST(test_stream_wrapper_keeps_outside_zone);
    RUN_TEST(test_fullframe_detection_suppressed_when_center_excluded);
    RUN_TEST(test_fullframe_detection_kept_when_center_not_excluded);
    RUN_TEST(test_exclusion_wins_over_inclusion);
    RUN_TEST(test_exclusion_zone_elsewhere_keeps_detection);
    RUN_TEST(test_motion_exclusion_mask_marks_cells_inside);
    RUN_TEST(test_motion_exclusion_mask_no_zones_all_false);
    RUN_TEST(test_motion_exclusion_mask_invalid_args);
    RUN_TEST(test_motion_exclusion_overrides_inclusion_cell);
    RUN_TEST(test_stream_wrapper_empty_result_ok);
    RUN_TEST(test_stream_wrapper_null_args);
    RUN_TEST(test_exclusion_ignores_label_and_confidence);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
