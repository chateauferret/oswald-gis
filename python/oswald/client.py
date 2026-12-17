from __future__ import annotations

import math
import os
import secrets
import string
import time
from typing import Any, Mapping

from ._transport import UnixConnection, read_connection_info
from .errors import (OswaldError, ValidationError, CapabilityError,
                     ConflictError, StaleHandleError, OperationError,
                     ConnectionError, CancelledError, error_from_wire)
from .types import (ConnectionProfile, Handshake, Job, LayerDescription,
                    LayerRef, MutationResult, ProjectInfo, RequestStatus,
                    SelectionInfo, BrushDescription, FilterDescription, ProgressEvent)


def _valid_text(value: object, field: str) -> str:
    if not isinstance(value, str) or not value or len(value) > 128:
        raise ValidationError(f"{field} must be a nonempty string")
    if any(ord(ch) < 0x21 or ord(ch) > 0x7e for ch in value):
        raise ValidationError(f"{field} contains invalid characters")
    return value


def _uint(value: object, field: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValidationError(f"{field} must be an integer")
    if value < 0 or value > 18446744073709551615:
        raise ValidationError(f"{field} is outside the uint64 range")
    return value


def _decimal(value: object, field: str) -> str:
    return str(_uint(value, field))


def _number(value: object, field: str, minimum: float, maximum: float) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValidationError(f"{field} must be a number")
    result = float(value)
    if not math.isfinite(result) or result < minimum or result > maximum:
        raise ValidationError(f"{field} must be finite and in [{minimum:g}, {maximum:g}]")
    return result


def _exact_keys(value: Mapping[str, object], required: set[str]) -> None:
    unknown = set(value) - required
    missing = required - set(value)
    if unknown:
        raise ValidationError("Unknown setting(s): " + ", ".join(sorted(unknown)))
    if missing:
        raise ValidationError("Missing setting(s): " + ", ".join(sorted(missing)))


def _wire_error(reply: Mapping[str, Any]) -> OswaldError:
    error = reply.get("error")
    if not isinstance(error, dict):
        return ConnectionError("Malformed automation error reply")
    code = error.get("code")
    message = error.get("message")
    details = error.get("details")
    request_id = reply.get("id")
    if not isinstance(code, str) or not isinstance(message, str):
        return ConnectionError("Malformed automation error reply")
    return error_from_wire(code, message,
                           request_id=request_id if isinstance(request_id, str) else None,
                           details=details if isinstance(details, dict) else {})


class Session:
    def __init__(self, profile: ConnectionProfile, timeout: float = 5.0) -> None:
        self.profile = profile
        self._transport = UnixConnection(profile.endpoint, timeout)
        self._transport.setblocking(timeout)
        self._lease_id: str | None = None
        self._closed = False
        self._progress_events: dict[str, list[ProgressEvent]] = {}
        self.handshake = self._handshake(profile)

    def __enter__(self) -> "Session":
        return self

    def __exit__(self, exc_type: object, exc: object, tb: object) -> None:
        self.close()

    def close(self) -> None:
        if self._closed:
            return
        try:
            if self._lease_id is not None:
                try:
                    self._request("writer.release", {"writer_lease_id": self._lease_id})
                except OswaldError:
                    pass
        finally:
            self._lease_id = None
            self._transport.close()
            self._closed = True

    def _handshake(self, profile: ConnectionProfile) -> Handshake:
        credential = profile.credential
        if len(credential) != 64 or any(ch not in string.hexdigits for ch in credential):
            raise ValidationError("credential must be 32 bytes encoded as 64 hexadecimal characters")
        credential = credential.lower()
        request = {"type": "handshake", "protocol": {"major": 1, "minor": 0},
                   "api": {"major": 1, "minor": 0}, "client": profile.client,
                   "credential": credential}
        self._transport.send_json(request)
        try:
            reply = self._transport.receive_json(5.0)
        except ConnectionError as exc:
            self._transport.close()
            raise exc
        if reply.get("type") != "handshake_ok":
            if reply.get("type") == "handshake_error":
                raise error_from_wire(str(reply.get("code", "connection")),
                                      str(reply.get("message", "Handshake rejected.")))
            raise ConnectionError("invalid handshake reply")
        try:
            protocol = reply["protocol"]
            api = reply["api"]
            handshake = Handshake(
                protocol_version=(int(protocol["major"]), int(protocol["minor"])),
                api_version=(int(api["major"]), int(api["minor"])),
                permission=str(reply["permission"]),
                capabilities=tuple(str(value) for value in reply["capabilities"]),
                limits=dict(reply["limits"]),
            )
        except (KeyError, TypeError, ValueError) as exc:
            raise ConnectionError("malformed handshake capabilities") from exc
        if handshake.protocol_version[0] != 1 or handshake.api_version[0] != 1:
            raise ConnectionError("incompatible Oswald protocol or API major version")
        self._transport.setblocking(None)
        return handshake

    @property
    def api_version(self) -> str:
        return f"{self.handshake.api_version[0]}.{self.handshake.api_version[1]}"

    def capabilities(self) -> tuple[str, ...]:
        return self.handshake.capabilities

    def _require(self, capability: str) -> None:
        if capability not in self.handshake.capabilities:
            raise CapabilityError(f"Server does not support {capability}", details={"capability": capability})

    def _request(self, method: str, params: Mapping[str, Any]) -> Any:
        if self._closed:
            raise ConnectionError("session is closed")
        request_id = secrets.token_hex(16)
        frame = {"type": "request", "id": request_id, "method": method, "params": dict(params)}
        self._transport.send_json(frame)
        while True:
            reply = self._transport.receive_json()
            if self._record_progress_reply(reply):
                continue
            if reply.get("id") != request_id:
                continue
            break
        if "error" in reply:
            raise _wire_error(reply)
        if "result" not in reply:
            raise ConnectionError("malformed automation reply")
        return reply["result"]

    def _ensure_lease(self) -> str:
        if self._lease_id is not None:
            return self._lease_id
        self._require("writer.acquire")
        project = self.project.info()
        result = self._request("writer.acquire", {"document_id": project.document_id})
        if not isinstance(result, dict) or not isinstance(result.get("writer_lease_id"), str):
            raise ConnectionError("malformed writer lease reply")
        self._lease_id = result["writer_lease_id"]
        return self._lease_id

    def _preconditions(self) -> tuple[str, str, str, str]:
        project = self.project.info()
        lease = self._ensure_lease()
        return (project.document_id,
                _decimal(project.revision, "revision"),
                _decimal(project.mesh_revision, "mesh_revision"),
                lease)

    def _mutation(self, method: str, params: Mapping[str, Any], wait: bool) -> MutationResult | Job:
        document_id, revision, mesh_revision, lease = self._preconditions()
        wire_params = {"document_id": document_id,
                       "expected_revision": revision,
                       "expected_mesh_revision": mesh_revision,
                       "writer_lease_id": lease,
                       **dict(params)}
        self._require(method)
        request_id = secrets.token_hex(16)
        frame = {"type": "request", "id": request_id, "method": method, "params": wire_params}
        self._transport.send_json(frame)
        while True:
            reply = self._transport.receive_json()
            if self._record_progress_reply(reply):
                continue
            break
        if reply.get("id") != request_id:
            raise ConnectionError("unexpected automation reply")
        if "error" in reply:
            raise _wire_error(reply)
        try:
            admitted = reply["result"]
            if admitted["state"] != "preparing":
                raise ConnectionError("mutation was not admitted for preparation")
        except (KeyError, TypeError):
            raise ConnectionError("malformed mutation admission reply")
        job = Job(request_id=request_id, _session=self)
        return job.wait() if wait else job

    def _job_status(self, job: Job) -> RequestStatus:
        result = self._request("request.status", {"request_id": job.request_id})
        if not isinstance(result, dict) or not isinstance(result.get("state"), str):
            raise ConnectionError("malformed request status")
        return RequestStatus(state=result["state"], result=result.get("result", ""))

    def _job_progress(self, job: Job) -> tuple[ProgressEvent, ...]:
        return tuple(self._progress_events.get(job.request_id, []))

    def _wait_job(self, job: Job, timeout: float | None = None,
                  poll_interval: float = 0.05,
                  progress_callback: object | None = None) -> MutationResult:
        if timeout is not None:
            timeout = _number(timeout, "timeout", 0.0, 1e12)
        poll_interval = _number(poll_interval, "poll_interval", 0.001, 1e12)
        started = time.monotonic()
        delivered = 0
        while True:
            if timeout is not None and time.monotonic() - started >= timeout:
                raise TimeoutError("Timed out waiting for job to complete")
            status = self._job_status(job)
            if progress_callback is not None:
                events = self._job_progress(job)
                for event in events[delivered:]:
                    progress_callback(event)
                delivered = len(events)
            if status.state == "committed":
                raw = status.result
                if isinstance(raw, str):
                    import json
                    try:
                        raw = json.loads(raw)
                    except json.JSONDecodeError as exc:
                        raise OperationError("committed mutation has malformed result") from exc
                if not isinstance(raw, dict) or not isinstance(raw.get("changed"), bool):
                    raise OperationError("committed mutation has malformed result")
                return MutationResult(changed=raw["changed"])
            if status.state == "failed":
                raw = status.result
                if isinstance(raw, str):
                    import json
                    try:
                        raw = json.loads(raw)
                    except json.JSONDecodeError as exc:
                        raise OperationError("failed mutation has malformed result") from exc
                if isinstance(raw, dict):
                    raise error_from_wire(str(raw.get("code", "operation")),
                                         str(raw.get("message", "Operation failed.")),
                                         request_id=job.request_id,
                                         details=raw.get("details") if isinstance(raw.get("details"), dict) else {})
                raise OperationError("operation failed", request_id=job.request_id)
            if status.state == "cancelled":
                raise CancelledError("Operation was cancelled", request_id=job.request_id)
            if status.state == "indeterminate":
                raise ConflictError("Operation outcome is indeterminate", request_id=job.request_id)
            time.sleep(poll_interval)

    def cancel(self, job: Job) -> RequestStatus:
        result = self._request("request.cancel", {"request_id": job.request_id})
        return RequestStatus(state=result["state"], result=result.get("result", ""))

    @property
    def project(self) -> "ProjectNamespace":
        return ProjectNamespace(self)

    @property
    def layers(self) -> "LayersNamespace":
        return LayersNamespace(self)

    @property
    def selection(self) -> "SelectionNamespace":
        return SelectionNamespace(self)

    @property
    def brushes(self) -> "BrushesNamespace":
        return BrushesNamespace(self)

    @property
    def filters(self) -> "FiltersNamespace":
        return FiltersNamespace(self)

    def _record_progress_reply(self, reply: Mapping[str, Any]) -> bool:
        if reply.get("type") != "event" or reply.get("event") != "progress":
            return False
        target = reply.get("request_id")
        fraction = reply.get("fraction")
        if isinstance(target, str) and isinstance(fraction, (int, float)) and not isinstance(fraction, bool):
            fraction_value = float(fraction)
            if math.isfinite(fraction_value) and 0.0 <= fraction_value <= 1.0:
                attempt = reply.get("attempt")
                memory = reply.get("worker_memory_limit_bytes")
                event = ProgressEvent(
                    request_id=target,
                    fraction=fraction_value,
                    phase=str(reply.get("phase", "preparation")),
                    stage=str(reply["stage"]) if isinstance(reply.get("stage"), str) else None,
                    attempt=int(attempt) if isinstance(attempt, int) and not isinstance(attempt, bool) else None,
                    worker_memory_limit_bytes=int(memory) if isinstance(memory, str) and memory.isdecimal() else None,
                )
                self._progress_events.setdefault(target, []).append(event)
        return True


class ProjectNamespace:
    def __init__(self, session: Session) -> None:
        self._session = session

    def info(self) -> ProjectInfo:
        self._session._require("project.info")
        result = self._session._request("project.info", {})
        if not isinstance(result, dict):
            raise ConnectionError("malformed project.info reply")
        try:
            revision = int(result["revision"])
            mesh_revision = int(result["mesh_revision"])
            if str(revision) != result["revision"] or str(mesh_revision) != result["mesh_revision"]:
                raise ValueError
            active = result["active_layer_id"]
            metadata = result["metadata"]
            if not isinstance(metadata, dict):
                raise ValueError
            return ProjectInfo(document_id=_valid_text(result["document_id"], "document_id"),
                               revision=revision, mesh_revision=mesh_revision,
                               radius_km=float(result["radius_km"]),
                               metadata={str(k): str(v) for k, v in metadata.items()},
                               active_layer_id=active if isinstance(active, str) else None)
        except (KeyError, TypeError, ValueError, OverflowError) as exc:
            raise ConnectionError("malformed project.info reply") from exc


class LayersNamespace:
    def __init__(self, session: Session) -> None:
        self._session = session

    def list(self) -> tuple[LayerDescription, ...]:
        self._session._require("layers.list")
        result = self._session._request("layers.list", {})
        if not isinstance(result, list):
            raise ConnectionError("malformed layers.list reply")
        descriptions = []
        for item in result:
            try:
                descriptions.append(LayerDescription(
                    id=_valid_text(item["id"], "layer id"), name=str(item["name"]),
                    description=str(item["description"]), visible=bool(item["visible"]),
                    opacity=float(item["opacity"]), blend_mode=str(item["blend_mode"]),
                    color_map=str(item["color_map"]),
                    selection_color_map=str(item["selection_color_map"]),
                    data_type=str(item["data_type"]),
                    site_count=int(item["site_count"]), validity_count=int(item["validity_count"])))
            except (KeyError, TypeError, ValueError) as exc:
                raise ConnectionError("malformed layers.list reply") from exc
        return tuple(descriptions)

    def find(self, name: str) -> LayerRef:
        name = _valid_text(name, "name")
        matches = [layer for layer in self.list() if layer.name == name]
        if not matches:
            raise ValidationError(f"No layer named {name!r}")
        if len(matches) > 1:
            raise ValidationError(f"Layer name {name!r} is ambiguous")
        return matches[0].ref

    def describe(self, layer: LayerRef | str) -> LayerDescription:
        ref = layer.id if isinstance(layer, LayerRef) else layer
        for description in self.list():
            if description.id == ref:
                return description
        raise StaleHandleError("Layer handle is absent", details={"layer_id": ref})


class SelectionNamespace:
    def __init__(self, session: Session) -> None:
        self._session = session

    def clear(self, *, wait: bool = True) -> MutationResult | Job:
        self._session._require("selection.clear")
        return self._session._mutation("selection.clear", {}, wait)

    def by_value(self, *, layer: LayerRef | str, minimum_ft: float,
                 maximum_ft: float, feather_percent: float,
                 wait: bool = True) -> MutationResult | Job:
        self._session._require("selection.by_value")
        layer_id = layer.id if isinstance(layer, LayerRef) else _valid_text(layer, "layer")
        minimum = _number(minimum_ft, "minimum_ft", -32767.0, 32767.0)
        maximum = _number(maximum_ft, "maximum_ft", -32767.0, 32767.0)
        feather = _number(feather_percent, "feather_percent", 0.0, 100.0)
        if minimum > maximum:
            raise ValidationError("minimum_ft must not exceed maximum_ft")
        return self._session._mutation("selection.by_value", {
            "layer": layer_id, "minimum_ft": minimum,
            "maximum_ft": maximum, "feather_percent": feather,
        }, wait)

    def info(self) -> SelectionInfo:
        self._session._require("selection.info")
        result = self._session._request("selection.info", {})
        if not isinstance(result, dict):
            raise ConnectionError("malformed selection.info reply")
        try:
            active = result["active"]
            coverage = float(result["coverage"])
            if not isinstance(active, bool) or not math.isfinite(coverage) or coverage < 0 or coverage > 1:
                raise ValueError
            return SelectionInfo(active=active, coverage=coverage)
        except (KeyError, TypeError, ValueError, OverflowError) as exc:
            raise ConnectionError("malformed selection.info reply") from exc


class BrushesNamespace:
    def __init__(self, session: Session) -> None:
        self._session = session

    def fill(self, *, layer: LayerRef | str, brush: str = "elevation",
             parameters: Mapping[str, object] | None = None,
             wait: bool = True, **keywords: object) -> MutationResult | Job:
        self._session._require("brushes.fill")
        if brush != "elevation":
            raise CapabilityError("Only the elevation brush is supported")
        if parameters is not None:
            if keywords:
                raise ValidationError("parameters cannot be combined with direct Elevation settings")
            params = dict(parameters)
        else:
            params = dict(keywords)
        if set(params) != {"Operation", "Elevation"}:
            raise ValidationError("Elevation parameters require exactly Operation and Elevation")
        if params["Operation"] not in {"Replace", "Minimum", "Maximum"}:
            raise ValidationError("Operation must be Replace, Minimum or Maximum")
        elevation = _number(params["Elevation"], "Elevation", -32767.0, 32767.0)
        layer_id = layer.id if isinstance(layer, LayerRef) else _valid_text(layer, "layer")
        return self._session._mutation("brushes.fill", {
            "layer": layer_id, "brush": "elevation",
            "parameters": {"Operation": params["Operation"], "Elevation": elevation},
        }, wait)

    def list(self) -> tuple[BrushDescription, ...]:
        self._session._require("brushes.list")
        result = self._session._request("brushes.list", {})
        if not isinstance(result, list):
            raise ConnectionError("malformed brushes.list reply")
        return tuple(BrushDescription(id=str(item["id"]), name=str(item["name"]),
                                      description=str(item["description"]),
                                      application=str(item["application"])) for item in result)

    def describe(self, brush: str) -> BrushDescription:
        brush = _valid_text(brush, "brush")
        self._session._require("brushes.describe")
        result = self._session._request("brushes.describe", {"id": brush})
        if not isinstance(result, dict):
            raise ConnectionError("malformed brushes.describe reply")
        try:
            return BrushDescription(id=str(result["id"]), name=str(result["name"]),
                                    description=str(result["description"]),
                                    application=str(result["application"]))
        except KeyError as exc:
            raise ConnectionError("malformed brushes.describe reply") from exc


class FiltersNamespace:
    def __init__(self, session: Session) -> None:
        self._session = session

    def apply(self, *, layer: LayerRef | str, id: str = "fill",
              operation: str, value_ft: float,
              wait: bool = True) -> MutationResult | Job:
        self._session._require("filters.apply")
        if id != "fill":
            raise CapabilityError("Only the fill filter is supported")
        if operation not in {"replace", "raise", "lower", "minimum", "maximum"}:
            raise ValidationError("Unsupported fill operation")
        layer_id = layer.id if isinstance(layer, LayerRef) else _valid_text(layer, "layer")
        value = _number(value_ft, "value_ft", -32767.0, 32767.0)
        return self._session._mutation("filters.apply", {
            "layer": layer_id, "id": "fill", "operation": operation, "value_ft": value,
        }, wait)

    def list(self) -> tuple[FilterDescription, ...]:
        self._session._require("filters.list")
        result = self._session._request("filters.list", {})
        if not isinstance(result, list):
            raise ConnectionError("malformed filters.list reply")
        descriptions = []
        for item in result:
            operations = item.get("operations") if isinstance(item, dict) else None
            if not isinstance(operations, list):
                raise ConnectionError("malformed filters.list reply")
            descriptions.append(FilterDescription(id=str(item["id"]), name=str(item["name"]),
                                                  description=str(item["description"]),
                                                  operations=tuple(str(value) for value in operations)))
        return tuple(descriptions)

    def describe(self, id: str) -> FilterDescription:
        id = _valid_text(id, "id")
        self._session._require("filters.describe")
        result = self._session._request("filters.describe", {"id": id})
        if not isinstance(result, dict) or not isinstance(result.get("operations"), list):
            raise ConnectionError("malformed filters.describe reply")
        try:
            return FilterDescription(id=str(result["id"]), name=str(result["name"]),
                                     description=str(result["description"]),
                                     operations=tuple(str(value) for value in result["operations"]))
        except KeyError as exc:
            raise ConnectionError("malformed filters.describe reply") from exc


class JobHandle(Job):
    pass


def _profile_from_arguments(endpoint: str | None, credential: str | None,
                            client: str, profile: ConnectionProfile | None) -> ConnectionProfile:
    if profile is not None:
        if endpoint is not None or credential is not None:
            raise ValidationError("profile cannot be combined with endpoint or credential")
        return profile
    if endpoint is None:
        endpoint = os.environ.get("OSWALD_ENDPOINT")
    if credential is None:
        credential = os.environ.get("OSWALD_CREDENTIAL")
    if not endpoint:
        raise ConnectionError("No Oswald endpoint was provided")
    if not credential:
        raise ConnectionError("No Oswald credential was provided")
    return ConnectionProfile(endpoint=_valid_text(endpoint, "endpoint"),
                             credential=_valid_text(credential, "credential"), client=client)


def connect(endpoint: str | None = None, credential: str | None = None,
            *, client: str = "oswald-python",
            profile: ConnectionProfile | None = None,
            timeout: float = 5.0) -> Session:
    if endpoint is None and credential is None and profile is None:
        fd_text = os.environ.get("OSWALD_PROVISION_FD")
        if fd_text:
            try:
                provision_fd = int(fd_text)
                provision_endpoint, provision_credential, provision_client = read_connection_info(provision_fd)
                if client == "oswald-python":
                    client = provision_client
                profile = ConnectionProfile(provision_endpoint, provision_credential, client)
            except (ValueError, ConnectionError) as exc:
                raise ConnectionError("Could not read managed Oswald connection information") from exc
    resolved = _profile_from_arguments(endpoint, credential, client, profile)
    return Session(resolved, timeout=timeout)
