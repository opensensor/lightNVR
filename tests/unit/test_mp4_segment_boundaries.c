#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>

#include "unity.h"
#include "core/config.h"
#include "video/mp4_segment_recorder.h"
#include "video/mp4_writer.h"
#include "video/mp4_writer_internal.h"

static char test_dir[128];
static char source_path[160];
static char output_path[160];
static AVFormatContext *input;
static segment_info_t segment;
static bool saved_faststart;
static int write_calls, fail_write_at;

int __real_av_interleaved_write_frame(AVFormatContext *context, AVPacket *packet);

/* Passes through until a test asks one write to fail, then keeps succeeding:
 * only the recorder's reaction to that error can end the segment early. */
int __wrap_av_interleaved_write_frame(AVFormatContext *context, AVPacket *packet) {
    if (fail_write_at > 0 && ++write_calls == fail_write_at) return AVERROR(EROFS);
    return __real_av_interleaved_write_frame(context, packet);
}

void setUp(void) {
    saved_faststart = config_get_mp4_faststart(&g_config);
    config_set_mp4_faststart(&g_config, true);
    strcpy(test_dir, "/tmp/lightnvr_segment_boundaries_XXXXXX");
    TEST_ASSERT_NOT_NULL(mkdtemp(test_dir));
    snprintf(source_path, sizeof(source_path), "%s/source.mp4", test_dir);
    snprintf(output_path, sizeof(output_path), "%s/segment.mp4", test_dir);
    memset(&segment, 0, sizeof(segment));
    input = NULL;
}

void tearDown(void) {
    config_set_mp4_faststart(&g_config, saved_faststart);
    avformat_close_input(&input);
    av_packet_free(&segment.pending_video_keyframe);
    unlink(source_path);
    unlink(output_path);
    rmdir(test_dir);
}

static void write_encoded_packets(AVCodecContext *encoder,
                                  AVFormatContext *output, AVPacket *packet) {
    int ret;
    while ((ret = avcodec_receive_packet(encoder, packet)) >= 0) {
        av_packet_rescale_ts(packet, encoder->time_base,
                            output->streams[0]->time_base);
        packet->stream_index = 0;
        TEST_ASSERT_EQUAL_INT(0, av_interleaved_write_frame(output, packet));
    }
    TEST_ASSERT_TRUE(ret == AVERROR(EAGAIN) || ret == AVERROR_EOF);
}

/* Use the native MPEG-4 encoder to exercise the real demux/record/mux path
 * without an external ffmpeg executable or camera. Boundary handling is shared
 * by codecs; the reported HEVC camera has this same 24 FPS / 10 second GOP. */
static void open_fixture(int keyframe_interval_seconds) {
    const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    TEST_ASSERT_NOT_NULL(codec);
    AVCodecContext *encoder = avcodec_alloc_context3(codec);
    AVFormatContext *output = NULL;
    AVFrame *frame = av_frame_alloc();
    AVPacket *packet = av_packet_alloc();
    TEST_ASSERT_NOT_NULL(encoder);
    TEST_ASSERT_NOT_NULL(frame);
    TEST_ASSERT_NOT_NULL(packet);

    encoder->width = 32;
    encoder->height = 32;
    encoder->pix_fmt = AV_PIX_FMT_YUV420P;
    encoder->time_base = (AVRational){1, 24};
    encoder->gop_size = keyframe_interval_seconds * 24;
    encoder->max_b_frames = 0;
    encoder->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    TEST_ASSERT_EQUAL_INT(0, avcodec_open2(encoder, codec, NULL));

    TEST_ASSERT_EQUAL_INT(0, avformat_alloc_output_context2(
        &output, NULL, "mp4", source_path));
    AVStream *stream = avformat_new_stream(output, NULL);
    TEST_ASSERT_NOT_NULL(stream);
    stream->time_base = encoder->time_base;
    TEST_ASSERT_EQUAL_INT(0, avcodec_parameters_from_context(
        stream->codecpar, encoder));
    TEST_ASSERT_EQUAL_INT(0, avio_open(&output->pb, source_path, AVIO_FLAG_WRITE));
    TEST_ASSERT_EQUAL_INT(0, avformat_write_header(output, NULL));

    frame->format = encoder->pix_fmt;
    frame->width = encoder->width;
    frame->height = encoder->height;
    TEST_ASSERT_EQUAL_INT(0, av_frame_get_buffer(frame, 0));
    for (int i = 0; i < 90 * 24; ++i) {
        TEST_ASSERT_EQUAL_INT(0, av_frame_make_writable(frame));
        for (int y = 0; y < frame->height; ++y)
            memset(frame->data[0] + y * frame->linesize[0], 80, frame->width);
        for (int plane = 1; plane < 3; ++plane)
            for (int y = 0; y < frame->height / 2; ++y)
                memset(frame->data[plane] + y * frame->linesize[plane],
                       128, frame->width / 2);
        frame->pts = i;
        frame->pict_type = i % encoder->gop_size == 0
            ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_P;
        TEST_ASSERT_EQUAL_INT(0, avcodec_send_frame(encoder, frame));
        write_encoded_packets(encoder, output, packet);
    }
    TEST_ASSERT_EQUAL_INT(0, avcodec_send_frame(encoder, NULL));
    write_encoded_packets(encoder, output, packet);
    TEST_ASSERT_EQUAL_INT(0, av_write_trailer(output));
    avio_closep(&output->pb);
    avformat_free_context(output);
    avcodec_free_context(&encoder);
    av_frame_free(&frame);
    av_packet_free(&packet);

    TEST_ASSERT_EQUAL_INT(0, avformat_open_input(&input, source_path, NULL, NULL));
    TEST_ASSERT_GREATER_OR_EQUAL(0, avformat_find_stream_info(input, NULL));
}

