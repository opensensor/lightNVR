/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 OpenSensor Engineering and LightNVR contributors
 *
 * This file is part of LightNVR <https://github.com/opensensor/lightNVR>.
 */

#define _POSIX_C_SOURCE 200809L

#include "database/db_event_destinations.h"

#include "core/logger.h"
#include <ctype.h>
#include <pthread.h>
#include <sqlite3.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "database/db_core.h"
#include "database/db_event_outbox.h"
#include "utils/memory.h"
#include "utils/secrets_crypto.h"
#include "utils/strings.h"
#include "utils/uuid.h"

#define EVENT_DESTINATION_SELECT_FIELDS \
    "uuid,name,description,enabled,destination_type,broker_host," \
    "broker_port,client_id,topic_template,status_topic_template," \
    "username,(password<>'')," \
    "tls_mode,ca_file,cert_file,key_file,keepalive_seconds,qos," \
    "revision,created_at,updated_at," \
    "webhook_url,(webhook_secret<>''),webhook_timeout_ms," \
    "webhook_allow_private,webhook_allow_insecure_http"

static bool destination_type_is_webhook(const char *destination_type) {
    return destination_type && strcmp(destination_type, "webhook") == 0;
}

static atomic_uint_fast64_t DESTINATION_GENERATION = 1;

static void set_error(char *error, size_t error_size, const char *format, ...) {
    if (!error || error_size == 0 || error[0] != '\0') return;
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(error, error_size, format, arguments);
    va_end(arguments);
}

static bool valid_text(const char *value, size_t maximum, bool required) {
    if (!value) return false;
    size_t length = strnlen(value, maximum);
    if (length == maximum || (required && length == 0)) return false;
    for (const unsigned char *cursor = (const unsigned char *)value;
         *cursor; cursor++) {
        if (iscntrl(*cursor)) return false;
    }
    return true;
}

static bool valid_host(const char *host) {
    if (!valid_text(host, EVENT_DESTINATION_HOST_MAX, true) ||
        strstr(host, "://")) {
        return false;
    }
    for (const unsigned char *cursor = (const unsigned char *)host;
         *cursor; cursor++) {
        if (isspace(*cursor) || *cursor == '/' || *cursor == '\\' ||
            *cursor == '?' || *cursor == '#') {
            return false;
        }
    }
    return true;
}

static bool valid_path(const char *path, bool required) {
    if (!valid_text(path, EVENT_DESTINATION_PATH_MAX, required)) return false;
    return path[0] == '\0' || path[0] == '/';
}

static bool valid_topic_template(const char *topic) {
    if (!valid_text(topic, EVENT_DESTINATION_TOPIC_TEMPLATE_MAX, true)) {
        return false;
    }
    bool has_type = false;
    bool has_subject_id = false;
    size_t maximum_expanded_length = 0;
    for (size_t index = 0; topic[index] != '\0';) {
        if (topic[index] == '+' || topic[index] == '#') return false;
        if (topic[index] == '}') return false;
        if (topic[index] != '{') {
            maximum_expanded_length++;
            index++;
            continue;
        }
        if (strncmp(topic + index, "{type}", 6) == 0) {
            has_type = true;
            maximum_expanded_length += EVENT_TYPE_MAX - 1;
            index += 6;
        } else if (strncmp(topic + index, "{subject_id}", 12) == 0) {
            has_subject_id = true;
            maximum_expanded_length += EVENT_SUBJECT_MAX - 1;
            index += 12;
        } else {
            return false;
        }
        if (maximum_expanded_length >= EVENT_OUTBOX_TOPIC_MAX) return false;
    }
    return has_type && has_subject_id && topic[0] != '/' &&
        topic[strlen(topic) - 1] != '/' &&
        maximum_expanded_length < EVENT_OUTBOX_TOPIC_MAX;
}

static bool valid_status_topic_template(const char *topic) {
    if (!valid_text(topic, EVENT_DESTINATION_STATUS_TOPIC_TEMPLATE_MAX,
                    false)) {
        return false;
    }
    if (topic[0] == '\0') return true;

    bool has_installation_uuid = false;
    size_t maximum_expanded_length = 0U;
    for (size_t index = 0U; topic[index] != '\0';) {
        if (topic[index] == '+' || topic[index] == '#' ||
            topic[index] == '}') {
            return false;
        }
        if (topic[index] != '{') {
            maximum_expanded_length++;
            index++;
            continue;
        }
        if (strncmp(topic + index,
                    EVENT_DESTINATION_STATUS_INSTALLATION_PLACEHOLDER,
                    sizeof(EVENT_DESTINATION_STATUS_INSTALLATION_PLACEHOLDER)
                        - 1U) == 0) {
            has_installation_uuid = true;
            maximum_expanded_length += 36U;
            index += sizeof(
                EVENT_DESTINATION_STATUS_INSTALLATION_PLACEHOLDER) - 1U;
        } else if (strncmp(
                       topic + index,
                       EVENT_DESTINATION_STATUS_DESTINATION_PLACEHOLDER,
                       sizeof(
                           EVENT_DESTINATION_STATUS_DESTINATION_PLACEHOLDER)
                           - 1U) == 0) {
            maximum_expanded_length += 36U;
            index += sizeof(
                EVENT_DESTINATION_STATUS_DESTINATION_PLACEHOLDER) - 1U;
        } else {
            return false;
        }
        if (maximum_expanded_length >= EVENT_OUTBOX_TOPIC_MAX) return false;
    }
    return has_installation_uuid && topic[0] != '/' &&
           topic[strlen(topic) - 1U] != '/' &&
           maximum_expanded_length < EVENT_OUTBOX_TOPIC_MAX;
}

