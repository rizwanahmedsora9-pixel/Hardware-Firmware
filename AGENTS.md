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
AGENTS.md                 # this file — permanent rules
README.md                 # entry point / pointer to the rules
docs/chat-log/            # append-only conversation record (Rules 1–3)
docs/chat-log/INDEX.md    # generated index of every entry
docs/chat-log/artifacts/  # bulky attachments referenced by entries
scripts/log_chat.py       # append / verify / commit log entries
scripts/session_close.sh  # end-of-session close routine
scripts/install_hooks.sh  # install the pre-push guard
scripts/hooks/pre-push    # blocks pushes with uncommitted chat history
```

## 7. Precedence

If an instruction in a chat conflicts with this file, say so out loud and follow this
file — unless the repo owner explicitly amends it. Silence is not permission; a
conflict that is not mentioned is a rule violation.
