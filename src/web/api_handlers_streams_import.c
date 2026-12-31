/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_streams_import.c
 * @brief CSV camera import: template, dry-run validation and idempotent apply.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdbool.h>

#include "web/api_handlers_streams_import.h"
#include "web/api_handlers.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "web/audit_log.h"
#include "utils/csv_parse.h"
#include "core/path_utils.h"
#include "core/config.h"
#include "core/url_utils.h"
#include "database/db_streams.h"
#include "utils/strings.h"
#define LOG_COMPONENT "StreamsImport"
#include "core/logger.h"

#include <cjson/cJSON.h>

#define IMPORT_MAX_BODY_BYTES (1024 * 1024) /* matches LIBUV_RECV_BUFFER_MAX */

/* ------------------------------------------------------------------ */
/* Template                                                            */
/* ------------------------------------------------------------------ */

static const char IMPORT_TEMPLATE[] =
    "# LightNVR camera CSV import template\n"
    "# Lines starting with '#' are comments and are ignored by the importer.\n"
    "# Blank lines are ignored as well. Values may not contain commas unless\n"
    "# the cell is quoted with double quotes; a doubled quote (\"\") inside a\n"
    "# quoted cell is a literal quote (RFC 4180).\n"
    "#\n"
    "# Columns:\n"
    "#   name            (required, max 64 chars, letters/digits/.-_ , unique in file)\n"
    "#   url             (required, must use the rtsp, http or https scheme)\n"
    "#   sub_stream_url  (optional, same scheme rules as url when set)\n"
    "#   detection_url   (optional, same scheme rules as url when set)\n"
    "#   onvif_username  (optional, must be set together with onvif_password)\n"
    "#   onvif_password  (optional, must be set together with onvif_username)\n"
    "#   enabled         (optional: 0, 1, true or false; defaults to 1)\n"
    "#\n"
    "# Rows whose name matches an existing camera are classified as\n"
    "# 'identical' or 'changed'; new names are reported as 'ok'.\n"
    "# Example (uncomment to use):\n"
    "# front-door,rtsp://192.0.2.10:554/stream1,,,,,1\n"
    "name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n";

const char *streams_import_template(void) {
    return IMPORT_TEMPLATE;
}

/* ------------------------------------------------------------------ */
/* Validation                                                          */
/* ------------------------------------------------------------------ */

static const char *const IMPORT_COLUMNS[] = {
    "name", "url", "sub_stream_url", "detection_url",
    "onvif_username", "onvif_password", "enabled"
};
#define IMPORT_COLUMN_COUNT (sizeof(IMPORT_COLUMNS) / sizeof(IMPORT_COLUMNS[0]))

/* Presence bits: which optional fields the CSV row actually carries a
 * non-empty value for. Empty cells and absent columns are "unspecified" and
 * leave the stored value untouched on apply. */
enum {
    IMPORT_PRESENT_URL            = 1u << 0,
    IMPORT_PRESENT_SUB_STREAM_URL = 1u << 1,
    IMPORT_PRESENT_DETECTION_URL  = 1u << 2,
    IMPORT_PRESENT_ONVIF_USERNAME = 1u << 3,
    IMPORT_PRESENT_ONVIF_PASSWORD = 1u << 4,
    IMPORT_PRESENT_ENABLED        = 1u << 5
};

typedef struct {
    int row;                       /* 1-based data row */
    char name[STREAMS_IMPORT_NAME_MAX + 1];
    char url[MAX_URL_LENGTH];
    char sub_stream_url[MAX_URL_LENGTH];
    char detection_url[MAX_URL_LENGTH];
    char onvif_username[64];
    char onvif_password[64];
    bool enabled;
    unsigned present_mask;         /* bits from the IMPORT_PRESENT_* enum */
    bool valid;                    /* passed field-level validation */
    char messages[STREAMS_IMPORT_MESSAGE_MAX];
} import_row_t;

static void row_add_message(import_row_t *row, const char *msg) {
    size_t len = strlen(row->messages);
    size_t remaining = sizeof(row->messages) - len;
    if (remaining <= 1) return;
    snprintf(row->messages + len, remaining, "%s%s", len ? "; " : "", msg);
}