static void record_and_check_boundary(int expected_camera_seconds,
                                      int expected_segment_seconds) {
    /* Each segment owns a fresh path; this fixture reuses its scratch name. */
    unlink(output_path);
    TEST_ASSERT_EQUAL_INT(0, record_segment(
        source_path, output_path, 30, 0, &input, &segment,
        NULL, NULL, NULL, NULL));
    TEST_ASSERT_NOT_NULL(input);
    TEST_ASSERT_TRUE(segment.last_frame_was_key);
    TEST_ASSERT_NOT_NULL(segment.pending_video_keyframe);
    TEST_ASSERT_EQUAL_INT64(av_rescale_q(
        expected_camera_seconds, (AVRational){1, 1}, input->streams[0]->time_base),
        segment.pending_video_keyframe->dts);

    AVFormatContext *recorded = NULL;
    AVPacket *packet = av_packet_alloc();
    TEST_ASSERT_NOT_NULL(packet);
    TEST_ASSERT_EQUAL_INT(0, avformat_open_input(
        &recorded, output_path, NULL, NULL));
    int video_packets = 0;
    int64_t first_video_dts = AV_NOPTS_VALUE;
    int64_t last_video_dts = AV_NOPTS_VALUE;
    int64_t frame_step = av_rescale_q(1, (AVRational){1, 24},
                                      recorded->streams[0]->time_base);
    while (av_read_frame(recorded, packet) >= 0) {
        if (packet->stream_index == 0) {
            if (video_packets == 0) {
                TEST_ASSERT_TRUE(packet->flags & AV_PKT_FLAG_KEY);
                first_video_dts = packet->dts;
            } else {
                TEST_ASSERT_EQUAL_INT64(last_video_dts + frame_step, packet->dts);
            }
            last_video_dts = packet->dts;
            ++video_packets;
        }
        av_packet_unref(packet);
    }
    /* Both files include the boundary keyframe; no intermediate frames vanish. */
    TEST_ASSERT_EQUAL_INT(expected_segment_seconds * 24 + 1, video_packets);
    /* FFmpeg may normalize the recorder's one-input-tick continuity offset
     * to zero or preserve it. The span must be exact in either case. */
    int64_t offset = av_rescale_q(1, input->streams[0]->time_base,
                                  recorded->streams[0]->time_base);
    TEST_ASSERT_TRUE(first_video_dts == 0 || first_video_dts == offset);
    TEST_ASSERT_EQUAL_INT64(av_rescale_q(
        expected_segment_seconds * 24, (AVRational){1, 24},
        recorded->streams[0]->time_base), last_video_dts - first_video_dts);
    av_packet_free(&packet);
    avformat_close_input(&recorded);
}

