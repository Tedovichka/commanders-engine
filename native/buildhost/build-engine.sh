#!/usr/bin/env bash
# The Windows engine of the native client (z_generals, i686, llvm-mingw), built on the Linux build machine from a commit of this
# worktree or its uncommitted state:
#   native/buildhost/build-engine.sh [commit, HEAD; WORKTREE]
# The checkout goes to <build work folder>/native/tree there; the exe is build/kit/GeneralsMD/generalszh.exe there, copied to
# <build work folder>/native/CommandersEngine-<commit>.exe. Cores CPUS_BUILD (16-21), jobs BUILD_JOBS (6).
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
DEST=buildroot/native/tree
sync_tree "$TREE" "${1:-HEAD}" "$DEST"
# cmake and ninja are those of the distrobox of the builds.
# On a free slot of the build machine's cores (run-slot.sh: the builds and functional tests, not the measurement cores), which
# gives its cores in CPUS; the build pins itself to them inside the distrobox, where taskset of the slot does not reach.
"${SSH[@]}" "~/commanders-host/build-infra/bin/run-slot.sh bash -c 'distrobox enter commanders-webbuild -- bash $DEST/native/buildhost/remote-build-engine.sh \"\$CPUS\" ${BUILD_JOBS:-8}'"
