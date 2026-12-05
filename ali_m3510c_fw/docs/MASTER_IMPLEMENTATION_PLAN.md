# ALi M3510C DVB-S2 receiver — master implementation plan and architecture specification

**Scope:** ALi M3510C DVB-S2 receiver platform only; no other SoC family is included.
**Research snapshot:** 2026-12-05 UTC.
**Status:** planning baseline; not a claim that any full register map or driver has been verified on the user's receiver.

> **Target decision (user-confirmed 2026-12-05): ALi M3510C only.** The implementation target is the existing MIPS little-endian firmware profile. No alternate SoC port is planned. The exact die/revision and PCB still need an on-unit identity check; that is a compatibility and safety gate within the selected M3510C target, not a reconsideration of the target choice.
>
> “100% complete” is achievable only against a finite, named board/profile and a written feature inventory. It is not meaningful across all OEM receivers because tuner, panel, flash, output routing, boot chain, licensed features, and menu variants differ. Every requested feature below therefore has a traceable status and a test gate. Unknown hardware is marked `UNKNOWN`, never filled with a plausible-looking address.

## 1. Evidence rules and what the planning pass established

This document uses the repository's evidence labels (see [`AGENTS.md` §5](../../AGENTS.md)):

- **[verified]** — directly present in a cited source or confirmed by a test actually run; the scope of the evidence is stated. “Verified in the simulator” is not “verified on silicon.”
- **[inferred]** — a conclusion drawn from verified evidence; the reasoning is stated.
- **[speculative]** — a hypothesis paired with an experiment that could disprove it.
- **UNKNOWN** — not established; includes the measurement or source needed to close it.

### Baseline, not a hardware sign-off

- **[verified — repository]** The current `ali_m3510c_fw/` target is freestanding C99 with a MIPS little-endian cross-build configuration (`-EL -march=24kec`, soft-float, no hosted libc), a linker origin at `0x80000200`, and a cooperative scheduler. See [`Makefile`](../Makefile), [`linker.ld`](../linker.ld), and [`os/osal.c`](../os/osal.c). These are project assumptions/configuration, not a measurement of the user's die.
- **[verified — rerun during the scope-correction pass on 2026-12-05]** `make check` and `make test` passed: all source checks and all ten host suites passed. These cover software/protocol behavior with mocks; they do not validate MMIO.
- **[verified — attempted during the planning pass on 2026-12-05]** `make llvm` could not run because this sandbox has no LLVM/zig cross toolchain (`No LLVM toolchain found`). Consequently no new target ELF or visual simulator run was produced in that planning pass. The historical build and simulator results are documented in [`BUILD.md`](BUILD.md) and [`SIMULATOR.md`](SIMULATOR.md), but must not be represented as a fresh hardware result.
- **[verified — repository]** [`BRINGUP.md`](BRINGUP.md) states that register-level operation has not been confirmed on a receiver and explicitly lists conflicts in the flash-controller mapping and flash partition layout. The code's timeouts and host tests do not retire those unknowns.
- **[verified — public documentation]** ALi's public M3510C product page gives a high-level feature description (HD DVB-S2, 2D graphics, DDR3, HDMI, USB, multi-format video decode), not the complete CPU/core register manual required to write a verified HAL [ALi product page](https://www.alitech.com/index.php/en/products/set-top-box/satellite/m3510c), read 2026-12-05.

### Lawful evidence boundary

Use official/public datasheets and SDK material whose origin and license can be checked, plus firmware images and hardware that the owner is authorized to analyze. A public URL does not automatically grant a right to copy source. Do not retrieve or redistribute leaked proprietary SDKs, protected firmware, third-party user databases, HDCP/DRM secrets, or conditional-access keys. This plan uses public references as *leads* and the repository's existing analysis; it does not decrypt protected application blocks or extract keys. Record SHA-256 and keep sensitive/private dumps outside Git.

## 2. Selected platform: ALi M3510C only

**[verified — user scope decision, 2026-12-05]** The sole target for this work is the ALi M3510C receiver platform; no other silicon family is included in this plan.

| Topic | Established | Still unknown | Consequence |
|---|---|---|---|
| ALi M3510C product | **[verified — public documentation]** ALi identifies M3510C as an HD DVB-S2 SoC and lists high-level multimedia capabilities. | The public page does not publish a complete CPU/core manual, memory map, IRQ/pinmux map, PLL programming guide, or board-specific wiring. | Use the public product page for product-level context only; it is not a register source. |
| Firmware target | **[verified — repository]** The existing target is freestanding MIPS little-endian C99 with the project's 24KEc/compiler configuration. | **UNKNOWN:** the exact die ID/revision, board revision, loader contract, and whether every project address matches the specific M3510C receiver. | Keep the implementation profile fixed to M3510C. Read and record the actual ID/revision before enabling hardware writes; an incompatibility blocks bring-up rather than triggering a port to another SoC. |
| Board implementation | **[verified — repository]** The project assumes a 4 MiB SPI-NOR receiver and provides board-facing drivers/UI. | **UNKNOWN:** actual DRAM, flash part/layout, tuner/demod, front panel, IR, USB host, network and output-routing BOM for the unit to be supported. | Treat the product as a board profile under the M3510C target; measure the BOM and wiring before calling a feature supported. |

**[verified — H27 research artifact]** The H27 bootloader analysis in [`docs/research/super-golden-lazer-h27/soc-and-memory-map.md`](../../docs/research/super-golden-lazer-h27/soc-and-memory-map.md) observes a MIPS32 little-endian bootloader that checks IDs `0x3505`, `0x3503`, `0x3603`, `0x3701`, and `0x3821`. That is evidence about that H27 bootloader, not proof of the exact die in the selected M3510C receiver. Use it as a lead; read the target unit's ID/revision before enabling the profile.

### Required profile record

Before a profile is called supported, create a checked-in, non-secret `board_profile` record with:

- receiver model / PCB silk / hardware revision and clear chip-top-mark photos;
- SoC ID/revision and observed CPU ISA / ABI;
- DRAM type, size, bus/alias map, cache/DMA rules and memory-test result;
- SPI-NOR JEDEC identity, measured capacity/erase geometry, full image SHA-256, and a validated partition table;
- exact tuner, demodulator, LNB supply/switch, clock reference, front-panel controller, IR receiver, USB host PHY/controller, Ethernet/Wi-Fi module, and A/V output parts;
- measured signal paths (I²C/SPI/UART/GPIO/TS/HDMI/CVBS) with connector/pin names, voltage domain from the part datasheet, and the instrument/test used;
- feature flags only for hardware actually present. Missing hardware is `unsupported`, not emulated by a fake success path.

## 3. Current register and memory-map evidence ledger

This is the honest map that can be supported now. Addresses in the “project uses” column are candidate values, not a license to write them on a receiver. The source column is the provenance for each numeric value.

