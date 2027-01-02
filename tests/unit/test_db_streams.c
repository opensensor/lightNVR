/**
 * @file test_db_streams.c
 * @brief Layer 2 integration tests — stream config CRUD via SQLite
 *
 * Tests add_stream_config, get_stream_config_by_name, update_stream_config,
 * delete_stream_config, get_all_stream_configs, count_stream_configs,
 * get_enabled_stream_count, stream retention config, get_all_stream_names,
 * get_all_stream_names_including_disabled, get_orphaned_recording_stream_names,
 * and update_stream_video_params.
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "database/db_core.h"
#include "database/db_recordings.h"
#include "database/db_streams.h"
#include "utils/strings.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_streams_test.db"

/* ---- helpers ---- */
static stream_config_t make_stream(const char *name, bool enabled) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, "rtsp://camera/stream", sizeof(s.url), 0);
    safe_strcpy(s.codec, "h264", sizeof(s.codec), 0);
    s.enabled  = enabled;
    s.width    = 1920;
    s.height   = 1080;
    s.fps      = 25;
    s.priority = 5;
    s.segment_duration = 60;
    s.streaming_enabled = true;
    s.detection_threshold = 0.5f;
    s.detection_interval  = 10;
    s.pre_detection_buffer  = 5;
    s.post_detection_buffer = 10;
    safe_strcpy(s.detection_object_filter, "none", sizeof(s.detection_object_filter), 0);
    s.tier_critical_multiplier  = 3.0;
    s.tier_important_multiplier = 2.0;
    s.tier_ephemeral_multiplier = 0.25;
    s.storage_priority = 5;
    return s;
}

static void clear_streams(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

static void exec_sql_or_fail(sqlite3 *db, const char *sql) {
    char *err = NULL;
    int rc = sqlite3_exec(db, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "SQL failed: %s\n", err ? err : "unknown");
        sqlite3_free(err);
    }
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, rc);
}

static void assert_valid_camera_uuid(const char *uuid) {
    TEST_ASSERT_NOT_NULL(uuid);
    TEST_ASSERT_EQUAL_UINT(CAMERA_UUID_STRING_SIZE - 1, strlen(uuid));

    for (size_t i = 0; i < CAMERA_UUID_STRING_SIZE - 1; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            TEST_ASSERT_EQUAL_CHAR('-', uuid[i]);
        } else {
            TEST_ASSERT_TRUE(isxdigit((unsigned char)uuid[i]) != 0);
        }
    }
    TEST_ASSERT_EQUAL_CHAR('4', uuid[14]);
    TEST_ASSERT_NOT_NULL(strchr("89ab", uuid[19]));
}

/* ---- Unity boilerplate ---- */
void setUp(void)    { clear_streams(); }
void tearDown(void) {}

/* ================================================================
 * add_stream_config / get_stream_config_by_name
 * ================================================================ */

void test_add_stream_config_returns_nonzero_id(void) {
    stream_config_t s = make_stream("cam1", true);
    uint64_t id = add_stream_config(&s);
    TEST_ASSERT_NOT_EQUAL(0, id);
}

void test_get_stream_config_by_name_round_trip(void) {
    stream_config_t s = make_stream("cam_rt", true);
    add_stream_config(&s);

    stream_config_t got;
    int rc = get_stream_config_by_name("cam_rt", &got);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_STRING("cam_rt", got.name);
    TEST_ASSERT_TRUE(got.enabled);
}

void test_camera_uuid_is_generated_unique_and_queryable(void) {
    stream_config_t first = make_stream("uuid_cam_1", true);
    stream_config_t second = make_stream("uuid_cam_2", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&first));
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&second));

    stream_config_t got_first;
    stream_config_t got_second;
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("uuid_cam_1", &got_first));
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("uuid_cam_2", &got_second));
    assert_valid_camera_uuid(got_first.camera_uuid);
    assert_valid_camera_uuid(got_second.camera_uuid);
    TEST_ASSERT_NOT_EQUAL(0,
                          strcmp(got_first.camera_uuid,
                                 got_second.camera_uuid));

    stream_config_t by_uuid;
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_uuid(got_first.camera_uuid,
                                                    &by_uuid));
    TEST_ASSERT_EQUAL_STRING("uuid_cam_1", by_uuid.name);
    TEST_ASSERT_EQUAL_STRING(got_first.camera_uuid, by_uuid.camera_uuid);
}

void test_camera_uuid_survives_update_and_reactivation(void) {
    stream_config_t stream = make_stream("uuid_stable", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));

    stream_config_t persisted;
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("uuid_stable", &persisted));
    char original_uuid[CAMERA_UUID_STRING_SIZE];
    safe_strcpy(original_uuid, persisted.camera_uuid, sizeof(original_uuid), 0);

    /* UUID is output-only: ordinary config updates cannot replace it. */
    safe_strcpy(persisted.camera_uuid,
                "11111111-1111-4111-8111-111111111111",
                sizeof(persisted.camera_uuid), 0);
    safe_strcpy(persisted.url, "rtsp://camera/updated",
                sizeof(persisted.url), 0);
    TEST_ASSERT_EQUAL_INT(0,
                          update_stream_config("uuid_stable", &persisted));
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("uuid_stable", &persisted));
    TEST_ASSERT_EQUAL_STRING(original_uuid, persisted.camera_uuid);

    TEST_ASSERT_EQUAL_INT(0, delete_stream_config("uuid_stable"));
    stream.enabled = true;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&stream));
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("uuid_stable", &persisted));
    TEST_ASSERT_EQUAL_STRING(original_uuid, persisted.camera_uuid);
}

