# Vector Layer Functional Requirements & Integration Roadmap for `oswald-gis` / `Calenhad`

## 1. Scope, Status, and Architecture

This specification accompanies [roadmap requirements 25 and 26](../roadmap.md). Requirement 25 is the vector MVP: import, display, identify, digitize, persist, and export point, line, and polygon features. Requirement 26 contains deferred attribute-driven styling, labeling, attribute tables, and vector-to-elevation conversion. The former "Phase 14" entries now refer to requirement 26; they do not refer to roadmap requirement 14.

**Status: design draft, not implementation-ready.** Section 6 records behavioural decisions for the owner to complete before the affected implementation step. `TBD` entries are unresolved requirements, not implied defaults. The roadmap supplies the implementation sequence; this document supplies the contracts, capability details, and decision register.

Retain the C++20/OpenGL 4.5 Core renderer and existing Dear ImGui layer UI. Authoritative vector geometry is independent of the terrain's Poisson-Delaunay mesh and its refinement. Share appropriate layer metadata, but do not treat vectors as elevation arrays. Rendering, spatial indexes, and tessellation are derived caches. S2 is not a foundational dependency or a replacement for existing nanoflann indexing.

## 2. Geometry and Rendering Contracts

### 2.1 Coordinate and Edge Conventions

- GeoJSON coordinate arrays are `[longitude, latitude]` in degrees, not latitude first. Convert angles to radians for trigonometry.
- Use the existing Z-polar geographic convention for unit-sphere positions:

  $$\mathbf{p} = (\cos\phi\cos\lambda,\ \cos\phi\sin\lambda,\ \sin\phi)$$

  Here $\phi$ is latitude and $\lambda$ is longitude. Physical planet radius is separate from the unit rendering radius. Retain authoritative coordinates in double precision.
- Use shared conversion helpers. Resolve and test the existing longitude-origin difference between raster conversion and map display; do not introduce a vector-only rotation. Known locations must agree across import, hover, both projections, and export.
- Geographic-to-sphere mapping is not CRS reprojection. Basic GeoJSON does not require PROJ. Earth datum assumptions must not silently apply to fictional planets (B-12).
- Great-circle arcs are a proposed internal line interpretation, but GeoJSON segments interpolate in coordinate space. Complete B-03 for import/export semantics and approximation tolerances before implementing that interpretation.
- Define coincident and antipodal endpoint handling explicitly. SLERP must not divide by zero or choose an arbitrary antipodal path silently.

### 2.2 Direct Geometry: MVP Rendering Path

- Points use screen-sized symbols; lines use tessellated triangle ribbons or equivalent portable screen-space expansion. Do not depend on implementation-specific wide OpenGL lines or require a geometry shader.
- Basic per-layer single-symbol styling includes point size, stroke colour, adjustable pixel width, fill colour/opacity, and layer opacity. Joins, caps, antialiasing, ranges, and alpha interaction require B-05.
- Polygon fills use validated local projected patches and Earcut triangulation, including holes. One gnomonic plane works only for suitable geometry within an open hemisphere; it is not a global polygon solution.
- Complete B-04: either split global geometry into valid patches, preserving holes/shared boundaries, or establish explicit MVP limits and reject unsupported input. Earcut does not provide spherical clipping, polygon repair, or validation.
- Subdivide curved boundaries and fill interiors to meet B-13 visual-error tolerances; triangulating only original boundary vertices can produce triangles that disappear inside the sphere.
- Use projection-appropriate depth/bias and transparency handling. Polygon offset applies to polygon fill, not universally to lines/points. The current Orthographic globe is not elevation-displaced; high-relief terrain draping is future work.
- Support Orthographic and Equirectangular projections. Split/clip seams and horizon crossings correctly. Do not discard whole features based on individual far-side vertices. Horizon rejection for the globe does not apply to the flat map.
- MVP vectors form overlays above composited terrain, ordered within vector passes. Their opacity is visual alpha, not raster elevation-result interpolation. Complete the precise order/alpha contract in B-05 and B-06.

