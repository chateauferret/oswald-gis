# Cursor latency improvement plan

Measure first, then implement and validate one improvement at a time. Treat
idle hover and active strokes separately so a brush optimization does not mask
a rendering bottleneck.

## 1. Establish a baseline

- Measure frame-time median and p95, plus cursor-to-overlay latency where
  practical.
- Test idle hover, brush-ring hover, painting, and radius selection.
- Compare grid sizes, wireframe on and off, CPU and GPU compute, and Release
  versus the current build.
- Break down CPU frame stages and GPU rendering time without introducing
  synchronous measurement stalls.

**Outcome:** Identify the dominant costs before choosing the first optimization.

The [2026-11-22 baseline](cursor-latency-baseline-2026-11-22.md) records
initial measurements and their limitations. The
[repeated visible measurements](cursor-latency-visible-2026-11-22.md) add
swap-interval comparisons and sub-stage timings, but were also taken under
shared load; physical input and actual presentation remain unmeasured.

### Next measurements

The initial results are provisional: they used synthetic input on a shared
machine, and most cases used hidden windows. Repeat and extend them before
attributing the observed lag to a particular cause:

1. **Repeat the visible baseline under controlled load.** Use Release on the
   target machine and display, with other demanding applications idle where
   practical. Record hardware, driver, display server, refresh rate, window
   and framebuffer size, build configuration, workload, and background load.
   Run at least three repetitions per case, with warmup and at least 120
   measured frames each. Report each run's median and p95 rather than only
   aggregating runs.
2. **Cover the shared path and scaling.** Measure idle hover and brush-ring
   hover at 100k and 250k vertices, with wireframe off and on. Repeat painting
   and radius selection with CPU and GPU compute using the same parameters as
   the initial baseline; vary radius separately if representative usage differs.
   Include the current Debug build in matched conditions to quantify build-mode
   effects. Keep visible and hidden results separate.
3. **Optionally measure real input and presentation.** The automated work
   uses synthetic input and does not measure OS delivery or displayed response.
   Physical input-to-display measurement is optional and can be deferred; do
   not label injected-input-to-UI time as display latency.
4. **Investigate pacing without presuming VSync is the cause.** Add a
   profiling-only way to compare swap interval 1 and 0, keeping application
   defaults unchanged. Measure visible frame and swap times, GPU draw times,
   real input-to-display latency where available, tearing and GPU load.
   Record compositor/display conditions; a swap call's duration alone cannot
   distinguish VSync from compositor scheduling or other stalls.
5. **Break down the measured bottlenecks.** Use nonblocking GPU queries and
   CPU instrumentation to separate globe, wireframe and layer-composition
   work, plus UI stroke evaluation, copying, buffer uploads and GPU readback
   or synchronization. Keep timing overhead visible and do not add overlapping
   CPU and GPU durations. Measure idle and stroke paths separately.

Record results alongside the baseline with sample counts, median/p95,
variability between runs, and unavailable measurements. Use those results to
choose the first change; do not treat GPU readback, wireframe, or VSync as a
proven root cause solely from the initial run.

## 2. Improve the shared frame path

Start with the largest confirmed shared cost. The
[visible pacing profile](cursor-frame-pacing-2026-11-22.md) found lower CPU
frame times when requesting swap interval 0, but did not measure actual
presentation or physical input latency. An opt-in swap-interval request is a
candidate for interactive testing, not a reason to change the default.
Further globe GPU optimization may improve headroom at larger grids.
Wireframe is lower priority while users can disable it.

Validate visual correctness and compare the same baseline scenarios after each
change. Keep behavior-changing options configurable, and document trade-offs
such as tearing, GPU load, and visual fidelity.

## 3. Streamline hover and cursor overlays

The [2026-11-22 focused hover measurements](cursor-hover-profile-2026-11-22.md)
found duplicate picks but very small pick times; the rings were the largest
measured overlay sub-stage and remained below a millisecond. Defer cross-frame
caching and fidelity-changing ring simplifications unless representative
workloads show they matter. Per-frame pick sharing is a possible cleanup,
but is not yet a demonstrated perceptible latency improvement.