static bool valid_scheme_url(const char *url) {
    if (!url || !url[0]) return false;
    for (const char *p = url; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c <= 0x20 || c == 0x7f) return false; /* no whitespace/control chars */
    }
    const char *sep = strstr(url, "://");
    if (!sep) return false;
    size_t scheme_len = (size_t)(sep - url);
    if (scheme_len < 3 || scheme_len > 8) return false;
    char scheme[9];
    for (size_t i = 0; i < scheme_len; i++) {
        scheme[i] = (char)tolower((unsigned char)url[i]);
    }
    scheme[scheme_len] = '\0';
    if (strcmp(scheme, "rtsp") != 0 && strcmp(scheme, "http") != 0 &&
        strcmp(scheme, "https") != 0) {
        return false;
    }
    /* Host must be non-empty: at least one char between "://" and any / ? # */
    const char *host = sep + 3;
    const char *end = host;
    while (*end && *end != '/' && *end != '?' && *end != '#') end++;
    return end > host;
}

static bool parse_enabled(const char *value, bool *out) {
    if (!value || value[0] == '\0') {
        *out = true;
        return true;
    }
    if (strcasecmp(value, "0") == 0 || strcasecmp(value, "false") == 0) {
        *out = false;
        return true;
    }
    if (strcasecmp(value, "1") == 0 || strcasecmp(value, "true") == 0) {
        *out = true;
        return true;
    }
    return false;
}

static int column_index(const char *name) {
    for (size_t i = 0; i < IMPORT_COLUMN_COUNT; i++) {
        if (strcmp(IMPORT_COLUMNS[i], name) == 0) return (int)i;
    }
    return -1;
}

static void copy_cell(char *dst, size_t dst_size, const char *src) {
    safe_strcpy(dst, src, dst_size, 0);
}

/* Validate one data row. Returns false when the row has any error. */
static bool validate_row_fields(import_row_t *row) {
    bool ok = true;

    if (row->name[0] == '\0') {
        row_add_message(row, "name is required");
        ok = false;
    } else {
        if (strlen(row->name) > STREAMS_IMPORT_NAME_MAX) {
            row_add_message(row, "name exceeds 64 characters");
            ok = false;
        } else if (!is_valid_stream_name(row->name)) {
            row_add_message(row, "name may only contain letters, digits, '.', '-' and '_' and may not start with '.'");
            ok = false;
        }
    }

    if (row->url[0] == '\0') {
        row_add_message(row, "url is required");
        ok = false;
    } else if (!valid_scheme_url(row->url)) {
        row_add_message(row, "url must use the rtsp, http or https scheme and include a host");
        ok = false;
    }

    if (row->sub_stream_url[0] && !valid_scheme_url(row->sub_stream_url)) {
        row_add_message(row, "sub_stream_url must use the rtsp, http or https scheme and include a host");
        ok = false;
    }
    if (row->detection_url[0] && !valid_scheme_url(row->detection_url)) {
        row_add_message(row, "detection_url must use the rtsp, http or https scheme and include a host");
        ok = false;
    }

    bool username_set = row->onvif_username[0] != '\0';
    bool password_set = row->onvif_password[0] != '\0';
    if (username_set != password_set) {
        row_add_message(row, "onvif_username and onvif_password must be provided together");
        ok = false;
    }

    return ok;
}

static void diff_append(char *diff, size_t diff_size, const char *label);

/* Compare the fields the row actually specifies against the stored config.
 * Returns a bitmask of the IMPORT_PRESENT_* bits that differ and appends the
 * differing field names to diff (for the per-row message). */
static unsigned diff_present_fields(const import_row_t *row,
                                    const stream_config_t *stored,
                                    char *diff, size_t diff_size) {
    unsigned changed = 0;
    if (diff_size > 0) diff[0] = '\0';

    const struct {
        const char *csv;
        const char *stored;
        const char *label;
        unsigned bit;
    } cmp[] = {
        { row->url,            stored->url,            "url",            IMPORT_PRESENT_URL },
        { row->sub_stream_url, stored->sub_stream_url, "sub_stream_url", IMPORT_PRESENT_SUB_STREAM_URL },
        { row->detection_url,  stored->detection_url,  "detection_url",  IMPORT_PRESENT_DETECTION_URL },
        { row->onvif_username, stored->onvif_username, "onvif_username", IMPORT_PRESENT_ONVIF_USERNAME },
        { row->onvif_password, stored->onvif_password, "onvif_password", IMPORT_PRESENT_ONVIF_PASSWORD },
    };
    for (size_t i = 0; i < sizeof(cmp) / sizeof(cmp[0]); i++) {
        if (!(row->present_mask & cmp[i].bit)) continue;
        if (strcmp(cmp[i].csv, cmp[i].stored) != 0) {
            // Re-importing a default export must preserve the hidden credentials.
            if (cmp[i].bit & (IMPORT_PRESENT_URL | IMPORT_PRESENT_SUB_STREAM_URL |
                              IMPORT_PRESENT_DETECTION_URL)) {
                char redacted[MAX_URL_LENGTH + 16];
                if (url_redact_for_logging(cmp[i].stored, redacted, sizeof(redacted)) == 0 &&
                    strcmp(cmp[i].csv, redacted) == 0) continue;
            }
            changed |= cmp[i].bit;
            diff_append(diff, diff_size, cmp[i].label);
        }
    }
    if ((row->present_mask & IMPORT_PRESENT_ENABLED) != 0 &&
        row->enabled != stored->enabled) {
        changed |= IMPORT_PRESENT_ENABLED;
        diff_append(diff, diff_size, "enabled");
    }
    return changed;
}

