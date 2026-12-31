/**
 * @file test_db_event_destinations.c
 * @brief Managed MQTT destination persistence and validation tests.
 */

#define _POSIX_C_SOURCE 200809L

#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "database/db_core.h"
#include "database/db_embedded_migrations.h"
#include "database/db_event_destinations.h"
#include "unity.h"
#include "utils/memory.h"
#include "utils/strings.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_event_destinations.db"

static event_destination_t valid_webhook_destination(const char *name) {
    event_destination_t destination;
    memset(&destination, 0, sizeof(destination));
    safe_strcpy(destination.name, name, sizeof(destination.name), 0);
    safe_strcpy(destination.description, "Webhook destination",
                sizeof(destination.description), 0);
    destination.enabled = true;
    safe_strcpy(destination.destination_type, "webhook",
                sizeof(destination.destination_type), 0);
    safe_strcpy(destination.webhook_url, "https://hooks.example.test/ingest",
                sizeof(destination.webhook_url), 0);
    destination.webhook_timeout_ms = 10000;
    destination.webhook_allow_private = false;
    destination.webhook_allow_insecure_http = false;
    return destination;
}

static const char *migrations_dir_path(void) {
    static char path[900];
    char source[600];
    snprintf(source, sizeof(source), "%.500s", __FILE__);
    char *slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests/unit */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* tests */
    slash = strrchr(source, '/');
    if (!slash) return NULL;
    *slash = '\0'; /* repo root */
    snprintf(path, sizeof(path), "%s/db/migrations", source);
    return path;
}

static char *read_migration_section(const char *filename,
                                    const char *section) {
    char path[700];
    snprintf(path, sizeof(path), "%s/%s", migrations_dir_path(), filename);
    FILE *file = fopen(path, "r");
    if (!file) return NULL;
    size_t capacity = 8192;
    char *buffer = malloc(capacity);
    if (!buffer) {
        fclose(file);
        return NULL;
    }
    size_t n = fread(buffer, 1, capacity - 1, file);
    buffer[n] = '\0';
    fclose(file);
    const char *up = strstr(buffer, "-- migrate:up");
    const char *down = strstr(buffer, "-- migrate:down");
    const char *start = NULL;
    const char *end = NULL;
    if (strcmp(section, "up") == 0) {
        start = up ? up + strlen("-- migrate:up") : NULL;
        end = down;
    } else {
        start = down ? down + strlen("-- migrate:down") : NULL;
        end = NULL;
    }
    if (!start) {
        free(buffer);
        return NULL;
    }
    size_t section_len = end ? (size_t)(end - start) : strlen(start);
    char *out = malloc(section_len + 1);
    if (!out) {
        free(buffer);
        return NULL;
    }
    memcpy(out, start, section_len);
    out[section_len] = '\0';
    free(buffer);
    return out;
}

static event_destination_t valid_destination(const char *name) {
    event_destination_t destination;
    memset(&destination, 0, sizeof(destination));
    safe_strcpy(destination.name, name, sizeof(destination.name), 0);
    safe_strcpy(destination.description, "Operations event bridge",
                sizeof(destination.description), 0);
    destination.enabled = true;
    safe_strcpy(destination.destination_type, "mqtt",
                sizeof(destination.destination_type), 0);
    safe_strcpy(destination.broker_host, "mqtt.example.test",
                sizeof(destination.broker_host), 0);
    destination.broker_port = 8883;
    safe_strcpy(destination.client_id, "lightnvr-sjc",
                sizeof(destination.client_id), 0);
    safe_strcpy(destination.topic_template,
                EVENT_DESTINATION_DEFAULT_TOPIC_TEMPLATE,
                sizeof(destination.topic_template), 0);
    safe_strcpy(destination.username, "event-publisher",
                sizeof(destination.username), 0);
    safe_strcpy(destination.tls_mode, "system",
                sizeof(destination.tls_mode), 0);
    destination.keepalive_seconds = 60;
    destination.qos = 1;
    return destination;
}

void setUp(void) {
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM event_outbox;", NULL,
                     NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM event_routes;", NULL,
                     NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM event_destinations;", NULL,
                     NULL, NULL));
}

void tearDown(void) {}

