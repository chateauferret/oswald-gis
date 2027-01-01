# Project Architecture & Technical Specification: oswald-gis MVP

This is the maintained architecture document, retaining its original MVP filename.
The implementation now includes the post-MVP features in [roadmap.md](../roadmap.md),
including layers, persistence/export, projections, FastNoise2, and TOML-driven tools.

Proposed Python application automation is described in section 11 and the
[Python automation API design](./oswald-gis-python-api.md). It is an architectural
proposal, not an implemented feature or a change to the existing brush language.

## 1. System Vision & Architectural Strategy

The `oswald-gis` project is a specialized, interactive Geographic Information System (GIS) and terrain worldbuilding framework tailored for fantasy and fictional planetary creation. Unlike general-purpose GIS packages such as QGIS or ArcGIS—which focus on 2D cartographic projections and complex vector attribute tables—`oswald-gis` prioritizes geodetically sound planetary representation, procedural terrain synthesis, and intuitive artist-centric editing workflows.

### 1.1 Shift from Cubed-Sphere Matrices to Isotropic Point Clouds

Traditional spherical heightfield tools frequently employ a Quadsphere architecture, projecting six 2D square quad matrices onto the faces of a cube. While this approach enables direct $O(1)$ array indexing `[face][row][col]` and fast matrix convolutions, it introduces severe structural limitations for procedural terrain generation:

* **Grid Orientation Artifacts**: Fixed cardinal grid axes cause artificial "stair-casing" during hydraulic erosion simulation, forcing water flow along horizontal or vertical array lines rather than natural drainage channels.
* **Corner Singularities & Seam Logic**: Quad spheres suffer from area distortion near cube corners ($\sim 30\%$ area variation) and require complex topological rotation matrices to stitch flow and analytical windows across face boundaries.

To eliminate these constraints, the `oswald-gis` Minimum Viable Product (MVP) replaces quad-matrix structures with a **Variable-Density Spherical Poisson-Delaunay Point Cloud**. Vertices are sampled uniformly over the unit sphere $S^2$ with Poisson-disk minimum spacing, then connected via a 3D spherical Delaunay triangulation. This produces a topologically closed, seamless 2D manifold without face boundaries, corner singularities, or cardinal alignment biases.

### 1.2 Minimum Viable Product (MVP) Scope

The objective for the MVP framework is strictly functional logic: establishing an interactive, geodetically grounded virtual globe capable of ingesting equirectangular elevation rasters, displaying terrain in a 3D orthographic viewport via custom GLSL color mapping, and providing real-world metric navigation controls. 

That initial scope has been implemented and extended: the current application
includes undoable editing, multi-layer stack management, atmospheric rim shading,
adaptive refinement/coarsening, project persistence/export, equirectangular view,
and scripted brushes. The MVP scope above is historical, not a list of current
limitations.

---

## 2. Technology Stack & Development Environment

The application framework is implemented in modern C++20 and targets native Linux desktop environments, bypassing browser WebGPU sandboxing and driver translation bottlenecks by targeting desktop OpenGL 4.5 directly.

### 2.1 Core Dependency Matrix

The software stack integrates industry-standard libraries managed directly via CMake:

| Library / Tool | Version / Standard | Functional Purpose within Framework |
| :--- | :--- | :--- |
| **C++ Compiler** | C++20 (`GCC 11+` / `Clang 13+`) | Core application runtime, memory management, and graph data structures. |
| **CMake** | `4.0+` | Cross-platform build automation and dependency fetching via `FetchContent`. |
| **IDE & Assistant** | VS Code + GitHub Copilot | Code editing, CMake Tools integration, and AI-assisted C++ development. |
| **Windowing & Input** | GLFW `3.4` | Native X11/Wayland window creation, event dispatch, and OpenGL context management. |
| **OpenGL Loader** | GLAD (`OpenGL 4.5 Core`) | Runtime function pointer resolution for desktop OpenGL 4.5 Direct State Access (DSA). |
| **Mathematics** | GLM `1.0.1` | 3D vector, matrix, quaternion transform, and orthographic projection math. |
| **User Interface** | Dear ImGui `1.90.4` | Immediate-mode UI layout (`imgui_impl_glfw` + `imgui_impl_opengl3`). |
| **Spatial Indexing** | `nanoflann 1.5.5` | Header-only 3D k-d tree spatial index over vertex arrays for $O(\log N)$ queries. |
| **Spherical Triangulation** | Qhull `8.0.2` | Reentrant 3D convex hull, yielding spherical Delaunay triangles for the half-edge graph. |
| **Raster Decoding** | `stb_image` | Single-header decoding of common equirectangular image formats. |
| **TIFF / GeoTIFF I/O** | System libtiff | Numeric and RGB TIFF import/export, GeoTIFF tags, and precision-preserving elevation samples. |
| **16-bit PNG export** | System libpng | Grayscale layer exports with a 16-bit alpha channel. |
| **Noise** | FastNoise2 `1.1.1` | Native Simplex, Value, White, fBm, and ridged generators; pinned FastSIMD dependency and strict floating point. |
| **Scripting** | exprtk `0.0.3` | Header-only expression parser/evaluator for user scripts that generate brush values. |
| **Brush script files** | toml++ `3.4.0` | Header-only TOML parser for saved brush scripts. |

### 2.2 VS Code & Copilot Workflow Integration

Development is configured around VS Code using the `CMake Tools` extension for one-click compilation, target selection, and debugging (`gdb`/`lldb`). GitHub Copilot assists with C++ and GLSL development.

### 2.3 Safe Source-Edit and Refactoring Principles

1. Make isolated edits: declarations, implementation, call sites, UI integration, and tests should be separate stages.
2. Use exact contextual patches rather than whole-file rewrites or repeated broad replacements.
3. Prefer dedicated source/header units for cohesive helpers instead of growing large classes further.
4. Before editing, record `git status`, line counts, and the intended diff scope.
5. After each edit, run `git diff --stat`, `git diff --check`, and inspect the changed file's diff.
6. Restore broad or unintended tracked diffs immediately with `git checkout -- <files>` rather than repairing deleted sections.
7. Build after every independent stage and stop after payload, timeout, or context failures until source state is audited.
8. Prefer a standalone helper module for a small extraction when it avoids large-file UI/header edits.
9. Refactors preserve behavior unless the roadmap requests behavior changes; builds and tests are required evidence.

---

## 3. Model-View-Controller (MVC) Application Architecture

The software is structured strictly around a Model-View-Controller design pattern, decoupling underlying planetary data and spatial indices from the rendering loop and windowing code.

```
+-------------------------------------------------------------------+
|                           CONTROLLER                              |
|  - GLFW Input Callbacks (Mouse Drag, Scroll Zoom, Double Click)   |
|  - Dear ImGui UI Handlers (File Menu, Settings Modal Dialog)      |
|  - Camera Matrix Manipulator (Yaw / Clamped Pitch Controls)       |
+---------------------------------+---------------------------------+
                                  |
               Triggers Grid      | Queries Lat/Lon
               Regeneration /     | Direction & Updates
               Raster Loading     | Camera Rotation
                                  v
+---------------------------------+---------------------------------+
|                              MODEL                                |
|  - SphericalGrid (Poisson-sampled std::vector<GridVertex>)         |
|  - Spherical Half-Edge Topology Graph                             |
|  - 3D k-d Tree Index (nanoflann Adaptor)                          |
|  - Layer Collection (independent Float32 Elevation rasters)       |
|  - Separate Per-Vertex Selection Channel                         |
+---------------------------------+---------------------------------+
                                  |
                                  | Uploads Position &
                                  | Elevation Attributes
                                  v
+---------------------------------+---------------------------------+
|                              VIEW                                 |
|  - OpenGL 4.5 GPU Buffers (VAO, VBO, EBO via DSA)                |
|  - GLSL Hypsometric Color Mapping Shader                         |
|  - Orthographic Globe / Equirectangular Map Viewports            |
+-------------------------------------------------------------------+
```

### 3.1 Component Responsibilities

* **Model (`SphericalGrid`)**: Owns the CPU-side vertex buffers, topological edge connectivities, its data-layer collection, and the `nanoflann` 3D k-d tree index. `Layer` defines shared metadata, `RasterLayer` stores raster values, and each `ElevationLayer` has independent values synchronized with immutable mesh snapshots when active. Elevation- and selection-only snapshots share the geometry's immutable spatial index; it is rebuilt only when mesh geometry changes. The per-vertex selection channel remains separate from the layer collection. The model exposes cancellable grid generation, immutable snapshots, and spatial point sampling.
* **View (`GlobeRenderer`)**: Manages GPU-side OpenGL resources (Vertex Array Objects, Vertex Buffer Objects, Element Buffer Objects). Each layer has a persistent elevation buffer, and brush previews update changed vertex ranges in the active layer. A compute shader combines visible elevations bottom-to-top, retaining each layer's cumulative result for drawing with that layer's selected/unselected colour maps. Replace, Add, Subtract (lower minus upper), Multiply, Minimum, and Maximum operate on elevations, not RGB colours; Custom currently uses Replace. Each operation clamps to [-32767, 32767]; opacity blends the resulting colours, not elevations. The bottommost contributing layer uses Replace against zero. Composition is cached until values, order, visibility, blend mode, or zero-opacity coverage changes.
* **Controller (`CameraController` & `UIManager`)**: Processes window input events. It translates 2D mouse drags into 3D camera rotations, handles double-click raycasts for globe re-centering, and renders Dear ImGui interface overlays.
* **Scripting (`ScriptEngine`)**: Wraps exprtk so scripts can combine maths, control flow, string-valued choices, and noise to generate values. The engine owns one symbol table shared by all scripts it compiles. It stores numeric and string variables at stable addresses, binds caller-owned numeric variables, constants, and C++ functions (fixed arity 0–4 or variadic), and compiles source into a `CompiledScript`. Compiled scripts keep the engine state alive and can be evaluated repeatedly. Built-in `simplex`, `valuenoise`, `fbm`, `billow`, `valuefbm`, and `ridged` functions use the shared FastNoise2-backed `Noise` wrappers; `spectral` uses the cached FFT-filtered field. These functions use an engine-level uint64 seed, set from C++ because a double cannot represent every seed.
  * Compile failures raise `ScriptError` with 1-based line and column diagnostics. Unknown symbols, file/console I/O, and `return` statements are rejected. Strings and comparisons such as `mode == 'one'` are supported.
  * Symbol names are case-sensitive.
  * Each loop entry is limited to a configurable iteration count, which defaults to 1,000,000.
  * exprtk evaluates an optimized expression tree; it does not generate machine code.
  * The engine is not thread-safe.
  * Infinite loops with literal true conditions are rejected at compile time.
