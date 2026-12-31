/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

/* Discovery payload builder tests for the G12A HA entities: per-stream
 * recording/detection switches, PTZ preset buttons and the opt-in
 * last-plate sensor. */

#include <string.h>
#include <stdio.h>
#include <stdbool.h>

#include <cjson/cJSON.h>

#include "core/ha_discovery.h"
#include "unity.h"

#define HA_PREFIX "homeassistant"
#define TOPIC_PREFIX "lightnvr"

static const char *preset_lobby = "Lobby";
static const char *preset_driveway = "Driveway";

static int build_two_streams(bool last_plate, ha_discovery_message_t *out, int max_out,
                             ha_discovery_stream_t *streams) {
    streams[0] = (ha_discovery_stream_t){
        .name = "Front Door",
        .ptz_enabled = true,
        .preset_names = { preset_lobby, preset_driveway },
        .preset_count = 2,
    };
    streams[1] = (ha_discovery_stream_t){
        .name = "Warehouse",
        .ptz_enabled = false,
        .preset_names = { NULL },
        .preset_count = 0,
    };
    return ha_build_discovery_payloads(HA_PREFIX, TOPIC_PREFIX, last_plate,
                                       streams, 2, out, max_out);
}

static const ha_discovery_message_t *find_by_topic(const ha_discovery_message_t *msgs,
                                                   int count, const char *topic) {
    for (int i = 0; i < count; i++) {
        if (strcmp(msgs[i].topic, topic) == 0) return &msgs[i];
    }
    return NULL;
}

static cJSON *parse_payload(const ha_discovery_message_t *msg) {
    return cJSON_Parse(msg->payload);
}

static void assert_common_entity(const cJSON *payload, const char *unique_id,
                                 const char *entity_id, const char *name) {
    const cJSON *uid = cJSON_GetObjectItemCaseSensitive(payload, "unique_id");
    const cJSON *eid = cJSON_GetObjectItemCaseSensitive(payload, "default_entity_id");
    const cJSON *nm = cJSON_GetObjectItemCaseSensitive(payload, "name");
    TEST_ASSERT_TRUE(cJSON_IsString(uid));
    TEST_ASSERT_TRUE(cJSON_IsString(eid));
    TEST_ASSERT_TRUE(cJSON_IsString(nm));
    TEST_ASSERT_EQUAL_STRING(unique_id, uid->valuestring);
    TEST_ASSERT_EQUAL_STRING(entity_id, eid->valuestring);
    TEST_ASSERT_EQUAL_STRING(name, nm->valuestring);

    const cJSON *availability = cJSON_GetObjectItemCaseSensitive(payload, "availability");
    TEST_ASSERT_TRUE(cJSON_IsArray(availability));
    TEST_ASSERT_EQUAL_INT(1, cJSON_GetArraySize(availability));
    const cJSON *entry = cJSON_GetArrayItem(availability, 0);
    const cJSON *topic = cJSON_GetObjectItemCaseSensitive(entry, "topic");
    TEST_ASSERT_TRUE(cJSON_IsString(topic));
    TEST_ASSERT_EQUAL_STRING(TOPIC_PREFIX "/availability", topic->valuestring);

    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(payload, "device"));
    TEST_ASSERT_NOT_NULL(cJSON_GetObjectItemCaseSensitive(payload, "origin"));
}

void test_slug_sanitizes_name(void) {
    char slug[64];
    ha_discovery_slug("Front Door", slug, sizeof(slug));
    TEST_ASSERT_EQUAL_STRING("front_door", slug);
    ha_discovery_slug("  ", slug, sizeof(slug));
    TEST_ASSERT_EQUAL_STRING("ha", slug);
    ha_discovery_slug("Cam-01!!", slug, sizeof(slug));
    TEST_ASSERT_EQUAL_STRING("cam_01", slug);
    ha_discovery_slug("A__B", slug, sizeof(slug)); /* runs collapse */
    TEST_ASSERT_EQUAL_STRING("a_b", slug);
    ha_discovery_slug("_Lead_", slug, sizeof(slug));
    TEST_ASSERT_EQUAL_STRING("lead", slug);
}

