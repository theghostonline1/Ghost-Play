#!/bin/bash
# Builds vfstest against Homebrew's libnfs/libssh2, the Mac libsmb2 in third_party/mac and the system curl/libxml2.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"; ENGINE="$(cd "$HERE/../.." && pwd)"; TP="$ENGINE/third_party/mac"
SDK="$(xcrun --show-sdk-path)"
clang++ -std=c++20 -O2 -DGP_HARNESS=1 -I"$ENGINE/ui" -I"$TP/include" -I/opt/homebrew/opt/libnfs/include \
  -I/opt/homebrew/opt/libssh2/include -I"$SDK/usr/include/libxml2" -Wno-deprecated-declarations \
  "$HERE/vfstest.cpp" "$ENGINE/ui/gp_vfs.cpp" -o "$HERE/vfstest" \
  "$TP/lib/libsmb2.a" -L/opt/homebrew/opt/libnfs/lib -lnfs -L/opt/homebrew/opt/libssh2/lib -lssh2 -lcurl -lxml2
