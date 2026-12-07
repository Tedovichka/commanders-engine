#!/usr/bin/env bash
# Every target of the engine from ONE commit of this tree, built on the Linux build machine (BUILDHOST_HOST) into a folder named
# for the commit:
#   tools/build-all/build-all.sh [commit, HEAD; WORKTREE] [targets: server web windows shell shell-linux; all by default]
# There <build work folder>/all/tree is the checkout, whose build*/ folders stay for incremental builds, and
# <build work folder>/all/<commit>/ gets what was built and the full output of each build:
#   server/commanders-server, .debug, fake-clients  the Linux game server, which is also the host of game servers
#   web/page/                                        the browser engine (Emscripten), the page with WebGL2 and WebGPU
#   windows/generalszh.exe, .debug                   the Windows engine (llvm-mingw, i686): the desktop client, and
#   windows/engine/                                  the native client's engine, CommandersEngine.exe and files.json
#   shell/CommandersOnline.exe, .exe.debug           the native shell, Windows x64 (site/download/ of a kit)
#   shell/CommandersOnline-test.exe                  the same with --screenshot and --test-script, for the suite (test/
#                                                    of a kit, not on the site)
#   shell-linux/commanders-online, CommandersOnline-linux.tar.gz   the native shell for Linux (WebKitGTK, x86_64) and
#                                                    its bundle for players (site/download/ of a kit)
#   logs/<target>.log                                configure and build, as the tools printed them (earlier ones kept)
#   BUILD.txt                                        the commit, and each target's result, time, size and sha256
# The run takes a slot of the build machine's cores by run-slot.sh (the first slot, or the second at the lowest priority;
# never the cores of the measurements), one job a core unless BUILD_JOBS says, and holds <build work folder>/all/.lock, so that two runs
# take turns with the checkout. BRANCH names the branch of the commit for the stamps when more than one holds it.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
COMMIT="${1:-HEAD}"
shift $(( $# > 0 ? 1 : 0 ))
# A checkout of its own for each run, which the script there moves into the tree once it holds the lock.
INCOMING="buildroot/all/incoming/$(date +%Y%m%d-%H%M%S)-$$"
sync_tree "$TREE" "$COMMIT" "$INCOMING" "${BRANCH:-}"
"${SSH[@]}" "${BUILD_JOBS:+BUILD_JOBS=$BUILD_JOBS }flock -w 7200 ~/buildroot/all/.lock \
	~/commanders-host/build-infra/bin/run-slot.sh bash ~/$INCOMING/tools/build-all/remote.sh ~/$INCOMING $*"
