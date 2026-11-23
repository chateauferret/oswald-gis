BEGIN { FS = "," }
function finishCase() {
    if (!cases) return
    if (metricCount != 18 || frameCount != expectedFrames ||
        !seenMetric["frame"] || !seenMetric["swap"] || !seenMetric["ui"] ||
        !seenMetric["gpu_globe_draw"] || !seenMetric["gpu_globe"] ||
        !seenMetric["injected_input_to_ui"] || metricSamples["gpu_globe"] != expectedFrames ||
        metricSamples["gpu_globe_draw"] != expectedFrames) exit 1
    for (name in series) {
        for (i = 2; i <= frameCount; i++) {
            value = values[name, i]
            for (j = i - 1; j > 0 && values[name, j] > value; j--)
                values[name, j + 1] = values[name, j]
            values[name, j + 1] = value
        }
        medianRank = int((frameCount + 1) / 2)
        p95Rank = int(frameCount * 0.95)
        if (p95Rank < frameCount * 0.95) p95Rank++
        if (abs(values[name, medianRank] - medians[name]) > 0.000051 ||
            abs(values[name, p95Rank] - p95s[name]) > 0.000051) exit 1
    }
}
function abs(value) { return value < 0 ? -value : value }
BEGIN {
    series["frame"] = 5; series["swap"] = 7; series["injected_input_to_ui"] = 8
    series["ui"] = 9; series["globe_submit"] = 10; series["imgui_status_submit"] = 11
}
$1 == "metadata" {
    finishCase()
    scenario = $3; vertices = $5; interval = $17; repetition = $19
    if ((scenario != "hover" && scenario != "brush-hover") ||
        vertices != expectedVertices || $7 != "cpu" || $9 != 0 ||
        $11 != expectedVisible || $13 != expectedWarmup || $15 != expectedFrames ||
        (interval != 0 && interval != 1) || repetition < 1 || repetition > repetitions) exit 1
    key = scenario SUBSEP interval SUBSEP repetition
    if (seenCase[key]++) exit 1
    expectedRepetition = int(cases / 4) + 1
    position = cases % 4
    if (expectedRepetition % 2 == 0) position = 3 - position
    expectedScenario = position < 2 ? "hover" : "brush-hover"
    expectedInterval = position % 2 == 0 ? 1 : 0
    if (repetition != expectedRepetition || scenario != expectedScenario ||
        interval != expectedInterval) exit 1
    cases++; metricCount = 0; frameCount = 0; lastEnd = -1
    delete seenMetric; delete metricSamples; delete values; delete medians; delete p95s
    next
}
$1 == "metric" || $1 == "pacing_frame" && $2 == "index" { next }
$1 == "pacing_frame" {
    if (!cases || $2 != frameCount || NF != 11) exit 1
    for (i = 3; i <= 11; ++i)
        if ($i !~ /^[0-9]+[.][0-9]+$/) exit 1
    if ((frameCount == 0 && $3 != 0) || $3 + 0 < lastEnd ||
        $4 + 0 < $3 + 0 || $5 + 0 < 0 ||
        ($4 - $3 - $5 > 0.00001 || $5 - ($4 - $3) > 0.00001) ||
        ($6 + $7 - $5 > 0.00001 || $5 - ($6 + $7) > 0.00001)) exit 1
    lastEnd = $4 + 0
    for (name in series) values[name, frameCount + 1] = $(series[name]) + 0
    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s\n",
        vertices,scenario,interval,repetition,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11 >> frameFile
    frameCount++; next
}
NF == 4 && cases && $1 != "framebuffer" {
    if (seenMetric[$1]++) exit 1
    metricSamples[$1] = $2; medians[$1] = $3; p95s[$1] = $4
    if ($2 == 0) {
        if ($3 != "unavailable" || $4 != "unavailable") exit 1
    } else if ($2 != expectedFrames || $3 !~ /^[0-9]+[.][0-9]+$/ ||
               $4 !~ /^[0-9]+[.][0-9]+$/ || $3 + 0 > $4 + 0) exit 1
    printf "%s,%s,%s,%s,%s,%s,%s,%s\n",
        vertices,scenario,interval,repetition,$1,$2,$3,$4 >> metricFile
    metricCount++
}
END {
    finishCase()
    if (cases != 4 * repetitions) {
        print "Unexpected pacing case count: " cases > "/dev/stderr"
        exit 1
    }
}
