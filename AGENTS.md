# AGENTS.md — Permanent operating rules for this repository

> **Scope:** these rules apply to *every* human or AI agent that works in this repo.
> They are permanent: do not delete, weaken, or silently skip them. Changes to this
> file require an explicit request from the repo owner.

This is a **research repo** (`Hardware-Firmware`: silicon, boards, firmware, protocols,
toolchains). Research quality is the product. A fast wrong answer is worse than a slow
correct one.

---

## 1. Rule 1 — Every question/answer is recorded

Every exchange in a chat session — question **and** the answer given — is written to the
append-only log under [`docs/chat-log/`](docs/chat-log/) **in the same turn that the
answer is produced**.

- One markdown file per month: `docs/chat-log/YYYY-MM.md`.
- Entries are **appended only**. Never rewrite, reorder, or delete an existing entry.
  Corrections are added as a new entry that references the old id.
- Every entry gets a globally sequential id (`#0001`, `#0002`, …) and a stable anchor.
- `docs/chat-log/INDEX.md` is generated from the entries — do not hand-edit it.

Use the tool, do not hand-format:

```bash
python3 scripts/log_chat.py \
  --question "…the user's question…" \
  --answer "…the answer, with the reasoning that matters…" \
  --actions "files created, commands run, commit hash" \
  --tags research,firmware
```

Mechanical content (raw command output, full diffs, long logs) goes to
`docs/chat-log/artifacts/` and is linked from the entry — the entry itself stays
readable.

## 2. Rule 2 — Every chat is committed

Uncommitted chat history does not exist.

- On **explicit request** ("commit", "save this", end of session) → commit immediately.
- On **session close** → run `./scripts/session_close.sh` (commits the log, verifies
  integrity, optionally pushes).
- A chat-log commit is a normal commit and must follow Rule 4's message convention.
- `scripts/hooks/pre-push` refuses to push while `docs/chat-log/` has uncommitted
  changes. Install it once per clone: `./scripts/install_hooks.sh`.

## 3. Rule 3 — Auto-recovery when a session is archived without a commit

An archive/kill event cannot be intercepted reliably, so this repo does not depend on
one. Three layers, in order of reliability:

1. **Write-as-you-go (primary).** The entry is written during the turn that produced
   the answer. At archive time there is nothing left to remember, only something left
   to commit.
2. **Dirty-state detection (secondary).** A session that starts and finds uncommitted
   `docs/chat-log/` changes must commit them first — before doing new work — with the
   message `docs(chat-log): recover entry ... from archived session`.
3. **Backfill (tertiary).** If an exchange is discovered to be missing, append it with
   `--backfilled --session <original-session>` so it is visibly reconstructed rather
   than passed off as contemporaneous. Never fabricate timestamps or pretend a
   backfilled entry is original.

Verify the log at any time:

```bash
python3 scripts/log_chat.py --verify
```

## 4. Rule 4 — Commit conventions

```
docs(chat-log): record session entry #0042
docs(chat-log): close session <id>
docs(chat-log): recover entry #0042 from archived session
<area>: <what changed and why>
```

- One logical change per commit. The log commit may be separate from the work commit.
- Never commit secrets, credentials, vendor NDAs, or binary blobs > 5 MB.
- Never force-push a shared branch. Never rewrite published history.

## 5. Rule 5 — Think sharply (research standard)

Every substantive answer inherits these obligations.

**5.1 Epistemic labelling.** Each non-obvious claim carries a tag:

| Tag | Meaning |
|---|---|
| `[verified]` | Confirmed in this repo, in a datasheet/standard/errata, or by a test actually run here (state which). |
| `[inferred]` | Follows from verified facts by stated reasoning. Show the reasoning. |
| `[speculative]` | Plausible hypothesis. Must be phrased as a hypothesis and paired with a way to test it. |

Never let an `[inferred]` or `[speculative]` claim read like a `[verified]` one. Recall
from memory is **not** verification.

**5.2 Numbers have provenance.** Every voltage, timing, register bit, pin, address,
current draw, or part number needs a source (datasheet + revision + page/section) or a
visible derivation. Do not invent plausible-looking values. If a value is unknown, write
`UNKNOWN — needs measurement` and describe the measurement (instrument, setup, expected
reading) that would settle it.

**5.3 Primary sources first.** Silicon-vendor datasheets/reference manuals/errata,
published standards (USB-IF, IEEE, JEDEC, ISO), and upstream source code outrank blog
posts and forums. Forums are useful for *leads*, not for load-bearing facts. Cite the
URL and the date you read it.

**5.4 Falsifiability.** State what evidence would prove the answer wrong. If a proposed
test cannot fail, it is not a test.

**5.5 Hardware honesty.** Distinguish clearly:
"works on my bench" ≠ "spec compliant" ≠ "works over temperature/voltage corners".
Call out hazards explicitly: bricking, lock bits, fuse/OTP writes, flash wear,
bus contention, missing level shifting, missing flyback/decoupling, thermal limits.

**5.6 Record the negative results.** Dead ends, rejected parts, and failed experiments
are research output. Log them; they stop the next agent from repeating them.

**5.7 Separate observation from interpretation.** Report what the instrument or compiler
actually said before explaining what it means. Never smooth over an anomaly to make the
story cleaner — the anomaly is usually the finding.

**5.8 Calibrate effort.** For a throwaway syntax question, answer immediately. For a
design decision (part selection, protocol choice, power topology), do the comparison,
show the trade-off table, and name the conditions under which the recommendation flips.

