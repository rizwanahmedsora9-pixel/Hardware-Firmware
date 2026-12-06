# Consolidated execution architecture

Flow diagram: `FINAL_EXECUTION_FLOW.mmd`. Evidence classifications apply to the original vendor dump in the supplied simulator unless explicitly marked custom.

1. **VERIFIED:** Input 4 MiB dump and 13 linked records, source-side load/detection (`abs_record_map.csv`, `source_architecture_map.md`). File validation is not equivalent to CRC validation; Report 2 independently checked stored CRC records.
2. **VERIFIED:** C3503 `0x3503`, `0xc000` profile in the runs (`phase3/*_result.json`); model inheritance `C3503 → C3505 → M3821 → ChipFamily` with mixin.
3. **VERIFIED:** ROM image is copied into shared emulator flash; boot ROM behavior maps boot SRAM and host-copies `0x60000` bytes, starts PC `0x9fe00800`, SP `0x9fe07f00` (`source_refs/chips/m3821.py:59-62,597-609`; `c3503.py:210-217`).
4. **VERIFIED:** Unicorn executes bootloader; LZMA interception host-decodes maincode to `0x80000200` and returns to RA. Later guest instruction callback at maincode entry is distinct from host decompression and decoder return (`phase3/PHASE3_REPORT.md`).
5. **VERIFIED:** Full-hook startup callbacks reach a large zero-store loop and exit, followed by stack, GP, CP0 operations, calls and a second bounded store loop (`vendor_initialization_candidates.md`). Store address table is reconstructed from pre-execution callbacks; BSS identity **UNKNOWN**.
6. **UNKNOWN:** Complete relocation, OSAL, task creation, scheduler, application initialization, and consumption of other decompressed buffers. Do not fill gaps with custom SDK symbols.
7. **VERIFIED:** Simulator observes selected GMA/GE MMIO and renders a periodically sampled nonblank frame; model forces GMA enable and can perform host-side GE writes (`display_architecture.md`). First actual write, first frame, OSD functions and true hardware signals are **UNKNOWN**.
8. **NOT TESTED:** Physical receiver by this investigation. Custom SDK evidence is separate (`custom_sdk_final_audit.md`).
