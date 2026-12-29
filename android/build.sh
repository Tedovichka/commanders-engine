#!/bin/bash
# Builds the Android app on build host, in the distrobox commanders-android (Debian 13, OpenJDK 21), with the SDK packages of
# tools/sdk-packages.txt (tools/setup-sdk.sh), see docs/android/PLAN.md:
#   android/build.sh [ninja targets]          the engine, libcommanders.so for arm64-v8a, in build/android
#   BUILD_TYPE=Debug android/build.sh         -O1 -g, in build/android-debug
# From the Mac, android/buildhost.sh syncs the tree and runs this on a slot of run-slot.sh. CPUS (the slot's cores) pins
# the build, at nice 19, since the distrobox's processes do not inherit the slot's affinity.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"
SDK="${ANDROID_SDK:-/srv/games/commanders/android/sdk}"
package() { sed -n "s/^$1;//p" "$HERE/tools/sdk-packages.txt"; }
NDK="$SDK/ndk/$(package ndk)"
TOOLS="$SDK/cmake/$(package cmake)/bin"
[ -d "$NDK" ] || { echo "android/build.sh: no NDK in $NDK (android/tools/setup-sdk.sh)" >&2; exit 1; }
DEPS="${DEPS_DIR:-$HOME/work/toolchain/deps-web}"
TYPE="${BUILD_TYPE:-Release}"
SUFFIX=""
[ "$TYPE" = Debug ] && SUFFIX=-debug
BUILD="$ROOT/${ANDROID_BUILD:-build/android$SUFFIX}"
JOBS="${BUILD_JOBS:-$(nproc)}"
PIN=()
[ -n "${CPUS:-}" ] && PIN=(taskset -c "$CPUS")
if [ ! -f "$BUILD/build.ninja" ]; then
	"$TOOLS/cmake" -S "$HERE" -B "$BUILD" -G Ninja -DCMAKE_MAKE_PROGRAM="$TOOLS/ninja" \
		-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
		-DANDROID_STL=c++_static -DDEPS_DIR="$DEPS" -DCMAKE_BUILD_TYPE="$TYPE" ${ANDROID_CMAKE_ARGS:-}
fi
# The commit of the tree, as the browser build takes it (web/build-info.sh, .build-info of a copied tree).
"$ROOT/web/build-info.sh" > "$BUILD/build-info.new"
if cmp -s "$BUILD/build-info.new" "$BUILD/build-info.txt"; then
	rm "$BUILD/build-info.new"
else
	mv "$BUILD/build-info.new" "$BUILD/build-info.txt"
fi
"${PIN[@]}" nice -n 19 "$TOOLS/ninja" -C "$BUILD" -j "$JOBS" -k 0 "${@:-commanders}"

# The shell, libshell.so (android/shell), a project of its own beside the engine's, with nlohmann/json of the native shell's
# third party folder (native/kit/build-shell.sh checks its hash).
SHELL_BUILD="$BUILD-shell"
JSON="${JSON_DIR:-$HOME/buildroot/native/third_party/json-3.11.3}"
COMMIT="$(sed -n 's/^short=//p' "$BUILD/build-info.txt" | cut -c1-8)"
[ "$(sed -n 's/^dirty=//p' "$BUILD/build-info.txt")" = true ] && COMMIT="$COMMIT-dirty"
if [ ! -f "$SHELL_BUILD/build.ninja" ] || ! grep -q "SHELL_COMMIT:STRING=$COMMIT\$" "$SHELL_BUILD/CMakeCache.txt"; then
	"$TOOLS/cmake" -S "$HERE/shell" -B "$SHELL_BUILD" -G Ninja -DCMAKE_MAKE_PROGRAM="$TOOLS/ninja" \
		-DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
		-DANDROID_STL=c++_static -DJSON_DIR="$JSON" -DSHELL_COMMIT="$COMMIT" -DCMAKE_BUILD_TYPE="$TYPE" > /dev/null
fi
"${PIN[@]}" nice -n 19 "$TOOLS/ninja" -C "$SHELL_BUILD" -j "$JOBS" -k 0
