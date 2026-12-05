# Final engineering evidence report — ALi M3510C / C3503 AliSimulator

## 1. Executive summary

**VERIFIED:** The supplied 4 MiB vendor dump is loaded under the C3503 `0xc000` emulator profile; simulator source implements a boot-ROM SRAM copy and Unicorn bootloader execution. Three LZMA hook outputs match independently decoded file streams. Guest callbacks subsequently execute at maincode `0x80000200`. Strict/default startup windows match at equivalent bounded checkpoints; a zero-store instruction loop exits after 1,041,368 pre-store callbacks. A new 20,000-callback strict continuation identifies unnamed call/return sites and a second bounded zero-store loop. Selected display activity and nonblank *sampled* images are observed. The separate custom SDK pipeline passed 7/7 stages, with flash/front-panel warnings. See `FINAL_M3510C_EXECUTION_ARCHITECTURE.md`, `source_architecture_map.md`, and evidence files.

**INFERRED:** The first zero-store loop likely clears a contiguous RAM region, but callbacks are not independent write events and no ELF section identity is proven. The nested stream's language words are consistent with language resources, not proof of runtime usage. Timing/instrumentation may contribute to differing final PCs, but causality is unknown.

**UNKNOWN:** The complete vendor startup chain, OSAL/task/scheduler identities and first application task; exact first framebuffer write/frame and guest drawing functions; buffer consumption and physical silicon behavior. A bounded CPU watchpoint observed no stores to one sampled bitmap, but model-side GE can write shared RAM outside that hook. No physical hardware was accessed or flashed. No claim of full coverage or physical compatibility is made.

## 2. Scope and objectives

This final audit consolidates Reports 1–4, inspects actual bundled simulator source, conducts a host-initialization boot-copy comparison, one bounded strict post-zero trace, one bounded sampled-bitmap watchpoint and one synthetic hook calibration, plus static host-only decoding and source analysis. Vendor dump and custom SDK evidence are separate. Prior reports and original firmware remain unchanged. No further experimental phase is implied.

## 3. Inputs, inventory and hashes

**VERIFIED:** `dump202611220912.abs`: 4,194,304 bytes, SHA-256 `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6`. Simulator source archive SHA-256 `ba388543921c849a133d15bc42f766eb26ec0bb7ac3654fe22687299fad02f21`. Reports 1–4 pass `unzip -t`; `previous_archive_members.csv` records every member's actual decompressed size and SHA-256, and `SHA256SUMS.txt` covers final bundle files. All four archives are included unchanged. The original dump and complete source ZIP remain in the repository and are not duplicated in this archive; relevant source files are copied to `source_refs/`. Prior binary outputs and large traces remain inside the included previous reports. Exact simulator Git commit, vendor SDK symbols and user-tested real-board image identity are UNKNOWN. See `ARTIFACT_INVENTORY.csv`.

## 4. Simulator source architecture

**VERIFIED:** `source_architecture_map.md` and `source_function_index.csv` map 173 source definitions with line spans and approximate name-matched static callers/callees. `loadFile` reads/pads/truncates an image, detects and installs chip models (`source_refs/simulator.py:1441-1590`); this is not an assertion that the host loader verifies all ABS CRCs. Source classes, CPU memory, timers, hooks, dispatch, GE and capture are indexed there. Static name matches are not a complete dynamic call graph.

## 5. ABS record map and reconciliation

**VERIFIED:** Thirteen linked records are listed in `abs_record_map.csv` (independent Report 2), including `maincode` header at `0x22000`, LZMA header at `0x22080` and end `0x2bc381` exclusive. Correct record end is header offset + 16 + declared length `0x29a371`; maincode LZMA-alone bytes are 2,728,705. The first report's `0x2bc3f1` and `analysis_output/firmware_chunk_map.csv` erroneously add a header-sized `0x70`; their derived gaps/ends should not be reused. The earlier host decode succeeded despite extra trailing bytes; Report 2 corrected bounds, and Report 3 independently decoded to EOF. Chunk names are record descriptors, not automatically physical partitions. NCRC is a sentinel rather than a verified CRC; CRC matches on other records are recorded in the corrected table.

