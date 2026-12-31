/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_streams_export.c
 * @brief GET /api/streams/export — CSV export of camera configuration.
 *
 * Credential columns are empty unless ?include_credentials=1 is passed by an
 * AUTHZ_SYSTEM_ADMIN principal. Default exports never contain secrets.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>

#include "web/api_handlers_streams_export.h"
#include "web/httpd_utils.h"
#include "web/request_response.h"
#include "web/audit_log.h"
#include "utils/csv_parse.h"
#include "utils/secrets_crypto.h"
#include "utils/strings.h"
#include "core/authorization.h"
#include "core/config.h"
#include "core/url_utils.h"
#include "database/db_streams.h"
#include "core/logger.h"

#define LOG_COMPONENT "StreamsExport"

#include <cjson/cJSON.h>

#define EXPORT_NAMES_MAX 4096
#define EXPORT_AAD_STREAMS_ONVIF_PASSWORD "streams.onvif_password"

static bool names_filter_matches(const char *names_filter, const char *name) {
    if (!names_filter || !*names_filter) return true; /* no filter */
    const char *cursor = names_filter;
    while (*cursor) {
        const char *comma = strchr(cursor, ',');
        size_t len = comma ? (size_t)(comma - cursor) : strlen(cursor);
        /* Trim leading/trailing spaces and tabs around the token. */
        size_t start = 0, end = len;
        while (start < end && (cursor[start] == ' ' || cursor[start] == '\t')) start++;
        while (end > start && (cursor[end - 1] == ' ' || cursor[end - 1] == '\t')) end--;
        if (end > start && strlen(name) == end - start &&
            strncmp(name, cursor + start, end - start) == 0) {
            return true;
        }
        if (!comma) break;
        cursor = comma + 1;
    }
    return false;
}

static const char *export_password(const stream_config_t *stream,
                                   char *plain_out, size_t plain_size,
                                   bool *credentials_omitted) {
    const char *stored = stream->onvif_password;
    if (stored[0] == '\0') return "";
    if (!secrets_is_encrypted(stored)) return stored;
    if (secrets_crypto_available() &&
        secrets_decrypt_string(plain_out, plain_size, stored,
                               EXPORT_AAD_STREAMS_ONVIF_PASSWORD) == 0) {
        return plain_out;
    }
    *credentials_omitted = true;
    return "";
}

/* Fields stored enc:v1: cannot be rendered into plaintext export cells when
 * the key is missing/wrong; emit an empty cell rather than ciphertext. */
static const char *export_decrypt_or_empty(const char *stored,
                                           char *plain_out, size_t plain_size,
                                           const char *aad) {
    if (!stored || stored[0] == '\0') return "";
    if (!secrets_is_encrypted(stored)) return stored;
    if (secrets_decrypt_string(plain_out, plain_size, stored, aad) == 0) {
        return plain_out;
    }
    plain_out[0] = '\0';
    return plain_out;
}

// Strip URL userinfo and private query/fragment options as well as ONVIF fields.
static const char *export_public_url(const char *url, char *out, size_t size) {
    if (!*url || !strstr(url, "://") || url_redact_for_logging(url, out, size) != 0 ||
        !strstr(out, "://") || strchr(out, '@')) return "";
    return out;
}

int streams_export_build_csv(const stream_config_t *streams, int count,
                             bool include_credentials,
                             const char *names_filter,
                             char **out_csv, size_t *out_len,
                             int *out_row_count,
                             bool *out_credentials_omitted) {
    if (out_csv) *out_csv = NULL;
    if (out_len) *out_len = 0;
    if (out_row_count) *out_row_count = 0;
    if (out_credentials_omitted) *out_credentials_omitted = false;
    if (!streams && count > 0) return -1;
    if (!out_csv) return -1;

    char *body = NULL;
    size_t body_size = 0;
    FILE *rows = open_memstream(&body, &body_size);
    if (!rows) return -1;

    bool omitted = false;
    int row_count = 0;

    /* Header row: identical layout to the import template. */
    fputs("name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled\n",
          rows);

    for (int i = 0; i < count; i++) {
        const stream_config_t *s = &streams[i];
        if (!names_filter_matches(names_filter, s->name)) continue;

        char plain[STREAMS_EXPORT_PASSWORD_DECRYPT_MAX];
        char plain_url[MAX_URL_LENGTH + 16];
        char plain_sub[MAX_URL_LENGTH + 16];
        char plain_det[MAX_URL_LENGTH + 16];
        plain[0] = '\0';
        plain_url[0] = '\0';
        plain_sub[0] = '\0';
        plain_det[0] = '\0';
        const char *cell_url = export_decrypt_or_empty(s->url, plain_url, sizeof(plain_url), "streams.url");
        const char *cell_sub = export_decrypt_or_empty(s->sub_stream_url, plain_sub, sizeof(plain_sub), "streams.sub_stream_url");
        const char *cell_det = export_decrypt_or_empty(s->detection_url, plain_det, sizeof(plain_det), "streams.detection_url");
        char public_url[MAX_URL_LENGTH + 16], public_sub[MAX_URL_LENGTH + 16];
        char public_det[MAX_URL_LENGTH + 16];
        if (!include_credentials) {
            cell_url = export_public_url(cell_url, public_url, sizeof(public_url));
            cell_sub = export_public_url(cell_sub, public_sub, sizeof(public_sub));
            cell_det = export_public_url(cell_det, public_det, sizeof(public_det));
        }
        const char *username = "";
        const char *password = "";
        if (include_credentials) {
            username = s->onvif_username;
            password = export_password(s, plain, sizeof(plain), &omitted);
        }

        const char *cells[7] = {
            s->name,
            cell_url,
            cell_sub,
            cell_det,
            username,
            password,
            s->enabled ? "1" : "0",
        };
        csv_write_row(rows, cells, sizeof(cells) / sizeof(cells[0]));
        row_count++;
        memset(plain, 0, sizeof(plain));
    }

    if (fclose(rows) != 0 || !body) {
        free(body);
        return -1;
    }

    /* If any stored credential could not be decrypted, prepend a comment
     * line so the omission is visible but the file still parses as CSV
     * (the importer skips '#' lines). */
    if (omitted) {
        const char *note = "# credentials_omitted: key unavailable\n";
        size_t note_len = strlen(note);
        char *with_note = malloc(note_len + body_size + 1);
        if (!with_note) {
            free(body);
            return -1;
        }
        memcpy(with_note, note, note_len);
        memcpy(with_note + note_len, body, body_size + 1);
        free(body);
        body = with_note;
        body_size += note_len;
    }

    *out_csv = body;
    if (out_len) *out_len = body_size;
    if (out_row_count) *out_row_count = row_count;
    if (out_credentials_omitted) *out_credentials_omitted = omitted;
    return 0;
}