void test_destination_crud_redacts_password_and_uses_revision(void) {
    event_destination_t destination = valid_destination("  SJC bridge  ");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_create(&destination, "top-secret-value"));
    TEST_ASSERT_EQUAL_UINT(36, strlen(destination.uuid));
    TEST_ASSERT_EQUAL_STRING("SJC bridge", destination.name);
    TEST_ASSERT_TRUE(destination.password_configured);
    TEST_ASSERT_EQUAL_INT64(1, destination.revision);
    TEST_ASSERT_EQUAL_INT(1, db_event_destination_count());

    char key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(
        0, db_event_destination_make_key(destination.uuid, key));
    TEST_ASSERT_TRUE(db_event_destination_key_exists(key));

    event_destination_t loaded;
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
                          db_event_destination_get_by_key(key, &loaded));
    TEST_ASSERT_EQUAL_STRING(destination.uuid, loaded.uuid);
    TEST_ASSERT_TRUE(loaded.password_configured);
    TEST_ASSERT_EQUAL_STRING("", loaded.status_topic_template);

    char password[EVENT_DESTINATION_PASSWORD_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(loaded.uuid, loaded.revision,
                                          password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("top-secret-value", password);
    secure_zero_memory(password, sizeof(password));

    safe_strcpy(loaded.status_topic_template,
                "fleet/status/{installation_uuid}/{destination_uuid}",
                sizeof(loaded.status_topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&loaded, 1, NULL, false));
    TEST_ASSERT_EQUAL_INT64(2, loaded.revision);
    TEST_ASSERT_EQUAL_STRING(
        "fleet/status/{installation_uuid}/{destination_uuid}",
        loaded.status_topic_template);
    TEST_ASSERT_TRUE(loaded.password_configured);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_STALE,
        db_event_destination_get_password(loaded.uuid, 1, password,
                                          sizeof(password)));
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(loaded.uuid, 2, password,
                                          sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("top-secret-value", password);
    secure_zero_memory(password, sizeof(password));

    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&loaded, 2, NULL, true));
    TEST_ASSERT_EQUAL_INT64(3, loaded.revision);
    TEST_ASSERT_FALSE(loaded.password_configured);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(loaded.uuid, 3, password,
                                          sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("", password);

    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_STALE,
        db_event_destination_delete(loaded.uuid, 1));
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_delete(loaded.uuid, 3));
    TEST_ASSERT_FALSE(db_event_destination_key_exists(key));
}

void test_destination_name_is_unique_case_insensitively(void) {
    event_destination_t first = valid_destination("Operations");
    event_destination_t second = valid_destination("operations");
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
                          db_event_destination_create(&first, "secret"));
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_CONFLICT,
                          db_event_destination_create(&second, "secret"));

    second = valid_destination("Different name");
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_CONFLICT,
                          db_event_destination_create(&second, "secret"));
}

