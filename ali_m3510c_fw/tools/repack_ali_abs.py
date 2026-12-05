#!/usr/bin/env python3
"""Replace the NCRC maincode chunk in a 4 MiB ALi image with this firmware.

The input dump is copied; its bootloader, other chunks, and bytes beyond the
replacement stream are preserved. The replacement is compressed as the original
LZMA-alone stream, with the same properties and known uncompressed size. Chunk
length and the ALi MPEG-2 CRC are updated.

This creates a simulator/research image. It does not certify physical-board
compatibility, partition semantics, or a safe programming method.
"""
from __future__ import annotations

import argparse
import hashlib
import lzma
import struct
import sys
from pathlib import Path

FLASH_SIZE = 0x400000
HEADER_SIZE = 0x80
CHUNK_CONTENT_HEADER = HEADER_SIZE - 16
MAINCODE_ID_HI = 0x01FE
LOAD_ADDRESS = 0x80000200
NO_CRC = 0x4E435243
# AliSimulator's C3503 family detects the C3503C (0xC000) revision by this
# instruction sequence from the vendor's C3503C board-init guard. Repacking
# removes the vendor program, so carry this as inert data in the replacement
# image when the source maincode has it; otherwise the simulator defaults to
# C3503D (0xD000), which is the wrong model for this dump.
C3503C_SIM_MARKER = struct.pack("<III", 0x3C030001, 0x34630050, 0x10430004)


class RepackError(Exception):
    """Invalid input or an image that cannot safely be repacked."""


def crc32_mpeg2(data: bytes, initial: int = 0xFFFFFFFF) -> int:
    """ALi MG_Table_Driven_CRC: CRC-32/MPEG-2, no reflection or final xor."""
    crc = initial
    for byte in data:
        crc ^= byte << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc


def _chunk_name(data: bytes, offset: int) -> str:
    field = data[offset + 16:offset + 32].split(b"\0", 1)[0].split(b"\xff", 1)[0]
    return field.decode("latin-1")


def find_maincode(image: bytes) -> tuple[int, int, int, int, int]:
    """Return (offset, id, length, span, crc) from the root-linked NCRC chain."""
    if len(image) != FLASH_SIZE:
        raise RepackError(f"input must be exactly 4 MiB (0x400000 bytes), got {len(image):#x}")
    if image[12:16] != b"NCRC":
        raise RepackError("input does not begin with an ALi NCRC chunk header")

    offset = 0
    seen: set[int] = set()
    for _ in range(64):
        if offset in seen or offset + HEADER_SIZE > len(image):
            raise RepackError(f"invalid/cyclic chunk chain at {offset:#x}")
        seen.add(offset)
        cid, length, span, crc = struct.unpack_from(">4I", image, offset)
        if cid in (0, 0xFFFFFFFF):
            raise RepackError(f"invalid chunk ID at {offset:#x}")
        name = _chunk_name(image, offset)
        if cid >> 16 == MAINCODE_ID_HI:
            if not name.lower().startswith("maincode"):
                raise RepackError(f"maincode ID at {offset:#x} has unexpected name {name!r}")
            if span < HEADER_SIZE or offset + span > len(image):
                raise RepackError("maincode allocation span is invalid")
            end = offset + 16 + length
            if end > offset + span or end > len(image):
                raise RepackError("maincode chunk length exceeds its allocation")
            return offset, cid, length, span, crc
        if not span:
            break
        if span < HEADER_SIZE or offset + span + HEADER_SIZE > len(image):
            raise RepackError(f"invalid next-chunk span {span:#x} at {offset:#x}")
        end = offset + 16 + length
        if end > offset + span:
            raise RepackError(f"chunk {name!r} overruns its allocation")
        offset += span
    raise RepackError("no maincode chunk (ID 0x01FExxxx) found in the NCRC chain")


def _lzma_info(stream: bytes) -> tuple[int, int, int, int, bytes]:
    if len(stream) < 13:
        raise RepackError("maincode LZMA stream is shorter than its 13-byte header")
    prop = stream[0]
    dict_size = int.from_bytes(stream[1:5], "little")
    uncompressed_size = int.from_bytes(stream[5:13], "little")
    if prop >= 225 or not 0x1000 <= dict_size <= 0x4000000:
        raise RepackError("maincode is not a supported LZMA-alone stream")
    if not 0 < uncompressed_size <= 0x4000000:
        raise RepackError(f"invalid LZMA output size {uncompressed_size:#x}")
    lc = prop % 9
    lp = (prop // 9) % 5
    pb = prop // 45
    if lc + lp > 4:
        raise RepackError(f"unsupported LZMA properties lc={lc}, lp={lp}")
    return prop, dict_size, uncompressed_size, lc, bytes((lp, pb))


def _decompress_maincode(stream: bytes) -> bytes:
    _prop, dict_size, expected, lc, rest = _lzma_info(stream)
    lp, pb = rest
    try:
        decoder = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[{
            "id": lzma.FILTER_LZMA1, "dict_size": dict_size,
            "lc": lc, "lp": lp, "pb": pb,
        }])
        result = decoder.decompress(stream[13:], max_length=expected)
    except lzma.LZMAError as exc:
        raise RepackError(f"cannot decompress the maincode LZMA stream: {exc}") from exc
    if len(result) != expected:
        raise RepackError(f"LZMA stream produced {len(result)} bytes; header declares {expected}")
    return result


