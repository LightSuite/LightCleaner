"""Pack data/winapp2.ini into a compact LZNT1 RCDATA blob.

Usage: python scripts/pack-winapp2.py <input.ini> <output.bin>

Output format: 8-byte magic "LCLZNT1\\0", uint32 original size (LE), then an
LZNT1 stream produced by ntdll!RtlCompressBuffer. The app expands it in memory
with ntdll!RtlDecompressBuffer at load time, so the extracted rule set is
identical while the shipped binary no longer carries the 1.8 MB plaintext
rule database. Kept dependency-free: only the Python stdlib and ntdll.
"""
import ctypes
import os
import struct
import sys
from ctypes import wintypes

MAGIC = b"LCLZNT1\x00"
COMPRESSION_FORMAT_LZNT1 = 2
CHUNK_SIZE = 4096


def compress_lznt1(data: bytes) -> bytes:
    if not data:
        return b""
    nt = ctypes.WinDLL("ntdll")
    get_ws = nt.RtlGetCompressionWorkSpaceSize
    get_ws.argtypes = [
        wintypes.USHORT,
        ctypes.POINTER(wintypes.ULONG),
        ctypes.POINTER(wintypes.ULONG),
    ]
    get_ws.restype = wintypes.ULONG
    comp = nt.RtlCompressBuffer
    comp.argtypes = [
        wintypes.USHORT,
        ctypes.c_void_p,
        wintypes.ULONG,
        ctypes.c_void_p,
        wintypes.ULONG,
        wintypes.ULONG,
        ctypes.POINTER(wintypes.ULONG),
        ctypes.c_void_p,
    ]
    comp.restype = wintypes.ULONG

    comp_ws = wintypes.ULONG(0)
    frag_ws = wintypes.ULONG(0)
    status = get_ws(COMPRESSION_FORMAT_LZNT1, ctypes.byref(comp_ws), ctypes.byref(frag_ws))
    if status != 0:
        raise RuntimeError(f"RtlGetCompressionWorkSpaceSize failed: 0x{status & 0xffffffff:08x}")

    src = ctypes.create_string_buffer(data, len(data))
    # LZNT1 worst-case overhead is small; leave generous headroom.
    cap = len(data) + len(data) // 8 + 65536
    dst = ctypes.create_string_buffer(cap)
    workspace = ctypes.create_string_buffer(max(comp_ws.value, 1))
    final = wintypes.ULONG(0)
    status = comp(
        COMPRESSION_FORMAT_LZNT1,
        src,
        len(data),
        dst,
        cap,
        CHUNK_SIZE,
        ctypes.byref(final),
        workspace,
    )
    if status != 0:
        raise RuntimeError(f"RtlCompressBuffer failed: 0x{status & 0xffffffff:08x}")
    return dst.raw[: final.value]


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: pack-winapp2.py <input.ini> <output.bin>", file=sys.stderr)
        return 2
    src_path, dst_path = sys.argv[1], sys.argv[2]
    with open(src_path, "rb") as handle:
        data = handle.read()
    packed = MAGIC + struct.pack("<I", len(data)) + compress_lznt1(data)
    parent = os.path.dirname(os.path.abspath(dst_path))
    os.makedirs(parent, exist_ok=True)
    tmp_path = dst_path + ".tmp"
    with open(tmp_path, "wb") as handle:
        handle.write(packed)
    os.replace(tmp_path, dst_path)
    print(f"packed winapp2: {len(data)} -> {len(packed)} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
