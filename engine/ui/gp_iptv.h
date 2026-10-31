// IPTV playlists and XMLTV guides (gp_iptv.cpp), behind the iptv.* and epg.* service calls.
#pragma once
#include <string>

struct cJSON;
std::string gp_iptv_call(const std::string &name, const cJSON *args);
