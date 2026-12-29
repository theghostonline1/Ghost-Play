#!/bin/sh
# Host tests for engine pieces that only matter on the console. Run from anywhere.
#   GP_APP=<app folder>   test_firmware.py also checks the helper of a finished build
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=${TMPDIR:-/tmp}/ghostplay-tests
mkdir -p "$out"
awk '/^int __wrap_pthread_create\(/,/^}/' "$src/gp_system.c" > "$out/wrap_src.inc"
[ -s "$out/wrap_src.inc" ] || { echo "__wrap_pthread_create not found in gp_system.c"; exit 1; }
cc -std=gnu11 -O0 -g -Wall -Wextra -Werror -I"$out" -o "$out/test_thread_stack" "$here/test_thread_stack.c" -lpthread
"$out/test_thread_stack"
awk '/^int gp_helper_ask\(/{on=1} /^const char \*gp_helper_problem\(/{last=1} on{print} on&&last&&/^}/{exit}' "$src/gp_system.c" > "$out/helper_src.inc"
grep -q gp_helper_problem "$out/helper_src.inc" || { echo "the helper's start not found in gp_system.c"; exit 1; }
cc -std=gnu11 -O0 -g -Wall -Wextra -Werror -I"$out" -I"$src" -o "$out/test_helper_start" "$here/test_helper_start.c" -lpthread
"$out/test_helper_start"
python3 "$here/test_firmware.py"
