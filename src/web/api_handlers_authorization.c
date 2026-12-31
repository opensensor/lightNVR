/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include <cjson/cJSON.h>
#include <ctype.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "core/authorization.h"
#include "database/db_auth.h"
#include "database/db_api_tokens.h"
#include "database/db_authz_groups.h"
#include "database/db_authorization.h"
#include "database/db_fleet_query.h"
#include "core/schedule_match.h"
#include "utils/memory.h"
#include "utils/strings.h"
#include "web/api_handlers_authorization.h"
#include "web/audit_log.h"
#include "web/httpd_utils.h"

static cJSON *action_to_json(const authorization_action_metadata_t *metadata) {
    cJSON *item = cJSON_CreateObject();
    if (!item) return NULL;
    cJSON_AddStringToObject(item, "key", metadata->key);
    cJSON_AddStringToObject(item, "category", metadata->category);
    cJSON_AddStringToObject(item, "description", metadata->description);
    cJSON_AddBoolToObject(item, "camera_scoped", metadata->camera_scoped);
    cJSON_AddBoolToObject(item, "destructive", metadata->destructive);
    /* Whether a request handler actually consults this action yet. Clients
     * must surface unenforced actions so an operator is not shown a boundary
     * that no endpoint applies. */
    cJSON_AddBoolToObject(item, "enforced", metadata->enforced);
    cJSON_AddNumberToObject(item, "mask_bit", (double)metadata->action);
    return item;
}

/*
 * The database mutation has already committed by the time these handlers log,
 * so only response assembly can still fail. Report the outcome the client
 * actually received instead of recording "success" alongside a 500.
 */
static const char *response_outcome(const http_response_t *res) {
    return res && res->status_code >= 200 && res->status_code < 300
        ? "success" : "error";
}

static void set_json_response(http_response_t *res, cJSON *json) {
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!body) {
        http_response_set_json_error(res, 500, "Failed to serialize response");
        return;
    }
    http_response_set_json(res, 200, body);
    free(body);
}

static void set_json_response_status(http_response_t *res, int status,
                                     cJSON *json) {
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!body) {
        http_response_set_json_error(res, 500, "Failed to serialize response");
        return;
    }
    http_response_set_json(res, status, body);
    free(body);
}

void handle_get_authorization_actions(const http_request_t *req,
                                      http_response_t *res) {
    user_t requester;
    authorization_evaluation_t requester_evaluation;
    if (!httpd_authorize_action(req, res, AUTHZ_USERS_MANAGE, NULL,
                                &requester, &requester_evaluation)) {
        return;
    }

    cJSON *response = cJSON_CreateObject();
    cJSON *actions = cJSON_CreateArray();
    if (!response || !actions) {
        cJSON_Delete(response);
        cJSON_Delete(actions);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    int count = 0;
    const authorization_action_metadata_t *catalog =
        authorization_action_catalog(&count);
    for (int i = 0; i < count; i++) {
        cJSON *item = action_to_json(&catalog[i]);
        if (!item) {
            cJSON_Delete(actions);
            cJSON_Delete(response);
            http_response_set_json_error(res, 500,
                                         "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(actions, item);
    }
    cJSON_AddItemToObject(response, "actions", actions);
    cJSON_AddNumberToObject(response, "count", count);
    set_json_response(res, response);
}

static fleet_camera_t *find_camera(fleet_camera_t *cameras, int count,
                                   const char *camera_uuid) {
    for (int i = 0; i < count; i++) {
        if (strcasecmp(cameras[i].camera_uuid, camera_uuid) == 0) {
            return &cameras[i];
        }
    }
    return NULL;
}

void handle_post_authorization_simulate(const http_request_t *req,
                                        http_response_t *res) {
    user_t requester;
    authorization_evaluation_t requester_evaluation;
    if (!httpd_authorize_action(req, res, AUTHZ_USERS_MANAGE, NULL,
                                &requester, &requester_evaluation)) {
        return;
    }

    cJSON *body = httpd_parse_json_body(req);
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400,
                                     "Request body must be a JSON object");
        return;
    }
    const cJSON *user_id = cJSON_GetObjectItemCaseSensitive(body, "user_id");
    const cJSON *action_key =
        cJSON_GetObjectItemCaseSensitive(body, "action");
    const cJSON *camera_uuid =
        cJSON_GetObjectItemCaseSensitive(body, "camera_uuid");
    if (!cJSON_IsNumber(user_id) || user_id->valuedouble != user_id->valueint ||
        user_id->valueint <= 0 || !cJSON_IsString(action_key) ||
        !action_key->valuestring) {
        cJSON_Delete(body);
        http_response_set_json_error(
            res, 400, "user_id and a valid action are required");
        return;
    }

    authorization_action_t action =
        authorization_action_from_key(action_key->valuestring);
    const authorization_action_metadata_t *metadata =
        authorization_action_metadata(action);
    if (!metadata) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Unknown authorization action");
        return;
    }
    if (metadata->camera_scoped &&
        (!cJSON_IsString(camera_uuid) || !camera_uuid->valuestring ||
         camera_uuid->valuestring[0] == '\0')) {
        cJSON_Delete(body);
        http_response_set_json_error(
            res, 400, "camera_uuid is required for this action");
        return;
    }
    if (!metadata->camera_scoped && camera_uuid) {
        cJSON_Delete(body);
        http_response_set_json_error(
            res, 400, "camera_uuid is not valid for this global action");
        return;
    }

    user_t user;
    if (db_auth_get_user_by_id((int64_t)user_id->valuedouble, &user) != 0) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 404, "User not found");
        return;
    }

    fleet_camera_t *cameras = NULL;
    fleet_camera_t *camera = NULL;
    int camera_count = 0;
    if (metadata->camera_scoped) {
        if (db_fleet_camera_load(&cameras, &camera_count) != 0) {
            cJSON_Delete(body);
            http_response_set_json_error(res, 500,
                                         "Failed to load camera inventory");
            return;
        }
        camera = find_camera(cameras, camera_count, camera_uuid->valuestring);
        if (!camera) {
            free(cameras);
            cJSON_Delete(body);
            http_response_set_json_error(res, 404, "Camera not found");
            return;
        }
        fleet_camera_enrich_runtime_health(camera, 1);
    }

    authorization_evaluation_t evaluation;
    int result = authorization_evaluate(&user, action, camera, &evaluation);
    cJSON_Delete(body);
    if (result != 0) {
        free(cameras);
        http_response_set_json_error(res, 500,
                                     "Authorization policy evaluation failed");
        return;
    }

    cJSON *response = cJSON_CreateObject();
    cJSON *principal = cJSON_CreateObject();
    cJSON *resource = metadata->camera_scoped ? cJSON_CreateObject() : NULL;
    if (!response || !principal || (metadata->camera_scoped && !resource)) {
        cJSON_Delete(response);
        cJSON_Delete(principal);
        cJSON_Delete(resource);
        free(cameras);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddBoolToObject(response, "allowed",
                          evaluation.decision == AUTHZ_DECISION_ALLOW);
    cJSON_AddStringToObject(response, "action", metadata->key);
    cJSON_AddStringToObject(response, "source",
                            authorization_decision_source_name(
                                evaluation.source));
    cJSON_AddNumberToObject(response, "policy_version",
                            (double)evaluation.policy_version);
    cJSON_AddStringToObject(response, "explanation",
                            evaluation.explanation);
    if (evaluation.grant_uuid[0]) {
        cJSON_AddStringToObject(response, "grant_uuid",
                                evaluation.grant_uuid);
    } else {
        cJSON_AddNullToObject(response, "grant_uuid");
    }
    if (evaluation.role_uuid[0]) {
        cJSON_AddStringToObject(response, "role_uuid",
                                evaluation.role_uuid);
    } else {
        cJSON_AddNullToObject(response, "role_uuid");
    }
    cJSON_AddStringToObject(response, "role", evaluation.role_name);
    cJSON_AddNumberToObject(principal, "id", (double)user.id);
    cJSON_AddStringToObject(principal, "username", user.username);
    cJSON_AddStringToObject(principal, "authorization_mode",
                            user.authorization_mode);
    cJSON_AddItemToObject(response, "principal", principal);
    if (resource) {
        cJSON_AddStringToObject(resource, "camera_uuid", camera->camera_uuid);
        cJSON_AddStringToObject(resource, "name", camera->name);
        cJSON_AddItemToObject(response, "resource", resource);
    } else {
        cJSON_AddNullToObject(response, "resource");
    }
    cJSON *audit_details = cJSON_CreateObject();
    if (audit_details) {
        cJSON_AddStringToObject(audit_details, "event_type",
                                "authorization.simulation");
        cJSON_AddNumberToObject(audit_details, "subject_user_id",
                                (double)user.id);
        cJSON_AddStringToObject(audit_details, "subject_username",
                                user.username);
        cJSON_AddStringToObject(audit_details, "simulated_action",
                                metadata->key);
        cJSON_AddBoolToObject(audit_details, "allowed",
                              evaluation.decision == AUTHZ_DECISION_ALLOW);
        if (camera) {
            cJSON_AddStringToObject(audit_details, "camera_uuid",
                                    camera->camera_uuid);
        }
    }
    char subject_id[32];
    snprintf(subject_id, sizeof(subject_id), "%lld", (long long)user.id);
    audit_log_append(req, &requester, "authorization.simulate", "user",
                     subject_id, "success", audit_details);
    cJSON_Delete(audit_details);
    free(cameras);
    set_json_response(res, response);
}

static bool authorize_policy_manager(const http_request_t *req,
                                     http_response_t *res, user_t *requester) {
    authorization_evaluation_t evaluation;
    if (!httpd_authorize_action(req, res, AUTHZ_USERS_MANAGE, NULL,
                                requester, &evaluation)) {
        return false;
    }
    /* A bearer token must never be able to rewrite the policy that bounds it
     * or mint a replacement credential. Session/Basic/legacy-key principals
     * remain eligible, subject to scope-containment checks below. */
    if (requester->authenticated_via_scoped_token) {
        http_response_set_json_error(
            res, 403, "Scoped API tokens cannot mutate authorization policy");
        const char *target = NULL;
        const char *prefix = "/api/authorization/users/";
        if (req->method == HTTP_METHOD_PUT &&
            strncmp(req->path, prefix, strlen(prefix)) == 0) {
            target = req->path + strlen(prefix);
            if (!target[0] || strchr(target, '/')) target = NULL;
        }
        cJSON *details = cJSON_CreateObject();
        if (details) {
            cJSON_AddStringToObject(details, "event_type",
                                    "authorization.policy_update");
            cJSON_AddStringToObject(details, "reason",
                                    "scoped_token_policy_mutation");
        }
        audit_log_append(
            req, requester,
            req->method == HTTP_METHOD_PUT && target
                ? "authorization.policy.update"
                : "authorization.policy.manage",
            target ? "user" : "authorization_policy", target, "denied",
            details);
        cJSON_Delete(details);
        return false;
    }
    return true;
}

static bool valid_uuid(const char *value) {
    if (!value || strlen(value) != CAMERA_UUID_STRING_SIZE - 1) return false;
    for (int i = 0; i < CAMERA_UUID_STRING_SIZE - 1; i++) {
        unsigned char c = (unsigned char)value[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!isxdigit(c)) {
            return false;
        }
    }
    return true;
}

