/**
 * Tests for recording_media_probe_issue().
 *
 * Fixtures are generated in-test with libavformat/libavcodec: a handful of
 * tiny synthetic MP4s written to a temp directory. No ffmpeg binary is
 * required. The "frozen timestamps" fixture is produced by rewriting the
 * sample deltas in the stts box of an otherwise normal MP4 to zero, which is
 * what a recorder emitting duplicated timestamps produces.
 */
#define _GNU_SOURCE

#include <errno.h>
#include <stdbool.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "unity.h"
#include "video/recording_media_probe.h"

static char g_dir[512];
static int g_counter;

static void make_tmp_dir(void) {
    snprintf(g_dir, sizeof(g_dir), "/tmp/probe_test_%d_XXXXXX", (int)getpid());
    TEST_ASSERT_NOT_NULL(mkdtemp(g_dir));
}

static void remove_tmp_dir(void) {
    char cmd[600];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", g_dir);
    (void)!system(cmd);
}

static void next_path(char *out, size_t out_size) {
    snprintf(out, out_size, "%s/fixture_%d.mp4", g_dir, g_counter++);
}

/* Deterministic pseudo-random fill so noise frames are incompressible enough
 * to push the container bitrate above the 8 KB/s floor when needed. */
static uint32_t frand(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}

static void fill_frame(AVFrame *frame, bool noise, uint32_t seed) {
    for (int p = 0; p < 3 && frame->data[p]; p++) {
        int rows = (p == 0) ? frame->height : (frame->height + 1) / 2;
        for (int y = 0; y < rows; y++) {
            uint8_t *row = frame->data[p] + (size_t)y * frame->linesize[p];
            if (noise) {
                for (int x = 0; x < frame->linesize[p]; x++)
                    row[x] = (uint8_t)(frand(&seed) >> 16);
            } else {
                memset(row, (uint8_t)(32 + (p * 40)), (size_t)frame->linesize[p]);
            }
        }
    }
}

/* Write a synthetic MP4 of `frames` frames at 1 frame/second. Timestamps
 * advance with pts=i before any post-processing is applied. Prefers H.264
 * (libx264 "zerolatency") and falls back to MPEG-4. */
