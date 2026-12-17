from __future__ import annotations

import json
import os
import socket
import struct
from typing import Any

MAX_FRAME_BYTES = 1024 * 1024


def encode_frame(payload: bytes) -> bytes:
    if not payload or len(payload) > MAX_FRAME_BYTES:
        raise ValueError("payload must contain between 1 and 1 MiB of bytes")
    return struct.pack("!I", len(payload)) + payload


class UnixConnection:
    def __init__(self, endpoint: str, timeout: float = 5.0) -> None:
        self._socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self._socket.settimeout(timeout)
        self._socket.connect(endpoint)
        self._buffer = bytearray()

    def close(self) -> None:
        self._socket.close()

    def send_json(self, value: Any) -> None:
        payload = json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        frame = encode_frame(payload)
        view = memoryview(frame)
        while view:
            sent = self._socket.send(view)
            if sent == 0:
                raise ConnectionError("automation socket closed while writing")
            view = view[sent:]

    def receive_json(self, timeout: float | None = None) -> dict[str, Any]:
        if timeout is not None:
            self._socket.settimeout(timeout)
        while True:
            if len(self._buffer) >= 4:
                size = struct.unpack("!I", self._buffer[:4])[0]
                if size == 0 or size > MAX_FRAME_BYTES:
                    raise ConnectionError("invalid automation frame length")
                if len(self._buffer) >= size + 4:
                    payload = bytes(self._buffer[4:size + 4])
                    del self._buffer[:size + 4]
                    try:
                        value = json.loads(payload.decode("utf-8"))
                    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
                        raise ConnectionError("invalid automation JSON reply") from exc
                    if not isinstance(value, dict):
                        raise ConnectionError("automation reply must be a JSON object")
                    return value
            chunk = self._socket.recv(65536)
            if not chunk:
                raise ConnectionError("automation socket closed")
            self._buffer.extend(chunk)

    def setblocking(self, timeout: float | None) -> None:
        self._socket.settimeout(timeout)


def read_connection_info(fd: int) -> tuple[str, str, str]:
    def read_exact(count: int) -> bytes:
        chunks = bytearray()
        while len(chunks) < count:
            chunk = os.read(fd, count - len(chunks))
            if not chunk:
                raise ConnectionError("truncated automation provisioning pipe")
            chunks.extend(chunk)
        return bytes(chunks)

    header = read_exact(8)
    if header[:4] != b"OSW1":
        raise ConnectionError("invalid automation provisioning header")
    endpoint_length = (header[4] << 8) | header[5]
    client_length = (header[6] << 8) | header[7]
    if endpoint_length == 0 or endpoint_length >= 108 or client_length == 0 or client_length > 128:
        raise ConnectionError("invalid automation provisioning lengths")
    payload = read_exact(endpoint_length + client_length + 32)
    endpoint = payload[:endpoint_length].decode("ascii")
    client = payload[endpoint_length:endpoint_length + client_length].decode("ascii")
    credential = payload[-32:].hex()
    return endpoint, credential, client
