/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#include "core/ha_discovery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/logger.h"
#include "core/version.h"

void ha_discovery_slug(const char *input, char *out, size_t out_size) {
    if (!out || out_size == 0) {
        return;
    }
    size_t j = 0;
    bool last_underscore = false;
    if (input) {
        for (size_t i = 0; input[i] != '\0' && j + 1 < out_size; i++) {
            unsigned char c = (unsigned char)input[i];
            char mapped;
            if (c >= 'A' && c <= 'Z') {
                mapped = (char)(c + ('a' - 'A'));
            } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                mapped = (char)c;
            } else {
                mapped = '_';
            }
            if (mapped == '_') {
                if (j == 0 || last_underscore) {
                    continue;  /* drop leading/duplicate underscores */
                }
                last_underscore = true;
            } else {
                last_underscore = false;
            }
            out[j++] = mapped;
        }
    }
    /* Trim trailing underscore(s). */
    while (j > 0 && out[j - 1] == '_') {
        j--;
    }
    if (j == 0) {
        snprintf(out, out_size, "ha");
        return;
    }
    out[j] = '\0';
}

cJSON *ha_discovery_device_block(void) {
    cJSON *device = cJSON_CreateObject();
    if (!device) return NULL;

    cJSON *ids = cJSON_CreateArray();
    if (!ids) {
        cJSON_Delete(device);
        return NULL;
    }
    cJSON_AddItemToArray(ids, cJSON_CreateString("lightnvr"));
    cJSON_AddItemToObject(device, "identifiers", ids);
    cJSON_AddStringToObject(device, "name", "LightNVR");
    cJSON_AddStringToObject(device, "manufacturer", "OpenSensor");
    cJSON_AddStringToObject(device, "model", "LightNVR");
    cJSON_AddStringToObject(device, "sw_version", LIGHTNVR_VERSION_STRING);

    return device;
}

cJSON *ha_discovery_origin_block(void) {
    cJSON *origin = cJSON_CreateObject();
    if (!origin) return NULL;

    cJSON_AddStringToObject(origin, "name", "LightNVR");
    cJSON_AddStringToObject(origin, "sw", LIGHTNVR_VERSION_STRING);
    cJSON_AddStringToObject(origin, "url", "https://github.com/opensensor/lightNVR");

    return origin;
}

cJSON *ha_discovery_availability_block(const char *topic_prefix) {
    char topic[HA_DISCOVERY_TOPIC_MAX];
    snprintf(topic, sizeof(topic), "%s/availability",
             topic_prefix ? topic_prefix : "lightnvr");

    cJSON *avail = cJSON_CreateObject();
    if (!avail) return NULL;
    cJSON_AddStringToObject(avail, "topic", topic);
    cJSON_AddStringToObject(avail, "payload_available", "online");
    cJSON_AddStringToObject(avail, "payload_not_available", "offline");

    cJSON *list = cJSON_CreateArray();
    if (!list) {
        cJSON_Delete(avail);
        return NULL;
    }
    cJSON_AddItemToArray(list, avail);
    return list;
}

/* Attach the common per-entity fields: unique id, default entity id, name,
 * icon, availability, device and origin. Returns false on allocation failure. */
static bool add_common_fields(cJSON *payload, const char *unique_id,
                              const char *entity_id, const char *name,
                              const char *icon, const char *topic_prefix) {
    cJSON_AddStringToObject(payload, "unique_id", unique_id);
    cJSON_AddStringToObject(payload, "default_entity_id", entity_id);
    cJSON_AddStringToObject(payload, "name", name);
    if (icon && icon[0] != '\0') {
        cJSON_AddStringToObject(payload, "icon", icon);
    }

    cJSON *availability = ha_discovery_availability_block(topic_prefix);
    cJSON *device = ha_discovery_device_block();
    cJSON *origin = ha_discovery_origin_block();
    if (!availability || !device || !origin) {
        cJSON_Delete(availability);
        cJSON_Delete(device);
        cJSON_Delete(origin);
        return false;
    }
    cJSON_AddItemToObject(payload, "availability", availability);
    cJSON_AddItemToObject(payload, "device", device);
    cJSON_AddItemToObject(payload, "origin", origin);
    return true;
}

