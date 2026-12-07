#!/usr/bin/env bash
# The shell of the native client for Linux and its bundle for players, built on the Linux build machine (the distrobox
# commanders-linux-kit, Ubuntu 22.04, as the kits) from a commit of this worktree or its uncommitted state, on a slot of
# run-slot.sh:
#   native/buildhost/build-shell-linux.sh [commit, HEAD; WORKTREE]
# In <build work folder>/native there: commanders-online-<commit> (the program) and CommandersOnline-<commit>-linux.tar.gz.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
DEST=buildroot/native/tree
sync_tree "$TREE" "${1:-HEAD}" "$DEST"
"${SSH[@]}" "~/commanders-host/build-infra/bin/run-slot.sh bash -c '. $DEST/.source; S=\$SOURCE_SHORT; [ \"\$SOURCE_DIRTY\" = true ] && S=\$S-dirty; distrobox enter commanders-linux-kit -- bash $DEST/native/kit/build-shell-linux.sh $DEST ~/buildroot/native/commanders-online-\$S \"\$CPUS\" ${BUILD_JOBS:-8} && cp $DEST/build/shell-linux/CommandersOnline-linux.tar.gz ~/buildroot/native/CommandersOnline-\$S-linux.tar.gz'"