void test_stream_admin_url_round_trip(void) {
    stream_config_t s = make_stream("cam_admin", true);
    safe_strcpy(s.admin_url, "http://camera.local/", sizeof(s.admin_url), 0);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_admin", &got));
    TEST_ASSERT_EQUAL_STRING("http://camera.local/", got.admin_url);

    safe_strcpy(s.admin_url, "https://camera.local/settings", sizeof(s.admin_url), 0);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_admin", &s));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_admin", &got));
    TEST_ASSERT_EQUAL_STRING("https://camera.local/settings", got.admin_url);
}

/* ================================================================
 * update_stream_config
 * ================================================================ */

void test_update_stream_config_changes_url(void) {
    stream_config_t s = make_stream("cam_upd", true);
    add_stream_config(&s);

    safe_strcpy(s.url, "rtsp://new/stream", sizeof(s.url), 0);
    int rc = update_stream_config("cam_upd", &s);
    TEST_ASSERT_EQUAL_INT(0, rc);

    stream_config_t got;
    get_stream_config_by_name("cam_upd", &got);
    TEST_ASSERT_EQUAL_STRING("rtsp://new/stream", got.url);
}

/* ================================================================
 * delete_stream_config (soft-delete)
 * ================================================================ */

void test_delete_stream_config_disables(void) {
    stream_config_t s = make_stream("cam_del", true);
    add_stream_config(&s);

    int rc = delete_stream_config("cam_del");
    TEST_ASSERT_EQUAL_INT(0, rc);

    /* Stream should now be disabled or missing */
    stream_config_t got;
    int found = get_stream_config_by_name("cam_del", &got);
    if (found == 0) {
        TEST_ASSERT_FALSE(got.enabled);
    }
    /* It's OK if not found after soft delete */
}

/* ================================================================
 * count_stream_configs / get_all_stream_configs
 * ================================================================ */

void test_count_stream_configs(void) {
    stream_config_t s1 = make_stream("c1", true);
    stream_config_t s2 = make_stream("c2", true);
    add_stream_config(&s1);
    add_stream_config(&s2);
    int cnt = count_stream_configs();
    TEST_ASSERT_EQUAL_INT(2, cnt);
}

void test_get_all_stream_configs_returns_multiple(void) {
    stream_config_t s1 = make_stream("g1", true);
    stream_config_t s2 = make_stream("g2", true);
    add_stream_config(&s1);
    add_stream_config(&s2);

    stream_config_t out[10];
    int n = get_all_stream_configs(out, 10);
    TEST_ASSERT_EQUAL_INT(2, n);
}

/* ================================================================
 * get_enabled_stream_count
 * ================================================================ */

void test_get_enabled_stream_count(void) {
    stream_config_t en  = make_stream("en1", true);
    stream_config_t dis = make_stream("dis1", false);
    add_stream_config(&en);
    add_stream_config(&dis);
    int cnt = get_enabled_stream_count();
    TEST_ASSERT_EQUAL_INT(1, cnt);
}

/* ================================================================
 * get/set stream retention config
 * ================================================================ */

void test_stream_retention_config_round_trip(void) {
    stream_config_t s = make_stream("cam_ret", true);
    add_stream_config(&s);

    stream_retention_config_t cfg_in = {.retention_days = 14,
                                        .detection_retention_days = 30,
                                        .max_storage_mb = 1024};
    int rc = set_stream_retention_config("cam_ret", &cfg_in);
    TEST_ASSERT_EQUAL_INT(0, rc);

    stream_retention_config_t cfg_out;
    rc = get_stream_retention_config("cam_ret", &cfg_out);
    TEST_ASSERT_EQUAL_INT(0, rc);
    TEST_ASSERT_EQUAL_INT(14, cfg_out.retention_days);
    TEST_ASSERT_EQUAL_INT(30, cfg_out.detection_retention_days);
}

void test_stream_retention_tri_state_round_trip(void) {
    stream_config_t s = make_stream("cam_ret_tri", true);
    s.retention_days = -1;
    s.detection_retention_days = 0;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    stream_retention_config_t cfg;
    TEST_ASSERT_EQUAL_INT(0, get_stream_retention_config("cam_ret_tri", &cfg));
    TEST_ASSERT_EQUAL_INT(-1, cfg.retention_days);
    TEST_ASSERT_EQUAL_INT(0, cfg.detection_retention_days);
}

void test_detection_recording_schedule_round_trip(void) {
    stream_config_t s = make_stream("cam_det_sched", true);
    s.detection_record_on_schedule = true;
    memset(s.detection_recording_schedule, 0,
           sizeof(s.detection_recording_schedule));
    s.detection_recording_schedule[5] = 1;
    s.detection_recording_schedule[167] = 1;
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0,
        get_stream_config_by_name("cam_det_sched", &got));
    TEST_ASSERT_TRUE(got.detection_record_on_schedule);
    TEST_ASSERT_EQUAL_UINT8(1, got.detection_recording_schedule[5]);
    TEST_ASSERT_EQUAL_UINT8(0, got.detection_recording_schedule[6]);
    TEST_ASSERT_EQUAL_UINT8(1, got.detection_recording_schedule[167]);
}

