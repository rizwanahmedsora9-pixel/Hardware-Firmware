# AliSimulator C3503C investigation — partial bounded trace

> **Correction:** This is the historical report. Its chunk lengths and maincode input range are overstated; see `report2.zip` and `ali_m3510c_fw/docs/TRACE-AND-LINKER-UPDATE-2026-12-05.md` for the corrected map and later execution/display evidence.

## 1. Executive Summary
OBSERVED AT RUNTIME: The C3503C profile ran the supplied image with Unicorn; boot instructions executed and the runtime LZMA hook wrote 9,773,336 bytes to guest RAM at `0x80000200`. Those bytes matched an independently obtained **host helper output**, byte for byte. This does **not** prove that the guest decoder instructions executed or that the CPU entered the application. Both runs ended at an imposed 30 million estimated instruction budget; display was not investigated. This is not a complete execution trail. Evidence IDs E1–E5 are in `execution_timeline.csv`; source paths are inside the source zip, under `AliSimulator_Repacked_Remote_App/`.

## 2. Sandbox and Repository Identification
OBSERVED: checkout `/home/user/Hardware-Firmware`, branch `arena/76a21918-hardware-firmware`, repository commit `f3336e5101f16659f4d7ddd78d391935ab126c8c`; initially clean. Simulator is supplied as a zip, not a standalone Git checkout; its Git commit is unknown. Zip SHA-256 `ba388543921c849a133d15bc42f766eb26ec0bb7ac3654fe22687299fad02f21`. Python 3.11.2. Installed into temporary directory: unicorn 2.1.4, capstone 5.0.9, numpy 2.4.6, pillow 13.0.0. The system `file` command was unavailable.

## 3. Exact AliSimulator Version and Execution Backend
VERIFIED IN SOURCE: `src/simulator.py:103-135` selects Unicorn by default or C++ when requested. OBSERVED: both runs explicitly selected Unicorn. `C3503` inherits `C3505`, which inherits `UpperRamMixin` and `M3821`, then shared chip base; see `src/chips/c3503.py:93`, `c3505.py:30`, `m3821.py:490`. Not all transitive imports were inventoried. Source bundle hash identifies this version.

## 4. Firmware File Identification and Hash
OBSERVED: `dump202611220912.abs`, 4,194,304 bytes, SHA-256 `469a1f0be5600b3bd69962105c54774256607d3cd6268993ccbb1812e39b00f6`. Input was opened read-only. The file contains an ALi chunk chain; an independent format classifier was unavailable.

## 5. File Picker/CLI Entry and Call Chain
VERIFIED IN SOURCE / OBSERVED: The actual route is the direct API harness, not a GUI picker. `AliMipsSimulator(engine='unicorn')` → `loadFile(filename)` (`src/simulator.py:1441-1500`) reads bytes, initializes ROM, detects family and switches devices → `_rescan_all()` and `chip.start()` (`1537-1550`) → `C3503.start` → `C3505.start` → `M3821.start` → harness `sim.run()` (`6704`). `src/tv_gui.py:413-444` has a separate GUI `load_dump`/restart path, not executed. No update-image conversion was observed or needed on this direct API path; loader pads to configured ROM size or truncates oversized input. 4 MiB image equals default 4 MiB ROM size.

## 6. Firmware Format and ABS Structure
VERIFIED IN SOURCE: `src/chips/base.py:74-95` reads big-endian ID, length, relative next offset and CRC; name/version at +0x10/+0x20. Traversal stops at 40 entries, invalid IDs 0/FFFFFFFF, length greater than image length, out-of-range header, or zero next except special first-chunk fallback. It does not fully validate overlaps/CRC. The helper treats maincode data as starting at +0x80. Our table applies this convention to all entries, which is not verified for every type. It uses the simulator's chain traversal, so it is not an independent chain parser.

## 7. Complete Chunk/Partition Inventory
OBSERVED: 13 entries in `firmware_chunk_map.csv`: bootloader, HDCPKey, blcommondata, commondata, maincode, osd_string, defaultdb, Sys Data, DefTurnRoundKey, MenuBackground, TurnRoundKey, Radioback, userdb. These are chain records, not proven physical partitions. Layout by header offset: `000000 → 01fe00 → 020000 → 021000 → 022000 → 2c5000 → 2e0000 → 30ff80 → 320000 → 323000 → 32ff80 → 340000 → 34ff80 → end`. Zero next ends last record. Under the +0x80 payload convention DefTurnRoundKey overlaps next header by 0x69 and userdb exceeds image by 0x70; whether their length fields have different semantics is UNKNOWN. Bootloader declares zero length despite containing code, so the generic payload convention is not an inventory of its executable extent. No duplicate names in chain; unknown/unlinked records, gaps' contents, physical partitions, CRC algorithms and actual handling of non-maincode records were not independently verified. NCRC is a sentinel, not a validated checksum; other CRCs are unverified. No SEE named chunk in this chain.

