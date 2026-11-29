#include "unity.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/config.h"
#include "core/logger.h"
#include "video/mp4_writer.h"
#include "video/mp4_writer_thread.h"

static mp4_writer_t writer;
static mp4_writer_thread_t thread_ctx;
static atomic_int worker_exited;

extern int register_mp4_writer_for_stream(const char *stream_name, mp4_writer_t *writer);
extern void unregister_mp4_writer_for_stream(const char *stream_name);
extern mp4_writer_t *get_mp4_writer_for_stream(const char *stream_name);

static void *exit_immediately(void *arg) {
    (void)arg;
    return NULL;
}

static void *exit_after_delay(void *arg) {
    (void)arg;
    struct timespec delay = {.tv_sec = 0, .tv_nsec = 150000000};
    nanosleep(&delay, NULL);
    atomic_store(&worker_exited, 1);
    return NULL;
}

static void *stop_and_observe(void *arg) {
    int *observed = arg;
    mp4_writer_stop_recording_thread(&writer);
    *observed = atomic_load(&worker_exited);
    return NULL;
}

void setUp(void) {
    memset(&writer, 0, sizeof(writer));
    memset(&thread_ctx, 0, sizeof(thread_ctx));
    pthread_mutex_init(&writer.thread_mutex, NULL);

    strcpy(writer.stream_name, "watchdog-test");
    writer.creation_time = time(NULL);
    writer.thread_ctx = &thread_ctx;
    thread_ctx.running = 1;
    g_config.audio_disabled = false;
}

void tearDown(void) {
    pthread_mutex_destroy(&writer.thread_mutex);
}

static void test_null_writer_is_not_recording(void) {
    TEST_ASSERT_EQUAL_INT(0, mp4_writer_is_recording(NULL));
}

static void test_recent_activity_is_recording(void) {
    writer.last_packet_time = time(NULL);

    TEST_ASSERT_EQUAL_INT(1, mp4_writer_is_recording(&writer));
}

static void test_default_timeout_marks_stale_recording_dead(void) {
    writer.segment_duration = 30;
    writer.last_packet_time = time(NULL) - 46;

    TEST_ASSERT_EQUAL_INT(0, mp4_writer_is_recording(&writer));
}

static void test_long_segment_extends_watchdog_timeout(void) {
    writer.segment_duration = 60;
    writer.last_packet_time = time(NULL) - 50;

    TEST_ASSERT_EQUAL_INT(1, mp4_writer_is_recording(&writer));
}

static void test_long_segment_still_marks_truly_stale_recording_dead(void) {
    writer.segment_duration = 60;
    writer.last_packet_time = time(NULL) - 76;

    TEST_ASSERT_EQUAL_INT(0, mp4_writer_is_recording(&writer));
}

static void test_audio_setting_is_enabled_when_policy_allows_it(void) {
    mp4_writer_set_audio(&writer, 1);
    TEST_ASSERT_EQUAL_INT(1, writer.has_audio);
}

static void test_global_audio_policy_overrides_writer_setting(void) {
    g_config.audio_disabled = true;
    mp4_writer_set_audio(&writer, 1);
    TEST_ASSERT_EQUAL_INT(0, writer.has_audio);
}

static void test_audio_stream_rejects_calls_after_header_write(void) {
    AVFormatContext *output = avformat_alloc_context();
    TEST_ASSERT_NOT_NULL(output);
    writer.output_ctx = output;
    writer.is_initialized = 1;
    AVCodecParameters params = {0};
    params.codec_type = AVMEDIA_TYPE_AUDIO;
    params.codec_id = AV_CODEC_ID_AAC;
    AVRational time_base = {1, 48000};

    TEST_ASSERT_LESS_THAN_INT(0,
        mp4_writer_add_audio_stream(&writer, &params, &time_base));
    TEST_ASSERT_EQUAL_INT(0, output->nb_streams);

    writer.output_ctx = NULL;
    avformat_free_context(output);
}

