#!/bin/sh
# Host tests for engine pieces that only matter on the console. Run from anywhere; the parts share nothing, so they
# run at the same time and each one's words come out together.
#   GP_APP=<app folder>   test_firmware.py also checks the helper of a finished build
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../../src
eng=$here/../../engine
ui=$here/../../ui
helper=$here/../../../helper/ghostplay-helper.c
out=${TMPDIR:-/tmp}/ghostplay-tests
mkdir -p "$out"
build() { cc -std=gnu11 -g -Wall -Wextra -Werror -I"$out" "$@" -lpthread; }

threads() {
    awk '/^int __wrap_pthread_create\(/,/^}/' "$src/gp_system.c" > "$out/wrap_src.inc"
    [ -s "$out/wrap_src.inc" ] || { echo "__wrap_pthread_create not found in gp_system.c"; return 1; }
    build -O0 -o "$out/test_thread_stack" "$here/test_thread_stack.c" && "$out/test_thread_stack"
}

helper_start() {
    awk '/^int gp_helper_ask\(/{on=1} /^const char \*gp_helper_problem\(/{last=1} on{print} on&&last&&/^}/{exit}' "$src/gp_system.c" > "$out/helper_src.inc"
    grep -q gp_helper_problem "$out/helper_src.inc" || { echo "the helper's start not found in gp_system.c"; return 1; }
    build -O0 -I"$src" -o "$out/test_helper_start" "$here/test_helper_start.c" && "$out/test_helper_start"
}

helper_log() {
    awk '/^static char s_log\[/{on=1} on{print} on&&/^}/{exit}' "$helper" > "$out/helper_log.inc"
    grep -q 'static void keep' "$out/helper_log.inc" || { echo "keep() not found in ghostplay-helper.c"; return 1; }
    build -O0 -o "$out/test_helper_log" "$here/test_helper_log.c" && "$out/test_helper_log"
}

# The log and the crash line: the engine's own sources, with the log in a folder here.
log() {
    rm -rf "$out/log"
    build -O1 -Wno-unused-parameter -DENG_APP_MODULE=1 -DENG_LOG_DIR="\"$out/log\"" -DENG_LOG_ROLL=65536 -I"$eng/include" -I"$ui" \
        -o "$out/test_log" "$here/test_log.c" "$eng/src/eng_boot_log.c" "$eng/src/eng_log_private.c" "$ui/gp_crash_line.c" || return 1
    "$out/test_log" > "$out/test_log.txt" || { tail -5 "$out/test_log.txt"; return 1; }
    tail -1 "$out/test_log.txt"
    for how in crash:2000 early:100; do
        if (exec 2> /dev/null; "$out/test_log" "${how%:*}" > /dev/null; exit $?) 2> /dev/null; then echo "the ${how%:*} test did not crash"; return 1; fi
        tail -1 "$out/log/engine.log" | grep -Eq 'CRASH signal=(11|10) addr=0x' || { echo "${how%:*}: no crash line at the end of the log"; return 1; }
        [ "$(grep -c 'queued line' "$out/log/engine.log")" = "${how#*:}" ] || { echo "${how%:*}: lines before the crash are missing"; return 1; }
    done
    echo "crash line: PASS"
}

firmware() { python3 "$here/test_firmware.py"; }

parts="threads helper_start helper_log log firmware"
for part in $parts; do
    rm -f "$out/$part.rc"       # a part that dies on the way has none, which is a failure too
    ( if "$part" > "$out/$part.out" 2>&1; then echo ok > "$out/$part.rc"; fi ) &
done
wait
bad=0
for part in $parts; do
    cat "$out/$part.out"
    [ -f "$out/$part.rc" ] || { echo "$part: FAILED"; bad=1; }
done
exit $bad
