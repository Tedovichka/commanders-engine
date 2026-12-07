#!/usr/bin/env bash
# The shell of the native client of a tree for a kit (Windows x64, llvm-mingw), on the Linux build machine in the
# distrobox commanders-webbuild: its third-party headers fetched once at their pinned versions into <build work folder>/native/third_party,
# the build in <tree>/build/shell. With an output path, the exe is copied there (as site/download/CommandersOnline.exe).
#   native/kit/build-shell.sh <tree> [<output exe>] [cores, 16-21] [jobs, 6]
# build/shell has CommandersOnline.exe, the site's, stripped; CommandersOnline.exe.debug, its symbols; and
# CommandersOnline-test.exe, the suite's, which alone takes --screenshot and --test-script (native/shell/CMakeLists.txt).
set -euo pipefail
D="$(cd "$1" && pwd -P)"; OUT="${2:-}"; CPUS="${3:-16-21}"; JOBS="${4:-6}"
T=$HOME/work/toolchain; L=$T/llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64
P=$HOME/buildroot/native/third_party
WEBVIEW_COMMIT=f244320
WEBVIEW2_VERSION=1.0.4314.35
JSON_VERSION=3.11.3
JSON_SHA256=9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6
export PATH="$L/bin:$PATH"
mkdir -p "$P"
if [ ! -d "$P/webview/.git" ]; then git clone -q https://github.com/webview/webview.git "$P/webview"; fi
git -C "$P/webview" checkout -q "$WEBVIEW_COMMIT" 2>/dev/null || { git -C "$P/webview" fetch -q --unshallow 2>/dev/null || git -C "$P/webview" fetch -q; git -C "$P/webview" checkout -q "$WEBVIEW_COMMIT"; }
if [ ! -f "$P/webview2-$WEBVIEW2_VERSION/build/native/include/WebView2.h" ]; then
	curl -sSL -o "$P/webview2-$WEBVIEW2_VERSION.zip" "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$WEBVIEW2_VERSION"
	mkdir -p "$P/webview2-$WEBVIEW2_VERSION" && (cd "$P/webview2-$WEBVIEW2_VERSION" && unzip -qo "../webview2-$WEBVIEW2_VERSION.zip")
fi
if [ ! -f "$P/json-$JSON_VERSION/json.hpp" ]; then
	mkdir -p "$P/json-$JSON_VERSION"
	curl -sSL -o "$P/json-$JSON_VERSION/json.hpp" "https://github.com/nlohmann/json/releases/download/v$JSON_VERSION/json.hpp"
fi
echo "$JSON_SHA256  $P/json-$JSON_VERSION/json.hpp" | sha256sum -c --quiet
# The commit the shell is built from, which it compares with its site's version to update itself (src/SelfUpdate.h):
# SHELL_COMMIT when given, else the tree's .source (sync_tree of build-all and of the kits), else git; 8 hex digits as
# the kits name it, and <commit>-dirty for uncommitted changes, a build that never updates itself.
if [ -z "${SHELL_COMMIT:-}" ]; then
	if [ -f "$D/.source" ]; then
		SHELL_COMMIT=$(. "$D/.source"; echo "$SOURCE_SHORT$([ "$SOURCE_DIRTY" = true ] && echo -dirty)")
	elif git -C "$D" rev-parse --git-dir > /dev/null 2>&1; then
		SHELL_COMMIT=$(git -C "$D" rev-parse HEAD | cut -c1-8)$(git -C "$D" diff --quiet HEAD || echo -dirty)
	fi
fi
cd "$D"
cmake -S native/shell -B build/shell -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/native/shell/cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release \
	-DWEBVIEW_DIR="$P/webview" -DWEBVIEW2_DIR="$P/webview2-$WEBVIEW2_VERSION" -DJSON_DIR="$P/json-$JSON_VERSION" -DSHELL_COMMIT="${SHELL_COMMIT:-}" \
	> build-shell-configure.log 2>&1 || { tail -30 build-shell-configure.log; exit 1; }
taskset -c "$CPUS" nice -n 10 ninja -C build/shell -j "$JOBS" > build-shell.log 2>&1 || { grep -E "error|FAILED" -A3 build-shell.log | head -60; exit 1; }
ls -la build/shell/CommandersOnline.exe build/shell/CommandersOnline.exe.debug build/shell/CommandersOnline-test.exe
echo "the shell of commit ${SHELL_COMMIT:-(none: it never updates itself)}"
if [ -n "$OUT" ]; then
	mkdir -p "$(dirname "$OUT")" && cp build/shell/CommandersOnline.exe "$OUT"
fi
