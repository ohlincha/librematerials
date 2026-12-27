#!/usr/bin/env bash
# Checks out the sister programs at the versions in cmake/sisters.txt into <folder> (default: next to librematerials).
# A folder that is already there is left alone. SISTERS_FROM: another place than https://github.com.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
to=${1:-$here/..}
mkdir -p "$to"
while read -r name repo ref; do
    case "$name" in ''|'#'*) continue ;; esac
    if [ -e "$to/$name" ]; then echo "$name: already there, not changed"; continue; fi
    git init -q "$to/$name"
    case "$ref" in
        v*) spec="refs/tags/$ref:refs/tags/$ref" ;;
        *) spec="$ref" ;;
    esac
    git -C "$to/$name" fetch -q --depth 1 "${SISTERS_FROM:-https://github.com}/$repo" "$spec"
    git -C "$to/$name" -c advice.detachedHead=false checkout -q FETCH_HEAD
    echo "$name: $ref"
done < <(tr -d '\r' < "$here/cmake/sisters.txt")