/* ================================================================
 * get_all_stream_names
 * ================================================================ */

void test_get_all_stream_names(void) {
    stream_config_t s1 = make_stream("n1", true);
    stream_config_t s2 = make_stream("n2", true);
    add_stream_config(&s1);
    add_stream_config(&s2);

    char names[10][MAX_STREAM_NAME];
    int n = get_all_stream_names(names, 10);
    TEST_ASSERT_EQUAL_INT(2, n);
}

void test_get_all_stream_names_including_disabled_lists_enabled_first(void) {
    stream_config_t on_z = make_stream("z_on", true);
    stream_config_t off_a = make_stream("a_off", false);
    stream_config_t on_m = make_stream("m_on", true);
    add_stream_config(&on_z);
    add_stream_config(&off_a);
    add_stream_config(&on_m);

    char names[10][MAX_STREAM_NAME];
    /* The enabled-only listing is unchanged for its other callers. */
    TEST_ASSERT_EQUAL_INT(2, get_all_stream_names(names, 10));
    TEST_ASSERT_EQUAL_STRING("m_on", names[0]);
    TEST_ASSERT_EQUAL_STRING("z_on", names[1]);

    /* Retention sees disabled streams too, after the enabled ones. */
    TEST_ASSERT_EQUAL_INT(3, get_all_stream_names_including_disabled(names, 10));
    TEST_ASSERT_EQUAL_STRING("m_on", names[0]);
    TEST_ASSERT_EQUAL_STRING("z_on", names[1]);
    TEST_ASSERT_EQUAL_STRING("a_off", names[2]);

    /* The cap is honoured. */
    TEST_ASSERT_EQUAL_INT(2, get_all_stream_names_including_disabled(names, 2));
}

static void add_recording_for(const char *stream, const char *path) {
    recording_metadata_t m;
    memset(&m, 0, sizeof(m));
    safe_strcpy(m.stream_name, stream, sizeof(m.stream_name), 0);
    safe_strcpy(m.file_path, path, sizeof(m.file_path), 0);
    safe_strcpy(m.codec, "h264", sizeof(m.codec), 0);
    safe_strcpy(m.trigger_type, "scheduled", sizeof(m.trigger_type), 0);
    m.start_time = 1000;
    m.end_time = 1060;
    m.size_bytes = 1;
    m.is_complete = true;
    m.retention_override_days = -1;
    TEST_ASSERT_NOT_EQUAL(0, add_recording_metadata(&m));
}

void test_get_orphaned_recording_stream_names(void) {
    sqlite3 *db = get_db_handle();
    exec_sql_or_fail(db, "DELETE FROM recordings;");

    char names[10][MAX_STREAM_NAME];
    TEST_ASSERT_EQUAL_INT(0, get_orphaned_recording_stream_names(names, 10));

    /* A configured stream, even a disabled one, is never orphaned. */
    stream_config_t kept = make_stream("kept_cam", false);
    add_stream_config(&kept);
    add_recording_for("kept_cam", "/r/kept.mp4");
    /* Rows whose stream row was permanently deleted are, once per name. */
    add_recording_for("ghost_b", "/r/b1.mp4");
    add_recording_for("ghost_b", "/r/b2.mp4");
    add_recording_for("ghost_a", "/r/a1.mp4");

    int n = get_orphaned_recording_stream_names(names, 10);
    TEST_ASSERT_EQUAL_INT(2, n);
    TEST_ASSERT_EQUAL_STRING("ghost_a", names[0]);
    TEST_ASSERT_EQUAL_STRING("ghost_b", names[1]);

    exec_sql_or_fail(db, "DELETE FROM recordings;");
}

/* ================================================================
 * motion_trigger_source field
 * ================================================================ */

void test_motion_trigger_source_defaults_empty(void) {
    stream_config_t s = make_stream("cam_mts_def", true);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_mts_def", &got));
    TEST_ASSERT_EQUAL_STRING("", got.motion_trigger_source);
}

void test_motion_trigger_source_round_trip(void) {
    stream_config_t s = make_stream("cam_ptz", true);
    safe_strcpy(s.motion_trigger_source, "cam_fixed", sizeof(s.motion_trigger_source), 0);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_ptz", &got));
    TEST_ASSERT_EQUAL_STRING("cam_fixed", got.motion_trigger_source);
}

void test_motion_trigger_source_update(void) {
    stream_config_t s = make_stream("cam_ptz_upd", true);
    safe_strcpy(s.motion_trigger_source, "cam_fixed_old", sizeof(s.motion_trigger_source), 0);
    add_stream_config(&s);

    safe_strcpy(s.motion_trigger_source, "cam_fixed_new", sizeof(s.motion_trigger_source), 0);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_ptz_upd", &s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_ptz_upd", &got));
    TEST_ASSERT_EQUAL_STRING("cam_fixed_new", got.motion_trigger_source);
}

