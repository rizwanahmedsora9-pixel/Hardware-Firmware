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

`python3 scripts/log_chat.py --verify` checks ids are contiguous, entries are filed in
the right month, and the index is in sync.
