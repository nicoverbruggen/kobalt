#!/bin/bash
# Install only in this clone. Git shares its hooks with linked worktrees.
set -euo pipefail
cd "$(dirname "$0")/../.."
identity=$(git var GIT_COMMITTER_IDENT)
[[ $identity == *' <mail@nicoverbruggen.be> '* ]] || exit 0

hook=$(git rev-parse --git-path hooks/pre-push)
if [[ -x $hook ]] && cmp -s tools/git/pre-push "$hook"; then
    exit 0
fi
if [[ -e $hook || -L $hook ]] || git config --get core.hooksPath >/dev/null; then
    echo "Preserved the existing hook setup. Include tools/git/pre-push in $hook before pushing develop." >&2
    exit 1
fi
if [[ $(git config --bool --get commit.gpgsign) != true ]]; then
    echo "Configure Git commit signing for Nico on this machine before integrating into develop." >&2
    exit 1
fi

mkdir -p "$(dirname "$hook")"
# Publish the complete executable without replacing a hook installed concurrently.
pending=$(mktemp "$hook.XXXXXX")
trap 'rm -f "$pending"' EXIT
cp tools/git/pre-push "$pending"
chmod +x "$pending"
if [[ ! -x $pending ]]; then
    echo "Git cannot execute hooks in $(dirname "$hook"). Check the filesystem permissions." >&2
    exit 1
fi
ln "$pending" "$hook"