## 6. Chip profile and CPU configuration

**VERIFIED:** For the original dump runtime records report `C3503` and variant `0xc000`; `source_refs/chips/c3503.py:93-135` defines chip ID and variant detection, and inherited model path is `C3503 → C3505 → M3821 → ChipFamily` with `UpperRamMixin` (`source_architecture_map.md`). Unicorn uses shared RAM aliases as documented in `simulator_memory_map.csv`. Profile behavior is a simulator implementation, not proof of actual board silicon.

## 7. Bootloader loading and execution

**VERIFIED:** `source_refs/chips/m3821.py:59-62,597-609` maps SRAM and host-copies ROM bytes `0..0x60000` into `0x9fe00000`, then sets PC `0x9fe00800`; `c3503.py:210-217` sets SP `0x9fe07f00`. Bootloader guest instructions are observed in prior runtime traces (`report2.zip`, vendor runtime files). This is host emulation of boot ROM followed by guest execution, not a physical ROM trace.

## 8. Maincode decompression

**VERIFIED:** Correct file range `[0x22080,0x2bc381)` decodes to 9,773,336 bytes SHA-256 `76f025bddfdaace40eb42f4706e49c9f585c13557dd166d37c72bb313db4bb2b`. At hook entry `0x810176d0`, the emulator's Python LZMA writes guest RAM `0x80000200`; the RA after the hook is `0x810050e0`, not the maincode entry. `decoder_hook_architecture.md`, `decompressed_buffer_structure.csv`, `phase3/lzma_operations.csv` provide source, runtime and independent file evidence.

## 9. Three LZMA operations

**VERIFIED:** `lzma_handover_final.csv` records strict/default hooks, addresses, output sizes, output hashes, return state and matched file inputs. Maincode: input `0x8103f00d`, output `0x80000200`, raw stream 2,728,692 bytes. Commondata: input `0xafc2108d`, output `0x80d89000`, 13,778 bytes, raw stream 546, SHA `b05dacddf3890420d02bf52c67b85903ee5daadc98e57294bb268728aa59ac61`. Nested OSD stream: input `0x8112d00d`, output `0x8113f000`, 443,660 bytes, raw stream 72,208, SHA `2021e92921eec1216d221d43d4389807d1f72231c867201cbd0c6f777f4288d6`. Each input-size argument was `0x02000000`; actual stream sizes come from host file decode, not runtime consumption. Guest call instructions and later uses of the latter buffers are UNKNOWN.

## 10. Maincode CPU handover

**VERIFIED:** Separate startup hooks observe guest PC `0x80000200` with SP `0x81021540`, RA `0x81001bc8`, GP `0x81023ddc` and first word zero (`phase3/maincode_startup_trace.csv`). This establishes execution at entry, not that the original guest decoder ran. Source supports falling back to guest code when HLE is disabled or not applicable; successful native decompression was NOT TESTED (`decoder_hook_architecture.md`).

## 11. Early startup and function discovery

**VERIFIED:** First 896 recorded callbacks are NOPs; the first non-NOP is at `0x80001000` (Report 3). A new strict full-hook trace records 20,000 callbacks after zero-fill, 468 unique PCs and 41 distinct selected call/return sites. At `0x800012f0` `jalr $v0` is followed after the delay slot by callback `0x801c26dc`; further unnamed call sites and observed arguments are in `vendor_function_map.csv`, with full callbacks/disassembly in `post_zero_disassembly.csv` and callgraph subset in `vendor_startup_callgraph.md`. Function boundaries, names, task roles and all dynamic callers remain UNKNOWN. Disassembly is constrained to observed MIPS32 instructions, not all possible MIPS16 code.

## 12. Zero-fill loop

