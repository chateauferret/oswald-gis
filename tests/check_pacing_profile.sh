#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi
temporary=$(mktemp -d)
trap 'rm -f "$temporary/frames.csv" "$temporary/metrics.csv"; rmdir "$temporary"' EXIT
"$1" --vertices 1000 --pacing-suite --warmup 4 --frames 10 --repetitions 2 |
    awk -v expectedVertices=1000 -v expectedVisible=0 -v expectedWarmup=4 \
        -v expectedFrames=10 -v repetitions=2 -v frameFile="$temporary/frames.csv" \
        -v metricFile="$temporary/metrics.csv" \
        -f "$(dirname "$0")/check_pacing_profile.awk"
test "$(wc -l < "$temporary/frames.csv")" -eq 80
test "$(wc -l < "$temporary/metrics.csv")" -eq 144
