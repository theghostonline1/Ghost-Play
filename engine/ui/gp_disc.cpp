// Discs from files: a VIDEO_TS or BDMV folder (or the folder holding one) and .iso images.
// disc.info {path} reads the titles for the picker (libdvdread's IFOs, libbluray's playlists):
//   {"kind":"dvd"|"bluray","name","root","main":n,"titles":[{"n","seconds","chapters","angles","url"}],
//    "encrypted","locked","needsKeys"}
// "url" is what the player opens: dvdvideo:<root>#title=n or bluray:<root>#playlist=n (eng_stream_io.c).
// AACS keys are the viewer's own: /data/ghostplay/aacs/KEYDB.cfg (libaacs looks in XDG_CONFIG_HOME);
// libdvdcss keeps its CSS key cache in /data/ghostplay/dvdcss.
#include "gp_disc.h"

#include "cJSON.h"

#ifndef GP_HARNESS
extern "C" {
#include <dvdread/dvd_reader.h>
#include <dvdread/ifo_read.h>
#include <libbluray/bluray.h>
}
#endif

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

const char *const kData = "/data/ghostplay";

// Before any disc is touched (the player's FFmpeg readers included): where the keys live.
struct Env {
  Env() {
    setenv("XDG_CONFIG_HOME", kData, 0);
    setenv("DVDCSS_CACHE", "/data/ghostplay/dvdcss", 0);
  }
} g_env;

std::string quote(const std::string &s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    if (static_cast<unsigned char>(c) < 0x20) continue;
    o += c;
  }
  return o + "\"";
}

