# C3503C/M3510C mapping and evidence

## User's real-board report

The user reports that firmware which boots and operates in AliSimulator on C3503/M3510C also worked on their real board. This is valuable real-board evidence supplied by the user, not a test performed by this repository's agent. The board revision, tested firmware image hash, exact operations and hardware log have not yet been supplied, so this statement cannot automatically certify every build or peripheral in this tree.

## Mapping applied to this firmware

| Function | Firmware mapping | Evidence and boundary |
|---|---|---|
| Maincode entry | `0x80000200` | `report2.zip`: vendor-image runtime decoder output and instruction callback. The linker already used the observed address, so changing it would contradict the result. `tools/alisim_full_check.py` now separately requires an actual guest instruction callback and checks bytes at entry against the freshly built payload. |
| Flash window | `0xAFC00000` | `src/simulator.py` `_flash_offset` in the supplied AliSimulator bundle; the driver uses this alias. This does not validate its write protocol. |
| OSD framebuffer | `0x81C00000` (KSEG0), `0xA1C00000` (KSEG1), physical `0x01C00000` | The custom-firmware AliSimulator GMA capture and linker verification exercise this project-chosen allocation; it is not a vendor maincode destination. |
| GMA layer 0 | `0xB8006300` / `0xB8006304` | Custom firmware display capture in AliSimulator; the model interprets the head built by `hal_osd.c`. |
| M6303 IR | `0xB8018100`, FIFO `+0x08` | Custom firmware consumed six NEC key events in AliSimulator; `driver_ir.c` decodes run lengths. |
| UART | `0xB8018300`, line status byte `+5` | AliSimulator custom-firmware UART logging. |
| Bootloader SRAM | physical `0x1FE00000`, entry `0x9FE00800` | Vendor startup in simulator `src/chips/m3821.py`; it is not the application link address. |

Do not merge the vendor chunk chain with the project's flat flash partition offsets: the supplied image's maincode **chunk header** is at flash offset `0x022000`, while the decompressed code executes at RAM address `0x80000200`. The legacy flat packer uses a different layout. Successful boot or display does not establish flash erase/program, OTA, networking, tuner or recovery correctness. The current AliSimulator acceptance explicitly reports the flash controller and front-panel as warnings; these must not be called successful until tested. Never replace the flash driver with the emulator's modeled write sequence solely on the strength of boot/display evidence.

## Reproduction

Run `make full` with the simulator source, dependencies and Zig toolchain configured as in `report2.zip`. The acceptance JSON in `build/alisim-full/report.json` includes `native_entry_execution` with PC, first bytes, SP, RA and the full guest/flat SHA-256 comparison. Strict maincode CRC is enabled in the packed-image run. Bootloader-assisted decompression and guest execution are separate pass/fail stages.

## Run on 2026-12-05

[verified] The seven-stage `full_pipeline.sh` passed after the entry-hook change, including ten host suites and the strict-CRC native `.abs` boot. The AliSimulator stage was then repeated after tightening the display-sidecar check and naming the final-PC check accurately: 8/8 acceptance stages passed, six key events were consumed, display capture contained 117,638 nonblack pixels at the boot snapshot, and flash/front-panel sidecars remained warnings. At the entry callback the actual first four bytes were `00608040`; the 152,126-byte RAM payload and the built flat file were byte-identical with SHA-256 `8fd9beccdf2a4b0e8e3743c8b83db4c961f10be8f5e0703aecfc4bb256255654`. The freshly built experimental ABS SHA-256 was `6bc647428b24b90b99bd14cb930544a548b553228ad2e876adf28ec83b0e572b`. A nonzero final PC alone is not proof that no fault ever occurred. The emulator run does not independently validate the user's real-board test.
