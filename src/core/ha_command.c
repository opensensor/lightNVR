/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 *
 * Inbound Home Assistant MQTT command handling for the LightNVR discovery
 * entities (G12B). Commands are executed against a dedicated scoped API
 * token provisioned into system_settings, so every command is authorized
 * and audited exactly like a REST call made with that token.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <cjson/cJSON.h>

#include "core/ha_command.h"

#include "core/config.h"
#include "core/ha_discovery.h"
#include "core/logger.h"
#include "core/mqtt_client.h"
#include "core/url_utils.h"
#include "database/db_api_tokens.h"
#include "database/db_auth.h"
#include "database/db_fleet_query.h"
#include "database/db_streams.h"
#include "database/db_system_settings.h"
#include "utils/memory.h"
#include "utils/strings.h"
#include "utils/uuid.h"
#include "video/onvif_ptz.h"
#include "video/sight_health.h"
#include "video/stream_manager.h"
#include "web/audit_log.h"
#include "web/request_response.h"

#ifdef ENABLE_MQTT
#include <mosquitto.h>
#endif

#define HA_COMMAND_ENABLED_KEY "ha_commands_enabled"
#define HA_COMMAND_TOKEN_UUID_KEY "ha_command_token_uuid"
#define HA_COMMAND_TOKEN_DESCRIPTION "home-assistant"
#define HA_COMMAND_DENY_LOG_INTERVAL_SEC 60
#define HA_COMMAND_MAX_STREAMS 64
#define HA_COMMAND_PAYLOAD_MAX 256
#define HA_COMMAND_SLUG_MAX HA_DISCOVERY_NAME_MAX

/* ------------------------------------------------------------------ */
/* Setting helpers                                                     */
/* ------------------------------------------------------------------ */

static bool read_enabled_setting(void) {
    char value[8] = {0};
    if (db_get_system_setting(HA_COMMAND_ENABLED_KEY, value,
                              sizeof(value)) != 0) {
        return false;
    }
    return strcmp(value, "1") == 0;
}

bool ha_command_enabled(void) {
    return read_enabled_setting();
}

static bool read_token_uuid(char uuid[CAMERA_UUID_STRING_SIZE]) {
    char value[CAMERA_UUID_STRING_SIZE] = {0};
    if (db_get_system_setting(HA_COMMAND_TOKEN_UUID_KEY, value,
                              sizeof(value)) != 0) {
        return false;
    }
    if (value[0] == '\0') {
        return false;
    }
    safe_strcpy(uuid, value, CAMERA_UUID_STRING_SIZE, 0);
    return true;
}

/* ------------------------------------------------------------------ */
/* Scoped token provisioning                                           */
/* ------------------------------------------------------------------ */

int ha_command_enable(const user_t *actor) {
    if (!actor || actor->id <= 0) {
        log_error("MQTT HA: cannot enable HA commands without an acting user");
        return -1;
    }

    /* Already enabled with a live token: nothing to do. */
    char uuid[CAMERA_UUID_STRING_SIZE] = {0};
    if (read_enabled_setting() && read_token_uuid(uuid)) {
        api_token_t existing;
        if (db_api_token_get_active(uuid, &existing) == DB_API_TOKEN_OK) {
            return 0;
        }
    }

    /* Rotate: revoke any previous token before minting a new one. */
    if (read_token_uuid(uuid)) {
        api_token_t old;
        if (db_api_token_get_active(uuid, &old) == DB_API_TOKEN_OK) {
            (void)db_api_token_revoke(old.user_id, uuid);
        }
    }

    api_token_create_t input;
    memset(&input, 0, sizeof(input));
    input.user_id = actor->id;
    input.created_by_user_id = actor->id;
    input.description = HA_COMMAND_TOKEN_DESCRIPTION;
    input.action_mask = authorization_action_bit(AUTHZ_CAMERA_CONFIGURE) |
                        authorization_action_bit(AUTHZ_PTZ_CONTROL);
    input.scope_type = "all";
    input.expires_at = (int64_t)time(NULL) + (int64_t)API_TOKEN_MAX_LIFETIME_SECONDS;

    api_token_t token;
    char secret[API_TOKEN_SECRET_MAX];
    if (db_api_token_create(&input, &token, secret) != DB_API_TOKEN_OK) {
        secure_zero_memory(secret, sizeof(secret));
        log_error("MQTT HA: failed to create scoped 'home-assistant' token");
        return -1;
    }
    /* The secret is never needed again: commands authorize against the
     * stored token UUID. Wipe it rather than let it linger in memory. */
    secure_zero_memory(secret, sizeof(secret));

    if (db_set_system_setting(HA_COMMAND_TOKEN_UUID_KEY, token.uuid) != 0 ||
        db_set_system_setting(HA_COMMAND_ENABLED_KEY, "1") != 0) {
        log_error("MQTT HA: failed to persist HA command token settings");
        /* Do not leave an enabled flag pointing at a token we could not
         * register; revoke the fresh token so the feature stays closed. */
        (void)db_api_token_revoke(actor->id, token.uuid);
        (void)db_set_system_setting(HA_COMMAND_ENABLED_KEY, "0");
        return -1;
    }
    return 0;
}

