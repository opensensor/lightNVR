/**
 * @file test_webhook_delivery_worker.c
 * @brief Webhook delivery through the durable outbox worker.
 *
 * Mirrors test_mqtt_delivery_worker.c: rows destined for `webhook:<uuid>`
 * destinations are claimed from the same outbox, posted with the exact
 * stored envelope bytes, and retried / dead-lettered with the shared
 * backoff and expiry logic.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cjson/cJSON.h>
#include <sqlite3.h>

#include "core/event_envelope.h"
#include "core/mqtt_delivery_worker.h"
#include "database/db_core.h"
#include "database/db_event_destinations.h"
#include "database/db_event_outbox.h"
#include "utils/memory.h"
#include "utils/strings.h"
#include "web/webhook_destination_client.h"
#include "unity.h"

#define TEST_DB_PATH "/tmp/lightnvr_unit_webhook_delivery_worker.db"
#define INSTALLATION_SOURCE \
    "urn:lightnvr:11111111-1111-4111-8111-111111111111"
#define CAMERA_SUBJECT "camera/22222222-2222-4222-8222-222222222222"

typedef struct {
    int calls;
    webhook_result_t result;
    bool leave_error;
    char url[WEBHOOK_DESTINATION_URL_MAX];
    char secret[WEBHOOK_DESTINATION_SECRET_MAX + 1];
    int timeout_ms;
    bool allow_private;
    bool allow_insecure_http;
    uint64_t timestamp;
    char event_id[EVENT_ID_MAX];
    /* Every event id observed, in claim order (bounded). */
    char seen_ids[8][EVENT_ID_MAX];
    int seen_count;
    /* When non-empty, only this event id gets `result`; all others succeed. */
    char fail_id[EVENT_ID_MAX];
    /* Optional error string override (e.g. "Connection refused"). */
    char error_text[128];
    unsigned char body[64 * 1024];
    size_t body_len;
} webhook_publisher_t;

static webhook_result_t fake_webhook_publish(
    const webhook_destination_t *destination, const char *body,
    size_t body_len, const char *event_id, uint64_t timestamp,
    char *error, size_t error_size, void *context) {
    webhook_publisher_t *publisher = context;
    publisher->calls++;
    if (event_id && publisher->seen_count < 8) {
        snprintf(publisher->seen_ids[publisher->seen_count], EVENT_ID_MAX,
                 "%s", event_id);
        publisher->seen_count++;
    }
    snprintf(publisher->url, sizeof(publisher->url), "%s",
             destination->url);
    snprintf(publisher->secret, sizeof(publisher->secret), "%s",
             destination->secret);
    publisher->timeout_ms = destination->timeout_ms;
    publisher->allow_private = destination->allow_private;
    publisher->allow_insecure_http = destination->allow_insecure_http;
    publisher->timestamp = timestamp;
    snprintf(publisher->event_id, sizeof(publisher->event_id), "%s",
             event_id ? event_id : "");
    if (body && body_len <= sizeof(publisher->body)) {
        memcpy(publisher->body, body, body_len);
        publisher->body_len = body_len;
    }
    /* fail_id selects a single event to fail; everything else succeeds. */
    webhook_result_t effective = publisher->result;
    if (publisher->fail_id[0] != '\0') {
        effective = (event_id && strcmp(event_id, publisher->fail_id) == 0)
                        ? publisher->result
                        : WEBHOOK_RESULT_OK;
    }
    if (error && error_size > 0) {
        if (effective == WEBHOOK_RESULT_PERMANENT) {
            snprintf(error, error_size, "%s",
                     publisher->error_text[0] ? publisher->error_text
                                              : "endpoint refused permanently");
        } else if (effective == WEBHOOK_RESULT_RETRYABLE) {
            snprintf(error, error_size, "%s",
                     publisher->error_text[0] ? publisher->error_text
                                              : "endpoint unavailable");
        } else {
            error[0] = '\0';
        }
    }
    return effective;
}