static void test_stop_recording_thread_claims_the_context_exactly_once(void) {
    // A repeated stop must not join or free the context twice.
    mp4_writer_thread_t *tctx = calloc(1, sizeof(*tctx));
    TEST_ASSERT_NOT_NULL(tctx);
    tctx->running = 1;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&tctx->thread, NULL, exit_immediately, NULL));
    writer.thread_ctx = tctx;
    writer.shutdown_component_id = -1;

    mp4_writer_stop_recording_thread(&writer);
    TEST_ASSERT_NULL(writer.thread_ctx);
    TEST_ASSERT_EQUAL_INT(0, mp4_writer_is_recording(&writer));

    // Idempotent: nothing left to claim, so nothing is joined or freed twice.
    mp4_writer_stop_recording_thread(&writer);
    TEST_ASSERT_NULL(writer.thread_ctx);
}

static void test_concurrent_stoppers_wait_for_worker_exit(void) {
    mp4_writer_thread_t *tctx = calloc(1, sizeof(*tctx));
    TEST_ASSERT_NOT_NULL(tctx);
    writer.thread_ctx = tctx;
    writer.shutdown_component_id = -1;
    atomic_store(&worker_exited, 0);
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&tctx->thread, NULL, exit_after_delay, NULL));

    int first_observed = 0, second_observed = 0;
    pthread_t first, second;
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&first, NULL, stop_and_observe, &first_observed));
    TEST_ASSERT_EQUAL_INT(0, pthread_create(&second, NULL, stop_and_observe, &second_observed));
    pthread_join(first, NULL);
    pthread_join(second, NULL);
    TEST_ASSERT_EQUAL_INT(1, first_observed);
    TEST_ASSERT_EQUAL_INT(1, second_observed);
    TEST_ASSERT_NULL(writer.thread_ctx);
}

static void test_registry_refuses_a_second_writer_for_a_live_stream(void) {
    // A registered writer belongs to a live recording thread. Replacing and
    // closing it from a second thread freed memory the first was still using
    // (the 0.42.5 crash loop on unreachable cameras).
    static mp4_writer_t first, second;
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    strcpy(first.stream_name, "registry-test");
    strcpy(second.stream_name, "registry-test");
    g_config.max_streams = 4;

    TEST_ASSERT_EQUAL_INT(0, register_mp4_writer_for_stream("registry-test", &first));
    TEST_ASSERT_EQUAL_INT(-1, register_mp4_writer_for_stream("registry-test", &second));
    TEST_ASSERT_EQUAL_PTR(&first, get_mp4_writer_for_stream("registry-test"));
    // Re-registering the same writer is harmless.
    TEST_ASSERT_EQUAL_INT(0, register_mp4_writer_for_stream("registry-test", &first));

    unregister_mp4_writer_for_stream("registry-test");
    TEST_ASSERT_NULL(get_mp4_writer_for_stream("registry-test"));
    TEST_ASSERT_EQUAL_INT(0, register_mp4_writer_for_stream("registry-test", &second));
    TEST_ASSERT_EQUAL_PTR(&second, get_mp4_writer_for_stream("registry-test"));
    unregister_mp4_writer_for_stream("registry-test");
}

int main(void) {
    init_logger();

    UNITY_BEGIN();
    RUN_TEST(test_null_writer_is_not_recording);
    RUN_TEST(test_recent_activity_is_recording);
    RUN_TEST(test_default_timeout_marks_stale_recording_dead);
    RUN_TEST(test_long_segment_extends_watchdog_timeout);
    RUN_TEST(test_long_segment_still_marks_truly_stale_recording_dead);
    RUN_TEST(test_audio_setting_is_enabled_when_policy_allows_it);
    RUN_TEST(test_global_audio_policy_overrides_writer_setting);
    RUN_TEST(test_audio_stream_rejects_calls_after_header_write);
    RUN_TEST(test_stop_recording_thread_claims_the_context_exactly_once);
    RUN_TEST(test_concurrent_stoppers_wait_for_worker_exit);
    RUN_TEST(test_registry_refuses_a_second_writer_for_a_live_stream);
    int result = UNITY_END();

    shutdown_logger();

    return result;
}