static void classify_against_db(import_row_t *row, streams_import_row_t *out) {
    stream_config_t existing;
    if (get_stream_config_by_name(row->name, &existing) != 0) {
        safe_strcpy(out->status, "ok", sizeof(out->status), 0);
        return;
    }

    char diff[STREAMS_IMPORT_MESSAGE_MAX] = {0};
    if (diff_present_fields(row, &existing, diff, sizeof(diff)) == 0) {
        safe_strcpy(out->status, "identical", sizeof(out->status), 0);
        return;
    }
    safe_strcpy(out->status, "changed", sizeof(out->status), 0);
    char msg[STREAMS_IMPORT_MESSAGE_MAX + 128];
    snprintf(msg, sizeof(msg), "differs from database: %s", diff);
    row_add_message(row, msg);
    safe_strcpy(out->messages, row->messages, sizeof(out->messages), 0);
}

void streams_import_report_free(streams_import_report_t *report) {
    if (!report) return;
    free(report->rows);
    report->rows = NULL;
    report->count = 0;
    report->ok_count = report->identical_count = 0;
    report->changed_count = report->error_count = 0;
}

void streams_import_apply_report_free(streams_import_apply_report_t *report) {
    if (!report) return;
    free(report->rows);
    report->rows = NULL;
    report->count = 0;
    report->inserted_count = report->updated_count = 0;
    report->skipped_count = report->failed_count = 0;
}

/* Parse and field-validate every data row. On success returns 0 and hands a
 * malloc'd row array to the caller via *out_rows (must be freed). Returns -1
 * on a fatal error (bad header, unparseable CSV, too many rows, OOM). */
