/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/**
 * @file api_handlers_setup.c
 * @brief Setup wizard API handlers: GET/POST /api/setup/status
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <pthread.h>
#include <time.h>

#include "web/api_handlers_setup.h"
#include "web/request_response.h"
#include "web/http_server.h"
#include "web/httpd_utils.h"
#include "web/audit_log.h"
#include "database/db_system_settings.h"
#include "database/db_auth.h"
#include "utils/setup_token.h"
#define LOG_COMPONENT "SetupAPI"
#include "core/logger.h"
#include "web/api_timing.h"
#include "cjson/cJSON.h"
#include "core/config.h"

#define SETUP_DENIAL_WINDOW_SECONDS 60
#define SETUP_DENIAL_WINDOW_MAX 10

/* The setup endpoint is reachable without credentials. A 256-bit token cannot
 * be guessed, but every denial writes a log line and an audit row, so record
 * only the first few per window to keep a scanner from filling the disk. The
 * response is unchanged and a valid token is never throttled. */
static void record_setup_denial(const http_request_t *req, const char *reason) {
    static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    static time_t window_start = 0;
    static unsigned int denials = 0;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    unsigned int suppressed = 0;
    pthread_mutex_lock(&mutex);
    if (denials == 0 || now.tv_sec - window_start >= SETUP_DENIAL_WINDOW_SECONDS) {
        if (denials > SETUP_DENIAL_WINDOW_MAX) suppressed = denials - SETUP_DENIAL_WINDOW_MAX;
        window_start = now.tv_sec;
        denials = 0;
    }
    bool record = ++denials <= SETUP_DENIAL_WINDOW_MAX;
    pthread_mutex_unlock(&mutex);

    if (suppressed) log_warn("Setup: %u further denied attempts were not recorded", suppressed);
    if (!record) return;
    log_warn("Setup rejected: %s", reason);
    audit_log_operation(req, NULL, "system.admin", "system", NULL,
                        "setup.complete", "denied", NULL);
}

/**
 * GET /api/setup/status
 * No authentication guard – needed so the wizard can show before auth is configured.
 */
void handle_get_setup_status(const http_request_t *req, http_response_t *res) {
    bool complete = false;
    long long completed_at = 0;
    api_phase_timer_t phase = api_phase_begin(req, "setup status database read");
    int result = db_get_setup_status(&complete, &completed_at);
    api_phase_end(&phase);
    if (result != 0) {
        http_response_set_json_error(res, 503, "Setup status temporarily unavailable");
        return;
    }

    cJSON *obj = cJSON_CreateObject();
    if (!obj) {
        http_response_set_json_error(res, 500, "Failed to allocate JSON");
        return;
    }

    /* complete=false + token required: fresh install.
     * complete=true  + token required: accounts exist but no administrator. */
    if (httpd_setup_required()) {
        if (db_auth_users_exist_cached() < 0) {
            cJSON_Delete(obj);
            http_response_set_json_error(res, 503, "Setup status temporarily unavailable");
            return;
        }
        complete = false;
    }
    cJSON_AddBoolToObject(obj, "complete", complete);
    cJSON_AddNumberToObject(obj, "setup_completed_at", (double)completed_at);
    cJSON_AddBoolToObject(obj, "setup_token_required",
                          g_config.web_auth_enabled && !g_config.demo_mode &&
                          setup_token_active());

    char *json_str = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (!json_str) {
        http_response_set_json_error(res, 500, "Failed to serialise JSON");
        return;
    }

    http_response_set_json(res, 200, json_str);
    free(json_str);
}

/**
 * POST /api/setup/status (alias) and POST /api/setup/complete (canonical)
 *
 * Fresh install (token pending): the body must carry the one-time token and
 * an operator-chosen password; this creates the admin account, marks setup
 * complete, burns the token, and writes an audit entry.
 *
 * Body: { "token": "<64 hex chars>", "password": "<operator password>",
 *         "complete": true }
 *
 * Legacy path (existing or configured-password installs):
 *   { "complete": true }  → mark setup done (default)
 *   { "complete": false } → reset wizard so it shows again
 */
