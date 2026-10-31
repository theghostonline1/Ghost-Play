/* Feeds an interlaced file through eng_vdec (software path + bwdif) and checks the output
 * doubles the frame count with rising timestamps. */
#include "eng_vdec.h"
#include <libavformat/avformat.h>
#include <stdio.h>
/* No sceVideodec2 here. */
int eng_vdec_native_probe(void) { return 0; }
void eng_vdec_native_prefer_nv12(int on) { (void)on; }
int eng_vdec_native_supports(int a) { return 0; }
void *eng_vdec_native_open(const void *p) { return 0; }
void eng_vdec_native_close(void *n) {}
void eng_vdec_native_flush(void *n) {}
int eng_vdec_native_send(void *n, const void *d, int s, long long p) { return -1; }
int eng_vdec_native_receive(void *n, void *o) { return -1; }
int main(int argc, char **argv)
{
    AVFormatContext *fmt = NULL;
    if (avformat_open_input(&fmt, argv[1], NULL, NULL) < 0 || avformat_find_stream_info(fmt, NULL) < 0) return 1;
    int vi = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    AVStream *st = fmt->streams[vi];
    eng_vdec_set_deinterlace(atoi(argv[2]));
    eng_vdec_open_params p = {0};
    p.backend = ENG_VDEC_BACKEND_FFMPEG; p.codec_id = st->codecpar->codec_id;
    p.width = st->codecpar->width; p.height = st->codecpar->height; p.avctx_params = st->codecpar;
    p.thread_count = ENG_VDEC_KEEP; p.thread_type = ENG_VDEC_KEEP; p.skip_loop_filter = p.skip_frame = p.skip_idct = ENG_VDEC_KEEP;
    eng_vdec *v = eng_vdec_open(&p, NULL);
    if (!v) return 2;
    AVPacket *pkt = av_packet_alloc();
    int in = 0, out = 0, bad = 0; long long last = -1;
    pp_frame f;
    for (int eof = 0; !eof;) {
        if (av_read_frame(fmt, pkt) < 0) { eof = 1; eng_vdec_send(v, NULL, 0, INT64_MIN); }
        else if (pkt->stream_index != vi) { av_packet_unref(pkt); continue; }
        else {
            long long us = av_rescale_q(pkt->pts, st->time_base, (AVRational){1, 1000000});
            while (eng_vdec_send(v, pkt->data, pkt->size, us) > 0)
                while (eng_vdec_receive(v, &f) == 1) { out++; if (f.pts_us <= last) bad++; last = f.pts_us; }
            in++;
            av_packet_unref(pkt);
        }
        int r;
        while ((r = eng_vdec_receive(v, &f)) == 1) { out++; if (f.pts_us <= last) bad++; last = f.pts_us; }
    }
    printf("packets=%d frames=%d non_rising_pts=%d last_pts_us=%lld size=%dx%d\n", in, out, bad, last, (int)f.width, (int)f.height);
    eng_vdec_close(v);
    return 0;
}
