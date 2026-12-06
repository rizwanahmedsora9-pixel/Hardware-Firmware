# Hardware-Firmware

Research and freestanding firmware repository targeting **ALi M3510C / C3503C** DVB-S2
satellite receivers (MIPS32r2 little-endian, 4 MiB SPI-NOR), paired with device
research dossiers, a closed AliSimulator execution-trace investigation, and a
mandatory append-only chat log ([`AGENTS.md`](AGENTS.md)).

> **Hardware safety notice:** `[verified — repo evidence]` No image in this repository
> has been flashed or tested on physical hardware by these tools or pipelines. Peripheral
> register maps remain partially unverified on silicon; read
> [`ali_m3510c_fw/docs/BRINGUP.md`](ali_m3510c_fw/docs/BRINGUP.md) before writing
> anything to a physical receiver.

---

## Start here — find what you need

| If you want to… | Open |
|---|---|
| Understand permanent repo rules & citation standards | [`AGENTS.md`](AGENTS.md) |
| Build, test, or simulate the custom MIPS32 firmware | [`ali_m3510c_fw/README.md`](ali_m3510c_fw/README.md) |
| Run the standalone AliSimulator app (auto-loads latest firmware + sidecars) | [`alisimulator/README.md`](alisimulator/README.md) · [`sidecars/INDEX.md`](alisimulator/sidecars/INDEX.md) |
| Browse firmware architecture & bring-up guides | [`ali_m3510c_fw/docs/README.md`](ali_m3510c_fw/docs/README.md) |
| Choose between `.bin`, `FIRMWARE.BIN`, and `.abs` | [`ali_m3510c_fw/docs/UPGRADE-FILE.md`](ali_m3510c_fw/docs/UPGRADE-FILE.md) |
| Read the final AliSimulator trace report (Reports 1–5) | [`investigations/alisimulator/report5/FINAL_REPORT.md`](investigations/alisimulator/report5/FINAL_REPORT.md) |
| Navigate & verify investigation archives (Reports 1–5) | [`investigations/alisimulator/README.md`](investigations/alisimulator/README.md) |
| Access original vendor dump & AliSimulator source ZIP | [`vendor/README.md`](vendor/README.md) |
| Read the Super Golden Lazer H27 hardware dossier | [`docs/research/super-golden-lazer-h27/dossier.md`](docs/research/super-golden-lazer-h27/dossier.md) |
| Read the append-only conversation history | [`docs/chat-log/INDEX.md`](docs/chat-log/INDEX.md) |
| Inspect standalone analysis & chat-log scripts | [`scripts/README.md`](scripts/README.md) |

---

## Repository map

```text
Hardware-Firmware/
├── README.md                  # You are here
├── AGENTS.md                  # Permanent operating rules (Rules 1–5, §6 map, §7 precedence)
├── .gitignore                 # Ignore rules for build products, caches, and scratch outputs
├── .github/workflows/         # CI: firmware host checks, 11 unit suites, LLVM build, verify, repacker test
│
├── ali_m3510c_fw/             # Custom freestanding C99 + MIPS32 assembly DVB-S2 firmware
│   ├── boot/ os/ drivers/     # Startup crt0.S, runtime (libc_min, osal, int64), HAL drivers
│   ├── app/ net/              # Receiver UI/DB/SI/EPG/scan/OTA + lwIP glue & SAT>IP server
│   ├── tests/ tools/          # 11 host unit suites, linker guards, build/pack/verify/pipeline scripts
│   ├── dist/ downloads/       # Prebuilt custom payload & AliSimulator-tested NCRC .abs image
│   └── docs/                  # Architecture guides, dated verification/, and OSD/AliSimulator captures
│
├── alisimulator/              # Standalone working AliSimulator app + dumps/ (latest .abs + all sidecars) + launchers
├── vendor/                    # Read-only third-party reference inputs (original dump + AliSimulator ZIP)
├── investigations/            # Closed reverse-engineering & emulator trace studies
│   └── alisimulator/          # ALi M3510C/C3503C trace: browsable report5/ + split report5_parts/
├── docs/                      # Repository-wide docs: research/ dossiers + append-only chat-log/
└── scripts/                   # Repo-level analysis tools (analyze_abs.py, disasm_h27.py) & log/hook helpers
```

---

## Binary artifacts at a glance

