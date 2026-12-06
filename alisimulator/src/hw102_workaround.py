"""HW102's firmware-derived IR profile and fingerprint-scoped gate fallback.

The normal C3503C path supplies the missing OTP self-check record through an
image sidecar or built-in overlay for the validated HW102 build-5079 maincode
and one tested P1 branch-patched variant. Other C3503 builds get only the
family's best-effort IR coding; this module retains the HW102 RAM bypass as an
optional fallback, off by default in the TV GUI.
"""
from __future__ import annotations

import hashlib
import os

from uc_const import UC_MIPS_REG_GP


HW102_SHA1 = "b1572174fac6da422591b6e9049a9696049af0cd"
HW102_REPOSITORY_DUMP_SHA1 = "abca1371e892857ccb5dfca478a464a37dc1c9d1"
HW102_MAINCODE_SHA256 = "76f025bddfdaace40eb42f4706e49c9f585c13557dd166d37c72bb313db4bb2b"
# The user-linked dump_P1.abs has the same 9,773,336-byte build-5079 maincode
# except for the one MIPS BNE at offset 0x2426F8 replaced by NOP. This exact
# patched fingerprint passed OTP-gate and MENU/RIGHT navigation tests.
HW102_P1_MAINCODE_SHA256 = "f9ae888fe2050e0e636f085babb04e657dbb309f37b3c4907b877071df672e39"
HW102_GATE_GP_OFFSET = 0x6E68
HW102_IR_CODING = "ext00"

# Exact outer-image hashes for the two original containers. Other C3503
# containers are accepted only if their decompressed maincode hashes to the
# original build-5079 or this specifically tested P1 fingerprint.
_HW102_MAINCODE_PROFILE_SHA256S = frozenset((HW102_MAINCODE_SHA256, HW102_P1_MAINCODE_SHA256))
_HW102_IMAGE_SIDECARS = {
    HW102_SHA1: "HW102.02.999-V-5079-By-www.receiveroption.com.abs.json",
    HW102_REPOSITORY_DUMP_SHA1: "dump202611220911.abs.json",
}
_HW102_MAINCODE_PROFILE = "__hw102_build_5079_maincode_profile__"

# {firmware VKEY: 16-bit IR table code}. Extracted from the HW102 profile
# 0x4040 at 0x8090D154 and validated by dynamic dispatch. Entries with a
# duplicate VKEY retain the first profile row, matching the firmware scanner.
# ir_remote.frame_from_ir16(code, "ext00") turns each into its tested NEC frame.
HW102_IR_KEY_TABLE = {
    0: 0x40FF, 1: 0x407F, 2: 0x40BF, 3: 0x403F, 4: 0x40DF,
    5: 0x405F, 6: 0x409F, 7: 0x401F, 8: 0x40EF, 9: 0x406F,
    10: 0x40F7, 11: 0x4077, 12: 0x402F, 13: 0x408F, 14: 0x404F,
    15: 0x40FD, 16: 0x40BD, 19: 0x40AF, 20: 0x400F,
    21: 0x4027, 22: 0x4047, 23: 0x40CF, 24: 0x40D5, 26: 0x40A5,
    29: 0x407D, 36: 0x4057, 37: 0x40C7, 38: 0x4007, 39: 0x4087,
    42: 0x40A7, 43: 0x4025, 44: 0x4035, 45: 0x4015, 46: 0x405D,
    49: 0x40C5, 50: 0x4097, 53: 0x4097, 54: 0x4017, 55: 0x40E7,
    56: 0x4067, 60: 0x40ED, 61: 0x40D7, 63: 0x4037, 65: 0x409D,
    66: 0x40B7, 67: 0x401D, 68: 0x403D, 75: 0x40E7, 82: 0x40AD,
    86: 0x40DD,
}

_IMAGE_MATCH_CACHE = {}


def _is_known_hw102_maincode(code: bytes | bytearray) -> bool:
    """Whether decompressed maincode matches a validated HW102 fingerprint."""
    return bool(code) and hashlib.sha256(code).hexdigest() in _HW102_MAINCODE_PROFILE_SHA256S


