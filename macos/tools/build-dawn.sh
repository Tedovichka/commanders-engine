#!/usr/bin/env bash
# Dawn, the native WebGPU of the engine's own device (web/device), built for macOS arm64 with its Metal backend as one
# library, libwebgpu_dawn.dylib, which goes into the app (docs/macos/PLAN.md). The same commit as the library of the
# Windows engine (docs/modern-render/PLAN.md): the branch chromium/8166, 922930e3.
#   macos/tools/build-dawn.sh [fetch]
# The tree is ~/work/toolchain/dawn (DAWN_DIR): src, the checkout with its dependencies (fetch makes it), and
# build-macos-arm64. Through the ~/work path: the real path of that folder has a space and an ampersand.
# The user works on this Mac: the lowest priority and four jobs (DAWN_JOBS).
set -euo pipefail
T="$HOME/work/toolchain"
DAWN="${DAWN_DIR:-$T/dawn}"
PYTHON="$T/python312/bin/python3"
export PATH="$T/cmake-4.4.5-macos-universal/CMake.app/Contents/bin:$T/ninja:$PATH"
if [ "${1:-}" = fetch ]; then
	mkdir -p "$DAWN"
	[ -d "$DAWN/src/.git" ] || git clone --depth 1 --branch chromium/8166 https://dawn.googlesource.com/dawn "$DAWN/src"
	(cd "$DAWN/src" && "$PYTHON" -I tools/fetch_dawn_dependencies.py --shallow)
fi
[ -f "$DAWN/src/CMakeLists.txt" ] || { echo "no Dawn in $DAWN/src: $0 fetch" >&2; exit 2; }
BUILD="$DAWN/build-macos-arm64"
# Dawn names its source files in its messages: they say dawn/... and not the folders of the Mac that built it, as the
# library of the kits does (native/kit/build-dawn.sh). The app goes to the players.
PLAIN="-ffile-prefix-map=$DAWN/src=dawn -ffile-prefix-map=$BUILD=dawn-build"
cmake -S "$DAWN/src" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
	"-DCMAKE_C_FLAGS=$PLAIN" "-DCMAKE_CXX_FLAGS=$PLAIN" "-DCMAKE_OBJC_FLAGS=$PLAIN" "-DCMAKE_OBJCXX_FLAGS=$PLAIN" \
	-DPython3_EXECUTABLE="$PYTHON" \
	-DDAWN_BUILD_MONOLITHIC_LIBRARY=SHARED -DDAWN_ENABLE_INSTALL=ON -DDAWN_FETCH_DEPENDENCIES=OFF \
	-DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_BENCHMARKS=OFF -DDAWN_BUILD_PROTOBUF=OFF \
	-DDAWN_USE_GLFW=OFF -DDAWN_ENABLE_METAL=ON -DDAWN_ENABLE_NULL=ON -DDAWN_ENABLE_VULKAN=OFF \
	-DDAWN_ENABLE_DESKTOP_GL=OFF -DDAWN_ENABLE_OPENGLES=OFF -DDAWN_ENABLE_SWIFTSHADER=OFF \
	-DTINT_BUILD_TESTS=OFF -DTINT_BUILD_CMD_TOOLS=OFF -DTINT_BUILD_IR_BINARY=OFF
nice -n 19 ninja -C "$BUILD" -j "${DAWN_JOBS:-4}" webgpu_dawn
ls -l "$BUILD"/src/dawn/native/libwebgpu_dawn*.dylib
# The probe of the library, headless: a triangle into a texture through Metal, read back and checked.
HERE="$(cd "$(dirname "$0")" && pwd -P)"
xcrun clang++ -std=c++17 -O2 -arch arm64 -I"$BUILD/gen/include" -I"$DAWN/src/include" "$HERE/dawn-probe.cpp" \
	"$BUILD/src/dawn/native/libwebgpu_dawn.dylib" -Wl,-rpath,"$BUILD/src/dawn/native" -o "$BUILD/dawn-probe"
"$BUILD/dawn-probe"