static bool emit_message(ha_discovery_message_t *out, int max_out, int *count,
                         const char *ha_prefix, const char *component,
                         const char *object, cJSON *payload) {
    if (*count >= max_out) {
        cJSON_Delete(payload);
        return false;
    }

    char topic[HA_DISCOVERY_TOPIC_MAX];
    int written = snprintf(topic, sizeof(topic), "%s/%s/lightnvr/%s/config",
                           ha_prefix, component, object);
    if (written < 0 || (size_t)written >= sizeof(topic)) {
        cJSON_Delete(payload);
        return false;
    }

    char *json = cJSON_PrintUnformatted(payload);
    cJSON_Delete(payload);
    if (!json) {
        return false;
    }
    if (strlen(json) >= sizeof(out[*count].payload)) {
        log_warn("HA discovery payload for %s exceeds buffer", topic);
        free(json);
        return false;
    }
    snprintf(out[*count].topic, sizeof(out[*count].topic), "%s", topic);
    snprintf(out[*count].payload, sizeof(out[*count].payload), "%s", json);
    free(json);
    (*count)++;
    return true;
}

static bool add_switch_entity(ha_discovery_message_t *out, int max_out, int *count,
                              const char *ha_prefix, const char *topic_prefix,
                              const char *slug, const char *stream_name,
                              const char *kind, const char *value_key,
                              const char *icon) {
    char unique_id[256];
    char topic_object[256];
    char entity_id[300];
    char name[320];
    snprintf(unique_id, sizeof(unique_id), "lightnvr_%s_%s", slug, kind);
    snprintf(topic_object, sizeof(topic_object), "%s_%s", slug, kind);
    snprintf(entity_id, sizeof(entity_id), "switch.%s", unique_id);
    snprintf(name, sizeof(name), "%s %s", stream_name,
             strcmp(kind, "recording") == 0 ? "Recording" : "Detection");

    cJSON *payload = cJSON_CreateObject();
    if (!payload) return false;

    if (!add_common_fields(payload, unique_id, entity_id, name, icon, topic_prefix)) {
        cJSON_Delete(payload);
        return false;
    }

    char command_topic[HA_DISCOVERY_TOPIC_MAX];
    char state_topic[HA_DISCOVERY_TOPIC_MAX];
    char value_template[64];
    snprintf(command_topic, sizeof(command_topic), "%s/lightnvr/%s/%s/set",
             topic_prefix, slug, kind);
    snprintf(state_topic, sizeof(state_topic), "%s/lightnvr/%s/state",
             topic_prefix, slug);
    snprintf(value_template, sizeof(value_template), "{{ value_json.%s }}", value_key);

    cJSON_AddStringToObject(payload, "command_topic", command_topic);
    cJSON_AddStringToObject(payload, "state_topic", state_topic);
    cJSON_AddStringToObject(payload, "value_template", value_template);
    cJSON_AddStringToObject(payload, "payload_on", "ON");
    cJSON_AddStringToObject(payload, "payload_off", "OFF");

    return emit_message(out, max_out, count, ha_prefix, "switch", topic_object, payload);
}

static bool add_preset_button(ha_discovery_message_t *out, int max_out, int *count,
                              const char *ha_prefix, const char *topic_prefix,
                              const char *slug, const char *stream_name,
                              const char *preset_name) {
    char preset_slug[HA_DISCOVERY_NAME_MAX];
    ha_discovery_slug(preset_name, preset_slug, sizeof(preset_slug));

    char unique_id[320];
    char topic_object[320];
    char entity_id[384];
    char name[384];
    snprintf(unique_id, sizeof(unique_id), "lightnvr_%s_preset_%s", slug, preset_slug);
    snprintf(topic_object, sizeof(topic_object), "%s_preset_%s", slug, preset_slug);
    snprintf(entity_id, sizeof(entity_id), "button.%s", unique_id);
    snprintf(name, sizeof(name), "%s %s", stream_name, preset_name);

    cJSON *payload = cJSON_CreateObject();
    if (!payload) return false;

    if (!add_common_fields(payload, unique_id, entity_id, name, "mdi:cctv", topic_prefix)) {
        cJSON_Delete(payload);
        return false;
    }

    char command_topic[HA_DISCOVERY_TOPIC_MAX];
    snprintf(command_topic, sizeof(command_topic), "%s/lightnvr/%s/preset/%s/press",
             topic_prefix, slug, preset_slug);
    cJSON_AddStringToObject(payload, "command_topic", command_topic);
    cJSON_AddStringToObject(payload, "payload_press", "PRESS");

    return emit_message(out, max_out, count, ha_prefix, "button", topic_object, payload);
}