static bool valid_password(const char *password) {
    return valid_text(password, EVENT_DESTINATION_PASSWORD_MAX, false);
}

static bool valid_webhook_secret(const char *secret) {
    return valid_text(secret, EVENT_DESTINATION_WEBHOOK_SECRET_MAX, false);
}

static bool webhook_host_chars_valid(const char *host, size_t length,
                                     bool bracketed_ipv6) {
    if (length == 0) return false;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)host[i];
        if (bracketed_ipv6) {
            /* RFC 5952 interior: hex digits, ':' and '.' (IPv4-mapped). */
            if (!isxdigit(c) && c != ':' && c != '.') return false;
        } else {
            if (!isalnum(c) && c != '-' && c != '.' && c != '_') {
                return false;
            }
        }
    }
    if (bracketed_ipv6) {
        bool has_colon = false;
        for (size_t i = 0; i < length; i++) {
            if (host[i] == ':') has_colon = true;
        }
        return has_colon;
    }
    return true;
}

static bool valid_webhook_url(const char *url, bool allow_insecure_http,
                              char *error, size_t error_size) {
    if (!url || !valid_text(url, EVENT_DESTINATION_WEBHOOK_URL_MAX, true)) {
        set_error(error, error_size, "webhook URL is required");
        return false;
    }
    if (strchr(url, '#')) {
        set_error(error, error_size,
                  "webhook URL must not contain a fragment");
        return false;
    }
    const char *scheme_sep = strstr(url, "://");
    if (!scheme_sep) {
        set_error(error, error_size,
                  "webhook URL is missing a scheme");
        return false;
    }
    size_t scheme_len = (size_t)(scheme_sep - url);
    for (size_t i = 0; i < scheme_len; i++) {
        if (!isalpha((unsigned char)url[i])) {
            set_error(error, error_size, "webhook URL scheme is invalid");
            return false;
        }
    }
    bool is_https = scheme_len == 5 && strncasecmp(url, "https", 5) == 0;
    bool is_http = scheme_len == 4 && strncasecmp(url, "http", 4) == 0;
    if (!is_https && !(is_http && allow_insecure_http)) {
        set_error(error, error_size,
                  "webhook URL must use https unless webhook_allow_insecure_http is set");
        return false;
    }
    const char *authority = scheme_sep + 3;
    if (*authority == '\0') {
        set_error(error, error_size, "webhook URL is missing a host");
        return false;
    }
    /* Authority ends at the first '/', '?' or '#'. */
    const char *auth_end = authority;
    while (*auth_end && *auth_end != '/' && *auth_end != '?' &&
           *auth_end != '#') {
        auth_end++;
    }
    size_t auth_len = (size_t)(auth_end - authority);
    if (auth_end == authority) {
        set_error(error, error_size, "webhook URL is missing a host");
        return false;
    }
    if (memchr(authority, '@', auth_len)) {
        set_error(error, error_size,
                  "webhook URL must not contain userinfo (user:password@host)");
        return false;
    }
    const char *host = authority;
    size_t host_len = auth_len;
    const char *port_text = NULL;
    bool bracketed = authority[0] == '[';
    if (bracketed) {
        const char *close = memchr(authority, ']', auth_len);
        if (!close) {
            set_error(error, error_size,
                      "webhook URL has an unterminated IPv6 host");
            return false;
        }
        host = authority + 1;
        host_len = (size_t)(close - host);
        const char *after = close + 1;
        if (after < authority + auth_len) {
            if (*after != ':') {
                set_error(error, error_size,
                          "webhook URL has unexpected data after the host");
                return false;
            }
            port_text = after + 1;
            if (port_text >= authority + auth_len) {
                set_error(error, error_size,
                          "webhook URL has an empty port");
                return false;
            }
        }
    } else {
        const char *colon = memchr(authority, ':', auth_len);
        if (colon) {
            if (memchr(colon + 1, ':',
                       auth_len - (size_t)(colon - authority) - 1)) {
                set_error(error, error_size,
                          "webhook URL host contains multiple colons");
                return false;
            }
            host = authority;
            host_len = (size_t)(colon - authority);
            port_text = colon + 1;
        }
    }
    if (!webhook_host_chars_valid(host, host_len, bracketed)) {
        set_error(error, error_size, "webhook URL host is invalid");
        return false;
    }
    if (port_text) {
        size_t port_len = (size_t)((authority + auth_len) - port_text);
        if (port_len == 0 || port_len > 5) {
            set_error(error, error_size,
                      "webhook URL port must be between 1 and 65535");
            return false;
        }
        int port = 0;
        for (size_t i = 0; i < port_len; i++) {
            if (!isdigit((unsigned char)port_text[i])) {
                set_error(error, error_size,
                          "webhook URL port must be numeric");
                return false;
            }
            port = port * 10 + (port_text[i] - '0');
        }
        if (port < 1 || port > 65535) {
            set_error(error, error_size,
                      "webhook URL port must be between 1 and 65535");
            return false;
        }
    }
    return true;
}

