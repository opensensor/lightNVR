/* Compile with the SAME include/link selection as the native qualification. */
#include <stdio.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
#ifdef LIGHTNVR_HAVE_AVFILTER
#include <libavfilter/avfilter.h>
#endif

static int check_major(const char *name, unsigned expected, unsigned header,
                       unsigned version) {
    unsigned runtime = version >> 16;
    printf("%s expected=%u header=%u runtime=%u\n", name, expected, header, runtime);
    return header != expected || runtime != expected;
}

int main(void) {
    int mismatch = check_major("avcodec", 63, LIBAVCODEC_VERSION_MAJOR, avcodec_version());
    mismatch |= check_major("avformat", 63, LIBAVFORMAT_VERSION_MAJOR, avformat_version());
    mismatch |= check_major("avutil", 61, LIBAVUTIL_VERSION_MAJOR, avutil_version());
    mismatch |= check_major("swscale", 10, LIBSWSCALE_VERSION_MAJOR, swscale_version());
    mismatch |= check_major("swresample", 7, LIBSWRESAMPLE_VERSION_MAJOR, swresample_version());
#ifdef LIGHTNVR_HAVE_AVFILTER
    mismatch |= check_major("avfilter", 12, LIBAVFILTER_VERSION_MAJOR, avfilter_version());
#endif
    return mismatch;
}
