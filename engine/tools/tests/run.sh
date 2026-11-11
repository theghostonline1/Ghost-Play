#!/bin/sh
# Host tests for engine pieces that only matter on the console. Run from anywhere.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
out=${TMPDIR:-/tmp}/ghostplay-tests
mkdir -p "$out"
awk '/^int __wrap_pthread_create\(/,/^}/' "$src/gp_system.c" > "$out/wrap_src.inc"
[ -s "$out/wrap_src.inc" ] || { echo "__wrap_pthread_create not found in gp_system.c"; exit 1; }
cc -std=gnu11 -O0 -g -Wall -Wextra -Werror -I"$out" -o "$out/test_thread_stack" "$here/test_thread_stack.c" -lpthread
"$out/test_thread_stack"
