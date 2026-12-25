#include "unity.h"
#include "telemetry/stream_metrics.h"

#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void setUp(void) {}
void tearDown(void) { metrics_shutdown(); }

void test_parallel_consumers_are_counted_once(void) {
    uint64_t current_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t current_bytes[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_bytes[METRICS_SOURCE_COUNT] = {0};

    current_frames[METRICS_SOURCE_RECORDING] = 150;
    current_frames[METRICS_SOURCE_HLS] = 150;
    current_bytes[METRICS_SOURCE_RECORDING] = 2000000;
    current_bytes[METRICS_SOURCE_HLS] = 2000000;

    metrics_counter_delta_t merged = metrics_merge_source_deltas(
        current_frames, current_bytes, previous_frames, previous_bytes);

    TEST_ASSERT_EQUAL_UINT64(150, merged.frames);
    TEST_ASSERT_EQUAL_UINT64(2000000, merged.bytes);
}

void test_sampler_uses_best_available_source_each_interval(void) {
    uint64_t current_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t current_bytes[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_bytes[METRICS_SOURCE_COUNT] = {0};

    current_frames[METRICS_SOURCE_RECORDING] = 100;
    current_frames[METRICS_SOURCE_HLS] = 125;
    current_bytes[METRICS_SOURCE_RECORDING] = 1000000;
    current_bytes[METRICS_SOURCE_HLS] = 1250000;
    metrics_counter_delta_t first_merged = metrics_merge_source_deltas(
        current_frames, current_bytes, previous_frames, previous_bytes);

    TEST_ASSERT_EQUAL_UINT64(125, first_merged.frames);
    TEST_ASSERT_EQUAL_UINT64(1250000, first_merged.bytes);

    current_frames[METRICS_SOURCE_RECORDING] += 120;
    current_frames[METRICS_SOURCE_HLS] += 100;
    current_bytes[METRICS_SOURCE_RECORDING] += 1200000;
    current_bytes[METRICS_SOURCE_HLS] += 1000000;

    metrics_counter_delta_t merged = metrics_merge_source_deltas(
        current_frames, current_bytes, previous_frames, previous_bytes);

    TEST_ASSERT_EQUAL_UINT64(120, merged.frames);
    TEST_ASSERT_EQUAL_UINT64(1200000, merged.bytes);
}

void test_counter_reset_does_not_underflow(void) {
    uint64_t current_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t current_bytes[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_frames[METRICS_SOURCE_COUNT] = {0};
    uint64_t previous_bytes[METRICS_SOURCE_COUNT] = {0};

    previous_frames[METRICS_SOURCE_DETECTION] = 500;
    previous_bytes[METRICS_SOURCE_DETECTION] = 5000000;
    current_frames[METRICS_SOURCE_DETECTION] = 25;
    current_bytes[METRICS_SOURCE_DETECTION] = 250000;

    metrics_counter_delta_t merged = metrics_merge_source_deltas(
        current_frames, current_bytes, previous_frames, previous_bytes);

    TEST_ASSERT_EQUAL_UINT64(25, merged.frames);
    TEST_ASSERT_EQUAL_UINT64(250000, merged.bytes);
}

void test_audio_packets_do_not_make_frozen_video_healthy(void) {
    TEST_ASSERT_EQUAL_INT(0, metrics_init(2));

    metrics_record_frame("audio-only", 512, false);
    stream_metrics_t snapshot[2];
    memset(snapshot, 0, sizeof(snapshot));
    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(snapshot, 2));
    TEST_ASSERT_GREATER_THAN_INT64(0, atomic_load(&snapshot[0].last_packet_ts));
    TEST_ASSERT_EQUAL_INT64(0, atomic_load(&snapshot[0].last_frame_ts));

    metrics_record_frame("audio-only", 2048, true);
    time_t now = time(NULL);
    metrics_record_segment_complete("audio-only", now - 30, now, 4096);
    memset(snapshot, 0, sizeof(snapshot));
    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(snapshot, 2));
    TEST_ASSERT_GREATER_THAN_INT64(0, atomic_load(&snapshot[0].last_frame_ts));
    TEST_ASSERT_GREATER_THAN_INT64(
        0, atomic_load(&snapshot[0].last_completed_segment_ts));
    TEST_ASSERT_EQUAL_INT(30, snapshot[0].expected_segment_duration);

    int64_t frame_ts_after_video = atomic_load(&snapshot[0].last_frame_ts);
    int64_t packet_ts_after_video = atomic_load(&snapshot[0].last_packet_ts);

    sleep(1);
    metrics_record_frame("audio-only", 256, false);
    memset(snapshot, 0, sizeof(snapshot));
    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(snapshot, 2));
    TEST_ASSERT_GREATER_THAN_INT64(
        packet_ts_after_video, atomic_load(&snapshot[0].last_packet_ts));
    TEST_ASSERT_EQUAL_INT64(
        frame_ts_after_video, atomic_load(&snapshot[0].last_frame_ts));
}

