BEGIN {
    FS = ","
    radiusCount = singleRadius ? 1 : 3
}
function require(name, wanted) {
    if (!(name in seen) || (wanted && counts[name] == 0) || (!wanted && counts[name] != 0)) {
        printf "Case %s/%s/%s rep %s: metric %s expected %s\n", scenario, backend, radius,
            repetition, name, wanted ? "present" : "unavailable" > "/dev/stderr"
        exit 1
    }
}
function finishCase() {
    if (!cases) return
    if (baseCount != 18 || strokeCount != 7) {
        printf "Case %s/%s/%s: %d base and %d stroke rows\n", scenario, backend, radius,
            baseCount, strokeCount > "/dev/stderr"
        exit 1
    }
    paint = scenario == "paint"
    require("frame", 1)
    require("brush_changed", paint)
    require("brush_apply", paint)
    require("selection_changed", !paint)
    require("selection_apply", !paint)
    require("sync_prior", expectedSync)
    if (counts["frame"] != expectedFrames) {
        printf "Case %s/%s/%s: unexpected sample counts\n", scenario, backend, radius > "/dev/stderr"
        exit 1
    }
}
function record(name, n, median, p95) {
    if (!cases || radius == "" || name in seen) exit 1
    if (n == 0) {
        if (median != "unavailable" || p95 != "unavailable") exit 1
    } else if (n > expectedFrames || median !~ /^[0-9]+[.][0-9]+$/ ||
               p95 !~ /^[0-9]+[.][0-9]+$/ || median + 0 > p95 + 0) exit 1
    seen[name] = 1; counts[name] = n
    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n", vertices, scenario, backend, radius,
        expectedSync, repetition, name, n, median, p95 >> outputFile
}
$1 == "metadata" {
    finishCase()
    scenario = $3; vertices = $5; backend = $7; repetition = $19
    if ($5 != expectedVertices || $9 != 0 || $11 != expectedVisible ||
        $13 != expectedWarmup || $15 != expectedFrames || $17 != 1 ||
        repetition < 1 || repetition > repetitions ||
        (scenario != "paint" && scenario != "selection") ||
        backend != "cpu") exit 1
    cases++; baseCount = 0; strokeCount = 0; radius = ""
    delete seen; delete counts
    next
}
$1 == "stroke_config" {
    radius = $2
    if ($3 != expectedSync) exit 1
    if (singleRadius) { if (radius != singleRadius) exit 1 }
    else if (radius != 100 && radius != 250 && radius != 500) exit 1
    key = scenario SUBSEP backend SUBSEP radius SUBSEP repetition
    if (seenCase[key]++) exit 1
    next
}
($1 == "stroke_timing" || $1 == "stroke_count") && $2 == "count" { next }
$1 == "stroke_timing" || $1 == "stroke_count" {
    if (NF != 5) exit 1
    record($2, $3, $4, $5); strokeCount++; next
}
NF == 4 && cases && $1 != "framebuffer" && $1 != "metric" {
    record($1, $2, $3, $4); baseCount++
}
END {
    finishCase()
    if (cases != 2 * radiusCount * repetitions) {
        print "Unexpected stroke case count: " cases > "/dev/stderr"
        exit 1
    }
}
