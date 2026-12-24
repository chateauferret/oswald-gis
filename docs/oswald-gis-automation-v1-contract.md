# Automation v1: frozen initial contract and regression inventory

Status: requirements 25 and 26's initial Linux scope are implemented; requirement
26.5's acceptance gate passed on 2026-12-15 (evidence below). These are
implementation contracts, not available Python operations. A bounded framing and
private Linux Unix-domain socket transport, handshake and provisioning pipe,
request lifecycle controls, and an in-process credential and ownership core
are coordinated by a host in the editor's main loop. With UI gate callbacks and
the native worker executable supplied, the host dispatches the four first-slice
mutations, with lease checks, isolated preparation, and configured preparation
and history budgets. The application supplies these dependencies, but the host
is dormant until explicitly started: no runner or UI starts it yet.
Managed-runner integration, the Python client and macro UI remain requirement 27
work, not unimplemented requirement 26 acceptance criteria.
The wider [API design](oswald-gis-python-api.md) is a future surface; this narrower
contract takes precedence for the first slice.

## 1. Initial surface (25.1)

Protocol version is `1.0`; public API version is `1.0`. The client supports
CPython 3.11–3.14, standard GIL-enabled releases, on Linux initially. Test the
minimum and maximum supported versions when the client is implemented. No Python
dependency is introduced into the editor by this contract.

| Wire operation | Python method | Required settings and result |
| --- | --- | --- |
| `project.info` | `session.project.info()` | No settings; document ID/revision, mesh revision, radius_km, metadata, active layer ID or null. |
| `layers.list` | `session.layers.list()` | No settings; ordered immutable layer descriptions with ID, name, description, visibility, opacity, blend and palette names, datatype and site count. Order is explicitly top-to-bottom. |
| `input.data_value` | `session.input.data_value(logarithmic=False)` | Interactive integer slider, [-32767, 32767], linear or logarithmic; cancel returns a `cancelled` error. |
| `input.float_slider` | `session.input.float_slider(minimum, maximum, logarithmic=False)` | Floating-point slider with inclusive finite bounds. |
| `input.integer_slider` | `session.input.integer_slider(minimum, maximum, logarithmic=False)` | Integer slider with inclusive signed 32-bit bounds. |
| `input.integer_spin` | `session.input.integer_spin(minimum, maximum)` | Integer spin box with inclusive signed 32-bit bounds. |
| `input.choice` | `session.input.choice(choices, multiple=False)` | Choose one or more provided strings, returned as a list. |
| `input.layers` | `session.input.layers(multiple=False)` | Choose document layers, returned as a list of IDs. |
| `input.geolocation` | `session.input.geolocation()` | Current view centre as geographic longitude and latitude in degrees; no dialog. |
| `mapper.sample` | `session.mapper().sample(value)` | Evaluate a bounded native value-mapping curve without changing the document. |
| `selection.clear` | `session.selection.clear(...)` | Mutation preconditions; zero all weights and set active=false, without changing layers. |
| `selection.by_value` | `session.selection.by_value(...)` | `layer`, `minimum_ft`, `maximum_ft`, `feather_percent`; raw target values only; replace selection. |
| `selection.by_radius` | `session.selection.by_radius(...)` | `longitude_deg`, `latitude_deg`, `radius_km`, `falloff_percent`; replace selection with one selection-brush dab. |
| `brushes.fill` | `session.brushes.fill(...)` | `layer`, `brush="elevation"`, `parameters={Operation, Elevation}`; document selection only. |
| `filters.apply` | `session.filters.apply(...)` | `layer`, `id="fill"`, `operation`, `value_ft`; document selection only. |

Query layer descriptions include validity counts but not bulk arrays. Client
`layers.find(name)` is a convenience over `layers.list`; absent names raise
`ValidationError`, not implicit active-layer selection. IDs are opaque strings,
document-scoped, distinct from names or pointers. Their allocation/persistence
contract requires rename/reorder stability, stale rejection after deletion/document
replacement, and undo restoration of the same identity within a document lifetime.
Project files retain numeric layer identities, but each load allocates a fresh
document identity and fresh document-scoped handles. Handles from another open
document or a previous load must not resolve. Live document IDs include a random
process prefix so handles from earlier application runs are not reused.

`input.data_value` is advertised only when the editor enables interactive input,
including for read-only sessions. Its wire parameters are exactly
`{"logarithmic": boolean}`. The response is deferred until the user accepts
or cancels; the successful `result` is an integer. Only one input dialog may
be pending per host, and a busy editor rejects it with `conflict`. Disconnect,
document replacement, or stopping the run discards the pending dialog. Input
does not mutate the document or require a writer lease.

The other input operations share this lifecycle and are advertised with the
same interactive-host capability. Slider wire parameters are exactly
`minimum`, `maximum`, and boolean `logarithmic`; the spin box omits
`logarithmic`. Bounds are inclusive and ordered; the initial value is zero
clamped to the range. Choice parameters are exactly `choices` (a nonempty
array of unique nonempty strings, no NUL) and boolean `multiple`; layer
parameters contain only `multiple`. There are at most 256 options and 16384
UTF-8 bytes of option text. Single selection starts with the first option;
multiple selection starts empty. Responses contain a JSON number or array of
selected strings, respectively. Layer choices are captured from the current
document and return IDs rather than displayed names.

`input.geolocation` is advertised independently when a camera provider is
available, including to read-only sessions. It takes no parameters and returns
`{"longitude_deg": number, "latitude_deg": number}`. Longitude is in
[-180, 180), latitude is in [-90, 90], and coordinates match raster and
selection APIs. The result is a snapshot of the live camera centre in the
current globe or equirectangular view; it is not a document mutation.

`mapper.sample` is advertised with query services, including to read-only
sessions. It requires exactly `{"points": [...], "value": number}`. Each of
1–256 points has exactly `input`, `output`, `interpolation`, and `control`.
Coordinates and the sampled value are finite numbers in [-32767, 32767]; point
inputs must be strictly increasing. Interpolation is `linear`, `square`, or
`quadratic`; only quadratic points have a two-number `control`, whose input
lies between the point and its successor. Other controls are null; the last
point cannot have a control. The result is a number sampled by the same native
ImCurve implementation used by the UI. No writer lease is needed, and no
document state or history changes.

