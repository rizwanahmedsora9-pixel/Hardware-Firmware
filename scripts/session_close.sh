#!/usr/bin/env bash
# End-of-session close routine — AGENTS.md Rules 2 and 3.
#
#   ./scripts/session_close.sh            verify + commit pending chat-log changes
#   ./scripts/session_close.sh --push     ... and push the current branch
#
# Safe to run repeatedly: with nothing pending it is a no-op.
set -euo pipefail
cd "$(dirname "$0")/.."

PUSH=0
for arg in "$@"; do
  case "$arg" in
    --push) PUSH=1 ;;
    -h|--help) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

echo "== chat log integrity =="
python3 scripts/log_chat.py --verify || {
  echo "!! integrity check failed — fix the log before closing the session" >&2
  exit 1
}

echo
echo "== pending chat-log changes =="
if [ -z "$(git status --porcelain -- docs/chat-log)" ]; then
  echo "· none — every entry is committed"
else
  git add -- docs/chat-log
  git commit -m "docs(chat-log): close session $(git rev-parse --abbrev-ref HEAD)" -- docs/chat-log
  echo "✓ committed $(git rev-parse --short HEAD)"
fi

if [ "$PUSH" -eq 1 ]; then
  echo
  echo "== push =="
  branch="$(git rev-parse --abbrev-ref HEAD)"
  git push origin "$branch"
fi

echo
echo "== working tree =="
if [ -z "$(git status --porcelain)" ]; then
  echo "· clean"
else
  echo "· still uncommitted (non-log work, review before ending):"
  git status --short
fi

echo
echo "✓ session closed"