**VERIFIED:** In both CRC modes the instructions at `0x80001220–0x8000123c` produced 1,041,368 pre-store callbacks with computed sequential word addresses from `0x80952318` through `0x80d4b274` inclusive; first callback outside was `0x80001240`, final A0 `0x80d4b278`, A1 `0x80d4b270`. The computed last 8 bytes extend beyond A1. Phase 4's `memory_initialization.csv` reconstructs addresses from the checked invariant; it is not a persisted per-store callback log or independent write watchpoint. Loop exit and progress support but do not prove hardware bus writes. `phase4/*_zero_fill.json` and `vendor_initialization_candidates.md` document this. Do not label it ELF BSS without evidence.

## 13. Memory map and initialization

**VERIFIED:** Maincode HLE output ends at `0x80952318`, matching initial zero-loop A0. After exit, callbacks include stack/GP setup and CP0/MMIO operations. The later 20k strict window enters `0x80338098`, where four sequential `sw $a1` execute per iteration, with A1 zero and initial observed A0 `0x80d4c000`; the window ends inside this loop, so its entire bounds/purpose are UNKNOWN. `FINAL_MEMORY_MAP.csv` distinguishes vendor ranges from the custom linker's project-chosen DMA allocation. Complete data-copy/relocation and physical cache semantics remain UNKNOWN.

## 14. OSAL and task-system findings

**VERIFIED:** Host-decoded strings include task, OSAL and mutex terms (`decompressed_buffer_strings.csv`). `vendor_string_reference_map.csv` reports only exact aligned literal-word matches for selected terms; these could be data rather than instructions and do not resolve constructed addresses. **UNKNOWN:** named task creation, registration, TCBs, stack ownership, semaphores, mutexes, queues, event flags, timers and their callers. Earlier Phase 4 header-only candidate CSVs indicate absent evidence, not absence of events. No RTOS identity is inferred from a string.

## 15. Scheduler findings

**UNKNOWN:** Guest scheduler initialization, first scheduling decision and first application task. Host simulator timing/interrupt dispatch is not evidence that a particular vendor scheduler routine was identified. Function patterns in the bounded callgraph cannot establish scheduler identity.

## 16. Display-engine architecture

**VERIFIED:** The emulator implements GMA layer control `0xb8006300`, head `0xb8006304`, GE command `0xb800a004` and status `0xb800a008` (`display_register_map.csv`). GE IO/command lists can render directly into shared RAM in host Python/native code and signal a modeled interrupt (`source_refs/simulator.py:2350-2394`, `ge_m36f.py:118-160`). The C3503 model forces GMA layer 0 enabled (`c3503.py:150-167`) and can inject OTP product data. Device observer PCs in fast mode are translation-block starts. These are emulator behavior, not measured hardware.

## 17. Framebuffer and OSD

**VERIFIED:** Phase 3 sampled a 1280×720, pitch-2560, ARGB1555-model head with physical bitmap `0x018dea80`. Strict/default device-observer runs first sampled nonblack at 90M estimated instructions; separate baseline samples were 95M/85M. No sample proves the first frame (`first_frame_evidence.md`). One final strict CPU write hook covered the later bitmap and aliases; it saw zero events through 100M while reaching a nonblank sample. Synthetic CPU stores validated that hook path for all aliases, while source shows host GE writes may bypass it (`framebuffer_mapping.md`). Dynamic heads, actual first write, writer/PC, fonts, text and channel-overlay routines remain UNKNOWN. The probe does not prove no writes occurred.

## 18. CRC behavior and execution modes

**VERIFIED:** Default mode modifies the emulated maincode CRC field to NCRC; strict keeps `5bcd77fe` (`source_refs/chips/c3505.py:77-88`). An independent whole-buffer comparison immediately after load confirms boot SRAM copies differ at exactly the four bytes `0x2200c`–`0x2200f`; strict matches the original prefix (`boot_copy_audit.json`). Startup trace fields and three decoded hashes match across equivalent windows. Baseline final PCs/sample times vary, and Report 2's pattern reverses in Report 3. Cause is UNKNOWN; variations are consistent with timing/instrumentation but do not establish CRC causality or absence of CRC effects. Full-hook startup disables selected HLE and differs from fast-mode runs (`execution_mode_comparison.md`, `crc_comparison_final.csv`).

