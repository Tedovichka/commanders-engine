#!/usr/bin/env bash
# The shell of the native client (Windows x64, llvm-mingw), built on the Linux build machine from a commit of this worktree or its
# uncommitted state:
#   native/buildhost/build-shell.sh [commit, HEAD; WORKTREE]
# The checkout is <build work folder>/native/tree there (as build-engine.sh); the exe is build/shell/CommandersOnline.exe,
# copied to <build work folder>/native/CommandersOnline-<commit>.exe.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
DEST=buildroot/native/tree
sync_tree "$TREE" "${1:-HEAD}" "$DEST"
# On a free slot of the build machine's cores (run-slot.sh: the builds and functional tests, not the measurement cores), which
# gives its cores in CPUS; the build pins itself to them inside the distrobox, where taskset of the slot does not reach.
"${SSH[@]}" "~/commanders-host/build-infra/bin/run-slot.sh bash -c 'distrobox enter commanders-webbuild -- bash $DEST/native/buildhost/remote-build-shell.sh \"\$CPUS\" ${BUILD_JOBS:-8}'"