db_event_destination_result_t db_event_destination_validate(
    const event_destination_t *destination, const char *password,
    bool validate_password, char *error, size_t error_size) {
    if (error && error_size > 0) error[0] = '\0';
    if (!destination ||
        !valid_text(destination->name, sizeof(destination->name), true) ||
        !valid_text(destination->description,
                    sizeof(destination->description), false)) {
        set_error(error, error_size,
                  "destination name or description is invalid");
        return DB_EVENT_DESTINATION_INVALID;
    }
    char normalized_name[EVENT_DESTINATION_NAME_MAX];
    if (copy_trimmed_value(normalized_name, sizeof(normalized_name),
                           destination->name, 0) == 0) {
        set_error(error, error_size, "destination name cannot be blank");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (!valid_text(destination->destination_type,
                    sizeof(destination->destination_type), true) ||
        (strcmp(destination->destination_type, "mqtt") != 0 &&
         strcmp(destination->destination_type, "webhook") != 0)) {
        set_error(error, error_size,
                  "destination type must be mqtt or webhook");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (destination_type_is_webhook(destination->destination_type)) {
        if (!valid_webhook_url(destination->webhook_url,
                               destination->webhook_allow_insecure_http,
                               error, error_size)) {
            return DB_EVENT_DESTINATION_INVALID;
        }
        if (destination->webhook_timeout_ms <
                EVENT_DESTINATION_WEBHOOK_TIMEOUT_MIN ||
            destination->webhook_timeout_ms >
                EVENT_DESTINATION_WEBHOOK_TIMEOUT_MAX) {
            set_error(error, error_size,
                      "webhook timeout must be between 1000 and 60000 "
                      "milliseconds");
            return DB_EVENT_DESTINATION_INVALID;
        }
        if (validate_password && !valid_webhook_secret(password)) {
            set_error(error, error_size,
                      "webhook secret is invalid");
            return DB_EVENT_DESTINATION_INVALID;
        }
        return DB_EVENT_DESTINATION_OK;
    }
    if (!valid_host(destination->broker_host) ||
        destination->broker_port < 1 || destination->broker_port > 65535) {
        set_error(error, error_size, "broker host or port is invalid");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (!valid_text(destination->client_id,
                    sizeof(destination->client_id), true) ||
        !valid_topic_template(destination->topic_template) ||
        !valid_status_topic_template(destination->status_topic_template)) {
        set_error(error, error_size,
                  "client ID, event topic template, or status topic template "
                  "is invalid");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (!valid_text(destination->username,
                    sizeof(destination->username), false) ||
        (validate_password && !valid_password(password))) {
        set_error(error, error_size, "MQTT credentials are invalid");
        return DB_EVENT_DESTINATION_INVALID;
    }
    bool password_configured = validate_password
        ? password && password[0] != '\0'
        : destination->password_configured;
    if (password_configured && destination->username[0] == '\0') {
        set_error(error, error_size,
                  "a password requires an MQTT username");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (!valid_text(destination->tls_mode,
                    sizeof(destination->tls_mode), true)) {
        set_error(error, error_size, "TLS mode is invalid");
        return DB_EVENT_DESTINATION_INVALID;
    }
    bool disabled = strcmp(destination->tls_mode, "disabled") == 0;
    bool system = strcmp(destination->tls_mode, "system") == 0;
    bool custom_ca = strcmp(destination->tls_mode, "custom_ca") == 0;
    bool mutual = strcmp(destination->tls_mode, "mutual") == 0;
    if ((!disabled && !system && !custom_ca && !mutual) ||
        !valid_path(destination->ca_file, custom_ca || mutual) ||
        !valid_path(destination->cert_file, mutual) ||
        !valid_path(destination->key_file, mutual) ||
        ((disabled || system) &&
         (destination->ca_file[0] || destination->cert_file[0] ||
          destination->key_file[0])) ||
        (custom_ca &&
         (destination->cert_file[0] || destination->key_file[0]))) {
        set_error(error, error_size,
                  "TLS mode and certificate paths are inconsistent");
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (destination->keepalive_seconds < 5 ||
        destination->keepalive_seconds > 3600 ||
        destination->qos < 0 || destination->qos > 2) {
        set_error(error, error_size,
                  "keepalive or QoS is out of range");
        return DB_EVENT_DESTINATION_INVALID;
    }
    return DB_EVENT_DESTINATION_OK;
}

static void copy_column(char *destination, size_t destination_size,
                        sqlite3_stmt *statement, int column) {
    const char *value = (const char *)sqlite3_column_text(statement, column);
    safe_strcpy(destination, value ? value : "", destination_size, 0);
}

static void populate(sqlite3_stmt *statement,
                     event_destination_t *destination) {
    memset(destination, 0, sizeof(*destination));
    copy_column(destination->uuid, sizeof(destination->uuid), statement, 0);
    copy_column(destination->name, sizeof(destination->name), statement, 1);
    copy_column(destination->description, sizeof(destination->description),
                statement, 2);
    destination->enabled = sqlite3_column_int(statement, 3) != 0;
    copy_column(destination->destination_type,
                sizeof(destination->destination_type), statement, 4);
    copy_column(destination->broker_host, sizeof(destination->broker_host),
                statement, 5);
    destination->broker_port = sqlite3_column_int(statement, 6);
    copy_column(destination->client_id, sizeof(destination->client_id),
                statement, 7);
    copy_column(destination->topic_template,
                sizeof(destination->topic_template), statement, 8);
    copy_column(destination->status_topic_template,
                sizeof(destination->status_topic_template), statement, 9);
    copy_column(destination->username, sizeof(destination->username),
                statement, 10);
    destination->password_configured =
        sqlite3_column_int(statement, 11) != 0;
    copy_column(destination->tls_mode, sizeof(destination->tls_mode),
                statement, 12);
    copy_column(destination->ca_file, sizeof(destination->ca_file),
                statement, 13);
    copy_column(destination->cert_file, sizeof(destination->cert_file),
                statement, 14);
    copy_column(destination->key_file, sizeof(destination->key_file),
                statement, 15);
    destination->keepalive_seconds = sqlite3_column_int(statement, 16);
    destination->qos = sqlite3_column_int(statement, 17);
    destination->revision = sqlite3_column_int64(statement, 18);
    destination->created_at = sqlite3_column_int64(statement, 19);
    destination->updated_at = sqlite3_column_int64(statement, 20);
    copy_column(destination->webhook_url, sizeof(destination->webhook_url),
                statement, 21);
    destination->webhook_secret_configured =
        sqlite3_column_int(statement, 22) != 0;
    destination->webhook_timeout_ms = sqlite3_column_int(statement, 23);
    destination->webhook_allow_private =
        sqlite3_column_int(statement, 24) != 0;
    destination->webhook_allow_insecure_http =
        sqlite3_column_int(statement, 25) != 0;
}

static db_event_destination_result_t get_locked(
    sqlite3 *db, const char *uuid, event_destination_t *destination) {
    const char *sql = "SELECT " EVENT_DESTINATION_SELECT_FIELDS
        " FROM event_destinations WHERE uuid=? LIMIT 1;";
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    db_event_destination_result_t outcome = DB_EVENT_DESTINATION_NOT_FOUND;
    if (result == SQLITE_ROW) {
        populate(statement, destination);
        outcome = DB_EVENT_DESTINATION_OK;
    } else if (result != SQLITE_DONE) {
        outcome = DB_EVENT_DESTINATION_ERROR;
    }
    if (statement) sqlite3_finalize(statement);
    return outcome;
}

static int count_locked(sqlite3 *db) {
    sqlite3_stmt *statement = NULL;
    int count = -1;
    if (sqlite3_prepare_v2(
            db, "SELECT count(*) FROM event_destinations;", -1,
            &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        count = sqlite3_column_int(statement, 0);
    }
    if (statement) sqlite3_finalize(statement);
    return count;
}

int db_event_destination_count(void) {
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    pthread_mutex_lock(mutex);
    int count = count_locked(db);
    pthread_mutex_unlock(mutex);
    return count;
}

int db_event_destination_list(event_destination_t *destinations,
                              int max_count) {
    if (!destinations || max_count <= 0) return -1;
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return -1;
    const char *sql = "SELECT " EVENT_DESTINATION_SELECT_FIELDS
        " FROM event_destinations ORDER BY name COLLATE NOCASE,uuid;";
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    int count = 0;
    while (result == SQLITE_OK && count < max_count &&
           (result = sqlite3_step(statement)) == SQLITE_ROW) {
        populate(statement, &destinations[count++]);
    }
    if (result != SQLITE_DONE && result != SQLITE_ROW) count = -1;
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    return count;
}

db_event_destination_result_t db_event_destination_get(
    const char *uuid, event_destination_t *destination) {
    if (!lightnvr_uuid_is_valid(uuid) || !destination) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    pthread_mutex_lock(mutex);
    db_event_destination_result_t result = get_locked(db, uuid, destination);
    pthread_mutex_unlock(mutex);
    return result;
}

static const char *key_prefix_for_type(const char *destination_type) {
    if (!destination_type) return NULL;
    if (strcmp(destination_type, "mqtt") == 0) {
        return EVENT_DESTINATION_KEY_PREFIX;
    }
    if (strcmp(destination_type, "webhook") == 0) {
        return EVENT_DESTINATION_WEBHOOK_KEY_PREFIX;
    }
    return NULL;
}

int db_event_destination_make_key(
    const char *uuid, char key[EVENT_DESTINATION_KEY_MAX]) {
    /* Historical behavior: MQTT destinations were the only type, so the
     * untyped helper keeps emitting "mqtt:<uuid>" byte-for-byte. */
    return db_event_destination_make_key_typed("mqtt", uuid, key);
}

int db_event_destination_make_key_typed(
    const char *destination_type, const char *uuid,
    char key[EVENT_DESTINATION_KEY_MAX]) {
    const char *prefix = key_prefix_for_type(destination_type);
    if (!prefix || !lightnvr_uuid_is_valid(uuid) || !key) return -1;
    int written = snprintf(key, EVENT_DESTINATION_KEY_MAX, "%s%s",
                           prefix, uuid);
    return written > 0 && written < EVENT_DESTINATION_KEY_MAX ? 0 : -1;
}

static const char *uuid_from_key(const char *key) {
    if (!key) return NULL;
    const char *prefixes[] = {EVENT_DESTINATION_KEY_PREFIX,
                              EVENT_DESTINATION_WEBHOOK_KEY_PREFIX};
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); i++) {
        size_t prefix_length = strlen(prefixes[i]);
        if (strncmp(key, prefixes[i], prefix_length) != 0) continue;
        const char *uuid = key + prefix_length;
        if (lightnvr_uuid_is_valid(uuid)) return uuid;
        return NULL;
    }
    return NULL;
}

db_event_destination_result_t db_event_destination_get_by_key(
    const char *key, event_destination_t *destination) {
    const char *uuid = uuid_from_key(key);
    return uuid ? db_event_destination_get(uuid, destination)
                : DB_EVENT_DESTINATION_INVALID;
}

bool db_event_destination_key_exists(const char *key) {
    event_destination_t destination;
    return db_event_destination_get_by_key(key, &destination) ==
        DB_EVENT_DESTINATION_OK;
}

/* Binds columns 1..16 (shared) plus the webhook_* block as columns 17..20.
 * For webhook rows the MQTT-only columns bind as SQL NULL. */
static void bind_update_fields(sqlite3_stmt *statement,
                               const event_destination_t *destination,
                               const char *normalized_name) {
    bool is_webhook =
        destination_type_is_webhook(destination->destination_type);
    sqlite3_bind_text(statement, 1, normalized_name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 2, destination->description, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_int(statement, 3, destination->enabled ? 1 : 0);
    sqlite3_bind_text(statement, 4, destination->destination_type, -1,
                      SQLITE_TRANSIENT);
    if (is_webhook) {
        sqlite3_bind_null(statement, 5);
        sqlite3_bind_null(statement, 6);
        sqlite3_bind_null(statement, 7);
        sqlite3_bind_null(statement, 8);
    } else {
        sqlite3_bind_text(statement, 5, destination->broker_host, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_int(statement, 6, destination->broker_port);
        sqlite3_bind_text(statement, 7, destination->client_id, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 8, destination->topic_template, -1,
                          SQLITE_TRANSIENT);
    }
    sqlite3_bind_text(statement, 9, destination->status_topic_template, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 10, destination->username, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 11, destination->tls_mode, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 12, destination->ca_file, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 13, destination->cert_file, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_text(statement, 14, destination->key_file, -1,
                      SQLITE_TRANSIENT);
    sqlite3_bind_int(statement, 15, destination->keepalive_seconds);
    sqlite3_bind_int(statement, 16, destination->qos);
    if (is_webhook) {
        sqlite3_bind_text(statement, 17, destination->webhook_url, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_int(statement, 18, destination->webhook_timeout_ms);
    } else {
        sqlite3_bind_null(statement, 17);
        sqlite3_bind_int(statement, 18,
                         EVENT_DESTINATION_WEBHOOK_TIMEOUT_DEFAULT);
    }
    sqlite3_bind_int(statement, 19,
                     destination->webhook_allow_private ? 1 : 0);
    sqlite3_bind_int(statement, 20,
                     destination->webhook_allow_insecure_http ? 1 : 0);
}

/* Encrypts a plaintext secret for storage as webhook_secret. On success
 * writes the "enc:v1:" sentinel string to encrypted (which must hold at
 * least secrets_encrypted_string_size(strlen(plaintext)) bytes). */
static int encrypt_webhook_secret(const char *plaintext, char *encrypted,
                                  size_t encrypted_size) {
    if (!plaintext) return -1;
    return secrets_encrypt_string(encrypted, encrypted_size, plaintext,
                                  EVENT_DESTINATION_WEBHOOK_SECRET_AAD);
}

/* AAD for the MQTT password column (matches the backfill convention). */
#define DEST_MQTT_PASSWORD_AAD "event_destinations.password"

/* Encrypts any plaintext destination secret with the given AAD. */
static int encrypt_secret(const char *plaintext, char *encrypted,
                          size_t encrypted_size, const char *aad) {
    if (!plaintext) return -1;
    return secrets_encrypt_string(encrypted, encrypted_size, plaintext, aad);
}

db_event_destination_result_t db_event_destination_create(
    event_destination_t *destination, const char *password) {
    if (!password) password = "";
    char error[EVENT_DESTINATION_VALIDATION_ERROR_MAX] = {0};
    if (!destination || db_event_destination_validate(
            destination, password, true, error, sizeof(error)) !=
            DB_EVENT_DESTINATION_OK) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (lightnvr_uuid_generate_v4(destination->uuid) != 0) {
        return DB_EVENT_DESTINATION_ERROR;
    }
    char normalized_name[EVENT_DESTINATION_NAME_MAX];
    copy_trimmed_value(normalized_name, sizeof(normalized_name),
                       destination->name, 0);
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    bool is_webhook =
        destination_type_is_webhook(destination->destination_type);
    /* Encrypt the webhook secret before touching the database. MQTT rows
     * never carry one. */
    char encrypted_secret[512];
    bool have_secret = false;
    if (is_webhook && password[0] != '\0') {
        if (encrypt_webhook_secret(password, encrypted_secret,
                                   sizeof(encrypted_secret)) != 0) {
            return DB_EVENT_DESTINATION_ERROR;
        }
        have_secret = true;
    }
    /* MQTT password: encrypt at rest. Plaintext only when no key is configured
     * (matches the backfill's no-key behavior); encryption failure aborts the
     * write. */
    char encrypted_password[512];
    const char *mqtt_password = password;
    if (!is_webhook && password[0] != '\0') {
        if (secrets_is_encrypted(password)) {
            mqtt_password = password; /* already ciphertext; store as-is */
        } else if (!secrets_crypto_available()) {
            log_warn("event destination create: secrets key unavailable; storing MQTT password unencrypted");
        } else if (encrypt_secret(password, encrypted_password,
                                  sizeof(encrypted_password),
                                  DEST_MQTT_PASSWORD_AAD) != 0) {
            log_error("event destination create: failed to encrypt MQTT password");
            return DB_EVENT_DESTINATION_ERROR;
        } else {
            mqtt_password = encrypted_password;
        }
    }
    const char *sql = is_webhook
        ? "INSERT INTO event_destinations("
          "uuid,name,description,enabled,destination_type,"
          "webhook_url,webhook_secret,webhook_timeout_ms,"
          "webhook_allow_private,webhook_allow_insecure_http) "
          "VALUES(?,?,?,?,?,?,?,?,?,?);"
        : "INSERT INTO event_destinations("
          "uuid,name,description,enabled,destination_type,broker_host,"
          "broker_port,client_id,topic_template,status_topic_template,"
          "username,password,tls_mode,"
          "ca_file,cert_file,key_file,keepalive_seconds,qos) "
          "VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?);";
    pthread_mutex_lock(mutex);
    if (count_locked(db) >= EVENT_DESTINATION_MAX_COUNT) {
        pthread_mutex_unlock(mutex);
        return DB_EVENT_DESTINATION_LIMIT;
    }
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, destination->uuid, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 2, normalized_name, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 3, destination->description, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_int(statement, 4, destination->enabled ? 1 : 0);
        sqlite3_bind_text(statement, 5, destination->destination_type, -1,
                          SQLITE_TRANSIENT);
        if (is_webhook) {
            sqlite3_bind_text(statement, 6, destination->webhook_url, -1,
                              SQLITE_TRANSIENT);
            if (have_secret) {
                sqlite3_bind_text(statement, 7, encrypted_secret, -1,
                                  SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_null(statement, 7);
            }
            sqlite3_bind_int(statement, 8, destination->webhook_timeout_ms);
            sqlite3_bind_int(statement, 9,
                             destination->webhook_allow_private ? 1 : 0);
            sqlite3_bind_int(statement, 10,
                             destination->webhook_allow_insecure_http ? 1 : 0);
        } else {
            sqlite3_bind_text(statement, 6, destination->broker_host, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_int(statement, 7, destination->broker_port);
            sqlite3_bind_text(statement, 8, destination->client_id, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 9, destination->topic_template, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 10,
                              destination->status_topic_template, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 11, destination->username, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 12, mqtt_password, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 13, destination->tls_mode, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 14, destination->ca_file, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 15, destination->cert_file, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_text(statement, 16, destination->key_file, -1,
                              SQLITE_TRANSIENT);
            sqlite3_bind_int(statement, 17, destination->keepalive_seconds);
            sqlite3_bind_int(statement, 18, destination->qos);
        }
        result = sqlite3_step(statement);
    }
    if (statement) sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        pthread_mutex_unlock(mutex);
        return (result & 0xff) == SQLITE_CONSTRAINT
            ? DB_EVENT_DESTINATION_CONFLICT : DB_EVENT_DESTINATION_ERROR;
    }
    atomic_fetch_add_explicit(&DESTINATION_GENERATION, 1,
                              memory_order_relaxed);
    db_event_destination_result_t outcome =
        get_locked(db, destination->uuid, destination);
    pthread_mutex_unlock(mutex);
    return outcome;
}

db_event_destination_result_t db_event_destination_update(
    event_destination_t *destination, int64_t expected_revision,
    const char *password, bool replace_password) {
    if (replace_password && !password) password = "";
    char error[EVENT_DESTINATION_VALIDATION_ERROR_MAX] = {0};
    if (!destination || !lightnvr_uuid_is_valid(destination->uuid) ||
        expected_revision < 1 || db_event_destination_validate(
            destination, password, replace_password, error, sizeof(error)) !=
            DB_EVENT_DESTINATION_OK) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    char normalized_name[EVENT_DESTINATION_NAME_MAX];
    copy_trimmed_value(normalized_name, sizeof(normalized_name),
                       destination->name, 0);
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    bool is_webhook =
        destination_type_is_webhook(destination->destination_type);
    /* Encrypt the replacement webhook secret (if any) before touching the
     * database. */
    char encrypted_secret[512];
    bool have_secret = false;
    if (replace_password && is_webhook && password[0] != '\0') {
        if (encrypt_webhook_secret(password, encrypted_secret,
                                   sizeof(encrypted_secret)) != 0) {
            return DB_EVENT_DESTINATION_ERROR;
        }
        have_secret = true;
    }
    /* MQTT password replacement: encrypt at rest (same policy as create). */
    char encrypted_password[512];
    const char *mqtt_password = password;
    if (replace_password && !is_webhook && password[0] != '\0') {
        if (secrets_is_encrypted(password)) {
            mqtt_password = password;
        } else if (!secrets_crypto_available()) {
            log_warn("event destination update: secrets key unavailable; storing MQTT password unencrypted");
        } else if (encrypt_secret(password, encrypted_password,
                                  sizeof(encrypted_password),
                                  DEST_MQTT_PASSWORD_AAD) != 0) {
            log_error("event destination update: failed to encrypt MQTT password");
            return DB_EVENT_DESTINATION_ERROR;
        } else {
            mqtt_password = encrypted_password;
        }
    }
    const char *sql;
    if (replace_password) {
        sql =
            "UPDATE event_destinations SET name=?,description=?,enabled=?,"
            "destination_type=?,broker_host=?,broker_port=?,client_id=?,"
            "topic_template=?,status_topic_template=?,username=?,tls_mode=?,"
            "ca_file=?,cert_file=?,"
            "key_file=?,keepalive_seconds=?,qos=?,"
            "webhook_url=?,webhook_timeout_ms=?,webhook_allow_private=?,"
            "webhook_allow_insecure_http=?,password=?,webhook_secret=?,"
            "revision=revision+1,updated_at=strftime('%s','now') "
            "WHERE uuid=? AND revision=?;";
    } else if (is_webhook) {
        /* Keep the stored secret; clear any legacy MQTT password. */
        sql =
            "UPDATE event_destinations SET name=?,description=?,enabled=?,"
            "destination_type=?,broker_host=?,broker_port=?,client_id=?,"
            "topic_template=?,status_topic_template=?,username=?,tls_mode=?,"
            "ca_file=?,cert_file=?,"
            "key_file=?,keepalive_seconds=?,qos=?,"
            "webhook_url=?,webhook_timeout_ms=?,webhook_allow_private=?,"
            "webhook_allow_insecure_http=?,password='',"
            "revision=revision+1,updated_at=strftime('%s','now') "
            "WHERE uuid=? AND revision=?;";
    } else {
        /* Keep the stored password; drop any stale webhook secret. */
        sql =
            "UPDATE event_destinations SET name=?,description=?,enabled=?,"
            "destination_type=?,broker_host=?,broker_port=?,client_id=?,"
            "topic_template=?,status_topic_template=?,username=?,tls_mode=?,"
            "ca_file=?,cert_file=?,"
            "key_file=?,keepalive_seconds=?,qos=?,"
            "webhook_url=?,webhook_timeout_ms=?,webhook_allow_private=?,"
            "webhook_allow_insecure_http=?,webhook_secret=NULL,"
            "revision=revision+1,updated_at=strftime('%s','now') "
            "WHERE uuid=? AND revision=?;";
    }
    pthread_mutex_lock(mutex);
    event_destination_t existing;
    db_event_destination_result_t outcome =
        get_locked(db, destination->uuid, &existing);
    if (outcome != DB_EVENT_DESTINATION_OK) {
        pthread_mutex_unlock(mutex);
        return outcome;
    }
    if (existing.revision != expected_revision) {
        pthread_mutex_unlock(mutex);
        return DB_EVENT_DESTINATION_STALE;
    }
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(db, sql, -1, &statement, NULL);
    if (result == SQLITE_OK) {
        bind_update_fields(statement, destination, normalized_name);
        int index = 21;
        if (replace_password) {
            if (is_webhook) {
                sqlite3_bind_text(statement, index++, "", -1,
                                  SQLITE_TRANSIENT);
                if (have_secret) {
                    sqlite3_bind_text(statement, index++, encrypted_secret,
                                      -1, SQLITE_TRANSIENT);
                } else {
                    sqlite3_bind_null(statement, index++);
                }
            } else {
                sqlite3_bind_text(statement, index++, mqtt_password, -1,
                                  SQLITE_TRANSIENT);
                sqlite3_bind_null(statement, index++);
            }
        }
        sqlite3_bind_text(statement, index++, destination->uuid, -1,
                          SQLITE_TRANSIENT);
        sqlite3_bind_int64(statement, index, expected_revision);
        result = sqlite3_step(statement);
    }
    int changed = result == SQLITE_DONE ? sqlite3_changes(db) : 0;
    if (statement) sqlite3_finalize(statement);
    if (result != SQLITE_DONE || changed != 1) {
        pthread_mutex_unlock(mutex);
        return (result & 0xff) == SQLITE_CONSTRAINT
            ? DB_EVENT_DESTINATION_CONFLICT : DB_EVENT_DESTINATION_ERROR;
    }
    atomic_fetch_add_explicit(&DESTINATION_GENERATION, 1,
                              memory_order_relaxed);
    outcome = get_locked(db, destination->uuid, destination);
    pthread_mutex_unlock(mutex);
    return outcome;
}

static bool destination_in_use_locked(sqlite3 *db, const char *key) {
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(
        db, "SELECT 1 FROM event_routes WHERE destination_key=? "
            "UNION ALL SELECT 1 FROM event_outbox WHERE destination=? "
            "AND state IN ('pending','delivering') LIMIT 1;",
        -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, key, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(statement, 2, key, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    bool in_use = result == SQLITE_ROW;
    if (statement) sqlite3_finalize(statement);
    return in_use;
}

db_event_destination_result_t db_event_destination_delete(
    const char *uuid, int64_t expected_revision) {
    if (!lightnvr_uuid_is_valid(uuid) || expected_revision < 1) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    pthread_mutex_lock(mutex);
    event_destination_t existing;
    db_event_destination_result_t outcome = get_locked(db, uuid, &existing);
    if (outcome != DB_EVENT_DESTINATION_OK) {
        pthread_mutex_unlock(mutex);
        return outcome;
    }
    if (existing.revision != expected_revision) {
        pthread_mutex_unlock(mutex);
        return DB_EVENT_DESTINATION_STALE;
    }
    char key[EVENT_DESTINATION_KEY_MAX];
    if (db_event_destination_make_key_typed(existing.destination_type,
                                            uuid, key) != 0) {
        pthread_mutex_unlock(mutex);
        return DB_EVENT_DESTINATION_INVALID;
    }
    if (destination_in_use_locked(db, key)) {
        pthread_mutex_unlock(mutex);
        return DB_EVENT_DESTINATION_IN_USE;
    }
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(
        db, "DELETE FROM event_destinations WHERE uuid=? AND revision=?;",
        -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(statement, 2, expected_revision);
        result = sqlite3_step(statement);
    }
    int changed = result == SQLITE_DONE ? sqlite3_changes(db) : 0;
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    if (result != SQLITE_DONE || changed != 1) {
        return DB_EVENT_DESTINATION_ERROR;
    }
    atomic_fetch_add_explicit(&DESTINATION_GENERATION, 1,
                              memory_order_relaxed);
    return DB_EVENT_DESTINATION_OK;
}

db_event_destination_result_t db_event_destination_get_password(
    const char *uuid, int64_t expected_revision, char *password,
    size_t password_size) {
    if (password && password_size > 0) {
        secure_zero_memory(password, password_size);
    }
    if (!lightnvr_uuid_is_valid(uuid) || expected_revision < 1 ||
        !password || password_size == 0) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(
        db, "SELECT revision,password FROM event_destinations WHERE uuid=?;",
        -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    db_event_destination_result_t outcome = DB_EVENT_DESTINATION_ERROR;
    if (result == SQLITE_ROW) {
        if (sqlite3_column_int64(statement, 0) != expected_revision) {
            outcome = DB_EVENT_DESTINATION_STALE;
        } else {
            const char *value =
                (const char *)sqlite3_column_text(statement, 1);
            /* Stored values may be ciphertext (post-backfill) or legacy
             * plaintext (pre-backfill). Decrypt transparently; on failure
             * fail closed so the caller never connects with a wrong key. */
            if (!value) {
                password[0] = '\0';
                outcome = DB_EVENT_DESTINATION_OK;
            } else if (secrets_decrypt_if_encrypted(password, password_size,
                                                    value,
                                                    DEST_MQTT_PASSWORD_AAD) == 0) {
                outcome = DB_EVENT_DESTINATION_OK;
            } else {
                log_error("event destination %s: cannot decrypt stored MQTT password; refusing to use it",
                          uuid);
                outcome = DB_EVENT_DESTINATION_ERROR;
            }
        }
    } else if (result == SQLITE_DONE) {
        outcome = DB_EVENT_DESTINATION_NOT_FOUND;
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    return outcome;
}

db_event_destination_result_t db_event_destination_get_secret(
    const char *uuid, int64_t expected_revision, char *secret,
    size_t secret_size) {
    if (secret && secret_size > 0) {
        secure_zero_memory(secret, secret_size);
    }
    if (!lightnvr_uuid_is_valid(uuid) || expected_revision < 1 ||
        !secret || secret_size == 0) {
        return DB_EVENT_DESTINATION_INVALID;
    }
    sqlite3 *db = get_db_handle();
    pthread_mutex_t *mutex = get_db_mutex();
    if (!db || !mutex) return DB_EVENT_DESTINATION_ERROR;
    pthread_mutex_lock(mutex);
    sqlite3_stmt *statement = NULL;
    int result = sqlite3_prepare_v2(
        db,
        "SELECT revision,webhook_secret FROM event_destinations WHERE uuid=?;",
        -1, &statement, NULL);
    if (result == SQLITE_OK) {
        sqlite3_bind_text(statement, 1, uuid, -1, SQLITE_TRANSIENT);
        result = sqlite3_step(statement);
    }
    db_event_destination_result_t outcome = DB_EVENT_DESTINATION_ERROR;
    if (result == SQLITE_ROW) {
        if (sqlite3_column_int64(statement, 0) != expected_revision) {
            outcome = DB_EVENT_DESTINATION_STALE;
        } else {
            const char *value =
                (const char *)sqlite3_column_text(statement, 1);
            if (!value || value[0] == '\0') {
                /* No secret stored for this destination. */
                secret[0] = '\0';
                outcome = DB_EVENT_DESTINATION_OK;
            } else if (!secrets_is_encrypted(value)) {
                /* Never return a non-sentinel value verbatim. */
                outcome = DB_EVENT_DESTINATION_ERROR;
            } else if (secrets_decrypt_string(
                           secret, secret_size, value,
                           EVENT_DESTINATION_WEBHOOK_SECRET_AAD) == 0) {
                outcome = DB_EVENT_DESTINATION_OK;
            } else {
                outcome = DB_EVENT_DESTINATION_ERROR;
            }
        }
    } else if (result == SQLITE_DONE) {
        outcome = DB_EVENT_DESTINATION_NOT_FOUND;
    }
    if (statement) sqlite3_finalize(statement);
    pthread_mutex_unlock(mutex);
    return outcome;
}

uint64_t db_event_destination_generation(void) {
    return atomic_load_explicit(&DESTINATION_GENERATION,
                                memory_order_relaxed);
}