| Block | Candidate / observation | Evidence and scope | Required closure test |
|---|---|---|---|
| ALi SoC register window and chip ID | `ALI_SOC_BASE = 0xB8000000`; the H27 loader reads the word at the base and compares its upper halfword. | **[verified — H27 analysis + public SDK cross-check]** See `soc-and-memory-map.md` §3–4 and the public ALi references recorded there. **Not yet read from this target board.** | Read the ID/revision from the receiver through the known vendor boot path or a validated minimal read-only program; log raw word, board revision, and repeatability. |
| Boot/clock straps | `0xB8000070`; reset/boot latch `0xB8000074`. | **[verified — H27 bootloader disassembly]** Accesses are observed. The semantic interpretation of some fields is only **[inferred]** and varies by die. See `soc-and-memory-map.md` §4. | Read-only compare against the exact die's SDK and boot log. Do not change a strap or reset latch to test a guess. |
| Clock / PLL | Candidate control words `0xB8000104`, `0xB8001004`, and lock-status address `0xB8000480`. | **[inferred — H27 disassembly]** Their access patterns are consistent with PLL enable/lock handling; the project deliberately does not reprogram PLLs. See `soc-and-memory-map.md` §4. | Match the exact SoC's vendor initialization sequence and measure CPU/reference clocks with a scope or known timer source. Reprogramming PLL is out of scope until the readback and recovery path are proven. |
| UART | Candidate UART base `0xB8018300`. | **[verified — address observation for H27/M3801 references]** The project header states that only the base is trusted and the layout is based on ALi M36xx notes. A base-address match does not prove register layout or baud clock on this die. See [`hal_ali3510c.h`](../drivers/hal_ali3510c.h) and `BRINGUP.md` §1–2. | Capture stock boot traffic; compare register accesses with the exact SoC SDK; verify TX/RX, parity, baud, and FIFO status with a logic analyzer. |
| Watchdog / reset | Candidate WDT words `0xB8018500` and `0xB8018504`; reset latch uses `0xB8000074`. | **[verified — public ALi SDK sequence and H27 disassembly]** The current `hal_ali3510c.c` reproduces the sequence, but the target's WDT enable/disable/timeout semantics are not yet silicon-verified. See `BRINGUP.md` §1–2. | On a recoverable board, run a reset-only test with a UART boot counter and independent SPI backup; confirm actual timeout/reset source. Never disable an unknown watchdog just to keep a test alive. |
| SPI controller / flash MMIO | Project candidate `0xB8000098..0xB80000A4`; candidate flash MMAP base `0xAFC00000`. | **[speculative/conflicting]** `hal_flash.c` uses SoC `+0x98` as SPI control, while H27 loader analysis reads `+0x98` as a DRAM-size strap field. `FLASH_MMAP_BASE` is a project constant, not an on-board measurement. See [`hal_flash.c`](../drivers/hal_flash.c), [`hal_flash.h`](../drivers/hal_flash.h), and `BRINGUP.md` §2–3. | Keep flash writes disabled. Observe the stock bootloader's SPI transactions on the board and identify the controller from the exact SDK/known-good register trace; confirm JEDEC ID and map window read-only before allowing any write path. |
| DRAM / executable map | H27 `HEAD` load record reports KSEG1 `0xA1000000`; project linker uses KSEG0 origin `0x80000200` and DMA region beginning at `0x81C00000`. | **[verified — H27 image record / project linker]** `0xA1000000` is the KSEG1 alias for physical `0x01000000`; the current linker values are project conventions. The actual receiver's DRAM size, loader header, cacheability, and DMA bus addresses remain UNKNOWN. See `soc-and-memory-map.md` §2/5 and [`linker.ld`](../linker.ld). | Correlate bootloader `HEAD`, runtime map, stack and `.bss`; run a non-destructive DRAM test outside the loader's reserved region; verify DMA address translation/cache coherency with a controlled buffer. |
| GPIO and pin mux | Public ALi PDK headers expose generic GPIO groups/ports; exact M3510C mux registers and board pin map are UNKNOWN. | **[verified — public PDK lead only]** `ali_gpio.h` in the public mirror describes a family API; the header is not proof for this target die. Current project has a single speculative IR GPIO fallback at `0xB802E004`, bit 7. | Trace board nets; read the exact SoC's pinmux table; test one pin at a time with current limiting/appropriate level translation and scope. Do not sweep mux values. |
| Interrupt controller / vectors | MIPS CP0 status save/restore exists; a target SoC interrupt-controller map and peripheral IRQ routing are UNKNOWN. | **[verified — repository]** `hal_irq_save()` only clears CP0 IE; `boot/crt0.S` does not install a complete target-specific interrupt subsystem. Public `ali_interrupt.h` is an ALi-family lead, not an M3510 proof. | Recover exact CPU exception behavior and SoC IRQ controller mapping from the matching SDK/loader; implement vectors, acknowledge/EOI, priority/masking, and spurious IRQ accounting only after an isolated interrupt source is identified. |
| Tuner/demod, TS demux, A/V and OSD MMIO | Project candidate bases: demod `0xB8003000`, demux `0xB8004000`, OSD control `0xB8005000`, A/V `0xB8006000`; framebuffer candidates `0x81C00000` cached / `0xA1C00000` uncached. | **[speculative — project specification]** These are explicitly marked unverified in [`hal_tuner.h`](../drivers/hal_tuner.h), [`hal_demux.h`](../drivers/hal_demux.h), [`hal_av_dec.h`](../drivers/hal_av_dec.h), [`hal_osd.h`](../drivers/hal_osd.h), and `BRINGUP.md` §2. | Match each register access to exact documentation or stock firmware traces; start with read-only status, then a single reversible control action. Validate with a known RF/TS source and HDMI/CVBS capture. |
| CH455 / IR MMIO bridge | Project candidates CH455 mailbox `0xB8070004`, IR FIFO/status `0xB8080004/0xB8080008`; optional NEC GPIO fallback `0xB802E004`, bit 7. | **[verified — code/simulator only; silicon UNKNOWN]** CH455 command protocol is implemented from the cited controller document, but the SoC-to-panel bus bridge and digit wiring are unknown. Five IR key codes are marked as specification-verified in code; other handset codes are hypotheses. See [`driver_ch455.c`](../drivers/driver_ch455.c), [`driver_ir.c`](../drivers/driver_ir.c), `BRINGUP.md` §2/7. | Logic-analyze the panel bus, capture raw IR frames for every physical key and repeat, and verify FIFO pop semantics. Maintain raw capture logs and tag unmeasured keys as unknown. |

### Register truth rule for production

Every MMIO entry must have a ledger row with: exact SoC ID/revision and board profile; address and access width; register name; reset/readback behavior; bitfield source; side effects; source URL/file plus revision/page or stock trace; test fixture; hardware test result; and failure mode. A register with no verified semantics stays behind a disabled feature flag. The simulator must fail loudly or count an unmodeled address; it must not make an unknown register look correct by returning a convenient constant.

## 4. Target architecture

### 4.1 Layering

