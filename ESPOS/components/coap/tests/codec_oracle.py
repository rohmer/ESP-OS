"""Compare valid CoAP wire packets against independent aiocoap encoding.

aiocoap is an optional, separately installed test dependency. This test performs
no network I/O. Malformed-input acceptance is deliberately not delegated to an
independent decoder: the strict wire rejection and semantic-option tests live
in codec_test.cpp/fuzz_test.cpp instead.
"""
import argparse
from pathlib import Path
import struct
import subprocess
import sys


def uint(value):
    return value.to_bytes((value.bit_length() + 7) // 8, "big")


def vectors():
    token = bytes(range(8))
    # name, message type, code, MID, token, ordered (number, raw bytes), payload
    yield "ping", 0, 0, 0x1234, b"", [], b""
    yield "empty_ack", 2, 0, 0x1234, b"", [], b""
    yield "reset", 3, 0, 0x1234, b"", [], b""
    yield "path_query", 0, 1, 0xABCD, token, [(11, b"sensors"), (11, b"temperature"), (15, b"unit=celsius")], b""
    yield "json_response", 2, 69, 0xABCD, token, [(12, b"\x32")], b'{"temperature":22}'
    yield "binary_non", 1, 2, 65535, token, [], b"\x00\xff\x80\x01"
    for delta in (12, 13, 268, 269, 65535):
        yield f"delta_{delta}", 0, 1, 0, b"", [(delta, b"\x2a")], b""
    for size in (0, 12, 13, 268, 269, 1024):
        yield f"length_{size}", 0, 1, 65535, b"", [(42, bytes(i & 255 for i in range(size)))], b""
    for value in (0, 255, 256, 65535, 65536, 0xFFFFFFFF):
        yield f"uint_{value}", 2, 69, 1, b"", [(14, uint(value))], b""
    yield "block_max", 0, 3, 1, token, [(27, uint((0xFFFFF << 4) | 8 | 6))], b"\x00\xff\x80\x01"
    yield "unicode_empty_path", 0, 4, 1, token, [(11, "café".encode()), (11, b""), (15, "x=α".encode())], b""
    yield "repeated_opaque", 0, 1, 1, b"", [(1, b""), (1, b"\x00\xff"), (4, b"\x00\xff"), (4, b"\x00\xff")], b""


def independently_encode(kind, code, mid, token, options, payload):
    """Small Python-struct encoder independent of either C++ or aiocoap."""
    def field(value):
        if value < 13:
            return value, b""
        if value < 269:
            return 13, struct.pack("!B", value - 13)
        return 14, struct.pack("!H", value - 269)

    output = bytearray(struct.pack("!BBH", 0x40 | kind << 4 | len(token), code, mid) + token)
    previous = 0
    for number, value in options:
        delta, delta_bytes = field(number - previous)
        length, length_bytes = field(len(value))
        output += bytes([delta << 4 | length]) + delta_bytes + length_bytes + value
        previous = number
    if payload:
        output += b"\xff" + payload
    return bytes(output)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    parser.add_argument("--aiocoap-path", type=Path)
    args = parser.parse_args()
    if args.aiocoap_path:
        sys.path.insert(0, str(args.aiocoap_path.resolve()))
    import aiocoap
    from aiocoap.numbers.optionnumbers import OptionNumber
    from aiocoap.optiontypes import OpaqueOption

    output = subprocess.check_output([str(args.executable.resolve())], text=True, timeout=30)
    actual = {}
    for line in output.splitlines():
        name, encoded = line.split()
        assert name not in actual, f"duplicate C++ vector {name}"
        actual[name] = bytes.fromhex(encoded)
    checked = 0
    for name, kind, code, mid, token, options, payload in vectors():
        # Wire-codec fixture: explicit IDs/tokens are intentional, unlike a
        # live Context that assigns these fields itself.
        message = aiocoap.Message(code=code, payload=payload)
        message.mtype, message.mid, message.token = kind, mid, token
        for number, value in options:
            message.opt.add_option(OpaqueOption(OptionNumber(number), value))
        expected = message.encode()
        assert expected == independently_encode(kind, code, mid, token, options, payload), name
        assert actual.pop(name) == expected, f"C++ encoding differs from aiocoap/struct: {name}"
        decoded = aiocoap.Message.decode(expected)
        assert int(decoded.mtype) == kind and int(decoded.code) == code and decoded.mid == mid
        assert decoded.token == token and decoded.payload == payload
        checked += 1
    assert not actual, f"unexpected C++ vectors: {actual.keys()}"
    print(f"COAP_ORACLE_OK aiocoap_and_struct_vectors={checked}")


if __name__ == "__main__":
    main()