static int parse_import_rows(const char *csv, size_t len,
                             import_row_t **out_rows, size_t *out_count,
                             char *err, size_t err_len) {
    if (err && err_len) err[0] = '\0';

    if (!csv || len == 0) {
        if (err) snprintf(err, err_len, "empty CSV body: header row required");
        return -1;
    }

    csv_parser_t parser;
    csv_parser_init(&parser, csv, len);

    /* ---- Header ---- */
    csv_row_t header;
    int rc = csv_parser_next(&parser, &header);
    if (rc == 0) {
        if (err) snprintf(err, err_len, "empty CSV body: header row required");
        return -1;
    }
    if (rc < 0) {
        if (err) snprintf(err, err_len, "CSV parse error at line %zu: %s",
                          parser.line, parser.error);
        return -1;
    }

    int column_map[IMPORT_COLUMN_COUNT];
    for (size_t i = 0; i < IMPORT_COLUMN_COUNT; i++) column_map[i] = -1;

    char unknown[256];
    unknown[0] = '\0';
    size_t unknown_len = 0;
    int duplicate_col = -1;

    for (size_t i = 0; i < header.n_cells; i++) {
        const char *cell = header.cells[i];
        /* Header names are matched case-insensitively. */
        char lower[64];
        size_t j = 0;
        while (cell[j] && j < sizeof(lower) - 1) {
            lower[j] = (char)tolower((unsigned char)cell[j]);
            j++;
        }
        lower[j] = '\0';

        int idx = column_index(lower);
        if (idx < 0) {
            if (unknown_len + strlen(lower) + 2 < sizeof(unknown)) {
                snprintf(unknown + unknown_len, sizeof(unknown) - unknown_len,
                         "%s%s", unknown_len ? ", " : "", lower);
                unknown_len = strlen(unknown);
            }
            continue;
        }
        if (column_map[idx] != -1) {
            duplicate_col = idx;
            break;
        }
        column_map[idx] = (int)i;
    }

    if (unknown[0] != '\0') {
        if (err) {
            snprintf(err, err_len,
                     "unknown column(s): %s (known columns: name, url, sub_stream_url, "
                     "detection_url, onvif_username, onvif_password, enabled)",
                     unknown);
        }
        csv_row_free(&header);
        return -1;
    }
    if (duplicate_col >= 0) {
        if (err) {
            snprintf(err, err_len, "duplicate column in header: %s",
                     IMPORT_COLUMNS[duplicate_col]);
        }
        csv_row_free(&header);
        return -1;
    }
    if (column_map[0] < 0 || column_map[1] < 0) {
        if (err) {
            snprintf(err, err_len, "missing required column(s) in header: %s%s%s",
                     column_map[0] < 0 ? "name" : "",
                     (column_map[0] < 0 && column_map[1] < 0) ? " and " : "",
                     column_map[1] < 0 ? "url" : "");
        }
        csv_row_free(&header);
        return -1;
    }
    size_t header_width = header.n_cells;
    csv_row_free(&header);

    /* ---- Data rows ---- */
    size_t row_capacity = 32;
    size_t row_count = 0;
    import_row_t *rows = malloc(row_capacity * sizeof(*rows));
    if (!rows) {
        if (err) snprintf(err, err_len, "out of memory");
        return -1;
    }

    size_t data_row_index = 0;
    csv_row_t rec;
    while ((rc = csv_parser_next(&parser, &rec)) != 0) {
        if (rc < 0) {
            free(rows);
            if (err) {
                snprintf(err, err_len, "CSV parse error at line %zu: %s",
                         parser.line, parser.error);
            }
            return -1;
        }
        data_row_index++;

        if (data_row_index > STREAMS_IMPORT_MAX_ROWS) {
            csv_row_free(&rec);
            free(rows);
            if (err) {
                snprintf(err, err_len, "too many rows (max %d)",
                         STREAMS_IMPORT_MAX_ROWS);
            }
            return -1;
        }

        if (row_count == row_capacity) {
            row_capacity *= 2;
            import_row_t *grown = realloc(rows, row_capacity * sizeof(*rows));
            if (!grown) {
                csv_row_free(&rec);
                free(rows);
                if (err) snprintf(err, err_len, "out of memory");
                return -1;
            }
            rows = grown;
        }

        import_row_t *row = &rows[row_count];
        memset(row, 0, sizeof(*row));
        row->row = (int)data_row_index;
        row->enabled = true;

        if (rec.n_cells != header_width) {
            snprintf(row->messages, sizeof(row->messages),
                     "expected %zu columns, got %zu", header_width, rec.n_cells);
            if (column_map[0] >= 0 && (size_t)column_map[0] < rec.n_cells) {
                copy_cell(row->name, sizeof(row->name), rec.cells[column_map[0]]);
            }
            row->valid = false;
            csv_row_free(&rec);
            row_count++;
            continue;
        }

        const char *cells[IMPORT_COLUMN_COUNT];
        for (size_t c = 0; c < IMPORT_COLUMN_COUNT; c++) {
            cells[c] = (column_map[c] >= 0) ? rec.cells[column_map[c]] : "";
        }

        /* Overflow checks for fixed-size fields. */
        bool overflow = false;
        const struct { const char *value; size_t max; const char *label; } checks[] = {
            { cells[0], STREAMS_IMPORT_NAME_MAX + 1, "name" },
            { cells[1], MAX_URL_LENGTH,              "url" },
            { cells[2], MAX_URL_LENGTH,              "sub_stream_url" },
            { cells[3], MAX_URL_LENGTH,              "detection_url" },
            { cells[4], sizeof(row->onvif_username), "onvif_username" },
            { cells[5], sizeof(row->onvif_password), "onvif_password" },
        };
        for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); i++) {
            if (strlen(checks[i].value) >= checks[i].max) {
                char msg[128];
                snprintf(msg, sizeof(msg), "%s exceeds %zu characters",
                         checks[i].label, checks[i].max - 1);
                row_add_message(row, msg);
                overflow = true;
            }
        }
        /* Copy fields for the report even on overflow; safe_strcpy truncates. */
        copy_cell(row->name, sizeof(row->name), cells[0]);
        copy_cell(row->url, sizeof(row->url), cells[1]);
        copy_cell(row->sub_stream_url, sizeof(row->sub_stream_url), cells[2]);
        copy_cell(row->detection_url, sizeof(row->detection_url), cells[3]);
        copy_cell(row->onvif_username, sizeof(row->onvif_username), cells[4]);
        copy_cell(row->onvif_password, sizeof(row->onvif_password), cells[5]);

        /* Record which optional fields the row actually carries a value for. */
        if (cells[1][0]) row->present_mask |= IMPORT_PRESENT_URL;
        if (cells[2][0]) row->present_mask |= IMPORT_PRESENT_SUB_STREAM_URL;
        if (cells[3][0]) row->present_mask |= IMPORT_PRESENT_DETECTION_URL;
        if (cells[4][0]) row->present_mask |= IMPORT_PRESENT_ONVIF_USERNAME;
        if (cells[5][0]) row->present_mask |= IMPORT_PRESENT_ONVIF_PASSWORD;
        if (cells[6][0]) row->present_mask |= IMPORT_PRESENT_ENABLED;

        const char *enabled_cell = cells[6];
        if (!parse_enabled(enabled_cell, &row->enabled)) {
            row_add_message(row, "enabled must be one of 0, 1, true, false");
            overflow = true;
        }

        row->valid = !overflow && validate_row_fields(row);
        csv_row_free(&rec);
        row_count++;
    }

    /* Duplicate-name detection (O(n^2), bounded by STREAMS_IMPORT_MAX_ROWS). */
    for (size_t i = 0; i < row_count; i++) {
        if (rows[i].name[0] == '\0') continue;
        for (size_t j = i + 1; j < row_count; j++) {
            if (rows[j].name[0] != '\0' &&
                strcmp(rows[i].name, rows[j].name) == 0) {
                char msg[128];
                snprintf(msg, sizeof(msg), "duplicate name '%s' (also row %d)",
                         rows[i].name, rows[j].row);
                row_add_message(&rows[i], msg);
                rows[i].valid = false;
                snprintf(msg, sizeof(msg), "duplicate name '%s' (also row %d)",
                         rows[j].name, rows[i].row);
                row_add_message(&rows[j], msg);
                rows[j].valid = false;
            }
        }
    }

    *out_rows = rows;
    *out_count = row_count;
    return 0;
}

