/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_streams_export.h
 * @brief CSV camera export: GET /api/streams/export.
 *
 * Emits the same column layout as the import template
 * (name,url,sub_stream_url,detection_url,onvif_username,onvif_password,enabled)
 * so the exported file round-trips through the importer.
 *
 * By default the credential columns (onvif_username, onvif_password) are
 * empty. Passing ?include_credentials=1 additionally requires the
 * AUTHZ_SYSTEM_ADMIN grant (403 otherwise) and fills the onvif_username as
 * stored and the onvif_password as follows:
 *   - plaintext stored value  -> exported as-is
 *   - "enc:v1:" ciphertext    -> decrypted on the fly when the secrets key is
 *                                available (AAD "streams.onvif_password")
 *   - otherwise               -> exported empty and the output carries a
 *                                "# credentials_omitted: key unavailable"
 *                                comment line before the header
 *
 * Every response is audited as "stream.export" with details
 * {"count": N, "include_credentials": bool}; secret material is never logged.
 *
 * The optional ?names=a,b,c query parameter filters the export to the named
 * cameras.
 */

#ifndef API_HANDLERS_STREAMS_EXPORT_H
#define API_HANDLERS_STREAMS_EXPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include "core/config.h"
#include "web/request_response.h"

#define STREAMS_EXPORT_PASSWORD_DECRYPT_MAX 256

/**
 * Build the CSV export into a heap-allocated, NUL-terminated buffer.
 *
 * @param streams                stream array to export (not NULL)
 * @param count                  number of entries in streams
 * @param include_credentials    fill credential columns when true
 * @param names_filter           comma-separated camera names, or NULL/"" for
 *                               all streams
 * @param out_csv                receives malloc'd buffer (caller frees)
 * @param out_len                receives buffer length (excluding NUL), may be NULL
 * @param out_row_count          receives number of exported rows, may be NULL
 * @param out_credentials_omitted set to true when at least one stored
 *                               enc:v1: password could not be decrypted
 * @return 0 on success, -1 on allocation failure
 */
int streams_export_build_csv(const stream_config_t *streams, int count,
                             bool include_credentials,
                             const char *names_filter,
                             char **out_csv, size_t *out_len,
                             int *out_row_count,
                             bool *out_credentials_omitted);

/* HTTP handler (registered in libuv_api_handlers.c). */
void handle_get_streams_export(const http_request_t *req,
                               http_response_t *res);

#endif /* API_HANDLERS_STREAMS_EXPORT_H */