static event_envelope_t typed_event(time_t occurred_at, const char *type,
                                    event_severity_t severity,
                                    const char *subject, cJSON *data) {
    event_envelope_t event;
    char error[256] = {0};
    int rc = event_envelope_create_with_severity_and_id(
        &event, type, INSTALLATION_SOURCE, subject,
        occurred_at, data, severity, NULL, error, sizeof(error));
    if (rc != 0) {
        fprintf(stderr, "typed_event(%s) failed: %s\n", type, error);
    }
    TEST_ASSERT_EQUAL_INT(0, rc);
    cJSON_Delete(data);
    return event;
}

static event_envelope_t detection_event(time_t occurred_at) {
    cJSON *data = cJSON_CreateObject();
    cJSON_AddStringToObject(data, "stream_name", "North Door");
    cJSON_AddNumberToObject(data, "count", 1);
    cJSON *detections = cJSON_AddArrayToObject(data, "detections");
    cJSON *detection = cJSON_CreateObject();
    cJSON_AddStringToObject(detection, "label", "person");
    cJSON_AddNumberToObject(detection, "confidence", 0.94);
    cJSON_AddNumberToObject(detection, "x", 0.1);
    cJSON_AddNumberToObject(detection, "y", 0.2);
    cJSON_AddNumberToObject(detection, "width", 0.3);
    cJSON_AddNumberToObject(detection, "height", 0.4);
    cJSON_AddItemToArray(detections, detection);
    event_envelope_t event;
    char error[256] = {0};
    TEST_ASSERT_EQUAL_INT(
        0, event_envelope_create(&event,
                                 "io.lightnvr.detection.object.v1",
                                 INSTALLATION_SOURCE, CAMERA_SUBJECT,
                                 occurred_at, data, error, sizeof(error)));
    cJSON_Delete(data);
    return event;
}

static event_destination_t webhook_destination(const char *name) {
    event_destination_t destination;
    memset(&destination, 0, sizeof(destination));
    safe_strcpy(destination.name, name, sizeof(destination.name), 0);
    safe_strcpy(destination.description, "webhook test destination",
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

/* Creates an enabled webhook destination and returns its outbox key. */
static char *create_webhook_destination(const char *name) {
    event_destination_t destination = webhook_destination(name);
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_create(&destination, "whsec_unit_test_secret"));
    char *key = malloc(EVENT_DESTINATION_KEY_MAX);
    TEST_ASSERT_NOT_NULL(key);
    TEST_ASSERT_EQUAL_INT(
        0, db_event_destination_make_key_typed("webhook", destination.uuid,
                                               key));
    return key;
}

static int64_t enqueue_webhook_event(const event_envelope_t *event,
                                     const char *key) {
    int64_t row_id = 0;
    TEST_ASSERT_EQUAL_INT(
        EVENT_OUTBOX_ENQUEUED,
        mqtt_delivery_worker_enqueue_destination(event, key, NULL,
                                                 &row_id));
    TEST_ASSERT_GREATER_THAN_INT64(0, row_id);
    return row_id;
}

static void outbox_row(int64_t row_id, char state[16], int *attempt_count,
                       char *last_error, size_t error_size,
                       char topic[EVENT_OUTBOX_TOPIC_MAX]) {
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            get_db_handle(),
            "SELECT state, attempt_count, last_error, topic "
            "FROM event_outbox WHERE id=?;", -1, &stmt, NULL));
    sqlite3_bind_int64(stmt, 1, row_id);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    snprintf(state, 16, "%s",
             (const char *)sqlite3_column_text(stmt, 0));
    *attempt_count = sqlite3_column_int(stmt, 1);
    if (last_error) {
        snprintf(last_error, error_size, "%s",
                 (const char *)sqlite3_column_text(stmt, 2));
    }
    if (topic) {
        snprintf(topic, EVENT_OUTBOX_TOPIC_MAX, "%s",
                 (const char *)sqlite3_column_text(stmt, 3));
    }
    sqlite3_finalize(stmt);
}

