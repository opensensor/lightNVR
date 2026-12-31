/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file test_streams_import.c
 * @brief Layer 2 tests — CSV camera import template, parser and dry-run
 *        validation (T-G7A).
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sqlite3.h>

#include "unity.h"
#include "utils/csv_parse.h"
#include "web/api_handlers_streams_import.h"
#include "database/db_core.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#include "core/config.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_streams_import_test.db"

/* ---- helpers ---- */

static void clear_streams(void) {
    sqlite3 *db = get_db_handle();
    sqlite3_exec(db, "DELETE FROM streams;", NULL, NULL, NULL);
}

static stream_config_t make_stream(const char *name, bool enabled) {
    stream_config_t s;
    memset(&s, 0, sizeof(s));
    safe_strcpy(s.name, name, sizeof(s.name), 0);
    safe_strcpy(s.url, "rtsp://cam/main", sizeof(s.url), 0);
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

static const streams_import_row_t *find_row(const streams_import_report_t *report,
                                            int row_number) {
    for (size_t i = 0; i < report->count; i++) {
        if (report->rows[i].row == row_number) return &report->rows[i];
    }
    return NULL;
}

static void validate(const char *csv, streams_import_report_t *report, char *err, size_t err_len) {
    memset(report, 0, sizeof(*report));
    memset(err, 0, err_len);
    int rc = streams_import_validate_buffer(csv, strlen(csv), report, err, err_len);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, err);
}

/* ---- Unity boilerplate ---- */
void setUp(void)    { clear_streams(); }
void tearDown(void) {}

/* ===================================================================
 * Parser basics (RFC 4180)
 * =================================================================== */

void test_parser_simple_row(void) {
    csv_parser_t parser;
    csv_parser_init(&parser, "a,b,c\n", 6);
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_INT(3, (int)row.n_cells);
    TEST_ASSERT_EQUAL_STRING("a", row.cells[0]);
    TEST_ASSERT_EQUAL_STRING("b", row.cells[1]);
    TEST_ASSERT_EQUAL_STRING("c", row.cells[2]);
    TEST_ASSERT_EQUAL_INT(0, csv_parser_next(&parser, &row));
    csv_row_free(&row);
}

void test_parser_crlf_line_endings(void) {
    csv_parser_t parser;
    const char *input = "a,b\r\nc,d\r\n";
    csv_parser_init(&parser, input, strlen(input));
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("a", row.cells[0]);
    TEST_ASSERT_EQUAL_STRING("b", row.cells[1]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("c", row.cells[0]);
    TEST_ASSERT_EQUAL_STRING("d", row.cells[1]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(0, csv_parser_next(&parser, &row));
}

void test_parser_quoted_cells_with_commas_and_quotes(void) {
    csv_parser_t parser;
    const char *input =
        "name,url\n"
        "\"cam, one\",\"rtsp://host/stream,main\"\n"
        "\"say \"\"hi\"\" cam\",rtsp://x\n";
    csv_parser_init(&parser, input, strlen(input));
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row)); /* header */
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("cam, one", row.cells[0]);
    TEST_ASSERT_EQUAL_STRING("rtsp://host/stream,main", row.cells[1]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("say \"hi\" cam", row.cells[0]);
    csv_row_free(&row);
}

void test_parser_embedded_newline_in_quoted_cell(void) {
    csv_parser_t parser;
    const char *input = "name,url\n\"line1\nline2\",rtsp://x\n";
    csv_parser_init(&parser, input, strlen(input));
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row)); /* header */
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("line1\nline2", row.cells[0]);
    TEST_ASSERT_EQUAL_STRING("rtsp://x", row.cells[1]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(0, csv_parser_next(&parser, &row));
}

void test_parser_unterminated_quote_is_error(void) {
    csv_parser_t parser;
    const char *input = "name,url\n\"oops,rtsp://x\n";
    csv_parser_init(&parser, input, strlen(input));
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row)); /* header */
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(-1, csv_parser_next(&parser, &row));
    TEST_ASSERT_NOT_NULL(strstr(parser.error, "unterminated"));
}

