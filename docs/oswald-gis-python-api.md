# Proposed Python Automation API

**Status:** design proposal; none of the interfaces below are implemented.
This document complements section 11 of the
[architecture specification](./oswald-gis-mvp-architecture.md).
Names illustrate the intended public contract and may change before API v1.

The first implementation slice is frozen in the
[v1 contract and regression inventory](oswald-gis-automation-v1-contract.md)
(requirements 25.1–25.2). It takes precedence over this broader proposed surface,
including its narrower operation set and active-target/CPU-only limitations.

## 1. Goals and Non-goals

Provide readable Python macros and external clients for native Oswald operations,
QGIS interoperability, notebooks, and external terrain-generation/AI workflows.
Use one application operations service for UI and automation, preserving native
validation, selection weighting, validity, compute-backend policy, and history.

Do not replace exprtk brushes, expose C++ pointers, execute Python per vertex,
embed QGIS/model frameworks, or promise arbitrary CRS reprojection, vectors,
remote access, or headless execution in the initial API.

## 2. Client and Transport

The preferred client is a pure-Python `oswald` package. A managed runner starts a
fresh process per macro; an explicitly selected environment may be used instead.
QGIS and notebooks use the same client in their existing Python environment.
The editor does not link against CPython or require NumPy/PyTorch to start.

Initial transport: a private local Unix-domain socket on Linux, with a transport
abstraction for future platforms. Use framed, bounded JSON messages for control,
with request IDs and separate progress events. Bulk data uses explicit artifacts,
not huge JSON arrays. Do not deserialize pickle or accept executable payloads.

Handshake negotiates protocol major/minor versions, API version, capabilities,
limits, client identity, and session permissions. Reject incompatible majors;
optional features are discoverable rather than guessed. Encode uint64 seeds and
revision counters as decimal strings on the wire; Python exposes validated `int`
values without precision loss. Reject non-finite numbers and unknown settings.

A managed runner receives connection information through a protected channel.
External connection requires a user-approved pairing workflow. Socket permissions
and run/session authorization must be enforced; do not log credentials. Initial
scope is local use, not an unauthenticated network listener.

```python
import oswald

# In a managed macro, connection details are supplied by the host.
with oswald.connect() as session:
    print(session.api_version)
    print(session.capabilities())
    project = session.project.info()
    terrain = session.layers.find("Terrain")
```

An external client supplies a connection profile created by explicit pairing,
not a guessed endpoint or hard-coded secret.

## 3. Identity, Settings, and Errors

- `Session` owns a connection, not the document itself.
- `LayerRef` is an opaque document-scoped identity. Rename/reorder preserve it;
  deletion and document replacement invalidate it. Stable internal IDs must be
  introduced deliberately; persistence of those IDs is an implementation decision.
- Project, layer, job, and artifact queries return typed immutable descriptions.
- Operations use stable machine IDs, explicit target layers, and keyword settings.
  Display names are convenience lookups, not protocol identifiers.
- `project.info()` includes document identity/revision, mesh revision, planet
  radius, metadata, and active layer, if any.
- `capabilities()` reports supported operations, settings, formats, limits, and
  transaction eligibility. A supported Python package is not proof that a server
  operation exists.

Proposed exception hierarchy: `OswaldError`, `ValidationError`, `CapabilityError`,
`StaleHandleError`, `ConflictError`, `OperationError`, `CancelledError`, and
`ConnectionError`. Errors carry request/operation IDs and structured details.
Preserve Python tracebacks and report server diagnostics without leaking secrets.

Validation occurs in both client and server; the server remains authoritative.
No silent active-layer substitution, ignored settings, or automatic overwrite.

## 4. Proposed Operation Surface

