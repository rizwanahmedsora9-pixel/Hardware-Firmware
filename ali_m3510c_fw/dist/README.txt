AMS NETWORKS DVB-S2 receiver -- firmware 1.1.0 (2026-12-05)
ALi C3503 / M3510C, MIPS32r2, 4 MiB SPI-NOR

Files -- pick by the loader you have
  ali_m3510c_fw.bin           154,446 bytes, raw maincode, NO header. Load at
                              0x80000200 and run. This is what our simulator
                              and the AliSimulator harness boot; it is NOT an
                              upgrade package and a vendor loader will reject it.
  FIRMWARE.BIN                154,482 bytes. The same payload wrapped in the
                              36-byte ALIFW01 header (magic, version, length,
                              payload CRC32, build date, header CRC32) that the
                              firmware's own USB/OTA upgrade path validates.
                              Use this one for anything that expects an upgrade
                              file. Verified here: payload CRC 0x2CC8E691 and
                              header CRC both match on unpack.
  ali_m3510c_fw_full_4mb.bin  4 MiB image with the payload at 0x020000. The
                              bootloader region (0x0..0x1FFFF) is ERASED: this
                              is for the serial loader only, never for writing
                              over a live unit.

Which file do I need?
  "It rejected my file" is almost always the wrong container, not a bad build.
  A vendor loader or the receiver's own upgrade screen wants a header; the raw
  payload has none.

    our tools and simulators     -> ali_m3510c_fw.bin   (raw, no header)
    a loader that inspects files -> FIRMWARE.BIN        (ALIFW01, 36-byte header)
    a real ALi receiver          -> neither. It wants its own packed image, and
                                    that is not published here: docs/BRINGUP.md §3

  FIRMWARE.BIN is validated by the firmware's own code, not just by a script:
    make ota-llvm     rebuilds it from build/llvm (no mipsel toolchain needed)
    make ota-check    runs ota_check()/ota_apply() on the shipped file:
                      container ACCEPTED, raw payload REJECTED, payload written
                      byte-exact at 0x020000, bootloader region untouched.
  Both are reproducible: the checked-in FIRMWARE.BIN is byte-identical to what
  make ota-llvm produces today (md5 below).

Running it in AliSimulator
  The emulator boots flash dumps and runs the board's own bootloader. We ship
  only maincode, so use the harness that ships with it:

    pip install unicorn capstone numpy pillow
    ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
      python3 tools/alisim_boot.py dist/ali_m3510c_fw.bin shots 09,19,40

  09 = MENU, 19 = DOWN, 40 = UP, 44 = OK, 45 = EXIT (keys are sent as NEC
  frames through the emulated M6303 receiver).

Nothing here is an official ALi .abs/NCRC container. The receiver's stock
bootloader only accepts its own signed/packed image; see docs/BRINGUP.md §3.

Checksums
  md5  ec479b0204d59f9549b26c06f37e1bff  ali_m3510c_fw.bin
  md5  ce25956ecb7e9c84f94ed1875b232d6a  FIRMWARE.BIN
  md5  87059851b9cbb8d4c91087129f19a5bf  ali_m3510c_fw_full_4mb.bin
  maincode crc32 0x2CC8E691  sha256 08bed6314909e86f...

Known limits (docs/BRINGUP.md §2): flash controller and tuner/demux/AV bases
are still hypotheses; they fail closed and log FAILED (continuing).