All mutation settings include `document_id`, `expected_revision`,
`expected_mesh_revision`, and `writer_lease_id` in their wire preconditions.
The client facade supplies them from an explicit session/target, never silently
rebases a failed request. Revalidate at commit. Queries do not mutate revisions.
Every successful state-changing commit, undo and redo advances the document
revision; geometry changes additionally advance mesh revision. Do not substitute
`UndoStack::Revision()` for a complete document revision counter.
Native preparation checks document identity and both revisions before committing.
The future protocol must independently enforce caller-supplied preconditions and
lease authority at commit; the service's synchronous check is not a writer lease.
Model, history, and renderer operations remain on their owning thread.

### Mutation wire contract (not yet implemented)

The following defines the intended v1 wire representation. It is not a
capability announcement: connections must not advertise these methods until
their execution and resource safeguards are implemented.

All methods use the request and reply envelope described below. A writer
connection first sends `writer.acquire` with exactly `{"document_id":"..."}`.
Its result is `{"writer_lease_id":"1"}`: the ID is an opaque nonzero canonical
uint64 decimal string. A connection releases its lease using `writer.release`
with exactly `{"writer_lease_id":"1"}`; its result is `{}`. Release and
disconnect revoke commit authority and cancel that session's outstanding work.
Another lease must not admit a new job until a cancelled preparation has stopped.
Read-only connections cannot acquire a lease. A lease belongs to its
authenticated connection; reconnecting requires a new lease. Acquiring while
any lease is held, including by the same connection, returns `conflict`.

The `params` object for each mutation contains exactly the common fields
`document_id`, `expected_revision`, `expected_mesh_revision`, and
`writer_lease_id`, plus the method-specific fields below. The revision and
lease fields are canonical uint64 decimal strings. The document and layer IDs
are nonempty opaque strings returned by queries.

| Method | Additional fields in `params` |
| --- | --- |
| `selection.clear` | None. |
| `selection.by_value` | `layer`, `minimum_ft`, `maximum_ft`, `feather_percent`. |
| `selection.by_radius` | `longitude_deg`, `latitude_deg`, `radius_km`, `falloff_percent`. |
| `brushes.fill` | `layer`, `brush` (exactly `"elevation"`), `parameters` (exactly `Operation`, `Elevation`). |
| `filters.apply` | `layer`, `id` (exactly `"fill"`), `operation`, `value_ft`. |

Admission replies immediately with `{"state":"preparing","result":""}`.
The client uses `request.status` with the mutation's request ID to reconcile
completion; no automatic deadline applies. A committed status contains a
`result` string whose content is a JSON object with exactly `changed` (boolean).
Failed statuses retain a `result` string containing a JSON object with exactly
`code`, `message` and `details`, using the same error categories and limits as
immediate error replies. Queued, preparing, cancelled and indeterminate
statuses have an empty `result` string. `cancelled` does not mean that worker
cleanup has finished; `indeterminate` does not prove whether a commit changed
state. Cancellation is requested with `request.cancel`. A client must query
the retained status after reconnecting, not resubmit with a new lease to infer
the outcome.

The mutation request ID identifies its operation for the whole run. Reuse with
identical canonical method and parameters returns the retained status and never
restarts the operation; different input returns `conflict`. A request whose
initial reply is still pending also returns `conflict`, as for other requests.
Invalid input, a busy worker, unavailable UI gate, stale preconditions or
insufficient capture/history resources are rejected before admission, without recording an
accepted mutation or changing document state. At commit, recheck the document,
mesh and target as well as serialized lease/cancellation authority. Return
`validation` for malformed settings, `capability` for unsupported operations or
non-active targets, `stale_handle` for invalid layer handles, `conflict` for
lease, revision, busy or budget conflicts, `connection` for missing authorization,
and `operation` for preparation or execution failures.

Only the currently active layer may be targeted in this first slice; reject other
targets with `CapabilityError`, without switching layers or clearing history.
Explicit arbitrary-layer support is deferred until extraction/target handling is
proven. Queries work without an active layer; by-value and fills require one.

### Strict schemas and semantics

- Reject unknown fields, missing required fields, wrong types (including bool as
  a number), non-finite numbers, out-of-range settings, unknown operation IDs,
  and stale/foreign IDs before any mutation. No numeric-string coercion in settings.
- `minimum_ft` and `maximum_ft`: finite numbers in [-32767, 32767], lower <= upper;
  equal bounds select exact valid matches. Unlike the UI, the API does not swap
  reversed bounds. `feather_percent`: finite number in [0,100], required.
- Elevation parameters: exactly `Operation` in `Replace`, `Minimum`, `Maximum`,
  and finite `Elevation` in [-32767,32767], both required. Use a fresh tool/settings
  instance or equivalent isolated state, not the UI's Custom draft/control values.
- Fill operation: exactly `replace`, `raise`, `lower`, `minimum`, `maximum`;
  `value_ft` finite in [-32767,32767]. No hidden dialog defaults.
- No active selection means global fill; active all-zero selection means no edit.
  Preserve selection feathering once, native clamping and validity creation from
  zero baseline for selected NoData sites. Invalid sites are excluded by by-value.
- Brush fill ignores radial footprint and runs exprtk on CPU with existing fill
  inputs. Native Fill and by-value initially use CPU; expose no backend override
  in API v1's first slice. GPU/Auto UI behavior is recorded below, not changed.
- Full uint64 values, including future seeds and current revision counters, use
  canonical unsigned decimal strings on the wire: `0` or a nonzero digit followed
  by digits, no sign/leading zeros, <=18446744073709551615. Python exposes `int`.
  The Elevation/Fill slice has no seed setting; reject one rather than ignore it.
- One changed fill means one undo entry. Clear/by-value preserve current UI
  command creation, including repeated selections; a successful request reports
  `changed` separately from history effects. No transactions advertised.

### Errors, ownership and initial budgets