void test_switches_have_command_state_and_availability(void) {
    ha_discovery_message_t msgs[16];
    ha_discovery_stream_t streams[2];
    int count = build_two_streams(false, msgs, 16, streams);
    TEST_ASSERT_EQUAL_INT(6, count); /* 2 switches x 2 streams + 2 preset buttons */

    const char *expected_topics[] = {
        "homeassistant/switch/lightnvr/front_door_recording/config",
        "homeassistant/switch/lightnvr/front_door_detection/config",
        "homeassistant/switch/lightnvr/warehouse_recording/config",
        "homeassistant/switch/lightnvr/warehouse_detection/config",
    };
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_NOT_NULL(find_by_topic(msgs, count, expected_topics[i]));
    }

    const ha_discovery_message_t *rec =
        find_by_topic(msgs, count, "homeassistant/switch/lightnvr/front_door_recording/config");
    cJSON *payload = parse_payload(rec);
    TEST_ASSERT_NOT_NULL(payload);
    assert_common_entity(payload, "lightnvr_front_door_recording",
                         "switch.lightnvr_front_door_recording",
                         "Front Door Recording");
    cJSON *command = cJSON_GetObjectItemCaseSensitive(payload, "command_topic");
    cJSON *state = cJSON_GetObjectItemCaseSensitive(payload, "state_topic");
    cJSON *tpl = cJSON_GetObjectItemCaseSensitive(payload, "value_template");
    cJSON *on = cJSON_GetObjectItemCaseSensitive(payload, "payload_on");
    cJSON *off = cJSON_GetObjectItemCaseSensitive(payload, "payload_off");
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/recording/set", command->valuestring);
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/state", state->valuestring);
    TEST_ASSERT_EQUAL_STRING("{{ value_json.recording }}", tpl->valuestring);
    TEST_ASSERT_EQUAL_STRING("ON", on->valuestring);
    TEST_ASSERT_EQUAL_STRING("OFF", off->valuestring);
    cJSON_Delete(payload);

    const ha_discovery_message_t *det =
        find_by_topic(msgs, count, "homeassistant/switch/lightnvr/front_door_detection/config");
    payload = parse_payload(det);
    TEST_ASSERT_NOT_NULL(payload);
    assert_common_entity(payload, "lightnvr_front_door_detection",
                         "switch.lightnvr_front_door_detection",
                         "Front Door Detection");
    command = cJSON_GetObjectItemCaseSensitive(payload, "command_topic");
    tpl = cJSON_GetObjectItemCaseSensitive(payload, "value_template");
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/detection/set", command->valuestring);
    TEST_ASSERT_EQUAL_STRING("{{ value_json.detection }}", tpl->valuestring);
    cJSON_Delete(payload);
}

void test_ptz_preset_buttons_published(void) {
    ha_discovery_message_t msgs[16];
    ha_discovery_stream_t streams[2];
    int count = build_two_streams(false, msgs, 16, streams);
    TEST_ASSERT_EQUAL_INT(6, count);

    const ha_discovery_message_t *lobby =
        find_by_topic(msgs, count, "homeassistant/button/lightnvr/front_door_preset_lobby/config");
    TEST_ASSERT_NOT_NULL(lobby);
    cJSON *payload = parse_payload(lobby);
    TEST_ASSERT_NOT_NULL(payload);
    assert_common_entity(payload, "lightnvr_front_door_preset_lobby",
                         "button.lightnvr_front_door_preset_lobby",
                         "Front Door Lobby");
    cJSON *command = cJSON_GetObjectItemCaseSensitive(payload, "command_topic");
    cJSON *press = cJSON_GetObjectItemCaseSensitive(payload, "payload_press");
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/preset/lobby/press", command->valuestring);
    TEST_ASSERT_EQUAL_STRING("PRESS", press->valuestring);
    cJSON_Delete(payload);

    const ha_discovery_message_t *driveway =
        find_by_topic(msgs, count, "homeassistant/button/lightnvr/front_door_preset_driveway/config");
    TEST_ASSERT_NOT_NULL(driveway);
    cJSON_Delete(parse_payload(driveway));

    /* Non-PTZ stream must not get preset buttons. */
    TEST_ASSERT_NULL(find_by_topic(msgs, count,
                                   "homeassistant/button/lightnvr/warehouse_preset_lobby/config"));
}

void test_last_plate_sensor_opt_in(void) {
    ha_discovery_message_t msgs[16];
    ha_discovery_stream_t streams[2];

    /* Opt-out: no last-plate entity anywhere. */
    int count = build_two_streams(false, msgs, 16, streams);
    TEST_ASSERT_NULL(find_by_topic(msgs, count,
                                   "homeassistant/sensor/lightnvr/front_door_last_plate/config"));
    TEST_ASSERT_NULL(find_by_topic(msgs, count,
                                   "homeassistant/sensor/lightnvr/warehouse_last_plate/config"));

    /* Opt-in: one sensor per stream. */
    count = build_two_streams(true, msgs, 16, streams);
    TEST_ASSERT_EQUAL_INT(8, count);

    const ha_discovery_message_t *plate =
        find_by_topic(msgs, count, "homeassistant/sensor/lightnvr/front_door_last_plate/config");
    TEST_ASSERT_NOT_NULL(plate);
    cJSON *payload = parse_payload(plate);
    TEST_ASSERT_NOT_NULL(payload);
    assert_common_entity(payload, "lightnvr_front_door_last_plate",
                         "sensor.lightnvr_front_door_last_plate",
                         "Front Door Last Plate");
    cJSON *state = cJSON_GetObjectItemCaseSensitive(payload, "state_topic");
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/last_plate", state->valuestring);
    cJSON_Delete(payload);
}

