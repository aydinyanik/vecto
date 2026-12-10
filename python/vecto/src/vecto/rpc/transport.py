"""Bounded byte-stream framing; Windows pipes and Unix sockets carry identical bytes."""
import json
import os
import socket
import struct

REQUEST_LIMIT = 1024 * 1024
RESPONSE_LIMIT = 4 * 1024 * 1024


class Transport:
    def __init__(self, endpoint: str, timeout: float):
        if os.name == "nt":
            from .windows_pipe import Pipe
            self.stream = Pipe(endpoint, timeout)
        else:
            self.stream = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self.stream.settimeout(timeout)
            try:
                self.stream.connect(endpoint)
            except BaseException:
                self.stream.close()
                raise

    def close(self):
        self.stream.close()

    def _read(self, count: int) -> bytes:
        chunks = bytearray()
        while len(chunks) < count:
            chunk = self.stream.recv(count - len(chunks))
            if not chunk:
                raise ConnectionError("Native endpoint closed before a complete response")
            chunks.extend(chunk)
        return bytes(chunks)

    def exchange(self, request: dict) -> dict:
        body = json.dumps(request, allow_nan=False, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        if not 0 < len(body) <= REQUEST_LIMIT:
            raise ValueError("Native request exceeds 1 MiB")
        self.stream.sendall(struct.pack("!I", len(body)) + body)
        count, = struct.unpack("!I", self._read(4))
        if not 0 < count <= RESPONSE_LIMIT:
            self.close()
            raise ConnectionError("Native response exceeds 4 MiB")
        result = json.loads(self._read(count), parse_constant=lambda _: (_ for _ in ()).throw(ValueError("Nonfinite JSON")))
        if not isinstance(result, dict):
            raise ConnectionError("Native response must be an object")
        return result
