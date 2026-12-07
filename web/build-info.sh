#!/bin/bash
# The commit of the tree for web/build.sh, as key=value lines, which gitinfo.cmake makes gitinfo.cpp of: from git
# when the tree has it, as the native build reads them (resources/gitinfo/git_watcher.cmake), else from .build-info
# at the root of the tree. A tree copied without .git, as to the build machine, takes its .build-info along:
#   web/build-info.sh --stamp      in the checkout, before the copy: writes .build-info
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"

from_git() {
	g() { git -C "$ROOT" "$@" 2>/dev/null || true; }
	echo "sha1=$(g show -s --format=%H HEAD)"
	echo "short=$(g show -s --format=%h HEAD)"
	echo "date=$(g show -s --format=%ci HEAD)"
	echo "timestamp=$(g show -s --format=%ct HEAD)"
	echo "author=$(g show -s --format=%an HEAD)"
	echo "tag=$(g describe --tags HEAD)"
	echo "revision=$(g rev-list --count HEAD)"
	echo "branch=$(g rev-parse --abbrev-ref HEAD)"
	echo "dirty=$([ -n "$(g status --porcelain)" ] && echo true || echo false)"
}

has_git() {
	git -C "$ROOT" rev-parse --verify -q HEAD > /dev/null 2>&1
}

if [ "${1:-}" = "--stamp" ]; then
	has_git || { echo "web/build-info.sh: $ROOT is no git checkout" >&2; exit 1; }
	from_git > "$ROOT/.build-info"
	cat "$ROOT/.build-info"
elif has_git; then
	from_git
elif [ -f "$ROOT/.build-info" ]; then
	cat "$ROOT/.build-info"
fi
