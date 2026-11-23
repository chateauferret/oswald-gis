# Active stroke profile — 2026-11-22

This profile supports paragraph 4 of the
[cursor latency improvement plan](cursor-latency-improvement-plan.md). It splits
active painting and radius-selection strokes into sub-stages, separates waiting
for earlier GPU work from real work, and measures how costs scale with brush
radius. Raw per-repetition data is in
[cursor-stroke-profile-2026-11-22.csv](cursor-stroke-profile-2026-11-22.csv).

## Method

- `cursor_latency_profile --stroke-suite`, Release build, visible 1280×720
  window, swap interval 1, wireframe off, vertex-only globe shader.
- Matrix: {paint, selection} × {CPU, GPU backend} × radius {100, 500, 3000} km
  × {100k, 250k} vertices; 20 warmup and 120 measured frames; 3 repetitions in
  alternating order. Driven by `tests/run_stroke_profile.sh` and validated by
  `tests/check_stroke_profile.awk`. Radii are now capped at 500 km in the UI,
  so later runs of the suite use 100, 250 and 500 km; the 3000 km rows here
  describe behaviour that is no longer reachable interactively.
- Opt-in instrumentation (no-ops without a profiler sink):
  - Selection sub-stages `selection_validate`, `selection_buffer_upload`,
    `wire_weight_build` and `wire_weight_upload`.
  - GPU timestamps around brush and selection compute dispatches.
  - Per-frame counts of changed brush/selection vertices and GPU brush inputs.
  - `--profile-sync` inserts a timed `glFinish` before each dab or selection
    update (`sync_prior`) and after the compute dispatch (`sync_compute`).
    These are diagnostic. They show how much of a stage is waiting, but
    sync-mode frame times are not representative.
- The profiler no longer installs ImGui's GLFW callbacks. A real cursor over the
  visible window had overridden the injected position and aborted the first
  attempt.
- Environment: Ryzen 5 3500U / Radeon Vega 8, Mesa 26.0.8, Linux 7.0.0-43,
  Wayland. The machine is shared; load average was 2.45 at the start. No AMDGPU
  ring timeouts or resets were logged.

Values below are medians of the three per-repetition medians, in ms; changed
counts are vertices per frame. The vsync period is about 8.3 ms.

## Results (sync off)

### Painting

| Vertices | Backend | Radius | Changed | Frame | p95 (worst rep) | Apply | Upload | Notable sub-stages |
|---:|---|---:|---:|---:|---:|---:|---:|---|
| 100k | CPU | 100 | 6 | 8.3 | 8.6 | 0.03 | 0.01 | |
| 100k | CPU | 500 | 153 | 8.3 | 9.2 | 0.25 | 0.04 | |
| 100k | CPU | 3000 | 5459 | 10.0 | 17.0 | 5.2 | 2.7 | |
| 100k | GPU | 100 | 6 | 8.3 | 15.1 | 4.3 | — | prepare 2.7, error readback 0.8 |
| 100k | GPU | 3000 | 5459 | 12.2 | 17.0 | 8.1 | — | prepare 1.7, error readback 0.7 |
| 250k | CPU | 100 | 15 | 8.3 | 25.3 | 0.05 | 0.01 | |
| 250k | CPU | 500 | 383 | 8.3 | 16.3 | 0.63 | 0.16 | |
| 250k | CPU | 3000 | 13578 | 25.0 | 57.1 | 14.1 | 8.2 | |
| 250k | GPU | 100 | 15 | 10.2 | 14.4 | 8.5 | — | prepare 6.0, gpu_upload 1.4, error readback 0.6 |
| 250k | GPU | 500 | 383 | 11.0 | 15.2 | 9.6 | — | prepare 6.1, gpu_upload 1.3, error readback 1.5 |
| 250k | GPU | 3000 | 13578 | 29.2 | 35.8 | 19.7 | — | prepare 4.3, gpu_upload 1.2, error readback 0.8 |

The GPU brush compute dispatch itself takes 0.02–0.12 ms, and output readback
takes 0.2–0.3 ms.

### Selection

