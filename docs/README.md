# Repository documentation (`docs/`)

Top-level research dossiers and permanent conversation records governed by
[`AGENTS.md`](../AGENTS.md).

| Directory | Contents | Mutability |
|---|---|---|
| [`research/`](research/README.md) | Device and platform research dossiers (hardware identification, bootloader disassembly, memory maps, diffs) | Editable with provenance labels |
| [`chat-log/`](chat-log/README.md) | Sequential record of every Q/A exchange (`YYYY-MM.md`, auto-generated [`INDEX.md`](chat-log/INDEX.md), and `artifacts/`) | **Append-only** (`scripts/log_chat.py`) |

## Other documentation in this repository

- **Firmware guides & dated verification runs:** [`../ali_m3510c_fw/docs/README.md`](../ali_m3510c_fw/docs/README.md)
- **Closed AliSimulator trace investigation (Reports 1–5):** [`../investigations/alisimulator/README.md`](../investigations/alisimulator/README.md)
- **Vendor reference input hashes & provenance:** [`../vendor/README.md`](../vendor/README.md)
