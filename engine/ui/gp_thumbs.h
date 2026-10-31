// Seek-bar previews: thumb.at {url, seconds, width} -> {"uri": "http://127.0.0.1:7962/t/<n>.jpg"},
// thumb.close forgets the open file (gp_thumbs.cpp). Worker-thread service calls (gp_services.h).
#pragma once
#include <string>

struct cJSON;

std::string gp_thumbs_call(const std::string &name, const cJSON *args);

// A picture already encoded (JPEG or PNG: album art) served the same way; its address, or "".
std::string gp_thumbs_put(const void *data, size_t size);
