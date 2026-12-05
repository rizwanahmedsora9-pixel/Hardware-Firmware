# C3503C emulator evidence and linker guards — 2026-12-05

[verified] On the supplied vendor dump, AliSimulator's Unicorn backend reported LZMA output at `0x80000200`; a code hook later observed execution at that same address. The observation is emulator-specific and does not establish a physical boot contract. Report 2 contains the scripts, raw results, snapshots and tests.

[verified] The firmware was already linked at this address. It remains there; no peripheral addresses were changed. The build now requests o32 explicitly in compiler, assembler and linker flags. The linker asserts `_start` and DMA placement, reserves 64 KiB below `_stack_top`, and rejects static `.bss` overlapping that reserve. `verify_image.py` checks the same stack symbols. The reserve is an engineering limit, not a measured maximum or runtime overflow protection. The GCC cross-toolchain path was not tested in this run.

[verified] With zig cc 0.15.2, positive link and two deliberately invalid links (shifted entry and static stack overlap) behaved as expected. The seven-stage firmware pipeline passed, as did the separate shipped OTA check; AliSimulator still reported flash and front-panel warnings. No receiver was flashed. Physical RAM, stack needs, peripheral mapping, and safe flashing remain unverified.

## Correction to report 1

[verified] Its `firmware_chunk_map.csv` applied `offset + 0x80 + length` to all records. That overstates the record end by `0x70` where length counts bytes after the initial 16-byte prefix. Independent traversal in report 2, corroborated by `tools/repack_ali_abs.py:76-86,126-134`, instead uses `offset + 16 + length`. In particular, the maincode compressed data is `[0x22080, 0x2bc381)`, `0x29a301` bytes, not `[0x22080, 0x2bc3f1)`. The simulator helper requests the larger slice, but Python's LZMA decoder stops at the stream end; the resulting output/hash previously reported remains valid. Under the corrected convention, the supposed `DefTurnRoundKey` overlap and `userdb` out-of-bounds result disappear. The bootloader's zero length is still exceptional and is not its executable size. Five non-NCRC stored CRC fields were independently matched using the repository's CRC-32/MPEG-2 implementation convention; NCRC entries are not checksummed by that test.

See `report1.zip` for the original historical findings and `report2.zip` for corrected mapping, vendor default/strict-CRC runs, pipeline logs, screenshots, and reproduction notes. Neither archive is evidence of physical hardware compatibility.