## 8. Flash Conversion and Memory Mapping
OBSERVED: Unicorn mappings at load in `memory_map.csv` (end inclusive, Unicorn permission bitmask); shared physical, KSEG0 and KSEG1 RAM, flash mirrors and peripheral regions are described in `src/simulator.py:479-569,1590-1596`. OBSERVED: default `C3505.start` changes maincode CRC from original `5bcd77fe` to `4e435243` (`NCRC`) in emulator ROM, before execution. VERIFIED IN SOURCE: `src/chips/c3505.py:77-92`; `keep_main_crc=True` disables it, but was not used. Original input is untouched. This material emulator behavior prevents claiming an unmodified emulated flash image.

## 9. C3503C Detection and Profile Selection
OBSERVED E1: auto detection returns C3503, chip ID 0x3503 and variant 0xC000. VERIFIED IN SOURCE: matching and variant image flags in `src/chips/c3503.py:63-130`. That is the emulator's detection, not independent hardware identification.

## 10. Bootloader Loading
VERIFIED IN SOURCE: `src/chips/m3821.py:59-62,597-608` copies `0x60000` bytes from ROM offset 0 to SRAM physical `0x1fe00000`, virtual alias `0x9fe00000`, then sets PC. OBSERVED E2: source and destination SHA-256 `e6eafd2682ecf0491d4a0ec43535fa1a5012adf2dfe6a7122c6f8bdf568b6c56`; bytes equal. The source is **emulator ROM after the NCRC substitution**, not the unmodified input. The copy spans more than the zero-length bootloader record and includes later records.

## 11. Bootloader CPU Entry and Initial State
OBSERVED E1/E3: PC `0x9fe00800`, SP `0x9fe07f00`; first instruction bytes `00000000` = `nop`; first trace rows show boot code replacing SP with `0x9fe04000`. Simulator logs MIPS32, Capstone decoded little-endian MIPS32. Other initial registers and CP0 state were not exhaustively captured; log reports CP0 status `0x10400000` during initialization. First code hook marks guest execution, not physical reset-ROM execution.

## 12. Bootloader Execution Timeline
OBSERVED E3: first 500 instructions in `cpu_instruction_trace.csv`; first branch is `jr $t0` at `0x9fe0082c` to `0x9fe02bcc` with delay-slot instruction at `0x9fe00830`. Later code is not continuously instruction-traced. Events E4–E5 derive from simulator decode bookkeeping and final state, not a full chronological instruction history.

## 13. Chunk Processing and Loading
VERIFIED IN SOURCE: `chunk_chain` traverses headers; `maincode()` selects by lower-case name prefix or high 16 bits of ID equal 0x01FE (`src/chips/base.py:105-130`). OBSERVED: runtime hook performed a decode (E4); the complete guest-side discovery and handling of other chunks was not traced.

## 14. Maincode Identification
OBSERVED: maincode chunk header at file `0x22000`, ID `0x01fe0101`, payload range `[0x22080,0x2bc3f1)` under helper convention, declared 0x29a371 bytes. No equivalence between these file offsets and guest virtual addresses is assumed.

## 15. Host-Side Extraction Versus Guest Runtime Loading
OBSERVED E4/E5: host `chips.base.maincode` produced SHA-256 `76f025bddfdaace40eb42f4706e49c9f585c13557dd166d37c72bb313db4bb2b`; simulator runtime `lzma_decodes` records entry `0x810176d0`, input `0x8103f00d`, output `0x80000200`, size 9,773,336. Post-run guest read is exactly equal to host output and has same hash. This verifies a guest memory result of host-assisted decoding, not execution of the guest decoder or the application. See `maincode_extraction_report.md`.

## 16. LZMA/Compression Decoder Investigation
OBSERVED: LZMA-alone header `6c000080001821950000000000`; lc=0, lp=2, pb=2, dictionary 8 MiB, header output size 9,773,336. VERIFIED IN SOURCE: `src/simulator.py:5550-5963` scans signatures and can intercept LZMA and LZO, returning to guest; interception conditions include stepping and breakpoints. No runtime register arguments, input size, caller, return address or return status were captured. Other chunks' compression is UNKNOWN.