void test_parser_comment_and_blank_lines_are_skipped(void) {
    csv_parser_t parser;
    const char *input = "# comment\n\nname,url\n# another comment\ncam,rtsp://x\n";
    csv_parser_init(&parser, input, strlen(input));
    csv_row_t row;
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("name", row.cells[0]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    TEST_ASSERT_EQUAL_STRING("cam", row.cells[0]);
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(0, csv_parser_next(&parser, &row));
}

/* ===================================================================
 * Template
 * =================================================================== */

void test_template_parses_and_has_expected_header(void) {
    const char *tmpl = streams_import_template();
    TEST_ASSERT_NOT_NULL(tmpl);

    csv_parser_t parser;
    csv_parser_init(&parser, tmpl, strlen(tmpl));
    csv_row_t row;
    /* Template contains only comments followed by the header row. */
    TEST_ASSERT_EQUAL_INT(1, csv_parser_next(&parser, &row));
    const char *expected[] = {
        "name", "url", "sub_stream_url", "detection_url",
        "onvif_username", "onvif_password", "enabled"
    };
    TEST_ASSERT_EQUAL_INT(7, (int)row.n_cells);
    for (int i = 0; i < 7; i++) {
        TEST_ASSERT_EQUAL_STRING(expected[i], row.cells[i]);
    }
    csv_row_free(&row);
    TEST_ASSERT_EQUAL_INT(0, csv_parser_next(&parser, &row));
}

void test_template_round_trip_validates_clean(void) {
    streams_import_report_t report;
    char err[256];
    validate(streams_import_template(), &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(0, (int)report.count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.error_count);
    streams_import_report_free(&report);
}

/* ===================================================================
 * Validation: structural errors
 * =================================================================== */

void test_empty_body_is_rejected(void) {
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer("", 0, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    TEST_ASSERT_NOT_NULL(strstr(err, "header"));
    streams_import_report_free(&report);
}

void test_only_comments_is_rejected(void) {
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer("# nothing else\n", 15, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    streams_import_report_free(&report);
}

void test_unknown_columns_are_rejected_and_listed(void) {
    const char *csv = "name,url,bogus,extra\ncam,rtsp://x,1,2\n";
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer(csv, strlen(csv), &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    TEST_ASSERT_NOT_NULL(strstr(err, "bogus"));
    TEST_ASSERT_NOT_NULL(strstr(err, "extra"));
    streams_import_report_free(&report);
}

void test_missing_required_columns_are_rejected(void) {
    const char *csv = "url,enabled\nrtsp://x,1\n";
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer(csv, strlen(csv), &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    TEST_ASSERT_NOT_NULL(strstr(err, "name"));
    streams_import_report_free(&report);
}

void test_duplicate_header_column_is_rejected(void) {
    const char *csv = "name,url,name\ncam,rtsp://x,cam2\n";
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer(csv, strlen(csv), &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    TEST_ASSERT_NOT_NULL(strstr(err, "duplicate"));
    streams_import_report_free(&report);
}

void test_malformed_quote_is_rejected(void) {
    const char *csv = "name,url\n\"cam,rtsp://x\n";
    streams_import_report_t report;
    char err[256];
    memset(&report, 0, sizeof(report));
    int rc = streams_import_validate_buffer(csv, strlen(csv), &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(-1, rc);
    TEST_ASSERT_NOT_NULL(strstr(err, "unterminated"));
    streams_import_report_free(&report);
}

void test_column_count_mismatch_is_row_error(void) {
    const char *csv =
        "name,url,enabled\n"
        "cam,rtsp://x,1,unexpected-extra\n"
        "cam2,rtsp://y,1\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(2, (int)report.count);
    const streams_import_row_t *bad = find_row(&report, 1);
    const streams_import_row_t *good = find_row(&report, 2);
    TEST_ASSERT_NOT_NULL(bad);
    TEST_ASSERT_NOT_NULL(good);
    TEST_ASSERT_EQUAL_STRING("error", bad->status);
    TEST_ASSERT_NOT_NULL(strstr(bad->messages, "columns"));
    TEST_ASSERT_EQUAL_STRING("ok", good->status);
    streams_import_report_free(&report);
}

/* ===================================================================
 * Validation: field rules
 * =================================================================== */

void test_url_scheme_validation(void) {
    const char *cases[][2] = {
        { "rtsp://cam/stream", "ok" },
        { "http://cam/stream", "ok" },
        { "https://cam/stream", "ok" },
        { "HTTP://cam/stream", "ok" },
        { "ftp://cam/stream", "error" },
        { "cam/stream", "error" },
        { "rtsp://", "error" },
        { "rtsp", "error" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char csv[256];
        snprintf(csv, sizeof(csv), "name,url\ncam,%s\n", cases[i][0]);
        streams_import_report_t report;
        char err[256];
        validate(csv, &report, err, sizeof(err));
        const streams_import_row_t *row = find_row(&report, 1);
        TEST_ASSERT_NOT_NULL(row);
        TEST_ASSERT_EQUAL_STRING(cases[i][1], row->status);
        streams_import_report_free(&report);
    }
}

void test_enabled_parsing(void) {
    const char *good[] = { "0", "1", "true", "false", "TRUE", "False", "" };
    for (size_t i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        char csv[128];
        snprintf(csv, sizeof(csv), "name,url,enabled\ncam,rtsp://x,%s\n", good[i]);
        streams_import_report_t report;
        char err[256];
        validate(csv, &report, err, sizeof(err));
        const streams_import_row_t *row = find_row(&report, 1);
        TEST_ASSERT_NOT_NULL(row);
        TEST_ASSERT_EQUAL_STRING("ok", row->status);
        streams_import_report_free(&report);
    }
    const char *bad[] = { "yes", "on", "2", "enabled" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        char csv[128];
        snprintf(csv, sizeof(csv), "name,url,enabled\ncam,rtsp://x,%s\n", bad[i]);
        streams_import_report_t report;
        char err[256];
        validate(csv, &report, err, sizeof(err));
        const streams_import_row_t *row = find_row(&report, 1);
        TEST_ASSERT_NOT_NULL(row);
        TEST_ASSERT_EQUAL_STRING("error", row->status);
        streams_import_report_free(&report);
    }
}

void test_enabled_defaults_to_true(void) {
    /* Insert a disabled stream; CSV with empty enabled must be classed identical
     * only when the DB row is enabled. */
    stream_config_t s = make_stream("cam_default", true);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *csv = "name,url,enabled\ncam_default,rtsp://cam/main,\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_NOT_NULL(row);
    TEST_ASSERT_EQUAL_STRING("identical", row->status);
    streams_import_report_free(&report);
}

void test_name_length_limit(void) {
    char long_name[100];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    char csv[256];
    snprintf(csv, sizeof(csv), "name,url\n%s,rtsp://x\n", long_name);
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_NOT_NULL(row);
    TEST_ASSERT_EQUAL_STRING("error", row->status);
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "64"));
    streams_import_report_free(&report);
}

void test_name_invalid_characters(void) {
    const char *csv = "name,url\nbad name!,rtsp://x\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("error", row->status);
    streams_import_report_free(&report);
}

void test_onvif_credentials_must_come_as_pair(void) {
    const char *csv =
        "name,url,onvif_username,onvif_password\n"
        "cam,rtsp://x,alice,\n"
        "cam2,rtsp://y,,secret\n"
        "cam3,rtsp://z,alice,secret\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_STRING("error", find_row(&report, 1)->status);
    TEST_ASSERT_EQUAL_STRING("error", find_row(&report, 2)->status);
    TEST_ASSERT_EQUAL_STRING("ok", find_row(&report, 3)->status);
    streams_import_report_free(&report);
}

void test_optional_stream_urls_validated(void) {
    const char *csv =
        "name,url,sub_stream_url,detection_url\n"
        "cam,rtsp://x,ftp://bad,rtsp://det\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("error", row->status);
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "sub_stream_url"));
    streams_import_report_free(&report);
}

void test_duplicate_names_in_file_are_flagged(void) {
    const char *csv =
        "name,url\n"
        "cam,rtsp://x\n"
        "other,rtsp://y\n"
        "cam,rtsp://z\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_STRING("error", find_row(&report, 1)->status);
    TEST_ASSERT_EQUAL_STRING("error", find_row(&report, 3)->status);
    TEST_ASSERT_EQUAL_STRING("ok", find_row(&report, 2)->status);
    TEST_ASSERT_NOT_NULL(strstr(find_row(&report, 1)->messages, "duplicate"));
    TEST_ASSERT_NOT_NULL(strstr(find_row(&report, 3)->messages, "duplicate"));
    streams_import_report_free(&report);
}

/* ===================================================================
 * DB-backed classification (identical / changed / ok)
 * =================================================================== */

void test_identical_camera_is_detected(void) {
    stream_config_t s = make_stream("cam_ident", true);
    safe_strcpy(s.onvif_username, "alice", sizeof(s.onvif_username), 0);
    safe_strcpy(s.onvif_password, "s3cret", sizeof(s.onvif_password), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *csv =
        "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n"
        "cam_ident,rtsp://cam/main,,,alice,s3cret,1\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("identical", row->status);
    TEST_ASSERT_EQUAL_STRING("", row->messages);
    streams_import_report_free(&report);
}

void test_changed_camera_reports_changed_fields(void) {
    stream_config_t s = make_stream("cam_changed", true);
    safe_strcpy(s.onvif_username, "alice", sizeof(s.onvif_username), 0);
    safe_strcpy(s.onvif_password, "s3cret", sizeof(s.onvif_password), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *csv =
        "name,url,onvif_username,onvif_password,enabled\n"
        "cam_changed,rtsp://cam/different,alice,other-pass,0\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("changed", row->status);
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "url"));
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "onvif_password"));
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "enabled"));
    streams_import_report_free(&report);
}

void test_new_camera_is_reported_ok_and_not_written(void) {
    const char *csv = "name,url\nbrand_new_cam,rtsp://new/stream\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("ok", row->status);
    /* Dry-run must not create anything. */
    stream_config_t check;
    TEST_ASSERT_EQUAL_INT(-1, get_stream_config_by_name("brand_new_cam", &check));
    streams_import_report_free(&report);
}

void test_changed_sub_stream_and_detection_urls(void) {
    stream_config_t s = make_stream("cam_urls", true);
    safe_strcpy(s.sub_stream_url, "rtsp://cam/low", sizeof(s.sub_stream_url), 0);
    TEST_ASSERT_NOT_EQUAL(0, add_stream_config(&s));

    const char *csv =
        "name,url,sub_stream_url,detection_url\n"
        "cam_urls,rtsp://cam/main,rtsp://cam/low2,rtsp://cam/det\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("changed", row->status);
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "sub_stream_url"));
    TEST_ASSERT_NOT_NULL(strstr(row->messages, "detection_url"));
    streams_import_report_free(&report);
}