static int write_video(const char *path, int width, int height, int frames,
                       int codec_id, bool noise) {
    enum AVCodecID id = (enum AVCodecID)codec_id;
    const AVCodec *codec = avcodec_find_encoder(id);
    if (!codec) codec = avcodec_find_encoder(AV_CODEC_ID_MPEG4);
    if (!codec) return -1;

    AVCodecContext *enc = avcodec_alloc_context3(codec);
    if (!enc) return -1;
    enc->width = width;
    enc->height = height;
    enc->pix_fmt = (id == AV_CODEC_ID_MJPEG) ? AV_PIX_FMT_YUVJ420P : AV_PIX_FMT_YUV420P;
    enc->time_base = (AVRational){1, 2};
    enc->framerate = (AVRational){2, 1};
    enc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    AVDictionary *open_opts = NULL;
    if (codec->id == AV_CODEC_ID_H264) {
        av_dict_set(&open_opts, "preset", "ultrafast", 0);
        av_dict_set(&open_opts, "tune", "zerolatency", 0);
    }
    int open_rc = avcodec_open2(enc, codec, &open_opts);
    av_dict_free(&open_opts);
    if (open_rc < 0) { avcodec_free_context(&enc); return -1; }

    AVFormatContext *out = NULL;
    if (avformat_alloc_output_context2(&out, NULL, "mp4", path) < 0 || !out) {
        avcodec_free_context(&enc);
        return -1;
    }
    AVStream *stream = avformat_new_stream(out, NULL);
    if (!stream) { avformat_free_context(out); avcodec_free_context(&enc); return -1; }
    if (avcodec_parameters_from_context(stream->codecpar, enc) < 0) {
        avformat_free_context(out);
        avcodec_free_context(&enc);
        return -1;
    }
    stream->time_base = enc->time_base;
    if (avio_open(&out->pb, path, AVIO_FLAG_WRITE) < 0) {
        avformat_free_context(out);
        avcodec_free_context(&enc);
        return -1;
    }
    if (avformat_write_header(out, NULL) < 0) {
        avformat_free_context(out);
        avcodec_free_context(&enc);
        return -1;
    }

    AVFrame *frame = av_frame_alloc();
    frame->format = enc->pix_fmt;
    frame->width = width;
    frame->height = height;
    av_frame_get_buffer(frame, 0);

    int ok = 1;
    for (int i = 0; i < frames && ok; i++) {
        av_frame_make_writable(frame);
        fill_frame(frame, noise, 1234u + (uint32_t)i);
        frame->pts = i;
        frame->duration = 1;
        if (avcodec_send_frame(enc, frame) < 0) { ok = 0; break; }
        AVPacket *pkt = av_packet_alloc();
        while (avcodec_receive_packet(enc, pkt) == 0) {
            av_packet_rescale_ts(pkt, enc->time_base, stream->time_base);
            pkt->stream_index = stream->index;
            if (av_interleaved_write_frame(out, pkt) < 0) { ok = 0; break; }
        }
        av_packet_unref(pkt);
        av_packet_free(&pkt);
    }
    av_frame_free(&frame);
    /* Flush the encoder so trailing frames are written before the trailer. */
    avcodec_send_frame(enc, NULL);
    AVPacket *pkt = av_packet_alloc();
    while (avcodec_receive_packet(enc, pkt) == 0) {
        av_packet_rescale_ts(pkt, enc->time_base, stream->time_base);
        pkt->stream_index = stream->index;
        if (av_interleaved_write_frame(out, pkt) < 0) ok = 0;
    }
    av_packet_free(&pkt);
    av_write_trailer(out);
    avio_closep(&out->pb);
    avformat_free_context(out);
    avcodec_free_context(&enc);
    return ok ? 0 : -1;
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

/* Zero every sample_delta in the stts box(es), freezing all packet timestamps. */
static int zero_stts_deltas(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    uint8_t *buf = malloc((size_t)size);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return -1;
    }
    fclose(f);

    /* Recursive box walk over [start, end). */
    struct range { size_t start, end; };
    struct range stack[64];
    int sp = 0;
    stack[sp].start = 0;
    stack[sp].end = (size_t)size;
    sp++;
    int zeroed = 0;
    while (sp > 0) {
        struct range r = stack[--sp];
        size_t pos = r.start;
        while (pos + 8 <= r.end) {
            uint32_t box_size = be32(buf + pos);
            const uint8_t *type = buf + pos + 4;
            size_t header = 8;
            if (box_size == 1) {
                if (pos + 16 > r.end) return -1;
                uint64_t big = ((uint64_t)be32(buf + pos + 8) << 32) | be32(buf + pos + 12);
                box_size = (uint32_t)big;
                header = 16;
            } else if (box_size == 0) {
                box_size = (uint32_t)(r.end - pos);
            }
            if (box_size < header || pos + box_size > r.end) return -1;
            if (memcmp(type, "stts", 4) == 0) {
                size_t p = pos + header + 4; /* version/flags */
                if (p + 4 > pos + box_size) return -1;
                uint32_t entries = be32(buf + p);
                p += 4;
                for (uint32_t i = 0; i < entries; i++) {
                    if (p + 8 > pos + box_size) return -1;
                    put_be32(buf + p + 4, 0);
                    p += 8;
                }
                zeroed++;
            } else if (memcmp(type, "moov", 4) == 0 || memcmp(type, "trak", 4) == 0 ||
                       memcmp(type, "mdia", 4) == 0 || memcmp(type, "minf", 4) == 0 ||
                       memcmp(type, "stbl", 4) == 0 || memcmp(type, "edts", 4) == 0 ||
                       memcmp(type, "udta", 4) == 0) {
                if (sp < 63) { stack[sp].start = pos + header; stack[sp].end = pos + box_size; sp++; }
            }
            pos += box_size;
        }
    }
    if (zeroed == 0) { free(buf); return -1; }
    f = fopen(path, "wb");
    if (!f) { free(buf); return -1; }
    int rc = fwrite(buf, 1, (size_t)size, f) == (size_t)size ? 0 : -1;
    fclose(f);
    free(buf);
    return rc;
}

