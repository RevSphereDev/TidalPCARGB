#!/usr/bin/env bash
# Builds everything and runs all tests, for Debug and Release at the same time.
# Usage: scripts/build.sh [Debug|Release]    (default: both)
set -o pipefail
cd "$(dirname "$0")/.." || exit 1
for drive in c d e f g; do
    for file in "/$drive/Program Files/Microsoft Visual Studio/18"/*/MSBuild/Current/Bin/amd64/MSBuild.exe; do
        [ -f "$file" ] && msbuild="$file"
    done
done
[ -n "$msbuild" ] || { echo "Visual Studio 2026 was not found"; exit 1; }

build() {
    "$msbuild" TidalPCARGB.slnx -p:Platform=x64 -m -nologo -v:m "$@"
}

build_and_test() {
    local log result
    log="$(build -p:Configuration="$1" 2>&1)" || {
        echo "$log" | grep -E "error|warning" | sort -u
        echo "$1: BUILD FAILED (while the lighting service runs from the build folder, its files cannot be replaced)"
        return 1
    }
    echo "$log" | grep "warning" | sort -u
    log="$(bash scripts/test.sh "$1" 2>&1)"
    result=$?
    echo "$log" | sed "s/^/$1: /"
    return "$result"
}

log="$(build -t:Restore 2>&1)" || { echo "$log"; echo "RESTORE FAILED"; exit 1; }
if [ -n "$1" ]; then
    build_and_test "$1"
    exit
fi
build_and_test Debug &
debug=$!
build_and_test Release &
release=$!
wait "$debug"; a=$?
wait "$release"; b=$?
exit $((a | b))