## 19. Custom SDK verification

**VERIFIED:** Separate Phase 4 custom-firmware checks: 7/7 pipeline stages, 11 host suites, LLVM cross-build and static ELF/linker checks, in-repo UI interpreter, strict-CRC AliSimulator 8/8 acceptance and 6/6 keys, flash bounds sanitizer pass (`custom_sdk_test_matrix.csv`). Flash and front panel sidecars WARN. Linker at `0x80000200`, 64 KiB engineering stack reserve and DMA allocation are custom build choices, not a recovered vendor linker map. **NOT TESTED:** physical board and flash programming. The generated `full_4mb_flash.bin` has an erased bootloader and must not be flashed; experimental ABS is not certified safe either (`custom_sdk_final_audit.md`).

## 20. Emulator limitations

**VERIFIED:** Boot ROM and LZMA include host-side implementation; selected device behavior is modeled; OTP/GMA state can be injected; fast instruction counts are estimates; full-hook tracing changes timing and HLE; GE can bypass CPU write hooks; MMIO observers are capped and PC can denote block start. Earlier broad hooks produced Unicorn exceptions (Report 3 attempts 1/2); final targeted hook did not fail but is narrow. There is no complete physical hardware or runtime-history coverage.

## 21. Test methodology

**VERIFIED:** Existing evidence was reused; archive members were read and hashes computed; the boot-copy buffers were compared immediately after host initialization; one strict 20k post-zero bounded trace and one 100M-estimated-instruction strict bitmap probe were run, plus three synthetic calibration stores. `probe_initial_syntax_error.txt` records the first failed launch due to a script typo; the corrected trace completed. The independent baseline for observer comparison comes from Phase 3, not a newly rerun equivalent trial. No prior artifacts were modified; `FINAL_REPRODUCTION_GUIDE.md` records actual commands.

## 22. Evidence classification

VERIFIED means directly supported by stated file/source/runtime observation, not necessarily physical truth. INFERRED means interpretation of verified observations. UNKNOWN means insufficient evidence. NOT TESTED means not attempted. `FINAL_COMPONENT_STATUS.csv` applies these labels to the chain. Header-only CSVs are missing evidence, not negative proof; reconstructed addresses and screenshots retain their limitations.

## 23. Known unknowns

Full list in `KNOWN_UNKNOWNS.md`: complete initialization and scheduler, call-site provenance and buffer consumption, first framebuffer write/frame and OSD functions, exact CRC-difference cause, physical board mapping and validated flash protocol. Compressed resource file structures remain only partly characterized; UTF-16 scan covers the ASCII code-point subset, and exact-word reference matching misses LUI/addiu references.

## 24. Final conclusions

The original vendor execution chain is **partial**, not complete: boot loading, host-assisted decompression, guest entry, early zero-store callbacks and sampled emulator display are supported; OSAL/task/scheduler and exact first framebuffer update are not. The separate custom SDK pipeline passed its documented emulator and host checks with sidecar warnings. No hardware test or flashing was performed. This investigation is closed with these limitations explicit.

## 25. Reproduction and navigation

See `FINAL_REPRODUCTION_GUIDE.md` for commands, dependencies and limitations, `ARTIFACT_INVENTORY.csv` for file sizes and roles, and `SHA256SUMS.txt` for bundle hashes. The archive root README explains the paths; previous reports and their full evidence are included unchanged. Raw final logs, JSON, static tables, source references and screenshots are included under `analysis_output/final/`, with selected earlier evidence under `analysis_output/evidence/` and all original prior reports under `analysis_output/previous_reports/`.