void setUp(void) { make_tmp_dir(); g_counter = 0; }
void tearDown(void) { remove_tmp_dir(); }

void test_valid_short_clip_no_issue(void) {
    char path[600];
    next_path(path, sizeof(path));
    /* 2 frames at 2fps -> 1s container: must not trip any check. */
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 2, AV_CODEC_ID_H264, false));
    TEST_ASSERT_EQUAL_STRING("", recording_media_probe_issue(path));
}

void test_valid_long_clip_no_issue(void) {
    char path[600];
    next_path(path, sizeof(path));
    /* 22 frames at 2fps (11s): > 10s duration, noise keeps bitrate far above 8 KB/s. */
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 128, 128, 22, AV_CODEC_ID_H264, true));
    TEST_ASSERT_EQUAL_STRING("", recording_media_probe_issue(path));
}

void test_tiny_black_clip_is_implausible_bitrate(void) {
    char path[600];
    next_path(path, sizeof(path));
    /* 22 black frames at 2fps (11s): tiny file, long duration. */
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 22, AV_CODEC_ID_H264, false));
    TEST_ASSERT_EQUAL_STRING("implausible_bitrate", recording_media_probe_issue(path));
}

void test_short_black_clip_no_bitrate_flag(void) {
    char path[600];
    next_path(path, sizeof(path));
    /* 2s container: below the 10s duration floor, bitrate check must not fire. */
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 4, AV_CODEC_ID_H264, false));
    TEST_ASSERT_EQUAL_STRING("", recording_media_probe_issue(path));
}

void test_frozen_timestamps_flag_stall(void) {
    char path[600];
    next_path(path, sizeof(path));
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 8, AV_CODEC_ID_H264, true));
    TEST_ASSERT_EQUAL_INT(0, zero_stts_deltas(path));
    TEST_ASSERT_EQUAL_STRING("timestamp_stall", recording_media_probe_issue(path));
}

void test_frozen_timestamps_mjpeg_not_flagged(void) {
    char path[600];
    next_path(path, sizeof(path));
    const AVCodec *mj = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    if (!mj) {
        TEST_IGNORE_MESSAGE("MJPEG encoder not available in this build");
        return;
    }
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 8, AV_CODEC_ID_MJPEG, true));
    TEST_ASSERT_EQUAL_INT(0, zero_stts_deltas(path));
    TEST_ASSERT_EQUAL_STRING("", recording_media_probe_issue(path));
}

void test_frozen_timestamps_short_clip_exempt(void) {
    char path[600];
    next_path(path, sizeof(path));
    /* 1s container (<2s): exempt from the stall check. */
    TEST_ASSERT_EQUAL_INT(0, write_video(path, 64, 64, 2, AV_CODEC_ID_H264, true));
    TEST_ASSERT_EQUAL_INT(0, zero_stts_deltas(path));
    TEST_ASSERT_EQUAL_STRING("", recording_media_probe_issue(path));
}

void test_unreadable_file_is_probe_error(void) {
    char path[600];
    next_path(path, sizeof(path));
    TEST_ASSERT_EQUAL_STRING("probe_error", recording_media_probe_issue(path));
    /* File does not exist -> probe_error, unchanged behavior. */
}

int main(void) {
    av_log_set_level(AV_LOG_QUIET);
    UNITY_BEGIN();
    RUN_TEST(test_valid_short_clip_no_issue);
    RUN_TEST(test_valid_long_clip_no_issue);
    RUN_TEST(test_tiny_black_clip_is_implausible_bitrate);
    RUN_TEST(test_short_black_clip_no_bitrate_flag);
    RUN_TEST(test_frozen_timestamps_flag_stall);
    RUN_TEST(test_frozen_timestamps_mjpeg_not_flagged);
    RUN_TEST(test_frozen_timestamps_short_clip_exempt);
    RUN_TEST(test_unreadable_file_is_probe_error);
    return UNITY_END();
}