### 2.3 Optional Future Rendering Paths

Texture/FBO overlays may later cache expensive polygon rendering, but must preserve authoritative geometry and feature identity for picking/editing. They are not a second mandatory MVP pipeline and bring their own resolution, seam, filtering, and invalidation issues.

Labels belong to requirement 26.3. Start from the existing font infrastructure where suitable; SDF text, additional font libraries, and specialized label engines are options rather than mandatory dependencies.

## 3. Functional Requirements and Milestone Assignment

QGIS is a capability/interoperability benchmark, not an instruction to copy its internal implementation. All MVP capabilities below are subject to the explicit decisions in section 6.

### 3.1 Data I/O and Attributes

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-IO-01 | GeoJSON | Read/write FeatureCollections with Point, MultiPoint, LineString, MultiLineString, Polygon, and MultiPolygon. Define mixed collections, null/unsupported geometry, and failure policy in B-01. | 25.1, 25.3 |
| V-IO-02 | Additional formats | Optional GDAL/OGR support for GeoPackage, Shapefile, and other justified formats. Not required for GeoJSON MVP. | Future, separately scoped |
| V-IO-03 | Typed properties | Typed nullable string/integer/float/boolean attributes linked to stable internal IDs. Resolve missing values, schema conflicts, nested JSON, and external IDs in B-02. | 25.2, 25.3 |
| V-IO-04 | Geographic coordinates | Shared Z-polar mapping and projection adapters, distinct from general CRS transformations. Complete planet/CRS and extra-coordinate policy. | 25.1, 25.3 |

### 3.2 Spherical Geometry and Spatial Processing

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-GEO-01 | Primitive structure | All six geometry types, preserving multipart structure and polygon holes independently of terrain topology. | 25.1, 25.2 |
| V-GEO-02 | Curved edges | Explicit edge semantics, adaptive subdivision, coincident/antipodal handling, and export approximation rules. | 25.1, 25.4 |
| V-GEO-03 | Polygon fills | Validated projected patches, Earcut, and curved fill subdivision; global extent/validity policy in B-04. | 25.4 |
| V-GEO-04 | Extent indexing | Conservative 3D R-tree or BVH bounds followed by exact geometry tests. Include curved arcs/interiors in bounds. Point k-d trees do not replace this. | 25.6 |
| V-GEO-05 | Conservative visibility | Frustum broad phase and precise bound tests; optional conservative horizon rejection only where valid. Never drop partially visible features. | 25.4, 25.7 |

### 3.3 Styling and Symbology

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-SYM-01 | Single-symbol styling | Per-layer point size, stroke colour/pixel width, fill colour/opacity, and visual layer opacity in synchronized existing controls. | 25.4, 25.5 |
| V-SYM-02 | Categorized symbology | Configurable discrete attribute-to-symbol mappings; decisions in B-15. | 26.1 |
| V-SYM-03 | Graduated symbology | Numeric classification/colour ramps with missing-value and legend rules in B-15. | 26.2 |
| V-SYM-04 | Depth stability | Projection-appropriate depth/bias, transparency, seam and horizon handling, validated against B-13 criteria. | 25.4, 25.7 |
| V-SYM-05 | Data-driven line width | Attribute-dependent widths build on the basic adjustable pixel-width renderer, not a deferred replacement for it. | 26.2 |

### 3.4 Labeling

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-LBL-01 | Feature labels | Attribute-driven text anchored to features, using the style/anchor policy in B-16. | 26.3 |
| V-LBL-02 | Curved path labels | Optional later extension; explicitly scope in B-16 before implementation. | Backlog under 26.3 |
| V-LBL-03 | Label visibility | Projection-appropriate horizon/seam handling, scale thresholds, and collision/priority rules. Deferred together with labels, not an independent MVP requirement. | 26.3 |