* **Elevation safety**: Brushes blend falloff in double precision and clamp the result to [-32767, 32767].
  * The stroke worker clamps finite changed values and validates the final output before publication. Malformed results discard the stroke; script/ordinary dab failures leave that dab unchanged.
  * Failures when committing a stroke, or during undo or redo, are reported in the UI and the grid stays unchanged.
  * The frame loop catches per-frame exceptions, logs them, and recovers ImGui state, so a runtime error does not terminate the application.
* **Scripted brush (`ScriptedBrushTool`)**: The runtime used by the TOML-defined Brushes menu entries and Custom. Each instance owns a name, `ScriptEngine`, compiled script, parameter definitions/values, and application settings. Brushes are one-shot unless TOML specifies `continuous=true`. Raster Stamp is a separate interactive tool.
  * Interactive dabs and Brush / Fill selection run on a per-stroke CPU worker. The UI captures immutable terrain/selection and copies validity; every dab owns a captured tool/settings/script/parameter set, cursor position and original elapsed time. Captured scripts compile into private engines on the worker, never sharing the UI engine or bound input variables.
  * Dabs execute in order. Continuous tools accumulate on private working terrain; one-shot tools evaluate pre-stroke terrain and retain the strongest per-site effect. A bounded mailbox merges preview values, never algorithm steps or elapsed time. UI locking only transfers messages, not per-vertex work. Preview uploads and hover values stay on the owner thread; the stored layer remains untouched until one undoable commit after release and queue drain.
  * The queue permits 64 pending dabs plus one executing dab. Overflow warns visibly, stops accepting input and finishes accepted dabs; release is required before starting another stroke. Conflicting edits/automation are gated while the worker is active, including after mouse release. Navigation, brush controls and cursor/hover feedback remain available. A finishing stroke can be discarded: queued dabs are dropped and an executing dab is allowed to finish before cleanup. Shutdown also discards and joins. Document/mesh revisions and active-layer identity are checked before preview/commit.
  * Capture copies, previews/GL uploads, model publication and history remain on the UI thread. Selection painting, raster stamps and paste are not part of this brush-worker path. The cursor profiler's `brush_apply` reports completed worker calculation time delivered during each sampled UI frame; it is no longer synchronous UI execution time.
  * Read-only inputs:
    * `x`, `y`, `z`: unit position, domain-warped when warping is enabled.
    * `lat`, `lon`: unwarped position in degrees.
    * `elevation`: the value before the dab.
    * `weight`: falloff multiplied by the selection weight.
    * `distance`, `radius`: brush distance units.
    * `lower`, `upper`: the ordered Between/And range.
    * `elapsed`: seconds for the current dab; `rate`: Raise/Lower speed configured in Settings.
  * Inputs and declared parameter values are reset for every vertex, so assignments do not modify subsequent vertices or UI control values.
  * `application="noise"` (default) supports normalized output mapped from [-1, 1] to Between/And, or elevation output clamped to that range, then applies the selected noise operation. It retains seed, output-range and domain-warp controls.
  * `application="elevation"` clamps the script result to [-32767, 32767] and blends toward it by falloff/selection. `application="delta"` adds the result multiplied by falloff/selection before clamping. Direct modes ignore noise settings.
  * All three modes use `ApplyNoiseSampler`. Continuous brushes evaluate against current working values; one-shot strokes evaluate dabs against pre-stroke values and keep the strongest effect per vertex, preventing accumulation when held or retraced.
  * That pipeline samples all vertices before writing. A failing script, a non-finite result, or a loop-limit violation therefore leaves the layer unchanged.
  * The UI catches the error and shows it in the brush panel.
  * `gaussian(range, sigma, unit)` samples a Gaussian-weighted spherical neighbourhood from immutable pre-dab values; unit 0 means kilometres and 1 means miles. Invalid arguments fail the dab without partial writes.
  * Noise callbacks (`simplex`, `valuenoise`, `fbm`, `billow`, `valuefbm`, `ridged`, and `spectral`) are C++ functions shared with native CPU noise tools. `warp_x`, `warp_y`, and `warp_z` expose the same seeded domain-warp function used by native brushes. They remain exprtk callbacks on the CPU when GPU compute is selected, so script source and results do not depend on the compute-backend preference.
  * Brushes always run on the CPU through exprtk, whatever the compute backend preference. A legacy `gpu_script` key is ignored. The GLSL noise functions are kept in `shaders/compute/noise.glsl` for possible GPU grid fills; compute shaders loaded from a file can `#include "noise.glsl"`.
  * `UIManager` builds the registry from library scripts and retains a separate `Custom` instance (formerly Scripted Brush). Native brush classes remain reference implementations for tests, not automatically registered Brushes entries. `oswald_model` remains independent of exprtk.
  * Only Custom exposes the draft editor, Compile/Revert/Default, library Load/Save, and Import/Export. Library tools expose generated parameters without the editor. A failed compile keeps the previous script and parameters active; Revert restores them.
* **Brush script files (`BrushScriptFile`, `BrushScriptLibrary`)**: Scripts are saved as TOML files with root keys `name`, `description`, `output`, `script`, optional `application` and boolean `continuous`, followed by optional `[[parameter]]` tables, as in [assets/brushes/fbm.toml](../assets/brushes/fbm.toml). Root keys must precede the parameter tables.
  * `name` and `script` are required; `description` and `output` are optional, and unknown keys are ignored.
  * `output` is `"normalized"` (`"normalised"` is also accepted, case-insensitively) or `"elevation"`. Loading into Custom without it keeps the current Script output setting; standalone library tools default to normalized. UI saves write the current output setting.
  * Parameters are `float`, `integer`, or `choice`, with valid unique script identifiers that cannot shadow inputs/functions/constants/reserved words. Numeric parameters require `control` (`slider`, `spin`, `text`), `min < max`, and a valid `default`; numeric strings and TOML numbers are accepted. Integers use 32-bit bounds. Floats optionally use linear (default) or logarithmic scale; logarithmic bounds must be positive. Float slider bounds are limited to half the maximum finite double magnitude.
  * Choices require a nonempty array of unique strings and a matching string default; scripts read the selected string by name. An optional `label` changes display text without changing the script identifier.
  * Optional float `units` references a choice parameter with exactly `["Kilometres", "Miles"]`. Storage, bounds and script values stay in kilometres; the UI converts displayed/input values when Miles is selected. Gaussian Blur uses this to preserve physical range and sigma across unit changes.
  * Single-line values are written as basic strings. Multi-line scripts are written as `'''` literal strings so the file stays readable, falling back to escaped basic strings when the text contains quotes or control characters.
  * Files are written to a temporary file and renamed, so a failed save never truncates an existing script.
  * `BrushScriptLibrary::Scan` loads every `.toml` file in a folder, sorted by name, and reports files that fail to parse instead of aborting.
  * The application's library folder is the source tree's `assets/brushes/` directory (`OSWALD_BRUSH_SCRIPT_DIR`), set with `UIManager::SetBrushScriptDirectory`.
  * Brushes is populated alphabetically from compilable files, followed by Custom, Refresh brushes, and Brush errors when needed. Invalid files/scripts, duplicate names, and the reserved name `Custom` are skipped with diagnostics. An empty/broken library still leaves Custom usable. No brush is active until selected.
  * Refresh rebuilds library tools with their declared defaults while retaining Custom's instance, draft, compiled script, and control values. Save to library also refreshes Brushes. Refresh is disabled during a stroke. Files are read directly from the source library, not copied into build resources.
  * The Custom panel lists the library with each script's description, and has Load, Refresh, Name and Description fields.
  * Save to library writes `<name>.toml`, with unsafe file-name characters replaced by `_`, and asks before replacing an existing file.
  * Import... and Export... use the project file browser to read or write a script anywhere.
  * Loading or importing replaces the editor's name, description, draft, behavior metadata and parameter controls/defaults, plus output mode when present, then compiles the script. A script that fails to compile stays in the editor with diagnostics; strokes retain the last compiled script and parameters.
  * Saving/exporting writes the current draft, parameter definitions and original defaults, and behavior metadata, not current control values. Parameter definitions and behavior metadata are edited externally.
* **Noise backend**: `Noise.cpp` reuses thread-local native FastNoise2 Simplex, Value, White, FractalFBm and FractalRidged nodes. Value uses cubic interpolation. Native fractal sums are divided by total octave amplitude and clamped to [-1, 1]. Both halves of a uint64 seed are folded into FastNoise2's 32-bit seed as `low32 + high32 * 0x9e3779b9` modulo 2^32; collisions are unavoidable and patterns differ from the original in-house backend.
  * `fbm`, `billow`, `valuefbm` and `ridged` take `(x,y,z,frequency,lacunarity,persistence,octaves)`. Legacy nine-argument ridge scripts must remove offset/gain arguments; those controls and the Value interpolation selector no longer exist.
  * FastNoise2 uses float coordinates. Fractal frequency/lacunarity/persistence must be finite and nonnegative, octaves 1-16, with float-representable lacunarity/persistence, per-octave coordinates within +/-1e8, and total amplitude within half the maximum finite float.
  * `spectral(x,y,z,frequency,exponent,resolution)` uses FastNoise2 White samples and the existing periodic 3D FFT filter/cache. Frequency is in (0, 1e6], exponent in [-4, 8], and resolution is a power of two in [8, 128]. Domain warping uses the new Simplex backend. Saved terrain is not regenerated merely by opening a project.