Do not confuse **vendor reference inputs** with **custom firmware outputs** — they use
different containers and loaders (`[verified]` SHA-256 computed directly on workspace files):

| File | Role | Size | SHA-256 (prefix) | Flash to box? |
|---|---|---:|---|---|
| [`vendor/dump202611220912.abs`](vendor/README.md) | Original supplied 4 MiB ALi C3503C vendor dump (NCRC chunked) | 4,194,304 B | `469a1f0be5600b3b` | Reference dump only |
| [`vendor/AliSimulator_Repacked_Remote_App_Source.zip`](vendor/README.md) | Supplied AliSimulator emulator source bundle | 5,869,562 B | `ba388543921c849a` | Not firmware |
| [`ali_m3510c_fw/dist/ali_m3510c_fw.bin`](ali_m3510c_fw/dist/README.txt) | Custom raw maincode payload (no header, load at `0x80000200`) | 154,446 B | `08bed6314909e86f` | No — AliSimulator/tools only |
| [`ali_m3510c_fw/dist/FIRMWARE.BIN`](ali_m3510c_fw/dist/README.txt) | Custom payload wrapped in 36-byte `ALIFW01` OTA header | 154,482 B | `6df508f224fe7a7d` | No — custom OTA validator only |
| [`ali_m3510c_fw/downloads/firmware.abs`](ali_m3510c_fw/downloads/README.md) | Repacked 4 MiB NCRC image tested in AliSimulator (C3503 `0xC000`) | 4,194,304 B | `d49a0ee929c7ce2c` | **No** — simulator-tested only |

Full SHA-256 hashes are recorded in [`vendor/README.md`](vendor/README.md) and
[`ali_m3510c_fw/downloads/firmware.abs.sha256`](ali_m3510c_fw/downloads/firmware.abs.sha256).

---

## Common commands

### Firmware checks, tests, and simulator

```bash
pip install -r ali_m3510c_fw/requirements-pipeline.txt  # once: LLVM/zig, capstone, AliSimulator deps
make -C ali_m3510c_fw check          # host gcc -Wall -Wextra -Werror + freestanding header & tool checks
make -C ali_m3510c_fw test           # run all 11 host unit suites
make -C ali_m3510c_fw ota-check      # validate dist/FIRMWARE.BIN via ota_check()/ota_apply()
make -C ali_m3510c_fw llvm           # cross-build MIPS32r2 ELF/BIN (needs clang/lld or zig cc)
make -C ali_m3510c_fw verify         # static check of ELF entry, layout, codegen, flash fit
make -C ali_m3510c_fw linker-check   # exercise linker script ASSERT guards via zig cc
make -C ali_m3510c_fw alisim         # fast C-edit loop: rebuild -> repack & archive 4 MiB .abs -> AliSimulator
make -C ali_m3510c_fw full           # 6-gate pipeline (auto-unpacks AliSimulator, archives builds/NNNN/)
make -C ali_m3510c_fw alisim-sync    # refresh alisimulator/ (sidecars/ + dumps/ latest .abs + LATEST.txt)
make -C ali_m3510c_fw alisim-gui     # launch standalone alisimulator/ TV GUI (auto-loads latest build)
make -C ali_m3510c_fw builds-verify  # verify SHA-256 of builds/ and standalone alisimulator/ bundle
```

### Investigation archive verification & reassembly

```bash
# Verify all 108 files in the extracted final report bundle
(cd investigations/alisimulator/report5 && sha256sum -c analysis_output/final/SHA256SUMS.txt)

# Optional: reassemble the 10 MB report5.zip locally (gitignored)
python3 investigations/alisimulator/report5_parts/restore.py
```

### Mandatory repository workflow ([`AGENTS.md`](AGENTS.md))

1. **Every** Q/A exchange is appended to [`docs/chat-log/`](docs/chat-log/) in the same turn via `scripts/log_chat.py`.
2. **Every** chat entry is committed before push/close (`scripts/hooks/pre-push` enforces this).
3. Non-obvious research claims carry `[verified]` / `[inferred]` / `[speculative]` labels with provenance.

```bash
./scripts/install_hooks.sh          # once per clone: install pre-push chat-log guard

python3 scripts/log_chat.py \       # record an exchange (Rule 1)
  --question "…" --answer "…" --actions "…" --tags hardware

./scripts/session_close.sh --push   # verify & commit chat log at session close (Rules 2–3)
```