### 3.5 Editing and Interaction

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-EDT-01 | Point placement | Projection-appropriate viewport-to-sphere mapping; preserve authoritative geographic precision. | 25.6 |
| V-EDT-02 | Line/polygon digitizing | Live previews, finish/cancel, validation, and undo transactions. Complete vertex-editing scope in B-14. | 25.6 |
| V-EDT-03 | Node snapping | Separate nanoflann vertex indexes, conservative candidate queries, exact pixel/visibility checks, deterministic tie rules in B-08. | 25.6 |
| V-EDT-04 | Undo/redo | Atomic model/style/edit operations and predictable cancellation/history behaviour as specified in B-09. | 25.2, 25.6 |

### 3.6 UI and Layer Management

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-UI-01 | Existing Layers UI | Reuse cards, Properties, visibility, renaming, active borders, and menus; define type-aware commands and reorder rules. No replacement tree/docking requirement. | 25.2, 25.5 |
| V-UI-02 | Attribute table | Sortable/filterable table linked to selection; read/edit scope and interaction in B-17. MVP identification does not require a full table. | 26.4 |
| V-UI-03 | Identify/inspector | Pick actual feature geometry in screen space, highlight it, and display typed attributes. Define visibility, overlap, and feature-selection rules in B-07. | 25.5 |

### 3.7 Integration and Interoperability

| ID | Capability | Specification | Roadmap |
| :--- | :--- | :--- | :--- |
| V-INT-01 | Vector-to-elevation conversion | Explicit undoable rasterization into an elevation layer. Complete B-18; display must not modify terrain. | 26.5 |
| V-INT-02 | GeoJSON export | Export authoritative vector data under the agreed edge/property/planet policies; do not export disposable GPU tessellation as source geometry. | 25.3 |
| V-INT-03 | Project persistence | Save geometry, attributes, IDs, styles, and agreed state; preserve legacy projects. Complete B-10. | 25.2 |
| V-INT-04 | Terrain independence | Terrain refinement does not alter source vectors. Gate raster-only operations and define mixed-layer command behaviour. | 25.2, 25.7 |
| V-INT-05 | Import/cache lifecycle | Explicit errors, resource limits, cancellation, and consistent model/index/GPU updates. Complete B-11. | 25.2, 25.3, 25.6 |

## 4. Model Boundaries and Implementation Sequence

### 4.1 Model Responsibilities

This is a responsibility contract, not a prescribed C++ API:

- **Shared layer metadata:** stable layer identity, name, visibility, and opacity with type-appropriate semantics. Refactor raster-specific blend/colour-map capabilities out of the vector-facing contract.
- **Vector geometry:** double-precision authoritative positions with distinct point collections, line parts, and polygon parts containing exterior/interior rings. Preserve the chosen coordinate/edge interpretation rather than flattening every geometry into one vertex list.
- **Feature identity and attributes:** stable internal feature IDs linked to typed nullable, contiguous attribute storage. External GeoJSON IDs require a separate explicit policy; rendering-buffer offsets are not feature IDs.
- **Project ownership:** a mixed-layer model with explicit ownership, active/selected layer identity, and capability-based dispatch. Do not force vectors into the grid's elevation-only collection.
- **Derived CPU state:** validated patches, tessellation, segment bounds, point indexes, simplified display geometry, and feature-to-draw mappings. Define invalidation on edits, import, undo, and reload.
- **Derived GPU state:** renderer-owned buffers, vertex arrays, shaders, and cache lifecycle. No OpenGL handles or render methods in the authoritative feature/layer model.
- **Controller/UI:** existing layer panels, type-aware commands, identification, digitizing transactions, and error notifications through existing application conventions.

### 4.2 Ordered Delivery and Verification