The single hover readout reports the cumulative elevation through the active layer,
including visible layers below it and any in-progress brush preview, but excluding
layers above it. Painting and filters still edit the active layer's raw values;
composition does not modify the stored layer data.

In the Layers panel, the active layer has a white card border rather than an
asterisk in its name. Double-clicking a name opens an inline editor; the layer
properties dialog also permits renaming. Both displays stay synchronized,
including the properties draft, and valid edits commit on focus loss. Empty and
duplicate names are rejected and reported. Each card and its Properties dialog
provide opacity, the primary (selected-region) colour map, and the blend mode.
Each card places these controls alongside their labels. The primary colour-map
combo shows the map's gradient, with its name available on hover.
The primary map is also used when there is no selection; the other map applies
to unselected points when a selection exists. Opacity blends each layer's
colourmapped result over the lower colours or background; it does not change
data values, including at 0%. Hover, composite data exports and Merge Down use
the full elevation blend independently of opacity; layer export remains raw.
Custom currently renders as Replace; its enabled `...`
button is reserved for future configuration.

---

## 4. Spherical Poisson-Delaunay Grid Model

### 4.1 Uniform Spherical Poisson Sampling

Each candidate is drawn uniformly by sampling its vertical coordinate and longitude independently:

$$z = 2u - 1, \qquad \theta = 2\pi v, \qquad u,v \sim \operatorname{Uniform}(0,1)$$

$$\mathbf{P} = \begin{pmatrix}\sqrt{1-z^2}\cos\theta \\\sqrt{1-z^2}\sin\theta \\z\end{pmatrix}$$

Candidates are accepted only when their chord distance from every existing
site is at least the Poisson exclusion radius. A spatial hash accelerates this
test. For $N$ requested sites, the minimum spacing is

$$s = (0.78 - 0.16J)\sqrt{\frac{4\pi}{N}}, \qquad J \in [0,1]$$

Higher $J$ permits closer neighbors and therefore a more variable random
pattern. A fixed seed makes sampling reproducible. Optional Lloyd passes run
after sampling to improve Voronoi-cell regularity.

### 4.2 Topological Data Structure & Half-Edge Graph

Vertices are linked into a convex spherical triangulation. The topology is stored as a **Spherical Half-Edge Graph**:

```cpp
struct GridVertex {
    glm::vec3 position;  // Position vector on S^2 (|P| = 1.0)
    float elevation;     // Terrain elevation (-32767.0 to +32767.0)
    float selectionWeight; // Per-vertex selection mask [0.0, 1.0]
};

struct HalfEdge {
    int32_t originVertex;
    int32_t twinEdge;
    int32_t nextEdge;
    int32_t faceIndex;
};
```

Because the mesh forms a closed 2D manifold in $\mathbb{R}^3$, neighborhood traversals (e.g., flow routing or slope calculation) cross boundaries continuously without special case logic or border-stitching lookups.

Phase 2 computes the convex hull with Qhull's reentrant API (`qhull Qt`).
For unit-sphere points enclosing the origin, its triangular facets form the
spherical Delaunay mesh. Faces are wound outward; each has three half-edges
with reciprocal twins and a three-edge `nextEdge` cycle. Triangle indices are
stored in the same order for later GPU upload. A valid grid has $2N-4$ faces
and $6N-12$ half-edges. Generation rejects an incomplete or open hull rather
than publishing a partially valid model.

Each vertex also stores a selection weight in [0, 1]. Snapshots track whether
a selection is active separately from the weights: no active selection leaves
brushes unrestricted, while an active all-zero mask prevents edits. Radius
selection uses geodesic distance and a linearly feathered outer ring; polygon
selection evaluates a spherical polygon against each vertex. Clear, invert,
and selection strokes are undoable.

### 4.3 Metric Distance Scaling

Rather than measuring distances in pixels or cell array steps, spatial dimensions are calculated directly in real-world kilometers or miles on $S^2$. The physical arc distance $d$ between two points $\mathbf{P}_1, \mathbf{P}_2$ is defined by:

$$d = R \cdot \arccos(\mathbf{P}_1 \cdot \mathbf{P}_2)$$

where $R$ represents the planet's mean radius in kilometers ($R = 6,371\text{ km}$ by default).

---

## 5. Adaptive Regional Level-of-Detail (LOD) Strategy

To support high-detail local mapping in regions of interest while maintaining a low memory footprint across unmapped or flat ocean basins, `oswald-gis` implements an adaptive regional LOD system.

### 5.1 Dynamic Refinement Protocol (Subdivision)

1. **Region Selection**: The user defines a spatial selection domain on the globe using the radius or polygon selection tools.
2. **Local Point Insertion**: `Mesh -> Refine Selection` considers faces with interpolated centroid selection weight at least 0.5. It skips faces smaller than half the area-weighted median selected-face area, so small, already-dense boundary triangles do not accumulate extra sites when a coarsened region is refined. If no centroid is selected, faces incident to a selected vertex can seed a tiny selection. Each eligible face receives one spherical face-centroid site.
3. **Cavity Re-triangulation**: Small batches insert each site incrementally into the spherical convex hull, removing visible facets and connecting their horizon to the new site. Larger batches are triangulated together with Qhull. Both paths produce a closed, outward-facing mesh.
4. **Data Transfer**: Elevation and selection weight are interpolated from the parent face using planar barycentric coordinates at the ray/triangle intersection:

$$\text{Elevation}(\mathbf{P}_{\text{new}}) = w_A \cdot \text{Elev}(A) + w_B \cdot \text{Elev}(B) + w_C \cdot \text{Elev}(C)$$

$$\text{SelectionWeight}(\mathbf{P}_{\text{new}}) = w_A \cdot s_A + w_B \cdot s_B + w_C \cdot s_C$$

### 5.2 Dynamic Coarsening Protocol (Simplification)

1. **Decimation Selection**: `Mesh -> Coarsen Flat Selection` first removes eligible vertices created by refinement in the selected region, restoring the prior site density. Otherwise, it preserves the selected-region seam and replaces flat selected interior sites with approximately half as many area-weighted Poisson-spaced spherical samples. New samples use wholly selected faces and maintain a 1.35-spacing buffer from fixed sites to avoid an edge-density spike.
2. **Attribute Transfer & Hole Triangulation**: New sites inherit elevation and selection weight from their source face; Qhull rebuilds the spherical Delaunay hull with the original exterior and seam vertices fixed.
3. **Constrained Relaxation**: Two damped spherical Lloyd steps move only selected interior vertices. Unselected vertices and the selection boundary remain fixed; the hull is rebuilt after each step.
4. **Seamless Manifold Maintenance**: The rebuilt mesh is checked for a closed half-edge topology and a convex outward hull, avoiding T-junction cracks or visual gaps.

Both operations publish new immutable snapshots and are undoable/redoable. The refinement API can optionally cap inserted points, while the default UI action processes every eligible face at the selected area's coarser scale. Coarsening can also be explicitly limited; the default preferentially reverses refinement and otherwise regenerates the selected interior at lower density.

---

## 6. Spatial Indexing Engine (`nanoflann` k-d Tree)

Unstructured point clouds lack direct 2D matrix indexing `[row][col]`. To enable real-time coordinate inspection, raycasting, and GIS raster sampling, `oswald-gis` integrates `nanoflann`—a header-only C++ library providing zero-copy 3D k-d tree indexing over `std::vector<GridVertex>`.

### 6.1 Zero-Copy Adaptor Implementation

```cpp
#include <nanoflann.hpp>
#include <vector>
#include <glm/glm.hpp>

struct PointCloudAdaptor {
    const std::vector<GridVertex>& points;

    inline size_t kdtree_get_point_count() const { return points.size(); }

    inline float kdtree_get_pt(const size_t idx, const size_t dim) const {
        if (dim == 0) return points[idx].position.x;
        if (dim == 1) return points[idx].position.y;
        return points[idx].position.z;
    }

    template <class BBOX>
    bool kdtree_get_bbox(BBOX&) const { return false; }
};

using KDTree3D = nanoflann::KDTreeSingleIndexAdaptor<
    nanoflann::L2_Simple_Adaptor<float, PointCloudAdaptor>,
    PointCloudAdaptor,
    3, // 3D Spatial Dimensions (X, Y, Z)
    std::size_t
>;
```

### 6.2 Query Workflows

* **Nearest-Neighbor Lookups ($O(\log N)$)**: Maps geographic coordinates $(\text{Lat}, \text{Lon})$ or mouse raycasts to the closest vertex in microseconds.
* **Radius Searches**: Retrieves all vertex indices within a specified physical arc radius $r_{\text{world}}$ for regional sculpting brushes and selection masks. Cost is output-dependent, not purely $O(\log N)$.

### 6.3 Phase 2 Model API and Ownership

`SphericalGrid` is implemented in `include/SphericalGrid.hpp` and
`src/SphericalGrid.cpp`. Construction and `GenerateGrid(GridOptions)` accept
1,000 to 1,000,000 points, Poisson variability in [0, 1], and an explicit
32-bit seed. Defaults are 10,000 points, variability 0.5, and seed 42.
Candidates are sampled uniformly over the sphere and rejected when too close
to accepted points. Elevations start at zero. Positions are stored as
`glm::vec3`, accurate to float precision.

`GetSnapshot()` returns a shared, immutable `SphericalGridSnapshot`, exposing
`GetVertices()`, `GetHalfEdges()`, and `GetTriangleIndices()`. Each snapshot
owns its vectors and zero-copy k-d tree; it cannot be copied or moved.
Generation builds a complete replacement before atomically publishing it.
Existing readers retain their previous data and index; failed regeneration
leaves the last valid snapshot intact. Concurrent generators are allowed,
with the last completed publication becoming current. Readers must retain
their snapshot handle while using references to its arrays.

Snapshot queries are safe concurrently:

* `FindNearest(direction)` normalizes a finite, nonzero 3D direction and returns
  a vertex index using float Euclidean chord distance on the unit sphere.
