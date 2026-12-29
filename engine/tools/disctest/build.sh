#!/bin/bash
# Builds build-disctest/disctest.elf, a payload running ui/gp_drive.c on the console (see disctest.c).
set -euo pipefail
ENGINE="$(cd "$(dirname "$0")/../.." && pwd)"
# GP_HELPER_SDK: a payload only starts on the firmwares its SDK knows (scripts/build.sh).
PS5_PAYLOAD_SDK="${GP_HELPER_SDK:-${PS5_PAYLOAD_SDK:-$HOME/ps5sdk/opt/ps5-payload-sdk}}"
export PS5_PAYLOAD_SDK PATH="/opt/homebrew/opt/llvm/bin:${PATH}"
mkdir -p "${ENGINE}/build-disctest"
"${PS5_PAYLOAD_SDK}/bin/prospero-clang" -O2 -Wall -DGP_DRIVE_TEST -I"${ENGINE}/ui" -o "${ENGINE}/build-disctest/disctest.elf" \
    "${ENGINE}/tools/disctest/disctest.c" "${ENGINE}/ui/gp_drive.c" -lkernel_sys -lpthread
python3 -I "${ENGINE}/tools/payload_firmware.py" "${ENGINE}/build-disctest/disctest.elf"
echo "${ENGINE}/build-disctest/disctest.elf"
