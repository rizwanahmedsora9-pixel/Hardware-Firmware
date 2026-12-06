# Supplied ALi flash dump and firmware cross-check — 2026-12-05

## Result

[verified] `dump202611220912.abs` is a 4 MiB ALi NCRC chunked flash image that the
bundled AliSimulator recognizes as the C3503 family, variant `0xC000` (C3503C).
The emulator runs its actual bootloader from reset, decompresses the vendor
maincode, services timer/interrupt activity, and draws a TV OSD frame. This
confirms that the dump is structurally usable by this simulator; it does **not**
prove the dump came from a physically working receiver or that the emulator's
peripheral models are correct.

[verified] The repository's separate 154,446-byte flat firmware binary also boots
in that C3503 model. The image's UART reports `chip id 0x3503`, completes its
initialization path, and consumes the injected NEC MENU (`0x09`) and DOWN (`0x19`)
keys. Its log honestly reports flash JEDEC and network as failed/unverified. The
host source checks, all ten unit suites, and shipped OTA-file checks pass.

## Current packed-image acceptance result

[verified] The acceptance test now uses the repacked `build/firmware.abs` through
AliSimulator's native NCRC boot-ROM/bootloader path, with strict maincode CRC
checking enabled. The image remains exactly 4,194,304 bytes and preserves the
dump's non-maincode chunks and structure. The repacker inserted the 154,590-byte
firmware plus the 12-byte C3503C variant fingerprint into the decompressed
maincode, recompressed it in the vendor LZMA format, and retained the allocation's
trailing bytes. Latest image SHA-256: `d49a0ee929c7ce2c04f81fbfd5fb91625b85cba2cc07c85a10e689547efc8514`.

[verified] AliSimulator detected C3503 variant `0xC000`; the firmware initialized,
and MENU (`0x09`) and DOWN (`0x19`) were recognized. After MENU, the actual
AliSimulator GMA capture (archived as `docs/images/firmware-menu-alisimulator.png`) contains 261,627
nonblack pixels and visibly shows the custom Main Menu. The boot and DOWN GMA
captures are nonblack as well. This meets the requested simulator visual
acceptance criterion. It is still only a simulation result, not proof of physical
receiver compatibility.

The driver now creates the C3503 GMA layer-0 head in the DMA buffer immediately
after the framebuffer, using the head layout consumed by AliSimulator. Its
register map and head/pixel-format interpretation remain explicitly unverified
on physical silicon. The old `0xB8005000` placeholder OSD control block is no
longer used by this output path.

## Dump structure

- Size: 4,194,304 bytes. SHA-256:
  `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6`.
- The linked vendor chunk headers decode as `bootloader` at `0x000000`, `HDCPKey`
  at `0x01FE00`, `blcommondata` at `0x020000`, `commondata` at `0x021000`, and
  `maincode` at `0x022000` (version `03010121.5079`, date `2017-12-26`).
- The maincode chunk has 2,728,817 compressed payload bytes and decompresses to
  9,773,336 bytes. This is vendor code, not the same format as this tree's raw
  154,446-byte firmware payload.

The bundled emulator's `chips.detect()` chose `C3503`; `loadFile()` started at
`0x9FE00800`, then logged the maincode decompression to `0x80000200`. At the
100,000,000-instruction checkpoint, timer, interrupt, I2C and demux activity had
occurred and the program counter was in the application's `0x800...` region.
The captured GMA output below is from that actual dump run (emulated, not a
hardware capture).

![AliSimulator GMA output from the supplied vendor dump at 100 million instructions](../images/alisim-real-dump-100m.png)

## Cross-check of this repository's firmware

Command (with AliSimulator source extracted from the supplied ZIP and its declared
Python dependencies installed):

```sh
ALISIM_SRC=/path/to/AliSimulator_Repacked_Remote_App/src \
  python3 ali_m3510c_fw/tools/alisim_boot.py \
  ali_m3510c_fw/dist/ali_m3510c_fw.bin /tmp/ali-shots 09,19,40
```

Observed here: boot completed at 10,000,000 instructions; UART logged MENU for
`0x09` and DOWN for `0x19`; the firmware drew the menu framebuffer. The `0x40`
frame was sent, but this run did not log a corresponding key-consumption line, so
it is not counted as a passing key assertion.

Other commands/results:

- `make check` — PASS.
- `make test` — all 10 host suites PASS.
- `make ota-check` — shipped OTA container accepted; raw flat payload rejected
  as expected; payload readback identical and bootloader region unchanged in the
  host flash model.
- `python3 ali_m3510c_fw/tools/pack_fw.py --selftest` — PASS, including the new
  NCRC-base refusal test.
- Running `pack_fw.py --base dump202611220912.abs` — REFUSED before output; the
  tool identified `bootloader@0x000000`, `HDCPKey@0x01FE00`,
  `blcommondata@0x020000`, and `commondata@0x021000`.

## Flash safety finding

[verified] This tree's packer places a **flat** maincode payload at `0x020000`.
The supplied dump has vendor chunk data at that address and its vendor maincode
chunk header at `0x022000`. Overlaying the flat image on this base would overwrite
vendor chunk metadata/data. Preserving bytes below `0x020000` is therefore not
sufficient to make the image compatible or safe to flash.

`tools/pack_fw.py` now refuses root NCRC chunked dumps as `--base`, with an
explanation, and `../../README.md`, `../UPGRADE-FILE.md`, and `../BRINGUP.md`
were corrected not to describe an arbitrary original dump as a safe base. This
is a guard against the demonstrated mismatch, not proof that any other flat
4 MiB base is safe. No generated image was written to a receiver.

## Limits and falsification

- The dump's format and successful execution inside AliSimulator do not prove
  physical provenance or operation. A physical boot/known-good channel display,
  or a documented chain of custody, would be needed for those claims.
- The custom firmware's simulator result only verifies its behavior against the
  C3503 model. It does not validate the M3510C register map on silicon; several
  hardware blocks remain unverified in `BRINGUP.md`.
- The assessment would be wrong if an independently measured flash layout showed
  the vendor bootloader deliberately expects a flat maincode at `0x020000` and
  treats the observed NCRC-looking chunks as unrelated overlays. No such evidence
  is in this repository; preserve the dump and do not experiment by flashing.