static void check_faststart_layout(bool enabled) {
    FILE *file = fopen(output_path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    long moov = -1, mdat = -1;
    unsigned char header[8];
    while (fread(header, 1, sizeof(header), file) == sizeof(header)) {
        long offset = ftell(file) - 8;
        uint32_t size = ((uint32_t)header[0] << 24) |
                        ((uint32_t)header[1] << 16) |
                        ((uint32_t)header[2] << 8) | header[3];
        if (!memcmp(header + 4, "moov", 4)) moov = offset;
        if (!memcmp(header + 4, "mdat", 4)) mdat = offset;
        if (size < 8 || fseek(file, size - 8, SEEK_CUR) != 0) break;
    }
    fclose(file);
    TEST_ASSERT_GREATER_OR_EQUAL(0, moov);
    TEST_ASSERT_GREATER_OR_EQUAL(0, mdat);
    TEST_ASSERT_EQUAL(enabled, moov < mdat);
}

void test_segments_snapshot_live_faststart_setting_at_open(void) {
    open_fixture(10);
    record_and_check_boundary(30, 30);
    check_faststart_layout(true);
    config_set_mp4_faststart(&g_config, false);
    record_and_check_boundary(60, 30);
    check_faststart_layout(false);
}

void test_writer_keeps_faststart_snapshot_after_live_update(void) {
    open_fixture(10);
    AVPacket *packet = av_packet_alloc();
    TEST_ASSERT_NOT_NULL(packet);
    TEST_ASSERT_EQUAL_INT(0, av_read_frame(input, packet));
    TEST_ASSERT_TRUE(packet->flags & AV_PKT_FLAG_KEY);

    for (int enabled = 0; enabled <= 1; ++enabled) {
        config_set_mp4_faststart(&g_config, enabled);
        mp4_writer_t *writer = mp4_writer_create(output_path, "faststart-test");
        TEST_ASSERT_NOT_NULL(writer);
        mp4_writer_set_audio(writer, 0);
        TEST_ASSERT_EQUAL_INT(0, mp4_writer_initialize(
            writer, packet, input->streams[0]));
        TEST_ASSERT_EQUAL_INT(0, mp4_writer_write_packet(
            writer, packet, input->streams[0]));
        // Changing the setting while open must not change this file's layout.
        config_set_mp4_faststart(&g_config, !enabled);
        mp4_writer_close(writer);
        check_faststart_layout(enabled);
        unlink(output_path);
    }
    av_packet_free(&packet);
}

void test_keyframe_at_duration_closes_current_segment_and_starts_next(void) {
    open_fixture(10);
    record_and_check_boundary(30, 30);
    record_and_check_boundary(60, 30);
}

void test_non_keyframe_at_duration_waits_for_next_keyframe(void) {
    open_fixture(8);
    record_and_check_boundary(32, 32);
    record_and_check_boundary(64, 32);
}

void test_read_only_storage_write_stops_the_segment(void) {
    open_fixture(10);
    write_calls = 0;
    fail_write_at = 10;
    int result = record_segment(source_path, output_path, 30, 0, &input, &segment,
                                NULL, NULL, NULL, NULL);
    fail_write_at = 0;
    TEST_ASSERT_LESS_THAN_INT(0, result);
    TEST_ASSERT_EQUAL_INT(10, write_calls);
}

static void assert_existing_footage(void) {
    char bytes[32] = {0};
    FILE *file = fopen(output_path, "rb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_UINT(18, fread(bytes, 1, sizeof(bytes), file));
    TEST_ASSERT_EQUAL_STRING("protected footage\n", bytes);
    fclose(file);
}

void test_both_writers_refuse_existing_footage(void) {
    open_fixture(10);
    FILE *file = fopen(output_path, "wb");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_UINT(18, fwrite("protected footage\n", 1, 18, file));
    fclose(file);
    TEST_ASSERT_EQUAL_INT(AVERROR(EEXIST), record_segment(
        source_path, output_path, 30, 0, &input, &segment,
        NULL, NULL, NULL, NULL));
    assert_existing_footage();
    /* record_segment closes the input on failure; reopen for the packet writer. */
    TEST_ASSERT_EQUAL_INT(0, avformat_open_input(&input, source_path, NULL, NULL));
    TEST_ASSERT_GREATER_OR_EQUAL(0, avformat_find_stream_info(input, NULL));
    AVPacket *packet = av_packet_alloc();
    TEST_ASSERT_EQUAL_INT(0, av_read_frame(input, packet));
    mp4_writer_t *writer = mp4_writer_create(output_path, "collision-test");
    TEST_ASSERT_NOT_NULL(writer);
    mp4_writer_set_audio(writer, 0);
    TEST_ASSERT_LESS_THAN_INT(0, mp4_writer_initialize(writer, packet, input->streams[0]));
    mp4_writer_close(writer);
    av_packet_free(&packet);
    assert_existing_footage();
}

static void test_writer_extracts_output_directory(void) {
    const char *paths[] = {"clip.mp4", "/clip.mp4", "/video/clip.mp4"};
    const char *dirs[] = {".", "/", "/video"};
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        mp4_writer_t *writer = mp4_writer_create(paths[i], "directory-test");
        TEST_ASSERT_NOT_NULL(writer);
        TEST_ASSERT_EQUAL_STRING(dirs[i], writer->output_dir);
        TEST_ASSERT_EQUAL_INT(0, mp4_writer_close(writer));
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_writer_extracts_output_directory);
    RUN_TEST(test_both_writers_refuse_existing_footage);
    RUN_TEST(test_keyframe_at_duration_closes_current_segment_and_starts_next);
    RUN_TEST(test_non_keyframe_at_duration_waits_for_next_keyframe);
    RUN_TEST(test_segments_snapshot_live_faststart_setting_at_open);
    RUN_TEST(test_writer_keeps_faststart_snapshot_after_live_update);
    RUN_TEST(test_read_only_storage_write_stops_the_segment);
    return UNITY_END();
}