void test_destination_validates_topics_credentials_and_tls(void) {
    char error[EVENT_DESTINATION_VALIDATION_ERROR_MAX];
    event_destination_t destination = valid_destination("Validation");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    safe_strcpy(destination.status_topic_template,
                "fleet/status/{installation_uuid}/{destination_uuid}",
                sizeof(destination.status_topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.status_topic_template,
                "fleet/status/{destination_uuid}",
                sizeof(destination.status_topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "status topic"));
    safe_strcpy(destination.status_topic_template,
                "fleet/+/{installation_uuid}",
                sizeof(destination.status_topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.status_topic_template,
                "fleet/{unknown}/{installation_uuid}",
                sizeof(destination.status_topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    destination = valid_destination("Validation");
    memset(destination.status_topic_template, 'a', 480U);
    safe_strcpy(destination.status_topic_template + 480U,
                "/{installation_uuid}",
                sizeof(destination.status_topic_template) - 480U, 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    destination = valid_destination("Validation");
    safe_strcpy(destination.topic_template, "events/{type}/missing-subject",
                sizeof(destination.topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "topic template"));

    destination = valid_destination("Validation");
    safe_strcpy(destination.topic_template, "events/+/{type}/{subject_id}",
                sizeof(destination.topic_template), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    destination = valid_destination("Validation");
    memset(destination.topic_template, 'a', 450);
    safe_strcpy(destination.topic_template + 450,
                "/{type}/{subject_id}",
                sizeof(destination.topic_template) - 450, 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    destination = valid_destination("Validation");
    destination.username[0] = '\0';
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "username"));

    destination = valid_destination("Validation");
    safe_strcpy(destination.tls_mode, "custom_ca",
                sizeof(destination.tls_mode), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.ca_file, "/etc/lightnvr/certs/bridge-ca.pem",
                sizeof(destination.ca_file), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    destination = valid_destination("Validation");
    safe_strcpy(destination.tls_mode, "mutual",
                sizeof(destination.tls_mode), 0);
    safe_strcpy(destination.cert_file, "/etc/lightnvr/certs/client.pem",
                sizeof(destination.cert_file), 0);
    safe_strcpy(destination.key_file, "/etc/lightnvr/certs/client.key",
                sizeof(destination.key_file), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.ca_file, "/etc/lightnvr/certs/bridge-ca.pem",
                sizeof(destination.ca_file), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    safe_strcpy(destination.broker_host, "mqtts://mqtt.example.test",
                sizeof(destination.broker_host), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
}

static const migration_t *migration_0082(void) {
    for (size_t index = 0U; index < EMBEDDED_MIGRATIONS_COUNT; ++index) {
        if (strcmp(embedded_migrations_data[index].version, "0082") == 0)
            return &embedded_migrations_data[index];
    }
    return NULL;
}

static bool table_has_column(sqlite3 *db, const char *column) {
    sqlite3_stmt *statement = NULL;
    bool found = false;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(event_destinations);", -1,
                           &statement, NULL) == SQLITE_OK) {
        while (sqlite3_step(statement) == SQLITE_ROW) {
            const char *name =
                (const char *)sqlite3_column_text(statement, 1);
            if (name && strcmp(name, column) == 0) {
                found = true;
                break;
            }
        }
    }
    sqlite3_finalize(statement);
    return found;
}

void test_status_topic_migration_upgrades_old_profiles_and_downgrades(void) {
    const migration_t *migration = migration_0082();
    TEST_ASSERT_NOT_NULL(migration);
    sqlite3 *database = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_open(":memory:", &database));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(database,
                     "CREATE TABLE event_destinations(uuid TEXT PRIMARY KEY,"
                     "name TEXT NOT NULL);"
                     "INSERT INTO event_destinations VALUES('old','Old');",
                     NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, migration->sql_up, NULL,
                                       NULL, NULL));
    TEST_ASSERT_TRUE(table_has_column(database, "status_topic_template"));
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            database,
            "SELECT status_topic_template FROM event_destinations "
            "WHERE uuid='old';", -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_STRING(
        "", (const char *)sqlite3_column_text(statement, 0));
    sqlite3_finalize(statement);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, migration->sql_down, NULL,
                                       NULL, NULL));
    TEST_ASSERT_FALSE(table_has_column(database, "status_topic_template"));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_close(database));
}

void test_destination_delete_is_blocked_by_routes_and_active_delivery(void) {
    event_destination_t destination = valid_destination("In use");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_create(&destination, "secret"));
    char key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(
        0, db_event_destination_make_key(destination.uuid, key));

    sqlite3_stmt *statement = NULL;
    const char *sql =
        "INSERT INTO event_routes("
        "uuid,name,description,enabled,destination_key,scope_type,"
        "selector_json,predicate_json,schedule_json,debounce_seconds,"
        "cooldown_seconds,grouping_window_seconds,max_events_per_minute) "
        "VALUES('11111111-1111-4111-8111-111111111111','Uses profile','',1,"
        "?,'all',NULL,'{\"version\":1}',"
        "'{\"version\":1,\"timezone\":\"UTC\",\"windows\":[]}',"
        "0,0,0,0);";
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK, sqlite3_prepare_v2(get_db_handle(), sql, -1, &statement,
                                     NULL));
    sqlite3_bind_text(statement, 1, key, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(statement));
    sqlite3_finalize(statement);

    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_IN_USE,
        db_event_destination_delete(destination.uuid, destination.revision));

    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM event_routes;", NULL,
                     NULL, NULL));
    sqlite3_stmt *outbox = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            get_db_handle(),
            "INSERT INTO event_outbox(event_id,event_source,event_type,subject,"
            "destination,topic,envelope_json,envelope_bytes,severity,"
            "next_attempt_at,expires_at) VALUES("
            "'22222222-2222-4222-8222-222222222222','urn:lightnvr:test',"
            "'io.lightnvr.detection.object.v1','camera/test',?,"
            "'events/test','{}',2,0,1,4102444800);",
            -1, &outbox, NULL));
    sqlite3_bind_text(outbox, 1, key, -1, SQLITE_TRANSIENT);
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(outbox));
    sqlite3_finalize(outbox);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_IN_USE,
        db_event_destination_delete(destination.uuid, destination.revision));

    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(),
                     "UPDATE event_outbox SET state='delivered';", NULL,
                     NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_delete(destination.uuid, destination.revision));
}

