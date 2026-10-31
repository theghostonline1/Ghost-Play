// Ghost Play's slow services (network file systems, IPTV, torrents, ...), run on the bridge's
// worker threads through __ghost.start / __ghost.poll so the interface never waits on the network.
#pragma once
#include <string>

struct cJSON;

// The reply (JSON text) to a service call, or an {"error": ...} object; safe on any thread.
std::string gp_service_call(const std::string &name, const cJSON *args);
// 1 when `name` is a service call (and so must not run on the render thread).
bool gp_service_known(const std::string &name);