void test_motion_trigger_source_in_get_all(void) {
    stream_config_t src = make_stream("cam_src", true);
    stream_config_t ptz = make_stream("cam_ptz_all", true);
    safe_strcpy(ptz.motion_trigger_source, "cam_src", sizeof(ptz.motion_trigger_source), 0);
    add_stream_config(&src);
    add_stream_config(&ptz);

    stream_config_t out[10];
    int n = get_all_stream_configs(out, 10);
    TEST_ASSERT_EQUAL_INT(2, n);

    bool found_ptz = false;
    for (int i = 0; i < n; i++) {
        if (strcmp(out[i].name, "cam_ptz_all") == 0) {
            TEST_ASSERT_EQUAL_STRING("cam_src", out[i].motion_trigger_source);
            found_ptz = true;
        }
    }
    TEST_ASSERT_TRUE(found_ptz);
}

/* ================================================================
 * go2rtc source override tests
 * ================================================================ */

void test_go2rtc_source_override_defaults_empty(void) {
    stream_config_t s = make_stream("cam_g2r_def", true);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_g2r_def", &got));
    TEST_ASSERT_EQUAL_STRING("", got.go2rtc_source_override);
}

void test_go2rtc_source_override_round_trip(void) {
    stream_config_t s = make_stream("cam_g2r_rt", true);
    safe_strcpy(s.go2rtc_source_override,
                "- rtsp://admin:pass@cam/main#transport=tcp\n- ffmpeg:cam_g2r_rt#video=h264#hardware",
                sizeof(s.go2rtc_source_override), 0);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_g2r_rt", &got));
    TEST_ASSERT_EQUAL_STRING(
        "- rtsp://admin:pass@cam/main#transport=tcp\n- ffmpeg:cam_g2r_rt#video=h264#hardware",
        got.go2rtc_source_override);
}

void test_go2rtc_source_override_update(void) {
    stream_config_t s = make_stream("cam_g2r_upd", true);
    safe_strcpy(s.go2rtc_source_override, "rtsp://old/stream", sizeof(s.go2rtc_source_override), 0);
    add_stream_config(&s);

    safe_strcpy(s.go2rtc_source_override, "rtsp://new/stream#transport=tcp", sizeof(s.go2rtc_source_override), 0);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_g2r_upd", &s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_g2r_upd", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://new/stream#transport=tcp", got.go2rtc_source_override);
}

void test_go2rtc_source_override_in_get_all(void) {
    stream_config_t plain = make_stream("cam_g2r_plain", true);
    stream_config_t custom = make_stream("cam_g2r_custom", true);
    safe_strcpy(custom.go2rtc_source_override, "ffmpeg:cam_g2r_custom#video=h264",
                sizeof(custom.go2rtc_source_override), 0);
    add_stream_config(&plain);
    add_stream_config(&custom);

    stream_config_t out[10];
    int n = get_all_stream_configs(out, 10);
    TEST_ASSERT_EQUAL_INT(2, n);

    bool found = false;
    for (int i = 0; i < n; i++) {
        if (strcmp(out[i].name, "cam_g2r_custom") == 0) {
            TEST_ASSERT_EQUAL_STRING("ffmpeg:cam_g2r_custom#video=h264", out[i].go2rtc_source_override);
            found = true;
        } else if (strcmp(out[i].name, "cam_g2r_plain") == 0) {
            TEST_ASSERT_EQUAL_STRING("", out[i].go2rtc_source_override);
        }
    }
    TEST_ASSERT_TRUE(found);
}

void test_go2rtc_source_override_clear(void) {
    stream_config_t s = make_stream("cam_g2r_clr", true);
    safe_strcpy(s.go2rtc_source_override, "rtsp://custom/stream", sizeof(s.go2rtc_source_override), 0);
    add_stream_config(&s);

    s.go2rtc_source_override[0] = '\0';
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_g2r_clr", &s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_g2r_clr", &got));
    TEST_ASSERT_EQUAL_STRING("", got.go2rtc_source_override);
}

void test_go2rtc_source_override_whitespace_is_canonical_empty(void) {
    stream_config_t s = make_stream("cam_g2r_blank", true);
    safe_strcpy(s.go2rtc_source_override, " \t\r\n",
                sizeof(s.go2rtc_source_override), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_g2r_blank", &got));
    TEST_ASSERT_EQUAL_STRING("", got.go2rtc_source_override);

    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(),
                           "SELECT length(go2rtc_source_override) FROM streams WHERE name = ?;",
                           -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, "cam_g2r_blank", -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(stmt, 0));
    sqlite3_finalize(stmt);
}

void test_go2rtc_source_override_legacy_whitespace_loads_empty(void) {
    stream_config_t s = make_stream("cam_g2r_legacy_blank", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    exec_sql_or_fail(get_db_handle(),
                     "UPDATE streams SET go2rtc_source_override = char(10) "
                     "WHERE name = 'cam_g2r_legacy_blank';");

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(
        0, get_stream_config_by_name("cam_g2r_legacy_blank", &got));
    TEST_ASSERT_EQUAL_STRING("", got.go2rtc_source_override);

    stream_config_t all[4];
    TEST_ASSERT_EQUAL_INT(1, get_all_stream_configs(all, 4));
    TEST_ASSERT_EQUAL_STRING("", all[0].go2rtc_source_override);
}

/* ================================================================
 * sub-stream URL tests
 * ================================================================ */

void test_sub_stream_url_defaults_empty(void) {
    stream_config_t s = make_stream("cam_sub_def", true);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_sub_def", &got));
    TEST_ASSERT_EQUAL_STRING("", got.sub_stream_url);
}

void test_sub_stream_url_round_trip(void) {
    stream_config_t s = make_stream("cam_sub_rt", true);
    safe_strcpy(s.sub_stream_url, "rtsp://camera/substream", sizeof(s.sub_stream_url), 0);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_sub_rt", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://camera/substream", got.sub_stream_url);
}

