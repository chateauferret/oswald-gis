from __future__ import annotations

from dataclasses import dataclass, field
from typing import Mapping


@dataclass(frozen=True, slots=True)
class LayerRef:
    id: str


@dataclass(frozen=True, slots=True)
class ProjectInfo:
    document_id: str
    revision: int
    mesh_revision: int
    radius_km: float
    metadata: Mapping[str, str]
    active_layer_id: str | None


@dataclass(frozen=True, slots=True)
class LayerDescription:
    id: str
    name: str
    description: str
    visible: bool
    opacity: float
    blend_mode: str
    color_map: str
    selection_color_map: str
    data_type: str
    site_count: int
    validity_count: int

    @property
    def ref(self) -> LayerRef:
        return LayerRef(self.id)


@dataclass(frozen=True, slots=True)
class SelectionInfo:
    active: bool
    coverage: float


@dataclass(frozen=True, slots=True)
class BrushDescription:
    id: str
    name: str
    description: str
    application: str


@dataclass(frozen=True, slots=True)
class FilterDescription:
    id: str
    name: str
    description: str
    operations: tuple[str, ...]


@dataclass(frozen=True, slots=True)
class MutationResult:
    changed: bool


@dataclass(frozen=True, slots=True)
class RequestStatus:
    state: str
    result: str | Mapping[str, object] | None


@dataclass(frozen=True, slots=True)
class ConnectionProfile:
    endpoint: str
    credential: str
    client: str = "oswald-python"


@dataclass(frozen=True, slots=True)
class Handshake:
    protocol_version: tuple[int, int]
    api_version: tuple[int, int]
    permission: str
    capabilities: tuple[str, ...]
    limits: Mapping[str, object]


@dataclass(frozen=True, slots=True)
class ProgressEvent:
    request_id: str
    fraction: float
    phase: str = "preparation"
    stage: str | None = None
    attempt: int | None = None
    worker_memory_limit_bytes: int | None = None


@dataclass(frozen=True, slots=True)
class Job:
    request_id: str
    _session: object = field(default=None, repr=False, compare=False)

    def status(self) -> RequestStatus:
        if self._session is None:
            raise RuntimeError("Job is not associated with a session")
        return self._session._job_status(self)  # type: ignore[attr-defined]

    def cancel(self) -> RequestStatus:
        if self._session is None:
            raise RuntimeError("Job is not associated with a session")
        return self._session.cancel(self)  # type: ignore[attr-defined]

    def progress(self, callback: object | None = None) -> tuple[ProgressEvent, ...]:
        if self._session is None:
            raise RuntimeError("Job is not associated with a session")
        events = self._session._job_progress(self)  # type: ignore[attr-defined]
        if callback is not None:
            for event in events:
                callback(event)  # type: ignore[operator]
        return events

    def events(self) -> tuple[ProgressEvent, ...]:
        return self.progress()

    def result(self) -> MutationResult:
        return self.wait()

    def wait(self, timeout: float | None = None, *, poll_interval: float = 0.05,
             progress_callback: object | None = None) -> MutationResult:
        if self._session is None:
            raise RuntimeError("Job is not associated with a session")
        return self._session._wait_job(  # type: ignore[attr-defined]
            self, timeout=timeout, poll_interval=poll_interval,
            progress_callback=progress_callback,
        )


# Backward-compatible descriptive aliases.
ProjectDescription = ProjectInfo
LayerDescriptionView = LayerDescription