Stable error codes: `validation`, `capability`, `stale_handle`, `conflict`,
`operation`, `cancelled`, `connection`, mapped to the exception hierarchy in the
API design. Replies carry request ID, code, message and bounded structured details.
Conflicts include revision/lease mismatch; runtime expression/filter failures use
`operation`. Client timeouts are uncertain outcomes, not permission to retry edits.

One writer lease per document/run, no concurrent macro mutations. Deny conflicting
UI changes/history/lifecycle actions while a mutation is pending; navigation and
queries remain available. Disconnect/Stop revoke commit authority before requesting
native cancellation. Already committed edits remain undoable. No detached jobs.

Initial configurable hard ceilings: 1 MiB framed JSON payload (UTF-8 bytes),
64 pending requests per connection, one executing mutation per document,
10,000 layer descriptions per reply, 4 KiB error message, 64 KiB error details,
1 MiB retained run log, and configurable ceilings for per-operation preparation
and automation-created retained history. Account for full native buffers/snapshots,
not just wire data; refuse work before mutation if reservation cannot fit, without
evicting existing user history. Later define global interaction with manual history.
These conservative initial budgets require measurement before release. The
preparation and history ceilings are enforced on the integrated mutation path;
the host retains a bounded 1 MiB diagnostic tail per run. Connect/handshake timeout is 5 s; mutation wait
has no implicit deadline. Stop grace target is 2 s for runner shutdown, not a
promise that arbitrary native work can stop within 2 s.

The undo stack has preliminary per-command accounting for automation-created
history, including redo branches and clearing. Its budgeted insertion rejects
over-limit commands before applying them, and a separate preflight check can
reject an estimated command before preparation. Checked accumulation and
move-only, thread-safe reservations are also available for preparation
accounting. Callers must calculate the complete native sizes and retain a
reservation until preparation has stopped. Integrated mutations use a
host-owned preparation budget. The prepared-selection path
reserves before copying inputs. Its estimate
includes the retained snapshot and spatial index, a replacement snapshot, and
allowances for selection, renderer and model buffers through commit. The input
owns the reservation until it is committed or discarded. The path also
calculates a conservative retained-history charge for its command buffers and
shared spatial index, and checks its supplied limit before executing a command.
The development configuration file `assets/oswald.toml` is read at startup. If
absent, the application creates it with the defaults below using exclusive
creation; existing files are never overwritten or updated. Creation or write
failures cause an explicit startup error. Its positive integer limits are in MiB;
the checked-in initial values are 1024 MiB for preparation and 2048 MiB for
automation-created history. The optional `application_resources_directory` string
selects the application resources directory at startup. Relative paths are resolved
against the executable's directory; if the key is absent or the path does not exist,
the application uses `resources/assets/` under that directory. The directory contains
the `shaders`, `colormaps`, `brushes`, `python`, and `licenses` subdirectories.
If the configured directory lacks the `shaders` or `python` subdirectory, the
corresponding bundled subdirectory is used instead, with a startup diagnostic.
Other assets continue to come from the configured directory; an existing
subdirectory takes precedence and is not merged with the bundle.
An existing path that is not a directory is an error. Malformed TOML, missing required keys, unknown, or invalid settings
cause an explicit startup error. The Linux host initializes its preparation
budget and history limit from this configuration. Preparation charges editor
capture/commit estimates, input/output backing files, received vectors, and
the native worker's entire granted address space, including its runtime.
The history ceiling is separate and does not include ordinary manual history.

Terrain capture also reserves before copying inputs; its estimate
includes the known native brush sampling buffers as well as snapshots, layer
data and commit buffers. A caller supplying a brush must separately account for
tool-specific allocations on direct in-process calls; arbitrary scripted brushes
cannot be assumed bounded by this estimate. The integrated path instead constructs
and evaluates the shipped Elevation brush inside a separate native process.

`oswald_native_worker`, beside the editor executable, receives a private,
same-build binary snapshot over anonymous input/output files and a private
control socket. The editor freezes the Elevation TOML input before any retries
(maximum 1 MiB); script parsing, exprtk compilation, mesh reconstruction and
operation preparation occur in the helper. It uses the same service preparation
functions as the synchronous UI. The helper has no live document, renderer,
writer lease or commit authority. Its output size, numeric ranges and validity
are checked before the owner-thread commit.

Before loading operation inputs, the helper reports its runtime address-space
baseline and waits for a grant. The coordinator initially grants up to 16 MiB
above that baseline, capped by the remaining preparation budget, and charges
the full grant. The helper sets both soft and hard `RLIMIT_AS` to that total.
On `std::bad_alloc`, it reports exhaustion in a fixed-size packet, unwinds, and
exits. Only after reaping that attempt does the coordinator retry immutable
input in a fresh process with a doubled allowance, up to the configured ceiling.
Partial output is discarded between attempts. Budget denial, startup failure,
unrecoverable native errors or helper termination fail the request without
committing. Worker runtime/transfer needs discovered after admission produce a
structured failed status rather than an admission conflict.

Cancellation/disconnect revoke commit authority immediately. The coordinator
observes cancellation while waiting, kills and reaps its specific child, and
retains the UI gate and reservations until completion/discard. The helper also
requests a parent-death signal. Successful results retain their reservations
through commit; history is checked before preparation and again before commit
and insertion, without evicting user history.

The worker's OS limit bounds virtual address space, not GPU memory or guaranteed
physical RAM. Its executable/runtime bootstrap precedes the measured grant;
operation data is not loaded until the limit is installed. Editor-side
accounting remains conservative estimates rather than an OS-enforced editor
heap limit. Counting the whole worker address space may reject workloads whose
resident footprint would fit. This is not a cgroup, hostile-code sandbox, or a
guarantee against system-wide OOM termination.

Unsupported in the first slice: lifecycle mutations, layer mutations, other
brushes/filters, cumulative selection, scope overrides, GPU requests, raster
transfer, external pairing, transactions, bulk arrays, remote/headless execution,
Windows, free-threaded Python and hostile-code sandboxing. Capability discovery
must list only implemented operations.

The transport library uses a four-byte unsigned big-endian payload length and
rejects empty or over-1-MiB frames, truncated frames, more than 64 queued frames,
and more than 1 MiB of queued payloads. Its Linux adapter creates a private
0700 directory and 0600 socket, and checks the peer's effective user ID. This is
only a transport boundary: same-user checks do not replace run-scoped credentials,
and no endpoint is started or advertised until a run is explicitly started.