int ha_command_disable(const user_t *actor) {
    (void)actor;
    char uuid[CAMERA_UUID_STRING_SIZE];
    if (read_token_uuid(uuid)) {
        api_token_t token;
        if (db_api_token_get_active(uuid, &token) == DB_API_TOKEN_OK) {
            db_api_token_result_t rc = db_api_token_revoke(token.user_id, uuid);
            if (rc != DB_API_TOKEN_OK && rc != DB_API_TOKEN_NOT_FOUND) {
                log_error("MQTT HA: failed to revoke HA command token (rc=%d)", rc);
                return -1;
            }
        }
    }
    if (db_set_system_setting(HA_COMMAND_ENABLED_KEY, "0") != 0) {
        return -1;
    }
    (void)db_set_system_setting(HA_COMMAND_TOKEN_UUID_KEY, "");
    return 0;
}

/* ------------------------------------------------------------------ */
/* Authorization                                                       */
/* ------------------------------------------------------------------ */

ha_command_authz_result_t ha_command_authorize(authorization_action_t action,
                                               const char *stream_name,
                                               user_t *user_out,
                                               fleet_camera_t *camera_out,
                                               authorization_evaluation_t *evaluation_out) {
    if (user_out) memset(user_out, 0, sizeof(*user_out));
    if (camera_out) memset(camera_out, 0, sizeof(*camera_out));
    if (evaluation_out) memset(evaluation_out, 0, sizeof(*evaluation_out));
    if (!stream_name || stream_name[0] == '\0') {
        return HA_AUTHZ_UNKNOWN_STREAM;
    }
    if (!read_enabled_setting()) {
        return HA_AUTHZ_DISABLED;
    }
    char uuid[CAMERA_UUID_STRING_SIZE] = {0};
    if (!read_token_uuid(uuid)) {
        return HA_AUTHZ_NO_TOKEN;
    }
    api_token_t token;
    if (db_api_token_get_active(uuid, &token) != DB_API_TOKEN_OK) {
        return HA_AUTHZ_NO_TOKEN;
    }
    user_t user;
    if (db_auth_get_user_by_id(token.user_id, &user) != 0 || !user.is_active) {
        return HA_AUTHZ_NO_TOKEN;
    }
    /* Same principal shape as the scoped-token branch of
     * get_authenticated_user() in httpd_utils.c. */
    user.authenticated_via_scoped_token = true;
    safe_strcpy(user.api_token_uuid, token.uuid, sizeof(user.api_token_uuid), 0);
    safe_strcpy(user.authentication_method, "scoped_token",
                sizeof(user.authentication_method), 0);

    fleet_camera_t camera;
    memset(&camera, 0, sizeof(camera));
    int rc = db_fleet_camera_find_by_name_readonly(stream_name, &camera);
    if (rc == 1) {
        return HA_AUTHZ_UNKNOWN_STREAM;
    }
    if (rc != 0) {
        log_error("MQTT HA: fleet lookup failed for stream '%s'", stream_name);
        return HA_AUTHZ_ERROR;
    }

    authorization_evaluation_t evaluation;
    memset(&evaluation, 0, sizeof(evaluation));
    if (authorization_evaluate(&user, action, &camera, &evaluation) != 0) {
        log_error("MQTT HA: authorization evaluation failed for stream '%s'",
                  stream_name);
        return HA_AUTHZ_ERROR;
    }
    if (evaluation.decision != AUTHZ_DECISION_ALLOW) {
        return HA_AUTHZ_DENIED;
    }

    if (user_out) *user_out = user;
    if (camera_out) *camera_out = camera;
    if (evaluation_out) *evaluation_out = evaluation;
    return HA_AUTHZ_OK;
}

