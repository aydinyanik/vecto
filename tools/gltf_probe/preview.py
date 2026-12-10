"""Encode offline PPM diagnostic captures without changing their pixel values."""
from pathlib import Path
import struct
import zlib


def save_preview(source: Path, destination: Path):
    magic, extent, maximum, pixels = source.read_bytes().split(b"\n", 3)
    width, height = map(int, extent.split())
    if magic != b"P6" or maximum != b"255" or len(pixels) != width * height * 3:
        raise RuntimeError("Unexpected diagnostic PPM format")
    def chunk(kind, payload):
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload)))
    rows = b"".join(b"\0" + pixels[y * width * 3:(y + 1) * width * 3] for y in range(height))
    encoded = (b"\x89PNG\r\n\x1a\n" +
               chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
               chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(encoded)
