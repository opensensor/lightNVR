/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#ifndef LIGHTNVR_DB_EVENT_DESTINATIONS_H
#define LIGHTNVR_DB_EVENT_DESTINATIONS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EVENT_DESTINATION_UUID_MAX 37
#define EVENT_DESTINATION_KEY_MAX 64
#define EVENT_DESTINATION_NAME_MAX 128
#define EVENT_DESTINATION_DESCRIPTION_MAX 512
#define EVENT_DESTINATION_TYPE_MAX 16
#define EVENT_DESTINATION_HOST_MAX 256
#define EVENT_DESTINATION_CLIENT_ID_MAX 128
#define EVENT_DESTINATION_TOPIC_TEMPLATE_MAX 512
#define EVENT_DESTINATION_STATUS_TOPIC_TEMPLATE_MAX 512
#define EVENT_DESTINATION_USERNAME_MAX 128
#define EVENT_DESTINATION_PASSWORD_MAX 256
#define EVENT_DESTINATION_TLS_MODE_MAX 16
#define EVENT_DESTINATION_PATH_MAX 512
#define EVENT_DESTINATION_VALIDATION_ERROR_MAX 256
#define EVENT_DESTINATION_MAX_COUNT 64
#define EVENT_DESTINATION_KEY_PREFIX "mqtt:"
#define EVENT_DESTINATION_WEBHOOK_KEY_PREFIX "webhook:"
#define EVENT_DESTINATION_WEBHOOK_URL_MAX 2048
#define EVENT_DESTINATION_WEBHOOK_SECRET_MAX 256
#define EVENT_DESTINATION_WEBHOOK_TIMEOUT_MIN 1000
#define EVENT_DESTINATION_WEBHOOK_TIMEOUT_MAX 60000
#define EVENT_DESTINATION_WEBHOOK_TIMEOUT_DEFAULT 10000
#define EVENT_DESTINATION_WEBHOOK_SECRET_AAD "event_destinations.webhook_secret"
#define EVENT_DESTINATION_DEFAULT_TOPIC_TEMPLATE \
    "lightnvr/v1/events/{type}/{subject_id}"
#define EVENT_DESTINATION_STATUS_INSTALLATION_PLACEHOLDER \
    "{installation_uuid}"
#define EVENT_DESTINATION_STATUS_DESTINATION_PLACEHOLDER \
    "{destination_uuid}"

typedef struct {
    char uuid[EVENT_DESTINATION_UUID_MAX];
    char name[EVENT_DESTINATION_NAME_MAX];
    char description[EVENT_DESTINATION_DESCRIPTION_MAX];
    bool enabled;
    char destination_type[EVENT_DESTINATION_TYPE_MAX];
    char broker_host[EVENT_DESTINATION_HOST_MAX];
    int broker_port;
    char client_id[EVENT_DESTINATION_CLIENT_ID_MAX];
    char topic_template[EVENT_DESTINATION_TOPIC_TEMPLATE_MAX];
    char status_topic_template[EVENT_DESTINATION_STATUS_TOPIC_TEMPLATE_MAX];
    char username[EVENT_DESTINATION_USERNAME_MAX];
    bool password_configured;
    char tls_mode[EVENT_DESTINATION_TLS_MODE_MAX];
    char ca_file[EVENT_DESTINATION_PATH_MAX];
    char cert_file[EVENT_DESTINATION_PATH_MAX];
    char key_file[EVENT_DESTINATION_PATH_MAX];
    int keepalive_seconds;
    int qos;
    int64_t revision;
    int64_t created_at;
    int64_t updated_at;
    /* Webhook delivery (destination_type == "webhook"). The secret itself is
     * never materialized in this struct; use db_event_destination_get_secret. */
    char webhook_url[EVENT_DESTINATION_WEBHOOK_URL_MAX];
    bool webhook_secret_configured;
    int webhook_timeout_ms;
    bool webhook_allow_private;
    bool webhook_allow_insecure_http;
} event_destination_t;

typedef enum {
    DB_EVENT_DESTINATION_OK = 0,
    DB_EVENT_DESTINATION_NOT_FOUND = -1,
    DB_EVENT_DESTINATION_CONFLICT = -2,
    DB_EVENT_DESTINATION_INVALID = -3,
    DB_EVENT_DESTINATION_STALE = -4,
    DB_EVENT_DESTINATION_LIMIT = -5,
    DB_EVENT_DESTINATION_IN_USE = -6,
    DB_EVENT_DESTINATION_ERROR = -7
} db_event_destination_result_t;

db_event_destination_result_t db_event_destination_validate(
    const event_destination_t *destination, const char *password,
    bool validate_password, char *error, size_t error_size);

int db_event_destination_count(void);
int db_event_destination_list(event_destination_t *destinations,
                              int max_count);
db_event_destination_result_t db_event_destination_get(
    const char *uuid, event_destination_t *destination);
db_event_destination_result_t db_event_destination_get_by_key(
    const char *key, event_destination_t *destination);

/* For destination_type == "webhook", the `password` parameter carries the
 * webhook secret: it is encrypted with secrets_crypto (AAD
 * "event_destinations.webhook_secret") and stored in webhook_secret; the
 * `password` column stays empty. MQTT destinations keep the legacy behavior.
 * Passing NULL for `password` is treated as "" (no secret). */
db_event_destination_result_t db_event_destination_create(
    event_destination_t *destination, const char *password);
/* For webhook destinations, `replace_password` replaces the stored webhook
 * secret (empty string clears it, storing SQL NULL); otherwise the stored
 * secret is left unchanged. `password == NULL` with replace_password == true
 * clears the secret. */
db_event_destination_result_t db_event_destination_update(
    event_destination_t *destination, int64_t expected_revision,
    const char *password, bool replace_password);
db_event_destination_result_t db_event_destination_delete(
    const char *uuid, int64_t expected_revision);

/* Runtime-only credential load. Callers must zero the returned buffer.
 * For webhook destinations prefer db_event_destination_get_secret(). */
db_event_destination_result_t db_event_destination_get_password(
    const char *uuid, int64_t expected_revision, char *password,
    size_t password_size);

/* Runtime-only webhook secret load. The stored value is decrypted with
 * secrets_crypto (AAD "event_destinations.webhook_secret"); this function is
 * the only place the plaintext leaves the database. Revision-checked like
 * db_event_destination_get_password(). Callers must zero the buffer. */
db_event_destination_result_t db_event_destination_get_secret(
    const char *uuid, int64_t expected_revision, char *secret,
    size_t secret_size);

bool db_event_destination_key_exists(const char *key);
/* MQTT key ("mqtt:<uuid>"); byte-identical to historical behavior. */
int db_event_destination_make_key(
    const char *uuid, char key[EVENT_DESTINATION_KEY_MAX]);
/* Key for the given destination_type ("mqtt" -> "mqtt:<uuid>",
 * "webhook" -> "webhook:<uuid>"). Returns -1 for unknown types. */
int db_event_destination_make_key_typed(
    const char *destination_type, const char *uuid,
    char key[EVENT_DESTINATION_KEY_MAX]);
uint64_t db_event_destination_generation(void);

#endif /* LIGHTNVR_DB_EVENT_DESTINATIONS_H */
