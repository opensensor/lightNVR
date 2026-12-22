/* Exercise the daemon's detection startup policy without launching workers. */
#define main lightnvr_daemon_main
#include "../../src/core/main.c"
#undef main

#include "unity.h"

static stream_config_t camera;
static config_t snapshot = {.streams = &camera, .max_streams = 1};
static int starts;
static bool requested_annotation;

config_t *__wrap_get_streaming_config(void) { return &snapshot; }
bool __wrap_is_recording_scheduled(const stream_config_t *stream) {
    TEST_ASSERT_EQUAL_PTR(&camera, stream);
    return false;
}
int __wrap_get_recording_state(const char *name) {
    TEST_ASSERT_EQUAL_STRING("driveway", name);
    return 0;
}

int __wrap_start_unified_detection_thread(const char *name, const char *model,
                                          float threshold, int pre, int post,
                                          bool annotation_only) {
    TEST_ASSERT_EQUAL_STRING("driveway", name);
    TEST_ASSERT_EQUAL_STRING("onvif", model);
    TEST_ASSERT_EQUAL_FLOAT(camera.detection_threshold, threshold);
    TEST_ASSERT_EQUAL_INT(camera.pre_detection_buffer, pre);
    TEST_ASSERT_EQUAL_INT(camera.post_detection_buffer, post);
    starts++;
    requested_annotation = annotation_only;
    return 0;
}

void setUp(void) {
    g_config.max_streams = 1;
    camera = (stream_config_t){
        .name = "driveway", .enabled = true, .detection_based_recording = true,
        .detection_model = "onvif", .detection_threshold = 0.6f,
        .pre_detection_buffer = 3, .post_detection_buffer = 10,
        .record = true, .record_on_schedule = true
    };
    starts = 0;
}

void tearDown(void) {}

static void test_startup_before_writer_registration(void) {
    TEST_ASSERT_EQUAL_INT(0, start_configured_detector(&camera, camera.detection_model));
    TEST_ASSERT_EQUAL_INT(1, starts);
    TEST_ASSERT_TRUE(requested_annotation);
}

static void test_recovery_follows_current_config_outside_recording_window(void) {
    check_and_ensure_services();
    TEST_ASSERT_EQUAL_INT(1, starts);
    TEST_ASSERT_TRUE(requested_annotation);

    camera.record = false;
    check_and_ensure_services();
    TEST_ASSERT_EQUAL_INT(2, starts);
    TEST_ASSERT_FALSE(requested_annotation);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_startup_before_writer_registration);
    RUN_TEST(test_recovery_follows_current_config_outside_recording_window);
    return UNITY_END();
}