void test_webhook_destination_crud_and_secret(void) {
    event_destination_t destination = valid_webhook_destination("Hook");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_create(&destination, "whsec_test_secret_123"));
    TEST_ASSERT_EQUAL_INT(1, destination.revision);
    TEST_ASSERT_TRUE(destination.webhook_secret_configured);
    TEST_ASSERT_FALSE(destination.password_configured);
    TEST_ASSERT_EQUAL_STRING("webhook", destination.destination_type);
    TEST_ASSERT_EQUAL_STRING("https://hooks.example.test/ingest",
                             destination.webhook_url);
    TEST_ASSERT_EQUAL_INT(10000, destination.webhook_timeout_ms);
    TEST_ASSERT_FALSE(destination.webhook_allow_private);
    TEST_ASSERT_FALSE(destination.webhook_allow_insecure_http);
    TEST_ASSERT_EQUAL_INT(1, db_event_destination_count());

    char key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(
        0, db_event_destination_make_key_typed("webhook", destination.uuid,
                                               key));
    TEST_ASSERT_EQUAL_STRING_LEN("webhook:", key, 8);
    TEST_ASSERT_EQUAL_STRING(key + 8, destination.uuid);
    /* Legacy untyped helper stays MQTT-prefixed. */
    char legacy_key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(0,
                          db_event_destination_make_key(destination.uuid,
                                                        legacy_key));
    TEST_ASSERT_EQUAL_STRING_LEN("mqtt:", legacy_key, 5);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(legacy_key, key));
    TEST_ASSERT_TRUE(db_event_destination_key_exists(key));

    event_destination_t loaded;
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
                          db_event_destination_get_by_key(key, &loaded));
    TEST_ASSERT_EQUAL_STRING(destination.uuid, loaded.uuid);
    TEST_ASSERT_EQUAL_STRING("https://hooks.example.test/ingest",
                             loaded.webhook_url);
    TEST_ASSERT_TRUE(loaded.webhook_secret_configured);
    TEST_ASSERT_EQUAL_INT(10000, loaded.webhook_timeout_ms);

    /* The secret must be stored as an enc:v1: sentinel, never plaintext. */
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(),
                           "SELECT webhook_secret FROM event_destinations "
                           "WHERE uuid=?;", -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_bind_text(statement, 1, destination.uuid, -1,
                          SQLITE_TRANSIENT));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    const char *stored =
        (const char *)sqlite3_column_text(statement, 0);
    TEST_ASSERT_NOT_NULL(stored);
    TEST_ASSERT_EQUAL_STRING_LEN("enc:v1:", stored, 7);
    TEST_ASSERT_NULL(strstr(stored, "whsec_test_secret_123"));
    sqlite3_finalize(statement);

    char secret[EVENT_DESTINATION_WEBHOOK_SECRET_MAX + 1] = {0};
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_STALE,
        db_event_destination_get_secret(destination.uuid, 999, secret,
                                        sizeof(secret)));
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_secret(destination.uuid, 1, secret,
                                        sizeof(secret)));
    TEST_ASSERT_EQUAL_STRING("whsec_test_secret_123", secret);
    secure_zero_memory(secret, sizeof(secret));

    /* Replace the secret; old revision must be rejected. */
    loaded.webhook_url[0] = '\0';
    safe_strcpy(loaded.webhook_url, "https://hooks2.example.test/ingest",
                sizeof(loaded.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&loaded, 1, "whsec_rotated_456", true));
    TEST_ASSERT_EQUAL_INT64(2, loaded.revision);
    TEST_ASSERT_TRUE(loaded.webhook_secret_configured);
    char rotated[EVENT_DESTINATION_WEBHOOK_SECRET_MAX + 1] = {0};
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_secret(destination.uuid, 2, rotated,
                                        sizeof(rotated)));
    TEST_ASSERT_EQUAL_STRING("whsec_rotated_456", rotated);
    secure_zero_memory(rotated, sizeof(rotated));

    /* Clear the secret by replacing it with an empty value. */
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&loaded, 2, "", true));
    TEST_ASSERT_EQUAL_INT64(3, loaded.revision);
    TEST_ASSERT_FALSE(loaded.webhook_secret_configured);
    char cleared[EVENT_DESTINATION_WEBHOOK_SECRET_MAX + 1] = {0};
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_get_secret(destination.uuid, 3, cleared,
                                        sizeof(cleared)));
    TEST_ASSERT_EQUAL_STRING("", cleared);

    /* MQTT-style replace_password=false keeps the stored secret. */
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&loaded, 3, NULL, false));
    TEST_ASSERT_EQUAL_INT64(4, loaded.revision);

    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_delete(destination.uuid, 4));
    TEST_ASSERT_FALSE(db_event_destination_key_exists(key));
}

