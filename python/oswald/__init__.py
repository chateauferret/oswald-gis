"""Pure-Python automation client for Oswald GIS."""

from .client import connect
from .errors import (
    OswaldError,
    ValidationError,
    CapabilityError,
    StaleHandleError,
    ConflictError,
    OperationError,
    CancelledError,
    ConnectionError,
)
from .types import (
    ConnectionProfile,
    Handshake,
    Job,
    LayerDescription,
    LayerRef,
    MutationResult,
    BrushDescription,
    FilterDescription,
    ProjectDescription,
    ProjectInfo,
    RequestStatus,
    SelectionInfo,
    ProgressEvent,
)

__all__ = [
    "connect", "OswaldError", "ValidationError", "CapabilityError",
    "StaleHandleError", "ConflictError", "OperationError", "CancelledError",
    "ConnectionError", "ConnectionProfile", "Handshake", "Job", "LayerDescription",
    "LayerRef", "MutationResult", "BrushDescription", "FilterDescription", "SelectionInfo", "ProgressEvent",
    "ProjectDescription", "ProjectInfo", "RequestStatus",
]

__version__ = "1.0.0"