## 6. Repository map

```
AGENTS.md                      # this file — permanent rules
README.md                      # repository overview, quick start, binary guide
.gitignore                     # ignore build products, caches, local scratch outputs
.github/workflows/             # CI/CD pipeline (firmware build, verification, repacker test)

ali_m3510c_fw/                 # ALi M3510C / C3503C DVB-S2 firmware (freestanding C99)
  Makefile                     # build system (LLVM/GCC, host tests, simulator, pack, pipeline)
  linker.ld                    # MIPS32 little-endian layout (0x80000200 entry, 0x81C00000 DMA)
  main.c                       # entry point and cooperative task loop
  .gitignore                   # firmware-specific build products and dumps
  README.md                    # firmware guide, build commands, and status
  app/                         # application logic (channel editor, EPG, flash DB, OTA, UI)
  boot/                        # startup assembly (crt0.S)
  drivers/                     # HAL (SoC, flash, tuner, DiSEqC, demux, A/V, OSD, CH455, IR)
  net/                         # lwIP glue and SAT>IP server
  os/                          # freestanding runtime (libc_min, osal, int64_math)
  sim/                         # in-repo MIPS32 interpreter, machine model, browser UI
  tests/                       # 11 host unit suites, OTA file test, linker guards, OSD preview
  tools/                       # build_llvm.sh, verify_image.py, pack_fw.py, repack_ali_abs.py,
                               # alisim_boot.py, alisim_full_check.py, full_pipeline.sh, gen_font.py,
                               # symbols.py, setup_toolchain.sh
  dist/                        # prebuilt custom payloads (ali_m3510c_fw.bin, FIRMWARE.BIN, local sim zip)
  downloads/                   # prebuilt 4 MiB AliSimulator-tested NCRC image (firmware.abs + .sha256)
  docs/                        # firmware documentation (indexed in docs/README.md)
    README.md                  # firmware documentation index
    BRINGUP.md                 # verified vs unverified ledger, bench checklist, recovery
    BUILD.md                   # LLVM build: exact commands, layout, deviations
    C3503C-VALIDATED-MAPPING.md # C3503C/M3510C mapping and user real-board report
    MASTER_IMPLEMENTATION_PLAN.md # target profile, evidence ledger, feature matrix
    SIMULATOR.md               # what the in-repo simulator proves and what it does not
    UPGRADE-FILE.md            # container guide (raw .bin vs ALIFW01 vs .abs)
    verification/              # dated verification & emulator check reports (indexed in README.md)
    images/                    # rendered OSD previews (osd-banner.png, osd-menu.png) & simulator captures

vendor/                        # read-only third-party reference inputs (indexed in README.md)
  README.md                    # provenance, sizes, full SHA-256 hashes, usage notes
  dump202611220912.abs         # supplied 4 MiB ALi C3503C vendor flash dump
  AliSimulator_Repacked_Remote_App_Source.zip # supplied AliSimulator source archive (5.60 MiB)

investigations/                # closed reverse-engineering & emulator trace studies
  README.md                    # index of investigations
  alisimulator/                # ALi M3510C / C3503C execution trace (Reports 1–5, 2026-12-05)
    README.md                  # reading order, Phase 1 errata, dedup audit, reproduction notes
    report5/                   # extracted final bundle (108/108 SHA256SUMS.txt verified)
      FINAL_REPORT.md          # executive engineering evidence report
      analysis_output/
        final/                 # final audit tables, scripts, logs, screenshots, source_refs/
        evidence/              # selected Phase 3 & Phase 4 evidence extracts
        previous_reports/      # complete byte-identical report1.zip..report4.zip archives
    report5_parts/             # split chunks (< 5 MB each) + restore.py to rebuild report5.zip

docs/                          # repository-wide research dossiers and chat logs
  README.md                    # index of docs/
  chat-log/                    # append-only conversation record (Rules 1–3)
    2026-12.md                 # monthly log file (entries appended only)
    INDEX.md                   # generated index of every entry (scripts/log_chat.py)
    README.md                  # chat-log directory rules
    artifacts/                 # bulky attachments referenced by entries (logs, captures)
  research/                    # device/platform dossiers and evidence
    README.md                  # research index
    super-golden-lazer-h27/    # Super Golden Lazer H27 satellite receiver dossier
      dossier.md               # identification, hardware platform, firmware anatomy
      soc-and-memory-map.md    # SoC identification, hardware mapping, EEPROM/flash map
      artifacts/               # blockmap dump, diffs (official vs unit, patched vs unit, wifi vs unit)

scripts/                       # repository tools and hooks (indexed in README.md)
  README.md                    # quick reference for scripts/
  analyze_abs.py               # analyzer for ALi-family flash images (.abs / SPI-NOR dumps)
  disasm_h27.py                # static analysis of the ALi H27 bootloader
  install_hooks.sh             # install the pre-push guard (AGENTS.md Rule 2)
  log_chat.py                  # append / verify / commit log entries (AGENTS.md Rule 1)
  session_close.sh             # end-of-session close routine (AGENTS.md Rules 2–3)
  hooks/
    pre-push                   # blocks pushes with uncommitted chat history
```

## 7. Precedence

If an instruction in a chat conflicts with this file, say so out loud and follow this
file — unless the repo owner explicitly amends it. Silence is not permission; a
conflict that is not mentioned is a rule violation.
