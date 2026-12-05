# Hardware-Firmware

Research repo for hardware, firmware, protocols, and toolchains — with a mandatory,
append-only record of every question and answer that shapes it.

## Permanent rules

Read **[AGENTS.md](AGENTS.md)** before doing anything. The short version:

1. **Every** Q/A pair is appended to [`docs/chat-log/`](docs/chat-log/) — see the
   [index](docs/chat-log/INDEX.md).
2. **Every** chat is committed — at session close, on request, or automatically on
   recovery after an archive.
3. Research claims are labelled `[verified]` / `[inferred]` / `[speculative]`, and every
   number carries provenance.

## Daily use

```bash
./scripts/install_hooks.sh          # once per clone: push guard

python3 scripts/log_chat.py \       # record an exchange (Rule 1)
  --question "…" --answer "…" --actions "…" --tags hardware

./scripts/session_close.sh --push   # end of session (Rules 2–3)
```

## Repository structure

- **Root**: `.gitignore`, `.github/workflows/`, `AGENTS.md`, `README.md`
- **Firmware**: `ali_m3510c_fw/` (freestanding C99 MIPS32r2 firmware for ALi M3510C)
  - Build system, simulator, host tests, architecture docs (`BRINGUP.md`, `BUILD.md`,
    `MASTER_IMPLEMENTATION_PLAN.md`, `SIMULATOR.md`), and rendered OSD images.
- **Research**: `docs/research/` (device dossiers, evidence base, hardware platform,
  firmware anatomy, ecosystem, hazards, open questions).
- **Chat log**: `docs/chat-log/` (append-only record of every Q/A exchange).
- **Scripts**: `scripts/` (analysis tools, hooks, log management, session close).

See **[AGENTS.md](AGENTS.md) §6** for the full repository map.
