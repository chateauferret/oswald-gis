# Noise brush CPU vs GPU profile (2026-11-22)

This report asks whether scripted noise brushes still benefit from a `gpu_script`
body now that brush radii are capped at 500 km. Earlier stroke profiles covered
only Raise/Lower, where the CPU path was much cheaper. The concern was that
expensive noise (many octaves, high vertex counts) might favour the GPU.

Raw data: [cursor-brush-noise-profile-2026-11-22.csv](cursor-brush-noise-profile-2026-11-22.csv).

## Method

- Runner: `tests/run_brush_profile.sh` driving `cursor_latency_profile
  --scenario paint --brush NAME --brush-param K=V --radius-km 500 --visible`.
- Each process generates one grid, then alternates CPU and GPU backends for 3
  repetitions (order reversed on even repetitions), each with 20 warm-up and 60
  measured frames, swap interval 1.
- Brushes and parameters:
  - fbm, `octaves` 6 (default) and 16 (maximum).
  - Ridge Noise, `Octaves` 4 (default) and 16 (maximum).
  - Power-Law Spectral Noise, `Resolution` 32 (default) and 128.
- Grids: 100k, 250k and 1M vertices. Wireframe off.
- Tables show the median across repetitions of each repetition's median, in ms.
  `brush_changed` is vertices modified per frame.

Environment: Ryzen 5 3500U, Radeon Vega 8 (radeonsi, Mesa 26.0.8), Linux
7.0.0-43, Wayland, 120 Hz. The machine was shared; load average was 3.5–5
throughout (a VS Code process used about one core). No AMDGPU resets were
logged.

## Results: `brush_apply` (dab evaluation, per frame)

| Vertices | Brush | Params | CPU | GPU | GPU compute only |
|---:|---|---|---:|---:|---:|
| 100k | fbm | octaves=6 | 0.79 | 11.66 | 0.14 |
| 100k | fbm | octaves=16 | 1.37 | 14.14 | 0.31 |
| 100k | Ridge | Octaves=4 | 0.56 | 12.72 | 0.10 |
| 100k | Ridge | Octaves=16 | 1.40 | 13.90 | 0.31 |
| 100k | Spectral | Resolution=32 | 0.40 | 13.24 | 0.05 |
| 100k | Spectral | Resolution=128 | 0.44 | 12.10 | 0.06 |
| 250k | fbm | octaves=6 | 1.83 | 22.11 | 0.14 |
| 250k | fbm | octaves=16 | 3.55 | 22.60 | 0.31 |
| 250k | Ridge | Octaves=4 | 1.51 | 22.09 | 0.11 |
| 250k | Ridge | Octaves=16 | 3.61 | 22.52 | 0.31 |
| 250k | Spectral | Resolution=32 | 1.03 | 22.25 | 0.06 |
| 250k | Spectral | Resolution=128 | 1.18 | 22.62 | 0.07 |
| 1M | fbm | octaves=6 | 13.41 | 74.93 | 0.15 |
| 1M | fbm | octaves=16 | 23.41 | 67.16 | 0.32 |
| 1M | Ridge | Octaves=4 | 19.26 | 121.79 | 0.12 |
| 1M | Ridge | Octaves=16 | 13.86 | 54.80 | 0.32 |
| 1M | Spectral | Resolution=32 | 4.70 | 54.24 | 0.06 |
| 1M | Spectral | Resolution=128 | 4.14 | 49.72 | 0.07 |

## Results: GPU overhead breakdown and frame time

| Vertices | GPU prepare | GPU upload | Error readback | Readback | Frame CPU | Frame GPU |
|---:|---:|---:|---:|---:|---:|---:|
| 100k | 2.7 | 0.5 | 4.0–5.7 | 3.3–4.2 | 8.6–14.1 | 15.5–17.3 |
| 250k | 6.9 | 1.6 | 7.6–8.3 | 4.0–4.1 | 16.6 | 24.3–24.8 |
| 1M | 27–100 | 4.0–7.9 | 1.6–15.7 | 0.4–1.7 | 29.8–54.5 | 56.8–129.5 |

GPU input counts match the CPU footprint (about 153, 384 and 1543 vertices),
and `brush_changed` is identical across backends (41, 104 and 415).

## Findings

1. **The CPU path is faster in every case and every repetition.** At 100k and
   250k the CPU dab costs 0.4–3.6 ms against 12–23 ms on the GPU. Selecting the
   GPU backend adds about 7–8 ms per frame at 250k (16.6 → 24.5 ms), pushing
   painting below 60 Hz.
2. **The GPU kernel itself is negligible** (0.05–0.32 ms even at 16 octaves).
   All of the GPU cost is fixed overhead that scales with grid size, not with
   footprint or noise complexity:
   - Full-grid terrain preparation per dab (fix 3): 2.7 / 6.9 / 27+ ms.
   - Two synchronous readbacks (error flags and results), which wait for the
     GPU: about 8–12 ms at 100k–250k.
3. **Noise complexity matters only on the CPU, and only at 1M.** At 250k, 16
   octaves of fbm or Ridge cost about 3.6 ms, which fits a 60 Hz frame. At 1M,
   fbm with 16 octaves costs about 23 ms, over a 16.7 ms frame. But at 1M the
   globe draw alone is about 41 ms, so painting there is already limited by
   rendering, not the brush.
4. **1M results vary between processes.** GPU preparation was stable within a
   process but ranged from 27 to 100 ms between processes, and CPU applies were
   not monotonic in octave count (Ridge 4 octaves 19 ms vs 16 octaves 14 ms).
   This points to machine state (memory pressure, clocks, the shared load)
   rather than brush cost. The CPU-vs-GPU ordering held regardless.

## Recommendation

- **`gpu_script` is not needed for brush performance at the 500 km cap.** Treat
  it as optional, and do not require it for new brushes. The CPU path already
  falls back automatically when it is absent.
- Keep the existing `gpu_script` bodies for now. They cost nothing unless the GPU
  compute preference is selected. Removing them is a separate, reversible
  choice; note that GPU noise is not bit-identical to FastNoise2 on the CPU, so
  removing them also removes one source of backend differences.
- Like radius selection, dab brushes should probably use the CPU path
  regardless of the compute preference. This would remove 7–8 ms per frame at
  250k for users who prefer GPU compute.
- Fix 3 (cache GPU brush inputs, avoid synchronous readbacks) would be the only
  way to make the GPU competitive. With the kernel at about 0.3 ms, the GPU
  could beat the CPU for 16-octave noise at 1M if the overhead were removed.
  That gain is masked by the 41 ms globe draw at 1M, so fix 3 is low priority
  unless 1M grids become a target.

## Outcome

All brush operations were moved to the CPU and the `gpu_script` bodies were
removed. The GLSL noise functions remain in `shaders/compute/noise.glsl` for
possible GPU grid fills. `tests/run_brush_profile.sh` now profiles the CPU path
only.

## Limitations

- Single shared laptop with high background load; the 1M rows especially are
  noisy.
- Only the three noise brushes were profiled, each at two parameter values.
- Footprint is fixed at the 500 km cap; smaller radii make the CPU cheaper still
  while the GPU overhead stays constant.
- Numerical equivalence of CPU and GPU noise was not assessed here. The known
  `globe_renderer` Gaussian Blur GPU-vs-CPU mismatch is unrelated.