void test_webhook_destination_validation(void) {
    char error[EVENT_DESTINATION_VALIDATION_ERROR_MAX];
    event_destination_t destination = valid_webhook_destination("Valid");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* URL is required. */
    destination = valid_webhook_destination("NoUrl");
    destination.webhook_url[0] = '\0';
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* http without the insecure opt-in is rejected. */
    destination = valid_webhook_destination("HttpNoOptIn");
    safe_strcpy(destination.webhook_url, "http://hooks.example.test/ingest",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "https"));

    /* http with the insecure opt-in is accepted. */
    destination.webhook_allow_insecure_http = true;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* userinfo in the URL is rejected. */
    destination = valid_webhook_destination("Userinfo");
    safe_strcpy(destination.webhook_url,
                "https://user:pass@hooks.example.test/ingest",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "userinfo"));

    /* fragments are rejected. */
    destination = valid_webhook_destination("Fragment");
    safe_strcpy(destination.webhook_url,
                "https://hooks.example.test/ingest#frag",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "fragment"));

    /* missing host is rejected. */
    destination = valid_webhook_destination("NoHost");
    safe_strcpy(destination.webhook_url, "https://",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* scheme-relative / garbage URLs are rejected. */
    destination = valid_webhook_destination("NoScheme");
    safe_strcpy(destination.webhook_url, "hooks.example.test/ingest",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* bad ports are rejected; good ports are accepted. */
    destination = valid_webhook_destination("BadPort");
    safe_strcpy(destination.webhook_url, "https://hooks.example.test:99999/",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.webhook_url, "https://hooks.example.test:abc/",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    safe_strcpy(destination.webhook_url, "https://hooks.example.test:8443/",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* query strings are allowed. */
    destination = valid_webhook_destination("Query");
    safe_strcpy(destination.webhook_url,
                "https://hooks.example.test/ingest?token=abc&a=b",
                sizeof(destination.webhook_url), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* timeout must be within 1000..60000 ms. */
    destination = valid_webhook_destination("TimeoutLow");
    destination.webhook_timeout_ms = 999;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    TEST_ASSERT_NOT_NULL(strstr(error, "timeout"));
    destination.webhook_timeout_ms = 1000;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    destination.webhook_timeout_ms = 60000;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
    destination.webhook_timeout_ms = 60001;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));

    /* Unknown destination types are rejected. */
    destination = valid_webhook_destination("BadType");
    safe_strcpy(destination.destination_type, "syslog",
                sizeof(destination.destination_type), 0);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_INVALID,
        db_event_destination_validate(&destination, "secret", true, error,
                                      sizeof(error)));
}

void test_webhook_key_helpers(void) {
    const char *uuid = "11111111-1111-4111-8111-111111111111";
    char key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(0, db_event_destination_make_key_typed("mqtt", uuid,
                                                                 key));
    TEST_ASSERT_EQUAL_STRING("mqtt:11111111-1111-4111-8111-111111111111",
                             key);
    TEST_ASSERT_EQUAL_INT(0, db_event_destination_make_key_typed("webhook",
                                                                 uuid,
                                                                 key));
    TEST_ASSERT_EQUAL_STRING("webhook:11111111-1111-4111-8111-111111111111",
                             key);
    TEST_ASSERT_EQUAL_INT(-1, db_event_destination_make_key_typed("carrier",
                                                                  uuid,
                                                                  key));
    TEST_ASSERT_EQUAL_INT(-1, db_event_destination_make_key_typed("webhook",
                                                                  "not-a-uuid",
                                                                  key));
    TEST_ASSERT_FALSE(db_event_destination_key_exists(
        "webhook:not-a-uuid"));
    TEST_ASSERT_FALSE(db_event_destination_key_exists("syslog:abc"));
}

void test_webhook_migration_upgrades_pre_0104_schema(void) {
    sqlite3 *database = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_open(":memory:", &database));
    char *up_0060 = read_migration_section("0060_add_event_destinations.sql",
                                           "up");
    char *up_0082 =
        read_migration_section("0082_add_event_destination_status_topic.sql",
                               "up");
    char *up_0104 = read_migration_section("0104_event_destinations_webhook.sql",
                                           "up");
    char *down_0104 =
        read_migration_section("0104_event_destinations_webhook.sql",
                               "down");
    TEST_ASSERT_NOT_NULL(up_0060);
    TEST_ASSERT_NOT_NULL(up_0082);
    TEST_ASSERT_NOT_NULL(up_0104);
    TEST_ASSERT_NOT_NULL(down_0104);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, up_0060, NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, up_0082, NULL, NULL, NULL));

    /* Seed a pre-0104 MQTT row. */
    const char *seed =
        "INSERT INTO event_destinations("
        "uuid,name,description,enabled,destination_type,broker_host,"
        "broker_port,client_id,topic_template,status_topic_template,"
        "username,password,tls_mode,ca_file,cert_file,key_file,"
        "keepalive_seconds,qos,revision) VALUES("
        "'aaaaaaaa-1111-4111-8111-aaaaaaaaaaaa','Legacy bridge','legacy',1,"
        "'mqtt','mqtt.example.test',8883,'legacy-client',"
        "'events/{type}/{subject_id}','','user','pass','system','','','',"
        "60,1,7);";
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, seed, NULL, NULL, NULL));

    /* Apply the 0104 up migration. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, up_0104, NULL, NULL, NULL));

    /* Pre-existing row must round-trip unchanged. */
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            database,
            "SELECT destination_type,broker_host,broker_port,client_id,"
            "topic_template,password,revision FROM event_destinations "
            "WHERE uuid='aaaaaaaa-1111-4111-8111-aaaaaaaaaaaa';",
            -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_STRING("mqtt",
                             (const char *)sqlite3_column_text(statement, 0));
    TEST_ASSERT_EQUAL_STRING("mqtt.example.test",
                             (const char *)sqlite3_column_text(statement, 1));
    TEST_ASSERT_EQUAL_INT(8883, sqlite3_column_int(statement, 2));
    TEST_ASSERT_EQUAL_STRING("legacy-client",
                             (const char *)sqlite3_column_text(statement, 3));
    TEST_ASSERT_EQUAL_STRING("events/{type}/{subject_id}",
                             (const char *)sqlite3_column_text(statement, 4));
    TEST_ASSERT_EQUAL_STRING("pass",
                             (const char *)sqlite3_column_text(statement, 5));
    TEST_ASSERT_EQUAL_INT(7, sqlite3_column_int(statement, 6));
    sqlite3_finalize(statement);

    /* The new webhook columns exist and carry the defaults. */
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            database,
            "SELECT webhook_timeout_ms,webhook_allow_private,"
            "webhook_allow_insecure_http,webhook_url,webhook_secret "
            "FROM event_destinations"
            " WHERE uuid='aaaaaaaa-1111-4111-8111-aaaaaaaaaaaa';",
            -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(10000, sqlite3_column_int(statement, 0));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(statement, 1));
    TEST_ASSERT_EQUAL_INT(0, sqlite3_column_int(statement, 2));
    TEST_ASSERT_TRUE(sqlite3_column_type(statement, 3) == SQLITE_NULL);
    TEST_ASSERT_TRUE(sqlite3_column_type(statement, 4) == SQLITE_NULL);
    sqlite3_finalize(statement);

    /* A webhook row can be inserted after the migration. */
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(database,
                     "INSERT INTO event_destinations("
                     "uuid,name,destination_type,webhook_url,webhook_secret,"
                     "webhook_timeout_ms,webhook_allow_private,"
                     "webhook_allow_insecure_http) VALUES("
                     "'bbbbbbbb-2222-4222-8222-bbbbbbbbbbbb','Hook','webhook',"
                     "'https://hooks.example.test/ingest','enc:v1:AAAA',"
                     "15000,1,1);",
                     NULL, NULL, NULL));

    /* The mqtt unique index is partial: two mqtt rows with the same
     * broker/port/client collide; webhook rows do not. */
    /* The mqtt unique index is partial: two mqtt rows with the same
     * broker/port/client collide; webhook rows do not. */
    int dup_rc = sqlite3_exec(
        database,
        "INSERT INTO event_destinations("
        "uuid,name,destination_type,broker_host,broker_port,client_id,"
        "topic_template) VALUES("
        "'cccccccc-3333-4333-8333-cccccccccccc','Dup','mqtt',"
        "'mqtt.example.test',8883,'legacy-client',"
        "'events/{type}/{subject_id}');",
        NULL, NULL, NULL);
    TEST_ASSERT_EQUAL_INT(SQLITE_CONSTRAINT, dup_rc);
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(
            database,
            "INSERT INTO event_destinations("
            "uuid,name,destination_type,webhook_url) VALUES("
            "'dddddddd-4444-4444-8444-dddddddddddd','Hook2',"
            "'webhook','https://other.example.test/hook');",
            NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(
            database,
            "INSERT INTO event_destinations("
            "uuid,name,destination_type,webhook_url) VALUES("
            "'eeeeeeee-5555-4555-8555-eeeeeeeeeeee','Hook3',"
            "'webhook','https://third.example.test/hook');",
            NULL, NULL, NULL));

    /* down migration: webhook rows are dropped, mqtt rows survive and the
     * webhook columns disappear. */
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
                          sqlite3_exec(database, down_0104, NULL, NULL,
                                       NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(database,
                           "SELECT count(*) FROM event_destinations;", -1,
                           &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_column_int(statement, 0));
    sqlite3_finalize(statement);
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            database,
            "SELECT broker_port FROM event_destinations WHERE uuid="
            "'aaaaaaaa-1111-4111-8111-aaaaaaaaaaaa';",
            -1, &statement, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(8883, sqlite3_column_int(statement, 0));
    sqlite3_finalize(statement);

    free(up_0060);
    free(up_0082);
    free(up_0104);
    free(down_0104);
    TEST_ASSERT_EQUAL_INT(SQLITE_OK, sqlite3_close(database));
}