### Handshake and provisioning

The host generates a fresh 32-byte run credential with the operating-system
random source, configures the run's expected client identity and permission,
and creates a private listener. `CredentialPipe` writes the endpoint, client
identity and credential to a one-shot anonymous pipe whose read descriptor is
close-on-exec. The future managed runner must explicitly map only that read end
into the selected child, close its own copy immediately, and have the child read
and close it before starting user code. No connection secrets belong in command
arguments, environment variables, files or logs. This mechanism assumes a trusted
local runner, not protection against hostile processes running as the same user.
It does not itself start a process. Provisioning format, for the future client:
four ASCII bytes `OSW1`, two big-endian unsigned 16-bit lengths for the endpoint
and client, then those ASCII bytes and 32 raw credential bytes, followed by
EOF. The endpoint is an absolute Unix socket path shorter than `sun_path`; both
it and the 1–128-byte client use printable non-space ASCII. Reject truncated, extra or
invalid data. The helper for reading this pipe is blocking and must not run on
the editor thread.

The first frame on each connection is a JSON object with exactly these fields:
`{"type":"handshake","protocol":{"major":1,"minor":0},"api":{"major":1,"minor":0},"client":"runner","credential":"<64 lowercase hex digits>"}`.
The client uses its provisioned identity and credential. The server requires
protocol and API major 1 and selects minor 0, including when a client offers a
higher minor. Unknown/duplicate fields, wrong types, malformed UTF-8/JSON,
excessive nesting, malformed credentials and payloads over 4096 bytes are
rejected. The server does not echo the request or credentials. Failure replies
have `type: "handshake_error"`, a bounded generic `validation` or `connection`
code and message, followed by connection closure. Authentication and version
failures use the same generic connection error. On success, the response has
`type: "handshake_ok"`, selected `protocol` and `api` version objects,
`permission` (`read_only` or `writer`), a `capabilities` array listing
`request.status` and `request.cancel`, plus `project.info` and `layers.list`
when the connection is supplied with an operations service, and
`limits` containing the following fields:

| Field | Meaning |
| --- | --- |
| `max_frame_bytes` | Maximum JSON payload bytes per frame: 1048576. |
| `max_handshake_bytes` | Maximum handshake payload bytes: 4096. |
| `handshake_timeout_ms` | Deadline from accept through handshake reply: 5000. |
| `max_pending_requests` | Connection pending-frame ceiling and run-wide active mutation request ceiling: 64. |
| `max_queue_bytes` | Byte budget for each decoder/output queue: 1048576. Output accounting includes framing; one deferred reply may additionally be retained until it fits. |
| `max_retained_requests` | Maximum mutation IDs retained for the run: 1024, also constrained by the retention byte budget. |
| `max_request_retention_bytes` | Run-wide mutation request/status accounting budget: 1048576; not a run-log budget or measured heap usage. Each admission reserves its maximum result size. |
| `max_request_id_bytes` | Maximum request ID length: 128 printable non-space ASCII bytes. |
| `max_request_result_bytes` | Maximum retained mutation result/error string: 4096 UTF-8 bytes. |
| `max_sessions_per_run` | Maximum concurrently authenticated sessions in the ownership core: 64. The host separately permits at most 16 connections, including handshakes. |
| `max_executing_mutations` | One native preparation/commit slot per host/document, including cancelled preparations until cleanup finishes. |
| `max_run_log_bytes` | Retained host diagnostic text ceiling: 1048576 bytes, or `null` for standalone connections without an attached run log. Independent of mutation request/result retention. |
| `preparation_limit_bytes` | Configured preparation ceiling, as a canonical uint64 decimal string. |
| `automation_history_limit_bytes` | Configured automation-created retained-history ceiling, as a canonical uint64 decimal string. |

Memory ceilings are configured maxima, not remaining capacity, current usage, or
guaranteed available physical RAM. Both are advertised even to read-only clients
of a configured host. Standalone connections without supplied configuration
report `null` for these two fields rather than inventing defaults; they cannot
advertise mutation support. Other non-null limit fields are JSON integers. No
unenforced GPU budget is advertised.

Writer permission is authorization for a future lease,
not an acquired lease or an advertised operation. No request may be pipelined
with the handshake; wait for its complete response.

`ServerHandshake` performs nonblocking I/O and exposes the session only after
the entire success reply is written. Its owner must pump it regularly, including
while idle, to enforce the five-second deadline from accept through reply, and
destroy it on timeout, rejection or disconnect. Its destructor revokes the
session. The application host creates a listener and hosts connections only
when explicitly started; it does not yet supply a runner. Mutation integration
preserves owner-thread commit, lease checks and configured resource checks.

### Request lifecycle wiring

After handshake, `ServerConnection` accepts framed UTF-8 JSON requests with
exactly `type`, `id`, `method`, and `params`. `type` is `request`; `id` is
1–128 printable non-space ASCII bytes; `method` is a string; and `params` is an
object. Unknown and duplicate fields, malformed JSON and invalid types receive
a `validation` error. A request with no usable ID receives `id: null`. Replies
are `{"type":"reply","id":"...","result":...}` or contain an `error` object
with `code`, `message` and `details`. A duplicate ID while its reply is pending
receives `conflict`. Unavailable methods receive
`capability`. Queries are available only on a connection explicitly constructed
with an `OperationsService`; it must be pumped on the model's owning thread,
and the service must outlive the connection.

`project.info` and `layers.list` require empty `params`. The former returns an
object with `document_id`, decimal-string `revision` and `mesh_revision`,
`radius_km`, `metadata` (`description`, `author`, `saved_at`) and
`active_layer_id` (string or null). The latter returns a top-to-bottom array
of objects with `id`, `name`, `description`, `visible`, `opacity`,
`blend_mode`, `color_map`, `selection_color_map`, `data_type`, and
decimal-string `site_count` and `validity_count`. More than 10,000 layers,
or a result too large for the 1 MiB output queue (including framing), yields an
`operation` error rather than a partial result. Queries do not change document
revisions or history. Query materialization and serialization run on the owning
thread; large descriptions may take time even though socket I/O is nonblocking.

