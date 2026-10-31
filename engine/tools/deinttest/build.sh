#!/usr/bin/env bash
# Mac check of the software decoder's deinterlacing (bwdif) against Homebrew FFmpeg:
#   tools/deinttest/build.sh && build-harness/deint_test clip.ts <0 off|1 auto|2 always>
# An interlaced clip: ffmpeg -f lavfi -i testsrc2=size=720x576:rate=50 -t 2 -vf interlace=scan=tff \
#   -flags +ildct+ilme -c:v mpeg2video -top 1 -field_order tt i.ts   (expect 2x frames, rising pts)
set -euo pipefail
E="$(cd "$(dirname "$0")/../.." && pwd)"
F=/opt/homebrew/opt/ffmpeg
mkdir -p "${E}/build-harness"
clang -O1 -w -DGHOST_PLAY=1 -I"${E}/engine/media/include" -I"${E}/engine/media/src" -I"${E}/engine/pp/include" \
  -I"${F}/include" "${E}/tools/deinttest/deint_test.c" "${E}/engine/media/src/eng_vdec_ffmpeg.c" \
  -L"${F}/lib" -lavformat -lavcodec -lavfilter -lavutil -o "${E}/build-harness/deint_test"