void test_mqtt_rows_round_trip_after_0104(void) {
    /* Guards the "existing rows round-trip unchanged" requirement through
     * the full application stack on the shared test database (which is
     * migrated with 0104 applied). */
    event_destination_t destination = valid_destination("Legacy MQTT");
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_create(&destination, "legacy-pass"));
    TEST_ASSERT_FALSE(destination.webhook_secret_configured);
    TEST_ASSERT_EQUAL_STRING("mqtt", destination.destination_type);
    char select_sql[256];
    snprintf(select_sql, sizeof(select_sql),
             "SELECT (webhook_secret IS NULL), webhook_timeout_ms FROM "
             "event_destinations WHERE uuid='%s';",
             destination.uuid);
    sqlite3_stmt *statement = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(get_db_handle(), select_sql, -1, &statement,
                           NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(statement));
    TEST_ASSERT_EQUAL_INT(1, sqlite3_column_int(statement, 0));
    TEST_ASSERT_EQUAL_INT(10000, sqlite3_column_int(statement, 1));
    sqlite3_finalize(statement);
    char key[EVENT_DESTINATION_KEY_MAX];
    TEST_ASSERT_EQUAL_INT(0, db_event_destination_make_key(destination.uuid,
                                                           key));
    TEST_ASSERT_EQUAL_STRING_LEN("mqtt:", key, 5);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_delete(destination.uuid, 1));
}