void handle_get_streams_export(const http_request_t *req, http_response_t *res) {
    /* Baseline: same grant as the import endpoints (camera.configure). */
    user_t user;
    authorization_evaluation_t evaluation;
    if (!httpd_authorize_action(req, res, AUTHZ_CAMERA_CONFIGURE, NULL,
                                &user, &evaluation)) {
        return;
    }

    char cred_param[16] = {0};
    int cred_rc = http_request_get_query_param(req, "include_credentials",
                                               cred_param, sizeof(cred_param));
    bool include_credentials = cred_rc > 0 &&
        (strcmp(cred_param, "1") == 0 || strcasecmp(cred_param, "true") == 0);

    if (include_credentials) {
        /* Additional gate: only AUTHZ_SYSTEM_ADMIN may see secrets. */
        user_t admin_user;
        authorization_evaluation_t admin_eval;
        if (!httpd_authorize_action(req, res, AUTHZ_SYSTEM_ADMIN, NULL,
                                    &admin_user, &admin_eval)) {
            /* httpd_authorize_action already set 403; record the denial. */
            cJSON *denial = cJSON_CreateObject();
            if (denial) {
                cJSON_AddNumberToObject(denial, "count", 0);
                cJSON_AddBoolToObject(denial, "include_credentials", true);
            }
            audit_log_append(req, &user, "stream.export", "camera", NULL,
                             "denied", denial);
            cJSON_Delete(denial);
            return;
        }
    }

    char names_buf[EXPORT_NAMES_MAX];
    const char *names_filter = NULL;
    int names_rc = http_request_get_query_param(req, "names",
                                                names_buf, sizeof(names_buf));
    if (names_rc > 0 && names_buf[0] != '\0') {
        names_filter = names_buf;
    } else if (names_rc < 0 && req->query_string &&
               strstr(req->query_string, "names=") != NULL) {
        http_response_set_json_error(res, 400,
                                     "Invalid 'names' query parameter");
        return;
    }

    size_t max_streams = g_config.max_streams > 0
        ? (size_t)g_config.max_streams : 32;
    stream_config_t *streams = calloc(max_streams, sizeof(stream_config_t));
    if (!streams) {
        http_response_set_json_error(res, 500,
                                     "Failed to allocate export buffer");
        return;
    }
    int count = get_all_stream_configs_readonly(streams, (int)max_streams);
    if (count < 0) {
        free(streams);
        http_response_set_json_error(res, 500,
                                     "Failed to read stream configurations");
        return;
    }

    char *csv = NULL;
    size_t csv_len = 0;
    int row_count = 0;
    int rc = streams_export_build_csv(streams, count, include_credentials,
                                      names_filter, &csv, &csv_len,
                                      &row_count, NULL);
    free(streams);
    if (rc != 0) {
        http_response_set_json_error(res, 500, "Failed to build CSV export");
        return;
    }

    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddNumberToObject(details, "count", row_count);
        cJSON_AddBoolToObject(details, "include_credentials",
                              include_credentials);
    }
    audit_log_append(req, &user, "stream.export", "camera", NULL,
                     "success", details);
    cJSON_Delete(details);

    if (http_response_set_body(res, csv) != 0) {
        free(csv);
        http_response_set_json_error(res, 500, "Failed to build response");
        return;
    }
    free(csv);
    res->status_code = 200;
    safe_strcpy(res->content_type, "text/csv; charset=utf-8",
                sizeof(res->content_type), 0);
    http_response_add_header(res, "Content-Disposition",
                             "attachment; filename=\"lightnvr-cameras.csv\"");
    http_response_add_header(res, "Cache-Control", "no-store");
    http_response_add_cors_headers(res);
}