## 17. Maincode Destination Memory
OBSERVED E4/E5: output memory starts `0x80000200`; `mem_read` immediately after run for reported output length matches host. Memory map shows this in mapped KSEG0 shared RAM. No memory write trace or intervening copy history is available.

## 18. Maincode Execution Handover
UNKNOWN: no execution trace at `0x80000200` or another verified application entry was captured. Final PC `0x810050e0` after budget, stop reason `lzma`. A return address or decompression destination is not an established handover address.

## 19. CPU Instruction and Control-Flow Analysis
OBSERVED: `cpu_instruction_trace.csv` records 500 initial instruction callbacks, raw bytes, Capstone MIPS32 decode, SP and RA. Hook was removed after that window. Decoding outside this MIPS32 window, full register state, exceptions and full control flow were not collected; no claim of complete tracing.

## 20. Runtime Memory Map and Memory Changes
OBSERVED: `memory_map.csv` is Unicorn `mem_regions()` taken after load/start, not a dynamically updated map. The boot SRAM copy and final decoder output were hash-checked; all other changes and reads/writes are UNKNOWN. No comprehensive memory access trace was captured.

## 21. Emulator Hooks and Handler Responsibility
VERIFIED IN SOURCE: `emulator_handlers.csv` lists selected source functions only. Runtime decoder hook and source-level ROM-start routine are separate from guest CPU instruction execution. Other hook/device coverage is incomplete.

## 22. Device and Register Accesses
OBSERVED: `console_capture.txt` includes simulator SPI messages, including JEDEC read ID response and repeated status/read operations. These are console messages, not a complete MMIO register trace, and contain output from both runs without a reliable per-event CSV mapping. No device-register trace was instrumented.

## 23. Application Startup
UNKNOWN: application entry and initialization were not observed. Guest RAM byte equality alone is insufficient.

## 24. Graphics and Display Initialization
UNKNOWN: no graphics register/framebuffer instrumentation or GUI session was run. The source has graphics-related modules listed in `source_reference_index.md`.

## 25. First Frame / OSD Output
NOT OBSERVED: no screenshot or first frame was produced. See `display_trace.md`.

## 26. Errors, Exceptions, Unsupported Operations and Missing Models
OBSERVED: both runs stopped due to the imposed count budget, not a proven crash. `file` utility missing; Python dependencies installed temporarily. UNKNOWN: whether continuing would boot or reach display, and whether missing device models block it. The default NCRC substitution is an important deviation from pristine emulated flash.

## 27. Baseline Versus Instrumented Run Comparison
OBSERVED: same image, backend, configuration and 30 million estimated instruction budget; instrumentation adds first-500 instruction callbacks and post-run reads. Both reported identical initial PC/SP, C3503C variant, SRAM copy hashes, decoder tuple, output hash and final PC `0x810050e0`. This agreement at selected checkpoints does not establish full behavioral identity. Source fast-mode counts are estimates. Results in `run_results.json`.

## 28. Complete Chronological Execution Ledger
PARTIAL ONLY: `execution_timeline.csv` lists E1–E5. It does not contain every guest instruction, memory access or device operation. CPU window and simulator logs are separate artifacts.

## 29. Verified Facts, Inferences and Unknowns
VERIFIED IN SOURCE: profile startup and helper/hook code are distinct. OBSERVED: host bytes equal guest RAM bytes after runtime decode. UNKNOWN: application execution, detailed runtime decoder call parameters, all later operations, display, CRC validity, complete chunk inventory. The lack of trace is not proof an event never occurred.

## 30. Reproduction Instructions
See `README_REPRODUCE.md`; the 30 million instruction harness was executed twice. `console_capture.txt` contains both runs' console output; `baseline_raw.txt` and `instrumented_raw.txt` contain log-handler output. Source and firmware were not modified; extracted maincode and traces are under this directory.

## 31. Outstanding Investigation Items
Implement independent robust chain/CRC validation and resolve length conventions, record complete decoder arguments and writes, trace past the budget through a verified application entry, compare default and pristine-CRC runs, collect register/device/memory history and graphical frame evidence. Enumerate transitive imports and inspect missing paths. No complete report, comprehensive device or memory-access trace, screenshot, or verified first display is claimed here.