void test_sub_stream_url_update(void) {
    stream_config_t s = make_stream("cam_sub_upd", true);
    safe_strcpy(s.sub_stream_url, "rtsp://camera/sub_old", sizeof(s.sub_stream_url), 0);
    add_stream_config(&s);

    safe_strcpy(s.sub_stream_url, "rtsp://camera/sub_new", sizeof(s.sub_stream_url), 0);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_sub_upd", &s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_sub_upd", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://camera/sub_new", got.sub_stream_url);
}

void test_sub_stream_url_in_get_all(void) {
    stream_config_t main_only = make_stream("cam_sub_main", true);
    stream_config_t with_sub = make_stream("cam_sub_both", true);
    safe_strcpy(with_sub.sub_stream_url, "rtsp://camera/low", sizeof(with_sub.sub_stream_url), 0);
    add_stream_config(&main_only);
    add_stream_config(&with_sub);

    stream_config_t out[10];
    int n = get_all_stream_configs(out, 10);
    TEST_ASSERT_EQUAL_INT(2, n);

    bool found = false;
    for (int i = 0; i < n; i++) {
        if (strcmp(out[i].name, "cam_sub_both") == 0) {
            TEST_ASSERT_EQUAL_STRING("rtsp://camera/low", out[i].sub_stream_url);
            found = true;
        } else if (strcmp(out[i].name, "cam_sub_main") == 0) {
            TEST_ASSERT_EQUAL_STRING("", out[i].sub_stream_url);
        }
    }
    TEST_ASSERT_TRUE(found);
}

void test_repair_onvif_embedded_credentials_migration_normalizes_legacy_rows(void) {
    sqlite3 *db = get_db_handle();
    exec_sql_or_fail(db, "DELETE FROM streams;");
    exec_sql_or_fail(db,
        "INSERT INTO streams ("
        "name, url, enabled, streaming_enabled, width, height, fps, codec, priority, record, segment_duration, "
        "detection_based_recording, detection_model, detection_threshold, detection_interval, pre_detection_buffer, post_detection_buffer, "
        "detection_api_url, detection_object_filter, detection_object_filter_list, protocol, is_onvif, record_audio, backchannel_enabled, "
        "retention_days, detection_retention_days, max_storage_mb, tier_critical_multiplier, tier_important_multiplier, tier_ephemeral_multiplier, storage_priority, "
        "ptz_enabled, ptz_max_x, ptz_max_y, ptz_max_z, ptz_has_home, onvif_username, onvif_password, onvif_profile, onvif_port, record_on_schedule, recording_schedule, tags, camera_uuid) VALUES ("
        "'legacy_onvif', 'rtsp://legacy_user:legacy_pass@camera.example/live', 1, 1, 1920, 1080, 25, 'h264', 5, 1, 60, "
        "0, '', 0.5, 10, 0, 3, '', 'none', '', 0, 1, 1, 0, 0, 0, 0, 3.0, 2.0, 0.25, 0, 0, 0.0, 0.0, 0.0, 0, '', '', 'profile1', 8899, 0, '', '', "
        "'20000000-0000-4000-8000-000000000001');");
    exec_sql_or_fail(db, "DELETE FROM schema_migrations WHERE version = '0034';");

    shutdown_database();
    TEST_ASSERT_EQUAL_INT(0, init_database(TEST_DB_PATH));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("legacy_onvif", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://camera.example/live", got.url);
    TEST_ASSERT_EQUAL_STRING("legacy_user", got.onvif_username);
    TEST_ASSERT_EQUAL_STRING("legacy_pass", got.onvif_password);
    TEST_ASSERT_TRUE(got.is_onvif);
}

/* ================================================================
 * audio_voice_enhancement (discussion #395)
 * ================================================================ */

void test_audio_voice_enhancement_defaults_false(void) {
    stream_config_t s = make_stream("cam_avoe_def", true);
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_avoe_def", &got));
    TEST_ASSERT_FALSE(got.audio_voice_enhancement);
}

void test_audio_voice_enhancement_round_trip(void) {
    stream_config_t s = make_stream("cam_avoe_rt", true);
    s.audio_voice_enhancement = true;
    add_stream_config(&s);

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_avoe_rt", &got));
    TEST_ASSERT_TRUE(got.audio_voice_enhancement);
}

void test_audio_voice_enhancement_update(void) {
    stream_config_t s = make_stream("cam_avoe_upd", true);
    s.audio_voice_enhancement = false;
    add_stream_config(&s);

    s.audio_voice_enhancement = true;
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_avoe_upd", &s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_avoe_upd", &got));
    TEST_ASSERT_TRUE(got.audio_voice_enhancement);

    /* And flips back off */
    s.audio_voice_enhancement = false;
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_avoe_upd", &s));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_avoe_upd", &got));
    TEST_ASSERT_FALSE(got.audio_voice_enhancement);
}

