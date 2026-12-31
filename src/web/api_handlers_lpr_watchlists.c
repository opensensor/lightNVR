/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/*
 * Protected LPR watchlist API (v1: alert-only; nothing is blocked).
 *
 * Plates are accepted only in POST bodies, canonicalized and stored as
 * HMAC blind index + AES-256-GCM ciphertext (see db_lpr_watchlists.c).
 * Responses and audit trail carry only the fingerprint (HMAC hex) — never
 * the plate. Authorization: same action as the protected LPR search
 * (AUTHZ_LPR_READ); watchlists are fleet-global so no camera scope is used.
 */

#define _POSIX_C_SOURCE 200809L

#include "web/api_handlers_lpr_watchlists.h"

#include <cjson/cJSON.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/authorization.h"
#include "database/db_lpr_watchlists.h"
#include "utils/lpr_crypto.h"
#include "utils/strings.h"
#include "utils/uuid.h"
#include "web/audit_log.h"
#include "web/httpd_utils.h"

#define LPR_WATCHLIST_BODY_MAX 4096

static void audit_watchlist(const http_request_t *req, const user_t *user,
                            const char *action, const char *operation,
                            const char *target_type, const char *target_uuid,
                            const char *outcome, const cJSON *context) {
    audit_log_operation(req, user, action, target_type, target_uuid,
                        operation, outcome, context);
}

static bool authorize(const http_request_t *req, http_response_t *res,
                      user_t *user, authorization_evaluation_t *evaluation) {
    /* Fleet-global resource: no camera scope. Same action as the LPR
     * protected search (lpr.read). */
    return httpd_authorize_action(req, res, AUTHZ_LPR_READ, NULL, user,
                                  evaluation) != 0;
}

typedef enum {
    WATCHLIST_PATH_INVALID = 0,
    WATCHLIST_PATH_LIST,   /* /api/lpr/watchlists/<uuid> */
    WATCHLIST_PATH_ENTRIES,/* /api/lpr/watchlists/<uuid>/entries */
    WATCHLIST_PATH_ENTRY   /* /api/lpr/watchlists/<uuid>/entries/<uuid> */
} watchlist_path_kind_t;

static watchlist_path_kind_t parse_watchlist_path(
    const char *path, char list_uuid[LPR_WATCHLIST_UUID_SIZE],
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE]) {
    const char *prefix = "/api/lpr/watchlists/";
    size_t prefix_len = strlen(prefix);
    if (!path || strncmp(path, prefix, prefix_len) != 0)
        return WATCHLIST_PATH_INVALID;
    const char *rest = path + prefix_len;
    const char *slash = strchr(rest, '/');
    size_t list_len = slash ? (size_t)(slash - rest) : strlen(rest);
    if (list_len != LPR_WATCHLIST_UUID_SIZE - 1)
        return WATCHLIST_PATH_INVALID;
    memcpy(list_uuid, rest, list_len);
    list_uuid[list_len] = '\0';
    if (!lightnvr_uuid_is_valid(list_uuid))
        return WATCHLIST_PATH_INVALID;
    if (entry_uuid) entry_uuid[0] = '\0';
    if (!slash) return WATCHLIST_PATH_LIST;

    const char *entries = "/entries";
    size_t entries_len = strlen(entries);
    if (strncmp(slash, entries, entries_len) != 0)
        return WATCHLIST_PATH_INVALID;
    const char *tail = slash + entries_len;
    if (*tail == '\0') return WATCHLIST_PATH_ENTRIES;
    if (*tail != '/') return WATCHLIST_PATH_INVALID;
    const char *entry = tail + 1;
    if (strlen(entry) != LPR_WATCHLIST_UUID_SIZE - 1)
        return WATCHLIST_PATH_INVALID;
    if (entry_uuid) {
        memcpy(entry_uuid, entry, LPR_WATCHLIST_UUID_SIZE);
        entry_uuid[LPR_WATCHLIST_UUID_SIZE - 1] = '\0';
        if (!lightnvr_uuid_is_valid(entry_uuid))
            return WATCHLIST_PATH_INVALID;
    }
    return WATCHLIST_PATH_ENTRY;
}

static cJSON *read_body(const http_request_t *req) {
    char body[LPR_WATCHLIST_BODY_MAX];
    if (!req ||
        http_request_get_body_str(req, body, sizeof(body)) != 0) {
        return NULL;
    }
    return cJSON_Parse(body);
}

