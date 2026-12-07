#!/usr/bin/env bash
# The native Windows engine of a tree for a kit, on the Linux build machine in the distrobox commanders-webbuild (cmake, ninja) with the
# llvm-mingw of <work folder>/toolchain: z_generals, i686, as build/kit of the Windows build, in <tree>/build/kit-native. With an
# output folder, the exe goes there as CommandersEngine.exe with files.json (native/make-engine-manifest.py), the layout
# that the shell downloads beside the engine page:
#   site/engine/<commit>/windows/CommandersEngine.exe
#   site/engine/<commit>/windows/libwebgpu_dawn.dll   the library of WebGPU of the engine's own device
#   site/engine/<commit>/windows/files.json   {"exe": "CommandersEngine.exe", "files": {"<name>": {"size": N, "sha256": "<64 hex>"}, ...}}
#   native/kit/build-native-engine.sh <tree> [<site/engine/<commit>/windows>] [cores, 16-21] [jobs, 6]
# The engine has its own device of Direct3D 8 on WebGPU beside d3d8.dll (docs/modern-render/PLAN.md, the native
# backend), over Dawn's library: native/kit/build-dawn.sh builds it once and keeps it, and the library goes beside
# the exe, where the engine loads it from when it draws through that device. The shell downloads every file of
# files.json into the folder of the engine.
set -euo pipefail
D="$(cd "$1" && pwd -P)"; OUT="${2:-}"; CPUS="${3:-16-21}"; JOBS="${4:-6}"
T=$HOME/work/toolchain; L=$T/llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64; K=$T/deps-web
export PATH="$L/bin:$PATH"
DAWN="$(bash "$D/native/kit/build-dawn.sh" "$CPUS" "$JOBS" | tail -1)"
[ -f "$DAWN/lib/libwebgpu_dawn.dll.a" ] && [ -f "$DAWN/bin/libwebgpu_dawn.dll" ] || { echo "no package of Dawn: native/kit/build-dawn.sh" >&2; exit 1; }
cd "$D"
if [ ! -f build/kit-native/build.ninja ]; then
	cmake -S . -B build/kit-native -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/cmake/toolchains/mingw-w64-i686.cmake -DCMAKE_BUILD_TYPE=Release \
	  "-DCMAKE_CXX_FLAGS=-D_INTEGRAL_MAX_BITS=64" "-DCMAKE_C_FLAGS=-D_INTEGRAL_MAX_BITS=64" -DRTS_BUILD_OPTION_RETAIL_COMPATIBLE_GAME=OFF \
	  -DRTS_BUILD_GENERALS=ON -DRTS_BUILD_ZEROHOUR=ON -DWIDL_EXECUTABLE=$L/bin/i686-w64-mingw32-widl \
	  -DFETCHCONTENT_SOURCE_DIR_DX8=$K/dx8-src -DFETCHCONTENT_SOURCE_DIR_GAMEMATH=$K/gamemath-src -DFETCHCONTENT_SOURCE_DIR_GAMESPY=$K/gamespy-src \
	  -DFETCHCONTENT_SOURCE_DIR_REACTOS_ATL=$K/reactos_atl-src -DFETCHCONTENT_SOURCE_DIR_STB=$K/stb-src -DFETCHCONTENT_SOURCE_DIR_LZHL=$K/lzhl-src \
	  -DCOMMANDERS_DAWN_DIR="$DAWN" \
	  > build-native-configure.log 2>&1 || { tail -30 build-native-configure.log; exit 1; }
elif ! grep -q "^COMMANDERS_DAWN_DIR:[A-Z]*=$DAWN\$" build/kit-native/CMakeCache.txt; then
	# A build tree of before the engine's device, or of another package of Dawn.
	cmake -DCOMMANDERS_DAWN_DIR="$DAWN" build/kit-native > build-native-configure.log 2>&1 || { tail -30 build-native-configure.log; exit 1; }
fi
taskset -c "$CPUS" nice -n 10 ninja -C build/kit-native -j "$JOBS" z_generals > build-native-engine.log 2>&1 \
	|| { grep -E "error|FAILED" build-native-engine.log | head -30; exit 1; }
EXE="$D/build/kit-native/GeneralsMD/generalszh.exe"
ls -la "$EXE"
if [ -n "$OUT" ]; then
	mkdir -p "$OUT"
	cp -f "$DAWN/bin/libwebgpu_dawn.dll" "$OUT/libwebgpu_dawn.dll"
	python3 -I "$D/native/make-engine-manifest.py" "$EXE" "$OUT"
fi