void test_scheduled_pause_and_separate_detection_clips_are_not_gaps(void) {
    TEST_ASSERT_EQUAL_INT(0, metrics_init(1));
    stream_metrics_t snapshot;
    const char *name = "scheduled";

    /* Continuous writers report their segment before stopping. */
    metrics_set_recording_active(name, true);
    metrics_record_segment_complete(name, 100, 110, 1024);
    metrics_set_recording_active(name, false);
    metrics_set_recording_active(name, true);
    metrics_record_segment_complete(name, 300, 310, 1024);
    metrics_set_recording_active(name, false);

    /* Switch to detection only. UDT reports each clip after deactivation. */
    for (time_t start = 500; start <= 700; start += 200) {
        metrics_set_recording_active(name, true);
        metrics_set_recording_active(name, false);
        metrics_record_segment_complete(name, start, start + 10, 1024);
    }
    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(&snapshot, 1));
    TEST_ASSERT_EQUAL_UINT64(0, atomic_load(&snapshot.recording_gaps_total));
    TEST_ASSERT_EQUAL_UINT64(4, atomic_load(&snapshot.recording_segments_total));
    TEST_ASSERT_EQUAL_INT64(710, atomic_load(&snapshot.last_completed_segment_ts));
    TEST_ASSERT_EQUAL_INT(0, atomic_load(&snapshot.recording_active));
}

void test_recording_gap_is_counted_when_recording_stays_active(void) {
    TEST_ASSERT_EQUAL_INT(0, metrics_init(1));
    stream_metrics_t snapshot;
    const char *name = "gap-active";

    metrics_set_recording_active(name, true);
    metrics_record_segment_complete(name, 100, 110, 1024);

    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(&snapshot, 1));
    TEST_ASSERT_EQUAL_UINT64(0, atomic_load(&snapshot.recording_gaps_total));
    TEST_ASSERT_EQUAL_UINT64(1, atomic_load(&snapshot.recording_segments_total));
    TEST_ASSERT_EQUAL_INT64(110, atomic_load(&snapshot.last_completed_segment_ts));
    TEST_ASSERT_EQUAL_INT(1, atomic_load(&snapshot.recording_active));

    metrics_record_segment_complete(name, 110, 120, 1024);

    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(&snapshot, 1));
    TEST_ASSERT_EQUAL_UINT64(0, atomic_load(&snapshot.recording_gaps_total));
    TEST_ASSERT_EQUAL_UINT64(2, atomic_load(&snapshot.recording_segments_total));
    TEST_ASSERT_EQUAL_INT64(120, atomic_load(&snapshot.last_completed_segment_ts));
    TEST_ASSERT_EQUAL_INT(1, atomic_load(&snapshot.recording_active));

    metrics_record_segment_complete(name, 400, 410, 1024);

    TEST_ASSERT_EQUAL_INT(1, metrics_snapshot_all(&snapshot, 1));
    TEST_ASSERT_EQUAL_UINT64(1, atomic_load(&snapshot.recording_gaps_total));
    TEST_ASSERT_EQUAL_UINT64(3, atomic_load(&snapshot.recording_segments_total));
    TEST_ASSERT_EQUAL_INT64(410, atomic_load(&snapshot.last_completed_segment_ts));
    TEST_ASSERT_EQUAL_INT(1, atomic_load(&snapshot.recording_active));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_parallel_consumers_are_counted_once);
    RUN_TEST(test_sampler_uses_best_available_source_each_interval);
    RUN_TEST(test_counter_reset_does_not_underflow);
    RUN_TEST(test_audio_packets_do_not_make_frozen_video_healthy);
    RUN_TEST(test_scheduled_pause_and_separate_detection_clips_are_not_gaps);
    RUN_TEST(test_recording_gap_is_counted_when_recording_stays_active);
    return UNITY_END();
}