The current code is organized as a compact single target. Preserve its working pure-C logic and move behind clear boundaries incrementally rather than replacing everything at once.

```text
boot/m3510c_mips/            MIPS reset entry, stack, CP0 setup and linker support
platform/m3510c/             M3510C MMIO, clocks, GPIO/pinmux, IRQ, DMA/cache, watchdog
boards/m3510c/<revision>/    measured board wiring, peripheral selection and flash map
drivers/                     flash, I2C/SPI, tuner/demod, TS/demux, A/V, OSD, panel, IR, USB
core/                        fixed-width types, CRC, PSI/SI parsers, DB schema, pure algorithms
services/                    frontend orchestration, channel/EPG, PVR, OTA, network, input policy
ui/                           OSD renderer, menu model, localization, screen state machines
sim/m3510c/                   MIPS CPU model + explicit peripherals for the selected profile
tests/                        host unit tests, property/fuzz tests, M3510C image checks and HIL scripts
```

This plan has one target profile: `ali_m3510c_mips`. If the receiver's measured board revision needs different wiring or peripherals, represent that as an M3510C board-profile variant only after evidence; do not add another SoC family to this plan.

### 4.2 Driver/API contract

Each hardware driver exposes a small capability-oriented API (`probe`, `init`, bounded `poll`/event handling, `status`, `shutdown`) and never owns UI state. Requirements:

- no unbounded MMIO busy loops; every wait has a monotonic deadline and a specific error code;
- exact byte/halfword/word access widths, endian conversion at the bus boundary, barriers, and cache/DMA ownership documented;
- validate caller ranges and buffer alignment before touching hardware;
- separate “chip absent,” “wrong profile,” “bus timeout,” “no signal,” “CRC/data error,” and “hardware fault”; do not return success for a simulator/mock fallback on target;
- no heap dependency: statically allocated, sized rings and pools; compile-time assertions prevent overflow;
- bus serialization is explicit for shared I²C/SPI and the demod/tuner/CH455 paths;
- writes to flash, PLLs, OTP/eFuse, or reset control require separate destructive-operation policy and an explicit board profile.

### 4.3 MIPS CPU and startup for the selected target

**ALi M3510C / MIPS [project configuration, not silicon-verified]:** retain the current MIPS32 little-endian build as the sole target. Before enabling the profile on hardware, confirm the unit's ID/revision, ABI, and loader contract. Implement startup in layers: preserve bootloader-established DRAM/clock state; set stack and `$gp` per ABI; clear only owned `.bss`; establish uncached/cached aliases and DMA policy; initialize UART/timebase; then install exception/IRQ vectors only after the target controller is mapped. Do not rewrite PLL or DDR PHY settings from the application.

If the observed CPU/SoC identity is incompatible with the M3510C profile, stop hardware bring-up and collect evidence. Do not silently build or enable an alternate architecture from this plan.

### 4.4 Main loop, scheduling and event flow

**[verified — current source]** The current OSAL is a 12-slot cooperative scheduler; `main.c` registers IR, demux, UI, and health polling tasks at source-defined periods of 20 ms, 10 ms, 40 ms, and 1000 ms respectively. Those periods are current code values, not validated hardware timing. See [`main.c`](../main.c) and [`osal.h`](../os/osal.h).

Proposed firmware flow:

```text
reset/loader handoff
  -> identify SoC + board profile (read-only)
  -> UART + monotonic time + safe watchdog policy
  -> storage read-only validation
  -> IR/front panel/OSD, each optional and failure-contained
  -> frontend/demod + TS input + demux, only when the board profile matches
  -> services (PSI/SI, channel DB, EPG, PVR, network, OTA)
  -> deterministic cooperative event loop; render only dirty UI state
```

Use interrupt handlers only for minimal acknowledgement and timestamp/FIFO movement; post events into fixed-size queues, then parse/render in the main loop. A polling-only bring-up mode is acceptable until IRQ wiring is established. The scheduler must retain input and watchdog service while scanning, writing flash, waiting for USB, and doing network I/O.

**Current blocker [verified — source inspection]:** `sat_tp_scan.c` calls `si_collect()` with a timeout loop while a transponder is being scanned. Although it advances between transponders, that wait can starve the IR/UI tasks. Refactor scanning into states (`select satellite/port`, `set LNB`, `tune`, `wait lock`, `collect PSI/SI incrementally`, `store`, `advance`, `cancel`) where every call returns after a bounded unit of work. Apply the same rule to USB enumeration, media playback, OTA erase/program, DHCP, ping, and motor movement.

### 4.5 Time, clocks and interrupt policy

The current timebase derives milliseconds from CP0 Count and a fixed `BOARD_CPU_MHZ` in [`hal_ali3510c.h`](../drivers/hal_ali3510c.h) and [`hal_ali3510c.c`](../drivers/hal_ali3510c.c). It is suitable as a code path for simulation but cannot be assumed accurate until the actual clock and Count divisor are measured. Calibrate it against a known external reference; test wraparound and long intervals; use it for deadlines only after calibration. DiSEqC bit timing, IR decoding and USB deadlines are not accepted as “working” based only on a constant from a project header.

The current IRQ save/restore helpers alter MIPS CP0 IE only; there is no verified peripheral interrupt controller, vector table, acknowledge sequence or priority policy. Keep interrupts masked or use polled paths until the exact path is established, then add targeted IRQ tests one source at a time. Do not infer an RTOS from an API name or from the existence of a task table.

## 5. Reverse-engineering and SDK workflow

### 5.1 Evidence collection order

1. **Identify the exact M3510C unit.** Record receiver/PCB/model labels, SoC top-mark, board revision and component inventory. Keep the target selection fixed to M3510C; use the ID read to confirm compatibility and revision, not to select another SoC family.
2. **Acquire only authorized originals.** Prefer read-only SPI programmer reads or the documented loader from the owner's own unit. Save two independent reads, SHA-256, byte count and acquisition notes outside Git. Redact or omit keys and user data from every shared artifact.
3. **Inventory the image before disassembly.** Use `scripts/analyze_abs.py map` / `json` / `diff` for NCRC block boundaries and change regions; use `scripts/disasm_h27.py` only for a matching plaintext bootloader. Record block start/end, header, hash, entropy, and whether the image is a raw dump or an `.abs` container. A 4 MiB image is not automatically the project's proposed partition layout.
4. **Use Binwalk as a lead generator.** Signature/entropy scans can identify known headers and candidate payload boundaries; a negative scan is not proof that a region is empty or encrypted. Keep extracted data out of source control unless it is legally publishable and small.
5. **Disassemble the selected MIPS target.** Configure Ghidra for the measured MIPS endianness/ISA/ABI and loader base; check delay slots, jump-region semantics and aliases against known boot code. Rizin is an independent cross-check only where the exact processor module is supported.
6. **Build a cross-reference ledger.** Annotate SoC ID, strap reads, reset, watchdog, clock, memory init, flash reads, GPIO direction/mux, I²C/SPI transactions, tuner setup, TS routing, OSD, panel and IR. Tie each address to a function and observed access width. Compare against public SDK headers and exact-revision source; mismatched chip families are hints, not proof.
7. **Recover API/task structure without assuming an OS.** Search public symbols and string references for task creation, queues, timers, semaphores, message types, callbacks, HLD/HAL wrappers, file-system operations and codec calls. Correlate with static call graphs and UART traces. Classify “cooperative loop,” “preemptive scheduler,” “vendor OS wrapper,” or “unknown” only after evidence. The current repository's own design is cooperative and no-heap; that does not prove the manufacturer's firmware uses the same model.
8. **Differential-test persistent data.** Compare two authorized dumps whose settings differ in exactly one known way; identify changed sectors and CRC behavior; never guess fields from one binary. Avoid copying personal channel lists into this repo.
9. **Validate hardware behavior independently.** Use high-impedance probes/logic analyzer for bus direction and timing, oscilloscope for clocks/22 kHz/DiSEqC/IR, and a known test transport stream/RF source for lock, TS continuity and decoder output. Record the raw observation before interpreting it.

