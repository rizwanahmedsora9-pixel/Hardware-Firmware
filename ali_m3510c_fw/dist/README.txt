AMS NETWORKS DVB-S2 receiver -- firmware 1.1.0 (2026-12-05)
ALi C3503 / M3510C, MIPS32r2, 4 MiB SPI-NOR

Files
  ali_m3510c_fw.bin           154,446 bytes. The maincode payload: load at
                              0x80000200 and run. This is the file the image
                              was verified with (in-repo JS sim + AliSimulator).
  ali_m3510c_fw_full_4mb.bin  4 MiB image with the payload at 0x020000. The
                              bootloader region (0x0..0x1FFFF) is ERASED: this
                              is for the serial loader only, never for writing
                              over a live unit.

Running it in AliSimulator
  The emulator boots flash dumps and runs the board's own bootloader. We ship
  only maincode, so use the harness that ships with it:

    pip install unicorn capstone numpy pillow
    ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
      python3 tools/alisim_boot.py dist/ali_m3510c_fw.bin shots 09,19,40

  09 = MENU, 19 = DOWN, 40 = UP, 44 = OK, 45 = EXIT (keys are sent as NEC
  frames through the emulated M6303 receiver).

Checksums
  md5  ec479b0204d59f9549b26c06f37e1bff  ali_m3510c_fw.bin
  md5  87059851b9cbb8d4c91087129f19a5bf  ali_m3510c_fw_full_4mb.bin
  maincode crc32 0x2CC8E691  sha256 08bed6314909e86f...

Known limits (docs/BRINGUP.md §2): flash controller and tuner/demux/AV bases
are still hypotheses; they fail closed and log FAILED (continuing).
