#!/bin/bash
# Builds svctest: every service source in ui/ against the Mac's libraries (see tools/vfstest).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; ENGINE="$(cd "$HERE/../.." && pwd)"; TP="$ENGINE/third_party/mac"
SDK="$(xcrun --show-sdk-path)"
SRC=("$HERE/svctest.cpp" "$ENGINE"/ui/gp_services.cpp "$ENGINE"/ui/gp_vfs.cpp "$ENGINE"/ui/gp_iptv.cpp)
[[ -f "$ENGINE/ui/gp_torrent.cpp" ]] && SRC+=("$ENGINE/ui/gp_torrent.cpp")
SRC+=("$ENGINE/ui/gp_thumbs.cpp" "$ENGINE/ui/gp_disc.cpp")
clang -c -O2 -w "$ENGINE/engine/addons/src/cJSON.c" -I"$ENGINE/engine/addons/include" -o "$HERE/cJSON.o"
clang -c -O2 -w "$TP/src/dht/dht.c" -I"$TP/src/dht" -o "$HERE/dht.o"
mkdir -p "$HERE/include/dht" && cp "$TP/src/dht/dht.h" "$HERE/include/dht/"
clang++ -std=c++20 -O2 -g -DGP_HARNESS=1 -I"$ENGINE/ui" -I"$ENGINE/engine/addons/include" -I"$TP/include" \
  -I/opt/homebrew/opt/libnfs/include -I/opt/homebrew/opt/libssh2/include -I"$SDK/usr/include/libxml2" \
  -I"$HERE/include" -I/opt/homebrew/opt/openssl@3/include -I/opt/homebrew/opt/ffmpeg/include -I/opt/homebrew/opt/jpeg-turbo/include \
  -I/opt/homebrew/opt/libmicrohttpd/include \
  -Wno-deprecated-declarations "${SRC[@]}" "$HERE/cJSON.o" "$HERE/dht.o" -o "$HERE/svctest" $EXTRA_FLAGS \
  "$TP/lib/libsmb2.a" -L/opt/homebrew/opt/libnfs/lib -lnfs -L/opt/homebrew/opt/libssh2/lib -lssh2 -lcurl -lxml2 -L/opt/homebrew/opt/openssl@3/lib -lcrypto \
  -L/opt/homebrew/opt/ffmpeg/lib -lavformat -lavcodec -lswscale -lavutil -L/opt/homebrew/opt/jpeg-turbo/lib -ljpeg \
  -L/opt/homebrew/opt/libmicrohttpd/lib -lmicrohttpd $EXTRA_LIBS
