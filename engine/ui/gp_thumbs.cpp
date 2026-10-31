// Seek-bar previews (thumb.at, a worker service): the frame at the keyframe at or before a time,
// as a small JPEG the interface shows from http://127.0.0.1:7962/t/<n>.jpg. A second, software
// decoder of its own reads the file while playback is parked for the scrub; the file stays open
// between requests, so dragging along one title seeks without reopening it. Pictures live in
// memory (the last few dozen) and the server answers the console itself only.
#include "gp_thumbs.h"

#include "cJSON.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#ifndef GP_HARNESS
#include "eng_stream_io.h"
#endif
}
#include <stdio.h>   // jpeglib.h needs FILE
#include <jpeglib.h>
#include <microhttpd.h>

#include <arpa/inet.h>
#include <netinet/in.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr int kPort = 7962;
constexpr size_t kKeep = 48;

std::mutex g_decode;              // one preview at a time: they share the open file
std::mutex g_store;
std::deque<std::pair<unsigned, std::vector<unsigned char>>> g_pics;
unsigned g_next = 1;
MHD_Daemon *g_server;

struct Open {
  std::string url;
  AVFormatContext *fmt = nullptr;
  AVCodecContext *dec = nullptr;
  int stream = -1;
#ifndef GP_HARNESS
  eng_stream_io_ctx_t *io = nullptr;
#endif
} g_open;

std::string error(const std::string &why) { return "{\"error\":\"" + why + "\"}"; }

void close_file() {
  avcodec_free_context(&g_open.dec);
  if (g_open.fmt) avformat_close_input(&g_open.fmt);
#ifndef GP_HARNESS
  if (g_open.io) eng_stream_io_close(g_open.io);   // its custom reader, after the format context
#endif
  g_open = Open();
}

bool open_file(const std::string &url, std::string &why) {
  if (g_open.fmt && g_open.url == url) return true;
  close_file();
  // Files and HTTP through FFmpeg itself (one connection is plenty for a preview); shares and
  // servers (smb://, nfs://, sftp://, ...) through the player's own readers.
  const bool plain = url[0] == '/' || url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0;
#ifndef GP_HARNESS
  if (!plain) {
    if (eng_stream_io_open(url.c_str(), &g_open.fmt, nullptr, &g_open.io) < 0 || !g_open.fmt) { why = "could not open"; return false; }
  } else
#endif
  if (avformat_open_input(&g_open.fmt, url.c_str(), nullptr, nullptr) < 0) { why = plain ? "could not open" : "not on this build"; return false; }
  if (avformat_find_stream_info(g_open.fmt, nullptr) < 0) { close_file(); why = "unreadable"; return false; }
  const AVCodec *codec = nullptr;
  g_open.stream = av_find_best_stream(g_open.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
  if (g_open.stream < 0 || !codec) { close_file(); why = "no picture"; return false; }
  g_open.dec = avcodec_alloc_context3(codec);
  avcodec_parameters_to_context(g_open.dec, g_open.fmt->streams[g_open.stream]->codecpar);
  g_open.dec->thread_count = 2;
  g_open.dec->skip_loop_filter = AVDISCARD_ALL;   // a postage stamp: speed over finish
  if (avcodec_open2(g_open.dec, codec, nullptr) < 0) { close_file(); why = "no decoder"; return false; }
  for (unsigned i = 0; i < g_open.fmt->nb_streams; i++)
    if (static_cast<int>(i) != g_open.stream) g_open.fmt->streams[i]->discard = AVDISCARD_ALL;
  g_open.url = url;
  return true;
}

// The first picture at or after the keyframe before `seconds`.
AVFrame *frame_at(double seconds) {
  AVStream *st = g_open.fmt->streams[g_open.stream];
  const int64_t ts = av_rescale_q(static_cast<int64_t>(seconds * AV_TIME_BASE), AV_TIME_BASE_Q, st->time_base) +
                     (st->start_time != AV_NOPTS_VALUE ? st->start_time : 0);
  if (av_seek_frame(g_open.fmt, g_open.stream, ts, AVSEEK_FLAG_BACKWARD) < 0) return nullptr;
  avcodec_flush_buffers(g_open.dec);
  AVPacket *pkt = av_packet_alloc();
  AVFrame *frame = av_frame_alloc();
  bool got = false;
  for (int reads = 0; !got && reads < 600 && av_read_frame(g_open.fmt, pkt) >= 0; reads++) {
    if (pkt->stream_index == g_open.stream && avcodec_send_packet(g_open.dec, pkt) >= 0)
      got = avcodec_receive_frame(g_open.dec, frame) >= 0;
    av_packet_unref(pkt);
  }
  av_packet_free(&pkt);
  if (!got) av_frame_free(&frame);
  return frame;
}

bool to_jpeg(const AVFrame *f, int width, std::vector<unsigned char> &out) {
  const double sar = f->sample_aspect_ratio.num > 0 ? av_q2d(f->sample_aspect_ratio) : 1.0;
  const int w = width & ~1;
  const int h = std::max(2, static_cast<int>(w * f->height / (f->width * sar)) & ~1);
  SwsContext *sws = sws_getContext(f->width, f->height, static_cast<AVPixelFormat>(f->format), w, h, AV_PIX_FMT_RGB24,
                                   SWS_BILINEAR, nullptr, nullptr, nullptr);
  if (!sws) return false;
  std::vector<unsigned char> rgb(static_cast<size_t>(w) * h * 3);
  uint8_t *dst[4] = {rgb.data(), nullptr, nullptr, nullptr};
  int pitch[4] = {w * 3, 0, 0, 0};
  sws_scale(sws, f->data, f->linesize, 0, f->height, dst, pitch);
  sws_freeContext(sws);
  if (f->color_trc == AVCOL_TRC_SMPTE2084 || f->color_trc == AVCOL_TRC_ARIB_STD_B67) {
    // HDR as SDR: PQ (HLG treated alike) to nits, a Reinhard roll-off to a 100-nit white, gamma 2.2.
    static unsigned char lut[256];
    static bool made = false;
    if (!made) {
      for (int i = 0; i < 256; i++) {
        const double e = std::pow(i / 255.0, 1 / 78.84375);
        const double nits = 10000 * std::pow(std::max(e - 0.8359375, 0.0) / (18.8515625 - 18.6875 * e), 1 / 0.1593017578125);
        const double x = nits / 100.0, y = x * (1 + x / 16.0) / (1 + x);
        lut[i] = static_cast<unsigned char>(std::min(255.0, 255.0 * std::pow(std::min(y, 1.0), 1 / 2.2) + 0.5));
      }
      made = true;
    }
    for (unsigned char &v : rgb) v = lut[v];
  }

  jpeg_compress_struct c;
  jpeg_error_mgr err;
  c.err = jpeg_std_error(&err);
  jpeg_create_compress(&c);
  unsigned char *mem = nullptr;
  unsigned long size = 0;
  jpeg_mem_dest(&c, &mem, &size);
  c.image_width = w;
  c.image_height = h;
  c.input_components = 3;
  c.in_color_space = JCS_RGB;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, 72, TRUE);
  jpeg_start_compress(&c, TRUE);
  while (c.next_scanline < c.image_height) {
    JSAMPROW row = rgb.data() + static_cast<size_t>(c.next_scanline) * w * 3;
    jpeg_write_scanlines(&c, &row, 1);
  }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  out.assign(mem, mem + size);
  free(mem);
  return true;
}