| Vertices | Backend | Radius | Changed | Frame | p95 (worst rep) | Apply | Upload | Wire weight build | Validate |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 100k | CPU | 500 | 39 | 8.3 | 9.5 | 0.13 | 3.2 | 2.6 | 0.32 |
| 100k | GPU | 500 | 39 | 11.6 | 14.5 | 5.7 (readback 5.5) | 4.3 | 3.5 | 0.42 |
| 250k | CPU | 100 | 6 | 18.1 | 25.7 | 0.02 | 16.8 | 14.7 | 1.2 |
| 250k | CPU | 500 | 96 | 18.4 | 21.3 | 0.26 | 16.5 | 14.5 | 1.1 |
| 250k | CPU | 3000 | 3015 | 22.3 | 46.6 | 8.0 | 12.5 | 10.3 | 1.2 |
| 250k | GPU | 500 | 96 | 27.3 | 34.2 | 12.6 (readback 12.4) | 12.6 | 10.8 | 0.81 |
| 250k | GPU | 3000 | 3015 | 26.4 | 32.1 | 12.6 (readback 12.4) | 11.6 | 10.1 | 0.70 |

The selection buffer upload itself takes 0.1–0.2 ms, and the wire-weight upload
about 0.7 ms at 250k. GPU selection compute takes 0.19 ms at 100k and 0.43 ms at
250k.

### Waiting versus work (sync on)

| Case (250k, 500 km) | Stage | Sync off | Sync on | Interpretation |
|---|---|---:|---:|---|
| GPU selection | `gpu_readback` | 12.4 | 1.1 | ~11 ms is waiting for the previous frame's GPU work |
| GPU selection | `sync_prior` | — | 11.8 | Prior GPU queue (mostly the globe draw) |
| GPU paint | `gpu_error_readback` | 1.5 | 0.45 | Mostly waiting, but small |
| GPU paint | `gpu_brush_prepare` | 6.1 | 6.6 | Real CPU work |
| CPU selection | `wire_weight_build` | 14.5 | 10.9 | Real CPU work (cache-missing gather over ~750k Voronoi edges) |
| CPU paint, 3000 km | `brush_upload` | 8.2 | 7.7 | Real driver work: thousands of small `glNamedBufferSubData` runs |

## Comparison with the earlier stroke baseline

The earlier [visible profile](cursor-latency-visible-2026-11-22.md) measured
250k strokes at 500 km before the vertex-only globe shader.

| Case | Before | Now |
|---|---:|---:|
| CPU paint frame | 33 | 8.3 |
| GPU paint frame | 52 | 11.0 |
| CPU selection frame | 49 | 18.4 |
| GPU selection frame | 76 | 27.3 |

The long readbacks and uploads in the baseline were largely waits on the
heavier globe draw, so the shader change removed most of them. These numbers
come from different runs on a shared machine, so treat them as indicative.

## Findings

1. **Selection is dominated by `UploadWireWeights`, even with the wireframe
   off.** At 250k vertices it costs 10–15 ms per update, about 85% of
   `selection_upload`, regardless of radius. This is the largest remaining
   stroke cost, and it is real work.
2. **GPU selection is slower than CPU selection at every radius.** The full-grid
   readback waits ~11 ms for prior GPU work; the compute itself is under 0.5 ms.
   CPU selection apply is 0.02–8 ms.
3. **GPU painting carries a fixed ~6 ms per dab at 250k** from rebuilding
   full-grid terrain vertices (`gpu_brush_prepare`), plus ~1.3 ms creating
   buffers. For small and medium brushes this makes the GPU backend slower than
   CPU painting (8.5–9.6 ms vs 0.05–0.6 ms apply).
4. **Large CPU brushes are limited by per-run uploads.** At 3000 km and 250k,
   13.6k changed vertices make `brush_upload` 8 ms, because scattered indices
   produce many tiny buffer updates.
5. **Large-brush apply time is unexplained.** At 3000 km, `brush_apply` (14 ms
   CPU, 19.7 ms GPU) is well above its measured sub-stages. Shared
   per-changed-vertex work (layer writes, stroke or undo bookkeeping) is the
   likely cause, but it has not been split yet.
