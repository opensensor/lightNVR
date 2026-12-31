/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "core/event_envelope.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "database/db_observations.h"
#include "utils/uuid.h"

static const event_type_definition_t EVENT_TYPES[] = {
    {
        .type = "io.lightnvr.detection.object.v1",
        .family = "detection",
        .description = "One or more objects observed by a camera",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_REFERENCE_ALLOWED,
        .expected_rate = EVENT_RATE_HIGH,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 3600,
    },
    {
        /* INT_01 (docs/integrations/OBSERVATIONS_CONTRACT.md section 6). */
        .type = "io.lightnvr.detection.observation_changed.v1",
        .family = "detection",
        .description = "A durable object observation was created or changed",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_REFERENCE_ALLOWED,
        .expected_rate = EVENT_RATE_HIGH,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 3600,
    },
    {
        .type = "io.lightnvr.recognition.license_plate.v1",
        .family = "recognition",
        .description = "A protected license-plate read was stored",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_RESTRICTED,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_HIGH,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 3600,
    },
    {
        .type = "io.lightnvr.recognition.plate_watchlist_match.v1",
        .family = "recognition",
        .description = "A protected license-plate read matched a configured watchlist (alert-only)",
        .severity = EVENT_SEVERITY_WARNING,
        .sensitivity = EVENT_SENSITIVITY_RESTRICTED,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.camera.offline.v1",
        .family = "camera",
        .description = "Camera connectivity declared offline",
        .severity = EVENT_SEVERITY_WARNING,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.camera.recovered.v1",
        .family = "camera",
        .description = "Camera connectivity recovered after an offline state",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.camera.obstructed.v1",
        .family = "camera",
        .description = "Camera view appears obstructed (covered, defocused, moved, or frozen)",
        .severity = EVENT_SEVERITY_WARNING,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.camera.view_restored.v1",
        .family = "camera",
        .description = "Camera view recovered after an obstruction",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.stream.degraded.v1",
        .family = "stream",
        .description = "A camera stream crossed a degraded health threshold",
        .severity = EVENT_SEVERITY_WARNING,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.stream.recovered.v1",
        .family = "stream",
        .description = "A degraded camera stream returned to healthy",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.stream.recording_gap.v1",
        .family = "stream",
        .description = "A gap was detected in a camera recording",
        .severity = EVENT_SEVERITY_WARNING,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_REFERENCE_ALLOWED,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.storage.pressure.v1",
        .family = "storage",
        .description = "Storage usage crossed an operational threshold",
        .severity = EVENT_SEVERITY_CRITICAL,
        .dynamic_severity = true,
        .minimum_severity = EVENT_SEVERITY_WARNING,
        .maximum_severity = EVENT_SEVERITY_CRITICAL,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_STORAGE,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.storage.recovered.v1",
        .family = "storage",
        .description = "Storage returned to normal after pressure",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_STORAGE,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.storage.target_unavailable.v1",
        .family = "storage",
        .description = "A configured storage target became unavailable",
        .severity = EVENT_SEVERITY_ERROR,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_STORAGE,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.storage.target_recovered.v1",
        .family = "storage",
        .description = "An unavailable storage target became usable again",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_STORAGE,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.system.health_alert.v1",
        .family = "system_health",
        .description = "A host or hardware health incident changed state",
        .severity = EVENT_SEVERITY_WARNING,
        .dynamic_severity = true,
        .minimum_severity = EVENT_SEVERITY_WARNING,
        .maximum_severity = EVENT_SEVERITY_CRITICAL,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_SYSTEM,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.system.health_recovered.v1",
        .family = "system_health",
        .description = "A host or hardware health incident recovered",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_INTERNAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_LOW,
        .subject_kind = EVENT_SUBJECT_SYSTEM,
        .default_expiry_seconds = 604800,
    },
    {
        .type = "io.lightnvr.analytics.line_crossed.v1",
        .family = "analytics",
        .description = "A camera analytics rule reported a line crossing",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_MEDIUM,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
    {
        .type = "io.lightnvr.analytics.intrusion.v1",
        .family = "analytics",
        .description = "A camera analytics rule reported a region intrusion",
        .severity = EVENT_SEVERITY_INFO,
        .sensitivity = EVENT_SENSITIVITY_OPERATIONAL,
        .media_policy = EVENT_MEDIA_FORBIDDEN,
        .expected_rate = EVENT_RATE_MEDIUM,
        .subject_kind = EVENT_SUBJECT_CAMERA,
        .default_expiry_seconds = 86400,
    },
};

static void set_error(char *error, size_t error_size, const char *message) {
    if (!error || error_size == 0 || error[0]) return;
    snprintf(error, error_size, "%s", message);
}

static bool valid_text(const char *value, size_t maximum, bool allow_empty) {
    if (!value) return false;
    size_t length = strnlen(value, maximum);
    if ((!allow_empty && length == 0) || length == maximum) return false;
    for (const unsigned char *cursor = (const unsigned char *)value; *cursor;
         cursor++) {
        if (iscntrl(*cursor)) return false;
    }
    return true;
}

static int format_event_time(time_t occurred_at, char output[EVENT_TIME_MAX]) {
    struct tm utc;
    if (!gmtime_r(&occurred_at, &utc)) return -1;
    return strftime(output, EVENT_TIME_MAX, "%Y-%m-%dT%H:%M:%SZ", &utc) > 0
        ? 0
        : -1;
}

static bool valid_event_time(const char *value) {
    if (!value || strnlen(value, EVENT_TIME_MAX) != 20) return false;
    const int separators[] = {4, 7, 10, 13, 16, 19};
    const char expected[] = {'-', '-', 'T', ':', ':', 'Z'};
    for (size_t index = 0; index < sizeof(separators) / sizeof(separators[0]);
         index++) {
        if (value[separators[index]] != expected[index]) return false;
    }
    for (int index = 0; index < 19; index++) {
        if (index == 4 || index == 7 || index == 10 || index == 13 ||
            index == 16) {
            continue;
        }
        if (!isdigit((unsigned char)value[index])) return false;
    }
    return true;
}

static bool contains_case_insensitive(const char *value, const char *needle) {
    if (!value || !needle || !needle[0]) return false;
    size_t needle_length = strlen(needle);
    for (const char *start = value; *start; start++) {
        size_t index = 0;
        while (index < needle_length && start[index] &&
               tolower((unsigned char)start[index]) ==
                   tolower((unsigned char)needle[index])) {
            index++;
        }
        if (index == needle_length) return true;
    }
    return false;
}

static bool forbidden_data_key(const char *key) {
    if (!key) return false;
    if (contains_case_insensitive(key, "password") ||
        contains_case_insensitive(key, "secret") ||
        contains_case_insensitive(key, "credential") ||
        contains_case_insensitive(key, "authorization") ||
        contains_case_insensitive(key, "cookie") ||
        contains_case_insensitive(key, "api_key") ||
        contains_case_insensitive(key, "apikey") ||
        contains_case_insensitive(key, "plate") ||
        contains_case_insensitive(key, "token")) {
        return true;
    }
    size_t length = strlen(key);
    return contains_case_insensitive(key, "_path") ||
        (length == 4 && contains_case_insensitive(key, "path"));
}

static bool has_case_insensitive_suffix(const char *value,
                                        const char *suffix) {
    if (!value || !suffix) return false;
    size_t value_length = strlen(value);
    size_t suffix_length = strlen(suffix);
    if (suffix_length > value_length) return false;
    return contains_case_insensitive(value + value_length - suffix_length,
                                     suffix);
}

static bool looks_like_raw_filesystem_path(const char *value,
                                           const char *property_name) {
    if (!value || !value[0]) return false;
    if (strncasecmp(value, "file://", 7) == 0) return true;
    if (isalpha((unsigned char)value[0]) && value[1] == ':' &&
        (value[2] == '/' || value[2] == '\\')) {
        return true;
    }
    if (value[0] != '/') return false;
    return !property_name ||
        !has_case_insensitive_suffix(property_name, "_url");
}

static int validate_data_node(const cJSON *node, int depth, char *error,
                              size_t error_size) {
    if (!node || depth > 16) {
        set_error(error, error_size, "event data exceeds maximum depth");
        return -1;
    }
    if (node->string) {
        if (!valid_text(node->string, 128, false)) {
            set_error(error, error_size, "event data contains an invalid key");
            return -1;
        }
        if (forbidden_data_key(node->string)) {
            set_error(error, error_size,
                      "event data contains a sensitive or filesystem key");
            return -1;
        }
    }
    if (cJSON_IsObject(node) || cJSON_IsArray(node)) {
        for (const cJSON *child = node->child; child; child = child->next) {
            if (validate_data_node(child, depth + 1, error, error_size) != 0) {
                return -1;
            }
        }
        return 0;
    }
    if (cJSON_IsString(node)) {
        if (!valid_text(node->valuestring, EVENT_DATA_MAX_BYTES, true)) {
            set_error(error, error_size, "event data contains invalid text");
            return -1;
        }
        if (looks_like_raw_filesystem_path(node->valuestring, node->string)) {
            set_error(error, error_size,
                      "event data contains a raw filesystem path");
            return -1;
        }
        return 0;
    }
    if (cJSON_IsNumber(node)) {
        if (!isfinite(node->valuedouble)) {
            set_error(error, error_size, "event data contains a non-finite number");
            return -1;
        }
        return 0;
    }
    if (cJSON_IsBool(node) || cJSON_IsNull(node)) return 0;
    set_error(error, error_size, "event data contains an unsupported value");
    return -1;
}

static const cJSON *required_field(const cJSON *data, const char *name,
                                   int expected_type, char *error,
                                   size_t error_size) {
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(data, name);
    bool valid = field != NULL;
    if (expected_type == cJSON_String) valid = cJSON_IsString(field);
    if (expected_type == cJSON_Number) valid = cJSON_IsNumber(field);
    if (expected_type == cJSON_Array) valid = cJSON_IsArray(field);
    if (expected_type == cJSON_Object) valid = cJSON_IsObject(field);
    if (!valid) {
        char message[160];
        snprintf(message, sizeof(message),
                 "event data is missing required field '%s'", name);
        set_error(error, error_size, message);
        return NULL;
    }
    return field;
}

static bool valid_sight_health_reason(const char *value) {
    if (!valid_text(value, 32, false)) return false;
    return strcmp(value, "covered") == 0 || strcmp(value, "defocused") == 0 ||
           strcmp(value, "moved") == 0 || strcmp(value, "frozen") == 0 ||
           strcmp(value, "tamper") == 0;
}

static bool valid_health_token(const char *value) {
    if (!valid_text(value, 65, false)) return false;
    for (const unsigned char *cursor = (const unsigned char *)value; *cursor;
         ++cursor) {
        if (!isalnum(*cursor) && *cursor != '.' && *cursor != '_' &&
            *cursor != '-') return false;
    }
    return true;
}

static bool valid_hex_fingerprint(const char *value) {
    if (!value) return false;
    for (size_t i = 0; i < 64; ++i) {
        char c = value[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return value[64] == '\0';
}

static bool system_subject_matches_scope(const char *subject,
                                         const char *scope) {
    if (!subject || !scope) return false;
    if (strcmp(scope, "host") == 0) return strcmp(subject, "system/host") == 0;
    if (strcmp(scope, "container") == 0) {
        return strcmp(subject, "system/container") == 0;
    }
    if (strcmp(scope, "process") == 0) {
        return strcmp(subject, "system/process") == 0;
    }
    if (strcmp(scope, "filesystem") == 0 || strcmp(scope, "device") == 0) {
        return strcmp(subject, "system/storage") == 0;
    }
    return false;
}

/* RFC 3339 UTC with optional fraction: YYYY-MM-DDTHH:MM:SS[.f{1,9}]Z. */
static bool valid_rfc3339_utc(const char *value) {
    if (!value) return false;
    size_t length = strnlen(value, 40);
    if (length < 20 || length >= 40) return false;
    const char *pattern = "dddd-dd-ddTdd:dd:dd";
    for (size_t index = 0; index < 19; index++) {
        if (pattern[index] == 'd') {
            if (!isdigit((unsigned char)value[index])) return false;
        } else if (value[index] != pattern[index]) {
            return false;
        }
    }
    size_t cursor = 19;
    if (value[cursor] == '.') {
        size_t digits = 0;
        cursor++;
        while (isdigit((unsigned char)value[cursor]) && digits < 9) {
            cursor++;
            digits++;
        }
        if (digits == 0) return false;
    }
    return value[cursor] == 'Z' && value[cursor + 1] == '\0';
}

static bool valid_observation_label(const char *value) {
    if (!value) return false;
    size_t length = strnlen(value, OBS_LABEL_SIZE);
    if (length == 0 || length >= OBS_LABEL_SIZE) return false;
    for (const unsigned char *cursor = (const unsigned char *)value; *cursor;
         cursor++) {
        if (iscntrl(*cursor)) return false;
    }
    return true;
}

/* Section 6.3 payload rules for io.lightnvr.detection.observation_changed.v1. */
static int validate_observation_changed(const event_envelope_t *event,
                                        char *error, size_t error_size) {
    const cJSON *data = event->data;
    const cJSON *observation_id = required_field(
        data, "observation_id", cJSON_String, error, error_size);
    const cJSON *revision = required_field(data, "revision", cJSON_Number,
                                           error, error_size);
    const cJSON *camera_uuid = required_field(data, "camera_uuid", cJSON_String,
                                              error, error_size);
    const cJSON *label = required_field(data, "label", cJSON_String, error,
                                        error_size);
    const cJSON *observed_at = required_field(data, "observed_at", cJSON_String,
                                              error, error_size);
    const cJSON *cause = required_field(data, "change_cause", cJSON_String,
                                        error, error_size);
    const cJSON *state = required_field(data, "evidence_state", cJSON_String,
                                        error, error_size);
    const cJSON *asset_id = required_field(data, "asset_id", cJSON_String,
                                           error, error_size);
    if (!observation_id || !revision || !camera_uuid || !label ||
        !observed_at || !cause || !state || !asset_id) {
        return -1;
    }
    const cJSON *reason =
        cJSON_GetObjectItemCaseSensitive(data, "evidence_reason");
    if (!reason) {
        set_error(error, error_size,
                  "event data is missing required field 'evidence_reason'");
        return -1;
    }
    if (!lightnvr_uuid_is_valid(observation_id->valuestring) ||
        !lightnvr_uuid_is_valid(asset_id->valuestring) ||
        !lightnvr_uuid_is_valid(camera_uuid->valuestring)) {
        set_error(error, error_size, "observation identifiers must be UUIDs");
        return -1;
    }
    if (strcmp(event->subject + 7, camera_uuid->valuestring) != 0) {
        set_error(error, error_size,
                  "observation camera_uuid must match the event subject");
        return -1;
    }
    if (revision->valuedouble < 1 || revision->valuedouble > INT_MAX ||
        revision->valuedouble != (double)revision->valueint) {
        set_error(error, error_size, "observation revision must be an integer >= 1");
        return -1;
    }
    if (!valid_observation_label(label->valuestring)) {
        set_error(error, error_size, "observation label must be 1..31 bytes");
        return -1;
    }
    if (!valid_rfc3339_utc(observed_at->valuestring)) {
        set_error(error, error_size, "observation observed_at must be RFC 3339 UTC");
        return -1;
    }
    if (strcmp(cause->valuestring, "created") != 0 &&
        strcmp(cause->valuestring, "evidence") != 0 &&
        strcmp(cause->valuestring, "classification") != 0) {
        set_error(error, error_size, "observation change_cause is unknown");
        return -1;
    }
    observation_asset_state_t evidence_state;
    if (observation_asset_state_parse(state->valuestring, &evidence_state) != 0) {
        set_error(error, error_size, "observation evidence_state is unknown");
        return -1;
    }
    if (!cJSON_IsNull(reason) && !cJSON_IsString(reason)) {
        set_error(error, error_size, "observation evidence_reason must be a string or null");
        return -1;
    }
    const char *reason_text = cJSON_IsString(reason) ? reason->valuestring : NULL;
    if (reason_text && reason_text[0] == '\0') {
        set_error(error, error_size, "observation evidence_reason must not be empty");
        return -1;
    }
    if (!observation_reason_is_valid(evidence_state, reason_text)) {
        set_error(error, error_size,
                  "observation evidence_reason is inconsistent with evidence_state");
        return -1;
    }
    const cJSON *snapshot = cJSON_GetObjectItemCaseSensitive(data, "snapshot_url");
    if (evidence_state == OBS_ASSET_READY) {
        char expected[96];
        snprintf(expected, sizeof(expected), "/api/observations/%s/snapshot",
                 observation_id->valuestring);
        if (!cJSON_IsString(snapshot) ||
            strcmp(snapshot->valuestring, expected) != 0) {
            set_error(error, error_size,
                      "ready observation events need their own snapshot_url");
            return -1;
        }
    } else if (snapshot) {
        set_error(error, error_size,
                  "snapshot_url is only allowed when evidence is ready");
        return -1;
    }
    return 0;
}

static int validate_type_data(const event_envelope_t *event,
                              char *error, size_t error_size) {
    const char *type = event->type;
    const cJSON *data = event->data;
    if (strcmp(type, "io.lightnvr.detection.observation_changed.v1") == 0) {
        return validate_observation_changed(event, error, error_size);
    }
    if (strcmp(type, "io.lightnvr.detection.object.v1") == 0) {
        const cJSON *count = required_field(data, "count", cJSON_Number, error,
                                            error_size);
        const cJSON *detections = required_field(
            data, "detections", cJSON_Array, error, error_size);
        if (!count || !detections) return -1;
        int count_value = count->valueint;
        if (count->valuedouble != (double)count_value || count_value <= 0 ||
            count_value > 1024 ||
            cJSON_GetArraySize(detections) != count_value) {
            set_error(error, error_size,
                      "detection count must match a non-empty detections array");
            return -1;
        }
        for (const cJSON *detection = detections->child; detection;
             detection = detection->next) {
            if (!cJSON_IsObject(detection)) {
                set_error(error, error_size,
                          "each detection must be a JSON object");
                return -1;
            }
            const cJSON *label = required_field(
                detection, "label", cJSON_String, error, error_size);
            const cJSON *confidence = required_field(
                detection, "confidence", cJSON_Number, error, error_size);
            if (!label || !confidence || !label->valuestring[0] ||
                confidence->valuedouble < 0 || confidence->valuedouble > 1) {
                set_error(error, error_size,
                          "detection values must use normalized ranges");
                return -1;
            }

            const cJSON *x = cJSON_GetObjectItemCaseSensitive(detection, "x");
            const cJSON *y = cJSON_GetObjectItemCaseSensitive(detection, "y");
            const cJSON *width = cJSON_GetObjectItemCaseSensitive(
                detection, "width");
            const cJSON *height = cJSON_GetObjectItemCaseSensitive(
                detection, "height");
            bool any_box = x || y || width || height;
            bool complete_box = cJSON_IsNumber(x) && cJSON_IsNumber(y) &&
                cJSON_IsNumber(width) && cJSON_IsNumber(height);
            if ((any_box && !complete_box) ||
                (complete_box &&
                 (x->valuedouble < 0 || x->valuedouble > 1 ||
                  y->valuedouble < 0 || y->valuedouble > 1 ||
                  width->valuedouble <= 0 || width->valuedouble > 1 ||
                  height->valuedouble <= 0 || height->valuedouble > 1))) {
                set_error(error, error_size,
                          "detection bounding boxes must be complete and normalized");
                return -1;
            }

            const cJSON *track_id = cJSON_GetObjectItemCaseSensitive(
                detection, "track_id");
            if (track_id &&
                (!cJSON_IsNumber(track_id) || track_id->valuedouble < 0 ||
                 track_id->valuedouble > INT_MAX ||
                 track_id->valuedouble != (double)track_id->valueint)) {
                set_error(error, error_size,
                          "detection track_id must be a non-negative integer");
                return -1;
            }
            const cJSON *zone_id = cJSON_GetObjectItemCaseSensitive(
                detection, "zone_id");
            if (zone_id &&
                (!cJSON_IsString(zone_id) || zone_id->valuestring[0] == '\0')) {
                set_error(error, error_size,
                          "detection zone_id must be a non-empty string");
                return -1;
            }
        }
    } else if (strcmp(
                   type,
                   "io.lightnvr.recognition.license_plate.v1") == 0) {
        const cJSON *read_id = required_field(data, "read_id", cJSON_String,
                                              error, error_size);
        const cJSON *stream_name = required_field(
            data, "stream_name", cJSON_String, error, error_size);
        const cJSON *source = required_field(data, "source", cJSON_String,
                                             error, error_size);
        if (!read_id || !stream_name || !source) return -1;
        if (!lightnvr_uuid_is_valid(read_id->valuestring) ||
            !valid_text(stream_name->valuestring, 256, false) ||
            !valid_text(source->valuestring, 64, false)) {
            set_error(error, error_size,
                      "protected license-plate event data is invalid");
            return -1;
        }
    } else if (strcmp(
                   type,
                   "io.lightnvr.recognition.plate_watchlist_match.v1") == 0) {
        const cJSON *list_uuid = required_field(data, "list_uuid",
                                                cJSON_String, error,
                                                error_size);
        const cJSON *list_name = required_field(data, "list_name", cJSON_String,
                                                error, error_size);
        const cJSON *kind = required_field(data, "kind", cJSON_String,
                                           error, error_size);
        const cJSON *fingerprint = required_field(data, "fingerprint",
                                                  cJSON_String, error,
                                                  error_size);
        const cJSON *wl_read_id = required_field(data, "read_id", cJSON_String,
                                                 error, error_size);
        const cJSON *camera_uuid = required_field(data, "camera_uuid",
                                                  cJSON_String, error,
                                                  error_size);
        if (!list_uuid || !list_name || !kind || !fingerprint ||
            !wl_read_id || !camera_uuid) return -1;
        if (!lightnvr_uuid_is_valid(list_uuid->valuestring) ||
            !lightnvr_uuid_is_valid(wl_read_id->valuestring) ||
            !lightnvr_uuid_is_valid(camera_uuid->valuestring) ||
            !valid_text(list_name->valuestring, 128, false) ||
            (strcmp(kind->valuestring, "allow") != 0 &&
             strcmp(kind->valuestring, "deny") != 0) ||
            !valid_hex_fingerprint(fingerprint->valuestring)) {
            set_error(error, error_size,
                      "plate watchlist match event data is invalid");
            return -1;
        }
        if (event && event->subject[0] &&
            strncmp(event->subject, "camera/", 7) == 0 &&
            strcmp(event->subject + 7, camera_uuid->valuestring) != 0) {
            set_error(error, error_size,
                      "plate watchlist match camera_uuid must match the event subject");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.camera.offline.v1") == 0) {
        const cJSON *reason = required_field(data, "reason", cJSON_String,
                                             error, error_size);
        const cJSON *failures = required_field(
            data, "consecutive_failures", cJSON_Number, error, error_size);
        if (!reason || !failures) return -1;
        if (!reason->valuestring[0] || failures->valueint < 1 ||
            failures->valuedouble != (double)failures->valueint) {
            set_error(error, error_size, "camera offline data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.camera.recovered.v1") == 0) {
        const cJSON *previous = required_field(
            data, "previous_state", cJSON_String, error, error_size);
        const cJSON *downtime = required_field(
            data, "downtime_ms", cJSON_Number, error, error_size);
        if (!previous || !downtime) return -1;
        if (strcmp(previous->valuestring, "offline") != 0 ||
            downtime->valuedouble < 0) {
            set_error(error, error_size, "camera recovered data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.camera.obstructed.v1") == 0) {
        const cJSON *stream = required_field(data, "stream_name", cJSON_String,
                                             error, error_size);
        const cJSON *reason = required_field(data, "reason", cJSON_String,
                                             error, error_size);
        const cJSON *bad = required_field(data, "consecutive_bad_samples",
                                          cJSON_Number, error, error_size);
        if (!stream || !reason || !bad) return -1;
        if (!valid_text(stream->valuestring, 256, false) ||
            !valid_sight_health_reason(reason->valuestring) ||
            bad->valueint < 1 || bad->valuedouble != (double)bad->valueint) {
            set_error(error, error_size,
                      "camera obstructed data is invalid");
            return -1;
        }
        const cJSON *topic = cJSON_GetObjectItemCaseSensitive(data, "topic");
        if (topic &&
            (!cJSON_IsString(topic) ||
             !valid_text(topic->valuestring, 256, false))) {
            set_error(error, error_size, "camera obstructed topic is invalid");
            return -1;
        }
        const cJSON *obstruct_uuid =
            cJSON_GetObjectItemCaseSensitive(data, "camera_uuid");
        if (obstruct_uuid) {
            if (!cJSON_IsString(obstruct_uuid) ||
                !lightnvr_uuid_is_valid(obstruct_uuid->valuestring)) {
                set_error(error, error_size,
                          "camera obstructed camera_uuid is invalid");
                return -1;
            }
            if (event && event->subject[0] &&
                strncmp(event->subject, "camera/", 7) == 0 &&
                strcmp(event->subject + 7, obstruct_uuid->valuestring) != 0) {
                set_error(error, error_size,
                          "camera obstructed camera_uuid must match the event subject");
                return -1;
            }
        }
    } else if (strcmp(type, "io.lightnvr.analytics.line_crossed.v1") == 0 ||
               strcmp(type, "io.lightnvr.analytics.intrusion.v1") == 0) {
        const cJSON *stream = required_field(data, "stream_name", cJSON_String,
                                             error, error_size);
        const cJSON *topic = required_field(data, "topic", cJSON_String,
                                            error, error_size);
        const cJSON *uuid = required_field(data, "camera_uuid", cJSON_String,
                                           error, error_size);
        if (!stream || !topic || !uuid) return -1;
        if (!valid_text(stream->valuestring, 256, false) ||
            !valid_text(topic->valuestring, 256, false) ||
            !lightnvr_uuid_is_valid(uuid->valuestring)) {
            set_error(error, error_size, "analytics event data is invalid");
            return -1;
        }
        if (event && event->subject[0] &&
            strncmp(event->subject, "camera/", 7) == 0 &&
            strcmp(event->subject + 7, uuid->valuestring) != 0) {
            set_error(error, error_size,
                      "analytics event camera_uuid must match the event subject");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.camera.view_restored.v1") == 0) {
        const cJSON *stream = required_field(data, "stream_name", cJSON_String,
                                             error, error_size);
        const cJSON *previous = required_field(data, "previous_reason",
                                               cJSON_String, error, error_size);
        const cJSON *previous_state = required_field(data, "previous_state",
                                                     cJSON_String, error,
                                                     error_size);
        if (!stream || !previous || !previous_state) return -1;
        if (!valid_text(stream->valuestring, 256, false) ||
            !valid_sight_health_reason(previous->valuestring) ||
            strcmp(previous_state->valuestring, "obstructed") != 0) {
            set_error(error, error_size,
                      "camera view restored data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.stream.degraded.v1") == 0) {
        const cJSON *reason = required_field(data, "reason", cJSON_String,
                                             error, error_size);
        const cJSON *observed = required_field(
            data, "observed_fps", cJSON_Number, error, error_size);
        const cJSON *expected = required_field(
            data, "expected_fps", cJSON_Number, error, error_size);
        if (!reason || !observed || !expected) return -1;
        bool valid_reason = strcmp(reason->valuestring, "low_fps") == 0 ||
            strcmp(reason->valuestring, "stale_frames") == 0;
        if (!valid_reason || observed->valuedouble < 0 ||
            expected->valuedouble < 0) {
            set_error(error, error_size, "stream degraded data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.stream.recovered.v1") == 0) {
        const cJSON *previous = required_field(
            data, "previous_state", cJSON_String, error, error_size);
        const cJSON *observed = required_field(
            data, "observed_fps", cJSON_Number, error, error_size);
        const cJSON *expected = required_field(
            data, "expected_fps", cJSON_Number, error, error_size);
        if (!previous || !observed || !expected) return -1;
        if (strcmp(previous->valuestring, "degraded") != 0 ||
            observed->valuedouble < 0 || expected->valuedouble < 0) {
            set_error(error, error_size, "stream recovered data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.stream.recording_gap.v1") == 0) {
        const cJSON *started = required_field(data, "started_at", cJSON_String,
                                              error, error_size);
        const cJSON *duration = required_field(
            data, "duration_ms", cJSON_Number, error, error_size);
        if (!started || !duration) return -1;
        if (!valid_event_time(started->valuestring) ||
            duration->valuedouble < 0) {
            set_error(error, error_size, "recording gap data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.storage.pressure.v1") == 0) {
        const cJSON *level = required_field(data, "level", cJSON_String, error,
                                            error_size);
        const cJSON *used = required_field(data, "used_percent", cJSON_Number,
                                           error, error_size);
        if (!level || !used) return -1;
        bool valid_level = strcmp(level->valuestring, "warning") == 0 ||
            strcmp(level->valuestring, "critical") == 0 ||
            strcmp(level->valuestring, "emergency") == 0;
        if (!valid_level || used->valuedouble < 0 ||
            used->valuedouble > 100) {
            set_error(error, error_size, "storage pressure data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.storage.recovered.v1") == 0) {
        const cJSON *previous = required_field(
            data, "previous_level", cJSON_String, error, error_size);
        const cJSON *used = required_field(data, "used_percent", cJSON_Number,
                                           error, error_size);
        if (!previous || !used) return -1;
        bool valid_previous = strcmp(previous->valuestring, "warning") == 0 ||
            strcmp(previous->valuestring, "critical") == 0 ||
            strcmp(previous->valuestring, "emergency") == 0;
        if (!valid_previous || used->valuedouble < 0 ||
            used->valuedouble > 100) {
            set_error(error, error_size, "storage recovered data is invalid");
            return -1;
        }
    } else if (strcmp(
                   type,
                   "io.lightnvr.storage.target_unavailable.v1") == 0) {
        const cJSON *target_uuid = required_field(
            data, "target_uuid", cJSON_String, error, error_size);
        const cJSON *previous = required_field(
            data, "previous_state", cJSON_String, error, error_size);
        const cJSON *reason = required_field(
            data, "reason", cJSON_String, error, error_size);
        const cJSON *is_default = cJSON_GetObjectItemCaseSensitive(
            data, "is_default");
        if (!target_uuid || !previous || !reason ||
            !cJSON_IsBool(is_default)) {
            if (!is_default || !cJSON_IsBool(is_default)) {
                set_error(error, error_size,
                          "event data is missing required field 'is_default'");
            }
            return -1;
        }
        bool valid_previous = strcmp(previous->valuestring, "unknown") == 0 ||
            strcmp(previous->valuestring, "healthy") == 0 ||
            strcmp(previous->valuestring, "degraded") == 0;
        bool valid_reason = strcmp(reason->valuestring,
                                   "mount_unavailable") == 0 ||
            strcmp(reason->valuestring, "directory_unavailable") == 0 ||
            strcmp(reason->valuestring, "capacity_probe_failed") == 0 ||
            strcmp(reason->valuestring, "not_writable") == 0 ||
            strcmp(reason->valuestring, "write_probe_failed") == 0 ||
            strcmp(reason->valuestring, "probe_cleanup_failed") == 0 ||
            strcmp(reason->valuestring, "unknown") == 0;
        if (!lightnvr_uuid_is_valid(target_uuid->valuestring) ||
            !valid_previous || !valid_reason) {
            set_error(error, error_size,
                      "storage target unavailable data is invalid");
            return -1;
        }
    } else if (strcmp(
                   type,
                   "io.lightnvr.storage.target_recovered.v1") == 0) {
        const cJSON *target_uuid = required_field(
            data, "target_uuid", cJSON_String, error, error_size);
        const cJSON *previous = required_field(
            data, "previous_state", cJSON_String, error, error_size);
        const cJSON *current = required_field(
            data, "current_state", cJSON_String, error, error_size);
        const cJSON *downtime = required_field(
            data, "downtime_ms", cJSON_Number, error, error_size);
        const cJSON *is_default = cJSON_GetObjectItemCaseSensitive(
            data, "is_default");
        if (!target_uuid || !previous || !current || !downtime ||
            !cJSON_IsBool(is_default)) {
            if (!is_default || !cJSON_IsBool(is_default)) {
                set_error(error, error_size,
                          "event data is missing required field 'is_default'");
            }
            return -1;
        }
        bool valid_current = strcmp(current->valuestring, "healthy") == 0 ||
            strcmp(current->valuestring, "degraded") == 0;
        if (!lightnvr_uuid_is_valid(target_uuid->valuestring) ||
            strcmp(previous->valuestring, "unavailable") != 0 ||
            !valid_current || downtime->valuedouble < 0) {
            set_error(error, error_size,
                      "storage target recovered data is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.system.health_alert.v1") == 0) {
        const cJSON *incident_id = required_field(
            data, "incident_id", cJSON_String, error, error_size);
        const cJSON *code = required_field(
            data, "code", cJSON_String, error, error_size);
        const cJSON *scope = required_field(
            data, "scope", cJSON_String, error, error_size);
        const cJSON *resource = required_field(
            data, "resource", cJSON_String, error, error_size);
        const cJSON *state = required_field(
            data, "state", cJSON_String, error, error_size);
        const cJSON *severity = required_field(
            data, "severity", cJSON_String, error, error_size);
        const cJSON *observed = required_field(
            data, "observed", cJSON_Object, error, error_size);
        const cJSON *threshold = required_field(
            data, "threshold", cJSON_Object, error, error_size);
        if (!incident_id || !code || !scope || !resource || !state ||
            !severity || !observed || !threshold) return -1;
        bool valid_state = strcmp(state->valuestring, "open") == 0 ||
            strcmp(state->valuestring, "escalated") == 0 ||
            strcmp(state->valuestring, "updated") == 0;
        if (!lightnvr_uuid_is_valid(incident_id->valuestring) ||
            !valid_health_token(code->valuestring) ||
            !valid_health_token(resource->valuestring) || !valid_state ||
            !system_subject_matches_scope(event->subject, scope->valuestring) ||
            strcmp(severity->valuestring,
                   event_severity_name(event->severity)) != 0) {
            set_error(error, error_size,
                      "system health alert data or severity is invalid");
            return -1;
        }
    } else if (strcmp(type, "io.lightnvr.system.health_recovered.v1") == 0) {
        const cJSON *incident_id = required_field(
            data, "incident_id", cJSON_String, error, error_size);
        const cJSON *code = required_field(
            data, "code", cJSON_String, error, error_size);
        const cJSON *scope = required_field(
            data, "scope", cJSON_String, error, error_size);
        const cJSON *resource = required_field(
            data, "resource", cJSON_String, error, error_size);
        const cJSON *state = required_field(
            data, "state", cJSON_String, error, error_size);
        const cJSON *previous = required_field(
            data, "previous_severity", cJSON_String, error, error_size);
        const cJSON *duration = required_field(
            data, "duration_ms", cJSON_Number, error, error_size);
        const cJSON *safe = required_field(
            data, "safe_observation", cJSON_Object, error, error_size);
        if (!incident_id || !code || !scope || !resource || !state ||
            !previous || !duration || !safe) return -1;
        bool valid_previous = strcmp(previous->valuestring, "warning") == 0 ||
            strcmp(previous->valuestring, "error") == 0 ||
            strcmp(previous->valuestring, "critical") == 0;
        if (!lightnvr_uuid_is_valid(incident_id->valuestring) ||
            !valid_health_token(code->valuestring) ||
            !valid_health_token(resource->valuestring) ||
            strcmp(state->valuestring, "recovered") != 0 || !valid_previous ||
            duration->valuedouble < 0 ||
            !system_subject_matches_scope(event->subject, scope->valuestring)) {
            set_error(error, error_size, "system health recovery data is invalid");
            return -1;
        }
    }
    return 0;
}

const event_type_definition_t *event_registry_all(int *count) {
    if (count) {
        *count = (int)(sizeof(EVENT_TYPES) / sizeof(EVENT_TYPES[0]));
    }
    return EVENT_TYPES;
}

const event_type_definition_t *event_registry_find(const char *type) {
    if (!type) return NULL;
    int count = 0;
    const event_type_definition_t *definitions = event_registry_all(&count);
    for (int index = 0; index < count; index++) {
        if (strcmp(definitions[index].type, type) == 0) {
            return &definitions[index];
        }
    }
    return NULL;
}

const char *event_severity_name(event_severity_t severity) {
    switch (severity) {
        case EVENT_SEVERITY_INFO: return "info";
        case EVENT_SEVERITY_WARNING: return "warning";
        case EVENT_SEVERITY_ERROR: return "error";
        case EVENT_SEVERITY_CRITICAL: return "critical";
    }
    return "unknown";
}

const char *event_sensitivity_name(event_sensitivity_t sensitivity) {
    switch (sensitivity) {
        case EVENT_SENSITIVITY_OPERATIONAL: return "operational";
        case EVENT_SENSITIVITY_INTERNAL: return "internal";
        case EVENT_SENSITIVITY_RESTRICTED: return "restricted";
    }
    return "unknown";
}

const char *event_media_policy_name(event_media_policy_t policy) {
    switch (policy) {
        case EVENT_MEDIA_FORBIDDEN: return "forbidden";
        case EVENT_MEDIA_REFERENCE_ALLOWED: return "reference_allowed";
        case EVENT_MEDIA_BINARY_OPT_IN: return "binary_opt_in";
    }
    return "unknown";
}

const char *event_expected_rate_name(event_expected_rate_t rate) {
    switch (rate) {
        case EVENT_RATE_LOW: return "low";
        case EVENT_RATE_MEDIUM: return "medium";
        case EVENT_RATE_HIGH: return "high";
    }
    return "unknown";
}

int event_envelope_validate(const event_envelope_t *event, char *error,
                            size_t error_size) {
    if (error && error_size > 0) error[0] = '\0';
    if (!event) {
        set_error(error, error_size, "event is required");
        return -1;
    }
    if (!valid_text(event->type, EVENT_TYPE_MAX, false)) {
        set_error(error, error_size, "event type is invalid");
        return -1;
    }
    const event_type_definition_t *definition = event_registry_find(event->type);
    if (!definition) {
        set_error(error, error_size, "event type is not registered");
        return -1;
    }
    if (!valid_text(event->specversion, sizeof(event->specversion), false) ||
        !valid_text(event->datacontenttype,
                    sizeof(event->datacontenttype), false) ||
        strcmp(event->specversion, "1.0") != 0 ||
        strcmp(event->datacontenttype, "application/json") != 0) {
        set_error(error, error_size, "event envelope version or content type is invalid");
        return -1;
    }
    if (!lightnvr_uuid_is_valid(event->id)) {
        set_error(error, error_size, "event id must be a UUID");
        return -1;
    }
    if (!valid_text(event->source, EVENT_SOURCE_MAX, false) ||
        strncmp(event->source, "urn:lightnvr:", 13) != 0 ||
        !lightnvr_uuid_is_valid(event->source + 13)) {
        set_error(error, error_size,
                  "event source must use urn:lightnvr:<installation-uuid>");
        return -1;
    }
    if (!valid_text(event->subject, EVENT_SUBJECT_MAX, false)) {
        set_error(error, error_size, "event subject is invalid");
        return -1;
    }
    if (definition->subject_kind == EVENT_SUBJECT_CAMERA) {
        if (strncmp(event->subject, "camera/", 7) != 0 ||
            !lightnvr_uuid_is_valid(event->subject + 7)) {
            set_error(error, error_size,
                      "camera event subject must use camera/<uuid>");
            return -1;
        }
    } else if (definition->subject_kind == EVENT_SUBJECT_STORAGE &&
               strcmp(event->subject, "system/storage") != 0) {
        set_error(error, error_size,
                  "storage event subject must use system/storage");
        return -1;
    } else if (definition->subject_kind == EVENT_SUBJECT_SYSTEM &&
               strcmp(event->subject, "system/host") != 0 &&
               strcmp(event->subject, "system/container") != 0 &&
               strcmp(event->subject, "system/process") != 0 &&
               strcmp(event->subject, "system/storage") != 0) {
        set_error(error, error_size,
                  "system event subject is not a supported logical scope");
        return -1;
    }
    event_severity_t minimum = definition->dynamic_severity
        ? definition->minimum_severity : definition->severity;
    event_severity_t maximum = definition->dynamic_severity
        ? definition->maximum_severity : definition->severity;
    if (event->severity < minimum || event->severity > maximum) {
        set_error(error, error_size, "event severity is outside the registered range");
        return -1;
    }
    if (!valid_event_time(event->time) || event->occurred_at <= 0 ||
        event->expires_at !=
            event->occurred_at + definition->default_expiry_seconds) {
        set_error(error, error_size, "event timestamps are invalid");
        return -1;
    }
    if (!event->data || !cJSON_IsObject(event->data)) {
        set_error(error, error_size, "event data must be a JSON object");
        return -1;
    }
    if (validate_data_node(event->data, 0, error, error_size) != 0 ||
        validate_type_data(event, error, error_size) != 0) {
        return -1;
    }
    return 0;
}

/*
 * Measuring the data payload needs a full serialization pass, so it runs at the
 * boundaries where an envelope enters the system (creation) or leaves it
 * (serialization) rather than on every internal revalidation. Envelopes are
 * immutable after creation and clones deep-copy an already-measured tree, so
 * the bound still holds everywhere downstream.
 */
static int check_data_size(const cJSON *data, char *error, size_t error_size) {
    char *data_json = cJSON_PrintUnformatted(data);
    if (!data_json) {
        set_error(error, error_size, "event data could not be serialized");
        return -1;
    }
    size_t data_size = strlen(data_json);
    free(data_json);
    if (data_size > EVENT_DATA_MAX_BYTES) {
        set_error(error, error_size, "event data exceeds maximum size");
        return -1;
    }
    return 0;
}

int event_envelope_create(event_envelope_t *event, const char *type,
                          const char *source, const char *subject,
                          time_t occurred_at, const cJSON *data, char *error,
                          size_t error_size) {
    const event_type_definition_t *definition = event_registry_find(type);
    if (!definition) {
        if (error && error_size > 0) error[0] = '\0';
        set_error(error, error_size, "event type is not registered");
        return -1;
    }
    return event_envelope_create_with_severity_and_id(
        event, type, source, subject, occurred_at, data, definition->severity,
        NULL, error, error_size);
}

int event_envelope_create_with_severity_and_id(
    event_envelope_t *event, const char *type, const char *source,
    const char *subject, time_t occurred_at, const cJSON *data,
    event_severity_t severity, const char *event_id, char *error,
    size_t error_size) {
    if (error && error_size > 0) error[0] = '\0';
    if (!event) {
        set_error(error, error_size, "event output is required");
        return -1;
    }
    memset(event, 0, sizeof(*event));
    if (!valid_text(type, EVENT_TYPE_MAX, false) ||
        !valid_text(source, EVENT_SOURCE_MAX, false) ||
        !valid_text(subject, EVENT_SUBJECT_MAX, false) || !data ||
        !cJSON_IsObject(data)) {
        set_error(error, error_size, "event input is invalid");
        return -1;
    }
    if (!event_registry_find(type)) {
        set_error(error, error_size, "event type is not registered");
        return -1;
    }
    snprintf(event->specversion, sizeof(event->specversion), "1.0");
    snprintf(event->type, sizeof(event->type), "%s", type);
    snprintf(event->source, sizeof(event->source), "%s", source);
    snprintf(event->subject, sizeof(event->subject), "%s", subject);
    snprintf(event->datacontenttype, sizeof(event->datacontenttype),
             "application/json");
    event->occurred_at = occurred_at > 0 ? occurred_at : time(NULL);
    const event_type_definition_t *definition = event_registry_find(type);
    event->expires_at = event->occurred_at + definition->default_expiry_seconds;
    event->severity = severity;
    int identity_result = 0;
    if (event_id) {
        if (!lightnvr_uuid_is_valid(event_id)) identity_result = -1;
        else snprintf(event->id, sizeof(event->id), "%s", event_id);
    } else {
        identity_result = lightnvr_uuid_generate_v4(event->id);
    }
    if (identity_result != 0 ||
        format_event_time(event->occurred_at, event->time) != 0) {
        set_error(error, error_size, "event identity or timestamp generation failed");
        event_envelope_clear(event);
        return -1;
    }
    event->data = cJSON_Duplicate(data, true);
    if (!event->data) {
        set_error(error, error_size, "event data allocation failed");
        event_envelope_clear(event);
        return -1;
    }
    if (event_envelope_validate(event, error, error_size) != 0 ||
        check_data_size(event->data, error, error_size) != 0) {
        event_envelope_clear(event);
        return -1;
    }
    return 0;
}

char *event_envelope_serialize(const event_envelope_t *event, char *error,
                               size_t error_size) {
    if (event_envelope_validate(event, error, error_size) != 0) return NULL;
    const event_type_definition_t *definition = event_registry_find(event->type);
    cJSON *root = cJSON_CreateObject();
    if (!root) {
        set_error(error, error_size, "event envelope allocation failed");
        return NULL;
    }
    bool valid = cJSON_AddStringToObject(root, "specversion",
                                         event->specversion) &&
        cJSON_AddStringToObject(root, "id", event->id) &&
        cJSON_AddStringToObject(root, "type", event->type) &&
        cJSON_AddStringToObject(root, "source", event->source) &&
        cJSON_AddStringToObject(root, "subject", event->subject) &&
        cJSON_AddStringToObject(root, "time", event->time) &&
        cJSON_AddStringToObject(root, "datacontenttype",
                               event->datacontenttype) &&
        cJSON_AddStringToObject(root, "severity",
                               event_severity_name(event->severity)) &&
        cJSON_AddStringToObject(
            root, "sensitivity",
            event_sensitivity_name(definition->sensitivity));
    /*
     * Attach the payload by reference instead of deep-copying it. cJSON stores
     * a shallow, non-owning alias, so cJSON_Delete(root) below leaves the
     * caller's tree intact and the input is never mutated. Serialization runs
     * several times per event, so this keeps the detection path off a full
     * tree duplicate each time.
     */
    if (!valid || !cJSON_AddItemReferenceToObject(root, "data", event->data)) {
        cJSON_Delete(root);
        set_error(error, error_size, "event envelope allocation failed");
        return NULL;
    }
    char *serialized = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!serialized) {
        set_error(error, error_size, "event envelope serialization failed");
        return NULL;
    }
    if (strlen(serialized) > EVENT_ENVELOPE_MAX_BYTES) {
        free(serialized);
        set_error(error, error_size, "event envelope exceeds maximum size");
        return NULL;
    }
    return serialized;
}

int event_envelope_clone(event_envelope_t *destination,
                         const event_envelope_t *source, char *error,
                         size_t error_size) {
    if (error && error_size > 0) error[0] = '\0';
    if (!destination) {
        set_error(error, error_size, "event clone destination is required");
        return -1;
    }
    memset(destination, 0, sizeof(*destination));
    if (event_envelope_validate(source, error, error_size) != 0) return -1;
    *destination = *source;
    destination->data = cJSON_Duplicate(source->data, true);
    if (!destination->data) {
        memset(destination, 0, sizeof(*destination));
        set_error(error, error_size, "event clone allocation failed");
        return -1;
    }
    return 0;
}

void event_envelope_clear(event_envelope_t *event) {
    if (!event) return;
    cJSON_Delete(event->data);
    memset(event, 0, sizeof(*event));
}
