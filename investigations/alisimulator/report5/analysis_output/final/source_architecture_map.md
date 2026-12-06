# AliSimulator source architecture

All source paths below are relative to `source_refs/`, copied unmodified from the source bundle identified by SHA-256 `ba388543921c849a133d15bc42f766eb26ec0bb7ac3654fe22687299fad02f21`. `source_function_index.csv` supplies line spans and static approximate caller/callee names; dynamic dispatch cannot be recovered reliably by a name search. Model behavior is not physical hardware evidence.

| Stage | Verified source and behavior | Caller / boundary |
|---|---|---|
| Load and validation | `simulator.py:1441-1474`: `loadFile` resolves and reads bytes, truncates above ROM capacity, pads with FF; it does not by itself prove that every ABS CRC is verified. `chips/base.py:69-130` follows linked records and host-decodes maincode for identification. | Host Python. `loadFile` invokes `chips.detect`, `chip.start`. |
| Detection | `chips/__init__.py:26` loops matches; `chips/c3503.py:93-125` matches headers/chunks and uses decoded image flags for variant. Runtime JSON confirms C3503/C000 for this file. | Host-side profile selection. |
| Inheritance | `C3503(C3505)` (`c3503.py:93`), `C3505(UpperRamMixin, M3821)` (`c3505.py:30`), `M3821(ChipFamily)` (`m3821.py:490`). | Dynamic dispatch; variant paths differ. |
| RAM, CPU and flash | `simulator.py:479-545` initializes Unicorn, maps low RAM as shared buffer at physical/KSEG0/KSEG1 aliases; `_map_flash_mirror` `:1588+`; `c3505.py:69-75` configures RAM. | Host memory mapping; Unicorn runs guest CPU. |
| ROM and SRAM | `m3821.py:59-62,568-582,597-609` maps 1 MiB SRAM, copies first 0x60000 bytes from simulator ROM image and sets PC. `c3503.py:210-217` sets SP. `c3505.py:77-88` may replace emulated maincode CRC field first. | Host emulation of boot ROM; subsequent bootloader instructions execute on Unicorn. |
| HLE | `simulator.py:5481-5569,5699-5963` installs signature-based hook; Python LZMA writes shared RAM and changes guest V0/PC; fallback leaves guest execution possible. | Host intervention during guest call. |
| Memory and devices | `simulator.py:1963-2075` registers and dispatches MMIO handlers/observers; `:2109` `poke` uses `mu.mem_write` without device side effects. Device dispatch and host-side writes do not constitute native device hardware. | Host callbacks; fast-mode observer PCs can be block starts. |
| GE, GMA and capture | `simulator.py:2350-2416`, `ge_m36f.py:118-160,646+`, `gma_capture.py:1-20,643+`: MMIO command executes modeled GE against shared NumPy RAM or native helper, then capture interprets GMA head and composites pixels. `c3503.py:150-167` forces layer enable. | Host-side rendering; guest PC is not necessarily a RAM-writer PC for GE output. |
| Timers, interrupts and stop | `simulator.py:4163+` derives CP0 Count from emulator timing, `:6704+` runs bounded slices and checks external stop/instruction count/vtime. `_hook_ge_write` asserts modeled interrupt. `:4459-4490` switches full/fast hook strategy. | Model scheduling is not a trace of the guest OS scheduler; full hook changes HLE/timing. |

**UNKNOWN:** Complete call graph and all device behavior. Source index's callers are name-matched static candidates, not verified dynamic caller relationships.
