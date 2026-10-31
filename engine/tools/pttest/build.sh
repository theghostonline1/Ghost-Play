#!/usr/bin/env bash
# Mac check of the HDMI bitstream packing (eng_passthrough.c); see pt_test.c.
set -euo pipefail
E="$(cd "$(dirname "$0")/../.." && pwd)"
F=/opt/homebrew/opt/ffmpeg
mkdir -p "${E}/build-harness"
clang -O1 -w -DPT_TEST=1 -I"${E}/engine/media/include" -I"${F}/include" "${E}/tools/pttest/pt_test.c" \
  "${E}/engine/media/src/eng_passthrough.c" -L"${F}/lib" -lavformat -lavcodec -lavutil -o "${E}/build-harness/pt_test"
