/* Mac check of eng_passthrough's IEC 61937 packing: the port calls write the grains to a raw S16
 * stereo file that FFmpeg's spdif demuxer must read back (ffmpeg -f spdif -i out.raw).
 *   pt_test <in.mka|in.ac3|...> <out.raw> */
#include "eng_passthrough.h"
#include <libavformat/avformat.h>
#include <stdio.h>
#include <string.h>

static FILE *g_out;
static int g_grain = 1024;
static long g_grains;
int sceAudioOutOutput(int handle, const void *p)
{
    (void)handle;
    if (!p) return 0;
    fwrite(p, 1, (size_t)g_grain, g_out);
    return 0;
}
int sceAudioOutExOpen(int user, int mode) { (void)user; g_grain = mode == 3 ? 4096 : 1024; return 7; }
int sceAudioOutSysOpen(int user, int mode) { (void)user; (void)mode; g_grain = 16384; return 8; }
int sceAudioOutExClose(int h) { (void)h; return 0; }
int sceAudioOutSysClose(int h) { (void)h; return 0; }
int sceAudioOutExConfigureOutput(int a, unsigned b, int c, int d, unsigned long long e) { return 0; }
int sceAudioOutSysConfigureOutput(int a, unsigned b, int c, int d, unsigned long long e) { return 0; }
int sceAudioOutSysGetHdmiMonitorInfo(int type, void *info, unsigned size) { (void)type; memset(info, 0, size); return 0; }
void eng_boot_log(const char *fmt, ...) { (void)fmt; }

int main(int argc, char **argv)
{
    AVFormatContext *fmt = NULL;
    if (argc < 3 || avformat_open_input(&fmt, argv[1], NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0)
        return 1;
    const int ai = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    g_out = fopen(argv[2], "wb");
    eng_pt_set_allowed(15);
    if (!eng_pt_begin(fmt->streams[ai]->codecpar->codec_id)) { fprintf(stderr, "not a passthrough codec\n"); return 2; }
    const long lead = ftell(g_out) / g_grain;
    AVPacket *pkt = av_packet_alloc();
    long packets = 0;
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == ai) {
            eng_pt_push(pkt->data, pkt->size);
            packets++;
            while (eng_pt_queued() > 0) g_grains += eng_pt_output(1) == 1;
        }
        av_packet_unref(pkt);
    }
    eng_pt_end();
    const double secs = g_grains * 256 / 48000.0;
    printf("%s: packets=%ld media_grains=%ld (%.2f s of clock) lead_in_nulls=%ld\n", eng_pt_name()[0] ? eng_pt_name() : argv[1],
           packets, g_grains, secs, lead);
    fclose(g_out);
    return 0;
}
