#!/usr/bin/env bash
# The authors' and agents' way in, into ORC's public repository (plan
# .local-docs/orc-extensions-plan.md, section 19, A1; Frank 17.12.2026: in acklin83/ORC,
# not a repository of its own). Run at a release, before committing there:
#
#   extension/tools/orc-sync-public.sh <path to the ORC repository>
#
# Copies, never edits there:
#   extension/orc/docs/*.md        -> <ORC>/extensions/
#   extension/orc/agent/AGENTS.md  -> <ORC>/AGENTS.md   (and CLAUDE.md, which points to it)
#   extension/orc/extension-template/ -> <ORC>/extension-template/
# The sources stay here, where tools/check_ext_docs.py checks them against the code.
# Commits and pushes nothing.
set -euo pipefail
ORC_REPO="${1:?usage: orc-sync-public.sh <path to the ORC repository>}"
SRC="$(cd "$(dirname "$0")/.." && pwd)/orc"
[[ -d "$ORC_REPO/.git" ]] || { echo "ERROR: $ORC_REPO is not a git repository"; exit 1; }
python3 "$(dirname "$0")/check_ext_docs.py"
mkdir -p "$ORC_REPO/extensions"
cp -f "$SRC"/docs/*.md "$ORC_REPO/extensions/"
cp -f "$SRC/agent/AGENTS.md" "$SRC/agent/CLAUDE.md" "$ORC_REPO/"
rm -rf "$ORC_REPO/extension-template"
cp -R "$SRC/extension-template" "$ORC_REPO/extension-template"
git -C "$ORC_REPO" status --short
