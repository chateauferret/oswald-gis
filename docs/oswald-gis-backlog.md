1. **Vector layers: minimum viable product**. Import, display, identify, digitize, save, and export points, lines, and polygons independently of terrain mesh topology. The detailed requirements and open behavioural decisions are in the [vector-layer specification](./docs/oswald-gis-vector-layer-requirements.md). Implement in the following order. Complete the applicable `B-*` decision placeholders in section 6 of that document before implementing each affected step; these are not permission to choose silent defaults.

   1.1. **Coordinate, geometry, and scope contracts**

      (a) Use GeoJSON coordinate order `[longitude, latitude]` in degrees. Use shared geographic conversion helpers consistent with the existing Z-polar raster convention: for angles in radians, unit position is $(\cos\phi\cos\lambda,\cos\phi\sin\lambda,\sin\phi)$. Resolve the existing map-display longitude-origin difference explicitly rather than introducing a vector-specific rotation. Test known locations across import, display, hover, and export in both projections.
      (b) Support Point, MultiPoint, LineString, MultiLineString, Polygon, and MultiPolygon, including polygon holes. Define mixed collections, null/invalid geometry, external IDs, extra coordinates, and attribute policies before implementation (B-01, B-02).
      (c) Define imported/exported edge semantics, coincident/antipodal endpoints, ring orientation, and the supported spherical polygon domain (B-03, B-04). One gnomonic plane is valid only for a suitable region within an open hemisphere. Either split unsupported extents into valid patches or reject them explicitly under the agreed MVP limits.
      (d) Define measurable geometry, rendering, and interaction acceptance criteria and fixtures, including antimeridian and polar cases (B-13).

   1.2. **Vector model, mixed-layer integration, persistence, and undo**

      (a) Store authoritative geometry in double precision with explicit multipart/ring structure, stable internal feature IDs, and a typed, nullable attribute table. Keep geometry independent of terrain refinement. Store derived tessellation, spatial indexes, and OpenGL resources in disposable caches, not as authoritative model data.
      (b) Generalize layer ownership and shared metadata without applying raster-only tools, elevation blending, resampling, or colour maps to vectors. Reuse the current Layers list, Properties panel, naming, visibility, active-border, and menu conventions; do not replace them with a separate tree UI.
      (c) Define vector duplication, deletion, merge, export, reorder, selection, and active-tool capabilities, including their relationship to requirement 24 (B-06, B-07). Vector opacity is visual alpha, not elevation-result interpolation. Render vectors above composited terrain, ordered within the vector overlay passes; complete alpha/order details in B-05.
      (d) Extend project persistence to geometry, attributes, and styles, preserving existing projects. Integrate changes with undo/redo transactions. Complete save-state, compatibility, undo, and import/cache lifecycle decisions before implementation (B-09 to B-11).

   1.3. **GeoJSON import/export and attribute validation**

      (a) Use `nlohmann/json` to read/write FeatureCollections with all six supported geometry types and the agreed typed-property and source-ID policies. Report malformed, unsupported, or out-of-domain data explicitly; apply the limits and failure/partial-import policy in B-01, B-02, and B-11.
      (b) GeoJSON geographic mapping is not general CRS transformation. Define interoperability and fictional-planet semantics, including great-circle export approximation if applicable, in B-03 and B-12. Defer GDAL/OGR and PROJ until additional formats or actual CRS transformations are required.
      (c) Test geometry/attribute round trips, validation errors, and external GeoJSON interoperability before connecting asynchronous or cached rendering paths.

   1.4. **Direct rendering: points, lines, then polygon patches**

      (a) Render points with screen-sized symbols and lines with tessellated triangle ribbons or equivalent portable expansion. Provide basic per-layer point size, stroke colour, pixel width, fill colour/opacity, and layer opacity. Define joins, caps, antialiasing, units, and ranges in B-05. Attribute-driven widths belong to requirement 26, not basic adjustable width.
      (b) Subdivide spherical arcs with explicit coincident/antipodal handling. Project validated polygon patches to a suitable local plane and triangulate with `mapbox/earcut.hpp`, retaining holes and shared boundaries. Subdivide fill interiors as well as edges so chords do not disappear into the globe, within B-13 tolerances.
      (c) Support Orthographic and Equirectangular projections, including seams, depth, and transparent overlay ordering. Use projection-appropriate bias and depth testing; polygon offset alone does not solve line/point depth conflicts. The current globe is not elevation-displaced; future high-relief draping is outside this MVP.
      (d) Do not reject an entire horizon-crossing feature because some vertices are on the far side. Use conservative visibility tests and correct clipping/depth behaviour; do not apply globe-horizon rejection in Equirectangular mode. FBO texture overlays are optional future derived caches, not a second mandatory polygon pipeline.

   1.5. **Style controls and feature identification**

      (a) Expose the basic styles from 25.4 in the existing Layers/Properties UI, keeping both views synchronized.
      (b) Identify the nearest eligible feature geometry in screen space, not merely its nearest vertex or centroid. Highlight it and show its typed attributes. Complete selection, visibility, hit tolerance, and overlap rules in B-07.
      (c) Keep attribute-driven styles, full attribute tables, and labels in requirement 26.

   1.6. **Spatial acceleration, snapping, and digitizing**

      (a) Retain the terrain nanoflann index and use independent point indexes for vector vertices. Use conservative 3D R-tree or BVH bounds for extended features/segments/patches, followed by exact geometry tests. Bounds must include curved extents and polygon interiors. A point k-d tree is not a substitute for feature-extent indexing.
      (b) Convert viewport queries to conservative candidate searches, then project candidates and test the actual pixel threshold and visibility. Define snapping targets, threshold, tie-breaking, and hidden-side eligibility in B-08.
      (c) Place nodes by projection-appropriate viewport-to-sphere mapping, with live arc/polygon previews. Implement point, line, and polygon creation using the agreed finish/cancel, vertex-editing, validation, and undo behaviours (B-04, B-09, B-14). Editing and index/cache updates must remain consistent.

   1.7. **Correctness, performance, and acceptance**

      (a) Test both projections, seam/horizon crossings, poles, holes, multipart geometry, degenerate/antipodal segments, and explicit handling of unsupported global polygons.
      (b) Verify feature IDs, typed/null attributes, source-ID policy, project persistence/backward compatibility, GeoJSON round trips, and complete undo/redo.
      (c) Verify mixed-layer commands/tool gating, synchronized controls, feature selection versus raster masks, opacity/order, finish/cancel, and snapping at the exact pixel threshold and tie boundaries.
      (d) Verify terrain refinement leaves authoritative vectors unchanged; editing, import, and undo invalidate only the relevant derived caches.
      (e) Establish visual-error, depth-artifact, picking, memory, and frame-time thresholds in B-13, then measure against representative datasets. Add batching, conservative culling, and cached simplification without changing source geometry. Do not promise zero flicker at every possible camera setting.