void test_mqtt_password_encrypted_at_rest_and_decrypted_on_read(void) {
    event_destination_t destination = valid_destination("MQTT crypto round-trip");
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
                          db_event_destination_create(&destination,
                                                      "mqtt-secret-123"));

    /* Ciphertext at rest */
    sqlite3 *db = get_db_handle();
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db,
            "SELECT password FROM event_destinations WHERE uuid = ?",
            -1, &stmt, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_bind_text(stmt, 1, destination.uuid, -1, SQLITE_STATIC));
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    const char *stored = (const char *)sqlite3_column_text(stmt, 0);
    TEST_ASSERT_TRUE(stored != NULL);
    TEST_ASSERT_TRUE(strncmp(stored, "enc:v1:", 7) == 0);
    TEST_ASSERT_TRUE(strstr(stored, "mqtt-secret-123") == NULL);
    sqlite3_finalize(stmt);

    /* Read path returns plaintext */
    char password[EVENT_DESTINATION_PASSWORD_MAX] = {0};
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(destination.uuid,
                                          destination.revision,
                                          password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("mqtt-secret-123", password);
    secure_zero_memory(password, sizeof(password));

    /* Update path encrypts the replacement */
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&destination, destination.revision,
                                    "mqtt-secret-456", true)); /* dest.revision -> 2 */
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(destination.uuid,
                                          destination.revision,
                                          password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("mqtt-secret-456", password);
    secure_zero_memory(password, sizeof(password));

    /* Missing key: read fails closed (no ciphertext or empty success) */
    const char *saved = getenv("LIGHTNVR_SECRETS_KEY_HEX");
    char key_copy[128] = {0};
    if (saved) safe_strcpy(key_copy, saved, sizeof(key_copy), 0);
    unsetenv("LIGHTNVR_SECRETS_KEY_HEX");
    memset(password, 0, sizeof(password));
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_ERROR,
        db_event_destination_get_password(destination.uuid,
                                          destination.revision,
                                          password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("", password);
    setenv("LIGHTNVR_SECRETS_KEY_HEX", key_copy, 1);

    /* Legacy plaintext rows still read (pre-backfill coexistence) */
    sqlite3_stmt *legacy = NULL;
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_prepare_v2(db,
            "UPDATE event_destinations SET password='legacy-plain' WHERE uuid = ?",
            -1, &legacy, NULL));
    TEST_ASSERT_EQUAL_INT(SQLITE_OK,
        sqlite3_bind_text(legacy, 1, destination.uuid, -1, SQLITE_STATIC));
    TEST_ASSERT_EQUAL_INT(SQLITE_DONE, sqlite3_step(legacy));
    sqlite3_finalize(legacy);
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
        db_event_destination_get_password(destination.uuid,
                                          destination.revision,
                                          password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("legacy-plain", password);
    secure_zero_memory(password, sizeof(password));

    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
        db_event_destination_delete(destination.uuid,
                                    destination.revision));
}

