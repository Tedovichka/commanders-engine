#!/usr/bin/env bash
# The shell of the native client for Linux (WebKitGTK 4.1, libsoup 3), in a box with their headers, then its bundle for
# players (bundle-shell-linux.sh): build/shell-linux/commanders-online and build/shell-linux/CommandersOnline-linux.tar.gz.
# The kits are built in the distrobox commanders-linux-kit of the build machine: Ubuntu 22.04 (glibc 2.35, so the bundle runs on
# what is newer) with libwebkit2gtk-4.1-dev, libsoup-3.0-dev, cmake, ninja, patchelf. Its header-only parts are those of
# build-shell.sh, at the same versions. With an output path, the program is copied there.
#   native/kit/build-shell-linux.sh <tree> [<output>] [cores, 16-21] [jobs, 6]
set -euo pipefail
D="$(cd "$1" && pwd -P)"; OUT="${2:-}"; CPUS="${3:-16-21}"; JOBS="${4:-6}"
P=$HOME/buildroot/native/third_party
WEBVIEW_COMMIT=f244320
JSON_VERSION=3.11.3
JSON_SHA256=9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6
mkdir -p "$P"
if [ ! -d "$P/webview/.git" ]; then git clone -q https://github.com/webview/webview.git "$P/webview"; fi
git -C "$P/webview" checkout -q "$WEBVIEW_COMMIT"
if [ ! -f "$P/json-$JSON_VERSION/json.hpp" ]; then
	mkdir -p "$P/json-$JSON_VERSION"
	curl -sSL -o "$P/json-$JSON_VERSION/json.hpp" "https://github.com/nlohmann/json/releases/download/v$JSON_VERSION/json.hpp"
fi
echo "$JSON_SHA256  $P/json-$JSON_VERSION/json.hpp" | sha256sum -c --quiet
# The commit the shell is built from, for its self-update: as build-shell.sh has it.
if [ -z "${SHELL_COMMIT:-}" ]; then
	if [ -f "$D/.source" ]; then
		SHELL_COMMIT=$(. "$D/.source"; echo "$SOURCE_SHORT$([ "$SOURCE_DIRTY" = true ] && echo -dirty)")
	elif git -C "$D" rev-parse --git-dir > /dev/null 2>&1; then
		SHELL_COMMIT=$(git -C "$D" rev-parse HEAD | cut -c1-8)$(git -C "$D" diff --quiet HEAD || echo -dirty)
	fi
fi
cd "$D"
# A build of another box's compiler (its libstdc++, its glibc) starts again from nothing.
TOOLCHAIN="$(. /etc/os-release; echo "$ID $VERSION_ID") $(c++ --version | head -1)"
[ "$(cat build/shell-linux/.toolchain 2>/dev/null)" = "$TOOLCHAIN" ] || rm -rf build/shell-linux
mkdir -p build/shell-linux && echo "$TOOLCHAIN" > build/shell-linux/.toolchain
cmake -S native/shell -B build/shell-linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DWEBVIEW_DIR="$P/webview" -DJSON_DIR="$P/json-$JSON_VERSION" \
	-DSHELL_COMMIT="${SHELL_COMMIT:-}" > build-shell-linux-configure.log 2>&1 || { tail -30 build-shell-linux-configure.log; exit 1; }
taskset -c "$CPUS" nice -n 10 ninja -C build/shell-linux -j "$JOBS" > build-shell-linux.log 2>&1 || { grep -E "error|FAILED" -A3 build-shell-linux.log | head -60; exit 1; }
ls -la build/shell-linux/commanders-online
echo "the shell of commit ${SHELL_COMMIT:-(none: it never updates itself)}"
if [ -n "$OUT" ]; then
	mkdir -p "$(dirname "$OUT")" && cp build/shell-linux/commanders-online "$OUT"
fi
bash "$D/native/kit/bundle-shell-linux.sh" "$D"