void handle_get_lpr_watchlists(const http_request_t *req, http_response_t *res) {
    if (!req || !res) return;
    user_t user;
    authorization_evaluation_t evaluation;
    if (!authorize(req, res, &user, &evaluation)) return;

    lpr_watchlist_t lists[64];
    size_t count = 0;
    if (db_lpr_watchlists_list(lists, sizeof(lists) / sizeof(lists[0]),
                               &count) != 0) {
        http_response_set_json_error(res, 500, "Failed to list watchlists");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *array = cJSON_AddArrayToObject(root, "watchlists");
    if (!root || !array) {
        cJSON_Delete(root);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    for (size_t i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item) continue;
        cJSON_AddStringToObject(item, "uuid", lists[i].uuid);
        cJSON_AddStringToObject(item, "name", lists[i].name);
        cJSON_AddStringToObject(item, "kind", lists[i].kind);
        if (lists[i].created_by[0])
            cJSON_AddStringToObject(item, "created_by", lists[i].created_by);
        else
            cJSON_AddNullToObject(item, "created_by");
        cJSON_AddNumberToObject(item, "created_at", (double)lists[i].created_at);
        cJSON_AddNumberToObject(item, "entry_count", (double)lists[i].entry_count);
        cJSON_AddItemToArray(array, item);
    }
    cJSON_AddNumberToObject(root, "count", (double)count);
    char *encoded = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!encoded) {
        http_response_set_json_error(res, 500, "Failed to serialize response");
        return;
    }
    http_response_set_json(res, 200, encoded);
    free(encoded);
}

void handle_post_lpr_watchlists(const http_request_t *req, http_response_t *res) {
    if (!req || !res) return;
    user_t user;
    authorization_evaluation_t evaluation;
    if (!authorize(req, res, &user, &evaluation)) return;

    cJSON *body = read_body(req);
    if (!body) {
        http_response_set_json_error(res, 400, "Invalid JSON body");
        return;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(body, "name");
    const cJSON *kind = cJSON_GetObjectItemCaseSensitive(body, "kind");
    bool valid = cJSON_IsString(name) && name->valuestring &&
                 name->valuestring[0] != '\0' &&
                 strlen(name->valuestring) <= LPR_WATCHLIST_NAME_MAX &&
                 cJSON_IsString(kind) && kind->valuestring &&
                 (strcmp(kind->valuestring, "allow") == 0 ||
                  strcmp(kind->valuestring, "deny") == 0);
    if (!valid) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400,
                                     "name (1-128 chars) and kind (allow|deny) are required");
        return;
    }
    char uuid[LPR_WATCHLIST_UUID_SIZE];
    if (db_lpr_watchlist_create(name->valuestring, kind->valuestring,
                                user.username, uuid) != 0) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 500, "Failed to create watchlist");
        return;
    }
    cJSON *context = cJSON_CreateObject();
    if (context) cJSON_AddStringToObject(context, "kind", kind->valuestring);
    audit_watchlist(req, &user, "lpr.watchlist.create", "create",
                    "lpr_watchlist", uuid, "success", context);
    cJSON_Delete(context);

    lpr_watchlist_t created;
    memset(&created, 0, sizeof(created));
    if (db_lpr_watchlist_get(uuid, &created) != 0) {
        memset(&created, 0, sizeof(created));
        snprintf(created.uuid, sizeof(created.uuid), "%s", uuid);
        snprintf(created.name, sizeof(created.name), "%s", name->valuestring);
        snprintf(created.kind, sizeof(created.kind), "%s", kind->valuestring);
    }
    cJSON *response = cJSON_CreateObject();
    cJSON_AddStringToObject(response, "uuid", created.uuid);
    cJSON_AddStringToObject(response, "name", created.name);
    cJSON_AddStringToObject(response, "kind", created.kind);
    cJSON_AddNumberToObject(response, "created_at", (double)created.created_at);
    cJSON_AddNumberToObject(response, "entry_count", (double)created.entry_count);
    cJSON_Delete(body);
    char *encoded = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);
    if (!encoded) {
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    http_response_set_json(res, 201, encoded);
    free(encoded);
}

void handle_delete_lpr_watchlist(const http_request_t *req, http_response_t *res) {
    if (!req || !res) return;
    user_t user;
    authorization_evaluation_t evaluation;
    if (!authorize(req, res, &user, &evaluation)) return;

    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    if (parse_watchlist_path(req->path, list_uuid, entry_uuid) !=
        WATCHLIST_PATH_LIST) {
        http_response_set_json_error(res, 400, "Invalid watchlist path");
        return;
    }

    lpr_watchlist_t existing;
    memset(&existing, 0, sizeof(existing));
    bool found = db_lpr_watchlist_get(list_uuid, &existing) == 0;
    int result = db_lpr_watchlist_delete(list_uuid);
    cJSON *context = cJSON_CreateObject();
    if (existing.kind[0])
        cJSON_AddStringToObject(context, "kind", existing.kind);
    audit_watchlist(req, &user, "lpr.watchlist.delete", "delete",
                    "lpr_watchlist", list_uuid,
                    result == 0 ? "success" : "failure", context);
    cJSON_Delete(context);
    (void)found;

    if (result == 1) {
        http_response_set_json_error(res, 404, "Watchlist not found");
        return;
    }
    if (result != 0) {
        http_response_set_json_error(res, 500, "Failed to delete watchlist");
        return;
    }
    http_response_set_json(res, 200, "{\"deleted\":true}");
}