void handle_post_setup_complete(const http_request_t *req, http_response_t *res) {
    bool was_complete = db_is_setup_complete();

    /* Parse the optional JSON body once, up front. */
    char token[SETUP_TOKEN_STRING_SIZE] = {0};
    char password[64] = {0};
    bool have_token = false, have_password = false;
    bool mark_complete = true;
    if (req->body && req->body_len > 0) {
        cJSON *body = cJSON_ParseWithLength(req->body, req->body_len);
        if (body) {
            cJSON *token_j = cJSON_GetObjectItem(body, "token");
            if (cJSON_IsString(token_j)) {
                have_token = true;
                if (strlen(token_j->valuestring) == SETUP_TOKEN_HEX_LEN)
                    memcpy(token, token_j->valuestring, sizeof(token));
            }
            cJSON *password_j = cJSON_GetObjectItem(body, "password");
            if (cJSON_IsString(password_j) && strlen(password_j->valuestring) < sizeof(password)) {
                strncpy(password, password_j->valuestring, sizeof(password) - 1);
                have_password = password[0] != '\0';
            }
            cJSON *complete_j = cJSON_GetObjectItem(body, "complete");
            if (cJSON_IsBool(complete_j)) mark_complete = cJSON_IsTrue(complete_j);
            cJSON_Delete(body);
        }
    }

    /* ---- Token flow (fresh install or administrator recovery) ----
     * Setup is optional when web auth is disabled or in demo mode, so those
     * installs may still finish the wizard without presenting the token. */
    bool token_optional = !g_config.web_auth_enabled || g_config.demo_mode;
    if (setup_token_active() && (have_token || !token_optional)) {
        if (!mark_complete) {
            http_response_set_json_error(res, 400,
                "Setup cannot be reset while a setup token is pending");
            return;
        }
        if (!have_token || !setup_token_check(token)) {
            record_setup_denial(req, "invalid setup token presented");
            http_response_set_json_error(res, 403, "Invalid setup token");
            return;
        }
        if (!have_password || strlen(password) < 8) {
            http_response_set_json_error(res, 400,
                "Administrator password must be 8 to 63 bytes");
            return;
        }
        if (db_auth_password_is_common(password)) {
            http_response_set_json_error(res, 400,
                "Administrator password is too common");
            return;
        }

        int64_t admin_id = 0;
        int result = db_auth_complete_setup(token, password, &admin_id);
        if (result != 0) {
            http_response_set_json_error(res, result == 1 ? 403 : 500,
                result == 1 ? "Invalid setup token" : "Failed to complete setup");
            return;
        }

        user_t admin;
        memset(&admin, 0, sizeof(admin));
        user_t *audit_user = (db_auth_get_user_by_id(admin_id, &admin) == 0)
                                 ? &admin : NULL;
        audit_log_operation(req, audit_user, "system.admin", "system", NULL,
                            "setup.complete", "success", NULL);

        cJSON *obj = cJSON_CreateObject();
        if (!obj) {
            http_response_set_json_error(res, 500, "Failed to allocate JSON");
            return;
        }
        cJSON_AddBoolToObject(obj, "success", true);
        char *json_str = cJSON_PrintUnformatted(obj);
        cJSON_Delete(obj);
        if (!json_str) {
            http_response_set_json_error(res, 500, "Failed to serialise JSON");
            return;
        }
        http_response_set_json(res, 200, json_str);
        free(json_str);
        return;
    }

    /* A token was presented but none is pending (already consumed, or
     * issued before a restart and now invalid). Reject rather than fall
     * back to the legacy path. */
    if (have_token) {
        record_setup_denial(req, "presented token is not valid (consumed or invalid)");
        http_response_set_json_error(res, 403,
            "Setup token is invalid or has already been used");
        return;
    }

    /* Fail closed: no setup token pending and no users exist means the
     * bootstrap could not issue a token (e.g. RNG failure). Refuse to mark
     * setup complete rather than open a credentialed or open instance. */
    if (!was_complete && httpd_setup_required()) {
        log_error("handle_post_setup_complete: setup pending but no token was issued");
        http_response_set_json_error(res, 503,
            "Setup is unavailable: no setup token was issued. Restart the service.");
        return;
    }

    /* ---- Legacy path (existing installs / configured-password installs) ---- */
    user_t user;
    memset(&user, 0, sizeof(user));
    if (was_complete) {
        authorization_evaluation_t evaluation;
        if (!httpd_authorize_action(req, res, AUTHZ_SYSTEM_ADMIN, NULL,
                                    &user, &evaluation)) return;
    }

    int rc;
    if (mark_complete) {
        rc = db_mark_setup_complete();
    } else {
        rc = db_set_system_setting("setup_complete", "0");
        if (rc == 0) log_info("Setup wizard reset — will show on next page load");
    }

    if (rc != 0) {
        if (was_complete) {
            audit_log_operation(req, &user, "system.admin", "system", NULL,
                                mark_complete ? "setup.complete" : "setup.reset",
                                "error", NULL);
        }
        log_error("handle_post_setup_complete: failed to persist setup state");
        http_response_set_json_error(res, 500, "Failed to save setup state");
        return;
    }

    if (was_complete) {
        audit_log_operation(req, &user, "system.admin", "system", NULL,
                            mark_complete ? "setup.complete" : "setup.reset",
                            "success", NULL);
    }

    cJSON *obj = cJSON_CreateObject();
    if (!obj) {
        http_response_set_json_error(res, 500, "Failed to allocate JSON");
        return;
    }
    cJSON_AddBoolToObject(obj, "success", true);

    char *json_str = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (!json_str) {
        http_response_set_json_error(res, 500, "Failed to serialise JSON");
        return;
    }

    http_response_set_json(res, 200, json_str);
    free(json_str);
}