/* ------------------------------------------------------------------ */
/* Auditing                                                            */
/* ------------------------------------------------------------------ */

static void audit_command(const char *operation, const char *topic,
                          const char *payload, const char *stream_name,
                          const fleet_camera_t *camera,
                          const user_t *user,
                          const char *outcome, const char *reason) {
    http_request_t req;
    http_request_init(&req);
    safe_strcpy(req.method_str, "MQTT", sizeof(req.method_str), 0);
    req.method = HTTP_METHOD_UNKNOWN;
    if (topic) {
        safe_strcpy(req.path, topic, sizeof(req.path), 0);
    } else {
        safe_strcpy(req.path, "/mqtt", sizeof(req.path), 0);
    }
    safe_strcpy(req.uri, req.path, sizeof(req.uri), 0);
    /* Loopback literal: passes the effective-IP parsing in the audit path. */
    safe_strcpy(req.client_ip, "127.0.0.1", sizeof(req.client_ip), 0);
    if (lightnvr_uuid_generate_v4(req.request_id) != 0) {
        req.request_id[0] = '\0';
    }

    cJSON *ctx = cJSON_CreateObject();
    if (ctx) {
        if (topic) cJSON_AddStringToObject(ctx, "entity", topic);
        if (payload) {
            char bounded[65];
            size_t i = 0;
            for (; payload[i] != '\0' && i < sizeof(bounded) - 1; i++) {
                unsigned char c = (unsigned char)payload[i];
                bounded[i] = (c < 0x20 || c > 0x7e) ? '?' : (char)c;
            }
            bounded[i] = '\0';
            cJSON_AddStringToObject(ctx, "payload", bounded);
        }
        if (stream_name) cJSON_AddStringToObject(ctx, "stream", stream_name);
        if (reason) cJSON_AddStringToObject(ctx, "reason", reason);
    }

    const char *target_uuid =
        (camera && camera->camera_uuid[0] != '\0') ? camera->camera_uuid : NULL;
    audit_log_operation(&req, user, "ha.command",
                        camera ? "camera" : "stream", target_uuid,
                        operation, outcome, ctx);
    cJSON_Delete(ctx);
}

static void log_reject_rate_limited(const char *topic, const char *reason) {
    static time_t last_log = 0;
    time_t now = time(NULL);
    if (last_log == 0 || now - last_log >= HA_COMMAND_DENY_LOG_INTERVAL_SEC) {
        log_warn("MQTT HA: command on '%s' rejected (%s); further rejections suppressed for %ds",
                 topic ? topic : "?", reason ? reason : "unknown",
                 HA_COMMAND_DENY_LOG_INTERVAL_SEC);
        last_log = now;
    }
}

/* ------------------------------------------------------------------ */
/* Topic parsing                                                       */
/* ------------------------------------------------------------------ */

typedef enum {
    HA_CMD_NONE = 0,
    HA_CMD_RECORDING,
    HA_CMD_DETECTION,
    HA_CMD_PTZ_PRESET
} ha_command_kind_t;

typedef struct {
    ha_command_kind_t kind;
    char slug[HA_COMMAND_SLUG_MAX];
    char preset[HA_COMMAND_SLUG_MAX]; /* HA_CMD_PTZ_PRESET only */
} ha_command_target_t;

