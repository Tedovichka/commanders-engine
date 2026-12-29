#!/usr/bin/env bash
# The Android app from the Mac: the tree (with its uncommitted changes) synced to build host and built there, see
# docs/android/PLAN.md. build host keeps the checkout in ~/buildroot/android/tree, whose build*/ folders stay for
# incremental builds, and the output of each build in ~/buildroot/android/logs.
#   android/buildhost.sh build [ninja targets]     android/build.sh in the distrobox commanders-android, on a slot of run-slot.sh
#   BUILD_TYPE=Debug android/buildhost.sh build
set -euo pipefail
. "$HOME/work/tools/buildhost/common.sh"
TREE="$(cd "$(dirname "$0")/.." && pwd -P)"
DEST=buildroot/android/tree
what="${1:-build}"
shift $(( $# > 0 ? 1 : 0 ))
case "$what" in
	build)
		# A copied tree has no git: the commit for the stamps goes along.
		(cd "$TREE" && web/build-info.sh --stamp > /dev/null)
		sync_tree "$TREE" WORKTREE "$DEST" > /dev/null
		tar --no-xattrs -C "$TREE" -cf - .build-info | "${SSH[@]}" "tar -xf - -C ~/$DEST && mkdir -p ~/buildroot/android/logs"
		"${SSH[@]}" "BUILD_TYPE=${BUILD_TYPE:-Release} BUILD_JOBS=${BUILD_JOBS:-} ANDROID_BUILD=${ANDROID_BUILD:-} ANDROID_CMAKE_ARGS='${ANDROID_CMAKE_ARGS:-}' bash ~/$DEST/android/tools/remote-build.sh \
			~/buildroot/android/logs/build-\$(date +%Y%m%d-%H%M%S).log $*"
		;;
	apk)
		# The APK of the last build (android/tools/package-apk.sh), signed with the key on build host, into
		# ~/buildroot/android/apk/CommandersOnline-<commit>.apk and CommandersOnline.apk beside it. DEBUGGABLE=1 for tests.
		"${SSH[@]}" "mkdir -p ~/buildroot/android/apk && . ~/$DEST/.source 2>/dev/null; C=\$(sed -n 's/^short=//p' ~/$DEST/.build-info); \
			distrobox enter commanders-android -- env DEBUGGABLE=${DEBUGGABLE:-0} ASAN=${ASAN:-0} VERSION_CODE=${VERSION_CODE:-1} VERSION_NAME=${VERSION_NAME:-0.1} \
			bash ~/$DEST/android/tools/package-apk.sh ~/$DEST/${ANDROID_BUILD:-build/android$([ "${BUILD_TYPE:-}" = Debug ] && echo -debug)} ~/buildroot/android/apk/CommandersOnline-\$C.apk \
			&& cp ~/buildroot/android/apk/CommandersOnline-\$C.apk ~/buildroot/android/apk/CommandersOnline.apk"
		;;
	*) echo "usage: android/buildhost.sh build [targets] | apk" >&2; exit 2 ;;
esac