def inspect_maincode(image: bytes) -> dict:
    offset, cid, length, span, crc = find_maincode(image)
    end = offset + 16 + length
    if length < CHUNK_CONTENT_HEADER + 13:
        raise RepackError("maincode chunk is too short for metadata and LZMA")
    stream = image[offset + HEADER_SIZE:end]
    if crc != NO_CRC:
        actual_crc = crc32_mpeg2(image[offset + 16:end])
        if actual_crc != crc:
            raise RepackError(f"maincode CRC mismatch: stored {crc:08X}, computed {actual_crc:08X}")
    load, entry = struct.unpack_from(">II", image, offset + 120)
    # These ALi bootloaders use an omitted address (0 or FFFFFFFF) to mean the
    # standard maincode destination and entry. Keep the original header bytes.
    if load in (0, 0xFFFFFFFF):
        load = LOAD_ADDRESS
    if entry in (0, 0xFFFFFFFF):
        entry = load
    if load != LOAD_ADDRESS or entry != LOAD_ADDRESS:
        raise RepackError(
            f"this firmware requires load/entry 0x{LOAD_ADDRESS:08X}; "
            f"dump resolves to 0x{load:08X}/0x{entry:08X}"
        )
    application = _decompress_maincode(stream)
    return {
        "offset": offset, "id": cid, "length": length, "span": span,
        "crc": crc, "stream": stream, "application": application,
    }


def _compress(application: bytes, original_stream: bytes) -> bytes:
    _prop, dict_size, _old_size, lc, rest = _lzma_info(original_stream)
    lp, pb = rest
    filters = [{"id": lzma.FILTER_LZMA1, "dict_size": dict_size,
                "lc": lc, "lp": lp, "pb": pb}]
    try:
        stream = bytearray(lzma.compress(application, format=lzma.FORMAT_ALONE, filters=filters))
    except lzma.LZMAError as exc:
        raise RepackError(f"LZMA compression failed: {exc}") from exc
    if len(stream) < 13:
        raise RepackError("compressor returned a truncated LZMA-alone stream")
    # ALi's decoder needs the exact output size instead of FORMAT_ALONE's
    # conventional all-ones/unknown-size marker.
    stream[5:13] = len(application).to_bytes(8, "little")
    return bytes(stream)


def package_image(original: bytes, firmware: bytes) -> tuple[bytes, dict]:
    if not firmware:
        raise RepackError("replacement firmware is empty")
    old = inspect_maincode(original)
    # The C3503C source image carries the fingerprint AliSimulator uses to
    # choose variant 0xC000. Keep it as inert trailing data so the unmodified
    # AliSimulator recognizes the same board after the vendor app is replaced.
    # The receiver startup clears .bss before using it; this marker is never run.
    marker_added = C3503C_SIM_MARKER in old["application"] and C3503C_SIM_MARKER not in firmware
    application = firmware + (C3503C_SIM_MARKER if marker_added else b"")
    offset, span = old["offset"], old["span"]
    stream = _compress(application, old["stream"])
    total = HEADER_SIZE + len(stream)
    if total > span:
        raise RepackError(f"new maincode uses {total:#x} bytes; allocation is only {span:#x}")
    new_length = total - 16

    updated = bytearray(original)
    struct.pack_into(">I", updated, offset + 4, new_length)
    stream_start = offset + HEADER_SIZE
    stream_end = stream_start + len(stream)
    updated[stream_start:stream_end] = stream
    allocation_end = offset + span
    crc = crc32_mpeg2(updated[offset + 16:offset + 16 + new_length])
    struct.pack_into(">I", updated, offset + 12, crc)

    result = bytes(updated)
    check = inspect_maincode(result)
    if check["application"] != application:
        raise RepackError("post-pack decompression differs from the replacement firmware")
    if result[:offset] != original[:offset] or result[allocation_end:] != original[allocation_end:]:
        raise RepackError("repack modified bytes outside the maincode allocation")
    metadata = {
        "size": len(result),
        "sha256": hashlib.sha256(result).hexdigest(),
        "maincode_offset": offset,
        "maincode_span": span,
        "maincode_length": new_length,
        "compressed_bytes": len(stream),
        "uncompressed_bytes": len(application),
        "firmware_bytes": len(firmware),
        "crc32_mpeg2": f"0x{crc:08X}",
        "firmware_sha256": hashlib.sha256(firmware).hexdigest(),
        "application_sha256": hashlib.sha256(application).hexdigest(),
        "alisimulator_c3503c_marker_added": marker_added,
        "dump_sha256": hashlib.sha256(original).hexdigest(),
    }
    return result, metadata