static bool extract_role_uuid(const http_request_t *req,
                              char uuid[CAMERA_UUID_STRING_SIZE],
                              http_response_t *res) {
    char value[MAX_PATH_LENGTH];
    if (http_request_extract_path_param(req, "/api/authorization/roles/",
                                        value, sizeof(value)) != 0 ||
        strchr(value, '/') || !valid_uuid(value)) {
        http_response_set_json_error(res, 400, "Invalid role UUID");
        return false;
    }
    safe_strcpy(uuid, value, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

static bool extract_user_id(const http_request_t *req, int64_t *user_id,
                            http_response_t *res) {
    char value[MAX_PATH_LENGTH];
    if (http_request_extract_path_param(req, "/api/authorization/users/",
                                        value, sizeof(value)) != 0 ||
        value[0] == '\0' || strchr(value, '/')) {
        http_response_set_json_error(res, 400, "Invalid user ID");
        return false;
    }
    char *end = NULL;
    errno = 0;
    long long parsed = strtoll(value, &end, 10);
    if (errno == ERANGE || !end || *end != '\0' || parsed <= 0) {
        http_response_set_json_error(res, 400, "Invalid user ID");
        return false;
    }
    *user_id = (int64_t)parsed;
    return true;
}

static bool parse_expected_version(const cJSON *body, int64_t *version,
                                   http_response_t *res) {
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(
        body, "expected_policy_version");
    double numeric = cJSON_IsNumber(item) ? item->valuedouble : 0;
    int64_t parsed = numeric >= 1 && numeric <= 9007199254740991.0
        ? (int64_t)numeric : 0;
    if (!cJSON_IsNumber(item) || parsed < 1 || (double)parsed != numeric) {
        http_response_set_json_error(
            res, 400, "expected_policy_version must be a positive integer");
        return false;
    }
    *version = parsed;
    return true;
}

static cJSON *role_to_json(const authorization_role_t *role) {
    cJSON *object = cJSON_CreateObject();
    cJSON *actions = cJSON_CreateArray();
    if (!object || !actions) {
        cJSON_Delete(object);
        cJSON_Delete(actions);
        return NULL;
    }
    cJSON_AddStringToObject(object, "uuid", role->uuid);
    cJSON_AddStringToObject(object, "name", role->name);
    cJSON_AddStringToObject(object, "description", role->description);
    cJSON_AddBoolToObject(object, "builtin", role->is_builtin);
    int count = 0;
    const authorization_action_metadata_t *catalog =
        authorization_action_catalog(&count);
    for (int i = 0; i < count; i++) {
        if ((role->action_mask & (UINT64_C(1) << catalog[i].action)) != 0) {
            cJSON_AddItemToArray(actions, cJSON_CreateString(catalog[i].key));
        }
    }
    cJSON_AddItemToObject(object, "actions", actions);
    cJSON_AddNumberToObject(object, "created_at", (double)role->created_at);
    cJSON_AddNumberToObject(object, "updated_at", (double)role->updated_at);
    return object;
}

static bool parse_action_mask(const cJSON *body, uint64_t *action_mask,
                              http_response_t *res) {
    const cJSON *actions = cJSON_GetObjectItemCaseSensitive(body, "actions");
    int count = cJSON_IsArray(actions) ? cJSON_GetArraySize(actions) : -1;
    if (count < 1 || count > AUTHZ_ACTION_COUNT) {
        http_response_set_json_error(
            res, 400, "actions must be a non-empty action-key array");
        return false;
    }
    uint64_t mask = 0;
    for (int i = 0; i < count; i++) {
        const cJSON *item = cJSON_GetArrayItem(actions, i);
        authorization_action_t action = cJSON_IsString(item)
            ? authorization_action_from_key(item->valuestring)
            : AUTHZ_ACTION_INVALID;
        if (action == AUTHZ_ACTION_INVALID ||
            (mask & (UINT64_C(1) << action)) != 0) {
            http_response_set_json_error(
                res, 400, "actions contains an unknown or duplicate key");
            return false;
        }
        mask |= UINT64_C(1) << action;
    }
    *action_mask = mask;
    return true;
}

static bool contains_non_space(const char *value) {
    if (!value) return false;
    for (const unsigned char *cursor = (const unsigned char *)value;
         *cursor; cursor++) {
        if (!isspace(*cursor)) return true;
    }
    return false;
}

static bool parse_role_body(const cJSON *body, authorization_role_t *role,
                            int64_t *expected_version,
                            http_response_t *res) {
    if (!cJSON_IsObject(body) ||
        !parse_expected_version(body, expected_version, res)) {
        if (!cJSON_IsObject(body)) {
            http_response_set_json_error(res, 400,
                                         "Request body must be an object");
        }
        return false;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(body, "name");
    const cJSON *description =
        cJSON_GetObjectItemCaseSensitive(body, "description");
    if (!cJSON_IsString(name) || !name->valuestring ||
        !contains_non_space(name->valuestring) ||
        strlen(name->valuestring) >= sizeof(role->name)) {
        http_response_set_json_error(res, 400, "Invalid role name");
        return false;
    }
    if (description &&
        (!cJSON_IsString(description) || !description->valuestring ||
         strlen(description->valuestring) >= sizeof(role->description))) {
        http_response_set_json_error(res, 400, "Invalid role description");
        return false;
    }
    safe_strcpy(role->name, name->valuestring, sizeof(role->name), 0);
    safe_strcpy(role->description,
                description ? description->valuestring : "",
                sizeof(role->description), 0);
    return parse_action_mask(body, &role->action_mask, res);
}

static void set_authorization_db_error(http_response_t *res,
                                       db_authorization_result_t result) {
    switch (result) {
        case DB_AUTHORIZATION_NOT_FOUND:
            http_response_set_json_error(res, 404, "Policy resource not found");
            break;
        case DB_AUTHORIZATION_CONFLICT:
            http_response_set_json_error(res, 409,
                                         "A role with that name already exists");
            break;
        case DB_AUTHORIZATION_IMMUTABLE:
            http_response_set_json_error(res, 409,
                                         "Built-in roles are immutable");
            break;
        case DB_AUTHORIZATION_IN_USE:
            http_response_set_json_error(res, 409,
                                         "Role is still referenced by a grant");
            break;
        case DB_AUTHORIZATION_STALE:
            http_response_set_json_error(
                res, 409, "Policy changed; reload before saving again");
            break;
        case DB_AUTHORIZATION_INVALID:
            http_response_set_json_error(res, 400,
                                         "Invalid authorization policy request");
            break;
        default:
            http_response_set_json_error(res, 500,
                                         "Authorization policy operation failed");
            break;
    }
}

void handle_get_authorization_roles(const http_request_t *req,
                                    http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    authorization_role_t *roles = NULL;
    int count = 0;
    int64_t policy_version = 0;
    if (db_authorization_load_roles(&roles, &count, &policy_version) !=
        DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to load roles");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        free(roles);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddNumberToObject(root, "policy_version", (double)policy_version);
    cJSON_AddNumberToObject(root, "count", count);
    cJSON_AddItemToObject(root, "roles", items);
    for (int i = 0; i < count; i++) {
        cJSON *item = role_to_json(&roles[i]);
        if (!item) {
            cJSON_Delete(root);
            free(roles);
            http_response_set_json_error(res, 500,
                                         "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    free(roles);
    set_json_response(res, root);
}

/*
 * A policy manager may only hand out authority it holds itself.
 *
 * Without this, users.manage is silently equivalent to system.admin: the
 * holder can author a role containing any action and grant it to themselves.
 * Comparing against the requester's own effective mask keeps a delegated
 * "user administrator" role bounded by what it was actually given.
 *
 * Returns true when the request may proceed and writes the response otherwise.
 */
static bool requester_may_delegate(const user_t *requester,
                                   uint64_t requested_mask,
                                   http_response_t *res) {
    uint64_t held_mask = 0;
    if (authorization_effective_action_mask(requester, &held_mask) != 0) {
        http_response_set_json_error(
            res, 500, "Authorization policy evaluation failed");
        return false;
    }
    uint64_t escalated = requested_mask & ~held_mask;
    if (escalated == 0) return true;

    char detail[256];
    int written = snprintf(detail, sizeof(detail),
                           "You cannot grant actions you do not hold:");
    int count = 0;
    const authorization_action_metadata_t *catalog =
        authorization_action_catalog(&count);
    for (int i = 0; i < count && written > 0 && written < (int)sizeof(detail);
         i++) {
        if ((escalated & authorization_action_bit(catalog[i].action)) == 0) {
            continue;
        }
        written += snprintf(detail + written, sizeof(detail) - (size_t)written,
                            " %s", catalog[i].key);
    }
    http_response_set_json_error(res, 403, detail);
    return false;
}

static void set_role_mutation_response(http_response_t *res, int status,
                                       const char *uuid,
                                       int64_t policy_version) {
    authorization_role_t role;
    if (db_authorization_role_get(uuid, &role) != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to reload role");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *role_json = role_to_json(&role);
    if (!root || !role_json) {
        cJSON_Delete(root);
        cJSON_Delete(role_json);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddNumberToObject(root, "policy_version", (double)policy_version);
    cJSON_AddItemToObject(root, "role", role_json);
    set_json_response_status(res, status, root);
}

static int retains_management_after_role_update(
    const user_t *requester, const authorization_role_t *proposed_role) {
    if (strcmp(requester->authorization_mode, "policy") != 0) return 1;
    char mode[USER_AUTHORIZATION_MODE_MAX];
    authorization_grant_t *grants = NULL;
    int grant_count = 0;
    int64_t policy_version = 0;
    if (db_authorization_get_user_policy(
            requester->id, mode, &grants, &grant_count, &policy_version) !=
        DB_AUTHORIZATION_OK) {
        return -1;
    }
    bool retained = false;
    for (int i = 0; i < grant_count && !retained; i++) {
        if (!grants[i].enabled || strcmp(grants[i].scope_type, "all") != 0) {
            continue;
        }
        uint64_t action_mask = 0;
        if (strcmp(grants[i].role_uuid, proposed_role->uuid) == 0) {
            action_mask = proposed_role->action_mask;
        } else {
            authorization_role_t role;
            if (db_authorization_role_get(grants[i].role_uuid, &role) !=
                DB_AUTHORIZATION_OK) {
                free(grants);
                return -1;
            }
            action_mask = role.action_mask;
        }
        retained =
            (action_mask & (UINT64_C(1) << AUTHZ_USERS_MANAGE)) != 0;
    }
    free(grants);
    return retained ? 1 : 0;
}

void handle_post_authorization_role(const http_request_t *req,
                                    http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    cJSON *body = httpd_parse_json_body(req);
    authorization_role_t role;
    memset(&role, 0, sizeof(role));
    int64_t expected_version = 0;
    if (!parse_role_body(body, &role, &expected_version, res)) {
        cJSON_Delete(body);
        return;
    }
    cJSON_Delete(body);
    if (!requester_may_delegate(&requester, role.action_mask, res)) return;
    int64_t new_version = 0;
    db_authorization_result_t result = db_authorization_role_create(
        &role, expected_version, &new_version);
    if (result != DB_AUTHORIZATION_OK) {
        set_authorization_db_error(res, result);
        return;
    }
    set_role_mutation_response(res, 201, role.uuid, new_version);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.role_create");
        cJSON_AddStringToObject(details, "name", role.name);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)new_version);
    }
    audit_log_append(req, &requester, "authorization.role.create", "role",
                     role.uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_put_authorization_role(const http_request_t *req,
                                   http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    authorization_role_t role;
    memset(&role, 0, sizeof(role));
    if (!extract_role_uuid(req, role.uuid, res)) return;
    cJSON *body = httpd_parse_json_body(req);
    int64_t expected_version = 0;
    if (!parse_role_body(body, &role, &expected_version, res)) {
        cJSON_Delete(body);
        return;
    }
    cJSON_Delete(body);
    /* Lock-out is the more specific failure, so report it before the broader
     * delegation check: an edit that strips the requester's own management
     * access should say so rather than read as an escalation attempt. */
    int retains_management =
        retains_management_after_role_update(&requester, &role);
    if (retains_management <= 0) {
        http_response_set_json_error(
            res, retains_management == 0 ? 409 : 500,
            retains_management == 0
                ? "This change would remove your own policy-management access"
                : "Failed to verify policy-management access");
        return;
    }
    if (!requester_may_delegate(&requester, role.action_mask, res)) return;
    int64_t new_version = 0;
    db_authorization_result_t result = db_authorization_role_update(
        &role, expected_version, &new_version);
    if (result != DB_AUTHORIZATION_OK) {
        set_authorization_db_error(res, result);
        return;
    }
    set_role_mutation_response(res, 200, role.uuid, new_version);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.role_update");
        cJSON_AddStringToObject(details, "name", role.name);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)new_version);
    }
    audit_log_append(req, &requester, "authorization.role.update", "role",
                     role.uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_delete_authorization_role(const http_request_t *req,
                                      http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_role_uuid(req, uuid, res)) return;
    cJSON *body = httpd_parse_json_body(req);
    int64_t expected_version = 0;
    if (!cJSON_IsObject(body) ||
        !parse_expected_version(body, &expected_version, res)) {
        if (!cJSON_IsObject(body)) {
            http_response_set_json_error(res, 400,
                                         "Request body must be an object");
        }
        cJSON_Delete(body);
        return;
    }
    cJSON_Delete(body);
    int64_t new_version = 0;
    db_authorization_result_t result = db_authorization_role_delete(
        uuid, expected_version, &new_version);
    if (result != DB_AUTHORIZATION_OK) {
        set_authorization_db_error(res, result);
        return;
    }
    cJSON *response = cJSON_CreateObject();
    cJSON_AddBoolToObject(response, "success", true);
    cJSON_AddNumberToObject(response, "policy_version", (double)new_version);
    set_json_response(res, response);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.role_delete");
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)new_version);
    }
    audit_log_append(req, &requester, "authorization.role.delete", "role",
                     uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

static cJSON *grant_to_json(const authorization_grant_t *grant) {
    cJSON *object = cJSON_CreateObject();
    cJSON *scope = cJSON_CreateObject();
    if (!object || !scope) {
        cJSON_Delete(object);
        cJSON_Delete(scope);
        return NULL;
    }
    cJSON_AddStringToObject(object, "uuid", grant->uuid);
    cJSON_AddStringToObject(object, "role_uuid", grant->role_uuid);
    cJSON_AddStringToObject(object, "role", grant->role_name);
    cJSON_AddBoolToObject(object, "enabled", grant->enabled);
    cJSON_AddNumberToObject(object, "created_at", (double)grant->created_at);
    cJSON_AddNumberToObject(object, "updated_at", (double)grant->updated_at);
    if (grant->not_before[0]) {
        cJSON_AddStringToObject(object, "not_before", grant->not_before);
    } else {
        cJSON_AddNullToObject(object, "not_before");
    }
    if (grant->not_after[0]) {
        cJSON_AddStringToObject(object, "not_after", grant->not_after);
    } else {
        cJSON_AddNullToObject(object, "not_after");
    }
    if (grant->schedule_json[0]) {
        cJSON *schedule = cJSON_Parse(grant->schedule_json);
        if (schedule) {
            cJSON_AddItemToObject(object, "schedule_json", schedule);
        } else {
            cJSON_AddStringToObject(object, "schedule_json",
                                    grant->schedule_json);
        }
    } else {
        cJSON_AddNullToObject(object, "schedule_json");
    }
    if (grant->group_uuid[0]) {
        cJSON_AddStringToObject(object, "group_uuid", grant->group_uuid);
    }
    cJSON_AddStringToObject(scope, "type", grant->scope_type);
    if (strcmp(grant->scope_type, "selector") == 0) {
        cJSON *selector = cJSON_Parse(grant->selector_json);
        if (!selector) {
            cJSON_Delete(object);
            cJSON_Delete(scope);
            return NULL;
        }
        cJSON_AddItemToObject(scope, "selector", selector);
    } else {
        cJSON_AddNullToObject(scope, "selector");
    }
    if (strcmp(grant->scope_type, "collection") == 0) {
        cJSON_AddStringToObject(scope, "collection_uuid",
                                grant->collection_uuid);
    } else {
        cJSON_AddNullToObject(scope, "collection_uuid");
    }
    cJSON_AddItemToObject(object, "scope", scope);
    return object;
}

static void set_user_policy_response(http_response_t *res, int64_t user_id,
                                     int status) {
    char mode[USER_AUTHORIZATION_MODE_MAX];
    authorization_grant_t *grants = NULL;
    int grant_count = 0;
    int64_t policy_version = 0;
    db_authorization_result_t result = db_authorization_get_user_policy(
        user_id, mode, &grants, &grant_count, &policy_version);
    if (result != DB_AUTHORIZATION_OK) {
        set_authorization_db_error(res, result);
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        free(grants);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddNumberToObject(root, "user_id", (double)user_id);
    cJSON_AddStringToObject(root, "mode", mode);
    cJSON_AddNumberToObject(root, "policy_version", (double)policy_version);
    cJSON_AddNumberToObject(root, "grant_count", grant_count);
    cJSON_AddItemToObject(root, "grants", items);
    for (int i = 0; i < grant_count; i++) {
        cJSON *item = grant_to_json(&grants[i]);
        if (!item) {
            cJSON_Delete(root);
            free(grants);
            http_response_set_json_error(res, 500,
                                         "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    free(grants);
    set_json_response_status(res, status, root);
}

void handle_get_user_authorization(const http_request_t *req,
                                   http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    int64_t user_id = 0;
    if (!extract_user_id(req, &user_id, res)) return;
    set_user_policy_response(res, user_id, 200);
}

/*
 * Parse and validate the optional per-grant validity window:
 *   not_before / not_after : strict ISO-8601 UTC ("YYYY-MM-DDTHH:MM:SSZ")
 *   schedule_json          : schedule document (object or JSON string)
 * Empty strings clear the window; omitted fields mean no window.
 */
typedef struct {
    char not_before[AUTHORIZATION_TIMESTAMP_MAX];
    char not_after[AUTHORIZATION_TIMESTAMP_MAX];
    char schedule_json[AUTHORIZATION_SCHEDULE_MAX];
} grant_window_t;

static void grant_window_clear(grant_window_t *window) {
    window->not_before[0] = '\0';
    window->not_after[0] = '\0';
    window->schedule_json[0] = '\0';
}

static bool parse_iso8601_or_empty(const cJSON *item, char out[AUTHORIZATION_TIMESTAMP_MAX],
                                   const char *field, http_response_t *res) {
    out[0] = '\0';
    if (!item || cJSON_IsNull(item)) return true;
    if (!cJSON_IsString(item) || !item->valuestring) {
        http_response_set_json_error(res, 400,
                                     field && strcmp(field, "not_before") == 0
                                         ? "not_before must be an ISO-8601 UTC string"
                                         : "not_after must be an ISO-8601 UTC string");
        return false;
    }
    const char *value = item->valuestring;
    if (value[0] == '\0') return true; /* empty string clears the bound */
    int64_t epoch = 0;
    if (strlen(value) >= AUTHORIZATION_TIMESTAMP_MAX ||
        schedule_parse_iso8601_utc(value, &epoch) != 0) {
        http_response_set_json_error(res, 400,
                                     field && strcmp(field, "not_before") == 0
                                         ? "not_before must use the form YYYY-MM-DDTHH:MM:SSZ"
                                         : "not_after must use the form YYYY-MM-DDTHH:MM:SSZ");
        return false;
    }
    safe_strcpy(out, value, AUTHORIZATION_TIMESTAMP_MAX, 0);
    return true;
}

static bool parse_schedule_field(const cJSON *item,
                                 char out[AUTHORIZATION_SCHEDULE_MAX],
                                 http_response_t *res) {
    out[0] = '\0';
    if (!item || cJSON_IsNull(item)) return true;
    char *serialized = NULL;
    const char *candidate = NULL;
    if (cJSON_IsString(item) && item->valuestring) {
        candidate = item->valuestring;
        if (candidate[0] == '\0') return true; /* clears the schedule */
    } else if (cJSON_IsObject(item) || cJSON_IsArray(item)) {
        serialized = cJSON_PrintUnformatted(item);
        candidate = serialized;
    } else {
        http_response_set_json_error(res, 400,
                                     "schedule_json must be a JSON object or a JSON string");
        return false;
    }
    if (strlen(candidate) >= AUTHORIZATION_SCHEDULE_MAX) {
        free(serialized);
        http_response_set_json_error(res, 400, "schedule_json is too large");
        return false;
    }
    schedule_match_t schedule;
    if (schedule_match_compile(candidate, &schedule, "authorization grant") != 0) {
        free(serialized);
        http_response_set_json_error(res, 400, "schedule_json is not a valid schedule");
        return false;
    }
    schedule_match_clear(&schedule);
    safe_strcpy(out, candidate, AUTHORIZATION_SCHEDULE_MAX, 0);
    free(serialized);
    return true;
}

static bool parse_grant_window(const cJSON *grant, grant_window_t *window,
                               http_response_t *res) {
    grant_window_clear(window);
    if (!parse_iso8601_or_empty(cJSON_GetObjectItemCaseSensitive(grant, "not_before"),
                                window->not_before, "not_before", res)) {
        return false;
    }
    if (!parse_iso8601_or_empty(cJSON_GetObjectItemCaseSensitive(grant, "not_after"),
                                window->not_after, "not_after", res)) {
        return false;
    }
    if (!parse_schedule_field(cJSON_GetObjectItemCaseSensitive(grant, "schedule_json"),
                              window->schedule_json, res)) {
        return false;
    }
    if (window->not_before[0] && window->not_after[0]) {
        int64_t before = 0, after = 0;
        /* Both parse successfully at this point. */
        schedule_parse_iso8601_utc(window->not_before, &before);
        schedule_parse_iso8601_utc(window->not_after, &after);
        if (before >= after) {
            http_response_set_json_error(res, 400,
                                         "not_before must be earlier than not_after");
            return false;
        }
    }
    return true;
}

static bool parse_grants(const cJSON *body,
                         authz_expiry_grant_input_t **grants_out,
                         int *grant_count_out, http_response_t *res) {
    const cJSON *grants = cJSON_GetObjectItemCaseSensitive(body, "grants");
    if (!cJSON_IsArray(grants)) {
        http_response_set_json_error(res, 400, "grants must be an array");
        return false;
    }
    int count = cJSON_GetArraySize(grants);
    if (count > AUTHORIZATION_MAX_USER_GRANTS) {
        http_response_set_json_error(res, 400, "Grant limit exceeded");
        return false;
    }
    authz_expiry_grant_input_t *parsed = count > 0
        ? calloc((size_t)count, sizeof(*parsed)) : NULL;
    if (count > 0 && !parsed) {
        http_response_set_json_error(res, 500, "Out of memory");
        return false;
    }
    for (int i = 0; i < count; i++) {
        const cJSON *grant = cJSON_GetArrayItem(grants, i);
        grant_window_t window;
        if (!cJSON_IsObject(grant) || !parse_grant_window(grant, &window, res)) {
            if (!cJSON_IsObject(grant)) {
                free(parsed);
                http_response_set_json_error(res, 400, "Grant must be an object");
            } else {
                free(parsed);
            }
            return false;
        }
        memcpy(parsed[i].not_before, window.not_before,
               sizeof(window.not_before));
        memcpy(parsed[i].not_after, window.not_after,
               sizeof(window.not_after));
        memcpy(parsed[i].schedule_json, window.schedule_json,
               sizeof(window.schedule_json));
        const cJSON *role_uuid = cJSON_IsObject(grant)
            ? cJSON_GetObjectItemCaseSensitive(grant, "role_uuid") : NULL;
        const cJSON *scope = cJSON_IsObject(grant)
            ? cJSON_GetObjectItemCaseSensitive(grant, "scope") : NULL;
        const cJSON *type = cJSON_IsObject(scope)
            ? cJSON_GetObjectItemCaseSensitive(scope, "type") : NULL;
        const cJSON *selector = cJSON_IsObject(scope)
            ? cJSON_GetObjectItemCaseSensitive(scope, "selector") : NULL;
        const cJSON *collection_uuid = cJSON_IsObject(scope)
            ? cJSON_GetObjectItemCaseSensitive(scope, "collection_uuid")
            : NULL;
        if (!cJSON_IsString(role_uuid) ||
            !valid_uuid(role_uuid->valuestring) || !cJSON_IsString(type) ||
            (strcmp(type->valuestring, "all") != 0 &&
             strcmp(type->valuestring, "selector") != 0 &&
             strcmp(type->valuestring, "collection") != 0)) {
            free(parsed);
            http_response_set_json_error(res, 400, "Invalid grant");
            return false;
        }
        safe_strcpy(parsed[i].grant.role_uuid, role_uuid->valuestring,
                    sizeof(parsed[i].grant.role_uuid), 0);
        safe_strcpy(parsed[i].grant.scope_type, type->valuestring,
                    sizeof(parsed[i].grant.scope_type), 0);
        if (strcmp(type->valuestring, "all") == 0) {
            if ((selector && !cJSON_IsNull(selector)) ||
                (collection_uuid && !cJSON_IsNull(collection_uuid))) {
                free(parsed);
                http_response_set_json_error(
                    res, 400,
                    "All-camera grants cannot include a selector or collection");
                return false;
            }
            continue;
        }
        if (strcmp(type->valuestring, "collection") == 0) {
            if ((selector && !cJSON_IsNull(selector)) ||
                !cJSON_IsString(collection_uuid) ||
                !valid_uuid(collection_uuid->valuestring)) {
                free(parsed);
                http_response_set_json_error(
                    res, 400,
                    "Collection grants require a valid collection UUID and no selector");
                return false;
            }
            safe_strcpy(parsed[i].grant.collection_uuid,
                        collection_uuid->valuestring,
                        sizeof(parsed[i].grant.collection_uuid), 0);
            continue;
        }
        if (collection_uuid && !cJSON_IsNull(collection_uuid)) {
            free(parsed);
            http_response_set_json_error(
                res, 400, "Selector grants cannot include a collection");
            return false;
        }
        if (!selector) {
            free(parsed);
            http_response_set_json_error(
                res, 400, "Selector grants require a selector");
            return false;
        }
        char *serialized = cJSON_PrintUnformatted(selector);
        if (!serialized ||
            strlen(serialized) >= sizeof(parsed[i].grant.selector_json)) {
            free(serialized);
            free(parsed);
            http_response_set_json_error(res, 400,
                                         "Grant selector is too large");
            return false;
        }
        safe_strcpy(parsed[i].grant.selector_json, serialized,
                    sizeof(parsed[i].grant.selector_json), 0);
        free(serialized);
    }
    *grants_out = parsed;
    *grant_count_out = count;
    return true;
}

static bool grants_allow_self_management(
    const authz_expiry_grant_input_t *grants, int grant_count) {
    for (int i = 0; i < grant_count; i++) {
        if (strcmp(grants[i].grant.scope_type, "all") != 0) continue;
        authorization_role_t role;
        if (db_authorization_role_get(grants[i].grant.role_uuid, &role) !=
            DB_AUTHORIZATION_OK) {
            continue;
        }
        if ((role.action_mask & (UINT64_C(1) << AUTHZ_USERS_MANAGE)) != 0) {
            return true;
        }
    }
    return false;
}

static bool selector_scopes_equal(const char *left, const char *right) {
    if (!left || !right || left[0] == '\0' || right[0] == '\0') return false;
    cJSON *left_json = cJSON_Parse(left);
    cJSON *right_json = cJSON_Parse(right);
    bool equal = left_json && right_json &&
        cJSON_Compare(left_json, right_json, true);
    cJSON_Delete(left_json);
    cJSON_Delete(right_json);
    return equal;
}

/*
 * Prove scope containment without relying on today's fleet membership. Tag
 * selectors and shared collections are dynamic, so enumerating current cameras
 * would allow a delegated grant to widen later. An all-fleet requester grant
 * contains every scope; otherwise the dynamic scope must be equivalent.
 */
typedef enum {
    REQUESTER_SCOPE_CONTAINS = 0,
    REQUESTER_SCOPE_DENIED,
    REQUESTER_SCOPE_ERROR,
} requester_scope_result_t;

static requester_scope_result_t requester_scope_contains(
    const user_t *requester, authorization_action_t action,
    const char *scope_type, const char *selector_json,
    const char *collection_uuid) {
    const authorization_action_metadata_t *metadata =
        authorization_action_metadata(action);
    if (!metadata) return REQUESTER_SCOPE_ERROR;

    if (!metadata->camera_scoped || strcmp(scope_type, "all") == 0 ||
        strcmp(requester->authorization_mode, "policy") != 0) {
        authorization_evaluation_t evaluation;
        if (authorization_evaluate(requester, action, NULL, &evaluation) != 0) {
            return REQUESTER_SCOPE_ERROR;
        }
        return evaluation.decision == AUTHZ_DECISION_ALLOW
            ? REQUESTER_SCOPE_CONTAINS : REQUESTER_SCOPE_DENIED;
    }

    authorization_grant_t *held = NULL;
    int held_count = 0;
    int64_t policy_version = 0;
    if (db_authorization_load_user_grants(requester->id, metadata->key, &held,
                                          &held_count, &policy_version) != 0) {
        return REQUESTER_SCOPE_ERROR;
    }
    bool contained = false;
    for (int i = 0; i < held_count && !contained; i++) {
        /* load_user_grants only returns enabled rows. */
        if (strcmp(held[i].scope_type, "all") == 0) {
            contained = true;
        } else if (strcmp(scope_type, "collection") == 0 &&
                   strcmp(held[i].scope_type, "collection") == 0 &&
                   collection_uuid && collection_uuid[0] != '\0' &&
                   strcmp(held[i].collection_uuid, collection_uuid) == 0) {
            contained = true;
        } else if (strcmp(scope_type, "selector") == 0 &&
                   strcmp(held[i].scope_type, "selector") == 0 &&
                   selector_scopes_equal(held[i].selector_json,
                                         selector_json)) {
            contained = true;
        }
    }
    free(held);
    return contained ? REQUESTER_SCOPE_CONTAINS : REQUESTER_SCOPE_DENIED;
}

/*
 * Reject a policy update that would hand the target user a role carrying more
 * authority than the requester holds. Roles are reusable, so constraining role
 * authorship alone is not enough: granting a pre-existing Administrator role
 * would escalate just as effectively.
 */
typedef enum {
    GRANT_AUTHORITY_OK = 0,
    GRANT_AUTHORITY_INVALID_ROLE,
    GRANT_AUTHORITY_SCOPE_DENIED,
    GRANT_AUTHORITY_RESOLUTION_ERROR,
} grant_authority_result_t;

static grant_authority_result_t grants_within_requester_authority(
    const user_t *requester, const authz_expiry_grant_input_t *grants,
    int grant_count, http_response_t *res) {
    for (int i = 0; i < grant_count; i++) {
        authorization_role_t role;
        db_authorization_result_t role_result =
            db_authorization_role_get(grants[i].grant.role_uuid, &role);
        if (role_result == DB_AUTHORIZATION_NOT_FOUND) {
            http_response_set_json_error(res, 400, "Unknown role in grant");
            return GRANT_AUTHORITY_INVALID_ROLE;
        }
        if (role_result != DB_AUTHORIZATION_OK) {
            http_response_set_json_error(
                res, 500, "Failed to resolve grant authority");
            return GRANT_AUTHORITY_RESOLUTION_ERROR;
        }
        for (int action = 0; action < AUTHZ_ACTION_COUNT; action++) {
            if ((role.action_mask &
                 authorization_action_bit((authorization_action_t)action)) == 0) {
                continue;
            }
            requester_scope_result_t scope_result = requester_scope_contains(
                requester, (authorization_action_t)action,
                grants[i].grant.scope_type, grants[i].grant.selector_json,
                grants[i].grant.collection_uuid);
            if (scope_result == REQUESTER_SCOPE_ERROR) {
                http_response_set_json_error(
                    res, 500, "Failed to resolve grant authority");
                return GRANT_AUTHORITY_RESOLUTION_ERROR;
            }
            if (scope_result == REQUESTER_SCOPE_DENIED) {
                const authorization_action_metadata_t *metadata =
                    authorization_action_metadata(
                        (authorization_action_t)action);
                char message[256];
                snprintf(message, sizeof(message),
                         "You cannot grant %s outside your own scope",
                         metadata ? metadata->key : "this action");
                http_response_set_json_error(res, 403, message);
                return GRANT_AUTHORITY_SCOPE_DENIED;
            }
        }
    }
    return GRANT_AUTHORITY_OK;
}

static void audit_policy_update_failure(const http_request_t *req,
                                        const user_t *requester,
                                        int64_t target_user_id,
                                        const char *outcome,
                                        const char *reason) {
    char target[32] = {0};
    if (target_user_id > 0) {
        snprintf(target, sizeof(target), "%lld",
                 (long long)target_user_id);
    }
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.policy_update");
        cJSON_AddStringToObject(details, "reason", reason);
    }
    audit_log_append(req, requester, "authorization.policy.update", "user",
                     target[0] ? target : NULL, outcome, details);
    cJSON_Delete(details);
}

void handle_put_user_authorization(const http_request_t *req,
                                   http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    int64_t user_id = 0;
    if (!extract_user_id(req, &user_id, res)) {
        audit_policy_update_failure(req, &requester, 0, "failure",
                                    "invalid_target_user");
        return;
    }
    cJSON *body = httpd_parse_json_body(req);
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400,
                                     "Request body must be an object");
        audit_policy_update_failure(req, &requester, user_id, "failure",
                                    "invalid_request_body");
        return;
    }
    int64_t expected_version = 0;
    const cJSON *mode = cJSON_GetObjectItemCaseSensitive(body, "mode");
    if (!parse_expected_version(body, &expected_version, res)) {
        cJSON_Delete(body);
        audit_policy_update_failure(req, &requester, user_id, "failure",
                                    "invalid_policy_version");
        return;
    }
    if (!cJSON_IsString(mode) || !mode->valuestring ||
        strcmp(mode->valuestring, "policy") != 0) {
        http_response_set_json_error(
            res, 400,
            "mode must be policy; legacy authorization is retired");
        cJSON_Delete(body);
        audit_policy_update_failure(req, &requester, user_id, "failure",
                                    "invalid_authorization_mode");
        return;
    }
    authz_expiry_grant_input_t *grants = NULL;
    int grant_count = 0;
    if (!parse_grants(body, &grants, &grant_count, res)) {
        cJSON_Delete(body);
        audit_policy_update_failure(req, &requester, user_id, "failure",
                                    "invalid_grants");
        return;
    }
    grant_authority_result_t authority_result =
        grants_within_requester_authority(&requester, grants, grant_count,
                                          res);
    if (authority_result != GRANT_AUTHORITY_OK) {
        free(grants);
        cJSON_Delete(body);
        audit_policy_update_failure(
            req, &requester, user_id,
            authority_result == GRANT_AUTHORITY_SCOPE_DENIED ? "denied"
            : authority_result == GRANT_AUTHORITY_RESOLUTION_ERROR ? "error"
            : "failure",
            authority_result == GRANT_AUTHORITY_INVALID_ROLE
                ? "invalid_grant_role"
            : authority_result == GRANT_AUTHORITY_RESOLUTION_ERROR
                ? "scope_resolution_failed"
                : "scope_exceeds_authority");
        return;
    }
    if (user_id == requester.id &&
        !grants_allow_self_management(grants, grant_count)) {
        free(grants);
        cJSON_Delete(body);
        http_response_set_json_error(
            res, 409, "This change would remove your own policy-management access");
        audit_policy_update_failure(req, &requester, user_id, "failure",
                                    "self_lockout_prevented");
        return;
    }
    char requested_mode[USER_AUTHORIZATION_MODE_MAX];
    safe_strcpy(requested_mode, mode->valuestring, sizeof(requested_mode), 0);
    cJSON_Delete(body);
    int64_t new_version = 0;
    db_authorization_result_t result = db_authz_replace_user_policy_with_expiry(
        user_id, requested_mode, grants, grant_count, expected_version,
        &new_version);
    if (result != DB_AUTHORIZATION_OK) {
        free(grants);
        set_authorization_db_error(res, result);
        audit_policy_update_failure(
            req, &requester, user_id,
            result == DB_AUTHORIZATION_ERROR ? "error" : "failure",
            result == DB_AUTHORIZATION_STALE ? "policy_version_conflict"
            : result == DB_AUTHORIZATION_NOT_FOUND ? "target_not_found"
            : result == DB_AUTHORIZATION_INVALID ? "database_validation_failed"
            : "database_update_failed");
        return;
    }
    set_user_policy_response(res, user_id, 200);
    cJSON *details = cJSON_CreateObject();
    cJSON *window_details = cJSON_CreateObject();
    int window_count = 0;
    if (window_details) {
        cJSON *windows = cJSON_CreateArray();
        for (int i = 0; i < grant_count; i++) {
            if (grants[i].not_before[0] == '\0' &&
                grants[i].not_after[0] == '\0' &&
                grants[i].schedule_json[0] == '\0') {
                continue;
            }
            cJSON *entry = cJSON_CreateObject();
            if (!entry) continue;
            cJSON_AddStringToObject(entry, "role_uuid", grants[i].grant.role_uuid);
            if (grants[i].not_before[0]) {
                cJSON_AddStringToObject(entry, "not_before", grants[i].not_before);
            }
            if (grants[i].not_after[0]) {
                cJSON_AddStringToObject(entry, "not_after", grants[i].not_after);
            }
            if (grants[i].schedule_json[0]) {
                cJSON_AddStringToObject(entry, "schedule_json",
                                        grants[i].schedule_json);
            }
            cJSON_AddItemToArray(windows, entry);
            window_count++;
        }
        cJSON_AddItemToObject(window_details, "windows", windows);
    }
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.policy_update");
        cJSON_AddStringToObject(details, "mode", requested_mode);
        cJSON_AddNumberToObject(details, "grant_count", grant_count);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)new_version);
        if (window_count > 0) {
            cJSON_AddNumberToObject(details, "window_grant_count",
                                    window_count);
        }
    }
    char target_user_id[32];
    snprintf(target_user_id, sizeof(target_user_id), "%lld",
             (long long)user_id);
    audit_log_append(req, &requester, "authorization.policy.update", "user",
                     target_user_id, response_outcome(res), details);
    cJSON_Delete(details);
    if (window_count > 0) {
        if (window_details) {
            cJSON_AddStringToObject(window_details, "event_type",
                                    "authorization.grant.update");
            cJSON_AddNumberToObject(window_details, "policy_version",
                                    (double)new_version);
            cJSON_AddNumberToObject(window_details, "grant_count",
                                    window_count);
        }
        audit_log_append(req, &requester, "authorization.grant.update", "user",
                         target_user_id, response_outcome(res), window_details);
    }
    cJSON_Delete(window_details);
    free(grants);
}

static bool extract_token_path(const http_request_t *req, int64_t *user_id,
                               char token_uuid[CAMERA_UUID_STRING_SIZE],
                               bool require_token, http_response_t *res) {
    char value[MAX_PATH_LENGTH];
    if (http_request_extract_path_param(req, "/api/authorization/users/",
                                        value, sizeof(value)) != 0) {
        http_response_set_json_error(res, 400, "Invalid token path");
        return false;
    }
    char *separator = strchr(value, '/');
    if (!separator) {
        http_response_set_json_error(res, 400, "Invalid token path");
        return false;
    }
    *separator = '\0';
    char *end = NULL;
    errno = 0;
    long long parsed = strtoll(value, &end, 10);
    if (errno == ERANGE || !end || *end != '\0' || parsed <= 0) {
        http_response_set_json_error(res, 400, "Invalid user ID");
        return false;
    }
    *user_id = (int64_t)parsed;
    const char *suffix = separator + 1;
    if (!require_token) {
        if (strcmp(suffix, "tokens") != 0) {
            http_response_set_json_error(res, 400, "Invalid token path");
            return false;
        }
        token_uuid[0] = '\0';
        return true;
    }
    if (strncmp(suffix, "tokens/", 7) != 0 ||
        !valid_uuid(suffix + 7) || strchr(suffix + 7, '/')) {
        http_response_set_json_error(res, 400, "Invalid token UUID");
        return false;
    }
    safe_strcpy(token_uuid, suffix + 7, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

static void audit_token_management_outcome(const http_request_t *req,
                                           const user_t *requester,
                                           const char *action,
                                           const char *target_type,
                                           const char *target_uuid,
                                           int64_t owner_user_id,
                                           const char *outcome,
                                           const char *reason) {
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type", action);
        if (reason) cJSON_AddStringToObject(details, "reason", reason);
        cJSON_AddNumberToObject(details, "owner_user_id",
                                (double)owner_user_id);
    }
    audit_log_append(req, requester, action, target_type, target_uuid,
                     outcome, details);
    cJSON_Delete(details);
}

static bool authorize_token_manager(const http_request_t *req,
                                    http_response_t *res,
                                    int64_t target_user_id,
                                    user_t *requester) {
    if (!httpd_check_action_access(req, requester)) {
        http_response_set_json_error(res, 401, "Unauthorized");
        return false;
    }
    const char *action = req->method == HTTP_METHOD_POST
        ? "api_token.create" : "api_token.manage";
    char target[32];
    snprintf(target, sizeof(target), "%lld", (long long)target_user_id);
    if (requester->authenticated_via_scoped_token) {
        http_response_set_json_error(
            res, 403, "Scoped API tokens cannot manage API tokens");
        audit_token_management_outcome(
            req, requester, action, "user", target, target_user_id, "denied",
            "scoped_token_management_denied");
        return false;
    }
    if (requester->id == target_user_id) return true;
    authorization_evaluation_t evaluation;
    if (authorization_evaluate(requester, AUTHZ_USERS_MANAGE, NULL,
                               &evaluation) != 0) {
        http_response_set_json_error(
            res, 500, "Authorization policy evaluation failed");
        audit_token_management_outcome(
            req, requester, action, "user", target, target_user_id, "error",
            "users_manage_evaluation_failed");
        return false;
    }
    if (evaluation.decision != AUTHZ_DECISION_ALLOW) {
        http_response_set_json_error(res, 403, "Forbidden");
        audit_token_management_outcome(
            req, requester, action, "user", target, target_user_id, "denied",
            "users_manage_denied");
        return false;
    }
    return true;
}

static cJSON *api_token_to_json(const api_token_t *token) {
    cJSON *object = cJSON_CreateObject();
    cJSON *actions = cJSON_CreateArray();
    cJSON *scope = cJSON_CreateObject();
    if (!object || !actions || !scope) {
        cJSON_Delete(object);
        cJSON_Delete(actions);
        cJSON_Delete(scope);
        return NULL;
    }
    cJSON_AddStringToObject(object, "uuid", token->uuid);
    cJSON_AddStringToObject(object, "description", token->description);
    cJSON_AddStringToObject(object, "prefix", token->token_prefix);
    cJSON_AddNumberToObject(object, "expires_at", (double)token->expires_at);
    if (token->revoked_at > 0) {
        cJSON_AddNumberToObject(object, "revoked_at",
                                (double)token->revoked_at);
    } else {
        cJSON_AddNullToObject(object, "revoked_at");
    }
    if (token->last_used_at > 0) {
        cJSON_AddNumberToObject(object, "last_used_at",
                                (double)token->last_used_at);
    } else {
        cJSON_AddNullToObject(object, "last_used_at");
    }
    cJSON_AddNumberToObject(object, "created_at", (double)token->created_at);
    int action_count = 0;
    const authorization_action_metadata_t *catalog =
        authorization_action_catalog(&action_count);
    for (int i = 0; i < action_count; i++) {
        if ((token->action_mask & (UINT64_C(1) << catalog[i].action)) != 0) {
            cJSON_AddItemToArray(actions, cJSON_CreateString(catalog[i].key));
        }
    }
    cJSON_AddItemToObject(object, "actions", actions);
    cJSON_AddStringToObject(scope, "type", token->scope_type);
    if (strcmp(token->scope_type, "selector") == 0) {
        cJSON *selector = cJSON_Parse(token->selector_json);
        if (!selector) {
            cJSON_Delete(object);
            cJSON_Delete(scope);
            return NULL;
        }
        cJSON_AddItemToObject(scope, "selector", selector);
    } else {
        cJSON_AddNullToObject(scope, "selector");
    }
    if (strcmp(token->scope_type, "collection") == 0) {
        cJSON_AddStringToObject(scope, "collection_uuid",
                                token->collection_uuid);
    } else {
        cJSON_AddNullToObject(scope, "collection_uuid");
    }
    cJSON_AddItemToObject(object, "scope", scope);
    return object;
}

static void set_api_token_error(http_response_t *res,
                                db_api_token_result_t result) {
    switch (result) {
        case DB_API_TOKEN_NOT_FOUND:
            http_response_set_json_error(res, 404, "API token not found");
            break;
        case DB_API_TOKEN_INVALID:
            http_response_set_json_error(res, 400,
                                         "Invalid API token request");
            break;
        case DB_API_TOKEN_LIMIT:
            http_response_set_json_error(res, 409,
                                         "Active API token limit reached");
            break;
        default:
            http_response_set_json_error(res, 500,
                                         "API token operation failed");
            break;
    }
}

void handle_get_user_api_tokens(const http_request_t *req,
                                http_response_t *res) {
    int64_t user_id = 0;
    char unused_uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_token_path(req, &user_id, unused_uuid, false, res)) return;
    user_t requester;
    if (!authorize_token_manager(req, res, user_id, &requester)) return;
    user_t target;
    if (db_auth_get_user_by_id(user_id, &target) != 0) {
        http_response_set_json_error(res, 404, "User not found");
        return;
    }
    api_token_t *tokens = NULL;
    int count = 0;
    db_api_token_result_t result =
        db_api_token_list(user_id, &tokens, &count);
    if (result != DB_API_TOKEN_OK) {
        set_api_token_error(res, result);
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        free(tokens);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddNumberToObject(root, "user_id", (double)user_id);
    cJSON_AddNumberToObject(root, "count", count);
    cJSON_AddItemToObject(root, "tokens", items);
    for (int i = 0; i < count; i++) {
        cJSON *item = api_token_to_json(&tokens[i]);
        if (!item) {
            cJSON_Delete(root);
            free(tokens);
            http_response_set_json_error(res, 500,
                                         "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    free(tokens);
    set_json_response(res, root);
}

static bool parse_token_actions(const cJSON *body, uint64_t *action_mask,
                                http_response_t *res) {
    const cJSON *actions = cJSON_GetObjectItemCaseSensitive(body, "actions");
    if (!cJSON_IsArray(actions) || cJSON_GetArraySize(actions) == 0) {
        http_response_set_json_error(res, 400,
                                     "actions must be a non-empty array");
        return false;
    }
    *action_mask = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, actions) {
        authorization_action_t action = cJSON_IsString(item)
            ? authorization_action_from_key(item->valuestring)
            : AUTHZ_ACTION_INVALID;
        if (action == AUTHZ_ACTION_INVALID) {
            http_response_set_json_error(res, 400,
                                         "Unknown API token action");
            return false;
        }
        *action_mask |= UINT64_C(1) << action;
    }
    return true;
}

static bool parse_token_scope(const cJSON *body, char *scope_type,
                              size_t scope_type_size, char **selector_json,
                              char collection_uuid[CAMERA_UUID_STRING_SIZE],
                              http_response_t *res) {
    const cJSON *scope = cJSON_GetObjectItemCaseSensitive(body, "scope");
    const cJSON *type = cJSON_IsObject(scope)
        ? cJSON_GetObjectItemCaseSensitive(scope, "type") : NULL;
    const cJSON *selector = cJSON_IsObject(scope)
        ? cJSON_GetObjectItemCaseSensitive(scope, "selector") : NULL;
    const cJSON *collection = cJSON_IsObject(scope)
        ? cJSON_GetObjectItemCaseSensitive(scope, "collection_uuid") : NULL;
    if (!cJSON_IsString(type) ||
        (strcmp(type->valuestring, "all") != 0 &&
         strcmp(type->valuestring, "selector") != 0 &&
         strcmp(type->valuestring, "collection") != 0)) {
        http_response_set_json_error(res, 400, "Invalid API token scope");
        return false;
    }
    safe_strcpy(scope_type, type->valuestring, scope_type_size, 0);
    *selector_json = NULL;
    collection_uuid[0] = '\0';
    if (strcmp(type->valuestring, "all") == 0) {
        if ((selector && !cJSON_IsNull(selector)) ||
            (collection && !cJSON_IsNull(collection))) {
            http_response_set_json_error(
                res, 400, "All-camera token scope cannot include a resource");
            return false;
        }
        return true;
    }
    if (strcmp(type->valuestring, "collection") == 0) {
        if ((selector && !cJSON_IsNull(selector)) ||
            !cJSON_IsString(collection) ||
            !valid_uuid(collection->valuestring)) {
            http_response_set_json_error(
                res, 400, "Collection token scope requires a valid UUID");
            return false;
        }
        safe_strcpy(collection_uuid, collection->valuestring,
                    CAMERA_UUID_STRING_SIZE, 0);
        return true;
    }
    if (!selector || (collection && !cJSON_IsNull(collection))) {
        http_response_set_json_error(
            res, 400, "Selector token scope requires only a selector");
        return false;
    }
    *selector_json = cJSON_PrintUnformatted(selector);
    if (!*selector_json || strlen(*selector_json) >= API_TOKEN_SELECTOR_MAX) {
        free(*selector_json);
        *selector_json = NULL;
        http_response_set_json_error(res, 400, "API token selector is too large");
        return false;
    }
    return true;
}

static requester_scope_result_t token_scope_within_user(
    const user_t *user, uint64_t action_mask, const char *scope_type,
    const char *selector_json, const char *collection_uuid,
    http_response_t *res) {
    for (int action = 0; action < AUTHZ_ACTION_COUNT; action++) {
        authorization_action_t requested = (authorization_action_t)action;
        if ((action_mask & authorization_action_bit(requested)) == 0) continue;
        requester_scope_result_t result = requester_scope_contains(
            user, requested, scope_type, selector_json, collection_uuid);
        if (result == REQUESTER_SCOPE_CONTAINS) {
            continue;
        }
        if (result == REQUESTER_SCOPE_ERROR) {
            http_response_set_json_error(
                res, 500, "Failed to resolve API token authority");
            return REQUESTER_SCOPE_ERROR;
        }
        const authorization_action_metadata_t *metadata =
            authorization_action_metadata(requested);
        char message[256];
        snprintf(message, sizeof(message),
                 "API token scope exceeds %s authority",
                 metadata ? metadata->key : "owner");
        http_response_set_json_error(res, 403, message);
        return REQUESTER_SCOPE_DENIED;
    }
    return REQUESTER_SCOPE_CONTAINS;
}

static void audit_api_token_create_failure(const http_request_t *req,
                                           const user_t *requester,
                                           int64_t owner_user_id,
                                           const char *outcome,
                                           const char *reason) {
    char target[32];
    snprintf(target, sizeof(target), "%lld", (long long)owner_user_id);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type", "api_token.create");
        cJSON_AddStringToObject(details, "reason", reason);
        cJSON_AddNumberToObject(details, "owner_user_id",
                                (double)owner_user_id);
    }
    audit_log_append(req, requester, "api_token.create", "user", target,
                     outcome, details);
    cJSON_Delete(details);
}

void handle_post_user_api_token(const http_request_t *req,
                                http_response_t *res) {
    int64_t user_id = 0;
    char unused_uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_token_path(req, &user_id, unused_uuid, false, res)) return;
    user_t requester;
    if (!authorize_token_manager(req, res, user_id, &requester)) return;
    user_t target;
    if (db_auth_get_user_by_id(user_id, &target) != 0) {
        http_response_set_json_error(res, 404, "User not found");
        audit_api_token_create_failure(req, &requester, user_id, "failure",
                                       "owner_not_found");
        return;
    }
    cJSON *body = httpd_parse_json_body(req);
    const cJSON *description = cJSON_IsObject(body)
        ? cJSON_GetObjectItemCaseSensitive(body, "description") : NULL;
    const cJSON *expires_at = cJSON_IsObject(body)
        ? cJSON_GetObjectItemCaseSensitive(body, "expires_at") : NULL;
    double expiry_number = cJSON_IsNumber(expires_at)
        ? expires_at->valuedouble : 0;
    int64_t expiry = expiry_number > 0 &&
        expiry_number <= 9007199254740991.0 ? (int64_t)expiry_number : 0;
    uint64_t action_mask = 0;
    char scope_type[API_TOKEN_SCOPE_TYPE_MAX];
    char collection_uuid[CAMERA_UUID_STRING_SIZE];
    char *selector_json = NULL;
    if (!cJSON_IsObject(body) || !cJSON_IsString(description) ||
        !description->valuestring || description->valuestring[0] == '\0' ||
        strlen(description->valuestring) >= API_TOKEN_DESCRIPTION_MAX ||
        expiry <= 0 || (double)expiry != expiry_number) {
        http_response_set_json_error(res, 400,
                                     "Invalid API token request");
        cJSON_Delete(body);
        audit_api_token_create_failure(req, &requester, user_id, "failure",
                                       "invalid_request");
        return;
    }
    if (!parse_token_actions(body, &action_mask, res) ||
        !parse_token_scope(body, scope_type, sizeof(scope_type),
                           &selector_json, collection_uuid, res)) {
        free(selector_json);
        cJSON_Delete(body);
        audit_api_token_create_failure(req, &requester, user_id, "failure",
                                       "invalid_actions_or_scope");
        return;
    }
    /* The returned bearer secret must be contained by both its owner and the
     * requester. Scope is checked as well as action bits; dynamic selectors
     * and collections are only delegated from an equivalent or all scope. */
    requester_scope_result_t scope_result = token_scope_within_user(
        &target, action_mask, scope_type, selector_json, collection_uuid, res);
    if (scope_result == REQUESTER_SCOPE_CONTAINS && requester.id != user_id) {
        scope_result = token_scope_within_user(
            &requester, action_mask, scope_type, selector_json,
            collection_uuid, res);
    }
    if (scope_result != REQUESTER_SCOPE_CONTAINS) {
        free(selector_json);
        cJSON_Delete(body);
        audit_api_token_create_failure(
            req, &requester, user_id,
            scope_result == REQUESTER_SCOPE_ERROR ? "error" : "denied",
            scope_result == REQUESTER_SCOPE_ERROR
                ? "scope_resolution_failed" : "scope_exceeds_authority");
        return;
    }
    api_token_create_t input = {
        .user_id = user_id,
        .created_by_user_id = requester.id > 0 ? requester.id : user_id,
        .description = description->valuestring,
        .action_mask = action_mask,
        .scope_type = scope_type,
        .selector_json = selector_json,
        .collection_uuid = collection_uuid[0] ? collection_uuid : NULL,
        .expires_at = expiry,
    };
    api_token_t token;
    char secret[API_TOKEN_SECRET_MAX];
    db_api_token_result_t result =
        db_api_token_create(&input, &token, secret);
    free(selector_json);
    cJSON_Delete(body);
    if (result != DB_API_TOKEN_OK) {
        set_api_token_error(res, result);
        audit_api_token_create_failure(
            req, &requester, user_id,
            result == DB_API_TOKEN_ERROR ? "error" : "failure",
            "database_rejected_request");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *token_json = api_token_to_json(&token);
    cJSON *secret_json = cJSON_CreateString(secret);
    if (!root || !token_json || !secret_json) {
        cJSON_Delete(root);
        cJSON_Delete(token_json);
        cJSON_Delete(secret_json);
        db_api_token_revoke(user_id, token.uuid);
        secure_zero_memory(secret, sizeof(secret));
        http_response_set_json_error(res, 500, "Failed to create response");
        audit_api_token_create_failure(req, &requester, user_id, "error",
                                       "response_allocation_failed");
        return;
    }
    cJSON_AddItemToObject(root, "secret", secret_json);
    cJSON_AddItemToObject(root, "token", token_json);
    char *response_body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!response_body) {
        db_api_token_revoke(user_id, token.uuid);
        secure_zero_memory(secret, sizeof(secret));
        http_response_set_json_error(res, 500, "Failed to serialize response");
        audit_api_token_create_failure(req, &requester, user_id, "error",
                                       "response_serialization_failed");
        return;
    }
    if (http_response_set_json(res, 201, response_body) != 0) {
        db_api_token_revoke(user_id, token.uuid);
        secure_zero_memory(secret, sizeof(secret));
        free(response_body);
        http_response_set_json_error(res, 500, "Failed to create response");
        audit_api_token_create_failure(req, &requester, user_id, "error",
                                       "response_write_failed");
        return;
    }
    cJSON *audit_details = cJSON_CreateObject();
    if (audit_details) {
        cJSON_AddStringToObject(audit_details, "event_type",
                                "api_token.create");
        cJSON_AddNumberToObject(audit_details, "owner_user_id",
                                (double)user_id);
        cJSON_AddStringToObject(audit_details, "description",
                                token.description);
        cJSON_AddNumberToObject(audit_details, "expires_at",
                                (double)token.expires_at);
        cJSON_AddStringToObject(audit_details, "scope_type",
                                token.scope_type);
    }
    audit_log_append(req, &requester, "api_token.create", "api_token",
                     token.uuid, response_outcome(res), audit_details);
    cJSON_Delete(audit_details);
    secure_zero_memory(secret, sizeof(secret));
    free(response_body);
}

void handle_delete_user_api_token(const http_request_t *req,
                                  http_response_t *res) {
    int64_t user_id = 0;
    char token_uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_token_path(req, &user_id, token_uuid, true, res)) return;
    user_t requester;
    if (!authorize_token_manager(req, res, user_id, &requester)) return;
    db_api_token_result_t result =
        db_api_token_revoke(user_id, token_uuid);
    if (result != DB_API_TOKEN_OK) {
        set_api_token_error(res, result);
        audit_token_management_outcome(
            req, &requester, "api_token.revoke", "api_token", token_uuid,
            user_id, result == DB_API_TOKEN_ERROR ? "error" : "failure",
            result == DB_API_TOKEN_NOT_FOUND ? "token_not_found"
            : result == DB_API_TOKEN_INVALID ? "invalid_token_request"
            : result == DB_API_TOKEN_ERROR ? "database_revoke_failed"
            : "token_revoke_failed");
        return;
    }
    audit_token_management_outcome(
        req, &requester, "api_token.revoke", "api_token", token_uuid,
        user_id, "success", NULL);
    http_response_set_json(res, 200, "{\"success\":true}");
}

/* ------------------------------------------------------------------ */
/* Authorization groups                                               */
/* ------------------------------------------------------------------ */

/*
 * Split "/api/authorization/groups/{uuid}[/segment[/sub]]" into the group
 * uuid and the remainder after the group segment ("", "members",
 * "members/<id>", "grants", "grants/<uuid>").
 */
static bool extract_group_path(const http_request_t *req, char *uuid,
                               const char **rest, http_response_t *res) {
    char value[MAX_PATH_LENGTH];
    if (http_request_extract_path_param(req, "/api/authorization/groups/",
                                        value, sizeof(value)) != 0) {
        http_response_set_json_error(res, 400, "Invalid group path");
        return false;
    }
    char *separator = strchr(value, '/');
    char *group_part = value;
    *rest = "";
    if (separator) {
        *separator = '\0';
        *rest = separator + 1;
    }
    if (!valid_uuid(group_part)) {
        http_response_set_json_error(res, 400, "Invalid group UUID");
        return false;
    }
    safe_strcpy(uuid, group_part, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

static bool extract_group_uuid(const http_request_t *req, char *uuid,
                               http_response_t *res) {
    const char *rest = NULL;
    if (!extract_group_path(req, uuid, &rest, res) || rest[0] != '\0') {
        http_response_set_json_error(res, 400, "Invalid group path");
        return false;
    }
    return true;
}

static bool extract_group_members_path(const http_request_t *req,
                                       char *group_uuid, int64_t *user_id,
                                       http_response_t *res) {
    char uuid[CAMERA_UUID_STRING_SIZE];
    const char *rest = NULL;
    if (!extract_group_path(req, uuid, &rest, res)) return false;
    const char *prefix = "members";
    if (strncmp(rest, prefix, strlen(prefix)) != 0) {
        http_response_set_json_error(res, 400, "Invalid member path");
        return false;
    }
    const char *tail = rest + strlen(prefix);
    if (user_id) { /* DELETE: members/{user_id} */
        if (tail[0] != '/' || strchr(tail + 1, '/')) {
            http_response_set_json_error(res, 400, "Invalid member path");
            return false;
        }
        char *end = NULL;
        errno = 0;
        long long parsed = strtoll(tail + 1, &end, 10);
        if (errno == ERANGE || !end || *end != '\0' || parsed <= 0) {
            http_response_set_json_error(res, 400, "Invalid user ID");
            return false;
        }
        *user_id = (int64_t)parsed;
    } else {
        if (tail[0] != '\0') {
            http_response_set_json_error(res, 400, "Invalid member path");
            return false;
        }
    }
    safe_strcpy(group_uuid, uuid, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

static bool extract_group_grants_path(const http_request_t *req,
                                      char *group_uuid, char *grant_uuid,
                                      http_response_t *res) {
    char uuid[CAMERA_UUID_STRING_SIZE];
    const char *rest = NULL;
    if (!extract_group_path(req, uuid, &rest, res)) return false;
    const char *prefix = "grants";
    if (strncmp(rest, prefix, strlen(prefix)) != 0) {
        http_response_set_json_error(res, 400, "Invalid grant path");
        return false;
    }
    const char *tail = rest + strlen(prefix);
    if (grant_uuid) { /* DELETE: grants/{grant_uuid} */
        if (tail[0] != '/' || strchr(tail + 1, '/') || !valid_uuid(tail + 1)) {
            http_response_set_json_error(res, 400, "Invalid grant UUID");
            return false;
        }
        safe_strcpy(grant_uuid, tail + 1, CAMERA_UUID_STRING_SIZE, 0);
    } else if (tail[0] != '\0') {
        http_response_set_json_error(res, 400, "Invalid grants path");
        return false;
    }
    safe_strcpy(group_uuid, uuid, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

static cJSON *group_to_json(const authz_group_t *group) {
    cJSON *object = cJSON_CreateObject();
    if (!object) return NULL;
    cJSON_AddStringToObject(object, "uuid", group->uuid);
    cJSON_AddStringToObject(object, "name", group->name);
    cJSON_AddStringToObject(object, "description", group->description);
    cJSON_AddNumberToObject(object, "member_count",
                            (double)group->member_count);
    cJSON_AddNumberToObject(object, "grant_count",
                            (double)group->grant_count);
    cJSON_AddNumberToObject(object, "created_at", (double)group->created_at);
    cJSON_AddNumberToObject(object, "updated_at", (double)group->updated_at);
    return object;
}

static cJSON *member_to_json(const authz_group_member_t *member) {
    cJSON *object = cJSON_CreateObject();
    if (!object) return NULL;
    cJSON_AddNumberToObject(object, "user_id", (double)member->user_id);
    cJSON_AddStringToObject(object, "username", member->username);
    cJSON_AddNumberToObject(object, "added_at", (double)member->added_at);
    return object;
}

static cJSON *group_grant_to_json(const authz_group_grant_t *grant) {
    cJSON *object = cJSON_CreateObject();
    cJSON *scope = cJSON_CreateObject();
    if (!object || !scope) {
        cJSON_Delete(object);
        cJSON_Delete(scope);
        return NULL;
    }
    cJSON_AddStringToObject(object, "uuid", grant->uuid);
    cJSON_AddStringToObject(object, "role_uuid", grant->role_uuid);
    cJSON_AddStringToObject(object, "role", grant->role_name);
    cJSON_AddBoolToObject(object, "enabled", grant->enabled);
    cJSON_AddNumberToObject(object, "created_at", (double)grant->created_at);
    cJSON_AddNumberToObject(object, "updated_at", (double)grant->updated_at);
    if (grant->not_before[0]) {
        cJSON_AddStringToObject(object, "not_before", grant->not_before);
    } else {
        cJSON_AddNullToObject(object, "not_before");
    }
    if (grant->not_after[0]) {
        cJSON_AddStringToObject(object, "not_after", grant->not_after);
    } else {
        cJSON_AddNullToObject(object, "not_after");
    }
    if (grant->schedule_json[0]) {
        cJSON *schedule = cJSON_Parse(grant->schedule_json);
        if (schedule) {
            cJSON_AddItemToObject(object, "schedule_json", schedule);
        } else {
            cJSON_AddStringToObject(object, "schedule_json",
                                    grant->schedule_json);
        }
    } else {
        cJSON_AddNullToObject(object, "schedule_json");
    }
    cJSON_AddStringToObject(scope, "type", grant->scope_type);
    if (strcmp(grant->scope_type, "selector") == 0) {
        cJSON *selector = cJSON_Parse(grant->selector_json);
        if (!selector) {
            cJSON_Delete(object);
            cJSON_Delete(scope);
            return NULL;
        }
        cJSON_AddItemToObject(scope, "selector", selector);
    } else {
        cJSON_AddNullToObject(scope, "selector");
    }
    if (strcmp(grant->scope_type, "collection") == 0) {
        cJSON_AddStringToObject(scope, "collection_uuid",
                                grant->collection_uuid);
    } else {
        cJSON_AddNullToObject(scope, "collection_uuid");
    }
    cJSON_AddItemToObject(object, "scope", scope);
    return object;
}

static int64_t current_policy_version(void) {
    int64_t version = 0;
    if (db_authorization_get_policy_version(&version) != 0) return 0;
    return version;
}

static void audit_groups_event(const http_request_t *req,
                               const user_t *requester,
                               const char *action,
                               const char *target,
                               const char *outcome,
                               cJSON *details) {
    audit_log_append(req, requester, action, "group", target, outcome,
                     details);
}

void handle_get_authorization_groups(const http_request_t *req,
                                     http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    authz_group_t *groups = NULL;
    int count = 0;
    if (db_authz_groups_list(&groups, &count) != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to load groups");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        db_authz_groups_free(groups);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    for (int i = 0; i < count; i++) {
        cJSON *item = group_to_json(&groups[i]);
        if (!item) {
            cJSON_Delete(root);
            cJSON_Delete(items);
            db_authz_groups_free(groups);
            http_response_set_json_error(res, 500, "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    db_authz_groups_free(groups);
    cJSON_AddItemToObject(root, "groups", items);
    cJSON_AddNumberToObject(root, "count", count);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response(res, root);
}

void handle_post_authorization_group(const http_request_t *req,
                                     http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    cJSON *body = httpd_parse_json_body(req);
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Request body must be an object");
        return;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(body, "name");
    const cJSON *description =
        cJSON_GetObjectItemCaseSensitive(body, "description");
    if (!cJSON_IsString(name) || !name->valuestring ||
        !contains_non_space(name->valuestring) ||
        strlen(name->valuestring) >= AUTHZ_GROUP_NAME_MAX) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Invalid group name");
        return;
    }
    if (description &&
        (!cJSON_IsString(description) || !description->valuestring ||
         strlen(description->valuestring) >= AUTHZ_GROUP_DESCRIPTION_MAX)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Invalid group description");
        return;
    }
    char uuid[CAMERA_UUID_STRING_SIZE];
    db_authorization_result_t result = db_authz_group_create(
        name->valuestring,
        description ? description->valuestring : "",
        uuid);
    cJSON_Delete(body);
    if (result == DB_AUTHORIZATION_CONFLICT) {
        http_response_set_json_error(res, 409,
                                     "A group with that name already exists");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to create group");
        return;
    }
    authz_group_t group;
    if (db_authz_group_get(uuid, &group) != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to reload group");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *group_json = group_to_json(&group);
    if (!root || !group_json) {
        cJSON_Delete(root);
        cJSON_Delete(group_json);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddItemToObject(root, "group", group_json);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response_status(res, 201, root);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.create");
        cJSON_AddStringToObject(details, "name", group.name);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.create",
                       uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_put_authorization_group(const http_request_t *req,
                                    http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_uuid(req, uuid, res)) return;
    cJSON *body = httpd_parse_json_body(req);
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Request body must be an object");
        return;
    }
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(body, "name");
    const cJSON *description =
        cJSON_GetObjectItemCaseSensitive(body, "description");
    if (!name && !description) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400,
                                     "Provide name and/or description");
        return;
    }
    if (name &&
        (!cJSON_IsString(name) || !name->valuestring ||
         !contains_non_space(name->valuestring) ||
         strlen(name->valuestring) >= AUTHZ_GROUP_NAME_MAX)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Invalid group name");
        return;
    }
    if (description &&
        (!cJSON_IsString(description) || !description->valuestring ||
         strlen(description->valuestring) >= AUTHZ_GROUP_DESCRIPTION_MAX)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Invalid group description");
        return;
    }
    db_authorization_result_t result = db_authz_group_update(
        uuid,
        name ? name->valuestring : NULL,
        description ? description->valuestring : NULL);
    cJSON_Delete(body);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group not found");
        return;
    }
    if (result == DB_AUTHORIZATION_CONFLICT) {
        http_response_set_json_error(res, 409,
                                     "A group with that name already exists");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to update group");
        return;
    }
    authz_group_t group;
    if (db_authz_group_get(uuid, &group) != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to reload group");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *group_json = group_to_json(&group);
    if (!root || !group_json) {
        cJSON_Delete(root);
        cJSON_Delete(group_json);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddItemToObject(root, "group", group_json);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response(res, root);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.update");
        cJSON_AddStringToObject(details, "name", group.name);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.update",
                       uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_delete_authorization_group(const http_request_t *req,
                                       http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_uuid(req, uuid, res)) return;
    int64_t members_deleted = 0, grants_deleted = 0;
    db_authorization_result_t result =
        db_authz_group_delete(uuid, &members_deleted, &grants_deleted);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group not found");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to delete group");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddBoolToObject(root, "success", true);
    cJSON_AddNumberToObject(root, "deleted_members", (double)members_deleted);
    cJSON_AddNumberToObject(root, "deleted_grants", (double)grants_deleted);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response(res, root);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.delete");
        cJSON_AddNumberToObject(details, "deleted_members",
                                (double)members_deleted);
        cJSON_AddNumberToObject(details, "deleted_grants",
                                (double)grants_deleted);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.delete",
                       uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_get_authorization_group_members(const http_request_t *req,
                                            http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_members_path(req, uuid, NULL, res)) return;
    authz_group_member_t *members = NULL;
    int count = 0;
    db_authorization_result_t result =
        db_authz_group_members_list(uuid, &members, &count);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group not found");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to load group members");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        db_authz_group_members_free(members);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    for (int i = 0; i < count; i++) {
        cJSON *item = member_to_json(&members[i]);
        if (!item) {
            cJSON_Delete(root);
            cJSON_Delete(items);
            db_authz_group_members_free(members);
            http_response_set_json_error(res, 500, "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    db_authz_group_members_free(members);
    cJSON_AddStringToObject(root, "group_uuid", uuid);
    cJSON_AddItemToObject(root, "members", items);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response(res, root);
}

void handle_post_authorization_group_member(const http_request_t *req,
                                            http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_members_path(req, uuid, NULL, res)) return;
    cJSON *body = httpd_parse_json_body(req);
    const cJSON *user_id_item = cJSON_IsObject(body)
        ? cJSON_GetObjectItemCaseSensitive(body, "user_id") : NULL;
    double raw_id = cJSON_IsNumber(user_id_item) ? user_id_item->valuedouble
                                                 : 0;
    int64_t user_id = (raw_id >= 1 && raw_id <= 9007199254740991.0 &&
                       (double)(int64_t)raw_id == raw_id)
        ? (int64_t)raw_id : 0;
    cJSON_Delete(body);
    if (user_id <= 0) {
        http_response_set_json_error(res, 400, "user_id must be a positive integer");
        return;
    }
    db_authorization_result_t result = db_authz_group_member_add(uuid, user_id);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group or user not found");
        return;
    }
    if (result == DB_AUTHORIZATION_CONFLICT) {
        http_response_set_json_error(res, 409,
                                     "User is already a member of the group");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to add member");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    if (root) {
        cJSON_AddBoolToObject(root, "success", true);
        cJSON_AddNumberToObject(root, "user_id", (double)user_id);
        cJSON_AddStringToObject(root, "group_uuid", uuid);
        cJSON_AddNumberToObject(root, "policy_version",
                                (double)current_policy_version());
        set_json_response_status(res, 201, root);
    } else {
        http_response_set_json_error(res, 500, "Failed to create response");
    }
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.member_add");
        cJSON_AddNumberToObject(details, "user_id", (double)user_id);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.member_add",
                       uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_delete_authorization_group_member(const http_request_t *req,
                                              http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    int64_t user_id = 0;
    if (!extract_group_members_path(req, uuid, &user_id, res)) return;
    db_authorization_result_t result = db_authz_group_member_remove(uuid, user_id);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404,
                                     "Group or membership not found");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to remove member");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    if (root) {
        cJSON_AddBoolToObject(root, "success", true);
        cJSON_AddNumberToObject(root, "user_id", (double)user_id);
        cJSON_AddStringToObject(root, "group_uuid", uuid);
        cJSON_AddNumberToObject(root, "policy_version",
                                (double)current_policy_version());
        set_json_response(res, root);
    } else {
        http_response_set_json_error(res, 500, "Failed to create response");
    }
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.member_remove");
        cJSON_AddNumberToObject(details, "user_id", (double)user_id);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.member_remove",
                       uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_get_authorization_group_grants(const http_request_t *req,
                                           http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_grants_path(req, uuid, NULL, res)) return;
    authz_group_grant_t *grants = NULL;
    int count = 0;
    db_authorization_result_t result =
        db_authz_group_grants_list(uuid, &grants, &count);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group not found");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to load group grants");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *items = cJSON_CreateArray();
    if (!root || !items) {
        cJSON_Delete(root);
        cJSON_Delete(items);
        db_authz_group_grants_free(grants);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    for (int i = 0; i < count; i++) {
        cJSON *item = group_grant_to_json(&grants[i]);
        if (!item) {
            cJSON_Delete(root);
            cJSON_Delete(items);
            db_authz_group_grants_free(grants);
            http_response_set_json_error(res, 500, "Failed to create response");
            return;
        }
        cJSON_AddItemToArray(items, item);
    }
    db_authz_group_grants_free(grants);
    cJSON_AddStringToObject(root, "group_uuid", uuid);
    cJSON_AddItemToObject(root, "grants", items);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response(res, root);
}

/*
 * Parse the scope portion of a group-grant request body into the shared
 * grant input shape. Returns false and sets res on failure.
 */
static bool parse_group_grant_scope(const cJSON *body,
                                    authz_expiry_grant_input_t *out,
                                    http_response_t *res) {
    memset(out, 0, sizeof(*out));
    const cJSON *role_uuid = cJSON_GetObjectItemCaseSensitive(body, "role_uuid");
    const cJSON *scope_type = cJSON_GetObjectItemCaseSensitive(body, "scope_type");
    if (!cJSON_IsString(role_uuid) || !valid_uuid(role_uuid->valuestring) ||
        !cJSON_IsString(scope_type) ||
        (strcmp(scope_type->valuestring, "all") != 0 &&
         strcmp(scope_type->valuestring, "selector") != 0 &&
         strcmp(scope_type->valuestring, "collection") != 0)) {
        http_response_set_json_error(res, 400,
            "role_uuid must be a UUID and scope_type must be one of all, selector, collection");
        return false;
    }
    safe_strcpy(out->grant.role_uuid, role_uuid->valuestring,
                sizeof(out->grant.role_uuid), 0);
    safe_strcpy(out->grant.scope_type, scope_type->valuestring,
                sizeof(out->grant.scope_type), 0);

    const cJSON *selector_direct = cJSON_GetObjectItemCaseSensitive(body, "selector");
    const cJSON *selector_json = cJSON_GetObjectItemCaseSensitive(body,
                                                                  "selector_json");
    const cJSON *collection_uuid = cJSON_GetObjectItemCaseSensitive(body,
                                                                    "collection_uuid");
    const cJSON *selector = selector_direct ? selector_direct : selector_json;
    if (selector_direct && selector_json && !cJSON_IsNull(selector_direct) &&
        !cJSON_IsNull(selector_json)) {
        http_response_set_json_error(res, 400,
                                     "Provide either selector or selector_json, not both");
        return false;
    }
    /* A selector_json given as a raw JSON string is accepted as-is. */
    const cJSON *selector_obj = cJSON_IsString(selector) ? NULL : selector;
    const char *selector_str = NULL;
    char *serialized = NULL;
    if (selector_obj && !cJSON_IsNull(selector_obj)) {
        serialized = cJSON_PrintUnformatted(selector_obj);
        selector_str = serialized;
    } else if (cJSON_IsString(selector)) {
        selector_str = selector->valuestring;
    }

    if (strcmp(scope_type->valuestring, "all") == 0) {
        if ((selector && !cJSON_IsNull(selector)) ||
            (collection_uuid && !cJSON_IsNull(collection_uuid))) {
            free(serialized);
            http_response_set_json_error(res, 400,
                "All-camera grants cannot include a selector or collection");
            return false;
        }
        return true;
    }
    if (strcmp(scope_type->valuestring, "collection") == 0) {
        if ((selector && !cJSON_IsNull(selector)) ||
            !cJSON_IsString(collection_uuid) ||
            !valid_uuid(collection_uuid->valuestring)) {
            free(serialized);
            http_response_set_json_error(res, 400,
                "Collection grants require a valid collection_uuid and no selector");
            return false;
        }
        safe_strcpy(out->grant.collection_uuid, collection_uuid->valuestring,
                    sizeof(out->grant.collection_uuid), 0);
        return true;
    }
    /* selector scope */
    if (collection_uuid && !cJSON_IsNull(collection_uuid)) {
        free(serialized);
        http_response_set_json_error(res, 400,
                                     "Selector grants cannot include a collection");
        return false;
    }
    if (!selector_str || selector_str[0] == '\0') {
        free(serialized);
        http_response_set_json_error(res, 400,
                                     "Selector grants require a selector");
        return false;
    }
    if (strlen(selector_str) >= sizeof(out->grant.selector_json)) {
        free(serialized);
        http_response_set_json_error(res, 400, "Grant selector is too large");
        return false;
    }
    safe_strcpy(out->grant.selector_json, selector_str,
                sizeof(out->grant.selector_json), 0);
    free(serialized);
    return true;
}

void handle_post_authorization_group_grant(const http_request_t *req,
                                           http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_grants_path(req, group_uuid, NULL, res)) return;
    cJSON *body = httpd_parse_json_body(req);
    if (!cJSON_IsObject(body)) {
        cJSON_Delete(body);
        http_response_set_json_error(res, 400, "Request body must be an object");
        return;
    }
    authz_expiry_grant_input_t input;
    if (!parse_group_grant_scope(body, &input, res)) {
        cJSON_Delete(body);
        return;
    }
    grant_window_t window;
    if (!parse_grant_window(body, &window, res)) {
        cJSON_Delete(body);
        return;
    }
    memcpy(input.not_before, window.not_before, sizeof(input.not_before));
    memcpy(input.not_after, window.not_after, sizeof(input.not_after));
    memcpy(input.schedule_json, window.schedule_json,
           sizeof(input.schedule_json));
    cJSON_Delete(body);

    /* The granting manager may only hand out authority they hold themselves. */
    authz_expiry_grant_input_t single[1] = { input };
    grant_authority_result_t authority =
        grants_within_requester_authority(&requester, single, 1, res);
    if (authority != GRANT_AUTHORITY_OK) {
        return; /* response already set */
    }

    char grant_uuid[CAMERA_UUID_STRING_SIZE];
    db_authorization_result_t result =
        db_authz_group_grant_create(group_uuid, &input, grant_uuid);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Group not found");
        return;
    }
    if (result == DB_AUTHORIZATION_INVALID) {
        http_response_set_json_error(res, 400,
                                     "Invalid grant (check role, scope, selector and window)");
        return;
    }
    if (result == DB_AUTHORIZATION_CONFLICT) {
        http_response_set_json_error(res, 409,
                                     "An identical grant already exists for this group");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to create group grant");
        return;
    }
    authz_group_grant_t *grants = NULL;
    int count = 0;
    cJSON *grant_json = NULL;
    if (db_authz_group_grants_list(group_uuid, &grants, &count) ==
        DB_AUTHORIZATION_OK) {
        for (int i = 0; i < count; i++) {
            if (strcmp(grants[i].uuid, grant_uuid) == 0) {
                grant_json = group_grant_to_json(&grants[i]);
                break;
            }
        }
        db_authz_group_grants_free(grants);
    }
    cJSON *root = cJSON_CreateObject();
    if (!root || !grant_json) {
        cJSON_Delete(root);
        cJSON_Delete(grant_json);
        http_response_set_json_error(res, 500, "Failed to create response");
        return;
    }
    cJSON_AddItemToObject(root, "grant", grant_json);
    cJSON_AddNumberToObject(root, "policy_version",
                            (double)current_policy_version());
    set_json_response_status(res, 201, root);
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.grant_create");
        cJSON_AddStringToObject(details, "role_uuid", input.grant.role_uuid);
        cJSON_AddStringToObject(details, "scope_type",
                                input.grant.scope_type);
        cJSON_AddStringToObject(details, "grant_uuid", grant_uuid);
        if (input.not_before[0]) {
            cJSON_AddStringToObject(details, "not_before", input.not_before);
        }
        if (input.not_after[0]) {
            cJSON_AddStringToObject(details, "not_after", input.not_after);
        }
        if (input.schedule_json[0]) {
            cJSON_AddStringToObject(details, "schedule_json",
                                    input.schedule_json);
        }
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.grant_create",
                       group_uuid, response_outcome(res), details);
    cJSON_Delete(details);
}

void handle_delete_authorization_group_grant(const http_request_t *req,
                                             http_response_t *res) {
    user_t requester;
    if (!authorize_policy_manager(req, res, &requester)) return;
    char group_uuid[CAMERA_UUID_STRING_SIZE];
    char grant_uuid[CAMERA_UUID_STRING_SIZE];
    if (!extract_group_grants_path(req, group_uuid, grant_uuid, res)) return;
    db_authorization_result_t result =
        db_authz_group_grant_delete(group_uuid, grant_uuid);
    if (result == DB_AUTHORIZATION_NOT_FOUND) {
        http_response_set_json_error(res, 404, "Grant not found");
        return;
    }
    if (result != DB_AUTHORIZATION_OK) {
        http_response_set_json_error(res, 500, "Failed to delete grant");
        return;
    }
    cJSON *root = cJSON_CreateObject();
    if (root) {
        cJSON_AddBoolToObject(root, "success", true);
        cJSON_AddStringToObject(root, "group_uuid", group_uuid);
        cJSON_AddStringToObject(root, "grant_uuid", grant_uuid);
        cJSON_AddNumberToObject(root, "policy_version",
                                (double)current_policy_version());
        set_json_response(res, root);
    } else {
        http_response_set_json_error(res, 500, "Failed to create response");
    }
    cJSON *details = cJSON_CreateObject();
    if (details) {
        cJSON_AddStringToObject(details, "event_type",
                                "authorization.groups.grant_delete");
        cJSON_AddStringToObject(details, "grant_uuid", grant_uuid);
        cJSON_AddNumberToObject(details, "policy_version",
                                (double)current_policy_version());
    }
    audit_groups_event(req, &requester, "authorization.groups.grant_delete",
                       group_uuid, response_outcome(res), details);
    cJSON_Delete(details);
}
