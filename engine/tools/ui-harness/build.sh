#!/bin/bash
# Build the desktop harness of the interface host (harness.cpp) against PS5 React's desktop runtime
# (from its last preview build of app/ghost-play), and run it:
#   tools/ui-harness/build.sh [steps...]   e.g. down confirm wait:30 shot:home
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ENGINE="$(cd "${HERE}/../.." && pwd)"
REACT="${PS5_REACT:-$HOME/Developer/gc/ps5-react}"
BUILD="${REACT}/.build/ghost-play"
DESK="${BUILD}/desktop"
DEPS="${REACT}/.deps"
OUT="${GP_HARNESS_OUT:-${ENGINE}/build-harness}"
mkdir -p "${OUT}/obj" "${OUT}/shots"
DEFINES=$(grep "^C_DEFINES" "${DESK}/runtime/bridge/engine/CMakeFiles/embedded-react.dir/flags.make" | cut -d= -f2-)
TP="${ENGINE}/third_party/mac"; MSDK="$(xcrun --show-sdk-path)"
INC=(-I/opt/homebrew/opt/ffmpeg/include -I/opt/homebrew/opt/jpeg-turbo/include -I"${ENGINE}/src" -I"${ENGINE}/engine/media/include" -I/opt/homebrew/opt/libmicrohttpd/include -I"${TP}/include" -I"${ENGINE}/tools/svctest/include" -I/opt/homebrew/opt/openssl@3/include -I/opt/homebrew/opt/libnfs/include -I/opt/homebrew/opt/libssh2/include -I"${MSDK}/usr/include/libxml2"
     -I"${ENGINE}/ui" -I"${REACT}/native/shared" -I"${BUILD}/generated" -I"${DEPS}/stbImage" -I"${DEPS}/platform/src"
     -I"${DEPS}/embeddedReact/engine/include"
     -I"${DEPS}/embeddedReact/bridges/quickjs" -I"${DEPS}/quickjsSource" -I"${ENGINE}/engine/addons/include" -I"${ENGINE}/engine/include")
# Only what changed (its own file, a header it reads, or this script), four at a time.
fresh() {
    local d="${1%.o}.d" f
    [[ -f "$1" && -f "${d}" && "$1" -nt "$2" && "$1" -nt "${BASH_SOURCE[0]}" ]] || return 1
    for f in $(sed -e 's/^[^:]*://' -e 's/\\$//' "${d}"); do [[ "$1" -nt "${f}" ]] || return 1; done
}
pids=()
finish() { local p; for p in ${pids[@]+"${pids[@]}"}; do wait "${p}" || exit 1; done; pids=(); }
run4() { if [[ ${#pids[@]} -ge 4 ]]; then finish; fi; "$@" & pids+=($!); }
objs=()
for src in "${HERE}/harness.cpp" "${HERE}/mac_shims.cpp" "${ENGINE}/ui/gp_bridge.cpp" "${ENGINE}/ui/gp_ui_platform.cpp" \
           "${ENGINE}/ui/gp_net_platform.cpp" "${REACT}/native/shared/host_api.cpp" "${REACT}/native/shared/js_heap.cpp" \
           "${REACT}/native/shared/network.cpp" "${REACT}/native/shared/network_api.cpp" \
           "${REACT}/native/shared/image_loader.cpp" "${REACT}/native/shared/image_api.cpp" \
           "${REACT}/native/shared/sound_api.cpp" "${DEPS}/platform/src/audio/mixer.cpp" \
           "${ENGINE}/ui/gp_services.cpp" "${ENGINE}/ui/gp_vfs.cpp" "${ENGINE}/ui/gp_iptv.cpp" "${ENGINE}/ui/gp_torrent.cpp" "${ENGINE}/ui/gp_companion.cpp" "${ENGINE}/ui/gp_thumbs.cpp" "${ENGINE}/ui/gp_disc.cpp" "${ENGINE}/ui/gp_report.cpp"; do
    o="${OUT}/obj/$(basename "${src}").o"
    fresh "${o}" "${src}" || run4 clang++ -MMD -std=c++20 -O2 -w -DGP_HARNESS=1 -DGP_HARNESS_FONTS="\"${BUILD}/generated/fonts\"" ${DEFINES} "${INC[@]}" -c "${src}" -o "${o}"
    objs+=("${o}")
done
for src in "${ENGINE}/ui/gp_ui_backend.c" "${ENGINE}/ui/gp_drive.c" "${BUILD}/generated/assets.generated.c" "${BUILD}/generated/sounds.generated.c" "${TP}/src/dht/dht.c" "${ENGINE}/src/qrcodegen.c" "${ENGINE}/engine/media/src/eng_audio_fx.c" \
           "${ENGINE}/engine/addons/src/cJSON.c" "${ENGINE}/engine/src/eng_boot_log.c" "${ENGINE}/engine/src/eng_log_private.c"; do
    o="${OUT}/obj/$(basename "${src}").o"
    fresh "${o}" "${src}" || run4 clang -MMD -std=c11 -O2 -w -DENG_APP_MODULE=1 -DENG_LOG_DIR='"/tmp/ghostplay-harness"' ${DEFINES} "${INC[@]}" -c "${src}" -o "${o}"
    objs+=("${o}")
done
# The text shaper (CJK, Arabic, Indic) on PS5 React's HarfBuzz and SheenBidi, built once.
HB="${DEPS}/harfbuzz-14.6.0/src"; SB="${DEPS}/SheenBidi-3.0.0"
for src in "${HB}/harfbuzz.cc" "${HB}/hb-raster-draw.cc" "${HB}/hb-raster-image.cc" "${SB}/Source/SheenBidi.c" \
           "${REACT}/native/shared/text_shaper.cpp"; do
    o="${OUT}/obj/t-$(basename "${src}").o"
    if [[ ! -f "${o}" || "${src}" -nt "${o}" ]]; then
        case "${src}" in
            *.c) clang -std=c11 -O2 -w -DSB_CONFIG_UNITY -I"${SB}/Headers" -I"${SB}/Source" -c "${src}" -o "${o}" ;;
            *) clang++ -std=c++20 -O2 -w -DHB_TINY -DHB_HAS_RASTER ${DEFINES} "${INC[@]}" -I"${HB}" -I"${SB}/Headers" \
                   -I"${DEPS}/embeddedReact/backends/software" -I"${DEPS}/embeddedReact/engine/text" -c "${src}" -o "${o}" ;;
        esac
    fi
    objs+=("${o}")
done
finish
clang++ -o "${OUT}/harness" "${objs[@]}" "${DESK}/runtime/bridge/liber-bridge-quickjs.a" \
    "${DESK}/runtime/bridge/engine/libembedded-react.a" "${DESK}/_deps/quickjs-build/libqjs.a" "${TP}/lib/libsmb2.a" \
    -L/opt/homebrew/opt/libnfs/lib -lnfs -L/opt/homebrew/opt/libssh2/lib -lssh2 -lxml2 -lcurl -L/opt/homebrew/opt/openssl@3/lib -lcrypto -L/opt/homebrew/opt/libmicrohttpd/lib -lmicrohttpd -L/opt/homebrew/opt/ffmpeg/lib -lavformat -lavcodec -lswscale -lavutil -L/opt/homebrew/opt/jpeg-turbo/lib -ljpeg -lm
if [[ $# -gt 0 ]]; then
    GP_HARNESS_ROOT="${GP_HARNESS_ROOT:-$(cd "${ENGINE}/../media" && pwd)}" "${OUT}/harness" "${BUILD}/generated/app.bundle.js" "${OUT}/shots" "$@"
fi
