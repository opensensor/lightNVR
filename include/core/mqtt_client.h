/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_MQTT_CLIENT_H
#define LIGHTNVR_MQTT_CLIENT_H

#include <stdbool.h>
#include <time.h>
#include "core/config.h"
#include "core/event_envelope.h"
#include "core/mqtt_presence.h"
#include "video/detection_result.h"

#ifdef ENABLE_MQTT

/**
 * Initialize the MQTT client
 * Must be called before any other MQTT functions
 * 
 * @param config Pointer to the application configuration
 * @return 0 on success, -1 on failure
 */
int mqtt_init(const config_t *config);

/**
 * Connect to the MQTT broker
 * Uses settings from the config passed to mqtt_init()
 * Handles reconnection automatically via the loop thread
 * 
 * @return 0 on success, -1 on failure
 */
int mqtt_connect(void);

/**
 * Check if MQTT client is connected
 * 
 * @return true if connected, false otherwise
 */
bool mqtt_is_connected(void);

/** Copy bounded default-broker connection/presence counters. */
void mqtt_get_presence_stats(mqtt_presence_stats_t *stats);

/**
 * Publish a detection event to MQTT
 * Topic format: {topic_prefix}/detections/{stream_name}
 * Payload: JSON with detection data
 * 
 * @param stream_name Name of the stream where detection occurred
 * @param result Detection results to publish
 * @param timestamp Timestamp of the detection
 * @return 0 on success, -1 on failure
 */
int mqtt_publish_detection(const char *stream_name, const detection_result_t *result, time_t timestamp);

/**
 * Publish a normalized versioned event envelope.
 * Topic: {topic_prefix}/v1/events/{type}/{subject-id}
 */
int mqtt_publish_event(const event_envelope_t *event);

/**
 * Publish a raw message to a custom topic
 *
 * @param topic Full topic path (topic_prefix is NOT automatically prepended)
 * @param payload Message payload (null-terminated string)
 * @param retain Whether to set the retain flag
 * @return 0 on success, -1 on failure
 */
void mqtt_publish_ha_last_plate(const char *stream_name, const char *plate);
int mqtt_publish_raw(const char *topic, const char *payload, bool retain);

/**
 * Publish and wait for libmosquitto's QoS-specific completion callback.
 * QoS 1/2 therefore waits for PUBACK/PUBCOMP; QoS 0 waits until the message is
 * handed to the local operating system. Intended for the durable outbox worker,
 * never for capture or event-bus threads.
 */
int mqtt_publish_raw_confirmed(const char *topic, const char *payload,
                               bool retain, int timeout_ms);

/**
 * Publish binary data to a topic (e.g., JPEG snapshots)
 *
 * @param topic Full topic path
 * @param data Binary data buffer
 * @param len Length of data in bytes
 * @param retain Whether to set the retain flag
 * @return 0 on success, -1 on failure
 */
int mqtt_publish_binary(const char *topic, const void *data, size_t len, bool retain);

/**
 * Publish Home Assistant MQTT discovery messages for all configured streams.
 * Publishes camera, binary_sensor (motion), and sensor (object counts) entities.
 * Called on connect and when stream configuration changes.
 *
 * @return 0 on success, -1 on failure
 */
int mqtt_publish_ha_discovery(void);

/**
 * Update the motion state for a camera stream.
 * Publishes ON to the motion topic when detection occurs.
 * After a timeout with no new detections, publishes OFF.
 *
 * @param stream_name Name of the stream
 * @param result Detection results (NULL to force OFF)
 */
void mqtt_set_motion_state(const char *stream_name, const detection_result_t *result);

/**
 * Start Home Assistant services (snapshot timer, motion timeout checker).
 * Should be called after MQTT is connected and HA discovery is published.
 *
 * @return 0 on success, -1 on failure
 */
int mqtt_start_ha_services(void);

/**
 * Stop Home Assistant services.
 * Should be called before MQTT cleanup.
 */
void mqtt_stop_ha_services(void);

/**
 * Disconnect from the MQTT broker gracefully
 */
void mqtt_disconnect(void);

/**
 * Cleanup MQTT resources
 * Should be called when shutting down the application
 */
void mqtt_cleanup(void);

/**
 * Reinitialize MQTT client with current configuration.
 * Performs cleanup → init → connect → HA discovery/services.
 * Used for hot-reload when settings change from the web UI.
 *
 * @param config Pointer to the (updated) application configuration
 * @return 0 on success, -1 on failure
 */
int mqtt_reinit(const config_t *config);

#else /* ENABLE_MQTT not defined */

/* Stub implementations when MQTT is disabled */
static inline int mqtt_init(const config_t *config) { (void)config; return 0; }
static inline int mqtt_connect(void) { return 0; }
static inline bool mqtt_is_connected(void) { return false; }
static inline void mqtt_get_presence_stats(mqtt_presence_stats_t *stats) {
    mqtt_presence_get_stats(stats);
}
static inline int mqtt_publish_detection(const char *stream_name, const detection_result_t *result, time_t timestamp) {
    (void)stream_name; (void)result; (void)timestamp; return 0;
}
static inline int mqtt_publish_event(const event_envelope_t *event) {
    (void)event; return 0;
}
static inline void mqtt_publish_ha_last_plate(const char *stream_name, const char *plate) {
    (void)stream_name; (void)plate;
}
static inline int mqtt_publish_raw(const char *topic, const char *payload, bool retain) {
    (void)topic; (void)payload; (void)retain; return 0;
}
static inline int mqtt_publish_raw_confirmed(const char *topic,
                                             const char *payload,
                                             bool retain, int timeout_ms) {
    (void)topic; (void)payload; (void)retain; (void)timeout_ms; return 0;
}
static inline int mqtt_publish_binary(const char *topic, const void *data, size_t len, bool retain) {
    (void)topic; (void)data; (void)len; (void)retain; return 0;
}
static inline int mqtt_publish_ha_discovery(void) { return 0; }
static inline void mqtt_set_motion_state(const char *stream_name, const detection_result_t *result) {
    (void)stream_name; (void)result;
}
static inline int mqtt_start_ha_services(void) { return 0; }
static inline void mqtt_stop_ha_services(void) {}
static inline void mqtt_disconnect(void) {}
static inline void mqtt_cleanup(void) {}
static inline int mqtt_reinit(const config_t *config) { (void)config; return 0; }

#endif /* ENABLE_MQTT */

#endif /* LIGHTNVR_MQTT_CLIENT_H */