/* ===================================================================
 * Timing / scale
 * =================================================================== */

void test_1000_row_validation_under_two_seconds(void) {
    size_t capacity = 128 * 1024;
    char *csv = malloc(capacity);
    TEST_ASSERT_NOT_NULL(csv);
    size_t off = 0;
    off += (size_t)snprintf(csv + off, capacity - off,
                            "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n");
    for (int i = 0; i < 1000; i++) {
        off += (size_t)snprintf(csv + off, capacity - off,
                                "cam_%04d,rtsp://cam-%04d.example.com/stream,,,,,1\n", i, i);
    }

    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    clock_gettime(CLOCK_MONOTONIC, &end);
    double seconds = (double)(end.tv_sec - start.tv_sec) +
                     (double)(end.tv_nsec - start.tv_nsec) / 1e9;

    TEST_ASSERT_EQUAL_INT(1000, (int)report.count);
    TEST_ASSERT_EQUAL_INT(1000, (int)report.ok_count);
    TEST_ASSERT_EQUAL_INT(0, (int)report.error_count);
    TEST_ASSERT_TRUE_MESSAGE(seconds < 2.0, "1000-row validation exceeded 2s");
    printf("1000-row dry-run validation took %.3f s\n", seconds);
    streams_import_report_free(&report);
    free(csv);
}