2. **Vector styling, labeling, tables, and terrain conversion: post-MVP**. This replaces the vector specification's former "Phase 14" references. Basic single-symbol styling, adjustable pixel width, identification, and layer controls remain in requirement 25; do not reimplement them here. The detailed deferred capabilities and decision placeholders are in sections 3 and 6 of the [vector-layer specification](./docs/oswald-gis-vector-layer-requirements.md).

   2.1. **Categorized symbology**. Style features by discrete attribute values using configurable category-to-symbol mappings. Complete B-15 before implementation.

   2.2. **Graduated symbology and data-driven widths**. Map numeric attributes to colour ramps, classes, and optionally feature-specific line widths. Retain the basic pixel-width renderer from 25.4. Complete B-15 for classification, missing values, legends, and width rules.

   2.3. **Feature labels**. Display attribute-driven labels anchored to features, with projection-appropriate visibility, horizon/seam handling, scale rules, and collision handling. Label visibility is part of this requirement, not a separate MVP label requirement. Complete B-16. Curved path labels remain a separately scoped extension under B-16.

   2.4. **Attribute table**. Add a sortable/filterable table linked to feature selection, using the existing typed attributes and inspector. Complete read/edit, filtering, and selection behaviour in B-17.

   2.5. **Vector-to-elevation rasterization**. Burn vector points, paths, or polygons into an elevation layer through an explicit undoable conversion; never mutate authoritative vectors as a side effect of display. Complete value, width, coverage, selection, blend, and target-layer semantics in B-18.

3. Classification layer type
4. Climate and biome maps
5. Water maps
6. Integrate TerrainDiffusion
7. Help
8. Tectonic features

## Windows deployment: after Linux automation

**Deferred:** Linux is the primary development and initial acceptance environment,
not the intended exclusive deployment platform. Address Windows once the Linux
implementation and release gate in [requirements 25–31](../roadmap.md) are working.
Windows support is not currently certified. Keep shared model, operations, history
and protocol contracts platform-independent while implementing Linux first.