int streams_import_validate_buffer(const char *csv, size_t len,
                                   streams_import_report_t *report,
                                   char *err, size_t err_len) {
    memset(report, 0, sizeof(*report));
    if (err && err_len) err[0] = '\0';

    import_row_t *rows = NULL;
    size_t row_count = 0;
    if (parse_import_rows(csv, len, &rows, &row_count, err, err_len) != 0) {
        return -1;
    }

    /* Build the report, classifying valid rows against the database. */
    report->rows = malloc((row_count ? row_count : 1) * sizeof(*report->rows));
    if (!report->rows) {
        free(rows);
        if (err) snprintf(err, err_len, "out of memory");
        return -1;
    }
    report->count = row_count;

    for (size_t i = 0; i < row_count; i++) {
        import_row_t *src = &rows[i];
        streams_import_row_t *dst = &report->rows[i];
        memset(dst, 0, sizeof(*dst));
        dst->row = src->row;
        safe_strcpy(dst->name, src->name, sizeof(dst->name), 0);

        if (!src->valid) {
            safe_strcpy(dst->status, "error", sizeof(dst->status), 0);
            safe_strcpy(dst->messages, src->messages, sizeof(dst->messages), 0);
            report->error_count++;
            continue;
        }

        classify_against_db(src, dst);
        if (strcmp(dst->status, "identical") == 0) {
            report->identical_count++;
        } else if (strcmp(dst->status, "changed") == 0) {
            report->changed_count++;
        } else {
            report->ok_count++;
        }
    }

    free(rows);
    return 0;
}

/* ---- Apply (idempotent) ------------------------------------------- */

static void diff_append(char *diff, size_t diff_size, const char *label) {
    size_t len = strlen(diff);
    if (len == 0) {
        snprintf(diff, diff_size, "%s", label);
    } else if (len + 2 < diff_size) {
        snprintf(diff + len, diff_size - len, ", %s", label);
    }
}

/* Overwrite only the fields the row carries; everything else keeps the
 * value the cfg was initialized with. */
