from typing import Any, Mapping


class OswaldError(Exception):
    """Base class for Oswald automation errors."""

    def __init__(self, message: str, *, request_id: str | None = None,
                 details: Mapping[str, Any] | None = None) -> None:
        super().__init__(message)
        self.message = message
        self.request_id = request_id
        self.details = dict(details or {})


class ValidationError(OswaldError):
    pass


class CapabilityError(OswaldError):
    pass


class StaleHandleError(OswaldError):
    pass


class ConflictError(OswaldError):
    pass


class OperationError(OswaldError):
    pass


class CancelledError(OswaldError):
    pass


class ConnectionError(OswaldError):
    pass


_ERROR_TYPES = {
    "validation": ValidationError,
    "capability": CapabilityError,
    "stale_handle": StaleHandleError,
    "conflict": ConflictError,
    "operation": OperationError,
    "cancelled": CancelledError,
    "connection": ConnectionError,
}


def error_from_wire(code: str, message: str, *, request_id: str | None = None,
                    details: Mapping[str, Any] | None = None) -> OswaldError:
    cls = _ERROR_TYPES.get(code, OswaldError)
    return cls(message, request_id=request_id, details=details)
