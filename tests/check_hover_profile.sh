#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 2 || ( "$2" != globe && "$2" != map ) ]]; then
    echo "Usage: bash $0 PROFILE_EXECUTABLE globe|map" >&2
    exit 2
fi
args=(--vertices 1000 --hover-suite --warmup 4 --frames 10 --repetitions 2)
if [[ "$2" == map ]]; then args+=(--map-projection); fi
"$1" "${args[@]}" | awk -v expectedVertices=1000 -v expectedProjection="$2" \
    -v expectedVisible=0 -v expectedWarmup=4 -v frames=10 -v repetitions=2 \
    -f "$(dirname "$0")/check_hover_profile.awk" > /dev/null