bool is_dir(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string parent(const std::string &p) {
  const size_t slash = p.find_last_of('/');
  return slash == std::string::npos || slash == 0 ? "/" : p.substr(0, slash);
}

std::string leaf(const std::string &p) {
  const size_t slash = p.find_last_of('/');
  return slash == std::string::npos ? p : p.substr(slash + 1);
}

std::string error(const std::string &why) { return "{\"error\":" + quote(why) + "}"; }

#ifndef GP_HARNESS
// BCD hh:mm:ss (the frame byte ignored) to seconds.
int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
int pgc_seconds(const dvd_time_t &t) { return bcd(t.hour) * 3600 + bcd(t.minute) * 60 + bcd(t.second); }

std::string dvd_info(const std::string &root) {
  dvd_reader_t *dvd = DVDOpen(root.c_str());
  if (!dvd) return "";
  ifo_handle_t *vmg = ifoOpen(dvd, 0);
  if (!vmg || !vmg->tt_srpt) {
    if (vmg) ifoClose(vmg);
    DVDClose(dvd);
    return "";
  }
  char volume[33] = {0};
  DVDUDFVolumeInfo(dvd, volume, sizeof volume, nullptr, 0);
  std::string titles;
  int main = 1, longest = -1;
  ifo_handle_t *vts = nullptr;
  int vts_nr = -1;
  for (int t = 0; t < vmg->tt_srpt->nr_of_srpts; t++) {
    const title_info_t &ti = vmg->tt_srpt->title[t];
    int seconds = 0;
    if (ti.title_set_nr != vts_nr) {
      if (vts) ifoClose(vts);
      vts = ifoOpen(dvd, ti.title_set_nr);
      vts_nr = ti.title_set_nr;
    }
    if (vts && vts->vts_ptt_srpt && vts->vts_pgcit && ti.vts_ttn >= 1 && ti.vts_ttn <= vts->vts_ptt_srpt->nr_of_srpts) {
      const ttu_t &ttu = vts->vts_ptt_srpt->title[ti.vts_ttn - 1];
      if (ttu.nr_of_ptts > 0) {
        const int pgcn = ttu.ptt[0].pgcn;
        if (pgcn >= 1 && pgcn <= vts->vts_pgcit->nr_of_pgci_srp && vts->vts_pgcit->pgci_srp[pgcn - 1].pgc)
          seconds = pgc_seconds(vts->vts_pgcit->pgci_srp[pgcn - 1].pgc->playback_time);
      }
    }
    if (seconds > longest) {
      longest = seconds;
      main = t + 1;
    }
    char row[512];
    std::snprintf(row, sizeof row, "%s{\"n\":%d,\"seconds\":%d,\"chapters\":%d,\"angles\":%d,\"url\":", titles.empty() ? "" : ",",
                  t + 1, seconds, ti.nr_of_ptts, ti.nr_of_angles);
    titles += row + quote("dvdvideo:" + root + "#title=" + std::to_string(t + 1)) + "}";
  }
  if (vts) ifoClose(vts);
  ifoClose(vmg);
  DVDClose(dvd);
  return "{\"kind\":\"dvd\",\"name\":" + quote(volume[0] ? volume : leaf(root)) + ",\"root\":" + quote(root) +
         ",\"main\":" + std::to_string(main) + ",\"titles\":[" + titles + "],\"encrypted\":false,\"locked\":false}";
}

std::string bluray_info(const std::string &root) {
  BLURAY *bd = bd_open(root.c_str(), nullptr);
  if (!bd) return "";
  const BLURAY_DISC_INFO *di = bd_get_disc_info(bd);
  if (!di || !di->bluray_detected) {
    bd_close(bd);
    return "";
  }
  const bool encrypted = di->aacs_detected;
  const bool locked = encrypted && !di->aacs_handled;
  std::string name = di->disc_name ? di->disc_name : "";
  if (name.empty() && di->udf_volume_id) name = di->udf_volume_id;
  if (name.empty()) name = leaf(root);
  std::string titles;
  int main = -1;
  if (!locked) {
    // The relevant titles (no repeats, no very short clips), longest first is the main feature.
    const uint32_t n = bd_get_titles(bd, TITLES_RELEVANT, 120);
    const int main_index = bd_get_main_title(bd);
    for (uint32_t i = 0; i < n; i++) {
      BLURAY_TITLE_INFO *ti = bd_get_title_info(bd, i, 0);
      if (!ti) continue;
      if (static_cast<int>(i) == main_index) main = static_cast<int>(ti->playlist);
      char row[512];
      std::snprintf(row, sizeof row, "%s{\"n\":%u,\"seconds\":%d,\"chapters\":%u,\"angles\":%u,\"url\":", titles.empty() ? "" : ",",
                    ti->playlist, static_cast<int>(ti->duration / 90000), ti->chapter_count, ti->angle_count);
      titles += row + quote("bluray:" + root + "#playlist=" + std::to_string(ti->playlist)) + "}";
      bd_free_title_info(ti);
    }
  }
  bd_close(bd);
  return "{\"kind\":\"bluray\",\"name\":" + quote(name) + ",\"root\":" + quote(root) + ",\"main\":" + std::to_string(main) +
         ",\"titles\":[" + titles + "],\"encrypted\":" + (encrypted ? "true" : "false") +
         ",\"locked\":" + (locked ? "true" : "false") + ",\"keys\":" + quote(std::string(kData) + "/aacs/KEYDB.cfg") + "}";
}
#endif

} // namespace

std::string gp_disc_call(const std::string &name, const cJSON *args) {
  if (name != "disc.info") return error("unknown disc call");
  const cJSON *p = cJSON_GetObjectItemCaseSensitive(args, "path");
  if (!cJSON_IsString(p) || !*p->valuestring) return error("no disc");
  std::string path = p->valuestring;
  while (path.size() > 1 && path.back() == '/') path.pop_back();
  // The disc's root: the folder holding BDMV or VIDEO_TS (given either one), or the image.
  if (leaf(path) == "BDMV" || leaf(path) == "VIDEO_TS") path = parent(path);
#ifdef GP_HARNESS
  (void)is_dir;
  return error("discs play on the console");
#else
  const bool image = !is_dir(path);
  std::string out;
  if (image || is_dir(path + "/BDMV")) out = bluray_info(path);
  if (out.empty() && (image || is_dir(path + "/VIDEO_TS"))) out = dvd_info(path);
  return out.empty() ? error("This is not a DVD or Blu-ray this player can read") : out;
#endif
}