- Share picking results across hover, brush, and selection where appropriate.
- Cache results only while mouse position, camera, projection, grid, and
  relevant preview state remain unchanged.
- Optimize ring generation or readout formatting if profiling shows they
  matter.

Test both projections, camera movement, screen edges, tool changes, and live
elevation previews.

## 4. Optimize active strokes

Profile painting and selection independently, then prioritize the largest cost.
The initial measurements showed selection UI time growing with grid size and,
for the tested workloads, more UI time with GPU compute preference than CPU.
Investigate full-grid copies and uploads, buffer-update granularity, and GPU
readback or synchronization before selecting a fix.

Preserve brush results, selection semantics, undo/redo, and error reporting;
compare CPU and GPU results where applicable.

The [active stroke profile](cursor-stroke-profile-2026-11-22.md) found these
costs at 250k vertices:

- **Selection:** CPU wire-weight rebuilding costs 10–15 ms per update, even
  with the wireframe off.
- **GPU selection:** its full-grid readback waits about 11 ms for earlier GPU
  work.
- **GPU painting:** each dab spends about 6 ms rebuilding full-grid terrain
  inputs.
- **Large CPU brushes:** they spend about 8 ms uploading scattered elevation
  runs.

Fix them in the report's priority order:

1. Remove or defer wire-weight building (done).
2. Prefer CPU selection, or remove the synchronous readback.
3. Cache GPU brush inputs.
4. Coalesce upload runs.

Brush and radius-selection radii are now capped at 500 km in the UI, because
large areas will be filled by other tools. This settles fix 2 and demotes fix 4:

- **Fix 2:** at 500 km and 250k vertices, CPU radius selection costs about
  0.5 ms per update. GPU selection costs about 3 ms of CPU-side readback and
  merge, plus an 11 ms readback wait. Radius selection should use the CPU path
  regardless of the compute preference; removing the GPU readback is not
  needed.
- **Fix 4:** the scattered-upload cost appeared only at 3000 km. At 500 km the
  CPU brush upload is about 0.16 ms, so coalescing is low priority.
- **Fix 3:** still relevant. GPU brush preparation is a fixed ~6 ms per dab
  regardless of radius. Within the cap, the built-in CPU brush apply (≤0.6 ms)
  is also far cheaper than the GPU path (~9.6 ms).

The [noise brush profile](cursor-brush-noise-profile-2026-11-22.md) tested fbm,
Ridge and Power-Law Spectral Noise at 500 km, up to 16 octaves and 1M vertices.
The CPU path was faster in every case: 0.4–3.6 ms against 12–23 ms at 100k–250k.
The GPU kernel costs at most 0.3 ms; the rest is full-grid preparation and
synchronous readbacks. So:

- `gpu_script` is optional for performance and need not be written for new
  brushes.
- Dab brushes, like radius selection, should use the CPU path regardless of the
  compute preference (about 8 ms per frame saved at 250k with GPU preference).
- Fix 3 is now low priority. It would only pay off for heavy noise at 1M, where
  the 41 ms globe draw dominates anyway.

**Outcome:** all brush operations now run on the CPU. Dab brushes, Fill
Selection and radius selection ignore the compute preference, which still applies
to filters, histograms, export sampling and value/polygon selection. The
`gpu_script` bodies and the GPU brush and radius-selection shaders were removed,
which makes fix 2 complete and fix 3 moot. A legacy `gpu_script` key in a brush
TOML file is ignored. The GLSL noise functions are kept as
`shaders/compute/noise.glsl` for possible GPU grid fills; compute shaders loaded
from a file can `#include "noise.glsl"`. The profiler no longer has GPU paint or
selection cases, and its base metric rows dropped from 23 to 18.

## 5. Final comparison

Repeat the baseline matrix and report before/after median and p95 timings,
trade-offs, and any remaining bottlenecks. Run targeted tests for each change
and broader tests if the affected paths warrant them.

