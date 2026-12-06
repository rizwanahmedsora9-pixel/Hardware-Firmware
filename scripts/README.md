# Repository scripts (`scripts/`)

Standalone repository-level analysis utilities and git/chat-log workflow helpers
(for firmware build, packaging, verification, and emulator scripts, see
[`../ali_m3510c_fw/tools/`](../ali_m3510c_fw/README.md)).

## Analysis tools

| Script | Purpose | Usage |
|---|---|---|
| `analyze_abs.py` | Maps NCRC container blocks, measures entropy, and diffs 4 MiB ALi `.abs` / SPI-NOR images | `python3 scripts/analyze_abs.py map vendor/dump202611220912.abs` |
| `disasm_h27.py` | Static analysis of the plaintext ALi H27 bootloader (link address, chip-ID probes, register map; requires `capstone`) | `python3 scripts/disasm_h27.py <image.abs> [--map\|--probe]` |

## Governance & chat-log workflow ([`AGENTS.md`](../AGENTS.md) Rules 1–3)

| Script | Purpose | Usage |
|---|---|---|
| `log_chat.py` | Append a Q/A entry to `docs/chat-log/YYYY-MM.md`, regenerate `INDEX.md`, or verify log integrity | `python3 scripts/log_chat.py --question "…" --answer "…" --actions "…" --tags …` <br> `python3 scripts/log_chat.py --verify` |
| `session_close.sh` | Verify chat-log integrity, commit pending `docs/chat-log/` entries, and optionally push the current branch | `./scripts/session_close.sh [--push]` |
| `install_hooks.sh` | Install `scripts/hooks/pre-push` into `.git/hooks/` (run once per clone) | `./scripts/install_hooks.sh` |
| `hooks/pre-push` | Git pre-push hook that blocks pushing while `docs/chat-log/` has uncommitted changes | Installed automatically by `install_hooks.sh` |
