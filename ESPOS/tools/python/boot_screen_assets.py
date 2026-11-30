"""Bounded, dependency-free PNG import for ESP-OS compiled boot logos.

This is a build-time decoder, not firmware code. Accepted images use standard
8-bit PNG samples without interlacing. Pixels become constant BGRA bytes in an
LVGL ARGB8888 descriptor so boot needs neither a filesystem nor a PNG decoder.
"""

from dataclasses import dataclass
from pathlib import Path
import re
import struct
import zlib


MAX_PNG_BYTES = 2 * 1024 * 1024
MAX_PNG_DIMENSION = 512
MAX_PNG_PIXELS = 65536
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"


class LogoError(ValueError):
    """A selected image cannot be represented as a bounded boot logo."""


@dataclass(frozen=True)
class Logo:
    width: int
    height: int
    bgra: bytes


def read_png(path: Path) -> Logo:
    # Bound the read itself, rather than trusting a file size sampled before it.
    with path.open("rb") as source:
        data = source.read(MAX_PNG_BYTES + 1)
    return decode_png(data)


def decode_png(data: bytes) -> Logo:
    """Validate a PNG and decode it to straight-alpha, little-endian ARGB8888.

    CRCs, chunk order and the exact inflated byte count are checked. A crafted
    compressed stream cannot allocate beyond the configured pixel limit.
    """
    if len(data) > MAX_PNG_BYTES:
        raise LogoError("PNG must be at most 2 MiB")
    if not data.startswith(PNG_SIGNATURE):
        raise LogoError("logo must be a PNG image")
    position = len(PNG_SIGNATURE)
    dimensions = None
    palette = None
    transparency = None
    compressed = bytearray()
    idat_started = idat_ended = ended = False
    while position < len(data):
        if len(data) - position < 12:
            raise LogoError("PNG contains a truncated chunk")
        length = struct.unpack_from(">I", data, position)[0]
        kind = data[position + 4:position + 8]
        if not re.fullmatch(rb"[A-Za-z]{4}", kind) or kind[2] & 0x20:
            raise LogoError("PNG contains an invalid chunk type")
        end = position + 12 + length
        if end > len(data):
            raise LogoError("PNG contains a truncated chunk payload")
        payload = data[position + 8:position + 8 + length]
        crc = struct.unpack_from(">I", data, position + 8 + length)[0]
        if zlib.crc32(kind + payload) != crc:
            raise LogoError("PNG chunk CRC does not match")
        if dimensions is None and kind != b"IHDR":
            raise LogoError("PNG must begin with IHDR")
        if kind == b"IHDR":
            if dimensions is not None or length != 13:
                raise LogoError("PNG has an invalid or duplicate IHDR")
            width, height, depth, color, compression, filtering, interlace = struct.unpack(">IIBBBBB", payload)
            if not 1 <= width <= MAX_PNG_DIMENSION or not 1 <= height <= MAX_PNG_DIMENSION or width * height > MAX_PNG_PIXELS:
                raise LogoError("PNG dimensions must be 1–512 per side and at most 65,536 pixels")
            if depth != 8 or color not in (0, 2, 3, 4, 6):
                raise LogoError("PNG must use 8-bit grayscale, RGB, indexed, grayscale-alpha or RGBA samples")
            if compression != 0 or filtering != 0 or interlace != 0:
                raise LogoError("PNG must use standard compression/filtering and be non-interlaced")
            dimensions = (width, height, color)
        elif kind == b"PLTE":
            if palette is not None or idat_started or not length or length % 3 or length > 768 or dimensions[2] in (0, 4):
                raise LogoError("PNG has an invalid or misplaced palette")
            palette = payload
        elif kind == b"tRNS":
            if transparency is not None or idat_started:
                raise LogoError("PNG has duplicate or misplaced transparency")
            color = dimensions[2]
            if color == 0 and length == 2:
                transparency = struct.unpack(">H", payload)
            elif color == 2 and length == 6:
                transparency = struct.unpack(">HHH", payload)
            elif color == 3 and palette is not None and 0 < length <= len(palette) // 3:
                transparency = payload
            else:
                raise LogoError("PNG transparency does not match its color type")
            if color in (0, 2) and any(value > 255 for value in transparency):
                raise LogoError("PNG transparency sample exceeds its 8-bit color depth")
        elif kind == b"IDAT":
            if idat_ended or (dimensions[2] == 3 and palette is None):
                raise LogoError("PNG has misplaced image data or a missing palette")
            idat_started = True
            compressed.extend(payload)
        elif kind == b"IEND":
            if length or not idat_started:
                raise LogoError("PNG has an invalid IEND or missing image data")
            if end != len(data):
                raise LogoError("PNG contains data after IEND")
            ended = True
            break
        else:
            if not kind[0] & 0x20:
                raise LogoError("PNG contains an unsupported critical chunk")
        if idat_started and kind not in (b"IDAT", b"IEND"):
            idat_ended = True
        position = end
    if not ended or dimensions is None:
        raise LogoError("PNG is incomplete: IEND is missing")
    width, height, color = dimensions
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color]
    stride = width * channels
    expected = height * (stride + 1)
    try:
        inflater = zlib.decompressobj()
        raw = inflater.decompress(compressed, expected + 1)
    except zlib.error as error:
        raise LogoError("PNG compressed image data is invalid") from error
    if len(raw) != expected or not inflater.eof or inflater.unused_data or inflater.unconsumed_tail:
        raise LogoError("PNG inflated data size is invalid or compressed stream is incomplete")
    result = bytearray(width * height * 4)
    previous = bytearray(stride)
    cursor = output = 0
    for _ in range(height):
        filter_type = raw[cursor]
        if filter_type > 4:
            raise LogoError("PNG uses an invalid row filter")
        cursor += 1
        row = bytearray(raw[cursor:cursor + stride])
        cursor += stride
        for x in range(stride):
            left = row[x - channels] if x >= channels else 0
            up = previous[x]
            corner = previous[x - channels] if x >= channels else 0
            if filter_type == 1:
                prediction = left
            elif filter_type == 2:
                prediction = up
            elif filter_type == 3:
                prediction = (left + up) // 2
            elif filter_type == 4:
                estimate = left + up - corner
                dl, du, dc = abs(estimate - left), abs(estimate - up), abs(estimate - corner)
                prediction = left if dl <= du and dl <= dc else up if du <= dc else corner
            else:
                prediction = 0
            row[x] = (row[x] + prediction) & 255
        for x in range(0, stride, channels):
            if color == 0:
                red = green = blue = row[x]
                alpha = 0 if transparency is not None and red == transparency[0] else 255
            elif color == 2:
                red, green, blue = row[x:x + 3]
                alpha = 0 if transparency is not None and (red, green, blue) == transparency else 255
            elif color == 3:
                index = row[x]
                if index >= len(palette) // 3:
                    raise LogoError("PNG pixel refers to a missing palette entry")
                red, green, blue = palette[index * 3:index * 3 + 3]
                alpha = transparency[index] if transparency is not None and index < len(transparency) else 255
            elif color == 4:
                red = green = blue = row[x]
                alpha = row[x + 1]
            else:
                red, green, blue, alpha = row[x:x + 4]
            result[output:output + 4] = bytes((blue, green, red, alpha))
            output += 4
        previous = row
    return Logo(width, height, bytes(result))
