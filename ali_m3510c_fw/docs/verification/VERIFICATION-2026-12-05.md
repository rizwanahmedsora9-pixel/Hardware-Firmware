# Firmware host checks and cross-build — 2026-12-05

Branch `arena/2223f185-hardware-firmware`, base commit `751d5e0`.
Toolchain: zig cc 22.1.8 (clang/LLD) via `tools/build_llvm.sh`; Python 3.11.2; gcc 12.

## Commands and results (recorded on 2026-12-05)

| Step | Command | Result |
|---|---|---|
| Host syntax/ABI gate | `make check` | PASS — sources clean, no libc headers in target sources, tools compile, `pack_fw.py --selftest` PASS |
| Host suites ×10 | `make test` | PASS — `db demux ir si int64 libc usb sat2ip osd menu`, 0 failures |
| Cross build | `./tools/build_llvm.sh` | PASS — 28 objects, zero warnings, image 154,190 bytes (4.2 % of 3568 KiB partition) |
| Static verify | `make verify` | PASS — entry `0x80000200`, 1399 `jal`, 0 FP insns, 1088 symbols resolved, `.dma_buffers` at `0x81C00000`, fits maincode |
| OSD preview | `make preview` | PASS — 6 frames rendered to `build/preview-*.pgm` |
| Flash packaging | `make llvm-4mb` | PASS — `full_4mb_flash.bin` 4,194,304 bytes, maincode 151,572 bytes used, CRC32 `0x423633F2` |
| OTA packaging | `make ota` | **Blocked** — `mipsel-elf-gcc` not installed in this sandbox (vendor-gcc path); LLVM path packages fine |

## Sanitizers

All 10 host suites were rebuilt with `-fsanitize=address,undefined` and passed.
This covers only the paths those host suites exercise, not physical hardware.
