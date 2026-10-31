#!/usr/bin/env bash
# libavformat with disc playback: the SDK's own FFmpeg 7.1 configuration (read back from its
# libavutil) plus the dvdvideo demuxer (libdvdnav/libdvdread, libdvdcss) and the bluray protocol
# (libbluray, libaacs). It replaces the SDK's libavformat in the title's link; the other FFmpeg
# libraries stay the SDK's, so the versions must match (59.39.100 / 61.7.100, FFmpeg 7.1.x).
# The disc libraries come first: scripts/build-disc-libs.sh.
#
#   PS5_PAYLOAD_SDK=$HOME/ps5sdk/opt/ps5-payload-sdk FFMPEG_SRC=/path/to/ffmpeg-7.1.1 scripts/build-avformat.sh
# -> third_party/ps5/lib/libavformat.a
set -euo pipefail
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${PS5_PAYLOAD_SDK:?set PS5_PAYLOAD_SDK}"
SRC="${FFMPEG_SRC:?set FFMPEG_SRC to an ffmpeg-7.1.x source tree}"
OUT="${HERE}/third_party/ps5"
BUILD="${HERE}/build-avformat"
HB="${SDK}/target/user/homebrew"
export LLVM_CONFIG="${LLVM_CONFIG:-/opt/homebrew/opt/llvm/bin/llvm-config}"
export PATH="${SDK}/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/bin:${PATH}"
command -v nasm >/dev/null || { echo "nasm is needed (brew install nasm)"; exit 1; }
[[ -f "${OUT}/lib/libdvdnav.a" && -f "${OUT}/lib/libbluray.a" ]] || { echo "run scripts/build-disc-libs.sh first"; exit 1; }

# The SDK build's configure line, as its libavutil records it.
SDK_CONF=$({ strings "${HB}/lib/libavutil.a" || true; } | grep -m1 -- "--enable-cross-compile" || true)
[[ -n "${SDK_CONF}" ]] || { echo "cannot read the SDK's FFmpeg configuration"; exit 1; }

mkdir -p "${BUILD}"
# pkg-config: the disc libraries from third_party/ps5, everything else from the SDK.
cat >"${BUILD}/pkg-config" <<EOF
#!/bin/sh
for a in "\$@"; do
  case "\$a" in dvdnav*|dvdread*|libbluray*|libaacs*|libudfread*|libdvdcss*|gpg-error*|libgcrypt*)
    PKG_CONFIG_LIBDIR="${OUT}/lib/pkgconfig" exec /opt/homebrew/bin/pkg-config "\$@" ;;
  esac
done
exec "${SDK}/bin/prospero-pkg-config" "\$@"
EOF
chmod +x "${BUILD}/pkg-config"

cd "${BUILD}"
eval "set -- ${SDK_CONF}"
"${SRC}/configure" "$@" --pkg-config="${BUILD}/pkg-config" --pkg-config-flags=--static --x86asmexe=nasm \
  --enable-gpl --enable-version3 --enable-libdvdnav --enable-libdvdread --enable-libbluray \
  --enable-demuxer=dvdvideo --enable-protocol=bluray >configure.out 2>&1 || { tail -20 configure.out; exit 1; }
grep -q "dvdvideo" configure.out || { echo "dvdvideo was not enabled"; exit 1; }
make -j"$(sysctl -n hw.ncpu)" libavformat/libavformat.a >make.out 2>&1 || { tail -30 make.out; exit 1; }
cp libavformat/libavformat.a "${OUT}/lib/libavformat.a"
echo "wrote ${OUT}/lib/libavformat.a"
