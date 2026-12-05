#!/usr/bin/env python3
"""Pack a linked firmware image into a 4 MiB SPI NOR dump.

Layout this script enforces (the same map the firmware uses):

    0x000000  bootloader      128 KiB   NEVER written by this tool
    0x020000  maincode        3.5 MiB
    0x3A0000  logo             128 KiB
    0x3C0000  defaultdb        128 KiB
    0x3E0000  userdb A          64 KiB
    0x3F0000  userdb B          64 KiB

Two modes:
  * default  — build/full_4mb_flash.bin, the whole chip image
  * --ota    — FIRMWARE.BIN, header + payload only, the file the USB upgrade path
               consumes (36-byte header, see app/usb_ota_upgrade.h)

Safety rules, all deliberate:
  * the bootloader region is never touched: if it comes from --base it is kept
    byte for byte, otherwise it stays erased (0xFF) and the tool says so;
  * NCRC chunked vendor dumps are rejected as --base: their chunk map is not
    the flat partition layout emitted here, so replacing bytes at 0x020000 may
    destroy vendor metadata/data even while preserving the first 128 KiB;
  * an image that does not fit its partition is an error, not a truncation;
  * the user-database banks are left alone (erased) so a reflash does not
    destroy the customer's channel list when the bootloader preserves them.
"""
from __future__ import annotations

import argparse
import hashlib
import struct
import sys
import zlib
from pathlib import Path

FLASH_SIZE = 4 * 1024 * 1024
SECTOR = 4096

PART_BOOTLOADER = 0x000000
PART_MAINCODE = 0x020000
PART_LOGO = 0x3A0000
PART_DEFAULTDB = 0x3C0000
PART_USERDB_A = 0x3E0000
PART_USERDB_B = 0x3F0000

PART_SIZES = {
    "maincode": (PART_MAINCODE, PART_LOGO - PART_MAINCODE),
    "logo": (PART_LOGO, PART_DEFAULTDB - PART_LOGO),
    "defaultdb": (PART_DEFAULTDB, PART_USERDB_A - PART_DEFAULTDB),
}

OTA_MAGIC = b"ALIFW01\x00"
OTA_HDR_LEN = 36


class PackError(Exception):
    pass


def read_file(path: Path, what: str) -> bytes:
    if not path.exists():
        raise PackError(f"{what} not found: {path}")
    return path.read_bytes()


def ncrc_chunks(data: bytes) -> list[tuple[int, str]]:
    """Return the linked NCRC chunk headers at the start of an ALi flash dump.

    These vendor containers are not the flat maincode layout this packer emits.
    In particular, overlaying bytes at PART_MAINCODE can destroy chunk headers,
    keys, and vendor data even when the bootloader's first 128 KiB is preserved.
    """
    chunks: list[tuple[int, str]] = []
    offset = 0
    for _ in range(64):
        if offset + 0x40 > len(data):
            break
        cid, length, next_rel, _crc = struct.unpack_from(">IIII", data, offset)
        if (cid in (0, 0xFFFFFFFF) or length > len(data) - offset
                or (not chunks and data[offset + 12:offset + 16] != b"NCRC")):
            break
        name = data[offset + 16:offset + 32].split(b"\0", 1)[0].decode("latin-1")
        if not name:
            break
        chunks.append((offset, name))
        if next_rel:
            if offset + next_rel <= offset or offset + next_rel + 0x40 > len(data):
                break
            offset += next_rel
        else:
            # Some final chunks omit an explicit link; the following header,
            # if any, is immediately after the chunk body and its 0x80 header.
            after = offset + length + 0x80
            if (after + 0x40 <= len(data)
                    and struct.unpack_from(">I", data, after)[0] not in (0, 0xFFFFFFFF)
                    and data[after + 12:after + 16] == b"NCRC"):
                offset = after
            else:
                break
    return chunks