void test_preset_slug_matches_command_contract(void) {
    /* Preset names are slugged the same way stream names are; the HA command
     * path (ha_command.c) slugifies the preset slug from the topic the same
     * way, so the emitted discovery topic must use the exact slug. */
    ha_discovery_message_t msgs[16];
    ha_discovery_stream_t streams[1] = {
        { .name = "Front Door", .ptz_enabled = true,
          .preset_names = { "North Gate" },
          .preset_count = 1 },
    };
    int count = ha_build_discovery_payloads(HA_PREFIX, TOPIC_PREFIX, false,
                                            streams, 1, msgs, 16);
    TEST_ASSERT_EQUAL_INT(3, count); /* 2 switches + 1 preset button */

    const ha_discovery_message_t *btn =
        find_by_topic(msgs, count, "homeassistant/button/lightnvr/front_door_preset_north_gate/config");
    TEST_ASSERT_NOT_NULL(btn);
    cJSON *payload = parse_payload(btn);
    TEST_ASSERT_NOT_NULL(payload);
    const cJSON *command = cJSON_GetObjectItemCaseSensitive(payload, "command_topic");
    TEST_ASSERT_TRUE(cJSON_IsString(command));
    TEST_ASSERT_EQUAL_STRING("lightnvr/lightnvr/front_door/preset/north_gate/press",
                             command->valuestring);
    cJSON_Delete(payload);
}

void test_preset_cap_and_dedup(void) {
    ha_discovery_message_t msgs[16];
    /* preset_count (9) exceeds the 8-slot array: builder must cap at 8, and
     * the duplicate "Lobby" slug must be dropped. */
    ha_discovery_stream_t streams[1] = {
        { .name = "Cam", .ptz_enabled = true,
          .preset_names = { "Lobby", "Lobby", "Garden", "Dock", "Roof",
                            "North", "South", "East" },
          .preset_count = 9 },
    };

    int count = ha_build_discovery_payloads(HA_PREFIX, TOPIC_PREFIX, false,
                                            streams, 1, msgs, 16);
    /* 2 switches + 8 preset slots, minus 1 duplicate slug = 9 messages */
    TEST_ASSERT_EQUAL_INT(2 + 7, count);

    int button_count = 0;
    for (int i = 0; i < count; i++) {
        if (strncmp(msgs[i].topic, "homeassistant/button/", strlen("homeassistant/button/")) == 0) {
            button_count++;
        }
    }
    TEST_ASSERT_EQUAL_INT(7, button_count);

    TEST_ASSERT_NULL(find_by_topic(msgs, count,
                                   "homeassistant/button/lightnvr/cam_preset_west/config"));
}

void test_unique_ids_are_unique_across_streams(void) {
    ha_discovery_message_t msgs[16];
    ha_discovery_stream_t streams[2];
    int count = build_two_streams(true, msgs, 16, streams);
    TEST_ASSERT_EQUAL_INT(8, count);

    char seen[16][64];
    int seen_count = 0;
    for (int i = 0; i < count; i++) {
        cJSON *payload = cJSON_Parse(msgs[i].payload);
        TEST_ASSERT_NOT_NULL(payload);
        const cJSON *uid = cJSON_GetObjectItemCaseSensitive(payload, "unique_id");
        TEST_ASSERT_TRUE(cJSON_IsString(uid));
        for (int j = 0; j < seen_count; j++) {
            TEST_ASSERT_NOT_EQUAL_STRING(seen[j], uid->valuestring);
        }
        snprintf(seen[seen_count], sizeof(seen[seen_count]), "%s", uid->valuestring);
        seen_count++;
        cJSON_Delete(payload);
    }
}

void setUp(void) {}
void tearDown(void) {}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_slug_sanitizes_name);
    RUN_TEST(test_switches_have_command_state_and_availability);
    RUN_TEST(test_ptz_preset_buttons_published);
    RUN_TEST(test_last_plate_sensor_opt_in);
    RUN_TEST(test_preset_slug_matches_command_contract);
    RUN_TEST(test_preset_cap_and_dedup);
    RUN_TEST(test_unique_ids_are_unique_across_streams);
    return UNITY_END();
}