The two implemented methods take exactly `{"request_id":"..."}` as parameters.
`request.status` returns `state` and an opaque retained `result` string.
`request.cancel` cancels a request owned by the current connection and returns
the resulting status. The authenticated run can query retained statuses after
reconnecting; cancellation of a different connection's request is rejected.
The host forwards optional `progress` events only to the submitting connection
while its request is preparing. Native preparation events have this shape:

```json
{"type":"event","event":"progress","request_id":"fill-1","phase":"preparation","stage":"preparing","fraction":0.25,"attempt":2,"worker_memory_limit_bytes":"67108864"}
```

`attempt` is a positive integer; the worker's granted virtual address-space limit
is a canonical decimal byte string, not measured usage or the total cross-process
budget. `stage` follows these milestones within an attempt:
`starting` (0), `reading_input` (0.05), `rebuilding_mesh` (0.15),
`preparing` (0.25), `writing_output` (0.8), `validating_result` (0.9),
`prepared` (1). These fractions are coarse stage markers, not measured work,
time estimates, or per-vertex completion. Long preparation stages may emit no
intermediate updates. `prepared` means validated preparation finished, **not**
that an edit committed; only `request.status` establishes the terminal outcome.

Allocation exhaustion emits `retrying` (fraction 0) for the failed attempt after
the child has stopped and a larger allowance is selected. The next `starting`
event has an incremented attempt and its actual new grant. Fractions therefore
may reset between attempts and on `retrying`; clients must not present them as
monotonic overall operation completion. The native child reports stages through
its private control channel; the off-thread coordinator forwards milestones
through a fixed 32-entry ring. If reporting falls behind, the oldest unsent
milestones are overwritten. Each owner-thread pump drains a bounded batch,
without holding the reporting mutex during socket/JSON work. Socket enqueue is
nonblocking and rejects events when its bounded output queue is full; unsent
events in that batch are discarded, never retried at the expense of replies or
native execution. Delivery is best effort, with no replay on reconnect.

Cancellation/disconnect suppress newly forwarded progress; already queued
events may still arrive and must not override a terminal status. Completion
flushes any remaining milestones before commit; it does not wait for the client
to read them. Slow readers cannot retain the native process or UI gate merely
by failing to consume progress.

Input and output are bounded: at most 64 queued frames and at most 1 MiB per
queue, with 32 KiB reserved before dispatch and at most one larger deferred
reply held until it fits, and bounded I/O work per pump. A malformed
frame, I/O failure, queue overflow or truncated EOF closes the connection and
revokes its authenticated session and outstanding commit authority. There is
no implicit request deadline. A client timeout is an uncertain outcome; query
status instead of retrying a mutation blindly. Connections are pumped on the
owning thread. Connections with a
mutation dispatcher also accept the writer and mutation methods above. Identical
mutation IDs reconcile through the ownership core without repeating preparation
or commit. Connections constructed without a dispatcher remain query-only.

### Editor host

On Linux, `automation::Host` is constructed with the editor's operations service
and pumped between UI frames. It starts no listener by default. `Start` creates
one run with a fresh credential, private endpoint and one-shot provisioning pipe;
the caller must securely pass that descriptor to a managed child. At most one run
is active per host. The host accepts at most four connections per pump, maintains
at most 16 connections, pumps their nonblocking I/O and handshake deadlines, and
isolates and reports connection failures. `Stop`, application shutdown, or document
replacement closes all connections and removes the endpoint. The host and service
are owner-thread objects. No application command invokes `Start` yet: the managed
runner is responsible for that integration. The application supplies the UI gate,
configured limits and native executable; writer-authorized connections can then
submit first-slice mutations. Connections are pumped before worker completion so
observed disconnect/cancel events revoke commit authority first. Query serialization still runs on the UI
thread and may take time for large results.

### Bounded run diagnostics

The host owns one `RunLog` with exactly 1 MiB of backing text storage, separate
from request/status retention, preparation reservations, and undo history.
It retains the **newest complete records**, evicting whole oldest records when
necessary. `EvictedRecords()` makes tail loss explicit; counters saturate rather
than wrap. Each record occupies at most 512 bytes including its newline.
Oversized records carry a visible ` [truncated]` suffix and increment
`TruncatedRecords()`. Control/non-ASCII bytes are replaced by `?` so messages
cannot inject extra lines or terminal escape sequences.

The owner-thread host API `Diagnostics()` exposes the retained log and counters;
`Snapshot()` explicitly returns a copy in chronological order, at most 1 MiB.
This copy and fixed metadata are not additional retained log text. Append uses
preallocated storage without allocation, filesystem access, socket writes, or
waiting for a reader. Filling the log never rejects a request, blocks native
preparation, or retains an editing gate/reservation.

Diagnostics cover run start/stop, connection admission/closure, handshake
establishment/rejection/timeout, known request methods and success/error codes,
sampled native stages with attempt/grant, and terminal mutation states.
Native diagnostics use the same bounded stage ring as progress; intermediate
stages may be coalesced, but output-queue backpressure does not prevent logging
the drained batch. Cancellation/disconnect may suppress pending stage samples;
worker completion is logged separately when polled. Stop records completion
after cancelling/joining the worker and releasing its gate. Error details and
authoritative outcomes remain in the existing replies/status records and error
reporter; this diagnostic tail is not a replay or audit journal.

Only internal categories, allowlisted method names, and generated stage/counter
values are logged. Credentials, provisioned endpoints, client identities,
request IDs/parameters, arbitrary method names, result data, and raw exception
messages are not copied into it. No secrets are written to diagnostic files.
The host preserves the tail after `Stop`, document replacement, or a fatal
listener failure until the next successful `Start`, which clears text and
counters. Failed starts leave the previous run's diagnostics intact.
No new wire log method or macro UI is introduced. Capturing managed Python
stdout/stderr/tracebacks belongs to requirement 27; there is no managed runner
to capture yet.

### Ownership and worker integration

