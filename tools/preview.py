"""Serialize three native RGB565 frame buffers to a PNG, no image libraries required."""
from pathlib import Path
import struct
import sys
import zlib


def chunk(tag, data):
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))


def render(folder, names=("screen-05", "screen-08", "screen-09")):
    width, height = 240, 280
    frames = [(folder / f"{name}.rgb565").read_bytes() for name in names]
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for i, frame in enumerate(frames):
            if i:
                rows.extend(bytes([31, 42, 56]) * 12)
            for x in range(width):
                pixel, = struct.unpack_from("<H", frame, 2 * (width * y + x))
                rows.extend([(pixel >> 11)*255//31, ((pixel >> 5) & 63)*255//63, (pixel & 31)*255//31])
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 3*width+24, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(render(Path(sys.argv[1])))
    if len(sys.argv) > 3:
        Path(sys.argv[3]).write_bytes(render(Path(sys.argv[1]), ("tone", "screen-13", "screen-14")))