def _hw102_profile_token(path: str | os.PathLike | None):
    """Return a sidecar name/profile token for a known image, or None.

    Exact known container hashes are fastest. Other C3503-style containers are
    accepted only when their decompressed maincode matches the validated
    build-5079 image or the explicitly tested P1 BNE-to-NOP variant byte-for-
    byte; a different C3503 firmware does not receive the HW102 OTP record or
    special table.
    """
    if not path:
        return None
    try:
        path = os.path.realpath(os.fspath(path))
        st = os.stat(path)
    except (OSError, TypeError, ValueError):
        return None
    cache_key = (path, st.st_size, st.st_mtime_ns)
    if cache_key in _IMAGE_MATCH_CACHE:
        return _IMAGE_MATCH_CACHE[cache_key]
    digest = hashlib.sha1()
    try:
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1024 * 1024), b""):
                digest.update(block)
    except OSError:
        return None
    token = _HW102_IMAGE_SIDECARS.get(digest.hexdigest())
    if token is None and st.st_size <= 0x2000000 and path.lower().endswith((".abs", ".bin")):
        try:
            with open(path, "rb") as f:
                image = f.read()
            from chips.base import maincode
            from chips.c3503 import C3503
            if C3503.matches(image):
                code = maincode(image)
                if _is_known_hw102_maincode(code):
                    token = _HW102_MAINCODE_PROFILE
        except Exception:
            # A file that cannot be decoded as an ALi C3503 image is simply
            # not this profile; Browse must continue to support other dumps.
            token = None
    _IMAGE_MATCH_CACHE[cache_key] = token
    return token


def is_hw102_image(path: str | os.PathLike | None) -> bool:
    """Whether the image is a known container or an allowlisted maincode fingerprint."""
    return _hw102_profile_token(path) is not None


def _hw102_emulator_profile():
    """A small runtime sidecar overlay for another container of the same code."""
    return {
        "device": {
            "irCoding": HW102_IR_CODING,
            "tunerModel": {"chip": "m3031", "address": 32},
            "otp": {
                "0x1c0": "15e857a6be62471248a852a3e886b8ed",
                "0x210": "00005000",
            },
        },
        "simulator": {
            "note": "Built-in emulator-only profile for the validated HW102 build-5079 maincode and its tested P1 BNE-to-NOP variant; OTP 0x1c0 is not hardware-dumped."
        },
    }


def bundled_sidecar_for_image(path: str | os.PathLike | None):
    """Return the bundled sidecar/overlay for a known firmware image.

    The GUI uses this when a recognized file is browsed from elsewhere without
    adjacent JSON. An exact container gets its image-specific JSON; a different
    container with the same maincode gets a built-in runtime overlay.
    """
    token = _hw102_profile_token(path)
    if token is None:
        return None
    if token == _HW102_MAINCODE_PROFILE:
        return _hw102_emulator_profile()
    root = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
    candidate = os.path.join(root, "dumps", token)
    return candidate if os.path.isfile(candidate) else _hw102_emulator_profile()


def install_hw102_ir_profile(sim):
    """Install the validated HW102 key table and extended-NEC coding.

    The profile table is image-specific because this firmware keeps 14-byte
    records that the generic 8-byte RAM scanner does not recognize. This does
    not touch the firmware's gate or any guest memory.
    """
    if not is_hw102_image(getattr(sim, "dump_path", None)):
        return False
    sim._ir_key_table = dict(HW102_IR_KEY_TABLE)
    sim.ir_coding = HW102_IR_CODING
    return True


def apply_input_workaround(sim):
    """Apply the legacy HW102-maincode gate bypass as an explicit fallback.

    The normal fix is the matching sidecar/profile OTP 0x1c0 record, consumed
    by the C3503 OTP controller model. This function is retained for
    diagnostics or a user-selected fallback only; the TV GUI leaves it off by
    default. Returns diagnostic details, or ``None`` for other maincode.
    """
    if not install_hw102_ir_profile(sim):
        return None

    try:
        mu = getattr(sim, "mu", None)
        gp = int(mu.reg_read(UC_MIPS_REG_GP)) & 0xFFFFFFFF
        gate_addr = (gp - HW102_GATE_GP_OFFSET) & 0xFFFFFFFF
        ram_start = 0x80000000
        ram_end = ram_start + int(sim.ram_size)
        if gate_addr < ram_start or gate_addr + 4 > ram_end:
            return {"ok": False, "reason": "GP-derived gate address is outside guest RAM",
                    "gp": gp, "gate_address": gate_addr}
        before = bytes(sim.peek(gate_addr, 4))
        sim.poke(gate_addr, b"\0\0\0\0")
        after = bytes(sim.peek(gate_addr, 4))
        return {
            "ok": after == b"\0\0\0\0",
            "gp": gp,
            "gate_address": gate_addr,
            "gate_before": int.from_bytes(before, "little"),
            "gate_after": int.from_bytes(after, "little"),
        }
    except Exception as exc:
        return {"ok": False, "reason": f"could not clear the input gate: {exc}",
                "gp": None, "gate_address": None}