static bool add_last_plate_sensor(ha_discovery_message_t *out, int max_out, int *count,
                                  const char *ha_prefix, const char *topic_prefix,
                                  const char *slug, const char *stream_name) {
    char unique_id[256];
    char topic_object[256];
    char entity_id[300];
    char name[320];
    snprintf(unique_id, sizeof(unique_id), "lightnvr_%s_last_plate", slug);
    snprintf(topic_object, sizeof(topic_object), "%s_last_plate", slug);
    snprintf(entity_id, sizeof(entity_id), "sensor.%s", unique_id);
    snprintf(name, sizeof(name), "%s Last Plate", stream_name);

    cJSON *payload = cJSON_CreateObject();
    if (!payload) return false;

    if (!add_common_fields(payload, unique_id, entity_id, name, "mdi:car", topic_prefix)) {
        cJSON_Delete(payload);
        return false;
    }

    char state_topic[HA_DISCOVERY_TOPIC_MAX];
    snprintf(state_topic, sizeof(state_topic), "%s/lightnvr/%s/last_plate",
             topic_prefix, slug);
    cJSON_AddStringToObject(payload, "state_topic", state_topic);

    return emit_message(out, max_out, count, ha_prefix, "sensor", topic_object, payload);
}

int ha_build_discovery_payloads(const char *ha_prefix, const char *topic_prefix,
                                bool last_plate_enabled,
                                const ha_discovery_stream_t *streams,
                                int num_streams,
                                ha_discovery_message_t *out, int max_out) {
    if (!ha_prefix || !topic_prefix || !out || !streams || num_streams < 0 || max_out <= 0) {
        return -1;
    }

    int count = 0;
    for (int i = 0; i < num_streams; i++) {
        const ha_discovery_stream_t *stream = &streams[i];
        if (!stream->name || stream->name[0] == '\0') {
            continue;
        }

        char slug[HA_DISCOVERY_NAME_MAX];
        ha_discovery_slug(stream->name, slug, sizeof(slug));

        if (!add_switch_entity(out, max_out, &count, ha_prefix, topic_prefix,
                               slug, stream->name,
                               "recording", "recording", "mdi:record-circle")) {
            return -1;
        }
        if (!add_switch_entity(out, max_out, &count, ha_prefix, topic_prefix,
                               slug, stream->name,
                               "detection", "detection", "mdi:motion-sensor")) {
            return -1;
        }

        if (stream->ptz_enabled) {
            char seen[HA_DISCOVERY_MAX_PRESETS][HA_DISCOVERY_NAME_MAX];
            int seen_count = 0;
            int limit = stream->preset_count;
            if (limit > HA_DISCOVERY_MAX_PRESETS) {
                limit = HA_DISCOVERY_MAX_PRESETS;
            }
            for (int p = 0; p < limit; p++) {
                const char *preset_name = stream->preset_names[p];
                if (!preset_name || preset_name[0] == '\0') {
                    continue;
                }
                char preset_slug[HA_DISCOVERY_NAME_MAX];
                ha_discovery_slug(preset_name, preset_slug, sizeof(preset_slug));
                bool duplicate = false;
                for (int s = 0; s < seen_count; s++) {
                    if (strcmp(seen[s], preset_slug) == 0) {
                        duplicate = true;
                        break;
                    }
                }
                if (duplicate) {
                    continue;  /* keep unique_id unique */
                }
                snprintf(seen[seen_count], sizeof(seen[seen_count]), "%s", preset_slug);
                seen_count++;

                if (!add_preset_button(out, max_out, &count, ha_prefix, topic_prefix,
                                       slug, stream->name, preset_name)) {
                    return -1;
                }
            }
        }

        if (last_plate_enabled) {
            if (!add_last_plate_sensor(out, max_out, &count, ha_prefix, topic_prefix,
                                       slug, stream->name)) {
                return -1;
            }
        }
    }

    return count;
}
