/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_streams_import.h
 * @brief CSV camera import: template, dry-run validation and idempotent apply.
 *
 * G7A implements the dry-run path; G7B adds the idempotent apply path.
 *
 * CSV format
 * ----------
 * Header row (case-insensitive):
 *   name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled
 * Only `name` and `url` are required; the remaining columns are optional.
 * Unknown columns are rejected. Lines starting with '#' are comments, blank
 * lines are ignored, and quoted cells follow RFC 4180 (embedded newlines are
 * allowed, quotes are doubled). `enabled` accepts 0, 1, true, false
 * (case-insensitive, default 1).
 *
 * Validation is read-only: the dry run never writes to the database. The
 * HTTP layer buffers at most LIBUV_RECV_BUFFER_MAX (1 MiB) of request body;
 * the parser then walks that buffer without copying the whole file, so a
 * 1000-row import is validated in well under a second.
 *
 * Apply mode (POST /api/streams/import without dry_run) performs the same
 * parse/validation, then reconciles each valid row against the database:
 *   - row fields vs. the stored stream, comparing only the fields the row
 *     actually carries (empty optional cells and absent columns are
 *     "unspecified" and leave the stored value untouched);
 *   - specified and identical  -> skipped (counted),
 *   - specified and different  -> UPDATE via update_stream_config(),
 *   - no existing stream       -> INSERT via add_stream_config().
 * Rows failing validation are reported as failed and never touch the
 * database. Each row's write is its own transaction (owned by the db layer);
 * one failing row does not abort the rest. Nothing is ever deleted, and
 * streams absent from the file are never modified.
 *
 * Per-row status values:
 *   ok        — dry-run: valid row, no existing camera with this name
 *   identical — dry-run: valid row, matches the camera already in the database
 *   changed   — dry-run: valid row, differs from the camera already in the database
 *   error     — dry-run: row rejected; messages explain why
 *   inserted  — apply: new stream created
 *   updated   — apply: existing stream updated
 *   skipped   — apply: nothing specified that differs from the stored stream
 *   failed    — apply: row failed validation or the database write failed
 */

#ifndef API_HANDLERS_STREAMS_IMPORT_H
#define API_HANDLERS_STREAMS_IMPORT_H

#include <stddef.h>
#include <stdbool.h>

#include "web/request_response.h"

#define STREAMS_IMPORT_MAX_ROWS 10000
#define STREAMS_IMPORT_NAME_MAX 64
#define STREAMS_IMPORT_MESSAGE_MAX 512

typedef struct {
    int row;                             /* 1-based data row index (header excluded) */
    char name[STREAMS_IMPORT_NAME_MAX + 1]; /* empty when not extractable */
    char status[16];                     /* "ok" | "identical" | "changed" | "error" */
    char messages[STREAMS_IMPORT_MESSAGE_MAX]; /* '; '-joined messages, may be empty */
} streams_import_row_t;

typedef struct {
    streams_import_row_t *rows;
    size_t count;
    size_t ok_count;
    size_t identical_count;
    size_t changed_count;
    size_t error_count;
} streams_import_report_t;

void streams_import_report_free(streams_import_report_t *report);

typedef struct {
    int row;                             /* 1-based data row index (header excluded) */
    char name[STREAMS_IMPORT_NAME_MAX + 1];
    char status[16];                     /* "inserted" | "updated" | "skipped" | "failed" */
    char message[STREAMS_IMPORT_MESSAGE_MAX]; /* may be empty */
} streams_import_apply_row_t;

typedef struct {
    streams_import_apply_row_t *rows;
    size_t count;
    size_t inserted_count;
    size_t updated_count;
    size_t skipped_count;
    size_t failed_count;
} streams_import_apply_report_t;

/**
 * Apply a CSV import to the database (idempotent).
 *
 * Unlike streams_import_validate_buffer(), this writes to the database:
 * valid rows are inserted or updated as described on the file header. The
 * caller is responsible for the audit trail; this function does not audit.
 * Fatal parse/validation failures of the whole document return -1; per-row
 * failures are reported in the returned report.
 *
 * @param csv      Raw CSV bytes (need not be NUL-terminated).
 * @param len      Length of csv in bytes.
 * @param report   Filled on success; caller frees with streams_import_apply_report_free().
 * @param err      Buffer for a fatal error message when -1 is returned.
 * @param err_len  Size of err.
 * @return 0 on success (per-row results in *report), -1 on fatal error.
 */
int streams_import_apply_buffer(const char *csv, size_t len,
                                streams_import_apply_report_t *report,
                                char *err, size_t err_len);

void streams_import_apply_report_free(streams_import_apply_report_t *report);

/**
 * Validate a CSV buffer against the database without writing anything.
 *
 * @param csv      Raw CSV bytes (need not be NUL-terminated).
 * @param len      Length of csv in bytes.
 * @param report   Filled on success; caller frees with streams_import_report_free().
 * @param err      Buffer for a fatal error message when -1 is returned.
 * @param err_len  Size of err.
 * @return 0 on success (per-row results in *report), -1 on fatal error
 *         (bad header, unparseable CSV, too many rows). *report is zeroed
 *         on failure.
 */
int streams_import_validate_buffer(const char *csv, size_t len,
                                   streams_import_report_t *report,
                                   char *err, size_t err_len);

/** Static CSV template served by GET /api/streams/import/template. */
const char *streams_import_template(void);

/* HTTP handlers (registered in libuv_api_handlers.c). */
void handle_post_streams_import(const http_request_t *req, http_response_t *res);
void handle_get_streams_import_template(const http_request_t *req, http_response_t *res);

#endif /* API_HANDLERS_STREAMS_IMPORT_H */