* `FindWithinRadius(direction, arcRadius)` uses the planet's configured radius
  in kilometres. The three-argument overload takes an explicit radius and uses
  arc radius and planet radius in the same physical unit (kilometers by
  default). It converts arc to chord distance for k-d tree candidates, then
  filters in double precision using angular distance. The boundary is
  inclusive, indices are sorted ascending, and radii at or beyond half the
  circumference select the whole globe.

Invalid parameters throw `std::invalid_argument`; geometry/index failures
throw `std::runtime_error` with Qhull diagnostics on stderr. The application
reports startup exceptions and exits unsuccessfully. Selection-driven local
refinement and flat-region coarsening are implemented as described above.

---

## 7. Graphics & Render Pipeline (OpenGL 4.5 & GLSL)

The rendering engine utilizes OpenGL 4.5 Core Profile with Direct State Access (DSA) to minimize driver overhead and state management complexity.

### Hardware renderer startup

Before initializing GLFW/EGL on Linux, the application and cursor profiler probe
the default OpenGL 4.5 context in an isolated subprocess. An accelerated default
is retained, preserving the platform/driver's hardware-adapter choice. If the
default fails or identifies software rendering (including llvmpipe/softpipe),
startup probes vendor manifests in the configured EGL search directories plus
`/etc/glvnd/egl_vendor.d` and `/usr/share/glvnd/egl_vendor.d`. The first working
hardware vendor is selected for this process and inherited worker processes;
software is retained only if no hardware candidate works. These probes are not
a throughput ranking of multiple hardware GPUs.

Subprocess isolation matters because EGL caches vendor discovery; trying another
vendor after initializing EGL in the application would be too late. Each probe
has a ten-second timeout. Failed and rejected candidates are logged, and the real
application context logs its OpenGL vendor, renderer and version. Software use
has an explicit performance warning. OpenGL 4.5 remains required.

