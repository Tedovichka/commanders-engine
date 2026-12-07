#!/bin/bash
# Builds the browser port in build/web with Emscripten (see docs/web-port/PLAN.md):
#   web/build.sh [ninja targets]      BUILD_TYPE=Debug for -O1 -g
#   WEB_BUILD=build/web-log WEB_CMAKE_ARGS=-DWEB_DEBUG_LOGGING=ON web/build.sh    the log of the engine on the page
# The page with the engine is then build/web/page, which web/serve.py serves.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(dirname "$HERE")"
# Emscripten 6.0.13: its port emdawnwebgpu (webgpu.h of Dawn v20260423) is what the device on WebGPU is
# written against. The toolchain of the work folder ($T) when it is there; elsewhere, as on the build machine, the
# emsdk that EMSDK names (or one already in the environment), and cmake (3.25 or later) and ninja of the PATH.
T="$HOME/work/toolchain"
export EMSDK_QUIET=1
# Each tool of that toolchain only where it is there.
if [ -x "$T/python312/bin/python3" ]; then
	export EMSDK_PYTHON="$T/python312/bin/python3"
fi
EMSDK_DIR="${EMSDK:-$T/emsdk}"
if [ -f "$EMSDK_DIR/emsdk_env.sh" ]; then
	source "$EMSDK_DIR/emsdk_env.sh" > /dev/null
fi
for tools in "$T/cmake-4.4.5-macos-universal/CMake.app/Contents/bin" "$T/ninja"; do
	if [ -d "$tools" ]; then
		PATH="$tools:$PATH"
	fi
done
export PATH
case "$(emcc --version 2>/dev/null | head -1)" in
	*" 6.0.13 "*) ;;
	*) echo "web/build.sh: Emscripten 6.0.13 is needed (emcc: $(emcc --version 2>/dev/null | head -1))" >&2; exit 1 ;;
esac
# The sources that the build of the game fetches (dx8-src, gamemath-src, lzhl-src, stb-src, gamespy-src).
DEPS="${DEPS_DIR:-$HOME/work/GeneralsGameCode/build/llvm-mingw-i686-kit/_deps}"
BUILD="$ROOT/${WEB_BUILD:-build/web}"
if [ ! -f "$BUILD/build.ninja" ]; then
	emcmake cmake -S "$HERE" -B "$BUILD" -G Ninja -DDEPS_DIR="$DEPS" -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}" ${WEB_CMAKE_ARGS:-}
fi
# The commit of the tree, for the log, the reports and the benchmarks (web/build-info.sh): the engine links
# again only when it changed.
"$HERE/build-info.sh" > "$BUILD/build-info.new"
if cmp -s "$BUILD/build-info.new" "$BUILD/build-info.txt"; then
	rm "$BUILD/build-info.new"
else
	mv "$BUILD/build-info.new" "$BUILD/build-info.txt"
	echo "The commit of the build: $(grep -E '^(short|branch|date|dirty)=' "$BUILD/build-info.txt" | tr '\n' ' ')"
fi
ninja -C "$BUILD" "$@"
