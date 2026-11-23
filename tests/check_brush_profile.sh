#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 1 ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE" >&2
    exit 2
fi
temporary=$(mktemp -d)
trap 'rm -f "$temporary/metrics.csv"; rmdir "$temporary"' EXIT
"$1" --vertices 10000 --scenario paint --brush fbm --brush-param octaves=2 --radius-km 500 \
    --warmup 4 --frames 10 --repetitions 2 |
    awk -v expectedVertices=10000 -v expectedVisible=0 -v expectedWarmup=4 \
        -v expectedFrames=10 -v repetitions=2 -v expectedBrush=fbm -v expectedRadius=500 \
        -v outputFile="$temporary/metrics.csv" -f "$(dirname "$0")/check_brush_profile.awk"
test "$(grep -c ',octaves=2,' "$temporary/metrics.csv")" -eq $((2 * 25))