void test_audio_voice_enhancement_in_get_all(void) {
    stream_config_t plain = make_stream("cam_avoe_off", true);
    stream_config_t enhanced = make_stream("cam_avoe_on", true);
    enhanced.audio_voice_enhancement = true;
    add_stream_config(&plain);
    add_stream_config(&enhanced);

    stream_config_t out[10];
    int n = get_all_stream_configs(out, 10);
    TEST_ASSERT_EQUAL_INT(2, n);

    bool found_on = false, found_off = false;
    for (int i = 0; i < n; i++) {
        if (strcmp(out[i].name, "cam_avoe_on") == 0) {
            TEST_ASSERT_TRUE(out[i].audio_voice_enhancement);
            found_on = true;
        } else if (strcmp(out[i].name, "cam_avoe_off") == 0) {
            TEST_ASSERT_FALSE(out[i].audio_voice_enhancement);
            found_off = true;
        }
    }
    TEST_ASSERT_TRUE(found_on);
    TEST_ASSERT_TRUE(found_off);
}

/* ================================================================
 * per-stream playback transport (UXD02 P1)
 * ================================================================ */

void test_playback_transport_defaults_to_auto(void) {
    stream_config_t s = make_stream("cam_transport_default", true);
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("cam_transport_default", &got));
    TEST_ASSERT_EQUAL_STRING("auto", got.playback_transport);
}

void test_playback_transport_round_trip_and_update(void) {
    stream_config_t s = make_stream("cam_transport_update", true);
    safe_strcpy(s.playback_transport, "webrtc_then_mse",
                sizeof(s.playback_transport), 0);
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("cam_transport_update", &got));
    TEST_ASSERT_EQUAL_STRING("webrtc_then_mse", got.playback_transport);

    safe_strcpy(got.playback_transport, "mse_only",
                sizeof(got.playback_transport), 0);
    TEST_ASSERT_EQUAL_INT(0,
                          update_stream_config("cam_transport_update", &got));
    TEST_ASSERT_EQUAL_INT(0,
                          get_stream_config_by_name("cam_transport_update", &got));
    TEST_ASSERT_EQUAL_STRING("mse_only", got.playback_transport);
}

void test_playback_transport_is_returned_by_get_all(void) {
    stream_config_t s = make_stream("cam_transport_all", true);
    safe_strcpy(s.playback_transport, "mse_then_hls",
                sizeof(s.playback_transport), 0);
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t out[2];
    TEST_ASSERT_EQUAL_INT(1, get_all_stream_configs(out, 2));
    TEST_ASSERT_EQUAL_STRING("mse_then_hls", out[0].playback_transport);
}

void test_eptz_config_round_trip_update_and_get_all(void) {
    static const char first_config[] =
        "{\"version\":1,\"projection\":\"equidistant\",\"mount\":\"ceiling\","
        "\"centerX\":0.5,\"centerY\":0.49,\"radius\":0.47,\"fov\":190,"
        "\"rotation\":0,\"defaultYaw\":15,\"defaultTilt\":-45,\"defaultViewFov\":75}";
    static const char updated_config[] =
        "{\"version\":1,\"projection\":\"equidistant\",\"mount\":\"ceiling\","
        "\"centerX\":0.51,\"centerY\":0.5,\"radius\":0.48,\"fov\":200,"
        "\"rotation\":90,\"defaultYaw\":0,\"defaultTilt\":-35,\"defaultViewFov\":65}";
    stream_config_t s = make_stream("cam_eptz", true);
    safe_strcpy(s.eptz_config, first_config, sizeof(s.eptz_config), 0);
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_eptz", &got));
    TEST_ASSERT_EQUAL_STRING(first_config, got.eptz_config);

    safe_strcpy(got.eptz_config, updated_config, sizeof(got.eptz_config), 0);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_eptz", &got));

    stream_config_t out[2];
    TEST_ASSERT_EQUAL_INT(1, get_all_stream_configs(out, 2));
    TEST_ASSERT_EQUAL_STRING(updated_config, out[0].eptz_config);
}

/* ================================================================
 * INT_01 per-camera observation evidence settings (migration 0095)
 * ================================================================ */

void test_observation_evidence_settings_default_from_zeroed_config(void) {
    stream_config_t s = make_stream("cam_obs_default", true);
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_obs_default", &got));
    TEST_ASSERT_FALSE(got.observation_evidence_enabled);
    TEST_ASSERT_EQUAL_STRING("", got.observation_labels);
    TEST_ASSERT_EQUAL_INT(7, got.observation_max_age_days);
    TEST_ASSERT_EQUAL_INT64(2147483648LL, got.observation_max_bytes);

    /* An update from a config that never loaded the fields keeps valid values. */
    stream_config_t zeroed = make_stream("cam_obs_default", true);
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_obs_default", &zeroed));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_obs_default", &got));
    TEST_ASSERT_EQUAL_INT(7, got.observation_max_age_days);
    TEST_ASSERT_EQUAL_INT64(2147483648LL, got.observation_max_bytes);
}