| Group | Proposed methods | Contract |
| :--- | :--- | :--- |
| Project | `info`, `open`, `save`, `set_metadata` | Open is a lifecycle boundary; save is an external side effect. Initial coverage may be read-only. |
| Layers | `list`, `find`, `create_elevation`, `duplicate`, `rename`, `set_properties`, `move`, `delete`, `merge_down` | Explicit identities; retain final-layer protection and native blend/visibility rules. |
| Selection | `info`, `clear`, `invert`, `by_value`, `by_radius`, `polygon` | Shared document mask; explicit replace/add/subtract behavior and feathering. |
| Brushes | `list`, `describe`, `fill`, `dab` | Resolve stable library IDs; validate declared parameters; do not mutate UI parameter drafts. |
| Filters | `list`, `describe`, `apply` | Native filter IDs/settings; explicit target and backend policy. |
| Mapper | `session.mapper()`, `add_point`, `sample` | Evaluate a user-defined value curve using native interpolation. |
| Mesh | `refine`, `coarsen`, `optimise` | Native topology constraints; revisions invalidate mesh-indexed artifacts. |
| Terrain | `export_raster`, `import_raster` | Scientific numeric interchange with explicit geography, units, validity, and target semantics. |
| Export | `data`, `image`, `layer` | Distinguish cumulative numeric data, colourmapped artwork, and raw layer output; preserve existing format limits. |
| Jobs | `get`, `cancel` | Progress, status, result, and cooperative native cancellation. |
| History | `transaction`; later `undo`, `redo` | Only eligible operations; automation cannot change history concurrently with its own running job. |
| Input | `data_value`, `float_slider`, `integer_slider`, `integer_spin`, `choice`, `layers`, `geolocation` | Interactive controls and current view centre; sliders support optional logarithmic scaling. |
| Logging | `log`, `progress` | Bounded messages routed to the run panel. |

This is a target surface, not a commitment to implement all operations in v1.
Settings and supported ranges should come from shared operation descriptors used
for documentation, client validation, and UI integration.

## 5. Domain Semantics

### 5.1 Targets and selections

Every terrain mutation explicitly names its target layer. Read-only queries do
not activate layers. Changes to visibility/active-layer state follow documented
native rules, and do not acquire a special scripting interpretation.

Distinguish no active selection (global application), an active all-zero mask
(no affected sites), and a feathered mask. `selection.info()` exposes active state
and coverage. Brushes and filters apply selection weighting exactly once.
Per-operation scope defaults to the document selection; explicit `scope="all"`
must not clear or modify that selection as a side effect.

`by_value` requires a layer and `source="raw"` or `"cumulative"`; invalid samples
are excluded. Geographic radius/polygon selections use degrees for named
`longitude_deg`/`latitude_deg` fields and kilometres for `radius_km`. Polygon
domain/edge constraints must match the native selection tool, with explicit
rejection of unsupported geometry.

### 5.2 Brushes, filters, and values

`brushes.fill` reuses current whole-selection fill semantics: no radial footprint,
selection feathering once, `distance=0`, and one second for continuous brushes.
`brushes.dab` requires a geographic centre, physical radius, falloff and explicit
elapsed time where relevant; it is not simulated interactive dragging. Defer a
stroke/path API until one-shot versus accumulating behavior is specified.

Filters edit raw target-layer values. Cumulative values are queried/exported
explicitly. Preserve elevation clamping to [-32767, 32767] in native feet, finite
value checks, and validity rules. Python accepts the complete uint64 seed range;
noise's existing seed folding remains unchanged. Backend choices use native
capabilities and documented fallback rules, not silent changes.

```python
with oswald.connect() as session:
    terrain = session.layers.find("Terrain")
    session.selection.by_value(
        layer=terrain, source="raw", minimum_ft=-500,
        maximum_ft=1000, feather_percent=25,
    )
    session.brushes.fill(
        layer=terrain, brush="elevation", scope="selection",
        parameters={"Operation": "Maximum", "Elevation": 800},
    )
```

Library IDs such as `"elevation"` are proposed stable IDs, not current menu names.
Refer to [the existing Elevation brush](../assets/brushes/elevation.toml) for its
unchanged expression and parameter definitions.

## 6. Jobs, Concurrency, and Disconnects

Default mutation calls block the Python caller until completion, not the editor.
An optional `wait=False` returns a `Job` with `status()`, `wait()`, `cancel()`,
and progress events. Async Python wrappers can follow later; macros need not use
`asyncio`. Initially one writer lease serializes document mutations. Navigation
may continue while conflicting UI edits are disabled.