1. **Native build and dependencies.** Establish Windows 11 x64 with Visual Studio
   2022/MSVC, CMake 4+ and Ninja as the initial validation target. Supply pinned
   libtiff/libpng dependencies (for example via vcpkg), consistent architecture and
   runtime settings, and validate FetchContent dependencies. Add native Windows CI
   for builds and focused portable CPU tests. Cross-compilation does not replace
   native runtime validation.
2. **Graphics and desktop behavior.** Retain GLFW/GLAD/OpenGL 4.5 Core. Require a
   compatible GPU/vendor driver, not Microsoft's basic display driver. Report
   context-creation failures clearly. Test Intel/AMD/NVIDIA where available, DPI
   scaling, input, resize and suspend/resume. GPU/UI acceptance needs an appropriate
   Windows machine; a hosted CI build alone cannot certify rendering.
3. **Relocatable packaging.** Install executable, dependent DLLs, shaders, palettes
   and shipped brushes without source/build absolute-path dependencies. Locate
   resources relative to the executable, not the working directory. Use Windows
   user-data locations for writable libraries/settings/logs/caches; package the
   applicable Visual C++ runtime. Test a clean machine without development tools.
4. **Filesystem correctness.** Audit Unicode/spaces, drive/UNC paths, filename case
   collisions, long-path policy, locks and cleanup. Verify atomic replacement of
   existing files on the selected Windows implementation/filesystem, including
   failure when an output is open. Preserve old files on failed saves; never use
   delete-first replacement. Check manifests/sidecars and partial-export cleanup.
5. **Platform services.** Replace Linux `/proc` memory queries with
   `GlobalMemoryStatusEx`/`GetProcessMemoryInfo` adapters. Review other OS-specific
   assumptions without introducing platform dependencies into terrain algorithms.
6. **Automation transport.** Add Windows named pipes behind the Linux transport
   abstraction, with current-user access control and remote-client rejection.
   Preserve identical framing, version negotiation, credentials, limits and
   authorization. Choose/test a Python named-pipe adapter (standard-library
   `ctypes` or an explicitly declared optional dependency); `oswald.connect()`
   remains transport-independent. Securely store paired profiles with Windows ACLs.
7. **Runner lifecycle.** Launch interpreters without shell construction or secrets
   in arguments. Use protected credential delivery and Job Objects or equivalent
   process-tree management. Revoke commit authority before stopping the runner;
   cancel editor-side native jobs separately. Test crash/disconnect/child cleanup.
8. **Python, QGIS and AI environments.** Support managed and explicitly selected
   Windows environments, including QGIS's own interpreter through the pure-Python
   client. Negotiate protocol compatibility rather than editor/Python ABI matching.
   Scientific/AI packages and GPU inference remain optional; document Windows
   wheel/device compatibility and test precision/CRS round trips separately.
9. **Test parity and certification.** Port Bash/AWK profiling validators to a
   cross-platform implementation or explicitly record gaps. Cover filesystem,
   permissions, IPC, cancellation, undo/redo, persistence, Unicode and symlink policy,
   UI/GPU behavior, and clean installation. Publish Windows support only after
   native acceptance evidence, not merely because dependencies support Windows.

This checklist defers implementation, not portability-conscious API design.
It does not require a second terrain model or a separate Windows public API.

## Software-rendering responsiveness

Retain software OpenGL as a functional fallback, but defer dense-grid performance
work. The 2026-12-17 hover measurements at 2M sites found approximately 326 ms
frames on llvmpipe, unchanged with the tooltip disabled, versus 60 Hz
display-synchronized frames on the available NVIDIA adapter. Nearest-site lookup,
tooltip composition and terrain-buffer telemetry each took microseconds.

Investigate retaining the rendered globe image while only tooltip/cursor rings
move, rather than redrawing the entire dense scene. Invalidate for camera,
projection, framebuffer size, terrain and selection previews/commits, layers,
colourmaps, graticule, density and wireframe changes. Preserve live painting,
selection and paste feedback; test both projections and NoData. Consider culling
or display-only LOD for navigation if caching alone is insufficient. Establish
frame-time, memory and image-equivalence acceptance targets using the 100k/2M
tooltip-on/off profiler before implementation. This must not reduce authoritative
terrain resolution or compromise editing/picking correctness.