def build_image(maincode: bytes, logo: bytes | None, defaultdb: bytes | None,
                base: bytes | None) -> bytearray:
    if len(maincode) == 0:
        raise PackError("maincode image is empty")
    off, size = PART_SIZES["maincode"]
    if len(maincode) > size:
        raise PackError(
            f"maincode is {len(maincode)} bytes, partition holds {size} "
            f"({len(maincode) - size} over) — split the build, do not truncate"
        )

    if base is not None:
        if len(base) != FLASH_SIZE:
            raise PackError(f"--base must be exactly {FLASH_SIZE} bytes, got {len(base)}")
        chunks = ncrc_chunks(base)
        if chunks:
            found = ", ".join(f"{name}@0x{offset:06X}" for offset, name in chunks[:4])
            raise PackError(
                "--base is an ALi NCRC chunked dump ("
                f"{found}). This packer emits flat maincode at 0x{PART_MAINCODE:06X}; "
                "that would overwrite the dump's chunk metadata/data. Refusing. "
                "Use a vendor-aware packer for this exact image format, or only "
                "proceed after independently reconciling the on-flash layout."
            )
        image = bytearray(base)
    else:
        image = bytearray(b"\xFF" * FLASH_SIZE)

    image[off:off + len(maincode)] = maincode

    if logo is not None:
        loff, lsize = PART_SIZES["logo"]
        if len(logo) > lsize:
            raise PackError(f"logo is {len(logo)} bytes, partition holds {lsize}")
        image[loff:loff + len(logo)] = logo

    if defaultdb is not None:
        doff, dsize = PART_SIZES["defaultdb"]
        if len(defaultdb) > dsize:
            raise PackError(f"defaultdb is {len(defaultdb)} bytes, partition holds {dsize}")
        image[doff:doff + len(defaultdb)] = defaultdb

    return image


def show_layout(image: bytes) -> str:
    lines = []
    regions = [
        ("bootloader", PART_BOOTLOADER, PART_MAINCODE),
        ("maincode", PART_MAINCODE, PART_LOGO),
        ("logo", PART_LOGO, PART_DEFAULTDB),
        ("defaultdb", PART_DEFAULTDB, PART_USERDB_A),
        ("userdb A", PART_USERDB_A, PART_USERDB_B),
        ("userdb B", PART_USERDB_B, FLASH_SIZE),
    ]
    for name, start, end in regions:
        chunk = image[start:end]
        used = len(chunk) - sum(1 for b in chunk if b == 0xFF)
        state = "erased" if used == 0 else f"{used} bytes in use"
        lines.append(f"  0x{start:06X}-0x{end - 1:06X}  {name:<11} {state}")
    return "\n".join(lines)


def image_build_date(payload: bytes) -> int:
    """Recover YYYYMMDD from FW_BUILD_DATE="YYYY-MM-DD" if the image holds it.

    The build embeds its own date in a string literal, so the upgrade header can
    describe the image instead of the day someone happened to pack it. Returns
    the historic default when the string is absent (older builds).
    """
    import re
    for hit in re.finditer(rb"(\d{4})-(\d{2})-(\d{2})", payload):
        y, mo, d = (int(g) for g in hit.groups())
        if 2000 <= y <= 2100 and 1 <= mo <= 12 and 1 <= d <= 31:
            return y * 10000 + mo * 100 + d
    return 20261204


def ota_file(payload: bytes, version: int, build_date: int) -> bytes:
    """Header layout must match `ota_header_t` in app/usb_ota_upgrade.h:

        char magic[8]; u32 version; u32 payload_len; u32 payload_crc;
        u32 build_date; u32 header_crc; u8 reserved[8];

    header_crc covers the 24 bytes before it, which is what the firmware
    recomputes with crc32_ieee(&h, offsetof(header_crc), 0).
    """
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    head = struct.pack("<8sIIII", OTA_MAGIC, version, len(payload), crc, build_date)
    assert len(head) == 24
    head_crc = zlib.crc32(head) & 0xFFFFFFFF
    head += struct.pack("<I", head_crc) + b"\x00" * 8
    assert len(head) == OTA_HDR_LEN, len(head)
    return head + payload