The isolated ownership core generates a 256-bit credential from Linux
`getrandom`, checks a provisioned client identity and major versions, and models
run permissions, a single writer within one run, bounded request retention and
reconciliation, and serialized cancellation/commit authority. Different run
instances do not arbitrate with each other. A cancelled
preparation receives a stop signal and retains the execution slot until the host
confirms that it has stopped. A throwing commit is recorded as indeterminate,
not as proof that no edit occurred. The core itself does not launch a runner or
arbitrate independent host instances; the application owns a single host, and
its mutation dispatcher integrates worker cancellation, UI gating and budgets.
Request and
result retention limits in this core are separate from the contract's run-log
budget.

An isolated `Worker` primitive runs a caller-provided preparation function on
another thread and polls its completion on the constructing thread. Completion
checks the document version and serializes commit with cancellation/disconnect;
cancelled results are discarded, and throwing commits are indeterminate. Its
caller must provide immutable input and an owning-thread commit. The primitive
does not capture application data, implement operation preparation, enforce
memory budgets, gate UI actions, or connect to a protocol endpoint. Destruction
signals cancellation and waits for a running preparation, which may block if the
preparation ignores its stop token; the host must cancel and poll before
teardown. This primitive alone does not make mutation dispatch safe.

The operations service also exposes reserved capture, off-thread preparation and
owner-thread commit steps for selection clear, by-value, terrain brush fill and
the Fill filter. The terrain brush preparation takes an exclusively owned brush
instance; the integrated dispatcher constructs the v1 Elevation brush in the
bounded native process rather than trusting an in-process estimate for exprtk.
Commits recheck the document
and target, use the same commands as the UI, and charge conservative
retained-history bytes. The native process prepares results and the dispatcher
returns them to the editor's commit paths, with history preflight before entering
commit authority. Unexpected exceptions once commit begins remain indeterminate.

`GatedWorker` coordinates the existing worker with caller-supplied UI gate
callbacks. It acquires the gate before capturing inputs and retains it through
preparation and commit or discard, including after cancellation until the
worker actually stops. It releases the gate on capture or commit failure.
It operates on a request already submitted to the ownership core; callers must
handle admission failures and enforce resource budgets. The mutation dispatcher
now uses this coordinator; its asynchronous function supervises the native
process rather than evaluating brushes in the editor. Destruction while busy
cancels, kills/reaps the native child and waits for its coordinator to stop before
releasing the gate.

`UIManager::TryBeginAutomationEdit` provides a UI-thread, between-frame gate.
It refuses admission while a stroke, paste, polygon, grid generation, active
widget, unfinished name edit, dialog or pending modal could conflict. While
held, editing and lifecycle menus and layer controls are visibly disabled,
editing shortcuts and viewport edit input are suppressed, and a status label
is shown. View controls, camera navigation and inspection remain available.
The host must acquire it before capturing inputs, hold it until a worker has
stopped and its result is committed or discarded, and release it on the UI
thread. A window-close request is rejected while held. The gate is not yet
connected to the worker, writer lease, or protocol, so it does not itself prevent
other code from modifying the model and does not enable mutation requests.

## 2. Current behavior inventory (25.2)

| Path | Authoritative current behavior | Regression evidence |
| --- | --- | --- |
| Project/layer queries | `OperationsService::DescribeProject/DescribeLayers` return value descriptions without activation or mutation. | `operations_service_ui`, `project_file`, `layer`. |
| Select / Clear Selection | CPU UI/service prepares zero weights; GPU UI uses isolated asynchronous preparation and owner-thread undoable commit. Both also work without an active layer; an already inactive selection is a no-op. | `background_gpu_ui`, `raster_file_dialog`, `operations_service_ui`, `globe_renderer`. |
| Select / By value | Uses active snapshot elevations, validates settings/results, and masks invalid active-layer sites. GPU UI preparation runs on an isolated worker; CPU UI/service remains synchronous. UI swaps reversed bounds. The legacy UI path also works without an active layer; automation's explicit target must be active. | `background_gpu_ui`, `selection_tool`, `raster_file_dialog`, `operations_service_ui`. |
| Brush / Fill selection | The UI captures the selected tool/settings for its asynchronous brush worker with selection coverage/elapsed=1, marks changed sites valid, and publishes one terrain command on the owner thread. Errors appear in the brush panel. The synchronous `OperationsService::FillElevation` remains available to other callers and is not restricted to the future API's Elevation brush. | `background_brushes_ui`, `scripted_brush_tool`, `no_data_editing_ui`, `automation_baseline_ui`, `operations_service_ui`. |
| Radius / polygon selection tools | Radius dabs use an ordered, bounded CPU worker and sparse float-weight previews; CPU polygons classify and merge additive masks off-thread, and GPU polygons retain isolated worker preparation. Release drains accepted dabs before one owner-thread command. Editing/automation are gated until completion; discard/failure/stale results do not publish model/history changes. | `background_selection_ui`, `selection_tool`, `raster_file_dialog`, `gpu_dialogs_ui`, `globe_renderer`, `cursor_profile_stroke_output`. |
| Raster stamp | UI captures immutable terrain/selection, copied validity/settings/center and shared immutable images for CPU-worker preparation; one pending application gates conflicting editing/automation until owner-thread stale-checked undoable commit or discard. Image decoding and preview pixels also run on workers; GL uploads/drawing and final model/history publication remain UI-side. | `background_stamps_ui`, `raster_stamp_ui`, `stamp_raster`, `stamp_projection`, `no_data_editing_ui`, `brush_scroll_ui`. |
| Clipboard / paste / transform | UI uses CPU-worker preparation for clipboard capture/indexing, cut/clear, destination resampling/blending, validity/selection transforms and preview pixels. Immutable buffers and captured settings isolate jobs; editing/automation stay gated until owner-thread identity/revision/target checks and publication. Failed/discarded/stale results add no history; cancelled selection transforms restore the previous clipboard/tools. Picking, interactive preview drawing, GL uploads and final publication remain UI-side. | `background_paste_ui`, `edit_buffer`, `edit_buffer_drag_ui`, `affine_transform_ui`, `no_data_editing_ui`. |
| Filter / Fill | UI uses asynchronous immutable preparation with a zero NoData baseline, isolated GPU preparation for explicit GPU preference, and owner-thread commit/error reporting. The synchronous shared service remains available to other callers. | `background_filters_ui`, `filter`, `no_data_editing_ui`, `operations_service_ui`. |