CPU work prepares results against immutable snapshots. The application owns
commit and OpenGL synchronization. Requests carry document identity and revision
preconditions. Later external model outputs require an explicit expected revision;
stale data is rejected rather than silently resampled or applied.

Stop/disconnect revokes the run's further submission/commit authority and requests
native cancellation. Prepared uncommitted data is discarded. Committed operations
remain undoable unless enclosed in a supported transaction. A completed commit
cannot be made nonexistent by losing its reply: mutation request IDs must support
bounded deduplication/status reconciliation. Clients never blindly retry a mutation
after a timeout. An explicitly detached job is deferred beyond initial scope.

Terminating Python cannot terminate an arbitrary native filter safely. Native
algorithms need cancellation points and measurable responsiveness. External GPU
inference remains outside Oswald's job implementation.

## 7. Undo and Transactions

Each successful mutation creates one native undo entry if it changes state.
Failed operations are atomic. Default macro failure preserves earlier successful
operations. Redo restores retained results, never reruns Python, imports or models.

Optional transactions require bounded staging or proven rollback for all eligible
operations, including layer identity, selection, validity, metadata, and mesh
state as applicable. Grouping commands alone is insufficient. No nested
transactions initially; unsupported operations are rejected before execution.
Set memory/time limits and release the writer lease on commit/rollback.

```python
# Available only after transaction capability is implemented.
with session.transaction("Prepare lowlands"):
    session.brushes.fill(
        layer=terrain, brush="elevation",
        parameters={"Operation": "Minimum", "Elevation": 500},
    )
    session.selection.clear()
```

Open/new, save/export, package installation, and external inference are excluded
from document transactions. Hold no document transaction while awaiting lengthy
external inference. Filesystem effects are not undone. Existing UI operations
that clear history need an explicit migration policy before API exposure.

## 8. Scientific Raster Interchange

### 8.1 Artifact contract

Use files first; defer zero-copy arrays/shared memory. Each immutable terrain
artifact has a typed manifest containing:

- Artifact ID, content hash, source document/layer identities and revisions.
- Raw versus cumulative data, Float32/other declared sample type, vertical units.
- Width/height, pixel-centre convention, affine transform, geographic extent,
  north-up orientation, longitude wrapping, sampling/resampling method.
- Planet radius and explicit horizontal CRS policy; never infer Earth from degrees.
- Validity/NoData encoding, optional independent selection-weight raster.
- Export settings and provenance, including normalization where applicable.

Global equirectangular exchange uses longitude-first coordinates spanning -180
to +180 degrees and latitude -90 to +90 degrees, with north at the top. Pixel
edges versus centres must be unambiguous. Test known geographic locations against
native raster sampling and both view projections before freezing the contract;
do not copy a possible display-origin discrepancy into the API.

Numeric interchange is separate from existing colourmapped/grayscale artwork
exports. A new raw Float32 layer interchange path with defined NoData is proposed;
do not claim the existing layer-export dialog already supports it. Preserve
invalid data separately from valid zero elevation. Numeric conversions to metres
are explicit, reversible within Float32 tolerance, and recorded in the manifest.

### 8.2 Import contract

Imports require a target (new layer preferred), physical units, geometry/CRS,
validity policy, range/overflow policy, and revision preconditions. Reject malformed,
non-finite valid samples, unsupported transforms and dimensions, and mismatched
masks before commit. Define explicit invalid-data and out-of-coverage behavior.
One successful import is one undoable operation; selection weighting, if requested,
is applied once. Arbitrary projected/regional input is not initial native support.

Initially exchange global equirectangular rasters. Regional crops and seam-crossing
patches require separately defined bounds, projection, padding, and merge contracts;
they are particularly useful for AI but must not be assumed supported.

Exports use explicit overwrite policy and authorized paths. A raster plus manifest
and sidecars is not automatically an atomic batch; define staging, cleanup, and
partial-publication reporting. Prefer private artifact directories with manifests
published only after all components are ready.

## 9. QGIS Interoperability

