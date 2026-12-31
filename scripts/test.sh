#!/usr/bin/env bash
# Runs all tests: those of the service in C++, split over several processes, and those of the client in C#.
# Usage: scripts/test.sh [Debug|Release]
cd "$(dirname "$0")/.." || exit 1
folder="build/${1:-Debug}"
# Most tests spend their time waiting, so several for each processor do not overload the PC.
parts=$((3 * $(nproc)))
[ "$parts" -le 24 ] || parts=24

run_part() {
    timeout 60 "$folder/TidalPCARGB.Tests/TidalPCARGB.Tests.exe" --part "$1" "$parts"
    [ $? -ne 124 ] || echo "FAILED  part $1 did not finish in time"
}

test_service() {
    local output passed failed finished
    output="$(for ((part = 1; part <= parts; part++)); do run_part "$part" & done; wait)"
    echo "$output" | grep -A1 "^FAILED"
    passed=$(echo "$output" | awk '/passed,/ { sum += $1 } END { print sum + 0 }')
    failed=$(echo "$output" | awk '/passed,/ { sum += $3 } END { print sum + 0 }')
    finished=$(echo "$output" | grep -c "passed,")
    echo "service: $passed passed, $failed failed, $finished of $parts parts finished"
    [ "$failed" -eq 0 ] && [ "$finished" -eq "$parts" ]
}

test_client() {
    local output result
    output="$(timeout 60 "$folder/TidalPCARGB.Client.Tests/TidalPCARGB.Client.Tests.exe" --progress off --no-ansi 2>&1)"
    result=$?
    [ "$result" -eq 0 ] || echo "$output"
    echo "client: $(echo "$output" | awk '/succeeded:/ { print $2 }') passed, $(echo "$output" | awk '/failed:/ { print $2 }') failed"
    return "$result"
}

test_service &
service=$!
test_client &
client=$!
wait "$service"; a=$?
wait "$client"; b=$?
exit $((a | b))