void test_observation_evidence_settings_round_trip_update_and_get_all(void) {
    stream_config_t s = make_stream("cam_obs", true);
    s.observation_evidence_enabled = true;
    safe_strcpy(s.observation_labels, "bird,cat", sizeof(s.observation_labels), 0);
    s.observation_max_age_days = 14;
    s.observation_max_bytes = 3LL * 1024 * 1024 * 1024;
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));

    stream_config_t got;
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_obs", &got));
    TEST_ASSERT_TRUE(got.observation_evidence_enabled);
    TEST_ASSERT_EQUAL_STRING("bird,cat", got.observation_labels);
    TEST_ASSERT_EQUAL_INT(14, got.observation_max_age_days);
    TEST_ASSERT_EQUAL_INT64(3LL * 1024 * 1024 * 1024, got.observation_max_bytes);

    got.observation_evidence_enabled = false;
    safe_strcpy(got.observation_labels, "bird", sizeof(got.observation_labels), 0);
    got.observation_max_age_days = 30;
    got.observation_max_bytes = 64LL * 1024 * 1024;
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("cam_obs", &got));

    stream_config_t out[2];
    TEST_ASSERT_EQUAL_INT(1, get_all_stream_configs(out, 2));
    TEST_ASSERT_FALSE(out[0].observation_evidence_enabled);
    TEST_ASSERT_EQUAL_STRING("bird", out[0].observation_labels);
    TEST_ASSERT_EQUAL_INT(30, out[0].observation_max_age_days);
    TEST_ASSERT_EQUAL_INT64(64LL * 1024 * 1024, out[0].observation_max_bytes);

    /* Reactivating a soft-deleted stream writes the evidence settings too. */
    TEST_ASSERT_EQUAL_INT(0, delete_stream_config("cam_obs"));
    s.observation_max_age_days = 21;
    TEST_ASSERT_GREATER_THAN(0, add_stream_config(&s));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("cam_obs", &got));
    TEST_ASSERT_TRUE(got.observation_evidence_enabled);
    TEST_ASSERT_EQUAL_INT(21, got.observation_max_age_days);
}

/* ================================================================
 * main
 * ================================================================ */


static void raw_column_starts_with_sentinel(const char *name, const char *column,
                                            char *out, size_t out_size) {
    sqlite3 *db = get_db_handle();
    char sql[256];
    snprintf(sql, sizeof(sql),
             "SELECT %s FROM streams WHERE name = ?;", column);
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_prepare_v2(db, sql, -1, &stmt, NULL));
    sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *value = (const char *)sqlite3_column_text(stmt, 0);
    if (value && out_size > 0) {
        safe_strcpy(out, value, out_size, 0);
    } else if (out_size > 0) {
        out[0] = '\0';
    }
    sqlite3_finalize(stmt);
}

