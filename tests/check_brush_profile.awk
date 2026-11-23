# Validates cursor_latency_profile --brush output (one CPU case per repetition) and
# appends vertices,brush,params,backend,repetition,metric,count,median,p95 rows.
BEGIN { FS = ","; OFS = "," }
function fail(message) {
    printf "Brush profile check failed: %s\n", message > "/dev/stderr"
    failed = 1
    exit 1
}
function finishCase() {
    if (!inCase) return
    if (counts["brush_apply"] != expectedFrames) fail(backend " brush_apply count")
    if (counts["brush_changed"] == 0) fail(backend " brush changed nothing")
    inCase = 0
}
$1 == "metadata" {
    finishCase()
    if ($3 != "paint" || $5 != expectedVertices || $11 != expectedVisible ||
        $13 != expectedWarmup || $15 != expectedFrames) fail("metadata " $0)
    backend = $7; repetition = $19
    if (backend != "cpu" || seen[backend, repetition]++)
        fail("case " backend " " repetition)
    cases++; inCase = 1; params = ""; delete counts
    next
}
$1 == "brush_config" {
    if ($2 != expectedBrush) fail("brush " $2)
    params = ""
    for (i = 3; i <= NF; ++i) params = params (i > 3 ? ";" : "") $i
    next
}
$1 == "stroke_config" { if ($2 != expectedRadius) fail("radius " $2); next }
($1 == "stroke_timing" || $1 == "stroke_count") && $2 != "count" {
    $1 = ""; $0 = substr($0, 2)
}
inCase && NF == 4 && $2 ~ /^[0-9]+$/ {
    counts[$1] = $2
    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s\n", expectedVertices, expectedBrush, params,
        backend, repetition, $1, $2, $3, $4 >> outputFile
}
END {
    if (failed) exit 1
    finishCase()
    if (cases != repetitions) fail("expected " repetitions " cases, got " cases)
}