def selftest() -> int:
    """Build an image from synthetic parts and check every invariant we rely on."""
    fails = 0

    def check(cond: bool, what: str) -> None:
        nonlocal fails
        if not cond:
            print(f"  FAIL {what}")
            fails += 1

    payload = bytes(range(256)) * 64                     # 16 KiB, deterministic
    img = build_image(payload, payload[:4096], payload[:8192], None)
    check(len(img) == FLASH_SIZE, "image size")
    check(img[PART_MAINCODE:PART_MAINCODE + len(payload)] == payload, "maincode placed")
    check(img[:PART_MAINCODE] == b"\xFF" * PART_MAINCODE, "bootloader untouched")
    check(img[PART_LOGO:PART_LOGO + 4096] == payload[:4096], "logo placed")
    check(img[PART_USERDB_A:] == b"\xFF" * (FLASH_SIZE - PART_USERDB_A), "userdb erased")

    # A --base image must keep its bootloader byte for byte.
    base = bytearray(b"\xFF" * FLASH_SIZE)
    base[:0x100] = b"BOOT" * 64
    img2 = build_image(payload, None, None, bytes(base))
    check(img2[:0x100] == b"BOOT" * 64, "base bootloader preserved")

    # A valid NCRC signature at the flash root is a vendor chunk container,
    # not a flat layout. Refuse it even when the first 128 KiB looks preserved.
    ncrc_base = bytearray(b"\xFF" * FLASH_SIZE)
    struct.pack_into(">IIII", ncrc_base, 0, 0x23010010, 0, 0, 0)
    ncrc_base[12:16] = b"NCRC"
    ncrc_base[16:26] = b"bootloader"
    try:
        build_image(payload, None, None, bytes(ncrc_base))
        check(False, "NCRC base rejected")
    except PackError as exc:
        check("NCRC chunked dump" in str(exc), "NCRC base rejection explains layout conflict")

    # Oversize must raise, never truncate.
    try:
        build_image(b"\x00" * (PART_SIZES["maincode"][1] + 1), None, None, None)
        check(False, "oversize maincode rejected")
    except PackError:
        pass

    # OTA container: header length, magic, CRC round-trip.
    ota = ota_file(payload, 7, 20261204)
    check(len(ota) == OTA_HDR_LEN + len(payload), "ota length")
    magic, ver, plen, pcrc, bdate, hcrc = struct.unpack("<8sIIIII", ota[:28])
    check(magic == OTA_MAGIC, "ota magic")
    check(ver == 7 and plen == len(payload) and bdate == 20261204, "ota fields")
    check(pcrc == zlib.crc32(payload) & 0xFFFFFFFF, "ota payload crc")
    check(hcrc == zlib.crc32(ota[:24]) & 0xFFFFFFFF, "ota header crc")
    check(ota[28:36] == b"\x00" * 8, "ota reserved zeroed")

    # The firmware's MPEG-2 CRC and this zlib CRC must not be confused: a section
    # carrying its own MPEG CRC must give remainder 0 under the MPEG algorithm.
    check(mpeg_crc(payload + mpeg_crc_bytes(payload)) == 0, "mpeg2 crc self-check")

    print(f"selftest: {'PASS' if fails == 0 else 'FAILED'} ({fails} failure(s))")
    return 0 if fails == 0 else 1


def mpeg_crc_bytes(data: bytes) -> bytes:
    poly = 0x04C11DB7
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte << 24
        for _ in range(8):
            crc = ((crc << 1) ^ poly) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc.to_bytes(4, "big")


def mpeg_crc(data: bytes) -> int:
    poly = 0x04C11DB7
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte << 24
        for _ in range(8):
            crc = ((crc << 1) ^ poly) & 0xFFFFFFFF if crc & 0x80000000 else (crc << 1) & 0xFFFFFFFF
    return crc


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--elf-bin", default="build/ali_m3510c_fw.bin")
    ap.add_argument("--logo", default=None)
    ap.add_argument("--defaultdb", default=None)
    ap.add_argument("--base", default=None, help="compatible flat-layout 4 MiB base; NCRC vendor dumps are refused")
    ap.add_argument("--out", default="build/full_4mb_flash.bin")
    ap.add_argument("--ota", default=None, help="also write an OTA container to this path")
    ap.add_argument("--version", type=int, default=1)
    ap.add_argument("--build-date", type=int, default=None,
                    help="YYYYMMDD stamped into the OTA header; defaults to "
                         "FW_BUILD_DATE from the image when the build recorded "
                         "one, so an upgrade file describes the build it carries")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest()

    try:
        maincode = read_file(Path(args.elf_bin), "firmware image")
        logo = read_file(Path(args.logo), "logo") if args.logo else None
        defaultdb = read_file(Path(args.defaultdb), "default database") if args.defaultdb else None
        base = read_file(Path(args.base), "base dump") if args.base else None

        image = build_image(maincode, logo, defaultdb, base)
        out = Path(args.out)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(image)

        if base is None:
            print("warning: no --base given, the bootloader region is left erased (0xFF);")
            print("         flash this image only through the serial loader, never over a live unit.")

        print(f"wrote {out} ({len(image)} bytes)")
        print(show_layout(bytes(image)))
        print(f"  maincode crc32 0x{zlib.crc32(maincode) & 0xFFFFFFFF:08X}  "
              f"sha256 {hashlib.sha256(maincode).hexdigest()[:16]}...")

        if args.ota:
            blob = ota_file(maincode, args.version, args.build_date or image_build_date(maincode))
            Path(args.ota).write_bytes(blob)
            print(f"wrote {args.ota} ({len(blob)} bytes, OTA header v{args.version})")
    except PackError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
