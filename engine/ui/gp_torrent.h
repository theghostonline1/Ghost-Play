// Ghost Play's torrent engine (gp_torrent.cpp): plays a torrent while it downloads. Pieces are
// fetched in the order the player reads them, from peers (trackers, DHT, peer exchange) and web
// seeds, into a bounded rolling cache on disk.
//
// Service calls: torrent.add {magnet | url | path} -> {id, name, files}, torrent.status {id},
// torrent.list, torrent.remove {id}, torrent.settings {dir, cacheMB, seed, maxPeers}.
// The player reads a file as torrent://<info hash>/<file index> through gp_vfs.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct cJSON;
std::string gp_torrent_call(const std::string &name, const cJSON *args);

struct gp_torrent_reader;
gp_torrent_reader *gp_torrent_open(const char *url, std::string &error);
int64_t gp_torrent_read(gp_torrent_reader *r, int64_t offset, void *buffer, size_t size);
int64_t gp_torrent_size(gp_torrent_reader *r);
void gp_torrent_close(gp_torrent_reader *r);