void test_stream_secrets_encrypted_at_rest_and_decrypted_on_read(void) {
    setenv("LIGHTNVR_SECRETS_KEY_HEX",
           "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 1);

    stream_config_t s = make_stream("enc_at_rest", true);
    safe_strcpy(s.url, "rtsp://cam:urlpass@192.0.2.10/stream", sizeof(s.url), 0);
    safe_strcpy(s.sub_stream_url, "rtsp://cam:subpass@192.0.2.10/sub", sizeof(s.sub_stream_url), 0);
    safe_strcpy(s.publish_url, "rtmp://pub:pubpass@rtmp.example.test/live", sizeof(s.publish_url), 0);
    safe_strcpy(s.detection_url, "rtsp://cam:detpass@192.0.2.11/detect", sizeof(s.detection_url), 0);
    safe_strcpy(s.go2rtc_source_override, "rtsp://cam:ovrpass@192.0.2.12/override",
                sizeof(s.go2rtc_source_override), 0);
    safe_strcpy(s.onvif_password, "cam-onvif-password", sizeof(s.onvif_password), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    /* At rest, every secret column carries the sentinel. */
    char raw[512] = {0};
    raw_column_starts_with_sentinel("enc_at_rest", "url", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    raw_column_starts_with_sentinel("enc_at_rest", "sub_stream_url", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    raw_column_starts_with_sentinel("enc_at_rest", "publish_url", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    raw_column_starts_with_sentinel("enc_at_rest", "detection_url", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    raw_column_starts_with_sentinel("enc_at_rest", "go2rtc_source_override", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);
    raw_column_starts_with_sentinel("enc_at_rest", "onvif_password", raw, sizeof(raw));
    TEST_ASSERT_TRUE(strncmp(raw, "enc:v1:", 7) == 0);

    /* Reads (the path the API and go2rtc use) return plaintext. */
    stream_config_t got;
    memset(&got, 0, sizeof(got));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("enc_at_rest", &got));
    TEST_ASSERT_EQUAL_STRING("rtsp://cam:urlpass@192.0.2.10/stream", got.url);
    TEST_ASSERT_EQUAL_STRING("rtsp://cam:subpass@192.0.2.10/sub", got.sub_stream_url);
    TEST_ASSERT_EQUAL_STRING("rtmp://pub:pubpass@rtmp.example.test/live", got.publish_url);
    TEST_ASSERT_EQUAL_STRING("rtsp://cam:detpass@192.0.2.11/detect", got.detection_url);
    TEST_ASSERT_EQUAL_STRING("rtsp://cam:ovrpass@192.0.2.12/override", got.go2rtc_source_override);
    TEST_ASSERT_EQUAL_STRING("cam-onvif-password", got.onvif_password);

    stream_config_t all[64];
    memset(all, 0, sizeof(all));
    int count = get_all_stream_configs(all, 64);
    bool found = false;
    for (int i = 0; i < count; i++) {
        if (strcmp(all[i].name, "enc_at_rest") == 0) {
            found = true;
            TEST_ASSERT_EQUAL_STRING("rtsp://cam:urlpass@192.0.2.10/stream", all[i].url);
            TEST_ASSERT_EQUAL_STRING("cam-onvif-password", all[i].onvif_password);
        }
    }
    TEST_ASSERT_TRUE(found);

    /* Locked updates must preserve even ciphertext larger than the struct field. */
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    stream_config_t locked;
    memset(&locked, 0, sizeof(locked));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("enc_at_rest", &locked));
    TEST_ASSERT_TRUE(strncmp(locked.url, "enc:v1:", 7) == 0);
    TEST_ASSERT_TRUE(strncmp(locked.onvif_password, "enc:v1:", 7) == 0);
    TEST_ASSERT_TRUE(strncmp(locked.sub_stream_url, "enc:v1:", 7) == 0);
    locked.enabled = !locked.enabled;
    TEST_ASSERT_EQUAL_INT(0, update_stream_config("enc_at_rest", &locked));

    setenv("LIGHTNVR_SECRETS_KEY_HEX",
           "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 1);
    memset(&locked, 0, sizeof(locked));
    TEST_ASSERT_EQUAL_INT(0, get_stream_config_by_name("enc_at_rest", &locked));
    TEST_ASSERT_EQUAL_STRING("rtsp://cam:urlpass@192.0.2.10/stream", locked.url);
    TEST_ASSERT_EQUAL_STRING("cam-onvif-password", locked.onvif_password);

    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
}

static const char *migrations_dir_path(void) {
    static char path[900];
    char source[600];
    snprintf(source, sizeof(source), "%.500s", __FILE__);
    char *slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests/unit */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* repo root */
    snprintf(path, sizeof(path), "%s/db/migrations", source);
    return path;
}

int main(void) {
    unlink(TEST_DB_PATH);
    const char *migrations = migrations_dir_path();
    if (migrations) setenv("LIGHTNVR_MIGRATIONS_DIR", migrations, 1);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database() failed\n");
        return 1;
    }
    UNITY_BEGIN();

    RUN_TEST(test_add_stream_config_returns_nonzero_id);
    RUN_TEST(test_get_stream_config_by_name_round_trip);
    RUN_TEST(test_camera_uuid_is_generated_unique_and_queryable);
    RUN_TEST(test_camera_uuid_survives_update_and_reactivation);
    RUN_TEST(test_stream_admin_url_round_trip);
    RUN_TEST(test_update_stream_config_changes_url);
    RUN_TEST(test_delete_stream_config_disables);
    RUN_TEST(test_count_stream_configs);
    RUN_TEST(test_get_all_stream_configs_returns_multiple);
    RUN_TEST(test_get_enabled_stream_count);
    RUN_TEST(test_stream_retention_config_round_trip);
    RUN_TEST(test_stream_retention_tri_state_round_trip);
    RUN_TEST(test_detection_recording_schedule_round_trip);
    RUN_TEST(test_get_all_stream_names);
    RUN_TEST(test_get_all_stream_names_including_disabled_lists_enabled_first);
    RUN_TEST(test_get_orphaned_recording_stream_names);
    RUN_TEST(test_repair_onvif_embedded_credentials_migration_normalizes_legacy_rows);
    RUN_TEST(test_motion_trigger_source_defaults_empty);
    RUN_TEST(test_motion_trigger_source_round_trip);
    RUN_TEST(test_motion_trigger_source_update);
    RUN_TEST(test_motion_trigger_source_in_get_all);
    RUN_TEST(test_go2rtc_source_override_defaults_empty);
    RUN_TEST(test_go2rtc_source_override_round_trip);
    RUN_TEST(test_go2rtc_source_override_update);
    RUN_TEST(test_go2rtc_source_override_in_get_all);
    RUN_TEST(test_go2rtc_source_override_clear);
    RUN_TEST(test_go2rtc_source_override_whitespace_is_canonical_empty);
    RUN_TEST(test_go2rtc_source_override_legacy_whitespace_loads_empty);
    RUN_TEST(test_sub_stream_url_defaults_empty);
    RUN_TEST(test_sub_stream_url_round_trip);
    RUN_TEST(test_sub_stream_url_update);
    RUN_TEST(test_sub_stream_url_in_get_all);
    RUN_TEST(test_audio_voice_enhancement_defaults_false);
    RUN_TEST(test_audio_voice_enhancement_round_trip);
    RUN_TEST(test_audio_voice_enhancement_update);
    RUN_TEST(test_audio_voice_enhancement_in_get_all);
    RUN_TEST(test_playback_transport_defaults_to_auto);
    RUN_TEST(test_playback_transport_round_trip_and_update);
    RUN_TEST(test_playback_transport_is_returned_by_get_all);
    RUN_TEST(test_eptz_config_round_trip_update_and_get_all);
    RUN_TEST(test_observation_evidence_settings_default_from_zeroed_config);
    RUN_TEST(test_observation_evidence_settings_round_trip_update_and_get_all);
    RUN_TEST(test_stream_secrets_encrypted_at_rest_and_decrypted_on_read);

    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