Explicit driver/device environment choices (`__EGL_VENDOR_LIBRARY_FILENAMES`,
`DRI_PRIME`, NVIDIA offload/GLX selection, Mesa driver override or forced software)
take precedence. A vendor *directory* override alone is not treated as an
instruction to use software: for example, Conda's restricted
`__EGL_VENDOR_LIBRARY_DIRS` must not hide a working system GPU driver. No system
configuration is rewritten and no particular vendor library filename is
hard-coded. Software-rendering responsiveness is deferred in the
[backlog](./oswald-gis-backlog.md#software-rendering-responsiveness).

### 7.1 GPU Buffer Initialization

The following is a simplified DSA layout example, not the current renderer's
complete buffer allocation. The implementation uses separate position,
elevation, selection and index buffers, per-layer elevation buffers, and a
compute-output buffer for composed elevations.

```cpp
GLuint vao, vbo, ebo;
glCreateVertexArrays(1, &vao);
glCreateBuffers(1, &vbo);
glCreateBuffers(1, &ebo);

// Upload Vertex Attribute Buffer
glNamedBufferData(vbo, vertices.size() * sizeof(GridVertex), vertices.data(), GL_DYNAMIC_DRAW);
glNamedBufferData(ebo, indices.size() * sizeof(uint32_t), indices.data(), GL_DYNAMIC_DRAW);

// Configure Vertex Array Attributes via DSA
glEnableVertexArrayAttrib(vao, 0); // Position (vec3)
glVertexArrayAttribFormat(vao, 0, 3, GL_FLOAT, GL_FALSE, offsetof(GridVertex, position));
glVertexArrayAttribBinding(vao, 0, 0);

glEnableVertexArrayAttrib(vao, 1); // Elevation (float)
glVertexArrayAttribFormat(vao, 1, 1, GL_FLOAT, GL_FALSE, offsetof(GridVertex, elevation));
glVertexArrayAttribBinding(vao, 1, 0);

glVertexArrayVertexBuffer(vao, 0, vbo, 0, sizeof(GridVertex));
glVertexArrayElementBuffer(vao, ebo);
```

### 7.2 GLSL Shading Pipeline

The GLSL 450 core orthographic globe pipeline uses
[globe_vertex_only.vert](../shaders/globe_vertex_only.vert) and
[globe.frag](../shaders/globe.frag). Equirectangular projection instead uses
[globe.vert](../shaders/globe.vert), [globe.geom](../shaders/globe.geom),
and the same fragment shader; its geometry stage handles seam wrapping.
The separate
[elevation.comp](../shaders/elevation.comp) shader composes visible layers;
`wire.vert`/`wire.geom`/`wire.frag` render the optional wireframe.

Selection weights are uploaded as a separate per-vertex attribute and passed
to the fragment shader. With an active selection, the shader blends from the
selected palette at weight zero to the unselected palette at weight one. The
initial palettes are [grayscale.map](../assets/colormaps/grayscale.map) and
[default.map](../assets/colormaps/default.map), respectively. Each palette has
its own stop list and is evaluated at the same elevation.
Without an active selection, the unselected palette is used everywhere.
Brush edits multiply their falloff by the active selection weight.

The vertex shader passes object-space position to the fragment shader. The
fragment shader derives latitude and longitude there, then draws antialiased
parallels and meridians, with brighter Equator and Prime Meridian lines.
Angular spacing is inversely proportional to zoom, keeping the visible grid
density approximately stable while zooming. A view-dependent blue rim tint
adds atmospheric edge glow.
Graticule lines are antialiased to approximately one pixel, light grey by
default; the Equator and Prime Meridian are white by default. Both RGB colours
are configurable in `File -> Settings`.

Colour values and stop positions are external shader data, not GLSL constants.
Each palette is uploaded as a dynamic RGBA32F 1D texture storing merged colour
and alpha breakpoints. The fragment shader binary-searches the texture and
interpolates adjacent colours and alpha. `View -> Legend` lists `.map` files
from the configured colour-map directory and changes the unselected and
selected palettes independently without rebuilding the mesh or shader.
Elevation is clamped to [-32767, +32767]. Zero is treated like any other
elevation: there is no ocean/land split or implicit sea-level threshold.

### 7.3 External Colour-Map Format

[default.map](../assets/colormaps/default.map) retains the original colours,
with an explicit narrow blue-to-green transition. Each map contains a single
list of elevation/RGB stops and optional independent alpha stops:

```text
# elevation red green blue
interpolate true
-32767 0.02 0.08 0.25
-1 0.15 0.55 0.65
0 0.18 0.48 0.18
13106.8 0.72 0.68 0.42
26213.6 0.45 0.38 0.30
+32767 0.95 0.95 0.98
alpha -32767 0.0
alpha 0 0.5
alpha 32767 1.0
```

Elevations are finite values in [-32767, +32767], nominally in feet, and may
be fractional. Each colour line accepts three or four finite normalized RGB(A) floats
in [0, 1], three or four decimal byte integers in [0, 255], or one hexadecimal
`RRGGBB` or `RRGGBBAA` colour (case-insensitive, without a prefix). For example, `0000FF`,
`0 0 255`, and `0.0 0.0 1.0` all specify pure blue. A decimal point or exponent
in any component selects normalized floats for that line;
otherwise all components are decimal bytes (`0 0 1` means blue intensity 1/255).
Encodings may differ between lines. Values may be separated by any whitespace,
including spaces and tabs. Hex colours must be a single token. The
list needs at least two strictly increasing elevations, with endpoints exactly
-32767 and +32767. No stop at zero is required, and any colour transition may
be placed at any elevation. Blank lines and `#` comments (including trailing
comments) are supported. Section headers, extra fields, missing endpoints,
and invalid numbers are explicit errors with the file path and line number.
Separate `alpha elevation opacity` lines preserve independently positioned alpha
markers; elevations must be strictly increasing and opacity is a normalized
number in [0, 1]. Alpha is interpolated linearly and clamped outside the first
and last marker. Do not mix separate alpha lines with inline RGBA values.
Legacy RGB-only maps default to fully opaque.
`interpolate true` (the default when omitted) blends RGB between stops;
`interpolate false` holds each stop colour until the next elevation. Alpha
continues to interpolate linearly in either mode.
The colourmap editor supports up to 64 colour stops and 64 alpha markers.
Maps with more than 64 colour or alpha stops can be loaded for rendering but
cannot be opened in the editor; they are rejected without discarding stops.
The globe composites map alpha with layer opacity. Image and colour layer exports
preserve transparency in PNG, BMP, TGA and TIFF, with invalid pixels transparent.

`ColorMap::Load(path)` parses and validates the file without an OpenGL context.
`ColorMap::GetStops()` and `GetAlphaStops()` expose the ordered independent tracks.
`GlobeRenderer::SetColorMap(map)` replaces the unselected palette texture;
`SetSelectionColorMap(map)` independently replaces the selected palette
texture. Maps must fit the GPU's 1D texture-size limit, which is checked
explicitly. Failed file loading does not change the active renderer palette.

### 7.4 Renderer Lifecycle and Viewport

`GlobeRenderer` owns the shader program, VAO, vertex buffer, index buffer, and
both colour-map textures through RAII. Construct, upload, draw, and destroy
it on the thread with its OpenGL 4.5 context current. Destruction occurs before
the GLFW window and context are destroyed, including startup failure paths.
Shader compilation/linking errors include driver logs; OpenGL operation errors
are surfaced as exceptions and the application reports them on stderr.

`UploadGrid(snapshot)` uses the model's render indices. `UploadMesh(vertices,
indices)` also accepts replacement elevation-bearing arrays, without modifying
the immutable model snapshot. Inputs are checked for finite positions and
elevations, complete triangles, valid indices, and buffer size limits.

`Draw(framebufferWidth, framebufferHeight)` establishes depth testing,
back-face culling, an orthographic projection, and a Z-up view from negative Y.
Projection bounds preserve the globe's circular silhouette and fit it within
both portrait and landscape framebuffers. Zero-sized framebuffers are skipped
while minimized; negative sizes and drawing before mesh/palette upload are
errors. The caller clears colour and depth each frame. Rotation and zoom are
implemented by `CameraController`: the caller supplies the current model matrix
and zoom. Equirectangular mode renders a longitude/latitude map with horizontal
wrapping and bounded latitude, rather than a circular globe.

---

## 8. User Interface & Controller Specification

### 8.1 Menu Bar & Dialog Layout

Dear ImGui provides the main application interface overlay.

```
+-------------------------------------------------------------------+
| File                                                              |
|   ├── Open           (Ctrl+O)                                     |
|   ├── Save           (Ctrl+S)                                     |
|   ├── Save As...     (Ctrl+Shift+S)                               |
|   ├── Export                                                     |
|   ├── Planet...                                                  |
|   ├── Open Raster... (Ctrl+Shift+O)                               |
|   ├── Settings...                                                 |
|   └── Exit                                                        |
+-------------------------------------------------------------------+
```

The main menu also includes `Select -> Radius Selection`, `Polygon Selection`,
`Clear Selection`, and `Invert Selection`. Save an active mask with
`Save selection as extent`, then select it from the `Select extent` submenu.
Named extents are ordered, uniquely named, stored with the project, and restored
when the project is reopened. `Manage extents...` supports drag reordering,
renaming, and confirmed deletion. Applying an extent replaces the current mask
and creates one undoable selection edit. If mesh geometry changes, saved masks
are remapped to the current vertices by nearest spherical vertex.
Radius selection has outer-radius
and feather controls. Brush and radius-selection outer radii are capped at
500 km (about 310.7 miles) in their panels, because interactive brushes are for
local edits; large areas are filled by other means. Polygon selection accepts globe clicks and finishes on
a double-click or Enter; Escape cancels it.
With either Select tool active, an unshifted left-click on empty viewport space
outside the globe clears selection and any unfinished polygon. UI-captured
clicks and clicks outside the viewport leave selection unchanged. Clearing is
undoable and keeps the Select tool active.
Hold Shift when starting a radius stroke or placing the first polygon point
to add to the existing selection instead of replacing it. Overlapping weights
combine by taking their maximum, preserving feathering without accumulation.
Shift-clicks outside the globe leave the selection unchanged.

Radius-selection calculations run on a per-stroke CPU worker against an immutable
snapshot. Each queued dab captures its center and radius/falloff/unit settings;
the worker owns the mask and applies accepted dabs in order. As with terrain
brushes, the queue permits 64 pending dabs plus one executing dab. Overflow warns,
finishes accepted work, and requires mouse release before another stroke.
Release (including release while the UI captures the mouse) drains the queue and
commits one undoable selection change. CPU polygon classification and additive
mask merging also run on a worker; explicit GPU polygons retain their isolated
worker context. Empty-viewport clicks clear selection through the CPU worker too.

The UI consumes an initial float-weight mask and a merged changed-vertex mailbox.
It uploads changed contiguous selection-buffer ranges without reconstructing the
full `GridVertex` array for each preview. Stored selection remains unchanged until
owner-thread commit. Rendering, navigation, selection controls, rings and hover
readouts remain available; conflicting edits and automation admission are gated
through completion. Discard drops queued dabs and ignores the executing result
after it finishes; shutdown discards and joins. Errors and stale document, mesh,
revision or active-target results are reported rather than committed. Worker
timings/counts are delivered through the mailbox to the UI profiling sink.
Snapshot capture, preview publication/validation and OpenGL uploads, wireframe
weight reconstruction, and final model/history updates remain UI/render-thread
work. CPU selection menu commands, raster stamps and paste/transforms are separate
paths. `background_selection_ui` covers preview isolation, ordered captured settings,
replacement/additive masks, release draining, bounded queues, responsive frames and
navigation, gating, failure/discard/staleness, no-op strokes, undo/redo and shutdown;
renderer tests compare sparse uploads (including cached wire weights) with full uploads.

`Select -> By value...` replaces selection using the current elevation range.
The dialog accepts bounds in [-32767, 32767], labelled "Between" and "and"
to the left of the number boxes, and a feather
percentage f in [0, 100]. Full selection extends from the midpoint (100-f)% toward
each bound; the remaining intervals taper linearly to zero at the bounds.
Values outside the range are unselected. At 0% the entire inclusive range has
full weight with hard edges; at 100% selection tapers from full weight at the
range midpoint to zero at both bounds. Equal bounds
select exact matches only. OK swaps reversed bounds before applying one undoable selection change without
changing elevations; Cancel or Escape dismisses the dialog without applying.

#### Planet Dialog (`File -> Planet...`)
* **Geometry tab**: Positive finite planet radius in kilometres (default 6371)
  and point count. Radius is shared by incision, brush/noise distances, Gaussian
  blur, radius selection, and their viewport rings; miles use the same radius
  converted from kilometres. Changing radius alone preserves terrain, layers,
  selection, and undo history.
* **Point Count ($N$)**: Int slider controlling target base vertex density
  ($100,000$ to $10,000,000$; default $100,000$).
  Applying a new count regenerates the grid and transfers all current elevation
  layers and selection weights by linear interpolation across the old mesh
  triangles. This preserves edits to imported terrain rather than reloading the
  raster. The change clears undo history because commands refer to the old grid.
  Planet and Settings warn before applying changes that regenerate the grid
  when there are undo or redo entries to discard.
* **Metadata tab**: Description, author, and read-only last-saved UTC date.
  Apply commits both tabs; Cancel/Escape discards pending changes.

#### Settings Dialog (`File -> Settings...`)
* **Poisson Variability ($J$)**: Float slider ($0.00$ to $1.00$); higher values allow smaller minimum spacing.
* **Apply Button**: Triggers `SphericalGrid::GenerateGrid()` and updates GPU VBO buffers.
* **Raise/Lower speed**: Positive elevation units per second, default 8192; supplied
  to scripts as `rate`. Changing only this setting preserves terrain and undo history.
* **Display colours**: Graticule/highlight and selected/unselected wireframe colours.

### 8.2 Navigation & Viewport Controls

The navigation system provides interactive orthographic globe manipulation:

* **Left-Button Drag**: Reserved for editing, including moving or copying a selection; never pans or rotates the view.
* **Mouse Wheel**: Adjusts orthographic zoom scale factor smoothly.
* **Middle-Button Drag**: The only drag gesture that rotates the globe, regardless of the selected tool.
  Pitch is clamped to $[-1.45, +1.45]$ radians ($\sim \pm 83^\circ$), and
  UI mouse capture is respected. Middle and right clicks do not clear selection;
  only an uncaptured left click without Shift on empty viewport space clears it.
* **Double Click (Left Button)**: Casts an orthographic ray from cursor screen space into 3D world space. If the ray intersects unit sphere $S^2$, the controller smoothly rotates the globe to center the clicked coordinate.

`View -> Projection` switches between Orthographic and Equirectangular.
In Equirectangular view, middle-button dragging pans, longitude wraps, latitude is bounded,
the wheel scales the map, and double-click recenters geographically. Brush,
selection, and hover picking use the selected projection.

#### Selection transforms

Dragging inside an existing selection moves the active layer's data. Hold Ctrl
when starting the drag to copy instead. A move blends the source toward zero
using its selection weights; a copy leaves the source intact. Simple drags
commit on release, retain the edit buffer for repeated `Edit -> Paste`, and
restore the previous brush. Escape cancels without changing terrain or selection.
Right-clicking a selected point in the viewport opens a context menu at the
pointer with the Edit menu's actions and Transform submenu, excluding Undo and
Redo. Clicks outside the selection or over UI controls do not open it.

`Edit -> Transform` is available with an active layer and selection. Its checked
`Move`, `Rotate`, and `Scale` modes are mutually exclusive. In these modes the
preview persists between drags and while choosing another transform mode.
Move uses a four-way cursor, Rotate a circular-arrow cursor, and Scale a diagonal
resize cursor. Rotation increases clockwise by 0.5 degrees per pixel moved right
or up; scale changes exponentially by the combined right/up displacement and is
bounded to 0.01–100 times the captured size. Left/down movement reverses these
changes. Rotation and scaling use the captured selection's weighted centre.
No Shift/Alt drag or wheel modifiers are needed.

`Flip longitudes` and `Flip latitudes` reflect the captured terrain and its
feathered mask across the selection's weighted centre, along the local east-west
and north-south axes respectively. Choosing a flip starts an advanced preview if
necessary; choosing it again reverses it. Flips can be combined with each other
and with move, rotation, and scale. The reflection is applied in the captured
azimuthal-equidistant plane before rotation and scaling.

Double-click the globe to commit the advanced preview at its current position.
The transformed feathering replaces the original selection, even for a copy.
Terrain and selection changes are recorded together as one undoable action.
Undo and redo update the original target layer even if another layer is active.
Escape discards the preview and restores the previous brush and edit buffer.
Both projections use the same spherical transform and captured selection mask;
unselected holes remain excluded from the mask.

Clipboard capture and final paste/transform calculation use CPU workers. Copy,
cut, clear and drag capture read immutable snapshots and copied active-layer
values/validity; weighted-center calculation, source projection, mask/holes,
spatial-index construction and source clearing happen off-thread. Placement
captures an immutable shared edit buffer, scale/rotation/flips/center and source
weights; destination projection, interpolation, feathered blending, validity,
transformed selection and no-op detection also happen on the worker. Ordinary
no-op pastes add no history; advanced transforms retain their one-command
terrain-plus-selection history behavior.

The UI polls preparation without waiting and validates document identity,
document/mesh revisions and active-layer identity before publishing any clipboard,
preview state or undoable edit. Editing and automation admission remain gated
through capture/placement completion. Navigation, rendering and hover continue;
pointer tracking and the projected preview mesh remain UI/render work during
interactive positioning. A mouse release during capture is recognized when
positioning resumes, rather than leaving a drag stuck. Escape/Discard drops the
private result after calculation finishes; cancellation/failure/staleness
restores previous tools and the previous clipboard for selection transforms.
Failures are shown in the project error dialog as well as the Edit/context menu.
Application shutdown joins outstanding jobs without committing them.

Edit buffers are shared as immutable data after capture. Their 256x256 preview
pixels are sampled on a worker; GL texture creation/upload/deletion stays on the
render thread. Preview work is bounded to one job, and superseded buffers/pixels
are rejected, including when Escape restores a previous clipboard. Capture
copies, picking/hit tests, pointer math, preview drawing, final model/history
publication and render uploads remain UI-side. `background_paste_ui` covers
thread ownership, held workers/responsive frames/navigation, admission gates,
clipboard/preview parity, captured placement settings, release during capture,
copy/move/transform masks, cancellation/staleness/errors, NoData/no-op,
undo/redo, preview invalidation and shutdown. Existing `edit_buffer_drag_ui` and
`affine_transform_ui` retain their exact terrain/selection and interaction checks
in both viewport projections.

### 8.3 Consistent UI Controls

Use the same widget type and presentation wherever the same kind of value is
entered, whether in a dialog or a parameters panel. In particular, elevation
values in [-32767, +32767] use float sliders with the same supported range.
Script controls use their TOML datatype, control, label and scale, with numeric
validation before values reach the active script. Use the same
consistency rule for other data types and ranges rather than introducing a
different widget style for equivalent values.

### 8.4 Brushes Menu and Custom Editor

The Brushes menu (formerly Tools) is data-driven from `assets/brushes/*.toml`; see Section 3.1 for
validation, refresh, parameter binding, and application modes. The shipped
definitions replace all eight original menu tools:

| Tool | Definition | Application |
| --- | --- | --- |
| Elevation Brush | [elevation.toml](../assets/brushes/elevation.toml) | Direct height; Replace/Minimum/Maximum choice |
| Raise/Lower Brush | [raise_lower.toml](../assets/brushes/raise_lower.toml) | Continuous delta using `rate * elapsed * intensity / 100` |
| Simplex Noise | [simplex.toml](../assets/brushes/simplex.toml) | Normalized fBm, optional billowed output |
| Value Noise | [value.toml](../assets/brushes/value.toml) | Normalized Value fBm with amplitude |
| Ridge Noise | [ridge.toml](../assets/brushes/ridge.toml) | Normalized native ridged fractal |
| Power-Law Spectral Noise | [spectral.toml](../assets/brushes/spectral.toml) | Normalized periodic spectral field |
| Gaussian Blur | [gaussian_blur.toml](../assets/brushes/gaussian_blur.toml) | Direct Gaussian neighbourhood height |
| Clamp | [clamp.toml](../assets/brushes/clamp.toml) | Direct height clamped between ordered parameter bounds |

Other valid library files also appear in Brushes. Custom is a separate persistent
editor/tool, not a file-backed preset name. Definitions and defaults are edited
externally; Custom still permits editing/compiling the script body and saving
or exporting its definition. Per-tool values are independent. Refresh resets
library tools to file defaults, but does not replace Custom's state.

Every scripted brush panel includes **Fill selection**. `UIManager` copies the current
`BrushSettings` with `coverage=BrushCoverage::Selection`, then calls the same
brush `Apply` pipeline once with `elapsed=1`. The shared weighting code visits
every selected vertex, using only its selection weight (or weight 1 everywhere
if selection is inactive), bypassing radius searches and radial falloff. An empty
active selection changes nothing. Scripts retain the configured radius but receive
distance zero because a selection fill has no brush centre. Continuous scripts
therefore apply one second at their configured rate/intensity. Gaussian/spectral
sampling, seed, output operation/range, and parameters are otherwise unchanged.
The action edits only the active layer and commits one `BrushStrokeCommand` when
values change, supporting undo/redo. Script evaluation uses immutable pre-fill
values and stages updates before writing; failures are reported in the panel
without partial edits. The button is disabled during a stroke or without an
active layer.

With the pointer outside UI controls, Alt+wheel multiplies the brush radius by
1.1 per upward wheel step (and divides it by 1.1 per downward step); Ctrl+wheel
adjusts falloff by 5 percentage points per step, within the panel's ranges.
Alt takes precedence when both are held. Radius selection retains Shift+wheel
for radius and Ctrl+wheel for falloff, with Shift taking precedence.

In the brush parameters panel, select a slider, spin box or choice and use
Shift+wheel or horizontal wheel input to adjust it, including with the pointer
over the globe. Up and Down adjust the selected control while the panel has
keyboard focus. Numeric adjustments are clamped to the control's range;
integer and choice controls advance one item per whole step, linear float
controls use one percent of their range, and logarithmic sliders step in log
space. Text fields retain their normal editing behavior. Unmodified vertical
wheel input still zooms outside UI controls.

### Raster Stamp

Brushes -> Raster Stamp applies a raster once per click to the active layer; dragging
does not repeat it. Select a file using the text field or raster browser. Source
dimensions are preserved; luminance uses Rec. 709 and maps to the ordered
Between/And elevation range. Int16 and Float32 elevation TIFFs are normalized
from the supported elevation range. Replace, Add, Subtract, Minimum and Maximum
use the same destination and clamping rules as noise brushes.

Stamp application runs on a CPU worker with an immutable terrain/selection snapshot,
copied validity/settings, captured center, and shared immutable source/mask images.
Terrain extraction, candidate searches, spherical projection, sampling/blending,
validity updates and change detection happen on the worker. The UI polls without
waiting and publishes one undoable command only if the captured document, mesh,
revision and active layer still match. No-op stamps add no history. While a stamp
is pending, conflicting edits/automation and stamp controls are gated, but
rendering, middle-button navigation, zoom, hover and the cursor preview continue.
There is one in-flight stamp, not a click queue; dragging/holding does not repeat
it. Discard ignores the private result after computation finishes; shutdown joins
without committing. Failures/stale results appear in the tool panel, or the project
error dialog if the panel was closed.

Image loading/decoding and preview-pixel generation also use CPU workers. Original
image samples remain unchanged and shared by captured jobs, so replacing a source,
mask or settings cannot change an in-flight stamp. Only one preview calculation is
in flight; intervening changes invalidate its result and coalesce into the next
preview. OpenGL texture creation/upload/deletion and cursor mesh drawing stay on
the UI/render thread. Snapshot capture, validity capture, and final model/history
publication/uploads remain UI-thread work; paste/transforms are a separate path.
`background_stamps_ui` covers held completion/responsiveness, gates, captured
image/settings, cancellation/staleness/errors, no-op/NoData, undo/redo, all
projection/mask/blend combinations, superseded preview pixels, load failures and
shutdown. Existing stamp UI tests retain click/drag, preview and scale assertions.

The selected projection may be orthographic, azimuthal equidistant, or
equirectangular on the project's spherical planet. Scale is kilometres, miles,
or degrees per pixel; changing units preserves the physical scale. Degrees
measure projected distance in units of the planet's radius (one degree is
radius times pi/180); the spherical footprint depends on the projection.
If the planet radius changes while degrees are selected, the angular scale is
preserved. Positive rotation is clockwise. With the pointer outside UI controls,
Alt+wheel rotates the stamp by 5 degrees per wheel step, wrapping through
+180/-180 instead of zooming. Equirectangular stamps do not rotate and their
edges follow parallels and meridians; Alt+wheel leaves their rotation unchanged
and does not zoom. Projection regions outside the valid hemisphere, antipode or
latitude range are clipped. Mask choices are none, source alpha, luminance of
a separate same-sized image, or rectangular-edge falloff. The falloff percentage
sets the width of the fade as a fraction of each half-dimension. Mask weight
and selection weight are multiplied once. Stamps stage edits before committing
one undoable command.

Shift+wheel multiplies the stamp's distance-per-pixel scale by 1.1 per upward
step and divides it by 1.1 per downward step;
Ctrl+wheel adjusts its falloff by 5 percentage points, including when a
different mask is selected. Shift takes precedence over Ctrl and Alt; Ctrl
takes precedence over Alt.

The image preview follows the pointer whenever it is over the globe, including
while moving or dragging. It uses the same inverse projection, footprint and
mask as stamping, rendered as a textured spherical mesh. For preview only,
images larger than 512 pixels are downsampled; the application samples the
original image. Invalid files, missing alpha, mismatched masks and invalid
settings are reported in the tool panel.
Failed browser loads reopen the raster browser with the error and current
directory/selection preserved.
Straight-alpha stamp TIFFs must be stripped 8-bit RGB/grayscale or 16-bit grayscale;
unsupported layouts report an error rather than discarding transparent colour.

---

## 9. Data Ingestion & Cartographic Raster Pipeline

When the user selects an equirectangular image file via `File -> Open Raster...`
(`File -> Open` opens an `.oswald` project):

1. **Raster Loading**: The image is loaded into host memory (via `stb_image`) and scaled to a standard 2:1 aspect ratio format.
2. **Luminosity Extraction**: Pixel RGB values are converted to normalized luminosity $L \in [0.0, 1.0]$:

$$L = 0.2126 \cdot R + 0.7152 \cdot G + 0.0722 \cdot B$$

3. **Elevation Mapping**: Luminosity is mapped to Float32 elevation values in
   $[-32767, +32767]$ (not quantized to signed integers). Supported Int16/Float32
   TIFF elevations instead retain their numeric samples; see Section 10.6.

$$\text{Elevation} = -32767.0 + L \cdot (65534.0)$$

4. **Grid Populating**: For each Poisson-sampled vertex $\mathbf{P}_i = (x, y, z)$:
   * Calculate geographic coordinates: $\text{Lat} = \arcsin(z)$, $\text{Lon} = \arctan(y, x)$.
   * Map $(\text{Lat}, \text{Lon})$ to normalized image pixel coordinates $(u, v) \in [0, 1] \times [0, 1]$.
   * Bilinearly sample the image luminosity and assign the calculated elevation to $\mathbf{P}_i$.
   * Upload updated elevation array to GPU VBO via `glNamedBufferSubData`.

---

### 9.1 Absolute Magnitude Noise

`Filter -> Absolute Magnitude Noise...` opens an amplitude slider from 0 to
500 feet (default 100). Each Apply draws independent uniform random offsets
between minus and plus the amplitude, converts feet to metres (`1 ft = 0.3048 m`),
and adds each offset multiplied by the vertex's selection weight. With no active
selection, all vertices have full weight; an active empty selection changes
nothing. This operates on the current selection, not the history of Fill edits,
and affects underwater elevations too.

Final elevations are clamped to `[-32767, 32767] m` after feathering. Apply records
one undoable edit on the active elevation layer; redo restores the exact same
random result. Zero amplitude is a no-op. Cancel/Escape discards pending edits.

### Value mapping

`Filter -> Map values...` uses the Unlicense-licensed ImCurve editor to map input values (horizontal) to
output values (vertical), both from -32767 to +32767. The initial curve is the
identity. Click the preview to open the ImCurve editor; double-click to add a
point, drag points, right-click a point to change its interpolation, and use
Delete to remove selected points. Close the curve editor and select Apply.
Inputs outside the first and last points use the nearest endpoint. Points must
have distinct input values.

The mapping applies to the active elevation layer in the background. An active
selection blends the mapped value by its weight; no-data vertices are preserved.
Apply creates one undoable edit if anything changes, and Cancel makes no
document changes. The curve is reset to identity when the dialog is reopened.
When the GPU backend is selected, this filter still computes on the CPU.

### 9.2 Basin Filling

`Filter -> Erosion -> Fill basins...` immediately runs the spherical priority-flood
operator from Section 2.1 of the [erosion functional spec](./oswald-gis-erosion-functional-spec.md)
on the active elevation layer, as one undoable edit. With no active selection it
processes the globe; otherwise unselected vertices remain fixed drainage outlets
and selection weights blend the filled elevations. Feathering intentionally
partially fills basins rather than guaranteeing complete drainage.

Vertices at or below sea level are fixed sinks, preserving the sea floor. If
there are no ocean or unselected outlets, all vertices tied at the global minimum
are used as sinks. Propagation follows the spherical Delaunay half-edge graph,
including across the poles and longitude seam. Flat or depressed terrain is
raised by `0.0001 m` above its resolved neighbor, or one Float32 representable step
when that increment would round away. If drainage would exceed the supported
`32767 m` elevation limit, the operation reports an error without applying changes.

### 9.3 Stream Power Incision

`Filter -> Erosion -> Incise flow...` opens a parameter dialog for a single pass of
Section 2.2 of the [erosion functional spec](./oswald-gis-erosion-functional-spec.md).
Defaults are incision rate `C = 1 m/pass`, reference runoff `Aref = 1`, flow
exponent `m = 0.5`, slope exponent `n = 1`, uniform precipitation `P = 1` per
vertex. Planet radius comes from `File -> Planet... -> Geometry` (default
`6371 km`), not this filter's dialog. Reference runoff must be positive;
the other parameters may be zero but not negative. All must be finite.

Each non-sink vertex routes to its steepest strictly downhill Delaunay neighbor,
using great-circle distance and slopes in metres per kilometre. Runoff starts at
`P` per vertex (vertex-count units when `P = 1`) and accumulates from highest to
lowest elevation. Incision uses the original slopes and accumulated runoff:
`C * (A / Aref)^m * S^n`. Changes are simultaneous, not affected by processing order.

Sink and selection rules match basin filling: vertices at or below sea level
and unselected vertices are fixed terminal outlets; unselected terrain does not
supply upstream runoff to the selection. With no outlets, tied global minima
are fixed sinks. Feathered selections blend the final incision, not runoff.
Local pits and flats without strictly downhill neighbors remain unchanged;
basin filling is a separate, optional preparatory operation.

The filter can carve land below sea level, but never changes existing ocean
sinks. Target elevations are clamped to `[-32767, 32767] m` before selection
blending, consistent with the Fill filter. Invalid parameters or numeric overflow
are reported in the dialog without changing terrain. Apply records one undoable
edit on the active elevation layer; Cancel leaves terrain untouched.

### 9.4 Precipiton Diffusion

`Filter -> Erosion -> Precipiton diffusion...` opens a parameter dialog for a
single pass of Section 2.3 of the erosion functional spec. The diffusion
coefficient defaults to `k = 1 km/pass`, may be zero, and must be finite and
non-negative. Great-circle neighbor distances use the planet radius set in
`File -> Planet... -> Geometry`.

For every non-sink vertex, the filter computes the distance-weighted Laplacian
from the original elevations across its Delaunay 1-ring and applies
`k * sum((z_neighbor - z_current) / distance)` simultaneously. Ocean-level or
underwater vertices and unselected vertices are fixed; when no such outlets
exist, tied global minima are fixed. Feathered selections blend the final
diffusion. Updated elevations are clamped to `[-32767, 32767] m`. Invalid
parameters or numeric overflow leave terrain unchanged; Apply creates one
undoable active-layer edit and Cancel has no effect.

### 9.5 Thermal Weathering

`Filter -> Erosion -> Thermal weathering...` opens a parameter dialog for a
single pass of Section 2.4 of the erosion functional spec. The angle of repose
defaults to `35 degrees`, accepts finite values in `[0, 90)`, and is typically
between `30 and 40 degrees`. Neighbor edge lengths use great-circle kilometres
from the configured planet radius.

Each Delaunay edge is considered once using the original elevations. For an
edge whose gradient exceeds `tan(theta)`, the filter transfers half the excess
height from the higher vertex to the lower vertex:
`0.5 * (high - low - distance * tan(theta))`. Per-vertex transfers accumulate
and apply simultaneously. Sea-level/ocean sinks, unselected vertices, and
global-minimum sinks when no other outlets exist remain fixed. Feathered
selections blend the resulting displacement; elevations are clamped to
`[-32767, 32767] m`. Invalid settings or numeric overflow leave terrain
unchanged; Apply creates one undoable active-layer edit and Cancel has no effect.

### 9.6 Glacial Erosion

`Filter -> Erosion -> Glacial erosion...` runs one configured glacial pass for
Sections 3.1–3.3 of the erosion functional spec. The ELA is
`equator ELA - latitude gradient * abs(latitude in degrees)` using the grid's
unit-sphere Z coordinate as latitude. The pass starts from the configured ice
thickness and applies the mass-balance equation over the selected duration;
ice thickness is clamped at zero. Defaults include a 1-year duration, no
initial ice, and the specified ice/mantle densities of 917/3300 kg/m³.

Ice surface slopes use great-circle Delaunay 1-ring distances in kilometres.
All lower neighbors contribute to the local downslope direction, while the
maximum positive slope drives Glen-law velocity and bedrock erosion. The flow
direction defines a local transverse cross-section: erosion is distributed
over the center and near-orthogonal 1-ring neighbors with the parabolic
`max(0, 1 - (r_perp / trough_half_width)^2)` weights, normalized per source
vertex. Isostatic depression is applied as `-(917 / 3300) * ice thickness`.
Mass balance, erosion, and load displacement use the original terrain and are
applied simultaneously.

All configurable rates, thicknesses, duration, and exponents must be finite
and non-negative; trough half-width must be finite and positive. As with the
other terrain erosion filters, sea-level/ocean sinks and unselected outlets
remain fixed, global-minimum sinks are used when no outlets exist, and
selection weights blend the final displacement. Elevations are clamped to
`[-32767, 32767] m`; invalid parameters or numeric overflow leave terrain
unchanged. Apply records one undoable active-layer edit; Cancel leaves terrain
untouched.

When the GPU compute backend is selected, glacial erosion uses separate
mass-balance, surface, flow/rate, gather-spread, and final-displacement
dispatches with double-precision intermediate values and edge distances. The
dialog's Preview temporarily updates the active layer without adding history;
changing a parameter or pressing Cancel restores the saved terrain, and Apply
stores the preview as a single undoable edit.

When GPU compute is selected, raster import uploads the source samples as an
`R32F` texture and samples vertices with longitude wrapping, latitude clamping,
and bilinear interpolation. UV coordinates are prepared in double precision on
the CPU; the compute shader fetches the four surrounding texels and interpolates
them to retain CPU-compatible sampling at sharp raster transitions. Raster
export computes equirectangular pixel directions, nearest-site elevations,
colour-map values, and optional selection blending on the GPU. A coarse CPU
nearest-site seed grid initializes a GPU greedy walk over the spherical
Delaunay 1-ring; the CPU import and export implementations remain available
when the GPU backend is not selected.

GPU value/clear/invert selection, polygon selection, raster import and raster
export now use asynchronous preparation, like GPU filters. GLFW creates/destroys
each hidden context window on the UI thread; the worker binds that isolated
context, constructs/destroys its `ComputeContext`, dispatches and reads back,
then detaches before completion. No render-context buffers or live model objects
are shared with the worker. Selection and import capture immutable snapshots,
copied validity, parameters and paths; exports additionally capture detached
elevations/validity and copied colour maps. Raster loading, sampling, output
encoding and file writes run on the export/import worker.

The UI polls without waiting, gates conflicting edits and automation, and keeps
rendering/navigation available. Selection/import completion validates the
document revision, mesh revision and active-layer identity, then publishes one
undoable command. Cancel discards their result once calculation finishes; it
does not interrupt GPU dispatch. Export writes the captured data without
changing history and is not cancellable once started. Shutdown joins outstanding
jobs. Errors return to the value-selection/raster dialog or Project Error rather
than being silently ignored.

Context creation, model capture (including export composition), command commit
and rendering uploads remain UI-thread work. Rendering itself, including the
layer-compositing compute shader used by `GlobeRenderer::Draw`, remains on the
render context; this is not a background editing operation. GPU memory telemetry
also remains a cached rendering-device query, not compute preparation. The
histogram compute API currently has no application caller; its GPU execution
is exercised through the worker in `background_gpu_ui`. That test also covers
thread/context ownership, responsive frames, edit gating, cancellation/staleness,
selection parity, import undo/redo and byte-identical raster exports.

---

## 10. CMake Configuration & Directory Layout

### 10.1 Directory Layout

```
oswald-gis/
├── CMakeLists.txt
├── roadmap.md               # Implementation roadmap
├── docs/                    # Architecture, erosion, tectonic and GPU compute papers
├── include/                 # Public model, renderer, controller and scripting headers
├── src/                     # Implementations, main.cpp and internal file helpers
├── tests/                   # CPU tests plus hidden-context GPU/UI integration tests
├── shaders/                 # Globe/wire vertex, geometry, fragment shaders; elevation.comp
└── assets/
    ├── colormaps/           # External selected/unselected colour palettes
    └── brushes/             # TOML scripts supplying Brushes menu entries
```

`include/` and `src/` include Layer, SphericalGrid, ProjectFile, ElevationRaster,
BrushTool, SelectionTool, Filter, Noise, CameraController, GlobeRenderer,
ScriptEngine, ScriptedBrushTool, BrushScriptFile, RasterFileBrowser and UIManager.
`ScriptParameter.hpp` defines the shared parameter metadata/value types;
`UndoStack.hpp` provides command history. GLAD and fetched dependencies are
generated/populated inside the build directory.

### 10.2 Production CMake Configuration

The maintained build configuration is [CMakeLists.txt](../CMakeLists.txt).
It pins the dependencies in Section 2.1 via `FetchContent`, generates GLAD,
builds `imgui_lib` with the GLFW/OpenGL3 backends, and exposes `oswald_model`
as an OpenGL-independent C++20 library. The `oswald_gis` executable links the
model and graphics dependencies. `spherical_grid_tests` links only the model
and thread library; no display is needed to run the model tests.
FastNoise2 is linked privately by `oswald_model`, with its tools, tests and
utility executables disabled and `FASTNOISE2_STRICT_FP=ON`. Its pinned FastSIMD
dependency provides CPU SIMD dispatch.
TIFF image I/O additionally requires a system libtiff development package
(`libtiff-dev` on Debian/Ubuntu, `libtiff-devel` on Fedora, or `libtiff` via
Homebrew). CMake discovers it with `find_package(TIFF REQUIRED)` and links
`TIFF::TIFF`; a nonstandard installation can be selected with CMake's
`TIFF_INCLUDE_DIR` and `TIFF_LIBRARY` cache variables.
16-bit PNG export also requires libpng (`libpng-dev` on Debian/Ubuntu,
`libpng-devel` on Fedora, or `libpng` via Homebrew), discovered with
`find_package(PNG REQUIRED)`.

`oswald_view` builds the renderer; the OpenGL-independent colour-map loader and
stop interpolator live in `oswald_model` for use by both rendering and RGB export.
exprtk is fetched as a header-only `exprtk` INTERFACE target and is included
only by `src/ScriptEngine.cpp` in the `oswald_scripting` library, keeping its
large compile cost in one translation unit. The scripting library links
`oswald_model` for the shared noise primitives and also contains the
`ScriptedBrushTool`. toml++ is fetched as a header-only INTERFACE target and is
included only by `src/BrushScriptFile.cpp`, also in `oswald_scripting`.
`script_engine_tests`, `scripted_brush_tool_tests` and `brush_script_file_tests`
cover the engine, brush and script files without a display.
`noise_tests` compares the wrappers against native FastNoise2 and checks seed
handling, ranges, validation and thread isolation. Scripted brush tests compile
all shipped definitions and compare all eight replacements with native reference
tools, including selection weights, tapered strokes, continuous deltas,
Gaussian distance units, spectral fields and domain warping.
Shaders and all `.map`
files in `assets/colormaps` are copied at configuration time into the build's
`resources` directory. Editing a source shader/map triggers CMake regeneration
on the next build.
The executable uses the configured absolute resource path, independent of the
working directory. Relocatable installation/resource discovery is not yet
implemented; moving the build requires reconfiguration.
Brush TOML files are read at runtime from the configured absolute source path
`OSWALD_BRUSH_SCRIPT_DIR`, currently `assets/brushes/`, rather than the copied
shader/colourmap resources.

Qhull uses the reentrant static target `qhullstatic_r`. Its source directory
is excluded from the default build, so only linked targets are built, not its
standalone tools or unused C++ wrapper (which uses pre-C++20 constructor syntax).
The application and model remain C++20. The top-level build sets
`CMAKE_POLICY_VERSION_MINIMUM` to at least 3.10 for fetched dependencies that
declare older policy versions. Qhull is configured
before nanoflann so the dependencies share an uninstall target without a
name collision. Upstream examples and tests for nanoflann remain disabled.

### 10.3 Phase 1 Build and Run

The application creates an OpenGL 4.5 core-profile window and renders the
generated globe with its UI. Configure and build it with:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/oswald_gis
```

GLAD is generated during CMake configuration for the OpenGL 4.5 core profile.
On Linux, GLFW also needs the development packages for at least one supported
window-system backend (X11 or Wayland).

The bottom status bar refreshes in the same frame as a committed undoable edit,
undo, redo, or history reset (including grid replacement), and once per second
otherwise. CPU RAM and GPU VRAM show system and rendering-device used / total
memory in MiB. CPU RAM counts reclaimable memory as available; GPU VRAM
requires the driver's `GL_NVX_gpu_memory_info` extension. Oswald RAM shows the
process's resident memory on Linux, which can stay flat when the allocator
reuses memory. Terrain buffers shows the size of the application's OpenGL
terrain buffer allocations, not their physical VRAM residency. The undo and
redo counts show changes to history independently of allocator behavior.
Unavailable memory readings are labeled as such.

#### Debugging in VS Code

Install the C/C++ and CMake Tools extensions and GDB. Open the project folder,
run `CMake: Configure`, select the Debug build variant and `oswald_gis` as the
launch target. In Run and Debug, select **Debug Oswald GIS** and press F5.
The workspace launch configuration builds the application before starting GDB
and resolves its executable path through CMake Tools.

The workspace uses Ninja in `build/ninja`, separate from command-line builds in
`build`. Install Ninja (`ninja-build` on Ubuntu). This keeps both the main CMake
cache and FetchContent dependency caches on the same generator. When changing
generators, use a new build directory rather than reusing existing caches.

Use this application launch configuration rather than **Debug Active File**
on `CMakeLists.txt`: the CMake script is not the application executable.
Native GLFW backend dependencies and an OpenGL 4.5-capable display are still
required to run the application.

### 10.4 Phase 2 Verification

The application opens its window before generating the default model on a
worker thread. A progress window remains responsive during generation; Cancel
or closing the window stops startup after the current generation stage. On
success the application prints the vertex and face counts and renders the
model in the viewport.

```bash
cmake --build build/ninja --target oswald_gis spherical_grid_tests
ctest --test-dir build/ninja -R '^spherical_grid$' --output-on-failure
ctest --test-dir build/ninja -R '^spherical_grid_scale$' -V
```

`BUILD_TESTING` defaults to ON. The focused test checks spherical-area
uniformity, Poisson minimum spacing, unit lengths and seeded reproducibility,
zero elevations, outward winding,
Euler counts, reciprocal twins, closed vertex fans, the spherical Delaunay
condition, brute-force nearest/arc query agreement, inclusive radius
boundaries, invalid inputs, and snapshot lifetime during concurrent reads
and regeneration. The `scale`-labeled test validates the maximum 1,000,000
points with maximum Poisson variability, including topology and a spatial query.

### 10.5 Phase 3 Verification

```bash
cmake --build build/ninja
ctest --test-dir build/ninja -R '^(color_map|globe_renderer)$' --output-on-failure
```

`color_map` is a CPU-only parser/validation test. `globe_renderer` is labeled
`gpu` and requires an available display and OpenGL 4.5 context. It uses a hidden
GLFW window and framebuffer pixel reads to verify the globe/background, original
palette colours and interpolation across sea level, elevation clamping, live
palette replacement with different stop counts and positions, mesh re-upload,
and circular aspect-correct rendering after resizing. It also exercises missing
and invalid shader files, shader linking failures, and invalid renderer inputs. GPU context failure is
reported as a test failure, not silently skipped. On headless systems run CPU
project tests with
`ctest --test-dir build/ninja -R '^(spherical_grid(_scale)?|color_map)$' --output-on-failure`.

### 10.6 Phase 4 and 5 Verification

`File -> Open Raster...` (or Ctrl+Shift+O) opens an in-app file dialog. It starts in
the working directory and remembers the last browsed folder. Use Up to navigate
to the parent folder, or select a folder and choose Open Folder. Open loads the
selected image; Enter or double-click also opens folders and files. Refresh
reloads the folder listing; Cancel or
Escape closes the dialog without changing the raster. The listing shows folders
and supported PNG, JPEG, BMP, TGA, TIFF (`.tif`/`.tiff`), PSD, GIF, HDR, PIC,
and binary PPM/PGM/PNM images, including uppercase extensions.
Navigation and decoding errors appear in the dialog. TIFF uses libtiff's
RGBA decoder (unsigned integer imagery, including grayscale and RGB, converted
to 8-bit channels before Rec. 709 luminance); other formats use stb_image.
Single-band, stripped, black-is-zero Int16 and Float32 TIFFs are instead read
as direct elevations, retaining precision through resampling and grid sampling.
Valid samples must be finite and in [-32767, 32767]. Numeric TIFFs may use a
GDAL_NODATA tag, and image alpha zero is treated as no data. Nonzero alpha is
treated as valid; interpolated values exclude no-data samples.
TIFF orientation tags are honoured for unrotated images; rotated orientations,
unsupported numeric layouts, corrupt images, and TIFFs exceeding
32768 pixels per side or 128 Mi pixels are rejected explicitly.
Import treats every image as a full-world equirectangular raster:
GeoTIFF tags and sidecars are not used to crop or reproject.
Regional/projected GIS rasters must first be converted externally.
The selected image is resampled to a 2048 x 1024 equirectangular
luminosity raster. The app maps longitude periodically across the image seam,
clamps latitude at the poles, bilinearly samples each spherical vertex, and
maps luminosity to elevations in [-32767, 32767]. Changing point count in the
Planet dialog resamples the current edited terrain layers, not the original
raster. Changing sampling parameters in Settings can still reload the raster. Raster
elevation replacement publishes a new immutable model snapshot and updates the
renderer elevation buffer with `glNamedBufferSubData` without re-uploading
positions or triangle indices.

---