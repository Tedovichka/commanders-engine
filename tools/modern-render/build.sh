#!/usr/bin/env bash
# The targets of the modern renderer's tree (exp/modern-render), built on the build machine in a tree of its own
# (<build work folder>/modern/tree), not the shared one of build-all.sh, so that its tries rebuild nobody's work. As
# build-all's remote.sh builds them (the same scripts of the tree), the outputs in the tree's build folders:
#   tools/modern-render/build.sh [WORKTREE | commit] <targets: web windows windows-gpu server shell-linux>
# The working tree is taken as it is with WORKTREE (uncommitted changes too). web builds both engines of the page, the
# one without threads and commanders-mt, into build/web/page.
# Only slot b of run-slot.sh (its build cores, at the lowest priority, under its lock): the experiment never takes
# the cores of the desktop, nor those of the measurements.
# The cores are set again inside the distrobox: `distrobox enter` keeps the priority and drops the cores.
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/../.." && pwd -P)"
COMMIT="${1:-WORKTREE}"
shift $(( $# > 0 ? 1 : 0 ))
TARGETS="${*:-web}"
DEST=buildroot/modern/tree
sync_tree "$TREE" "$COMMIT" "$DEST"
"${SSH[@]}" "BUILD_TARGETS='$TARGETS' flock -o ~/commanders-host/bench/slots/b.lock \
	env CPUS=8-15,22-27 SLOT=b nice -n 19 taskset -c 8-15,22-27 bash -s" <<'REMOTE'
set -uo pipefail
TREE="$HOME/buildroot/modern/tree"
T="$HOME/work/toolchain"
cores=14
status=0
for target in $BUILD_TARGETS; do
	log="$TREE/build-modern-$target.log"
	start=$(date +%s)
	case "$target" in
	web)
		distrobox enter commanders-webbuild -- bash -c "cd '$TREE' && . ./.source && printf 'sha1=%s\nshort=%s\ndate=%s\ntimestamp=%s\nauthor=\ntag=\nrevision=%s\nbranch=%s\ndirty=%s\n' \
			\"\$SOURCE_SHA\" \"\$SOURCE_SHORT\" \"\$SOURCE_DATE\" \"\$SOURCE_STAMP\" \"\$SOURCE_COUNT\" \"\$SOURCE_BRANCH\" \"\$SOURCE_DIRTY\" > .build-info && \
			rm -f build/web/page/commanders-mt.js build/web/page/commanders-mt.wasm && \
			DEPS_DIR='$T/deps-web' nice -n 19 taskset -c '$CPUS' web/build.sh -j $cores && \
			DEPS_DIR='$T/deps-web' WEB_BUILD=build/web-mt WEB_CMAKE_ARGS=-DWEB_THREADS=ON nice -n 19 taskset -c '$CPUS' web/build.sh -j $cores && \
			cp build/web-mt/page/commanders-mt.js build/web-mt/page/commanders-mt.wasm build/web/page/" > "$log" 2>&1 < /dev/null ;;
	windows|windows-gpu)
		# The kit's script: the Windows engine with its own device on WebGPU beside d3d8.dll, over the package of Dawn
		# that native/kit/build-dawn.sh builds once and keeps; build/kit-native/engine gets the exe, the library and
		# files.json. windows-gpu is the name this target had while the device was a build of its own.
		distrobox enter commanders-webbuild -- bash -c "cd '$TREE' && nice -n 19 bash native/kit/build-native-engine.sh '$TREE' '$TREE/build/kit-native/engine' '$CPUS' $cores; \
			r=\$?; cat build-native-configure.log build-native-engine.log 2>/dev/null; exit \$r" > "$log" 2>&1 < /dev/null ;;
	shell-linux)
		# The Linux app, by the kit's script in the kits' box (Ubuntu 22.04, WebKitGTK 4.1): build/shell-linux gets the
		# program (commanders-online) and its bundle for players (CommandersOnline-linux.tar.gz).
		distrobox enter commanders-linux-kit -- bash -c "cd '$TREE' && nice -n 19 bash native/kit/build-shell-linux.sh '$TREE' '' '$CPUS' $cores; \
			r=\$?; cat build-shell-linux-configure.log build-shell-linux.log 2>/dev/null; exit \$r" > "$log" 2>&1 < /dev/null ;;
	server)
		distrobox enter commanders-build -- bash -c "cd '$TREE' && . ./.source && cmake -S linux-server -B build/linux-server-x86_64 -G Ninja \
			-DSERVER_ARCH=x86_64 -DSERVER_FRAME_POINTERS=OFF -DSERVER_MARCH=x86-64 -DDEPS_DIR=\$HOME/src/deps \
			-DGIT_HEAD_SHA1=\$SOURCE_SHA -DGIT_HEAD_SHORT_SHA1=\$SOURCE_SHORT && nice -n 19 taskset -c '$CPUS' ninja -C build/linux-server-x86_64 -j $cores commanders-server fake-clients" > "$log" 2>&1 < /dev/null ;;
	*) echo "no target $target" > "$log"; false ;;
	esac
	rc=$?
	[ $rc -ne 0 ] && status=$rc
	echo "$target: $([ $rc -eq 0 ] && echo ok || echo FAILED) in $(( $(date +%s) - start )) s, $log"
	[ $rc -ne 0 ] && grep -E 'error|undefined|FAILED' "$log" | head -60
done
exit $status
REMOTE
