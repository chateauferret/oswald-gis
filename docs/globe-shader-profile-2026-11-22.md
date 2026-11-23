# Globe geometry shader A/B: 2026-11-22

The visible hover test compares the existing globe pipeline (vertex, geometry
and fragment shaders) with a profiling-only vertex/fragment pipeline. The
variant moves the orthographic globe transform and varyings into the vertex
shader; the original experiment did not support equirectangular projection
in that variant and did not change application defaults. Complete per-run timings and sample counts are in the
[CSV](globe-shader-profile-2026-11-22.csv).

## Method

- AMD Ryzen 5 3500U and Radeon Vega 8, Mesa 26.0.8, OpenGL 4.6; Linux
  7.0.0-43, Wayland; Release build (`-O3 -DNDEBUG`), commit `c6526ab` plus
  uncommitted instrumentation and profiling changes.
- Visible 1280x800 window, nominal primary refresh 120 Hz, requested swap
  interval 1, orthographic globe, fixed camera and flat default terrain.
  Idle hover used injected ImGui cursor events; wireframe was off.
- At 100k and 250k vertices, each variant ran three times with 20 warmup
  and 120 measured frames. The ordering was geometry/vertex-only, then
  vertex-only/geometry, then geometry/vertex-only. Each size reused its
  generated grid but each case used a fresh window and renderer.
- GPU globe-draw timestamps cover the draw call, not the geometry shader in
  isolation. The two pipelines also differ in where transformations occur,
  and driver compilation may differ. CPU and GPU stages overlap; they must
  not be summed. The visible frame includes swap and profiling overhead.
- This was a shared machine, not a controlled experiment: start load averages
  were 8.43/6.50/5.44 and end averages 7.45/6.72/5.66. GTK reported its
  `gtk_disable_setlocale()` warning during both suites. No new AMDGPU
  timeout/reset was reported by the kernel during this comparison.
  Actual presentation policy, physical input-to-display latency and tearing
  were not measured.

The targeted image test compared the two globe pipelines byte-for-byte at
320x200 for 24 combinations of rotation, zoom, graticule and selection,
using non-flat elevation and selection data. It also checked that the
profiling variant rejects the map projection and that the reference renderer
can still draw it. These checks are useful but do not cover every camera,
layer, preview or GPU/driver.

## Results

Cells give median/p95 in milliseconds, in repetition order. Each GPU draw and
frame metric has 120 samples. Per-repetition medians are not paired frames.

| Vertices | Pipeline | GPU globe draw, repetitions 1; 2; 3 | Frame, repetitions 1; 2; 3 |
|---:|---|---|---|
| 100k | Geometry | 7.69/8.17; 7.54/8.17; 7.70/8.52 | 24.25/25.29; 24.18/25.30; 24.10/25.34 |
| 100k | Vertex-only | 4.58/5.01; 4.52/4.98; 4.52/4.95 | 16.69/25.39; 16.73/25.05; 16.73/25.19 |
| 250k | Geometry | 18.92/20.17; 18.95/20.11; 19.40/20.91 | 33.21/34.05; 33.05/33.93; 33.27/34.08 |
| 250k | Vertex-only | 11.76/13.28; 12.01/13.36; 11.50/12.71 | 24.91/33.32; 25.03/33.45; 24.92/32.88 |

Across repetitions, vertex-only GPU draw medians were approximately 40-41%
lower at 100k and 37-41% lower at 250k. Frame medians also fell in these
runs, but frame p95 changed much less. This supports a globe-only shader
specialization as the next optimization candidate; it does not prove that
the whole difference is geometry-stage execution cost, or establish the
effect on physical cursor latency.

The specialized globe path has subsequently been implemented; see the
[production verification](globe-shader-production-2026-11-22.md). Repeat under
quieter conditions and on another GPU if practical.
The earlier off-screen 250k equirectangular test caused AMDGPU resets; it was
not used in this experiment and should not be rerun on a shared machine
until investigated.

## Reproduce

```sh
cmake --build build/cursor-profile-release --target cursor_latency_profile globe_shader_equivalence
ctest --test-dir build/cursor-profile-release --output-on-failure \
    -R '^(globe_shader_equivalence|cursor_profile_shader_comparison)$'
bash tests/run_globe_shader_profile.sh \
    build/cursor-profile-release/cursor_latency_profile \
    /path/to/new-results-directory
```

The runner refuses to overwrite an existing output path and validates six
cases per grid size. A failure can leave incomplete output; do not treat it
as a complete result. To run one variant directly, use `--globe-shader
geometry` or `--globe-shader vertex-only`; `--compare-globe-shaders` runs
both in alternating order and is restricted to idle globe hover without
wireframe. Run visible tests only when the machine can safely accommodate
the GPU workload.
