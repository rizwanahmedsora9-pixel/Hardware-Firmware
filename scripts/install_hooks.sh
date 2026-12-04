#!/usr/bin/env bash
# Install the repo's git hooks into this clone. Run once per clone.
#   ./scripts/install_hooks.sh
set -euo pipefail
cd "$(dirname "$0")/.."

if [ ! -d .git ]; then
  echo "not a git repository" >&2
  exit 1
fi

install -m 0755 scripts/hooks/pre-push .git/hooks/pre-push
echo "✓ installed .git/hooks/pre-push (blocks pushes with uncommitted chat history)"
