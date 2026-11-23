#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi
temporary=$(mktemp -d)
trap 'rm -f "$temporary/metrics.csv"; rmdir "$temporary"' EXIT
for sync in 0 1; do
    flag=()
    [[ $sync == 1 ]] && flag=(--profile-sync)
    "$1" --vertices 10000 --stroke-suite --radius-km 500 "${flag[@]}" \
        --warmup 4 --frames 10 --repetitions 2 |
        awk -v expectedVertices=10000 -v expectedVisible=0 -v expectedWarmup=4 \
            -v expectedFrames=10 -v repetitions=2 -v expectedSync="$sync" \
            -v singleRadius=500 -v outputFile="$temporary/metrics.csv" \
            -f "$(dirname "$0")/check_stroke_profile.awk"
done
test "$(wc -l < "$temporary/metrics.csv")" -eq $((2 * 4 * 25))
