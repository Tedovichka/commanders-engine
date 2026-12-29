#!/bin/bash
# On build host, for android/buildhost.sh: android/build.sh in the distrobox commanders-android, on a slot of run-slot.sh
# (whose cores the build takes in CPUS), one build of the tree at a time, its output into the log:
#   tools/remote-build.sh <log> [ninja targets]      BUILD_TYPE, BUILD_JOBS, ANDROID_BUILD, ANDROID_CMAKE_ARGS as
#                                                    android/build.sh takes them
set -uo pipefail
TREE="$(cd "$(dirname "$0")/../.." && pwd)"
LOG="$1"
shift
mkdir -p "$(dirname "$LOG")"
flock -w 7200 "$TREE/../.lock" "$HOME/commanders-host/build-infra/bin/run-slot.sh" \
	bash -c 'distrobox enter commanders-android -- env CPUS="$CPUS" BUILD_TYPE="$1" BUILD_JOBS="$2" ANDROID_BUILD="$3" ANDROID_CMAKE_ARGS="$4" bash "$5/android/build.sh" "${@:6}"' \
	run "${BUILD_TYPE:-Release}" "${BUILD_JOBS:-}" "${ANDROID_BUILD:-}" "${ANDROID_CMAKE_ARGS:-}" "$TREE" "$@" > "$LOG" 2>&1
status=$?
tail -c 30000 "$LOG"
echo "(full log: $LOG, status $status)"
exit $status