static void apply_present_fields(stream_config_t *cfg, const import_row_t *row) {
    if (row->present_mask & IMPORT_PRESENT_URL) {
        safe_strcpy(cfg->url, row->url, sizeof(cfg->url), 0);
    }
    if (row->present_mask & IMPORT_PRESENT_SUB_STREAM_URL) {
        safe_strcpy(cfg->sub_stream_url, row->sub_stream_url, sizeof(cfg->sub_stream_url), 0);
    }
    if (row->present_mask & IMPORT_PRESENT_DETECTION_URL) {
        safe_strcpy(cfg->detection_url, row->detection_url, sizeof(cfg->detection_url), 0);
    }
    if (row->present_mask & IMPORT_PRESENT_ONVIF_USERNAME) {
        safe_strcpy(cfg->onvif_username, row->onvif_username, sizeof(cfg->onvif_username), 0);
    }
    if (row->present_mask & IMPORT_PRESENT_ONVIF_PASSWORD) {
        safe_strcpy(cfg->onvif_password, row->onvif_password, sizeof(cfg->onvif_password), 0);
    }
    if (row->present_mask & IMPORT_PRESENT_ENABLED) {
        cfg->enabled = row->enabled;
    }
}

/* Build the INSERT configuration for a new stream. Retention is not
 * defaulted by the import: -1 selects the global policy, matching a fresh
 * install. */
static void build_insert_config(const import_row_t *row, stream_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->streaming_enabled = true;
    cfg->priority = 5;
    cfg->record = true;
    cfg->segment_duration = 30;
    cfg->detection_based_recording = false;
    cfg->detection_interval = 10;
    cfg->detection_threshold = 0.5f;
    cfg->pre_detection_buffer = 5;
    cfg->post_detection_buffer = 5;
    safe_strcpy(cfg->detection_object_filter, "none",
                sizeof(cfg->detection_object_filter), 0);
    cfg->protocol = STREAM_PROTOCOL_TCP;
    cfg->record_audio = true;
    cfg->retention_days = -1;          /* global default */
    cfg->detection_retention_days = -1; /* global default */
    cfg->max_storage_mb = 0;
    cfg->tier_critical_multiplier = 3.0;
    cfg->tier_important_multiplier = 2.0;
    cfg->tier_ephemeral_multiplier = 0.25;
    cfg->storage_priority = 5;
    safe_strcpy(cfg->playback_transport, "auto",
                sizeof(cfg->playback_transport), 0);
    memset(cfg->recording_schedule, 1, sizeof(cfg->recording_schedule));
    memset(cfg->detection_recording_schedule, 1,
           sizeof(cfg->detection_recording_schedule));
    cfg->observation_max_age_days = OBSERVATION_DEFAULT_MAX_AGE_DAYS;
    cfg->observation_max_bytes = OBSERVATION_DEFAULT_MAX_BYTES;
    cfg->enabled = true;
    cfg->is_onvif = (strstr(row->url, "onvif") != NULL);
    safe_strcpy(cfg->name, row->name, sizeof(cfg->name), 0);
    apply_present_fields(cfg, row); /* sets url and any other present fields */
}

static void apply_one_row(const import_row_t *row,
                          streams_import_apply_row_t *out,
                          streams_import_apply_report_t *report) {
    memset(out, 0, sizeof(*out));
    out->row = row->row;
    safe_strcpy(out->name, row->name, sizeof(out->name), 0);

    if (!row->valid) {
        safe_strcpy(out->status, "failed", sizeof(out->status), 0);
        safe_strcpy(out->message, row->messages, sizeof(out->message), 0);
        report->failed_count++;
        return;
    }

    stream_config_t existing;
    bool exists = (get_stream_config_by_name(row->name, &existing) == 0);

    if (!exists) {
        stream_config_t cfg;
        build_insert_config(row, &cfg);
        uint64_t id = add_stream_config(&cfg);
        if (id == 0) {
            safe_strcpy(out->status, "failed", sizeof(out->status), 0);
            safe_strcpy(out->message, "database insert failed",
                        sizeof(out->message), 0);
            report->failed_count++;
            return;
        }
        safe_strcpy(out->status, "inserted", sizeof(out->status), 0);
        safe_strcpy(out->message, "created", sizeof(out->message), 0);
        report->inserted_count++;
        return;
    }

    char diff[STREAMS_IMPORT_MESSAGE_MAX];
    unsigned changed = diff_present_fields(row, &existing, diff, sizeof(diff));
    if (!changed) {
        safe_strcpy(out->status, "skipped", sizeof(out->status), 0);
        safe_strcpy(out->message, "no changes", sizeof(out->message), 0);
        report->skipped_count++;
        return;
    }

    /* Start from the stored config so unspecified fields stay untouched. */
    stream_config_t updated = existing;
    import_row_t patch = *row;
    patch.present_mask = changed;
    apply_present_fields(&updated, &patch);
    if (update_stream_config(row->name, &updated) != 0) {
        safe_strcpy(out->status, "failed", sizeof(out->status), 0);
        safe_strcpy(out->message, "database update failed",
                    sizeof(out->message), 0);
        report->failed_count++;
        return;
    }
    safe_strcpy(out->status, "updated", sizeof(out->status), 0);
    snprintf(out->message, sizeof(out->message), "updated: %.500s", diff);
    report->updated_count++;
}

