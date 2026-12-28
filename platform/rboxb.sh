#!/bin/bash
# Resolve shared sources from immutable Git objects. The callers own the
# temporary package directories and remove them on exit.
set -euo pipefail
desktop=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
platform=$desktop/platform
source "$desktop/toolchain.sh"
source "$platform/revisions.sh"
cli=$desktop/../rboxb
services=$desktop/../rboxb-services

pinned_path() {
    case $1 in
        ''|/*|.|..|./*|../*|*/.|*/..|*/./*|*/../*|*//*|*$'\n'*|*$'\t'*) fail_build "Invalid source path $1" ;;
    esac
}
pinned_git() {
    local repository=$1
    shift
    bounded 30 git --no-replace-objects --literal-pathspecs -C "$repository" "$@"
}
pinned_file() {
    local repo=$1 rev=$2 path=$3 entry
    [[ $rev =~ ^[0-9a-f]{40}$ ]] || fail_build 'Invalid source revision'
    pinned_path "$path"
    entry=$(pinned_git "$repo" ls-tree --full-tree "$rev" -- "$path")
    [[ ( $entry == '100644 blob '* || $entry == '100755 blob '* ) && ${entry#*$'\t'} == "$path" ]] ||
        fail_build "Expected a regular source file at $path"
    pinned_git "$repo" cat-file blob "$rev:$path"
}
# 9–24. Preflight every object before extracting into a new empty directory.
# Do not follow symlinks or submodules. Keep executable bits private.
pinned_sources() (
    local repo=$1 rev=$2 dst=$3 path entry manifest
    shift 3
    [[ $rev =~ ^[0-9a-f]{40}$ && -d $dst && ! -L $dst && $# -gt 0 ]]
    shopt -s dotglob nullglob
    existing=("$dst"/*)
    ((${#existing[@]}==0)) || fail_build "Expected empty directory $dst"
    umask 077
    manifest=$(mktemp "${TMPDIR:-/tmp}/rbd-sources.XXXXXXXX")
    trap 'trap "" HUP INT TERM; rm -f -- "$manifest"' EXIT
    trap "exit 1" HUP INT TERM
    for path do pinned_path "$path"; done
    pinned_git "$repo" ls-tree --full-tree -r -z "$rev" -- "$@" >"$manifest"
    [[ -s $manifest ]] || fail_build 'No pinned sources found'
    while IFS= read -r -d '' entry; do
        [[ $entry == '100644 blob '* || $entry == '100755 blob '* ]] || fail_build 'Unexpected pinned source type'
        pinned_path "${entry#*$'\t'}"
    done <"$manifest"
    pinned_git "$repo" archive "$rev" -- "$@" | tar -C "$dst" -kxf -
)
# 25–32. Obtain the group and the modules from the same commit. Refuse
# duplicate basenames or a collision with an existing package member.
include_applets() (
    local pkg=$1 group=$2 module file dest groups
    [[ $group =~ ^[A-Z][A-Z0-9_]*$ && -d $pkg && ! -L $pkg ]]
    umask 077
    groups=$(mktemp "${TMPDIR:-/tmp}/rbd-modules.XXXXXXXX")
    trap 'trap "" HUP INT TERM; rm -f -- "$groups"' EXIT
    trap "exit 1" HUP INT TERM
    pinned_file "$cli" "$APPLET_REV" linux/components.sh >"$groups"
    source "$groups"
    [[ -n ${!group} ]]
    set -fC
    for module in ${!group}; do
        file=$module.blood
        [[ $file == */* ]] || file=linux/$file
        dest=$pkg/${file##*/}
        [[ ! -e $dest && ! -L $dest ]] || fail_build "Duplicate module $dest"
        pinned_file "$cli" "$APPLET_REV" "$file" >"$dest"
    done
)
