// The companion server: phone/PC remote and keyboard, links to play, subtitles to add, and a DLNA
// renderer for casting (gp_companion.cpp). The bridge's companion.* calls drive it.
#pragma once
#include <string>

bool gp_companion_start();
void gp_companion_stop();
std::string gp_companion_info();   // {"on","url","address","pin","qr","paired","error"}
std::string gp_companion_poll();   // the events since the last poll, as a JSON array
void gp_companion_set_title(const std::string &title);