int streams_import_apply_buffer(const char *csv, size_t len,
                                streams_import_apply_report_t *report,
                                char *err, size_t err_len) {
    memset(report, 0, sizeof(*report));
    if (err && err_len) err[0] = '\0';

    import_row_t *rows = NULL;
    size_t row_count = 0;
    if (parse_import_rows(csv, len, &rows, &row_count, err, err_len) != 0) {
        return -1;
    }

    streams_import_apply_report_t result;
    memset(&result, 0, sizeof(result));
    result.rows = malloc((row_count ? row_count : 1) * sizeof(*result.rows));
    if (!result.rows) {
        free(rows);
        if (err) snprintf(err, err_len, "out of memory");
        return -1;
    }
    result.count = row_count;

    for (size_t i = 0; i < row_count; i++) {
        apply_one_row(&rows[i], &result.rows[i], &result);
    }
    free(rows);

    *report = result;
    return 0;
}

/* ------------------------------------------------------------------ */
/* HTTP handlers                                                       */
/* ------------------------------------------------------------------ */

static void append_json_string_escaped(cJSON *array, const char *value) {
    cJSON_AddItemToArray(array, cJSON_CreateString(value && *value ? value : ""));
}

static void add_messages_array(cJSON *obj, const char *messages) {
    cJSON *arr = cJSON_AddArrayToObject(obj, "messages");
    if (!arr || !messages || !*messages) return;
    /* Messages are stored '; '-separated and never contain ';' themselves. */
    char buffer[STREAMS_IMPORT_MESSAGE_MAX];
    safe_strcpy(buffer, messages, sizeof(buffer), 0);
    char *save = NULL;
    char *token = strtok_r(buffer, ";", &save);
    while (token) {
        while (*token == ' ') token++;
        size_t len = strlen(token);
        while (len > 0 && token[len - 1] == ' ') token[--len] = '\0';
        append_json_string_escaped(arr, token);
        token = strtok_r(NULL, ";", &save);
    }
}

