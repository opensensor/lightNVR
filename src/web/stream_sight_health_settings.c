/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/* T-G4D: sight-health stream settings; see include/web/stream_sight_health_settings.h. */

#include "web/stream_sight_health_settings.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int fail(char *error, size_t error_size, const char *message) {
    if (error && error_size) snprintf(error, error_size, "%s", message);
    return -1;
}

static int fail_key(char *error, size_t error_size, const char *format, const char *key) {
    if (error && error_size) snprintf(error, error_size, format, key);
    return -1;
}

/* Threshold keys consumed by the detection core: numbers, finite, >= 0. */
static const char *const SIGHT_HEALTH_THRESHOLD_KEYS[] = {
    "variance_min",
    "mad_covered_max",
    "moved_mad_min",
    "moved_pixel_fraction",
    "moved_pixel_delta",
    "laplacian_ratio",
    "laplacian_floor",
};

/* Timing/confirmation keys, integer ranges. */
static const struct {
    const char *key;
    double min;
    double max;
} SIGHT_HEALTH_INT_KEYS[] = {
    { "ptz_suppress_sec",    5.0, 120.0 },
    { "sample_interval_sec", 1.0, 60.0 },
    { "cooldown_sec",        0.0, 86400.0 },
    { "confirm_count",       1.0, 10.0 },
};

static bool is_known_key(const char *key) {
    for (size_t i = 0; i < sizeof(SIGHT_HEALTH_THRESHOLD_KEYS) / sizeof(SIGHT_HEALTH_THRESHOLD_KEYS[0]); i++) {
        if (strcmp(SIGHT_HEALTH_THRESHOLD_KEYS[i], key) == 0) return true;
    }
    for (size_t i = 0; i < sizeof(SIGHT_HEALTH_INT_KEYS) / sizeof(SIGHT_HEALTH_INT_KEYS[0]); i++) {
        if (strcmp(SIGHT_HEALTH_INT_KEYS[i].key, key) == 0) return true;
    }
    return false;
}

/* Validate a single threshold value: finite number, >= 0. */
static bool valid_threshold(const cJSON *item) {
    return item && cJSON_IsNumber(item) && isfinite(item->valuedouble) &&
           item->valuedouble >= 0.0;
}

static bool valid_integer_in_range(const cJSON *item, double min, double max) {
    return item && cJSON_IsNumber(item) && isfinite(item->valuedouble) &&
           item->valuedouble == floor(item->valuedouble) &&
           item->valuedouble >= min && item->valuedouble <= max;
}

/* Validate every key in an incoming config object. Unknown keys are rejected. */
static int validate_config_object(const cJSON *obj, char *error, size_t error_size) {
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, obj) {
        if (!item->string) {
            return fail(error, error_size, "sight_health_config contains an anonymous member");
        }
        const char *key = item->string;
        if (!is_known_key(key)) {
            return fail_key(error, error_size, "sight_health_config: unknown key '%s'", key);
        }
        for (size_t i = 0; i < sizeof(SIGHT_HEALTH_THRESHOLD_KEYS) / sizeof(SIGHT_HEALTH_THRESHOLD_KEYS[0]); i++) {
            if (strcmp(SIGHT_HEALTH_THRESHOLD_KEYS[i], key) == 0) {
                if (!valid_threshold(item)) {
                    return fail_key(error, error_size,
                        "sight_health_config: '%s' must be a finite number >= 0", key);
                }
                goto next;
            }
        }
        for (size_t i = 0; i < sizeof(SIGHT_HEALTH_INT_KEYS) / sizeof(SIGHT_HEALTH_INT_KEYS[0]); i++) {
            if (strcmp(SIGHT_HEALTH_INT_KEYS[i].key, key) == 0) {
                if (!valid_integer_in_range(item, SIGHT_HEALTH_INT_KEYS[i].min,
                                            SIGHT_HEALTH_INT_KEYS[i].max)) {
                    return fail_key(error, error_size,
                        "sight_health_config: '%s' is out of range", key);
                }
                goto next;
            }
        }
next:
        ;
    }
    return 0;
}

/*
 * Merge an already-validated incoming object over the stored object. Output
 * is written to `out` (NUL-terminated, size out_size). Keys are emitted in a
 * fixed order so equal objects produce identical strings.
 */