static int64_t next_attempt_for(int64_t row_id) {
    sqlite3_stmt *stmt = NULL;
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_prepare_v2(
            get_db_handle(),
            "SELECT next_attempt_at FROM event_outbox WHERE id=?;", -1,
            &stmt, NULL));
    sqlite3_bind_int64(stmt, 1, row_id);
    TEST_ASSERT_EQUAL_INT(SQLITE_ROW, sqlite3_step(stmt));
    int64_t next_attempt_at = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return next_attempt_at;
}

void setUp(void) {
    mqtt_delivery_worker_shutdown();
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK, sqlite3_exec(get_db_handle(), "DELETE FROM event_routes;",
                                NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK,
        sqlite3_exec(get_db_handle(), "DELETE FROM event_destinations;",
                     NULL, NULL, NULL));
    TEST_ASSERT_EQUAL_INT(
        SQLITE_OK, sqlite3_exec(get_db_handle(), "DELETE FROM event_outbox;",
                                NULL, NULL, NULL));
}

void tearDown(void) {
    mqtt_delivery_worker_shutdown();
}

void test_webhook_delivery_delivers_exact_envelope_bytes(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *serialized = event_envelope_serialize(&event, NULL, 0);
    TEST_ASSERT_NOT_NULL(serialized);
    char *key = create_webhook_destination("HookDeliver");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_OK;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(1, publisher.calls);
    TEST_ASSERT_EQUAL_STRING("https://hooks.example.test/ingest",
                             publisher.url);
    TEST_ASSERT_EQUAL_STRING("whsec_unit_test_secret", publisher.secret);
    TEST_ASSERT_EQUAL_INT(10000, publisher.timeout_ms);
    TEST_ASSERT_FALSE(publisher.allow_private);
    TEST_ASSERT_FALSE(publisher.allow_insecure_http);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)now, publisher.timestamp);
    TEST_ASSERT_EQUAL_STRING(event.id, publisher.event_id);
    TEST_ASSERT_EQUAL_size_t(strlen(serialized), publisher.body_len);
    TEST_ASSERT_EQUAL_MEMORY(serialized, publisher.body, publisher.body_len);

    char state[16];
    int attempt_count = 0;
    char topic[EVENT_OUTBOX_TOPIC_MAX];
    outbox_row(row_id, state, &attempt_count, NULL, 0, topic);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("", topic);

    free(key);
    free(serialized);
    event_envelope_clear(&event);
}

