#!/usr/bin/env bash
# The SDK's FFmpeg 7.1 has no deinterlacers (its libavfilter carries format, scale, null and the
# audio basics). This builds libavfilter alone from the same release with bwdif, yadif, transpose and the flips, x86
# SIMD on, for the title's software decode path (eng_vdec_ffmpeg.c). It links against the SDK's
# libavutil, so the versions must match: libavfilter 10.4.100 / libavutil 59.39.100 (7.1, 7.1.1).
#
#   PS5_PAYLOAD_SDK=$HOME/ps5sdk/opt/ps5-payload-sdk FFMPEG_SRC=/path/to/ffmpeg-7.1.1 scripts/build-avfilter.sh
# -> third_party/ps5/lib/libavfilter.a
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK}"
SRC="${FFMPEG_SRC:?set FFMPEG_SRC to an ffmpeg-7.1.x source tree}"
OUT="${HERE}/third_party/ps5/lib"
BUILD="${HERE}/build-avfilter"
export LLVM_CONFIG="${LLVM_CONFIG:-/opt/homebrew/opt/llvm/bin/llvm-config}"
export PATH="${SDK}/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/bin:${PATH}"
command -v nasm >/dev/null || { echo "nasm is needed (brew install nasm)"; exit 1; }
grep -q "LIBAVFILTER_VERSION_MINOR   4" "${SRC}/libavfilter/version.h" || { echo "${SRC} is not FFmpeg 7.1"; exit 1; }

mkdir -p "${BUILD}" "${OUT}"
cd "${BUILD}"
P="${SDK}/bin/prospero-"
"${SRC}/configure" --prefix=/user/homebrew --enable-cross-compile --cross-prefix="${P}" --enable-static --disable-shared \
  --arch=x86_64 --target-os=freebsd --cc="${P}clang" --cxx="${P}clang++" --nm="${P}nm" --strip="${P}strip" \
  --ar="${P}ar" --ranlib="${P}ranlib" --pkg-config="${P}pkg-config" --x86asmexe=nasm \
  --disable-debug --disable-doc --disable-everything --disable-programs --disable-avdevice --disable-postproc \
  --disable-avformat --disable-avcodec --disable-swresample --disable-swscale --disable-network --disable-iconv \
  --disable-xlib --disable-sdl2 --disable-zlib --disable-bzlib --disable-lzma \
  --enable-filter=bwdif --enable-filter=yadif --enable-filter=transpose --enable-filter=hflip --enable-filter=vflip \
  --enable-filter=format --enable-filter=null >/dev/null
make -j"$(sysctl -n hw.ncpu)" libavfilter/libavfilter.a >/dev/null
cp libavfilter/libavfilter.a "${OUT}/libavfilter.a"
echo "wrote ${OUT}/libavfilter.a"