Run the pure-Python client inside QGIS's interpreter; do not install QGIS into the
managed macro environment. An external paired client can query Oswald, request
an artifact, load its raster in QGIS, process it, and submit a validated result.
QGIS/GDAL/PROJ handle any requested external reprojection, with the resulting
geography checked by Oswald on reimport. PyQGIS GUI calls retain QGIS's own
threading requirements; Oswald's IPC must not imply they are worker-thread safe.

For Earth interoperability, explicitly select an Earth CRS policy and longitude-
first raster axis conventions. Legacy EPSG:4326 exports retain their behavior.
For fictional planets, use an explicitly documented custom spherical geographic
CRS or unassigned-CRS artifact plus manifest; external support must be tested.
Never silently label a fictional sphere WGS 84 or promise ellipsoidal QGIS
measurements match Oswald's spherical distances.

Initial integration is file/client interoperability, not automatic synchronized
QGIS layers or a full QGIS plugin. Test Float32 heights, metre/foot conversion,
NoData, polar/antimeridian orientation, and round-trip mesh resampling error.

## 10. Terrain Diffusion and Other AI Models

Recommended workflow:

1. Export immutable numeric terrain and, optionally, validity/selection artifacts.
2. Convert into the model's required projection, resolution, units, normalization,
   channels, padding, and masks outside Oswald.
3. Perform inference in a separate selected environment or service.
4. Invert model normalization and validate physical output and geography.
5. Import into a new layer against the expected source/mesh revisions.
6. Inspect/blend the result, then save explicitly.

The orchestration API does not prescribe a terrain-diffusion package or assume a
model's output is calibrated elevation. Record model/version or weight hash,
framework/device versions where available, prompts/conditioning, settings, seeds,
input hashes/revisions, transforms, and output hashes. Do not promise identical
results across hardware. Store resulting terrain for redo and project persistence;
do not require the model to reopen the project.

Model weights/downloads and GPU scheduling are explicit external actions. PyTorch
CUDA and OpenGL can contend for memory even in separate processes. Start with
disk exchange; do not require CUDA/OpenGL interop or writable GPU model buffers.
If terrain changes during inference, reject the stale import and offer explicit
new-layer/rebase workflows later rather than applying it silently.

## 11. Trust, Packaging, and Resource Limits

Trusted Python runs with user privileges. Fresh processes improve state reset
and crash containment, not security. Never autorun project scripts. Hostile-code
support requires OS sandboxing plus service-side path/operation authorization;
import restrictions or Python audit hooks alone are insufficient.

Pin a supported Python range and tested managed package sets when implementing.
Make scientific/AI dependencies optional. User environments report their Python,
client and package versions; incompatible protocol versions fail before mutations.
No automatic system-package installation, package execution, or model download.

Bound message size, queue depth, concurrent jobs, log output, raster dimensions,
artifact storage, native preparation, and history memory. Python process limits
do not cap editor-side job memory. Expire/revoke sessions and clean temporary
artifacts with explicit retention rules.

## 12. Delivery and Acceptance

1. **Operations foundation:** extract selected UI operations without behavior
   changes; establish validated settings, identities, revisions and undo.
2. **Macro MVP:** local runner/client, handshake, queries, selection, one filter,
   brush fill, progress, Stop/disconnect, and operation-level history.
3. **Scientific exchange:** Float32 artifacts, manifests, validity/units/geography,
   validated result import, and explicit paired QGIS/notebook connections.
4. **AI workflows:** external model examples and provenance; regional exchange
   only after its projection/seam/merge contracts are agreed.
5. **Later capabilities:** bounded transactions, expanded operations, bulk arrays,
   persistent consoles, vector support, and independently scoped headless/remote use.

Required tests include UI/API equivalence; strict argument validation; selection
feathering once; full-range seeds; invalid-data preservation; stale handles and
revisions; cancellation and disconnect before/during/after commit; duplicate
request reconciliation; undo/redo without external dependencies; protocol limits
and permissions; numeric/geographic/QGIS round trips; and unchanged exprtk brushes.

Before implementation, fix protocol/API v1 names, supported Python range, stable
ID lifecycle, writer-lease policy, cancellation targets, memory limits, scientific
CRS/NoData conventions, artifact publication rules, and transaction eligibility.
These are explicit decisions, not permission to choose silent defaults.