def selftest() -> int:
    """Exercise package, CRC, decompression, preservation, and size failure."""
    app = (b"MIPS application test @ 0x80000200\x00" * 97) + bytes(range(128))
    image = bytearray(b"\xFF" * FLASH_SIZE)
    root_span = 0x1000
    struct.pack_into(">4I", image, 0, 0x23010010, 0, root_span, NO_CRC)
    image[12:16] = b"NCRC"
    image[16:26] = b"bootloader"
    main_offset = root_span
    stream = lzma.compress(app, format=lzma.FORMAT_ALONE, filters=[{
        "id": lzma.FILTER_LZMA1, "dict_size": 0x800000,
        "lc": 0, "lp": 2, "pb": 2,
    }])
    stream = bytearray(stream)
    stream[5:13] = len(app).to_bytes(8, "little")
    length = CHUNK_CONTENT_HEADER + len(stream)
    struct.pack_into(">4I", image, main_offset, 0x01FE0101, length, 0x10000, 0)
    image[main_offset + 16:main_offset + 32] = b"maincode\0".ljust(16, b"\0")
    image[main_offset + 32:main_offset + 48] = b"1.0.0\0".ljust(16, b"\0")
    struct.pack_into(">II", image, main_offset + 120, LOAD_ADDRESS, LOAD_ADDRESS)
    image[main_offset + HEADER_SIZE:main_offset + HEADER_SIZE + len(stream)] = stream
    image[main_offset + 12:main_offset + 16] = struct.pack(
        ">I", crc32_mpeg2(image[main_offset + 16:main_offset + 16 + length]))

    try:
        packed, report = package_image(bytes(image), app)
        if len(packed) != FLASH_SIZE or report["uncompressed_bytes"] != len(app):
            raise RepackError("selftest size/report mismatch")
        if packed[:main_offset] != bytes(image[:main_offset]):
            raise RepackError("selftest prefix was not preserved")
        if packed[main_offset + 0x10000:] != bytes(image[main_offset + 0x10000:]):
            raise RepackError("selftest suffix was not preserved")
        bad = bytearray(packed)
        bad[main_offset + 12] ^= 1
        try:
            inspect_maincode(bytes(bad))
        except RepackError:
            pass
        else:
            raise RepackError("selftest did not reject a bad CRC")
    except RepackError as exc:
        print(f"selftest: FAIL ({exc})", file=sys.stderr)
        return 1
    print("selftest: PASS (NCRC parse, LZMA round-trip, CRC, and preservation)")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--dump", type=Path, help="source 4 MiB ALi NCRC dump")
    parser.add_argument("--firmware", type=Path, help="flat binary linked at 0x80000200")
    parser.add_argument("--output", type=Path, help="output .abs path (never overwrites the input)")
    parser.add_argument("--manifest", type=Path, help="optional JSON record of input/output hashes")
    parser.add_argument("--selftest", action="store_true", help="run synthetic package checks")
    args = parser.parse_args(argv)
    if args.selftest:
        return selftest()
    if not (args.dump and args.firmware and args.output):
        parser.error("--dump, --firmware, and --output are required")
    try:
        source = args.dump.read_bytes()
        application = args.firmware.read_bytes()
        packed, report = package_image(source, application)
        if args.output.resolve() == args.dump.resolve():
            raise RepackError("output path must not overwrite the source dump")
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(packed)
        if args.manifest:
            import json
            args.manifest.parent.mkdir(parents=True, exist_ok=True)
            args.manifest.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"wrote {args.output} ({len(packed)} bytes)")
        print(f"  maincode: 0x{report['maincode_offset']:06X}, allocation 0x{report['maincode_span']:X}")
        print(f"  LZMA: {report['uncompressed_bytes']} -> {report['compressed_bytes']} bytes")
        if report["alisimulator_c3503c_marker_added"]:
            print("  AliSimulator: retained C3503C variant fingerprint as inert data")
        print(f"  ALi CRC-32/MPEG-2: {report['crc32_mpeg2']}")
        print(f"  firmware SHA-256: {report['firmware_sha256']}")
        print(f"  output SHA-256:   {report['sha256']}")
    except (OSError, RepackError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