6. The error-flag readback and selection validation and copy are small (≤1.5 ms)
   and are not worth changing first.

## Recommended fixes, in priority order

1. **Remove CPU wire-weight building from selection updates.** Either:
   - skip it while the wireframe is disabled and rebuild lazily when it is
     enabled (smallest change); or
   - compute wire weights in the wireframe vertex shader from the existing
     selection buffer, using per-edge site indices (removes the cost
     entirely).

   Expected saving: 10–15 ms per selection frame at 250k.
2. **Prefer the CPU path for radius selection, or remove the synchronous
   full-grid readback.** For example, write GPU results directly into the
   render selection buffer and fetch the CPU copy asynchronously with a fence
   at stroke end. Expected saving: ~11 ms per GPU selection frame.
3. **Cache GPU brush terrain inputs per mesh snapshot** (reuse `MeshFor`
   positions) and keep persistent scratch buffers updated with sub-data instead
   of creating buffers per dab. Expected saving: ~6–7 ms per GPU dab at 250k.
4. **Coalesce elevation upload runs.** Merge runs separated by small gaps, or
   upload one bounding range when the changed set is dense. At most 1 MB is
   uploaded at 250k. Expected saving: several ms for large brushes.
5. **Split `brush_apply` for large brushes** before optimizing it further.

Preserve brush results, selection semantics, undo/redo and error reporting, and
retest CPU/GPU equivalence after each change.

## Limitations

- Synthetic injected input; this does not measure physical latency.
- One shared AMD laptop machine with load around 2; p95 values vary between
  repetitions.
- Sync mode distorts frame times. Use it only to attribute waiting.
- GPU timestamps around compute dispatches are approximate.

## Fix 1 result: lazy wire weights

`GlobeRenderer` now keeps a CPU copy of the selection weights. It marks the wire
weights dirty on `UploadMesh` and `UpdateSelection`, and rebuilds and uploads
them only just before the wireframe is actually drawn. A renderer test checks
that selection changes made while the wireframe is hidden appear correctly when
it is next enabled; a mutation check confirmed it fails if the dirty flag is
not set.

The same matrix was rerun with the fix. Raw data is in
[cursor-stroke-profile-lazy-wire-2026-11-22.csv](cursor-stroke-profile-lazy-wire-2026-11-22.csv).
Load was higher (2.7, falling from 5.3 after builds; a VS Code process was using
about one core). Values are in ms, sync off.

| 250k selection | Upload before → after | Frame before → after |
|---|---:|---:|
| CPU, 100 km | 16.8 → 1.9 | 18.1 → 16.3 |
| CPU, 500 km | 16.5 → 1.9 | 18.4 → 16.3 |
| CPU, 3000 km | 12.5 → 1.2 | 22.3 → 17.0 |
| GPU, 500 km | 12.6 → 1.3 | 27.3 → 16.9 |

At 100k, selection upload fell from 3–4.4 ms to about 0.5 ms, and GPU
selection frames from 11.6 to 8.4 ms (one vsync period). Medians of 16–17 ms at
250k are two vsync periods; the remaining selection time is mostly waiting on
the 8.5–9.7 ms globe draw.

Painting, whose code did not change, was slower in this run (for example 250k
GPU 500 km, 11.0 → 23.1 ms). The increase is in GPU-waiting stages:
`gpu_error_readback` rose from 1.5 to 8.5 ms, and the GPU globe draw from 7.4
to 9.6 ms. CPU sub-stages were stable (`gpu_brush_prepare` 6.1 → 6.8 ms).

This is not caused by the fix. In an alternating A/B of 250k GPU paint, a build
that uploads wire weights eagerly (the old behaviour) gave frames of 22.8, 24.6
and 24.2 ms, and the lazy build gave 24.5, 22.5 and 22.8 ms, with matching
error-readback (8.2–9.7 ms) and globe-draw (9.6–10.3 ms) times. The slower GPU
state in this run, and the faster one in the earlier run, are machine
conditions; compare paint only within a run. p95 values are not comparable
between the two runs for the same reason.
