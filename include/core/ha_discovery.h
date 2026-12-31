/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_HA_DISCOVERY_H
#define LIGHTNVR_HA_DISCOVERY_H

#include <stdbool.h>
#include <stddef.h>

#include <cjson/cJSON.h>

/* Contract shared with the Home Assistant MQTT command/state plane (G12A/G12B).
 *
 * Per-stream entities built by ha_build_discovery_payloads():
 *   - switch.lightnvr_<slug>_recording   command: <topic_prefix>/lightnvr/<slug>/recording/set  (payload ON/OFF)
 *   - switch.lightnvr_<slug>_detection   command: <topic_prefix>/lightnvr/<slug>/detection/set  (payload ON/OFF)
 *   - button.lightnvr_<slug>_preset_<p>  command: <topic_prefix>/lightnvr/<slug>/preset/<p>/press (payload PRESS)
 *   - sensor.lightnvr_<slug>_last_plate  state:   <topic_prefix>/lightnvr/<slug>/last_plate (plain text)
 *
 * Switch state is reported as JSON on <topic_prefix>/lightnvr/<slug>/state with the
 * shape {"recording":"ON"|"OFF","detection":"ON"|"OFF"}. The JSON state document is
 * published alongside the commands by G12B (it does not exist yet); until then the
 * switches report "unknown" in Home Assistant. Availability uses the shared
 * "<topic_prefix>/availability" topic ("online"/"offline"), matching the existing
 * camera/binary_sensor/sensor discovery entities.
 *
 * <slug> is the lowercased HA-safe slug of the stream name (see ha_discovery_slug):
 * [a-z0-9_] only, runs of invalid characters collapse to a single underscore.
 */

#define HA_DISCOVERY_MAX_PRESETS 8
#define HA_DISCOVERY_TOPIC_MAX 512
#define HA_DISCOVERY_PAYLOAD_MAX 2048
#define HA_DISCOVERY_NAME_MAX 128

typedef struct {
    char topic[HA_DISCOVERY_TOPIC_MAX];
    char payload[HA_DISCOVERY_PAYLOAD_MAX];
} ha_discovery_message_t;

typedef struct {
    const char *name;       /* Raw stream name (display name source). */
    bool ptz_enabled;       /* Preset buttons are only built for PTZ streams. */
    const char *preset_names[HA_DISCOVERY_MAX_PRESETS]; /* Preset display names. */
    int preset_count;       /* Number of valid entries in preset_names. */
} ha_discovery_stream_t;

/* Lowercase, HA-legal object_id slug: [a-z0-9_], collapsing repeats,
 * no leading/trailing '_'. Empty input yields "ha". */
void ha_discovery_slug(const char *input, char *out, size_t out_size);

/* Shared HA device/origin blocks (caller must cJSON_Delete the result). */
cJSON *ha_discovery_device_block(void);
cJSON *ha_discovery_origin_block(void);

/* Shared availability array ("<topic_prefix>/availability", online/offline). */
cJSON *ha_discovery_availability_block(const char *topic_prefix);

/*
 * Build retained discovery messages for the given streams.
 *
 * last_plate_enabled gates the sensor.lightnvr_<slug>_last_plate entity (opt-in
 * via [mqtt] mqtt_ha_last_plate); when false no last-plate entity is emitted.
 * PTZ preset buttons are emitted only for streams with ptz_enabled and at most
 * HA_DISCOVERY_MAX_PRESETS per stream; duplicate preset slugs are dropped to
 * keep unique_id values unique.
 *
 * Writes at most max_out messages to `out`; returns the number written, or -1
 * on invalid arguments or overflow.
 */
int ha_build_discovery_payloads(const char *ha_prefix, const char *topic_prefix,
                                bool last_plate_enabled,
                                const ha_discovery_stream_t *streams,
                                int num_streams,
                                ha_discovery_message_t *out, int max_out);

#endif /* LIGHTNVR_HA_DISCOVERY_H */
