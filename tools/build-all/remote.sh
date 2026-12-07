#!/usr/bin/env bash
# Run on the Linux build machine by build-all.sh, on a slot of run-slot.sh (its cores in CPUS) and under the lock of the checkout:
#   remote.sh <checkout that build-all.sh synced> [targets: server web windows shell shell-linux]
# It moves the checkout into <build work folder>/all/tree, builds each target there in the distrobox of its tools, pinned to
# CPUS, and copies what each built into <build work folder>/all/<commit>/ with the full output in logs/.
# A target that fails does not stop the others; the exit status says whether all built.
#   in the distrobox:  remote.sh in-box <target> <cores> <jobs>
set -euo pipefail
ALL="$HOME/buildroot/all"
TREE="$ALL/tree"
T="$HOME/work/toolchain"

# The builds themselves, in the distrobox: each by the script of its part of the tree, or as it built before.
if [ "${1:-}" = in-box ]; then
	TARGET="$2"; CPUS="$3"; JOBS="$4"
	# the box's own tools before ~/.local/bin of the host, where pip may put a cmake for the host's python
	export PATH=/usr/local/bin:/usr/bin:$PATH
	cd "$TREE"
	. ./.source
	case "$TARGET" in
	server)
		# As linux-server/sync-and-build.sh and tools/buildhost/remote/build-server.sh; the deps of ~/src/deps.
		O=build/linux-server-x86_64
		cmake -S linux-server -B $O -G Ninja -DSERVER_ARCH=x86_64 -DSERVER_FRAME_POINTERS=OFF -DSERVER_MARCH=x86-64 \
			-DDEPS_DIR="$HOME/src/deps" -DGIT_HEAD_SHA1="$SOURCE_SHA" -DGIT_HEAD_SHORT_SHA1="$SOURCE_SHORT" \
			-DGIT_COMMIT_DATE_ISO8601="$SOURCE_DATE" -DGIT_COMMIT_TSTAMP="$SOURCE_STAMP" -DGIT_REV_LIST_COUNT="$SOURCE_COUNT" \
			-DGIT_IS_DIRTY="$SOURCE_DIRTY"
		taskset -c "$CPUS" ninja -C $O -j "$JOBS" commanders-server fake-clients
		# The symbols in a file of their own, which the program names, as the kits have them.
		rm -rf $O/kit && mkdir $O/kit
		objcopy --only-keep-debug $O/commanders-server $O/kit/commanders-server.debug
		objcopy --strip-debug --add-gnu-debuglink=$O/kit/commanders-server.debug $O/commanders-server $O/kit/commanders-server
		;;
	web)
		# As tools/buildhost/remote/build-web-engine.sh: web/build.sh with Emscripten of <work folder>/toolchain/emsdk, the
		# commit from .source for the stamp, as the tree has no .git. Then the engine with threads (WEB_THREADS, in
		# build/web-mt), whose commanders-mt.js and .wasm go into the page beside the engine without them.
		cat > .build-info <<EOF
sha1=$SOURCE_SHA
short=$SOURCE_SHORT
date=$SOURCE_DATE
timestamp=$SOURCE_STAMP
author=
tag=
revision=$SOURCE_COUNT
branch=$SOURCE_BRANCH
dirty=$SOURCE_DIRTY
EOF
		# The engine with threads of an earlier build must not stay in the page when this one fails: the target fails then.
		rm -f build/web/page/commanders-mt.js build/web/page/commanders-mt.wasm
		DEPS_DIR="$T/deps-web" taskset -c "$CPUS" web/build.sh -j "$JOBS" \
			&& DEPS_DIR="$T/deps-web" WEB_BUILD=build/web-mt WEB_CMAKE_ARGS=-DWEB_THREADS=ON taskset -c "$CPUS" web/build.sh -j "$JOBS" \
			&& cp build/web-mt/page/commanders-mt.js build/web-mt/page/commanders-mt.wasm build/web/page/ \
			|| exit 1
		;;
	windows)
		# The native client's kit script (z_generals, i686, llvm-mingw, in build/kit-native), which also writes
		# CommandersEngine.exe and files.json; its own logs follow, whole.
		status=0
		bash native/kit/build-native-engine.sh "$TREE" "$TREE/build/kit-native/engine" "$CPUS" "$JOBS" || status=$?
		cat build-native-configure.log build-native-engine.log 2>/dev/null || true
		exit $status
		;;
	shell)
		# The native client's kit script, its third-party headers at the versions it pins (in <build work folder>/native/third_party).
		status=0
		bash native/kit/build-shell.sh "$TREE" "" "$CPUS" "$JOBS" || status=$?
		cat build-shell-configure.log build-shell.log 2>/dev/null || true
		exit $status
		;;
	shell-linux)
		# The native client's kit script of the Linux shell (WebKitGTK 4.1, libsoup 3 of the box) and its bundle for players.
		status=0
		bash native/kit/build-shell-linux.sh "$TREE" "" "$CPUS" "$JOBS" || status=$?
		cat build-shell-linux-configure.log build-shell-linux.log 2>/dev/null || true
		exit $status
		;;
	*) echo "no target $TARGET" >&2; exit 2 ;;
	esac
	exit 0