`automation_baseline_ui` is a CPU baseline despite its historical name.
`operations_service_ui` exercises the service, UI GPU Fill path, explicit targets,
history, stale preparation, and renderer failure with an OpenGL context.
`no_data_editing_ui`, `raster_file_dialog`, and `globe_renderer` provide additional
UI/renderer coverage. These do not establish IPC, cancellation, or wire guarantees.

### Complete current history-clear audit

All ten `undoStack_.Clear()` sites are in `UIManager.cpp`. This inventory records
behavior, not a claim that each clear is necessary or desirable:

| Location/function | Trigger | Migration boundary |
| --- | --- | --- |
| InstallGeneratedGrid | Successful generated/resampled grid installation | Geometry lifecycle clears history even for preservation transfer. |
| RenderLayerPanel: duplicate button | Successful duplication | Non-undoable layer edit currently clears. |
| RenderLayerPanel: visibility | Hiding active layer | Deactivation clears; nonactive visibility is different. |
| RenderLayerPanel: activation | Selecting a different active layer | Context switch clears despite some commands already retaining targets. |
| RenderLayerPanel: duplicate context item | Successful duplication | Same as button, separate UI path. |
| RenderLayerPanel: export context item | Activating export target if different | Export initiation can clear due to activation, not file writing itself. |
| RenderLayerPanel: new-layer confirmation | Successful layer creation | Clears after creation. |
| RenderLayerPanel: deletion confirmation | Deleted set includes active layer | Nonactive deletion does not take this clear branch. |
| PerformProjectAction | Successful project open/install | Document replacement clears; save/export do not use this branch. |
| Render: Layer menu duplicate | Successful duplication | Third duplicate path clears. |

Preserve these paths during 25.2. Do not advertise layer changes, activation,
export-triggered switching or grid regeneration as transactional. Review each
before later exposure; do not retain references to deleted layers accidentally.
Brush commands already have target-retention tests across direct model activation
and rename/stack restoration; that is not evidence UI activation preserves history.

## 3. Validation record

The full build and the focused CPU/UI/GPU CTest set passed: `spherical_grid`,
`scripted_brush_tool`, `selection_tool`, `filter`, `layer`, `project_file`,
`undo_stack`, `raster_file_dialog`, `no_data_editing_ui`, `operations_service_ui`,
`layer_names_ui`, `layer_controls_ui`, `globe_renderer`, and
`automation_baseline_ui`. These tests run against the native application only;
they do not certify the future automation protocol or resource ceilings.

### Requirement 26 integrated lifecycle/failure regressions

The focused `automation_mutations` suite now exercises the real Unix socket,
authentication, dispatcher, UI gate, native preparation, owning-thread commit,
history and configured budgets together. A test-only executable wraps the real
native child implementation. Files in an exclusively created temporary directory
provide deterministic barriers before initialization and after native calculation
but before process exit (and therefore before host commit). No production hook,
alternate host implementation, or duplicate native wire schema is used.
The wrapper can also terminate abnormally or corrupt the output before exit.
These small-grid fixture runs are lifecycle tests, not memory-cap measurements;
the wrapper's extra process is not part of the production worker architecture.

| Integrated case | Assertions |
| --- | --- |
| Cancellation before initialization / after calculation | Terminal cancellation, unchanged values/validity/revision/history, child killed and reaped, zero preparation reservations, exactly one gate release; duplicate cancelled IDs do not execute; subsequent work commits and remains undoable. |
| In-flight duplicate/conflicting requests | Identical pending input reconciles; changed input and a second executing mutation are rejected without another gate acquisition. |
| Disconnect at both preparation boundaries | Revoked lease cannot be reused after reconnect; retained cancelled status is queryable; no late commit; cleanup and subsequent lease/work recovery succeed. EOF and reset-with-unread-progress are both allowed transport outcomes. |
| Competing authenticated sessions | A second connection cannot steal the lease or cancel another session's request; queries remain responsive while the worker is held; progress reaches only the submitting session. |
| Writer release during preparation | Release cancels outstanding work; reacquisition uses fresh lease authority; no stale commit. |
| Stop/restart at both boundaries | Child reaped, gate/reservations released, endpoint removed, Stop idempotent; next run rejects old credentials, resets request retention and can commit new work. |
| Document replacement during preparation | Host stops and discards old work without altering the replacement document or retaining its endpoint/process/gate/budget. |
| Mesh revision changed before completion | Prepared result fails with conflict rather than committing against stale mesh authority; subsequent work succeeds. |
| History budget occupied after capture | Preflight produces a failed operation, not an indeterminate partial edit; existing history and undo/redo survive; clearing it permits recovery. |
| Native crash / invalid output | Abnormal exit, truncated byte count, NaN and invalid validity bits each reach their specific validation error, with no edit/history changes or leaked child/reservations/gate; failed IDs reconcile and new work succeeds. Missing executables and early worker exits also yield structured failures. |
| Disconnect after an unobserved commit | Reconnected status retains committed outcome, no replayed progress or duplicate history, and the committed edit remains undoable. |
| Read-only and no-op operations | Queries work but writer/mutation authority is denied; no-op clear/fill reports `changed:false`, leaves revisions/history unchanged and releases resources. |

Validation uses the existing `automation_mutations` CTest target, repeated to
check barrier ordering, plus the focused `automation_run_log`,
`automation_native_process`, `automation_transport`, `automation_handshake`,
and `automation_queries` suites and application build. The isolated ownership
tests additionally cover serialization with an in-flight commit and
indeterminate outcomes for throwing commits. These regressions were subsequently
included in the requirement 26.5 acceptance run below. Managed Python
runner/client/UI coverage still belongs to requirement 27.

### Requirement 26.5 acceptance gate — passed 2026-12-15

Requirement 26 is complete for the initial Linux protocol/host/native-execution
scope. The authorized gate used the existing C++ protocol test clients rather
than introducing the requirement 27 Python runner. Build: Linux, CMake/Ninja,
Debug. The full default build succeeded, including the application, native
worker, test-only process fixture and all test targets.