### 5.2 Existing public SDK leads and limitations

- **[verified — inspected 2026-12-05]** [`michal4132/ali_sdk`](https://github.com/michal4132/ali_sdk) documents itself as an ALi CPU environment but its supplied target is **M3801**. Its README lists UART/newlib as implemented and ISR, interrupt UART, GPIO driver and bootloader as TODO; `M3801.md` describes its own memory map. It is useful as a public MIPS bring-up example, not a complete M3510C SoC manual.
- **[verified — inspected 2026-12-05]** The public [`PDK_GoDroid`](https://github.com/erwinbsbqq/PDK_GoDroid) mirror contains ALi-family `ali_soc.h`, `ali_gpio.h`, `ali_interrupt.h`, and watchdog headers. `ali_gpio.h` contains family-wide GPIO counts and `ali_interrupt.h` has M36-named IRQ definitions. These are useful register-name/source leads only; exact chip applicability and code license must be reviewed before reuse.
- **[verified — repository]** The H27 dossier and scripts are an existing, reproducible analysis of one bootloader and a measured H27 image structure: [`dossier.md`](../../docs/research/super-golden-lazer-h27/dossier.md), [`soc-and-memory-map.md`](../../docs/research/super-golden-lazer-h27/soc-and-memory-map.md), [`analyze_abs.py`](../../scripts/analyze_abs.py), [`disasm_h27.py`](../../scripts/disasm_h27.py). They are not a substitute for a matching M3510C reference manual.

## 6. Hardware domains: implementation plan and current state

### 6.1 SoC core and register mapping

| Workstream | Existing code / evidence | Required implementation | Exit evidence |
|---|---|---|---|
| CPU handoff, RAM, cache and DMA | MIPS startup/linker and OSD/DMA sections exist. H27 dump analysis supports a MIPS loader for that H27 image. | Confirm actual ID/ABI, loader entry/header, stack reservation, cache aliases, physical DMA addresses, alignment and cache clean/invalidate rules. Build a destructive-free memory test with reserved-region checks. Complete this M3510C profile only; other SoC families are out of scope. | Reproducible boot log on the identified board, RAM test report, DMA loopback/buffer test, map file and image check for the named M3510C board revision. |
| Clock/PLL/timebase | Current code reads straps and uses a fixed CPU-clock constant; PLL code is intentionally absent. H27 disassembly has candidate PLL accesses. | Read/compare exact SDK init sequence; measure the live clock; calibrate timer/CP0 Count; add only safe status/clock reporting first. Leave PLL writes disabled unless exact part/revision and recovery are proven. | Measured timer error within a documented tolerance across reset and warm reset; no changes to PLL registers in normal boot. |
| Interrupt controller | CP0 IE helpers only; no target vector/controller driver. Public ALi IRQ headers are unvalidated leads only, not an M3510C map. | Map CPU exception vectors, SoC interrupt controller, polarity/edge, mask/ack, routing and DMA completion. Add a minimal ISR/event queue. | A known interrupt source increments a counter exactly once per event; masked/spurious cases do not hang; watchdog and IR remain responsive. |
| GPIO/mux | Only speculative NEC GPIO path and project-specific MMIO. | Identify pin groups, mux/select, input/output, pull, drive, interrupt, open-drain and level domains for the selected M3510C die/revision and PCB. Create board-level symbolic pin table instead of raw numbers in feature code. | Logic-analyzer evidence for each used pin; safe reset state; no contention with alternate functions. |
| UART, watchdog, reset | UART base/WDT candidate sequences are present. | Validate FIFO/register layout, console baud/parity, watchdog clock/window/reset cause, warm/cold behavior and safe servicing. Add watchdog state to system diagnostics. | Boot logs on cold/warm reset and watchdog test with recovery procedure documented. |
| SPI NOR controller | Driver API and host RAM model exist; target controller offsets conflict with H27 evidence. | Resolve controller, read JEDEC, capacity, page/erase geometry, read path, WREN/WIP, protection bits, suspend behavior, brownout safety. Keep writes hard-disabled until the map is reconciled. | Read-only full-chip dump matches independent programmer reads; sector erase/program/readback power-cut tests on sacrificial board only. |

### 6.2 Satellite frontend, TS, audio/video

**Frontend abstraction.** Create `frontend_ops` with board-selected integrated demod or external demod/tuner backends. Do not assume the presence of AV6306, Ali DS3100, or any named tuner until the chip marking and bus transaction are observed. The current tuner driver writes a guessed MMIO block and an integer NCO/symbol-rate model; it is a software placeholder for an exact driver, not a universal ALi frontend implementation.

**LNB/DiSEqC.** Separate LNB supply enable, 13/18 V selection, 22 kHz tone, switch control and positioner commands. Verify LNB voltage under load, band tone, command timing/parity, port selection, repeat/burst behavior and safe power-off using board schematics and a scope. Support DiSEqC 1.0/1.1/1.2 and USALS as independent capability flags; a UI item must not be exposed unless the hardware path supports it. Current code contains a DiSEqC 1.0/1.1 API and positioner command constant, but full motor/USALS UI and hardware verification are not present.

**Scan engine.** Preserve single-satellite TP-list and blind-scan state models, but turn every wait into an incremental state transition. Implement multi-satellite iteration only after the per-satellite LO/port/motor configuration is validated. Add acquisition states for DVB-S and DVB-S2, supported modulation/FEC, symbol-rate range, lock confidence, NIT/SDT/PAT/PMT parsing, duplicates, FTA/TV/radio filters and cancellation. The current blind scan's assumed probe behavior is not a standards-complete spectrum scan until tested against known carriers and a reference receiver.

**Transport stream.** Keep the software TS packet/PSI parser as portable code. The target demux backend must prove TS input mode, clock/valid/sync polarity, FIFO/DMA behavior, PID filter count/semantics, continuity handling, overflow and interrupt status. Verify a known TS and compare packet/PID/continuity counts against a host analyzer. Do not call the current guessed FIFO a working target demux.

**A/V.** Model video/audio decoder and output as separate HAL blocks. Confirm supported codecs/profile/level, PID switching, PCR clock, audio output route, scaling, aspect, display mode, HDMI sink negotiation and whether CVBS DAC is integrated or external. Trace RCA/CVBS, HDMI, S/PDIF, and SCART switching from the actual PCB. The current A/V register interface is speculative; `avdec_set_audio_track()` does not perform an audio PID selection by itself. HDMI/HDCP secrets are explicitly out of scope.

### 6.3 Board auxiliaries and storage

| Peripheral | Current tree status | Plan |
|---|---|---|
| Front panel: CH455 | CH455 command/data and segment rendering code exists; simulator models the mailbox. The SoC-to-panel bridge, physical bus, ACK behavior and digit order remain unverified. | Keep a generic `panel_display` API and one transport per board. Prove CH455 wiring; add FD628/TM1650 only if actually fitted and use their own datasheets. Add key-matrix debounce and a no-panel degraded boot path. |
| IR remote | NEC decoder and a speculative GPIO fallback exist. Five key codes are explicitly called verified in the current code; remaining mapping values are starting hypotheses. No RC5 implementation is present. | Capture every key on the target receiver; record protocol/address/command/repeat behavior. Implement protocol-neutral `ir_event` plus verified NEC/RC5 decoders only as required by the fitted demodulator. Test noisy, held, repeated and malformed frames. |
| SPI NOR partitions | Project constants describe one proposed 4 MiB layout. H27 analysis found a different NCRC block arrangement. | Freeze partition layout per board after a full read and stock update-path analysis. Keep a read-only `.abs`/NCRC parser separate from the flash writer. Add versioned DB migration and power-loss-safe transactional writes. No cross-board offsets. |
| USB mass storage | Backup/restore and OTA logic use an I/O callback interface; no target USB host controller, BOT/SCSI, partition reader, or FAT filesystem is bound. | Identify host controller and PHY; implement reset/enumeration, descriptors, bulk-only transport/SCSI, block I/O, partition probing and a small licensed FAT implementation or an approved alternative. Add unplug/reset/short-read/retry handling. Only then bind the existing file API. |
| Audio/video board routing | SoC marketing material establishes HDMI capability at a high level; no board-specific CVBS/SCART/DAC mapping is confirmed. | Build a net-level diagram from the PCB and output encoder/DAC datasheets. Implement routing/power/switch controls only for measured components. Validate with HDMI and analog capture, not the OSD simulator alone. |
| Network/Wi-Fi | `net_lwip_glue` and SAT>IP protocol code exist; no live lwIP/PHY/USB Wi-Fi driver is linked. The UI currently names RT5370 as a missing candidate. | Identify Ethernet PHY or USB adapter by exact ID; bring up MAC/PHY or USB transport and licensed/public driver, then TCP/IP, DHCP/static settings, DNS, diagnostics and SAT>IP. Record chipset/firmware/license compatibility per board. |

### 6.4 Flash safety and update architecture

**[verified — project code]** `hal_flash.h` defines a 4 MiB NOR model with a project partition map starting maincode at `0x020000`; `pack_fw.py` refuses to replace the first `0x020000` bytes. Those constants are not yet validated as the flash map for the selected M3510C board. **[verified — H27 dossier]** The measured H27 image instead has a bootloader block ending near `0x01FE00`, a separately named HDCPKey block, `commondata`, `defaultdb`, `Sys Data`, key-schedule blocks, and `userdb`; see the H27 dossier §5. Do not merge these maps.

**[verified — current code]** The current USB upgrade container `ALIFW01` checks lengths and CRCs and writes selected project partitions. CRC detects accidental corruption; it is not an authenticity signature. It does not implement vendor `.abs`/NCRC compatibility, cryptographic authenticity, hardware-ID binding, rollback, or a proven dual-image boot selector. The UI exposes `.bin` upgrade, not a general `.abs` installer.

Release requirements:

1. Capture and hash the full flash from the exact test receiver; confirm two reads match and retain a recovery image outside Git.
2. Map every block, bootloader reservation, protected/secret region, database and user-data block; review stock update behavior and flash protection bits.
3. Add compile-time and runtime range guards from the measured profile; reject any image whose product/hardware ID, partition, length, version policy or CRC/signature check fails.
4. Write only one verified erase/program unit at a time, keep a watchdog/console path available, read back and compare the complete payload, and never advance a boot selection marker until verification passes.
5. Use A/B firmware only if the real bootloader has a tested slot-selection/recovery protocol and the flash layout can support it. Otherwise document that a power loss during maincode replacement can brick the unit and require a programmer/serial recovery path.
6. Test power interruption and USB removal on a sacrificial board before deployment. Never test this on the only working receiver.

## 7. Feature completeness and UI/UX traceability

Status meanings:

- **Present, software-tested:** code/UI and a host test exist; target hardware is still unverified unless expressly stated.
- **Partial:** some UI/API exists, but backend or required feature path is missing.
- **Missing:** not implemented in the current tree.

### 7.1 Recommended menu tree

```text
Main Menu
  Installation
    Satellite / LNB / Switch / Motor setup
    Satellite Search: current satellite | selected satellites | all configured satellites
    Search mode: TP list | Blind | NIT/network expansion
    Search filters: TV/Radio, FTA/All, DVB-S/DVB-S2 capability
    Transponder list: add/edit/delete/test lock
    DiSEqC: 1.0 ports | 1.1 cascade | 1.2 east/west/stop/goto | USALS
  Channel Manager
    TV / Radio / All filters
    Rename | move | delete | favorite group assignment | parental lock
    Favorite group manager (create/name/order/assign)
    Sort: name, satellite/TP, service ID, FTA first, favorites first
  System Settings
    Language / time / region
    OSD transparency / timeout / position / font
    Audio language / audio PID / digital-output mode
    TV system / HDMI mode / aspect / scaling / CVBS mode
    Parental PIN / standby / front panel
    PVR time-shift / recording policy
  Multimedia & USB
    File browser | music | photo | movie
    PVR recordings / playback / delete
    User DB backup / restore
    Firmware image info / validate / upgrade / recovery
  Network Tools
    Ethernet/Wi-Fi status, DHCP/static IPv4, DNS
    Wi-Fi scan/connect/disconnect
    Ping/reachability diagnostics
    SAT>IP / local web control (only if enabled and secured)
  System Information / Diagnostics
    Exact board/SOC/flash/driver IDs, lock/TS counters, build ID, logs
```

### 7.2 Requested feature matrix

| Requested feature | Current repository status | Work remaining / acceptance criterion |
|---|---|---|
| Single-satellite search | **Partial / present in UI and scan state machine.** `menu_engine.c` selects a satellite and TP-list or blind mode; `sat_tp_scan.c` handles one satellite. Hardware frontend is unverified. | Tune and scan a known test satellite; confirm service discovery, duplicate handling, FTA/TV/radio filters, cancellation, accurate progress and no IR starvation. |
| Multi-satellite search | **Missing as a search workflow.** Current scan starts from one satellite. | Add a selected/all-satellite queue with a validated DiSEqC/motor setup per satellite; persist results incrementally and resume or cancel safely. |
| Blind scan | **Partial.** UI and algorithm exist, but current MMIO frontend is speculative and the fixed-probe model is not hardware-qualified. | Validate detection across known carrier frequencies/symbol rates and polarizations; include DVB-S/DVB-S2 acquisition and avoid false locks; show found TP/channel counts. |
| TP editor | **Present, software-tested.** Frequency, symbol rate, polarization, DVB-S/S2 selector, save/test-lock/delete are in `menu_engine.c`. | Validate units/ranges against the fitted frontend; test actual RF lock and DB persistence on target. |
| DiSEqC 1.0 | **Partial.** Switch API and UI exist; signal path/timing unverified. | Scope the modulation/timing and test each physical switch port with a known LNB/switch. |
| DiSEqC 1.1 | **Partial.** A driver API exists, but no full user-facing configuration flow and no target test. | Add cascaded switch path, committed/uncommitted options as supported by hardware; confirm with the actual switch chain. |
| DiSEqC 1.2 motor | **Missing as a complete feature.** A positioner command constant is not a motor controller. | Add bounded east/west/stop/goto/reference movement, stored position, safety timeout, UI progress and real motor test. |
| USALS / DiSEqC 1.3 | **Missing.** No location input or validated orbital-angle calculation path. | Add latitude/longitude/time-zone input, deterministic angle calculation and limit handling; verify against an independent calculator and motor. |
| LNB frequency settings | **Partial.** Four preset labels and LO values exist in `menu_engine.c`; custom LO editing and LNB-specific board output verification are missing. | Add editable low/high LO, band split, tone/power options, per-satellite persistence, and signal checks for C/Ku configurations. |
| TV/Radio channel editing | **Partial / present.** Channel action includes rename/move/favorite/lock/radio/delete, but current list/filter model needs separate TV/Radio workflows and a confirmed audio-only playback path. | Add explicit TV/Radio filters, audio service list/zap, sort consistency, and persistence tests. |
| Favorite groups | **Partial.** A favorite flag/number and favorites screen exist; a named multi-group editor is not present. | Add group creation/names, assignment and browsing. Verify channel database migration and UI behavior for empty/full groups. |
| Sort / rename / move / delete | **Present, software-tested** in channel editor/menu. | Add UI screenshot coverage and persistence/reboot tests; verify current-service identity after every operation. |
| Parental lock | **Present, software-tested** with PIN screen, confirmation gates and session handling. | Validate policy with physical remote and power-cycle; decide secure PIN storage and lockout persistence for the product profile. |
| OSD transparency / timeout | **Missing as user settings.** OSD uses ARGB1555 primitives and fixed overlay timers; no setting screen. | Add global alpha/transparency, banner/menu timeout and OSD safe-area settings; compare over video on each output mode. |
| Language | **Missing.** Current generated glyph set is ASCII-centric; no language catalog or font shaping. | Implement language resources, glyph coverage and fallback for the supported scripts; include screen-by-screen localization checks and RTL layout if required. |
| Audio track selection | **Partial / API-only.** `avdec_set_audio_track()` validates an index but does not discover PMT audio streams or change the active PID. | Parse all PMT audio components, expose language/type/description, switch PID, persist preference, and verify audio output on hardware. |
| PAL/NTSC / 1080p / scaling | **Missing.** Project OSD canvas is fixed at 720×576 ARGB1555; no real output-mode selection or HDMI handshake. | Add M3510C display modes, sink negotiation, aspect/scaling/overscan handling, and CVBS format/resolution options only after matching decoder/display documentation is validated. |
| PVR time shift | **Missing.** No recorder, USB block/file stack, time-shift ring or playback index. | Implement TS tap → buffered writer → circular time-shift index → playback seek/stop. Validate storage speed, free space, unplug and power-loss recovery. |
| Music/photo/movie playback | **Missing.** No media browser, codecs, USB mount, or decoder file-playback path. | Scope formats to the exact SoC decoder and licensed decoder interfaces; add mounted-volume browser, metadata, image/audio/video playback, resume and error UI. |
| USB user DB backup/restore | **Partial / present at file-format layer.** DB logic and validation exist behind `usb_backup_io_t`; target storage transport is absent. | Bind verified USB MSC + filesystem; test invalid CRC, truncated file, duplicate files, read-only media, unplug, and atomic restore. |
| USB firmware `.bin` upgrade | **Partial.** Custom `ALIFW01` validator/writer exists for project partitions, not a verified board layout or secure production updater. | Add hardware ID, measured partition map, signed-manifest policy if product keys are available, power-cut recovery and readback verification. Keep current writer disabled on unknown boards. |
| Vendor `.abs` upgrade | **Missing.** No general NCRC `.abs` import/compatibility implementation. | Implement a read-only parser first, document which public block formats are supported, reject unknown/secret/protected blocks, and only add installation when exact bootloader semantics are proven. |
| Static/DHCP IP configuration | **Partial / display-only today.** The IP screen shows stack/link/live IP and placeholder profile values; there is no bound production stack/driver. | Implement persistent DHCP/static/DNS configuration in a real network backend and test lease, gateway, invalid netmask, DHCP timeout and reboot. |
| Ralink/MediaTek Wi-Fi | **Partial UI / missing backend.** Wi-Fi screens and the glue API exist; no USB host or RT5370/MediaTek driver is bound. | Identify exact USB VID/PID/chip/revision and firmware/license requirements. Add only explicitly supported adapters; test scan/authentication/reconnect and secret storage. |
| Ping utility | **Partial.** Current “Ping” sends UDP echo probes to port 7 rather than ICMP echo and requires the absent network stack. | Either implement ICMP echo through a real IP stack or label the UI “UDP Echo”; test route, DNS/address, timeout, packet loss and unreachable cases. |
| Web/App streaming / SAT>IP | **Partial.** SAT>IP SSDP/RTSP/RTP protocol code and host tests exist; socket glue/driver is absent. The web menu is a SAT>IP toggle/info screen, not a full web application. | Integrate a real network stack, validate client interoperability, tune/demux while streaming, bound sessions/bandwidth and add authentication/disable-by-default policy for any control endpoint. |
| Music/photo/movie browser, PVR, full System Settings | **Missing as menu groups.** | Add each menu/screen as an explicit traceability row and scripted visual test; do not mark complete when only a title or API stub is present. |

## 8. Data model and persistent-state plan

**[verified — current code]** `flash_db.h` already has fixed-width satellite, TP, channel, Wi-Fi and PIN fields and a CRC-protected user database; the host test reports the current struct as 43,138 bytes. This is a project DB contract, not compatibility with a vendor `userdb` block.

Proposed additions, subject to the measured partition map:

- versioned system preferences: language, OSD alpha/timeout/position, video system/aspect, preferred audio language, time zone/clock source, standby behavior;
- named favorite groups and explicit TV/radio filters;
- per-satellite LNB LO/22 kHz/voltage/switch/motor configuration and per-transponder modulation/FEC fields where supported;
- PVR recording index, time-shift ring metadata and resume bookmarks stored separately from the core channel DB so an interrupted PVR write cannot invalidate the user list;
- network configuration and Wi-Fi credentials stored with a documented threat model; do not display stored secrets in logs/OSD;
- schema version and migration functions that validate all counts, lengths, indices, enums and CRC before applying; unknown newer versions remain read-only rather than being overwritten.

Do not serialize compiler enums, pointers, bitfields or native `long`. Use explicit endianness, version, length, checksum and reserved bytes. If A/B database banks are used, only select the new bank after erase/program/readback and full schema validation. The actual physical offsets must come from the board profile, not `flash_db.h` defaults.

## 9. Phased implementation plan and gates

| Phase | Goal and deliverables | Tests / exit gate | Stop condition |
|---|---|---|---|
| **P0 — Identity and safety** | Name the exact receiver/PCB; record SoC top-mark, boot ID, board revision, flash/tuner/panel/IR/output inventory; define legal feature scope and recovery method. | Two independent read-only flash hashes; UART boot log; profile sheet with no guessed values presented as facts. | No destructive test or target flash until a known-good full image and recovery path exist. |
| **P1 — Source and image archaeology** | Review official ALi docs, public SDKs and license terms; map authorized image blocks; annotate bootloader and public symbol/API leads; define per-board data provenance. | Reproducible block map/disassembly notes; M3510C CPU/ISA/ABI compatibility confirmed against the actual unit; unknowns entered in evidence ledger with a falsifiable experiment. | If the measured M3510C CPU/ISA/ABI, image base, or provenance is unclear, continue static/read-only work only. |
| **P2 — CPU boot and observability** | Complete the selected M3510C MIPS reset handoff, stack, RAM range, UART, timebase, watchdog policy and crash log. Keep PLL/flash writes disabled. | Reproducible cold/warm boot, known ID, console, timer calibration, no out-of-range memory access; build map and disassembly checks pass. | Any mismatch in ISA, DRAM map, boot entry or watchdog behavior blocks higher-level drivers. |
| **P3 — Core SoC HAL** | Build exact MMIO accessors, memory/cache/DMA, GPIO/pinmux and IRQ subsystem; maintain per-register evidence ledger. | Known GPIO toggles/inputs, one measured IRQ, DMA loopback, register readback and failure injection; all with board-specific trace artifacts. | Only a matching M3510C die/revision source or direct measurement is accepted as proof; generic ALi-family maps remain leads. |
| **P4 — Storage and recoverable persistence** | Resolve SPI controller/JEDEC, flash map and bootloader reservation; implement read-only image parser, safe DB banks and signed/validated OTA design. | Independent full-dump compare; DB transaction and power-cut tests on sacrificial board; no protected region changed; OTA readback matches. | Partition conflict or no recovery path means flash code remains disabled. |
| **P5 — Frontend and AV pipeline** | Implement LNB, tuner/demod, DiSEqC, TS input/demux, PSI/SI/EPG and A/V/display paths for the exact BOM. | Known transponder lock; independent TS/PID comparison; audio/video output captured; DiSEqC/LNB waveform capture; scan cancel and IR responsiveness. | A “no lock” result from guessed MMIO is not an acceptable driver test. |
| **P6 — Board auxiliaries** | Implement CH455/FD628/TM1650 only as fitted; IR protocols; USB MSC/filesystem; network PHY/Wi-Fi; board-specific outputs. | Panel segment/key tests, per-key IR capture, USB enumeration + filesystem integrity, network tests through real adapter, HDMI/CVBS capture. | Optional feature remains disabled if the part ID/driver license or hardware support is unknown. |
| **P7 — Services** | Add service discovery, channel/EPG, parental policy, PVR/timeshift, multimedia browser/playback, backup/restore, OTA and SAT>IP. | Host tests for all pure logic; HIL stress and unplug/power-cut tests for I/O; memory/CPU budgets recorded. | Do not present a UI action as complete if it cannot reach a real backend. |
| **P8 — UI and feature closure** | Implement the complete menu tree in §7, localization and settings; maintain a feature-to-code/test/screenshot matrix. | Every menu row can be reached with verified keys; each operation has success/error/cancel screenshot; persisted changes survive reboot. | Any requested feature without an owner, hardware capability, and acceptance test remains explicitly incomplete. |
| **P9 — Qualification and release** | Freeze a named hardware profile, binary format, partition contract, diagnostics, recovery guide, licenses and release checklist. | Clean reproducible build; unit/fuzz/HIL/simulator matrix; RF/audio/video, flash, USB and network stress; no unresolved destructive-register hypotheses. | No “production-ready” claim while any enabled feature still depends on a speculative address or untested flash map. |


## 10. Visual, simulation and hardware-in-loop verification

### 10.1 Existing assets

- **[verified — repository]** `sim/` is an instruction-level MIPS interpreter with a small model for RAM, selected MMIO, OSD, UART, SPI NOR, IR and CH455. [`SIMULATOR.md`](SIMULATOR.md) explicitly says tuner/demux/AV/network/USB are not fully modelled and that the machine model mirrors project assumptions.
- **[verified — repository]** `make preview` renders the actual OSD drawing code into host image files; `make sim-check` scripts boot/menu/exit and checks OSD/LED assertions when a target image is available.
- **[verified — scope-correction pass, 2026-12-05]** `make check` and `make test` passed; all ten host suites passed. These tests do not exercise MMIO. No target build or simulator run was attempted in this pass; the planning-pass `make llvm` attempt found no LLVM/zig cross-toolchain.

### 10.2 Simulator roadmap

1. Add explicit peripheral models with both success and failure modes: demod lock/no-lock, TS FIFO overrun, flash WIP/busy/protection, USB insert/remove/short read, Wi-Fi disconnect/DHCP timeout, decoder freeze, and panel bus NACK. Unknown MMIO must fail loudly.
2. Keep model values separate from target code constants and mark each as assumed/verified. Tests must be able to falsify the firmware's expected sequence (for example, wrong WREN, wrong erase address, a stuck-ready bit).
3. Build a deterministic fixture DB and known TS captures that contain PAT/PMT/SDT/EIT, scrambled/FTA, TV/radio and malformed packets. Do not use a real user's channel database.
4. Extend `sim/run.mjs` scenarios to visit every screen and action in §7: installation, TP edit, each channel action, settings, USB error/success, network offline/online, media browser, PVR state and OTA validation. Save a screenshot after every transition and record the key sequence.
5. Keep the simulator and all target scenarios scoped to the selected M3510C/MIPS profile. Validate modeled CPU and peripheral behaviors against the target evidence ledger.

### 10.3 Visual/HIL acceptance matrix

| Layer | Test method | Evidence to retain |
|---|---|---|
| OSD primitives | Host tests for clipping, colors/alpha, text bounds, font fallback, scaled text, panel geometry, progress and dialogs. | Unit-test output + golden PNGs generated from the real renderer. |
| Menu behavior | Script five verified keys (MENU/UP/DOWN/OK/EXIT); test stack/back/cancel/default-NO/long labels and every requested feature. | Scenario YAML/JSON, key log, screenshot per screen, automated pixel diff with a documented tolerance. |
| OSD-over-video | Simulator background is not a decoder test; use captured HDMI/CVBS output over known moving video/color bars. | Lossless frame capture for each output mode; note aspect, safe area, OSD opacity, clipping, flicker and color. |
| Front panel / remote | Target bench: capture CH455 bus and raw NEC/RC5 waveforms; compare physical display/key results to simulator. | Analyzer traces, raw IR captures, board profile, pass/fail per physical key and segment. |
| DVB-S/S2 receive | Known test carrier or authorized satellite setup; compare lock, SNR/BER, PAT/PMT and channel list with an independent receiver/analyzer. | Frontend register log, RF setup, TS capture, parsed service list, scan duration and cancellation test. |
| Flash/update | Read-only image compare, then sacrificial-board erase/program/readback and controlled power-cut tests. | Before/after hashes and block maps, power-cut point, boot/recovery outcome. Never retain private key blocks in Git. |
| USB/PVR | Multiple known USB mass-storage devices, large file, full disk, unplug/reinsert, DB backup/restore, recording/playback/time-shift. | USB logs, filesystem errors, TS continuity, recording length/seek results, recovery screenshots. |
| Network | Wired/Wi-Fi supported adapter matrix; DHCP/static, DNS, ping/UDP echo, SAT>IP client, link loss and reconnect. | Packet captures with secrets removed, adapter IDs, RTSP/SSDP results, throughput/drop counters and UI screenshots. |
| Qualification | Repeated cold/warm boots, long scans, maximum channel DB, EPG load, PVR, OTA, voltage/temperature corners only when safe bench procedures and component limits are available. | Run IDs, exact unit/profile, environmental conditions, reset cause, memory/CPU use and anomalies. |

A visual screenshot proves a UI state only. It does not establish that a tuner locked, a flash erase was safe, HDMI negotiated a format, or a PVR file is playable. Every hardware feature requires a paired instrument/backend result.

## 11. Release definition of done

A release can be called **complete for one named receiver profile** only when all are true:

1. SoC/board identity, CPU ISA, memory map, clocks, IRQ/GPIO, flash and frontend BOM are measured or tied to a matching primary manual; no active feature depends on an unlabelled guess.
2. Every requested menu feature in §7 has a traceability row naming owner module, capability flag, unit tests, integration/HIL test, visual scenario and known limitations.
3. All required menu paths are usable through the actual remote and front panel; success, cancel, timeout, invalid data and missing-device states have been rendered and tested.
4. Persistent writes are versioned, range-checked, transactional and tested against interruption; flash updates include a verified recovery procedure and do not touch unknown/protected regions.
5. The selected M3510C profile has a reproducible MIPS toolchain, startup, linker script, CPU verification and simulator/HIL plan; no support for another SoC family is advertised.
6. Public/vendor source licenses and third-party codec/driver terms have been reviewed; protected keys and private dumps are excluded from source and release artifacts.
7. The release note distinguishes host-tested, simulator-tested, bench-tested and qualification-tested behavior. A passing compile or host test alone is not “works on hardware.”

## 12. Open questions that block the next hardware gate

| Question | Why it matters | Evidence needed to close it |
|---|---|---|
| Does the exact receiver match the selected M3510C target profile and revision? | Confirms compatibility with the sole target; a mismatch blocks bring-up rather than selecting a different SoC family. | Chip top-mark photo plus runtime ID/revision and board ID from the exact receiver. |
| What is the exact PCB and BOM? | Tuner, demod, switch, output DAC, USB host and panel wiring are board-specific. | PCB front/back photos and component top marks; schematic/net tracing if available. |
| What is the exact DRAM/flash configuration and boot contract? | Linker, DMA, persistence and safe update rely on it. | Read-only full dump, JEDEC part, boot log/loader header, measured RAM and safe recovery procedure. |
| Which external tuner/demod and LNB supply are fitted? | Determines I²C protocol, clock, lock status, voltage and DiSEqC path. | Part marking, I²C captures, schematics and known-carrier test. |
| Which display/remote/USB/network devices are fitted? | Determines controller-specific drivers and supported user-visible features. | Panel/IR/USB VID:PID/PHY/component inventory plus analyzer captures. |
| What does manufacturer firmware actually use for tasks/OS abstraction? | Prevents unfounded RTOS claims and guides timing/ownership analysis. | Authorized image symbols/strings/call graph plus observed scheduling and interrupt behavior; otherwise keep `UNKNOWN`. |
| Are proprietary conditional access or protected media features required? | They may require licenses and secure materials not appropriate to reproduce or publish. | Written product scope and lawful licensing; no extraction or reuse of protected keys. |

## 13. Sources read for this pass

1. **ALi official M3510C product page**, high-level capability statement; read 2026-12-05: <https://www.alitech.com/index.php/en/products/set-top-box/satellite/m3510c>.
2. **Public ALi M3801 SDK example**, README / `M3801.md` / `sdk/include/regs.h`; inspected 2026-12-05: <https://github.com/michal4132/ali_sdk>. Scope: public MIPS bring-up lead, not an M3510C manual.
3. **Public ALi PDK mirror**, `ali_soc.h`, `ali_gpio.h`, `ali_interrupt.h`, watchdog headers; inspected 2026-12-05: <https://github.com/erwinbsbqq/PDK_GoDroid>. Scope/license/applicability must be checked before reuse.
4. **H27 device dossier and SoC map**, repository-local static-analysis record: [`dossier.md`](../../docs/research/super-golden-lazer-h27/dossier.md) and [`soc-and-memory-map.md`](../../docs/research/super-golden-lazer-h27/soc-and-memory-map.md), dated 2026-12-04.
5. **Current firmware evidence and limitations:** [`BRINGUP.md`](BRINGUP.md), [`BUILD.md`](BUILD.md), [`SIMULATOR.md`](SIMULATOR.md), plus the cited headers/source under `drivers/`, `app/`, `os/`, and `sim/`.

---

**Bottom line:** the current tree is a valuable MIPS firmware and testing scaffold with substantial UI, database, SI/EPG, scan, OTA-format, IR, panel and SAT>IP logic. It is not yet a complete receiver firmware: its low-level MMIO map remains hypothesis-led; the flash map conflicts with a measured H27 image; USB, PVR, media playback and production networking backends are absent; and multiple requested menus/features do not exist. The next correct step for the selected M3510C target is exact board identification and read-only evidence collection—not expanding guessed register writes.
