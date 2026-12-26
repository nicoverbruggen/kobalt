#!/bin/bash
# Exercise Git's pre-push protocol with a disposable checkout and a local bare remote.
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p build
scratch=$(mktemp -d "$PWD/build/signing.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_ALLOW_PROTOCOL=file
unset GIT_AUTHOR_EMAIL GIT_COMMITTER_EMAIL GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
git init -q --bare "$scratch/remote"
git init -q "$scratch/checkout"
mkdir -p "$scratch/checkout/tools/git"
cp tools/git/{install-hooks.sh,pre-push} "$scratch/checkout/tools/git/"
cd "$scratch/checkout"
git remote add origin "$scratch/remote"
git config user.name Fixture
owner=mail@nicoverbruggen.be
other=other@example.org
hook=.git/hooks/pre-push

reject() {
    local expected=$1
    shift
    if "$@" >"$scratch/log" 2>&1 || ! grep -Fq "$expected" "$scratch/log"; then
        cat "$scratch/log" >&2
        echo "Expected '$expected' from $*" >&2
        exit 1
    fi
}

git config user.email "$other"
git config commit.gpgsign true
bash tools/git/install-hooks.sh
[[ ! -e $hook ]]
git config user.email "$owner"
git config commit.gpgsign false
reject "Configure Git commit signing" bash tools/git/install-hooks.sh
[[ ! -e $hook ]]

# A remote's existing history is outside the proposed update.
git commit -qm base --allow-empty --no-gpg-sign
git push -q origin HEAD:develop
base=$(git rev-parse HEAD)
git config commit.gpgsign true
git config core.hooksPath "$scratch/shared"
reject "Preserved" bash tools/git/install-hooks.sh
[[ ! -e $scratch/shared/pre-push ]]
git config --unset core.hooksPath
echo existing > "$hook"
reject "Preserved" bash tools/git/install-hooks.sh
[[ $(cat "$hook") == existing ]]
rm "$hook"
bash tools/git/install-hooks.sh
bash tools/git/install-hooks.sh
[[ -x $hook ]]
cmp tools/git/pre-push "$hook"

# The committer determines the rule even when the author is Nico.
GIT_COMMITTER_EMAIL=$other git commit -qm contributed --allow-empty --no-gpg-sign
"$hook" --check "$base" HEAD
git push -q origin HEAD:develop
accepted=$(git rev-parse HEAD)

# An external author and a later external commit cannot hide an unsigned commit.
GIT_AUTHOR_EMAIL=$other git commit -qm unsigned --allow-empty --no-gpg-sign
unsigned=$(git rev-parse HEAD)
GIT_COMMITTER_EMAIL=$other git commit -qm tip --allow-empty --no-gpg-sign
git push -q origin HEAD:feature
reject "$unsigned" "$hook" --check "$accepted" HEAD
reject "Cannot list" "$hook" origin local <<< "HEAD $(git rev-parse HEAD) refs/heads/develop 1111111111111111111111111111111111111111"
reject "$unsigned" git push -q origin HEAD:feature-two HEAD:develop
[[ $(git --git-dir="$scratch/remote" rev-parse develop) == "$accepted" ]]

# Delete the remote branch, then check all reachable commits on creation.
git push -q origin :develop
reject "$base" git push -q origin "$base:refs/heads/develop"
echo "Signing hook tests passed"