**Next execution step:** The specialized vertex-only globe pipeline is
implemented and its [production verification](globe-shader-production-2026-11-22.md)
records visual checks and visible comparisons. The
[frame-pacing profile](cursor-frame-pacing-2026-11-22.md) supports testing an
opt-in swap-interval request, with manual checks for perceived response,
tearing and GPU load. Repeat under quieter conditions and on the NVIDIA GPU if
practical; do not change the default based on these results. For strokes, fix 1
from the [stroke profile](cursor-stroke-profile-2026-11-22.md) is implemented:
wire weights are now rebuilt only when the wireframe is drawn. This cut 250k
selection upload from about 16 ms to 2 ms. Radii are now capped at 500 km.
Radius selection and dab brushes now always use the CPU path (fix 2,
extended by the noise brush profile). Next, rerun
`tests/run_stroke_profile.sh` on a quiet machine. Its matrix now uses 100,
250 and 500 km.

## Globe and wireframe rendering experiments

The renderer-only `globe_render_profile` tests draw the actual shaders and
mesh into an off-screen RGBA8/depth24 framebuffer. The matrix covers
100k and optionally 250k vertices, 320x200 and 1280x800 framebuffers (the same aspect
ratio, with 16 times as many pixels), globe and equirectangular projection,
graticule off/on and wireframe off/on. Each combination has 20 warmup frames
and 120 measured frames in three repetitions; successive repetitions reverse
case order. A five-pass relaxed grid is reused within each vertex-count run.
This keeps mesh construction, startup, validation readbacks and warmup out of
the measured draw intervals.

**Machine-specific warning:** An initial unthrottled 250k run on the AMD
Vega 8 machine twice triggered an amdgpu graphics-ring timeout and recovery
during the 1280x800 equirectangular cases. The final bounded-queue version has
only been verified on small grids; its safety at 100k and 250k on that driver
is unknown. Do not run this matrix on a shared machine until the driver failure
is investigated. The incomplete earlier runs are not baseline data.

When it is safe to run, build a Release profile and start with 100k:

```sh
cmake --build build/cursor-profile-release --target globe_render_profile
bash tests/run_globe_render_profile.sh \
    build/cursor-profile-release/globe_render_profile \
    /path/to/new-results-directory
```

Add `--include-large` after the output directory to include the 250k grid.
The runner refuses to overwrite results, records environment and raw output,
and validates 48 cases per grid size and their metric shapes while writing the CSV.
An interrupted or failed run can leave partial files and must not be treated
as a complete matrix.
To run a smaller smoke matrix directly, use `--vertices 1000 --warmup 1
--frames 10 --repetitions 1`. Run `ctest --test-dir build/ninja
--output-on-failure -R '^globe_render_profile_'` for the smoke and output
shape tests. The profiler checks that the globe is nonuniform and enabling
wireframe changes the rendered image outside measured frames; this is not a
full image-correctness test.

The experiments support these comparisons, without proving a specific GPU
bottleneck:

1. Compare GPU globe timings at each framebuffer size with the same mesh and
   settings. Sensitivity to pixel count suggests a raster/fragment component;
   little sensitivity is consistent with geometry or other fixed work, not
   proof of it. Resolution also changes coverage and rasterization.
2. Compare 100k and 250k at the same size and settings to assess scaling
   with mesh size. Compare wireframe-off and wireframe-on GPU pass timings
   separately; the wire pass uses generated Voronoi line geometry.
3. Compare graticule off/on at the same resolution and projection to assess
   the full shader branch, not just individual arithmetic operations.
   Compare projections separately: equirectangular geometry shaders emit
   additional copies and rasterization changes, so a difference cannot be
   attributed solely to one factor.
4. Compare repeated medians and p95s and then validate any optimization with
   the existing visible `cursor_latency_profile` matrix, visual tests and
   representative camera positions. This fixed camera, flat terrain and
   single-layer renderer path are not a complete application workload.