static bool valid_slug(const char *s, size_t len) {
    if (len == 0 || len >= HA_COMMAND_SLUG_MAX) return false;
    for (size_t i = 0; i < len; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

static void copy_slug(char *dst, const char *src, size_t len) {
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static bool parse_command_topic(const char *topic, ha_command_target_t *out) {
    memset(out, 0, sizeof(*out));
    const char *prefix = g_config.mqtt_topic_prefix[0] != '\0'
                             ? g_config.mqtt_topic_prefix
                             : "lightnvr";
    char base[256];
    int written = snprintf(base, sizeof(base), "%s/lightnvr/", prefix);
    if (written < 0 || (size_t)written >= sizeof(base)) {
        return false;
    }
    size_t base_len = strlen(base);
    if (strncmp(topic, base, base_len) != 0) {
        return false;
    }
    const char *rest = topic + base_len;
    const char *slash = strchr(rest, '/');
    if (!slash) return false;
    size_t slug_len = (size_t)(slash - rest);
    if (!valid_slug(rest, slug_len)) return false;
    copy_slug(out->slug, rest, slug_len);

    const char *tail = slash + 1;
    if (strcmp(tail, "recording/set") == 0) {
        out->kind = HA_CMD_RECORDING;
        return true;
    }
    if (strcmp(tail, "detection/set") == 0) {
        out->kind = HA_CMD_DETECTION;
        return true;
    }
    if (strncmp(tail, "preset/", 7) == 0) {
        const char *preset = tail + 7;
        const char *end = strstr(preset, "/press");
        if (!end || strcmp(end, "/press") != 0) return false;
        size_t plen = (size_t)(end - preset);
        if (!valid_slug(preset, plen)) return false;
        copy_slug(out->preset, preset, plen);
        out->kind = HA_CMD_PTZ_PRESET;
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Payload handling                                                    */
/* ------------------------------------------------------------------ */

static void trim_payload(const void *payload, size_t payload_len,
                         char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    size_t len = payload ? payload_len : 0;
    if (len >= HA_COMMAND_PAYLOAD_MAX) len = HA_COMMAND_PAYLOAD_MAX - 1;
    char buf[HA_COMMAND_PAYLOAD_MAX];
    if (len > 0) memcpy(buf, payload, len);
    buf[len] = '\0';
    /* trim leading/trailing whitespace */
    char *start = buf;
    while (*start && isspace((unsigned char)*start)) start++;
    char *end = start + strlen(start);
    while (end > start && isspace((unsigned char)*(end - 1))) --end;
    size_t n = (size_t)(end - start);
    if (n >= out_size) n = out_size - 1;
    memcpy(out, start, n);
    out[n] = '\0';
}

/* Returns 1 for ON, 0 for OFF, -1 for invalid (switch payloads only). */
static int parse_on_off(const char *text) {
    if (strcasecmp(text, "on") == 0) return 1;
    if (strcasecmp(text, "off") == 0) return 0;
    return -1;
}

static bool parse_press(const char *text) {
    if (text[0] == '\0') return true;             /* empty payload is valid */
    if (strcasecmp(text, "press") == 0) return true;
    /* Tolerate a literal "{}" object payload. */
    if (strcmp(text, "{}") == 0) return true;
    return false;
}

/* ------------------------------------------------------------------ */
/* Stream helpers                                                      */
/* ------------------------------------------------------------------ */

static bool resolve_stream_by_slug(const char *slug, stream_config_t *out) {
    int max_streams = g_config.max_streams > 0 ? g_config.max_streams : 16;
    if (max_streams > HA_COMMAND_MAX_STREAMS) max_streams = HA_COMMAND_MAX_STREAMS;
    stream_config_t *list = calloc((size_t)max_streams, sizeof(*list));
    if (!list) return false;
    int count = get_all_stream_configs(list, max_streams);
    bool found = false;
    for (int i = 0; i < count; i++) {
        char candidate[HA_COMMAND_SLUG_MAX];
        ha_discovery_slug(list[i].name, candidate, sizeof(candidate));
        if (strcmp(candidate, slug) == 0) {
            *out = list[i];
            found = true;
            break;
        }
    }
    free(list);
    return found;
}

static int apply_stream_toggle(const stream_config_t *current,
                               bool detection, bool enable) {
    stream_config_t updated = *current;
    if (detection) {
        updated.detection_based_recording = enable;
    } else {
        updated.record = enable;
    }

    stream_handle_t handle = get_stream_by_name(current->name);
    if (detection) {
        /* The runtime helper persists the flag and manages the detection
         * thread (start/stop + annotation-only mode). Fall back to a plain
         * persist when the stream is not running. */
        if (handle) {
            return set_stream_detection_recording(handle, enable,
                                                  updated.detection_model);
        }
        return update_stream_config(current->name, &updated);
    }
    if (update_stream_config(current->name, &updated) != 0) {
        return -1;
    }
    if (handle && set_stream_recording(handle, enable) != 0) {
        log_warn("MQTT HA: runtime recording toggle for '%s' failed (persisted)",
                 current->name);
    }
    return 0;
}

static int goto_preset(const stream_config_t *config, const char *preset_slug) {
    if (!config->ptz_enabled) {
        log_warn("MQTT HA: PTZ not enabled for stream '%s'", config->name);
        return -2;
    }
    char device_url[MAX_URL_LENGTH];
    if (url_build_onvif_service_url(config->url, config->onvif_port,
                                    "/onvif/device_service",
                                    device_url, sizeof(device_url)) != 0) {
        return -3;
    }
    char ptz_url[512];
    if (onvif_ptz_get_service_url(device_url, config->onvif_username,
                                  config->onvif_password, ptz_url,
                                  sizeof(ptz_url)) != 0) {
        return -4;
    }
    const char *profile = config->onvif_profile[0] != '\0'
                              ? config->onvif_profile
                              : "Profile_1";
    onvif_ptz_preset_t presets[HA_DISCOVERY_MAX_PRESETS];
    int count = onvif_ptz_get_presets(ptz_url, profile,
                                      config->onvif_username,
                                      config->onvif_password,
                                      presets, HA_DISCOVERY_MAX_PRESETS);
    if (count < 0) {
        return -5;
    }
    for (int i = 0; i < count; i++) {
        const char *source = presets[i].name[0] != '\0' ? presets[i].name
                                                        : presets[i].token;
        char slug[HA_COMMAND_SLUG_MAX];
        ha_discovery_slug(source, slug, sizeof(slug));
        if (strcmp(slug, preset_slug) != 0) {
            continue;
        }
        sight_health_note_ptz_activity(config->name);
        if (onvif_ptz_goto_preset(ptz_url, profile,
                                  config->onvif_username,
                                  config->onvif_password,
                                  presets[i].token) != 0) {
            return -6;
        }
        return 0;
    }
    return -7;
}

void ha_command_publish_state(const char *stream_name) {
    stream_config_t config;
    if (get_stream_config_by_name(stream_name, &config) != 0) {
        log_warn("MQTT HA: cannot re-read stream '%s' for state publish",
                 stream_name);
        return;
    }
    char slug[HA_COMMAND_SLUG_MAX];
    ha_discovery_slug(stream_name, slug, sizeof(slug));
    const char *prefix = g_config.mqtt_topic_prefix[0] != '\0'
                             ? g_config.mqtt_topic_prefix
                             : "lightnvr";
    char topic[MAX_PATH_LENGTH];
    snprintf(topic, sizeof(topic), "%s/lightnvr/%s/state", prefix, slug);
    char payload[64];
    snprintf(payload, sizeof(payload),
             "{\"recording\":\"%s\",\"detection\":\"%s\"}",
             config.record ? "ON" : "OFF",
             config.detection_based_recording ? "ON" : "OFF");
    if (mqtt_publish_raw(topic, payload, true) != 0) {
        log_warn("MQTT HA: failed to publish state to %s", topic);
    }
}

static const char *authz_failure_reason(ha_command_authz_result_t result) {
    switch (result) {
        case HA_AUTHZ_DISABLED: return "ha_commands_disabled";
        case HA_AUTHZ_NO_TOKEN: return "token_unavailable";
        case HA_AUTHZ_UNKNOWN_STREAM: return "stream_not_found";
        case HA_AUTHZ_DENIED: return "action_denied";
        case HA_AUTHZ_ERROR: return "authorization_error";
        default: return "authorization_failed";
    }
}

/* ------------------------------------------------------------------ */
/* Entry points                                                        */
/* ------------------------------------------------------------------ */

int ha_command_init(struct mosquitto *mosq) {
#ifndef ENABLE_MQTT
    (void)mosq;
    return 0;
#else
    if (!mosq) return -1;
    const char *prefix = g_config.mqtt_topic_prefix[0] != '\0'
                             ? g_config.mqtt_topic_prefix
                             : "lightnvr";
    char topics[3][MAX_PATH_LENGTH];
    snprintf(topics[0], sizeof(topics[0]), "%s/lightnvr/+/recording/set", prefix);
    snprintf(topics[1], sizeof(topics[1]), "%s/lightnvr/+/detection/set", prefix);
    snprintf(topics[2], sizeof(topics[2]), "%s/lightnvr/+/preset/+/press", prefix);
    int failures = 0;
    for (int i = 0; i < 3; i++) {
        int rc = mosquitto_subscribe(mosq, NULL, topics[i], 0);
        if (rc != MOSQ_ERR_SUCCESS) {
            log_warn("MQTT HA: failed to subscribe to %s: %s",
                     topics[i], mosquitto_strerror(rc));
            failures++;
        } else {
            log_info("MQTT HA: subscribed to %s", topics[i]);
        }
    }
    return failures == 0 ? 0 : -1;
#endif
}

bool ha_command_handle_message(const char *topic, const void *payload,
                               size_t payload_len) {
    ha_command_target_t target;
    if (!parse_command_topic(topic, &target)) {
        return false;
    }

    const char *operation = target.kind == HA_CMD_RECORDING ? "recording.set"
                          : target.kind == HA_CMD_DETECTION ? "detection.set"
                                                             : "ptz.goto_preset";
    authorization_action_t action = target.kind == HA_CMD_PTZ_PRESET
                                        ? AUTHZ_PTZ_CONTROL
                                        : AUTHZ_CAMERA_CONFIGURE;

    char payload_text[HA_COMMAND_PAYLOAD_MAX];
    trim_payload(payload, payload_len, payload_text, sizeof(payload_text));

    /* Resolve the stream first so both the audit row and the authorization
     * see the concrete fleet camera, not the slug. */
    stream_config_t stream_config;
    memset(&stream_config, 0, sizeof(stream_config));
    if (!resolve_stream_by_slug(target.slug, &stream_config)) {
        log_warn("MQTT HA: command for unknown stream slug '%s'", target.slug);
        audit_command(operation, topic, payload_text, target.slug, NULL, NULL,
                      "denied", "stream_not_found");
        return true;
    }
    const char *stream_name = stream_config.name;

    user_t user;
    fleet_camera_t camera;
    authorization_evaluation_t evaluation;
    ha_command_authz_result_t authz =
        ha_command_authorize(action, stream_name, &user, &camera, &evaluation);
    if (authz != HA_AUTHZ_OK) {
        const char *reason = authz_failure_reason(authz);
        if (authz == HA_AUTHZ_DISABLED || authz == HA_AUTHZ_NO_TOKEN) {
            log_reject_rate_limited(topic, reason);
        } else {
            log_warn("MQTT HA: command on '%s' rejected (%s)", topic, reason);
        }
        audit_command(operation, topic, payload_text, stream_name, NULL, NULL,
                      "denied", reason);
        return true;
    }

    /* Payload validation happens after authorization so unauthenticated
     * senders cannot probe payload handling. */
    int on_off = -1;
    if (target.kind == HA_CMD_PTZ_PRESET) {
        if (!parse_press(payload_text)) {
            audit_command(operation, topic, payload_text, stream_name,
                          &camera, &user, "denied", "invalid_payload");
            return true;
        }
    } else {
        on_off = parse_on_off(payload_text);
        if (on_off < 0) {
            audit_command(operation, topic, payload_text, stream_name,
                          &camera, &user, "denied", "invalid_payload");
            return true;
        }
    }

    if (target.kind == HA_CMD_PTZ_PRESET) {
        int rc = goto_preset(&stream_config, target.preset);
        if (rc != 0) {
            const char *reason = rc == -2 ? "ptz_disabled"
                               : rc == -3 ? "ptz_url_build_failed"
                               : rc == -4 ? "ptz_service_discovery_failed"
                               : rc == -5 ? "preset_lookup_failed"
                               : rc == -6 ? "goto_preset_failed"
                                          : "preset_not_found";
            log_warn("MQTT HA: PTZ preset '%s' for '%s' failed (%s)",
                     target.preset, stream_name, reason);
            audit_command(operation, topic, payload_text, stream_name,
                          &camera, &user, "error", reason);
            return true;
        }
        audit_command(operation, topic, payload_text, stream_name,
                      &camera, &user, "success", NULL);
        ha_command_publish_state(stream_name);
        return true;
    }

    bool enable = on_off == 1;
    int rc = apply_stream_toggle(&stream_config,
                                 target.kind == HA_CMD_DETECTION,
                                 enable);
    if (rc != 0) {
        log_error("MQTT HA: failed to toggle %s for '%s'",
                  target.kind == HA_CMD_DETECTION ? "detection" : "recording",
                  stream_name);
        audit_command(operation, topic, payload_text, stream_name,
                      &camera, &user, "error", "stream_update_failed");
        return true;
    }
    audit_command(operation, topic, payload_text, stream_name,
                  &camera, &user, "success", NULL);
    ha_command_publish_state(stream_name);
    return true;
}