void test_webhook_enqueue_stores_empty_topic(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("HookTopic");
    int64_t row_id = enqueue_webhook_event(&event, key);

    char topic[EVENT_OUTBOX_TOPIC_MAX];
    char state[16];
    int attempt_count = 0;
    outbox_row(row_id, state, &attempt_count, NULL, 0, topic);
    TEST_ASSERT_EQUAL_STRING("", topic);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_retryable_failure_backs_off_then_delivers(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("HookRetry");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_RETRYABLE;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(row_id, state, &attempt_count, last_error, sizeof(last_error),
               NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("endpoint unavailable", last_error);
    int64_t retry_at = next_attempt_for(row_id);
    TEST_ASSERT_GREATER_THAN_INT64(now, retry_at);
    TEST_ASSERT_EQUAL_INT(
        0, webhook_delivery_process_destination_once(key, retry_at - 1,
                                                     fake_webhook_publish,
                                                     &publisher));

    publisher.result = WEBHOOK_RESULT_OK;
    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, retry_at,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(2, publisher.calls);
    outbox_row(row_id, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(2, attempt_count);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_permanent_failure_dead_letters_immediately(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("HookDead");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_PERMANENT;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(row_id, state, &attempt_count, last_error, sizeof(last_error),
               NULL);
    TEST_ASSERT_EQUAL_STRING("dead", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("endpoint refused permanently", last_error);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_retry_crossing_expiry_dead_letters(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)(now - 3599));
    TEST_ASSERT_EQUAL_INT64(now + 1, event.expires_at);
    char *key = create_webhook_destination("HookExpiring");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_RETRYABLE;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    outbox_row(row_id, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("dead", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_expired_rows_are_swept_without_publishing(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)(now - 4000));
    TEST_ASSERT_LESS_THAN_INT64(now, event.expires_at);
    char *key = create_webhook_destination("HookSweep");
    enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_OK;

    TEST_ASSERT_EQUAL_INT(
        0, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(0, publisher.calls);
    event_outbox_stats_t outbox;
    TEST_ASSERT_EQUAL_INT(
        0, db_event_outbox_get_stats(key, now, &outbox));
    TEST_ASSERT_EQUAL_INT64(1, outbox.dead_rows);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_disabled_destination_is_not_published(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("HookDisabled");

    event_destination_t destination;
    char uuid[EVENT_DESTINATION_UUID_MAX];
    TEST_ASSERT_EQUAL_STRING_LEN("webhook:", key, 8);
    snprintf(uuid, sizeof(uuid), "%s", key + 8);
    TEST_ASSERT_EQUAL_INT(DB_EVENT_DESTINATION_OK,
                          db_event_destination_get(uuid, &destination));
    destination.enabled = false;
    TEST_ASSERT_EQUAL_INT(
        DB_EVENT_DESTINATION_OK,
        db_event_destination_update(&destination, destination.revision,
                                    NULL, false));

    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_OK;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(0, publisher.calls);
    char state[16];
    int attempt_count = 0;
    outbox_row(row_id, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);

    free(key);
    event_envelope_clear(&event);
}

void test_webhook_missing_destination_is_not_published(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    /* A well-formed but nonexistent destination key. */
    const char *key = "webhook:33333333-3333-4333-8333-333333333333";
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_OK;

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(0, publisher.calls);
    char state[16];
    int attempt_count = 0;
    outbox_row(row_id, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);

    event_envelope_clear(&event);
}

/* Outage parity: recipient answers 503 (retryable). The row stays pending,
 * the attempt count increments, next_attempt_at advances, and after the
 * receiver recovers the delivery succeeds with the SAME event id. */
void test_webhook_503_recovers_with_unchanged_event_id(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char original_id[EVENT_ID_MAX];
    snprintf(original_id, sizeof(original_id), "%s", event.id);
    char *key = create_webhook_destination("Hook503");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_RETRYABLE;
    snprintf(publisher.error_text, sizeof(publisher.error_text),
             "HTTP 503");

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(row_id, state, &attempt_count, last_error,
               sizeof(last_error), NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("HTTP 503", last_error);
    int64_t retry_at = next_attempt_for(row_id);
    TEST_ASSERT_GREATER_THAN_INT64(now, retry_at);

    /* Receiver recovers: next attempt delivers, identity unchanged. */
    publisher.result = WEBHOOK_RESULT_OK;
    publisher.error_text[0] = '\0';
    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, retry_at,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(2, publisher.calls);
    TEST_ASSERT_EQUAL_INT(2, publisher.seen_count);
    TEST_ASSERT_EQUAL_STRING(original_id, publisher.seen_ids[0]);
    TEST_ASSERT_EQUAL_STRING(original_id, publisher.seen_ids[1]);
    TEST_ASSERT_EQUAL_STRING(original_id, publisher.event_id);
    outbox_row(row_id, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(2, attempt_count);

    free(key);
    event_envelope_clear(&event);
}

/* Outage parity: recipient answers 404. PERMANENT means dead-letter immediately
 * with no retry scheduled and no further publish attempts. */
void test_webhook_404_dead_letters_immediately_without_retry(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("Hook404");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_PERMANENT;
    snprintf(publisher.error_text, sizeof(publisher.error_text), "HTTP 404");

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(row_id, state, &attempt_count, last_error,
               sizeof(last_error), NULL);
    TEST_ASSERT_EQUAL_STRING("dead", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("HTTP 404", last_error);

    /* No retry is scheduled or attempted for a dead row. */
    TEST_ASSERT_EQUAL_INT(
        0, webhook_delivery_process_destination_once(key, now + 3600,
                                                     fake_webhook_publish,
                                                     &publisher));
    TEST_ASSERT_EQUAL_INT(1, publisher.calls);

    free(key);
    event_envelope_clear(&event);
}

/* Outage parity: connection refused maps to RETRYABLE; a row whose retry
 * would land past the event expiry is dead-lettered instead. */
void test_webhook_connection_refused_retry_then_expires_dead(void) {
    int64_t now = (int64_t)time(NULL);
    event_envelope_t event = detection_event((time_t)now);
    char *key = create_webhook_destination("HookRefused");
    int64_t row_id = enqueue_webhook_event(&event, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_RETRYABLE;
    snprintf(publisher.error_text, sizeof(publisher.error_text),
             "Connection refused");

    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(row_id, state, &attempt_count, last_error,
               sizeof(last_error), NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("Connection refused", last_error);
    int64_t retry_at = next_attempt_for(row_id);
    TEST_ASSERT_GREATER_THAN_INT64(now, retry_at);

    /* An event expiring before the next attempt is dead-lettered on failure,
     * even while the endpoint is still down. */
    event_envelope_t expiring = detection_event((time_t)(now - 3599));
    TEST_ASSERT_EQUAL_INT64(now + 1, expiring.expires_at);
    int64_t expiring_row = enqueue_webhook_event(&expiring, key);
    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, now,
                                                     fake_webhook_publish,
                                                     &publisher));
    outbox_row(expiring_row, state, &attempt_count, last_error,
               sizeof(last_error), NULL);
    TEST_ASSERT_EQUAL_STRING("dead", state);
    TEST_ASSERT_EQUAL_STRING("Connection refused", last_error);

    free(key);
    event_envelope_clear(&event);
    event_envelope_clear(&expiring);
}

/* Mixed batch: one row fails while the others deliver. Delivery order follows
 * severity (critical > warning > info) regardless of enqueue order, and the
 * failure does not contaminate the sibling rows. */
void test_webhook_mixed_batch_severity_order_no_cross_contamination(void) {
    int64_t now = (int64_t)time(NULL);
    /* INFO: fixed-severity registry entry, camera subject. */
    cJSON *info_data = cJSON_CreateObject();
    cJSON_AddStringToObject(info_data, "stream_name", "North Door");
    cJSON_AddNumberToObject(info_data, "count", 1);
    cJSON *detections = cJSON_AddArrayToObject(info_data, "detections");
    cJSON *detection = cJSON_CreateObject();
    cJSON_AddStringToObject(detection, "label", "person");
    cJSON_AddNumberToObject(detection, "confidence", 0.9);
    cJSON_AddItemToArray(detections, detection);
    event_envelope_t info = typed_event(now, "io.lightnvr.detection.object.v1",
                                        EVENT_SEVERITY_INFO, CAMERA_SUBJECT,
                                        info_data);
    /* WARNING: fixed-severity camera event. */
    cJSON *warning_data = cJSON_CreateObject();
    cJSON_AddStringToObject(warning_data, "reason", "probe_unreachable");
    cJSON_AddNumberToObject(warning_data, "consecutive_failures", 3);
    event_envelope_t warning = typed_event(now, "io.lightnvr.camera.offline.v1",
                                           EVENT_SEVERITY_WARNING,
                                           CAMERA_SUBJECT, warning_data);
    /* CRITICAL: dynamic-severity storage event (namespace system/storage). */
    cJSON *critical_data = cJSON_CreateObject();
    cJSON_AddStringToObject(critical_data, "level", "critical");
    cJSON_AddNumberToObject(critical_data, "used_percent", 97);
    event_envelope_t critical =
        typed_event(now, "io.lightnvr.storage.pressure.v1",
                    EVENT_SEVERITY_CRITICAL, "system/storage", critical_data);
    char *key = create_webhook_destination("HookMixed");
    /* Enqueue out of severity order on purpose. */
    int64_t info_row = enqueue_webhook_event(&info, key);
    int64_t critical_row = enqueue_webhook_event(&critical, key);
    int64_t warning_row = enqueue_webhook_event(&warning, key);

    webhook_publisher_t publisher;
    memset(&publisher, 0, sizeof(publisher));
    publisher.result = WEBHOOK_RESULT_RETRYABLE;
    snprintf(publisher.fail_id, sizeof(publisher.fail_id), "%s", warning.id);
    snprintf(publisher.error_text, sizeof(publisher.error_text), "HTTP 503");

    /* Pass 1 claims criticals first, then warning, then info; all are due. */
    for (int i = 0; i < 3; i++) {
        TEST_ASSERT_EQUAL_INT(
            1, webhook_delivery_process_destination_once(
                    key, now, fake_webhook_publish, &publisher));
    }
    TEST_ASSERT_EQUAL_INT(3, publisher.seen_count);
    publisher.seen_count = publisher.seen_count < 8 ? publisher.seen_count : 8;
    /* seen order must be critical, warning, info (severity DESC). */
    TEST_ASSERT_EQUAL_STRING(critical.id, publisher.seen_ids[0]);
    TEST_ASSERT_EQUAL_STRING(warning.id, publisher.seen_ids[1]);
    TEST_ASSERT_EQUAL_STRING(info.id, publisher.seen_ids[2]);

    char state[16];
    int attempt_count = 0;
    char last_error[256];
    outbox_row(critical_row, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    outbox_row(warning_row, state, &attempt_count, last_error,
               sizeof(last_error), NULL);
    TEST_ASSERT_EQUAL_STRING("pending", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);
    TEST_ASSERT_EQUAL_STRING("HTTP 503", last_error);
    outbox_row(info_row, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(1, attempt_count);

    /* The failed row recovers independently of the delivered siblings. */
    publisher.fail_id[0] = '\0';
    publisher.result = WEBHOOK_RESULT_OK;
    int64_t retry_at = next_attempt_for(warning_row);
    TEST_ASSERT_EQUAL_INT(
        1, webhook_delivery_process_destination_once(key, retry_at,
                                                     fake_webhook_publish,
                                                     &publisher));
    outbox_row(warning_row, state, &attempt_count, NULL, 0, NULL);
    TEST_ASSERT_EQUAL_STRING("delivered", state);
    TEST_ASSERT_EQUAL_INT(2, attempt_count);

    free(key);
    event_envelope_clear(&info);
    event_envelope_clear(&warning);
    event_envelope_clear(&critical);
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
    RUN_TEST(test_webhook_delivery_delivers_exact_envelope_bytes);
    RUN_TEST(test_webhook_enqueue_stores_empty_topic);
    RUN_TEST(test_webhook_retryable_failure_backs_off_then_delivers);
    RUN_TEST(test_webhook_permanent_failure_dead_letters_immediately);
    RUN_TEST(test_webhook_retry_crossing_expiry_dead_letters);
    RUN_TEST(test_webhook_expired_rows_are_swept_without_publishing);
    RUN_TEST(test_webhook_503_recovers_with_unchanged_event_id);
    RUN_TEST(test_webhook_404_dead_letters_immediately_without_retry);
    RUN_TEST(test_webhook_connection_refused_retry_then_expires_dead);
    RUN_TEST(test_webhook_mixed_batch_severity_order_no_cross_contamination);
    RUN_TEST(test_webhook_disabled_destination_is_not_published);
    RUN_TEST(test_webhook_missing_destination_is_not_published);
    int result = UNITY_END();
    shutdown_database();
    unlink(TEST_DB_PATH);
    return result;
}