GPU timestamps bracket the renderer and its globe and wire passes. The
profiler flushes and limits queued GPU frames to four, waiting outside CPU
submission intervals; results are collected after measured frames. A
30-second progress timeout fails explicitly. Frame clears are outside GPU
intervals. CPU submission includes query bookkeeping and can include driver/GPU
backpressure. Parent and nested timings overlap and must not be added.
There is no swap or compositor timing in this off-screen test; the visible
profiler remains necessary for pacing investigation. Neither test measures
physical input-to-display latency. Shared GPU load and profiling overhead can
affect both, so repeat under quieter conditions before causal conclusions.

## Baseline profiler

The `cursor_latency_profile` target runs the real UI and globe renderer in an
automated, moving-cursor scenario. Build it in a configured build directory:

```sh
cmake --build build/ninja --target cursor_latency_profile
build/ninja/cursor_latency_profile --vertices 100000 --scenario paint \
    --backend cpu --warmup 30 --frames 120
```

Scenarios are `hover`, `brush-hover`, `paint`, and `selection`; use `--backend
cpu` or `--backend gpu` and add `--wireframe` to enable wireframe rendering.
Alternatively, `--suite` runs hover and brush hover with wireframe off and on,
and CPU/GPU paint and selection in sequence, reusing the generated grid.
`--suite` cannot be combined with `--scenario`, `--backend`, or `--wireframe`.
Use `--repetitions 3` for repeated cases and `--swap-interval 0` or `1` to
request a profiling-only swap interval; this does not change application
settings. The actual compositor presentation policy may differ from the
requested interval.
Painting uses the shipped continuous Raise/Lower scripted brush, with a
500 km radius and 128 units/s rate. Radius selection uses its default 500 km
radius. Startup, grid generation, shader compilation, and the initial stroke
are outside the measured frames. The program fails if the cursor is captured,
the hover readout is absent, a stroke fails to start, or the stroke makes no
changes during the measured frames. Strokes remain uncommitted previews, so a
suite does not carry one scenario's edits into the next.

The profiler prints CSV metrics with sample counts, median and p95 in
milliseconds using nearest-rank percentiles. CPU metrics divide the frame into
event/camera processing, ImGui frame setup, UI, globe submission (including
query bookkeeping and clearing), status bar/ImGui submission, and buffer swap.
The injected-input-to-UI metric ends when the UI has generated the overlay; it
does not include input delivery, GPU rendering, or display presentation.
GPU globe and ImGui draw timings use timer queries polled only when available;
their sample counts can be lower than the frame count. GPU query timings do not
include presentation or GPU work outside those draw regions. Per-pass GPU
timestamp queries separately measure the globe draw, wireframe and dirty layer
composition. CPU sub-stage timings cover brush application and renderer upload;
selection application, merge, vertex preparation and renderer upload; and GPU
brush terrain preparation, input upload, output readback and error readback.
Readback timings can include waiting for prior GPU commands. Parent and nested
stages overlap and must not be added; stages that did not execute have zero
samples rather than zero-duration samples. Instrumentation has overhead and
changes timing slightly. The default swap interval remains one.

To automate three repetitions of the visible matrix for both grid sizes and
swap intervals in Debug and Release, pass two already-built executables and a
new output directory:

```sh
bash tests/run_cursor_latency_profile.sh \
    build/ninja/cursor_latency_profile \
    build/cursor-profile-release/cursor_latency_profile \
    /path/to/new-results-directory
```

The runner records per-run metrics, raw output, errors, and environment details;
it fails rather than overwriting an existing output directory. It cannot ensure
the machine is idle or detect tearing; record those conditions separately.

The default window is hidden to avoid interfering with the desktop; hidden
window presentation and VSync may behave differently from a visible application.
Use `--visible` for a visible-window comparison. Cursor events are injected
into ImGui, not delivered by an OS input device, so these timings do not measure
physical cursor-to-display latency. Record display server, driver, build type,
framebuffer size, system load, and visibility with results. Run a Release and
the current build separately; compare the same scenarios and settings.