1. **25.1:** Lock coordinate/edge/domain contracts and measurable fixtures.
2. **25.2:** Implement the mixed-layer/feature model, persistence, capability gating, and undo infrastructure.
3. **25.3:** Implement validated GeoJSON import/export and typed-attribute round trips.
4. **25.4:** Render points and lines first, then projected polygon patches, in both projections.
5. **25.5:** Connect synchronized basic styles and feature identification to the existing UI.
6. **25.6:** Add extent/point indexes, exact picking/snapping, and digitizing on tested geometry operations.
7. **25.7:** Measure acceptance criteria; add batching, conservative culling, and cached simplification without changing source geometry.
8. **26:** Add categorized/graduated styles, data-driven widths, labels, tables, and vector-to-elevation conversion after their decisions are complete.

Tests accompany each step, not only the final milestone. Cover seams, poles, horizon crossings, holes, multipart geometry, degeneracy and rejected extents; exact snap thresholds and ties; mixed-layer gating; opacity/order; persistence and GeoJSON round trips; undo/cancel; cache invalidation; and terrain-refinement independence. Establish numerical, visual, and performance thresholds in B-13 before claiming acceptance.

## 5. C++ Libraries, Dependencies, and Reference Codebases

Not all entries are dependencies. Keep the MVP small and distinguish existing infrastructure, proposed additions, optional alternatives, and architectural references. Review licenses and transitive dependencies for the versions actually adopted.