int main(void) {
    unlink(TEST_DB_PATH);
    setenv("LIGHTNVR_SECRETS_KEY_HEX",
           "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
           1);
    const char *migrations = migrations_dir_path();
    if (migrations) setenv("LIGHTNVR_MIGRATIONS_DIR", migrations, 1);
    if (init_database(TEST_DB_PATH) != 0) {
        fprintf(stderr, "FATAL: init_database failed\n");
        return 1;
    }
    UNITY_BEGIN();
    RUN_TEST(test_destination_crud_redacts_password_and_uses_revision);
    RUN_TEST(test_destination_name_is_unique_case_insensitively);
    RUN_TEST(test_destination_validates_topics_credentials_and_tls);
    RUN_TEST(test_status_topic_migration_upgrades_old_profiles_and_downgrades);
    RUN_TEST(test_destination_delete_is_blocked_by_routes_and_active_delivery);
    RUN_TEST(test_webhook_destination_crud_and_secret);
    RUN_TEST(test_webhook_destination_validation);
    RUN_TEST(test_webhook_key_helpers);
    RUN_TEST(test_webhook_migration_upgrades_pre_0104_schema);
    RUN_TEST(test_mqtt_rows_round_trip_after_0104);
    RUN_TEST(test_mqtt_password_encrypted_at_rest_and_decrypted_on_read);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