fi

IN="$1"
shift
TARGETS="${*:-server web windows shell shell-linux}"
# The cores of the slot that run-slot.sh gave, or those of the builds before it; one job a core.
CPUS="${CPUS:-${CPUS_BUILD:-16-21}}"
cores=0
for range in ${CPUS//,/ }; do
	if [[ $range == *-* ]]; then cores=$(( cores + ${range#*-} - ${range%-*} + 1 )); else cores=$(( cores + 1 )); fi
done
JOBS="${BUILD_JOBS:-$cores}"
trap 'rm -rf "$IN"' EXIT
mkdir -p "$TREE"
rsync -rlpD --checksum --delete --filter='P /build*/' --filter='P /.build-info' "$IN/" "$TREE/"
. "$TREE/.source"
NAME="$SOURCE_SHORT"
[ "$SOURCE_DIRTY" = true ] && NAME="$NAME-dirty"
OUT="$ALL/$NAME"
mkdir -p "$OUT/logs"
SELF="$TREE/tools/build-all/remote.sh"

box_of() {
	case "$1" in
		server) echo commanders-build ;;   # the deps of the game server in ~/src/deps
		shell-linux) echo commanders-linux-kit ;;   # Ubuntu 22.04 with WebKitGTK 4.1 and libsoup 3, the base of the bundle
		*) echo commanders-webbuild ;;     # Emscripten, llvm-mingw and Python of <work folder>/toolchain
	esac
}

# The products of a target, into its folder of OUT.
collect() {
	local target="$1"
	rm -rf "${OUT:?}/$target"
	mkdir -p "$OUT/$target"
	case "$target" in
		server) cp "$TREE"/build/linux-server-x86_64/kit/commanders-server{,.debug} "$TREE/build/linux-server-x86_64/fake-clients" "$OUT/server/" ;;
		web) cp -R "$TREE/build/web/page" "$OUT/web/page" ;;
		windows)
			# The symbols beside the exe and not in engine/, which the kits put on the site whole.
			cp "$TREE/build/kit-native/GeneralsMD/generalszh.exe"{,.debug} "$OUT/windows/"
			cp -R "$TREE/build/kit-native/engine" "$OUT/windows/engine" ;;
		shell) cp "$TREE"/build/shell/CommandersOnline{.exe,.exe.debug,-test.exe} "$OUT/shell/" ;;
		shell-linux) cp "$TREE/build/shell-linux/commanders-online" "$TREE/build/shell-linux/CommandersOnline-linux.tar.gz" "$OUT/shell-linux/" ;;
	esac
}

{
	echo "commit $SOURCE_SHA on $SOURCE_BRANCH, $SOURCE_DATE$([ "$SOURCE_DIRTY" = true ] && echo ', with uncommitted changes'), from $SOURCE_TREE"
	echo "built $(date '+%Y-%m-%d %H:%M:%S %z') on $(hostname), cores $CPUS${SLOT:+ (slot $SLOT)}, $JOBS jobs"
} > "$OUT/BUILD.txt"
FAILED=""
for target in $TARGETS; do
	log="$OUT/logs/$target.log"
	# The log of an earlier build of the commit stays, under the time it was written.
	[ -f "$log" ] && mv "$log" "$log.$(date -r "$log" +%Y%m%d-%H%M%S)"
	start=$(date +%s)
	echo "building $target of $NAME ($log)"
	if distrobox enter "$(box_of "$target")" -- bash "$SELF" in-box "$target" "$CPUS" "$JOBS" > "$log" 2>&1 \
		&& collect "$target" >> "$log" 2>&1; then
		result=ok
	else
		result=FAILED
		FAILED="$FAILED $target"
	fi
	echo "$target: $result in $(( $(date +%s) - start )) s, logs/$target.log" | tee -a "$OUT/BUILD.txt"
	if [ "$result" = ok ]; then
		(cd "$OUT" && find "$target" -type f ! -name '*.map' -printf '%p %s ' -exec sh -c 'sha256sum "$1" | cut -c1-16' _ {} \; | sed 's/^/  /' | sort) >> "$OUT/BUILD.txt"
	else
		grep -E 'error|FAILED|CMake Error' "$log" | head -20 || true
	fi
done
cat "$OUT/BUILD.txt"
echo "$OUT"
[ -z "$FAILED" ] || { echo "failed:$FAILED" >&2; exit 1; }