| Library / codebase | Role and limits | Status / integration |
| :--- | :--- | :--- |
| [nlohmann/json](https://github.com/nlohmann/json) | JSON parsing/serialization and typed properties; not GeoJSON validation or CRS conversion. | Proposed MVP; header-only, MIT. |
| [mapbox/earcut.hpp](https://github.com/mapbox/earcut.hpp) | Planar triangulation of validated projected patches and holes; not spherical clipping/repair. | Proposed MVP polygon tessellator; header-only, ISC. |
| [Boost.Geometry R-tree](https://www.boost.org/doc/libs/release/libs/geometry/doc/html/geometry/spatial_indexes.html) | Cartesian 3D feature/segment/patch bounds for broad-phase queries; exact spherical tests remain application code. | Proposed extent index; header-only, Boost Software License. A suitable BVH is an alternative, not a second mandatory index. |
| [nanoflann](https://github.com/jlblancoc/nanoflann) | Existing terrain point queries and independent vector-node indexes. Not an extent index for lines/polygons. | Already integrated; header-only, BSD. Retain rather than replace with S2. |
| [Dear ImGui](https://github.com/ocornut/imgui) | Existing Layers/Properties controls, inspector, and later attribute table. | Already integrated compiled sources, MIT; reuse existing UI. |
| [GLM](https://github.com/g-truc/glm) and OpenGL/GLAD | Existing math and rendering infrastructure; use double-precision model coordinates and derived GPU data. | Already integrated; no new rendering engine required. |
| [GDAL/OGR](https://gdal.org/en/stable/drivers/vector/index.html) | Broad vector I/O, typed attributes, GeoPackage/Shapefile; not a renderer. | Optional post-MVP compiled library; generally MIT with component/dependency exceptions. |
| [PROJ](https://proj.org/en/stable/about.html) | Genuine CRS/datum transformation when required, normally through GDAL. Not needed for unit-sphere mapping. | Optional compiled library, MIT. Do not silently impose Earth datums on fictional planets. |
| [S2 Geometry](https://github.com/google/s2geometry) | Optional spherical containment, clipping, Boolean operations, and global geometry processing. Not required for rendering or existing point indexing. | Deferred; compiled, Apache-2.0, additional dependencies. Adopt only for demonstrated needs after representative benchmarks, not as an assumed per-frame path. |
| [libtess2](https://github.com/memononen/libtess2) | Alternative planar tessellation with contour/winding-rule support; not spherical topology. | Alternative to Earcut, not an additional default dependency; compiled C, SGI Free Software License B 2.0, minimally maintained. |
| [FreeType](https://freetype.org/) | Optional future font rasterization if existing font infrastructure is insufficient. SDF rendering is a separate choice. | Deferred compiled library; review selected license. NanoVG is not needed merely to display labels. |
| [osgEarth](https://github.com/gwaldron/osgearth) | Reference for globe feature rendering, styles, and draping; full geospatial scene/render engine. | Reference or architectural alternative, not a lightweight dependency; review component licensing before reuse. |
| [MapLibre Native](https://github.com/maplibre/maplibre-native) | Reference for GPU line rendering, symbols, labels, and styles; full vector-map renderer, not a drop-in globe overlay. | Reference or architectural alternative, not a proposed dependency; review component licensing before reuse. |

Recommended MVP additions are `nlohmann/json`, Earcut, and an extent index, alongside existing nanoflann, ImGui, GLM, and OpenGL. Do not add S2, GDAL/PROJ, both planar tessellators, or an entire rendering engine speculatively.

## 6. Behavioural Decision Placeholders

**Owner action:** complete each applicable entry before implementation. Every entry remains **TBD**; topics and options below identify questions, not selected answers. Record the chosen behaviour and measurable acceptance examples here, updating the corresponding roadmap requirement if its scope changes.

### B-01: Import geometry and collection policy (25.1, 25.3)

**Decision.** We will need mixed geometry families on the same layer so that we can easily put together a map of tectonic features, for example. Preserve mixed FeatureCollections, but provide an action which will split a vector layer into three, one for points, one for lines and one for polygons, so that we can export layers that are compatible with QGIS. The application shall reject null/empty geometry, invalid rings, and out-of-range/nonfinite coordinates. Where these occur in a file, the application shal import any objects that are valid and shall report to the user a list of those that could not be imported. For the time being, altitude and additional extra ordinates shall be ignored (this will be addressed in a future requirement).

### B-02: Attributes and feature IDs (25.1 to 25.3)

**Decision.** Define null versus missing values, mixed property types, integer range/precision, nested objects/arrays, schema/type promotion, and round-trip preservation. Define handling of absent/duplicate/string/numeric external IDs, internal-ID stability, and copied-feature IDs.

### B-03: Edge interpretation and export (25.1, 25.3, 25.4)

**Decision.** All worlds shall be modelled as spherical; oblateness 0. Vector objects shall be converted to this geometry (approximating WGS-84 as spherical is acceptable). They shall be interpreted as great-circle semantics and all points regarded as on the surface of the sphere. Lines with coincident endpoints shall be interpreted as polygons. 

**TBD:** Define seam wrapping, coincident/antipodal endpoints, geodesic export densification/tolerance, and how source geometry is preserved independently of display tessellation.

### B-04: Polygon validity and global coverage (25.1, 25.4, 25.6)

**Decision: TBD.** Specify MVP geographic limits or global patch splitting. Define antimeridian/polar/larger-than-hemisphere polygons, interior-side and winding rules, self-intersections, touching/overlapping rings, hole validity, repair versus rejection, and shared-boundary consistency. State which cases are supported and which produce explicit errors.


### B-05: Symbols, opacity, and rendering order (25.2, 25.4, 25.5)

**Decision: TBD.** Define point shapes/sizes, pixel-width range, joins/caps, antialiasing, fill/stroke alpha multiplied by layer opacity, within-layer feature/primitive order, transparent overlaps, and highlight appearance. Define depth/bias behaviour and how vector ordering above terrain maps to the Layers list.

### B-06: Layer commands and capabilities (25.2)

**Decision.** For now, access vector actions via a Vector menu; and "pens", analagous to raster "brushes" whose behaviour we'll define in TOML files in a similar way. Don't confirm duplication or deletion. 

**TBD:** merge eligibility and schema/style reconciliation, mixed-type selected-layer actions, and allowed reorder operations. Explicitly reconcile vector operations with raster-oriented requirement 24, including unsupported/disabled commands and active-layer fallback.

### B-07: Identification and selection (25.2, 25.5)

**Decision: TBD.** Define click/hit tolerance, polygon interior versus stroke picking, nearest-feature metric, overlapping-feature order/cycling, modifiers, empty-space clicks, selected-feature persistence, hidden/zero-opacity eligibility, and interaction with active layers and the independent raster selection mask.

### B-08: Snapping (25.6)

**Decision: TBD.** Define eligible layers/vertices/terrain nodes, whether edge snapping is included, enable/disable controls, exact pixel threshold and boundary inclusion, zoom/projection handling, hidden/occluded eligibility, tie-breaking, and feedback when multiple candidates are present.

### B-09: Undo, redo, and cancellation (25.2, 25.6)

**Decision: TBD.** Define transaction boundaries for import, layer commands, style/attribute changes, node placement, completed features, and vertex edits. Define undo during drawing, finish/cancel actions, tool/layer/project changes mid-edit, redo invalidation, and failed-operation behaviour.

### B-10: Project persistence (25.2)

**Decision: TBD.** Define embedded versus externally referenced vectors, schema/version migration, stored style/selection/edit state, missing source files, unsupported future data, dirty-state rules, and atomic save/load failure behaviour. Existing raster projects must continue to load.

### B-11: Import limits, errors, and cache lifecycle (25.2, 25.3, 25.6)

**Decision: TBD.** Define input size/feature/coordinate limits, synchronous versus background import, progress/cancellation, partial-result reporting, invalid-feature diagnostics, memory/GPU failure handling, and model/index/GPU publication consistency. Define when edits/reloads invalidate caches and what remains visible while rebuilding.

### B-12: Planet and CRS interoperability (25.1, 25.3)

**Decision: TBD.** Define accepted geographic ranges/conventions, Earth versus fictional-planet meaning, units/radius metadata, external GeoJSON/QGIS interoperability expectations, unsupported CRS handling, and whether future reprojection requires GDAL/PROJ. Basic angular mapping must not be presented as a datum transformation.

### B-13: Measurable acceptance and performance (25.1, 25.4, 25.7)

**Decision: TBD.** Supply datasets, hardware/viewport/zoom ranges, maximum positional and tessellation screen error, numerical round-trip tolerance, acceptable depth artifacts, picking/snapping accuracy, import/edit latency, frame-time and memory budgets. Include seams, poles, horizon crossings, holes, multipart/degenerate geometry, transparent overlaps, and terrain refinement. Unsupported cases need expected errors, not success-shaped fallbacks.

### B-14: Digitizing and vertex-editing scope (25.6)

**Decision: TBD.** Define create-layer/create-feature workflow, point/multipart/hole creation, finish gestures, ring closure/minimum nodes, preview and invalid-placement feedback, attribute entry, vertex insertion/move/delete scope, feature deletion, and editing selected versus active layers. Coordinate finish/cancel semantics with B-09.

### B-15: Advanced styles (26.1, 26.2)

**Decision: TBD.** Define category creation/order/defaults, numeric classification methods/breaks, ramps, null/out-of-range rules, legends, data-driven width units/ranges/clamping, style editing, and persistence/undo. Basic uniform pixel width remains in requirement 25.

### B-16: Labels (26.3)

**Decision: TBD.** Define label attribute/expression, anchors for each geometry family, font/script support, scale thresholds, size/orientation, collision/priority, seam duplicates, horizon/occlusion rules, and style/persistence/undo. State whether curved path labels are in scope or remain backlog.

### B-17: Attribute table (26.4)

**Decision: TBD.** Define read-only versus editable cells/schema, validation, sort/filter semantics, null display, selection synchronization, row/feature identity, large-table performance, and undo/persistence for edits.

### B-18: Vector-to-elevation conversion (26.5)

**Decision: TBD.** Define source eligibility, numeric value/expression, point/line width and units, polygon coverage/holes, raster target/new-layer choice, validity/selection weights, blend/overlap order, units/clamping, preview/cancel, and undo. State treatment of unsupported or missing attribute values explicitly.