| Criterion | Executed evidence |
| --- | --- |
| Incompatible versions | `automation_mutations`: real Unix-socket clients reject protocol major 2 and API major 2, close rejected connections, and leave the healthy host usable. `automation_handshake` additionally validates malformed version types. |
| Malformed/oversized input | Real-socket malformed JSON and duplicate fields return validation errors; oversized handshake is rejected; empty/oversized frame headers and truncated EOF close the connection without edits. `automation_transport` checks fragmented framing, exact maximum size, and byte/frame queue overflow. |
| Unauthorized requests | Incorrect credentials fail over the socket; read-only clients cannot acquire a lease or mutate with a guessed lease; competing sessions cannot steal a lease or cancel another session's work. |
| Queue limits and slow clients | A real-socket burst of 128 requests (twice the 64-frame pending ceiling) drains in order without dropping replies. This proves backpressure/service continuity, not simultaneous internal queue occupancy. Deterministic blocked streams independently verify exact 64-frame progress capacity, overflow refusal, pending-ID conflict, deferred-reply delivery and queue byte ceilings. |
| Mutation deduplication | Identical pending, committed, cancelled and failed IDs reconcile without another execution/gate release/history entry; conflicting input under an existing ID is rejected. |
| Disconnect before commit | Native barriers before initialization and after calculation prove observed disconnect cancels outstanding authority, discards private results, reaps the child, releases gate/reservations and allows a new lease/work. |
| Disconnect during commit | `automation_handshake`: a client thread closes the real socket only after an owner-thread `Worker` commit callback is entered and before it returns. Commit completes exactly once; the next connection pump revokes the disconnected lease; a fresh socket's `request.status` retains the committed result. This uses a small commit callback, not a production editing hook. `automation_transport` separately verifies ownership-level disconnect serializes with a blocked in-flight commit. |
| Disconnect after commit | Commit without reading its outcome, disconnect, then reconnect/query: committed status and one undoable history entry survive, with no replayed progress or duplicate edit. |
| Owner-thread responsiveness | 100 host pumps with a partial handshake completed in **272 microseconds** on the recorded X11 run, below the asserted **1,000,000 microsecond** guard. A separate authenticated query remains serviceable; the stalled client expires at the handshake deadline. Unread progress cannot hold native completion or the editing gate. `automation_ui_gate` verifies conflicting UI actions are gated while navigation/query-facing behavior is preserved. |
| Resource/failure recovery | Growth and configured memory rejection, worker crash/invalid output, Stop/restart, document/mesh replacement, history preflight, bounded diagnostics, child reaping, gate release and subsequent successful undoable edits all pass the integrated suites above. |

Executed commands from the repository root:

```sh
cmake --build build/ninja -j 2
XDG_SESSION_TYPE=x11 ctest --test-dir build/ninja -L automation \
  --output-on-failure --repeat until-fail:5
XDG_SESSION_TYPE=x11 ctest --test-dir build/ninja \
  -R '^automation_mutations$' -V
XDG_SESSION_TYPE=wayland ctest --test-dir build/ninja \
  -R '^(application_config|automation_.*|spherical_grid|script_engine|scripted_brush_tool|brush_script_file|selection_tool|filter|layer|project_file|undo_stack|raster_file_dialog|no_data_editing_ui|operations_service_ui|layer_names_ui|layer_controls_ui|globe_renderer)$' \
  --output-on-failure
git diff --check
```

Results: all **nine automation-labelled suites passed five consecutive times**
(45 executions, 23.03 seconds total), and all **24 selected regression suites
passed** on the alternate graphics backend (27.41 seconds total). The nine gate
suites are `automation_run_log`, `automation_native_process`,
`automation_mutations`, `automation_transport`, `automation_handshake`,
`automation_queries`, `operations_service_ui`, `automation_ui_gate`, and
`automation_baseline_ui`. `automation_run_log` is now correctly inside
`BUILD_TESTING`, like the other test executables. No runtime protocol/renderer
behavior changes were needed for the gate.

**Initial graphics failure and resolution:** the initial 24-suite X11
regression run passed 23/24; the untouched `globe_renderer` test failed its
orthographic resize assertion. An isolated X11 retry instead failed its
equirectangular projection assertion. The same test passed on the alternate
Wayland/EGL path, including the complete 24-suite run. This is recorded as
backend-sensitive renderer-test behavior at that point, not proof of an
automation failure. Subsequent investigation reproduced a 256x128 resize request
with GLFW still reporting a 256x256 framebuffer after a single event poll, and
an incorrectly measured 256x239 sphere with no GL error. The test rendered and
read pixels before the asynchronous X11 resize notification updated its cached
dimensions.

The test now pumps/waits for events until GLFW reports the requested window size,
with an explicit five-second failure deadline, and obtains the framebuffer
dimensions after polling. It uses this synchronization for both orthographic
aspect ratios and the subsequent equirectangular check. No renderer changes,
arbitrary sleeps, pixel tolerance changes or removed assertions were needed.
After the fix, `globe_renderer` passed **20 consecutive X11 runs**, **10 consecutive
alternate-backend runs**, and the complete selected **24-suite X11 regression
run passed** (26.37 seconds). Resize failure diagnostics now include requested
and reported dimensions, measured sphere diameters and GL error state.

```sh
cmake --build build/ninja --target globe_renderer_tests -j 2
XDG_SESSION_TYPE=x11 ctest --test-dir build/ninja -R '^globe_renderer$' \
  --output-on-failure --repeat until-fail:20
XDG_SESSION_TYPE=wayland ctest --test-dir build/ninja -R '^globe_renderer$' \
  --output-on-failure --repeat until-fail:10
```

Scope remains bounded: this is not a full 104-test CTest run, a performance
certification, a system OOM guarantee, Windows support, or a managed Python
workflow demonstration. The pump-time guard detects accidental client waits;
it is not a per-frame rendering SLA. Requirement 27 owns the runner, Python
client, stdout/stderr/traceback capture, macro UI and UI-versus-Python acceptance.