MHD_Result serve(void *, MHD_Connection *c, const char *url, const char *, const char *, const char *, size_t *, void **) {
  unsigned id = 0;
  std::vector<unsigned char> body;
  if (std::sscanf(url, "/t/%u.jpg", &id) == 1) {
    std::lock_guard<std::mutex> lock(g_store);
    for (const auto &p : g_pics)
      if (p.first == id) body = p.second;
  }
  MHD_Response *r = MHD_create_response_from_buffer(body.size(), body.data(), MHD_RESPMEM_MUST_COPY);
  const bool png = body.size() > 4 && body[0] == 0x89 && body[1] == 'P';
  MHD_add_response_header(r, "Content-Type", png ? "image/png" : "image/jpeg");
  MHD_add_response_header(r, "Cache-Control", "no-store");
  const MHD_Result ok = MHD_queue_response(c, body.empty() ? 404 : 200, r);
  MHD_destroy_response(r);
  return ok;
}

bool serving() {
  std::lock_guard<std::mutex> lock(g_store);
  if (g_server) return true;
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_port = htons(kPort);
  at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  g_server = MHD_start_daemon(MHD_USE_INTERNAL_POLLING_THREAD, kPort, nullptr, nullptr, &serve, nullptr,
                              MHD_OPTION_SOCK_ADDR, &at, MHD_OPTION_THREAD_STACK_SIZE, static_cast<size_t>(128 * 1024),
                              MHD_OPTION_END);
  return g_server != nullptr;
}

double num(const cJSON *args, const char *key, double fallback) {
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(args, key);
  return cJSON_IsNumber(v) ? v->valuedouble : fallback;
}

} // namespace

std::string gp_thumbs_put(const void *data, size_t size) {
  if (!data || !size || !serving()) return "";
  std::lock_guard<std::mutex> lock(g_store);
  const unsigned id = g_next++;
  g_pics.emplace_back(id, std::vector<unsigned char>(static_cast<const unsigned char *>(data),
                                                     static_cast<const unsigned char *>(data) + size));
  while (g_pics.size() > kKeep) g_pics.pop_front();
  return "http://127.0.0.1:" + std::to_string(kPort) + "/t/" + std::to_string(id) + ".jpg";
}

std::string gp_thumbs_call(const std::string &name, const cJSON *args) {
  if (name == "thumb.close") {
    std::lock_guard<std::mutex> lock(g_decode);
    close_file();
    return "{}";
  }
  const cJSON *u = cJSON_GetObjectItemCaseSensitive(args, "url");
  if (!cJSON_IsString(u) || !*u->valuestring) return error("no file");
  if (!serving()) return error("the preview server could not start");
  std::vector<unsigned char> jpeg;
  {
    std::lock_guard<std::mutex> lock(g_decode);
    std::string why;
    if (!open_file(u->valuestring, why)) return error(why);
    AVFrame *f = frame_at(num(args, "seconds", 0));
    if (!f) return error("no picture there");
    const bool ok = to_jpeg(f, static_cast<int>(num(args, "width", 320)), jpeg);
    av_frame_free(&f);
    if (!ok) return error("could not scale");
  }
  std::lock_guard<std::mutex> lock(g_store);
  const unsigned id = g_next++;
  g_pics.emplace_back(id, std::move(jpeg));
  while (g_pics.size() > kKeep) g_pics.pop_front();
  return "{\"uri\":\"http://127.0.0.1:" + std::to_string(kPort) + "/t/" + std::to_string(id) + ".jpg\"}";
}