void handle_post_streams_import(const http_request_t *req,
                                http_response_t *res) {
    /* Same authorization action as creating a stream (see handle_post_stream). */
    if (!httpd_authorize_global_action(req, res, AUTHZ_CAMERA_CONFIGURE)) {
        return;
    }

    char dry_run[16];
    bool dry_run_requested =
        http_request_get_query_param(req, "dry_run", dry_run, sizeof(dry_run)) > 0 &&
        strcmp(dry_run, "true") == 0;

    if (!req->body || req->body_len == 0) {
        http_response_set_json_error(res, 400, "empty request body: expected CSV content");
        return;
    }
    if (req->body_len > IMPORT_MAX_BODY_BYTES) {
        http_response_set_json_error(res, 413, "CSV body too large (max 1 MiB)");
        return;
    }

    if (!dry_run_requested) {
        streams_import_apply_report_t apply_report;
        char apply_err[512];
        if (streams_import_apply_buffer((const char *)req->body, req->body_len,
                                        &apply_report,
                                        apply_err, sizeof(apply_err)) != 0) {
            http_response_set_json_error(res, 400, apply_err);
            return;
        }

        /* Audit the applied import. Counts only — never credentials. */
        user_t audit_user;
        const user_t *audit_user_ptr =
            httpd_get_authenticated_user(req, &audit_user) == 1 ? &audit_user : NULL;
        cJSON *audit_context = cJSON_CreateObject();
        if (audit_context) {
            cJSON_AddNumberToObject(audit_context, "rows", (double)apply_report.count);
            cJSON_AddNumberToObject(audit_context, "inserted", (double)apply_report.inserted_count);
            cJSON_AddNumberToObject(audit_context, "updated", (double)apply_report.updated_count);
            cJSON_AddNumberToObject(audit_context, "skipped", (double)apply_report.skipped_count);
            cJSON_AddNumberToObject(audit_context, "failed", (double)apply_report.failed_count);
        }
        audit_log_operation(req, audit_user_ptr, "camera.configure", "camera", NULL,
                            "stream.import",
                            apply_report.failed_count > 0 ? "failure" : "success",
                            audit_context);
        cJSON_Delete(audit_context);

        cJSON *root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "dry_run", false);
        cJSON *summary = cJSON_AddObjectToObject(root, "summary");
        cJSON_AddNumberToObject(summary, "rows", (double)apply_report.count);
        cJSON_AddNumberToObject(summary, "inserted", (double)apply_report.inserted_count);
        cJSON_AddNumberToObject(summary, "updated", (double)apply_report.updated_count);
        cJSON_AddNumberToObject(summary, "skipped", (double)apply_report.skipped_count);
        cJSON_AddNumberToObject(summary, "failed", (double)apply_report.failed_count);
        cJSON *rows_json = cJSON_AddArrayToObject(root, "rows");
        for (size_t i = 0; i < apply_report.count; i++) {
            const streams_import_apply_row_t *row = &apply_report.rows[i];
            cJSON *item = cJSON_CreateObject();
            cJSON_AddNumberToObject(item, "row", row->row);
            cJSON_AddStringToObject(item, "name", row->name);
            cJSON_AddStringToObject(item, "status", row->status);
            cJSON_AddStringToObject(item, "message", row->message);
            cJSON_AddItemToArray(rows_json, item);
        }

        char *json = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        streams_import_apply_report_free(&apply_report);

        if (!json) {
            http_response_set_json_error(res, 500, "Failed to serialize import report");
            return;
        }
        int rc = http_response_set_body(res, json);
        free(json);
        if (rc != 0) {
            http_response_set_json_error(res, 500, "Failed to build response");
            return;
        }
        res->status_code = 200;
        safe_strcpy(res->content_type, "application/json", sizeof(res->content_type), 0);
        http_response_add_header(res, "Cache-Control", "no-store");
        http_response_add_cors_headers(res);
        return;
    }

    streams_import_report_t report;
    char err[512];
    if (streams_import_validate_buffer((const char *)req->body, req->body_len,
                                       &report, err, sizeof(err)) != 0) {
        http_response_set_json_error(res, 400, err);
        return;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "dry_run", true);
    cJSON *summary = cJSON_AddObjectToObject(root, "summary");
    cJSON_AddNumberToObject(summary, "rows", (double)report.count);
    cJSON_AddNumberToObject(summary, "ok", (double)report.ok_count);
    cJSON_AddNumberToObject(summary, "identical", (double)report.identical_count);
    cJSON_AddNumberToObject(summary, "changed", (double)report.changed_count);
    cJSON_AddNumberToObject(summary, "error", (double)report.error_count);
    cJSON *rows = cJSON_AddArrayToObject(root, "rows");
    for (size_t i = 0; i < report.count; i++) {
        const streams_import_row_t *row = &report.rows[i];
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "row", row->row);
        cJSON_AddStringToObject(item, "name", row->name);
        cJSON_AddStringToObject(item, "status", row->status);
        add_messages_array(item, row->messages);
        cJSON_AddItemToArray(rows, item);
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    streams_import_report_free(&report);

    if (!json) {
        http_response_set_json_error(res, 500, "Failed to serialize import report");
        return;
    }
    int rc = http_response_set_body(res, json);
    free(json);
    if (rc != 0) {
        http_response_set_json_error(res, 500, "Failed to build response");
        return;
    }
    res->status_code = 200;
    safe_strcpy(res->content_type, "application/json", sizeof(res->content_type), 0);
    http_response_add_header(res, "Cache-Control", "no-store");
    http_response_add_cors_headers(res);
}

void handle_get_streams_import_template(const http_request_t *req,
                                         http_response_t *res) {
    (void)req;
    /* Authorization is intentionally aligned with handle_post_streams_import:
     * downloading the template requires the same camera-configure permission. */
    if (!httpd_authorize_global_action(req, res, AUTHZ_CAMERA_CONFIGURE)) {
        return;
    }

    const char *template_text = streams_import_template();
    if (http_response_set_body(res, template_text) != 0) {
        http_response_set_json_error(res, 500, "Failed to build response");
        return;
    }
    res->status_code = 200;
    safe_strcpy(res->content_type, "text/csv; charset=utf-8",
                sizeof(res->content_type), 0);
    http_response_add_header(res, "Content-Disposition",
                             "attachment; filename=lightnvr-cameras-template.csv");
    http_response_add_cors_headers(res);
}