void test_header_only_csv_yields_zero_rows(void) {
    const char *csv =
        "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(0, (int)report.count);
    streams_import_report_free(&report);
}

void test_quoted_row_with_embedded_newline_and_comma(void) {
    const char *csv =
        "name,url\n"
        "\"cam,\nwith-newline\",rtsp://x\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(1, (int)report.count);
    /* Name contains newline + comma: not a valid stream name, must be an error row. */
    const streams_import_row_t *row = find_row(&report, 1);
    TEST_ASSERT_EQUAL_STRING("error", row->status);
    streams_import_report_free(&report);
}

void test_crlf_file_validates(void) {
    const char *csv =
        "name,url,enabled\r\n"
        "cam,rtsp://x,1\r\n"
        "cam2,rtsp://y,false\r\n";
    streams_import_report_t report;
    char err[256];
    validate(csv, &report, err, sizeof(err));
    TEST_ASSERT_EQUAL_INT(2, (int)report.count);
    TEST_ASSERT_EQUAL_STRING("ok", find_row(&report, 1)->status);
    TEST_ASSERT_EQUAL_STRING("ok", find_row(&report, 2)->status);
    streams_import_report_free(&report);
}

/* ===================================================================
 * main
 * =================================================================== */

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

    RUN_TEST(test_parser_simple_row);
    RUN_TEST(test_parser_crlf_line_endings);
    RUN_TEST(test_parser_quoted_cells_with_commas_and_quotes);
    RUN_TEST(test_parser_embedded_newline_in_quoted_cell);
    RUN_TEST(test_parser_unterminated_quote_is_error);
    RUN_TEST(test_parser_comment_and_blank_lines_are_skipped);

    RUN_TEST(test_template_parses_and_has_expected_header);
    RUN_TEST(test_template_round_trip_validates_clean);

    RUN_TEST(test_empty_body_is_rejected);
    RUN_TEST(test_only_comments_is_rejected);
    RUN_TEST(test_unknown_columns_are_rejected_and_listed);
    RUN_TEST(test_missing_required_columns_are_rejected);
    RUN_TEST(test_duplicate_header_column_is_rejected);
    RUN_TEST(test_malformed_quote_is_rejected);
    RUN_TEST(test_column_count_mismatch_is_row_error);

    RUN_TEST(test_url_scheme_validation);
    RUN_TEST(test_enabled_parsing);
    RUN_TEST(test_enabled_defaults_to_true);
    RUN_TEST(test_name_length_limit);
    RUN_TEST(test_name_invalid_characters);
    RUN_TEST(test_onvif_credentials_must_come_as_pair);
    RUN_TEST(test_optional_stream_urls_validated);
    RUN_TEST(test_duplicate_names_in_file_are_flagged);

    RUN_TEST(test_identical_camera_is_detected);
    RUN_TEST(test_changed_camera_reports_changed_fields);
    RUN_TEST(test_new_camera_is_reported_ok_and_not_written);
    RUN_TEST(test_changed_sub_stream_and_detection_urls);

    RUN_TEST(test_1000_row_validation_under_two_seconds);
    RUN_TEST(test_header_only_csv_yields_zero_rows);
    RUN_TEST(test_quoted_row_with_embedded_newline_and_comma);
    RUN_TEST(test_crlf_file_validates);

    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