void handle_post_lpr_watchlist_entry(const http_request_t *req,
                                      http_response_t *res) {
    if (!req || !res) return;
    user_t user;
    authorization_evaluation_t evaluation;
    if (!authorize(req, res, &user, &evaluation)) return;

    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    if (parse_watchlist_path(req->path, list_uuid, entry_uuid) !=
        WATCHLIST_PATH_ENTRIES) {
        http_response_set_json_error(res, 400, "Invalid watchlist entries path");
        return;
    }

    cJSON *body = read_body(req);
    if (!body) {
        http_response_set_json_error(res, 400, "Invalid JSON body");
        return;
    }
    const cJSON *plate = cJSON_GetObjectItemCaseSensitive(body, "plate");
    const cJSON *label = cJSON_GetObjectItemCaseSensitive(body, "label");
    bool valid = cJSON_IsString(plate) && plate->valuestring &&
                 plate->valuestring[0] != '\0' &&
                 strlen(plate->valuestring) < 128 &&
                 (!label || (cJSON_IsString(label) &&
                             strlen(label->valuestring) <=
                                 LPR_WATCHLIST_LABEL_MAX));
    if (!valid) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400,
                                     "plate (non-empty) and optional label are required");
        return;
    }
    char label_copy[LPR_WATCHLIST_LABEL_MAX + 1];
    label_copy[0] = '\0';
    if (cJSON_IsString(label) && label->valuestring)
        snprintf(label_copy, sizeof(label_copy), "%s", label->valuestring);
    char plate_copy[128];
    snprintf(plate_copy, sizeof(plate_copy), "%s", plate->valuestring);
    cJSON_Delete(body);

    char new_entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    char fingerprint[LPR_FINGERPRINT_HEX_SIZE];
    int result = db_lpr_watchlist_entry_add(
        list_uuid, plate_copy,
        label_copy[0] ? label_copy : NULL,
        new_entry_uuid, fingerprint);

    if (result == 1) {
        http_response_set_json_error(res, 404, "Watchlist not found");
        return;
    }
    if (result == 2) {
        http_response_set_json_error(res, 409, "Plate already on list");
        return;
    }
    if (result != 0) {
        http_response_set_json_error(res, 400, "Invalid plate");
        return;
    }

    cJSON *context = cJSON_CreateObject();
    if (context) {
        cJSON_AddStringToObject(context, "list_uuid", list_uuid);
        cJSON_AddStringToObject(context, "fingerprint", fingerprint);
    }
    audit_watchlist(req, &user, "lpr.watchlist.entry_add", "entry_add",
                    "lpr_watchlist_entry", new_entry_uuid, "success", context);
    cJSON_Delete(context);

    cJSON *response = cJSON_CreateObject();
    cJSON_AddStringToObject(response, "uuid", new_entry_uuid);
    cJSON_AddStringToObject(response, "list_uuid", list_uuid);
    cJSON_AddStringToObject(response, "fingerprint", fingerprint);
    if (label_copy[0])
        cJSON_AddStringToObject(response, "label", label_copy);
    else
        cJSON_AddNullToObject(response, "label");
    char *encoded = cJSON_PrintUnformatted(response);
    cJSON_Delete(response);
    if (!encoded) {
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    http_response_set_json(res, 201, encoded);
    free(encoded);
}

void handle_delete_lpr_watchlist_entry(const http_request_t *req,
                                        http_response_t *res) {
    if (!req || !res) return;
    user_t user;
    authorization_evaluation_t evaluation;
    if (!authorize(req, res, &user, &evaluation)) return;

    char list_uuid[LPR_WATCHLIST_UUID_SIZE];
    char entry_uuid[LPR_WATCHLIST_UUID_SIZE];
    if (parse_watchlist_path(req->path, list_uuid, entry_uuid) !=
        WATCHLIST_PATH_ENTRY) {
        http_response_set_json_error(res, 400, "Invalid watchlist entry path");
        return;
    }

    char fingerprint[LPR_FINGERPRINT_HEX_SIZE] = {0};
    int result = db_lpr_watchlist_entry_remove(list_uuid, entry_uuid,
                                                fingerprint);
    cJSON *context = cJSON_CreateObject();
    if (context) {
        cJSON_AddStringToObject(context, "list_uuid", list_uuid);
        if (fingerprint[0])
            cJSON_AddStringToObject(context, "fingerprint", fingerprint);
    }
    audit_watchlist(req, &user, "lpr.watchlist.entry_remove", "entry_remove",
                    "lpr_watchlist_entry", entry_uuid,
                    result == 0 ? "success" : "failure", context);
    cJSON_Delete(context);

    if (result == 1) {
        http_response_set_json_error(res, 404, "Watchlist entry not found");
        return;
    }
    if (result != 0) {
        http_response_set_json_error(res, 500, "Failed to remove watchlist entry");
        return;
    }
    http_response_set_json(res, 200, "{\"deleted\":true}");
}
