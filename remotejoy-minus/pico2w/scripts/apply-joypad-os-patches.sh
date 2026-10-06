#!/usr/bin/env sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=${1:-"$script_dir/../external/joypad-os"}
patch_dir="$script_dir/../patches"

# Source ZIPs/flattened checkouts can retain a stale submodule .git pointer.
# Applying a unified source patch does not require git metadata.
if ! git -C "$repo" rev-parse --git-dir >/dev/null 2>&1; then
    repo=$(CDPATH= cd -- "$repo" && pwd)
    patch_workdir=$(mktemp -d)
    trap 'rmdir "$patch_workdir"' EXIT HUP INT TERM
    for patch_file in "$patch_dir"/*.patch; do
        if git -C "$patch_workdir" apply --unsafe-paths --directory="$repo" --recount --reverse --check "$patch_file" >/dev/null 2>&1; then
            printf '%s\n' "Already applied: $(basename "$patch_file")"
        else
            git -C "$patch_workdir" apply --unsafe-paths --directory="$repo" --recount --check "$patch_file"
            git -C "$patch_workdir" apply --unsafe-paths --directory="$repo" --recount "$patch_file"
            printf '%s\n' "Applied: $(basename "$patch_file")"
        fi
    done
    exit 0
fi

for patch in "$patch_dir"/*.patch; do
    if git -C "$repo" apply --recount --reverse --check "$patch" >/dev/null 2>&1; then
        printf '%s\n' "Already applied: $(basename "$patch")"
    else
        git -C "$repo" apply --recount --check "$patch"
        git -C "$repo" apply --recount "$patch"
        printf '%s\n' "Applied: $(basename "$patch")"
    fi
done
