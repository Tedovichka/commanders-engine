#!/usr/bin/env bash
# The macOS app, a test build (docs/macos/PLAN.md): the engine for arm64 on the engine's own device over Dawn's Metal
# backend, the shell with the site's lobby, and the app of both.
#   macos/build.sh [-j N]
# Builds on a Mac (the app needs Apple's SDK), in build/macos (the engine) and build/macos-shell of this worktree, at
# the lowest priority and with four jobs by default, so that the Mac stays of use meanwhile. Through the ~/work path of the
# worktree: the real path of that folder has a space and an ampersand, which break command lines of the build.
#   DAWN_DIR   the tree of macos/tools/build-dawn.sh (~/work/toolchain/dawn)
#   DEPS_DIR   the sources that the build of the game fetches (those of the kit's build on this Mac)
#   JSON_DIR   the folder of json.hpp of nlohmann/json 3.11.3, for the shell (~/work/toolchain/shell-third-party)
#   BUILD_TYPE Release or Debug; MACOS_CMAKE_ARGS for more
#   MACOS_BUILD the engine's build folder (build/macos); SHELL_BUILD the shell's (<MACOS_BUILD>-shell); APP the app
#              (<MACOS_BUILD>/CommandersOnline.app)
# For the app of the site (macos/tools/package.sh sets them):
#   SHELL_COMMIT      the commit of the site's engine that the app is for, which the lobby compares with the site's
#   SHELL_TEST_HOOKS  OFF: a shell without --screenshot and --test-script
#   APP_VERSION       the version of the bundle (0.2-test-<commit>), APP_BUILD its build number, APP_IDENTIFIER its
#                     identifier (net.commandersonline.app.test)
# The app: build/macos/CommandersOnline.app
#   Contents/MacOS/CommandersOnline          the shell: the lobby in a WKWebView, which starts the engine
#   Contents/MacOS/CommandersEngine          the engine
#   Contents/Frameworks/libwebgpu_dawn.dylib Dawn: WebGPU on Metal
# macos/tools/app-lobby.sh says which lobby and which game folder the app opens with; macos/tools/app-benchmark.sh makes
# the app of the engine alone that plays the benchmark.
set -euo pipefail
T="$HOME/work/toolchain"
export PATH="$T/cmake-4.4.5-macos-universal/CMake.app/Contents/bin:$T/ninja:$PATH"
HERE="$(cd "$(dirname "$0")" && pwd -P)"
# The worktree by its name under ~/work, not by its real path.
TREE="$HOME/work/$(basename "$(dirname "$HERE")")"
[ -d "$TREE/macos" ] || TREE="$(dirname "$HERE")"
BUILD="${MACOS_BUILD:-$TREE/build/macos}"
DAWN="${DAWN_DIR:-$T/dawn}"
DEPS="${DEPS_DIR:-$HOME/work/GeneralsGameCode/build/llvm-mingw-i686-kit/_deps}"
JSON="${JSON_DIR:-$T/shell-third-party/json-3.11.3}"
JOBS=4
[ "${1:-}" = -j ] && JOBS="$2"
mkdir -p "$BUILD"
if [ ! -f "$BUILD/CMakeCache.txt" ] || [ ! -f "$BUILD/build.ninja" ]; then
	cmake -S "$TREE/macos" -B "$BUILD" -G Ninja -DDEPS_DIR="$DEPS" -DDAWN_DIR="$DAWN" \
		-DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" ${MACOS_CMAKE_ARGS:-}
fi
# The commit of the build, for gitinfo.cpp: written when it changed.
INFO="$(cd "$TREE" && bash web/build-info.sh)"
[ "$INFO" = "$(cat "$BUILD/build-info.txt" 2>/dev/null)" ] || printf '%s\n' "$INFO" > "$BUILD/build-info.txt"
nice -n 19 ninja -C "$BUILD" -j "$JOBS" CommandersEngine

# The shell, a project of its own beside the engine's (macos/shell).
[ -f "$JSON/json.hpp" ] || { echo "no $JSON/json.hpp (nlohmann/json 3.11.3, as native/kit/build-shell.sh fetches it)" >&2; exit 2; }
SHELL_BUILD="${SHELL_BUILD:-$BUILD-shell}"
SHELL_COMMIT="${SHELL_COMMIT:-}"
SHELL_TEST_HOOKS="${SHELL_TEST_HOOKS:-ON}"
if [ ! -f "$SHELL_BUILD/CMakeCache.txt" ] || [ ! -f "$SHELL_BUILD/build.ninja" ] \
	|| ! grep -q "^SHELL_COMMIT:STRING=$SHELL_COMMIT\$" "$SHELL_BUILD/CMakeCache.txt" \
	|| ! grep -q "^SHELL_TEST_HOOKS:BOOL=$SHELL_TEST_HOOKS\$" "$SHELL_BUILD/CMakeCache.txt"; then
	cmake -S "$TREE/macos/shell" -B "$SHELL_BUILD" -G Ninja -DJSON_DIR="$JSON" -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" \
		-DSHELL_COMMIT="$SHELL_COMMIT" -DSHELL_TEST_HOOKS="$SHELL_TEST_HOOKS" > /dev/null
fi
nice -n 19 ninja -C "$SHELL_BUILD" -j "$JOBS" CommandersOnline

# The bundle. What macos/tools/app-lobby.sh wrote into the one before stays.
APP="${APP:-$BUILD/CommandersOnline.app}"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources"
cp "$SHELL_BUILD/CommandersOnline" "$APP/Contents/MacOS/CommandersOnline"
cp "$BUILD/CommandersEngine" "$APP/Contents/MacOS/CommandersEngine"
cp "$DAWN/build-macos-arm64/src/dawn/native/libwebgpu_dawn.dylib" "$APP/Contents/Frameworks/libwebgpu_dawn.dylib"
# The icon of the lobby's apps (resources/commanders), as macOS takes one.
bash "$TREE/macos/tools/make-icns.sh" "$TREE/resources/commanders/CommandersOnline.ico" "$APP/Contents/Resources/AppIcon.icns"
VERSION="$(printf '%s\n' "$INFO" | sed -n 's/^short=//p')"
sed -e "s/@VERSION@/${APP_VERSION:-0.2-test-${VERSION:-0}}/" -e "s/@BUILD@/${APP_BUILD:-1}/" -e "s/@EXECUTABLE@/CommandersOnline/" \
	-e "s/@IDENTIFIER@/${APP_IDENTIFIER:-net.commandersonline.app.test}/" \
	-e "s/@NAME@/Commanders Online/" "$TREE/macos/app/Info.plist" > "$APP/Contents/Info.plist"
# A signature of this Mac alone (ad hoc): the system runs no arm64 program without one.
codesign --force --sign - "$APP/Contents/Frameworks/libwebgpu_dawn.dylib"
codesign --force --sign - "$APP/Contents/MacOS/CommandersEngine"
codesign --force --sign - "$APP"
echo "$APP"
