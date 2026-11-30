"""Regenerate the deterministic RGBA test pattern; no external imaging package."""
from pathlib import Path
import struct
import zlib

WIDTH, HEIGHT = 384, 96


def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data +
            struct.pack(">I", zlib.crc32(kind + data)))


def pixel(x, y):
    # White opaque border exposes all four transformed edges. The four panels
    # exercise opaque cyan/yellow, 50%-alpha pink, and fully transparent green.
    if x < 4 or x >= WIDTH - 4 or y < 4 or y >= HEIGHT - 4:
        return bytes((255, 255, 255, 255))
    return bytes(((0, 255, 255, 255), (255, 220, 0, 255),
                  (255, 0, 128, 128), (0, 255, 0, 0))[x // 96])


def main():
    rows = b"".join(b"\0" + b"".join(pixel(x, y) for x in range(WIDTH))
                    for y in range(HEIGHT))
    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 6, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
    destination = Path(__file__).with_name("branding-logo.png")
    destination.write_bytes(png)
    print(destination, len(png), "bytes, RGBA", WIDTH, HEIGHT)


if __name__ == "__main__":
    main()