static int merge_config(const char *stored, const cJSON *incoming,
                        char *out, size_t out_size,
                        char *error, size_t error_size) {
    cJSON *stored_obj = NULL;
    if (stored && stored[0] != '\0') {
        stored_obj = cJSON_Parse(stored);
        if (stored_obj && !cJSON_IsObject(stored_obj)) {
            cJSON_Delete(stored_obj);
            stored_obj = NULL;
        }
    }

    cJSON *merged = cJSON_CreateObject();
    if (!merged) {
        if (stored_obj) cJSON_Delete(stored_obj);
        return fail(error, error_size, "sight_health_config could not be merged");
    }

    const char *keys[16];
    size_t key_count = 0;
    for (size_t i = 0; i < sizeof(SIGHT_HEALTH_THRESHOLD_KEYS) / sizeof(SIGHT_HEALTH_THRESHOLD_KEYS[0]); i++) {
        keys[key_count++] = SIGHT_HEALTH_THRESHOLD_KEYS[i];
    }
    for (size_t i = 0; i < sizeof(SIGHT_HEALTH_INT_KEYS) / sizeof(SIGHT_HEALTH_INT_KEYS[0]); i++) {
        keys[key_count++] = SIGHT_HEALTH_INT_KEYS[i].key;
    }

    for (size_t i = 0; i < key_count; i++) {
        const cJSON *pick = NULL;
        const char *key = keys[i];
        const cJSON *inc = cJSON_GetObjectItemCaseSensitive(incoming, key);
        if (inc) {
            pick = inc;
        } else if (stored_obj) {
            const cJSON *old = cJSON_GetObjectItemCaseSensitive(stored_obj, key);
            if (old && cJSON_IsNumber(old)) pick = old;
        }
        if (pick) {
            cJSON_AddItemToObject(merged, key, cJSON_CreateNumber(pick->valuedouble));
        }
    }

    if (stored_obj) cJSON_Delete(stored_obj);

    char *printed = cJSON_PrintUnformatted(merged);
    cJSON_Delete(merged);
    if (!printed) {
        return fail(error, error_size, "sight_health_config could not be encoded");
    }
    if (strlen(printed) >= out_size) {
        free(printed);
        return fail(error, error_size, "sight_health_config is too large");
    }
    memcpy(out, printed, strlen(printed) + 1);
    free(printed);
    return 0;
}

void stream_sight_health_settings_to_json(cJSON *object, const stream_config_t *config) {
    if (!object || !config) return;
    cJSON_AddBoolToObject(object, "sight_health_enabled", config->sight_health_enabled);
    if (config->sight_health_config[0] != '\0') {
        cJSON *parsed = cJSON_Parse(config->sight_health_config);
        if (parsed && cJSON_IsObject(parsed)) {
            cJSON_AddItemToObject(object, "sight_health_config", parsed);
            return;
        }
        if (parsed) cJSON_Delete(parsed);
    }
    cJSON_AddItemToObject(object, "sight_health_config", cJSON_CreateNull());
}

int stream_sight_health_settings_apply_json(const cJSON *body, stream_config_t *config,
                                            bool *changed, char *error, size_t error_size) {
    if (changed) *changed = false;
    if (!body || !config) return fail(error, error_size, "sight health settings are invalid");

    const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(body, "sight_health_enabled");
    const cJSON *cfg = cJSON_GetObjectItemCaseSensitive(body, "sight_health_config");

    if (enabled && !cJSON_IsBool(enabled)) {
        return fail(error, error_size, "sight_health_enabled must be a boolean");
    }
    if (cfg && !cJSON_IsNull(cfg) && !cJSON_IsObject(cfg)) {
        return fail(error, error_size, "sight_health_config must be a JSON object or null");
    }
    if (cfg && cJSON_IsObject(cfg) &&
        validate_config_object(cfg, error, error_size) != 0) {
        return -1;
    }

    char merged[SIGHT_HEALTH_CONFIG_MAX];
    bool cfg_changed = false;
    if (cfg) {
        if (cJSON_IsNull(cfg)) {
            cfg_changed = config->sight_health_config[0] != '\0';
            merged[0] = '\0';
        } else {
            if (merge_config(config->sight_health_config, cfg, merged, sizeof(merged),
                             error, error_size) != 0) {
                return -1;
            }
            cfg_changed = strcmp(merged, config->sight_health_config) != 0;
        }
    }

    bool enabled_changed = enabled && (cJSON_IsTrue(enabled) != config->sight_health_enabled);

    if (enabled) config->sight_health_enabled = cJSON_IsTrue(enabled);
    if (cfg) {
        if (cJSON_IsNull(cfg)) {
            config->sight_health_config[0] = '\0';
        } else {
            memcpy(config->sight_health_config, merged, strlen(merged) + 1);
        }
    }
    if (changed) *changed = enabled_changed || cfg_changed;
    return 0;
}
