#!/bin/sh
# Runs clang-tidy with the checks in .clang-tidy on medit's own sources (not
# lib/ or the test framework), from a build directory's
# compile_commands.json.
#
#   tools/clang-tidy.sh [--fix] [BUILD_DIR] [FILE...]
#
# BUILD_DIR defaults to build/tidy, configured if it does not exist. --fix
# applies the fixes clang-tidy suggests, only from files that compile
# without errors (an error's "did you mean" would be applied too); review
# them with git diff and run clang-format and the tests afterwards.
# FILE... limits it to those files (as compiled: test/tests.cpp, src/core.cpp
# and others include several sources).
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
fix=
if [ "${1-}" = --fix ]; then
    fix=1
    shift
fi
build=${1:-$root/build/tidy}
[ $# -gt 0 ] && shift

if [ ! -f "$build/compile_commands.json" ]; then
    cmake -S "$root" -B "$build" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON >/dev/null
fi

filter="^$root/(src|include)/"
if [ $# -gt 0 ]; then
    files=$(for f in "$@"; do realpath "$f"; done)
else
    # The files compiled, those of this repository.
    files=$(python3 -c '
import json, re, sys
for e in json.load(open(sys.argv[1])):
    f = e["file"]
    if re.match(sys.argv[2], f):
        print(f)' "$build/compile_commands.json" "^$root/(src|test)/(?!mls-unit-test/)")
fi
jobs=$(nproc 2>/dev/null || echo 4)

if [ -z "$fix" ]; then
    echo "$files" | xargs -P "$jobs" -n 1 \
        clang-tidy -p "$build" --quiet --header-filter="$filter"
    exit
fi

fixes=$(mktemp -d)
trap 'rm -rf "$fixes"' EXIT
# Each file's fixes on its own; clang-apply-replacements merges them (the
# same fix in a header from several files once).
echo "$files" | FIXES=$fixes BUILD=$build FILTER=$filter \
    xargs -P "$jobs" -n 1 sh -c '
        out=$FIXES/$(echo "$1" | tr / _).yaml
        log=$(clang-tidy -p "$BUILD" --quiet --header-filter="$FILTER" \
            --export-fixes="$out" "$1" 2>&1) || true
        printf "%s\n" "$log"
        if printf "%s\n" "$log" | grep -q "error:"; then
            rm -f "$out"
            echo "medit: $1 has errors; its fixes are not applied" >&2
        fi' sh
apply=$(command -v clang-apply-replacements ||
    ls /usr/bin/clang-apply-replacements-* 2>/dev/null | tail -n 1)
"$apply" "$fixes"
