#!/usr/bin/env bash
# Dawn's library of WebGPU for the native Windows engine (i686, llvm-mingw), which the engine's own device draws through
# (docs/modern-render/PLAN.md, the native backend). Built once at a pinned commit of Dawn, on the Linux build machine in the
# distrobox commanders-webbuild, and kept as a package beside the shell's third-party sources:
#   <build work folder>/native/third_party/dawn-<commit>-i686-r<recipe>/
#     include/                   webgpu/webgpu.h and what it includes
#     lib/libwebgpu_dawn.dll.a   the import library, which the engine links
#     bin/libwebgpu_dawn.dll     the library, stripped, its C++ runtime inside: it goes beside the engine
#     PACKAGE.txt                the commit, the tools, the options, the sizes and sha256
#   native/kit/build-dawn.sh [cores, 16-21] [jobs, 6]      its last line is the folder of the package
# A package that is there is not built again: every engine of a kit then has the same library, byte for byte. The
# build is a shallow clone of the tag (540 MB), Dawn's own script for its dependencies (1.3 GB in all), the changes of
# native/kit/dawn, CMake and Ninja (about 1000 steps); the sources and the build tree do not stay (DAWN_KEEP=1 keeps
# them). DAWN_RECIPE counts the changes of this recipe: a new number is a new package.
#
# What the build needs besides the options below (found on 16 Nov 2026, Dawn chromium/8166, llvm-mingw 20261020):
# - native/kit/dawn/mingw-stubs on the include path: Windows.h (mingw-w64 has windows.h) and DXProgrammableCapture.h
#   (mingw-w64 has none);
# - native/kit/dawn/mingw-i686.diff: four small changes of the sources, 12 lines, for headers of mingw-w64 and one
#   construct that only MSVC takes.
# The options, and why:
# - DAWN_BUILD_MONOLITHIC_LIBRARY=SHARED: one DLL with the C interface of webgpu.h;
# - DAWN_USE_WINDOWS_UI=OFF: mingw-w64 has no windows.ui.xaml.media.dxinterop.h;
# - Vulkan, D3D12, D3D11 and Null: Vulkan is what the engine asks for under Wine and Proton; the others are Dawn's
#   choices on Windows;
# - DAWN_FORCE_SYSTEM_COMPONENT_LOAD=ON: vulkan-1.dll, d3d12.dll, dxgi.dll and d3dcompiler_47.dll come from the
#   system's folder. Without it Dawn looks for vulkan-1.dll beside itself and beside the exe only, and finds none;
# - _WIN32_WINNT=0x0A00: CompareObjectHandles of handleapi.h (the default of llvm-mingw is 0x0601);
# - CMAKE_SHARED_LINKER_FLAGS=-static: libc++, libunwind and winpthreads inside the DLL, which then imports only DLLs
#   of the system;
# - -ffile-prefix-map: Dawn names its source files in its messages (1200 of them); they say dawn/... and not the
#   folder of the machine that built it, with the name of its user.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd -P)"
CPUS="${1:-16-21}"; JOBS="${2:-6}"
T=$HOME/work/toolchain; L=$T/llvm-mingw-20261020-ucrt-ubuntu-22.04-x86_64
P=$HOME/buildroot/native/third_party
DAWN_TAG=chromium/8166
DAWN_COMMIT=922930e3193753e58591f14a96ab116e5d630964
DAWN_RECIPE=2
PKG="$P/dawn-${DAWN_COMMIT:0:8}-i686-r$DAWN_RECIPE"
mkdir -p "$P"
# One build at a time: a second caller waits and then finds the package.
exec 6> "$P/.dawn.lock"
flock -w 7200 6 || { echo "the lock of the build of Dawn was held for two hours" >&2; exit 1; }
if [ -f "$PKG/PACKAGE.txt" ]; then
	echo "$PKG"
	exit 0
fi
W="$P/dawn-${DAWN_COMMIT:0:8}-work"
LOG="$P/dawn-${DAWN_COMMIT:0:8}-i686-r$DAWN_RECIPE.log"
echo "building Dawn $DAWN_TAG for i686 into $PKG (its output in $LOG)" >&2
# In a shell of its own, where a step that fails ends the build.
set +e
(
	set -e
	START=$(date +%s)
	if [ "$(git -C "$W/src" rev-parse HEAD 2>/dev/null)" != "$DAWN_COMMIT" ]; then
		rm -rf "$W"
		mkdir -p "$W"
		git clone -q --depth 1 --branch "$DAWN_TAG" https://dawn.googlesource.com/dawn "$W/src"
		[ "$(git -C "$W/src" rev-parse HEAD)" = "$DAWN_COMMIT" ] \
			|| { echo "the tag $DAWN_TAG is $(git -C "$W/src" rev-parse HEAD) now, not $DAWN_COMMIT"; exit 1; }
		(cd "$W/src" && python3 -I tools/fetch_dawn_dependencies.py --shallow)
	fi
	# The changes, onto the sources as the commit has them: sources kept from a run before (DAWN_KEEP, or a build
	# that failed) may have the changes of another recipe.
	git -C "$W/src" checkout -q -- .
	git -C "$W/src" apply "$HERE/dawn/mingw-i686.diff"
	echo "the sources: $(( $(date +%s) - START )) s"
	export PATH="$L/bin:$PATH"
	export CPLUS_INCLUDE_PATH="$HERE/dawn/mingw-stubs"
	OPTIONS=(-DCMAKE_BUILD_TYPE=Release
		-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=X86
		-DCMAKE_C_COMPILER="$L/bin/i686-w64-mingw32-clang" -DCMAKE_CXX_COMPILER="$L/bin/i686-w64-mingw32-clang++"
		-DCMAKE_RC_COMPILER="$L/bin/i686-w64-mingw32-windres"
		-DCMAKE_FIND_ROOT_PATH="$L/i686-w64-mingw32" -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER
		-DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY
		-DDAWN_BUILD_MONOLITHIC_LIBRARY=SHARED -DDAWN_ENABLE_INSTALL=OFF -DDAWN_FETCH_DEPENDENCIES=OFF
		-DDAWN_BUILD_SAMPLES=OFF -DDAWN_BUILD_TESTS=OFF -DDAWN_BUILD_BENCHMARKS=OFF -DDAWN_BUILD_PROTOBUF=OFF
		-DDAWN_USE_GLFW=OFF -DDAWN_USE_WINDOWS_UI=OFF
		-DTINT_BUILD_TESTS=OFF -DTINT_BUILD_CMD_TOOLS=OFF -DTINT_BUILD_IR_BINARY=OFF
		-DDAWN_ENABLE_VULKAN=ON -DDAWN_ENABLE_D3D12=ON -DDAWN_ENABLE_D3D11=ON -DDAWN_ENABLE_NULL=ON
		-DDAWN_FORCE_SYSTEM_COMPONENT_LOAD=ON
		"-DCMAKE_C_FLAGS=-D_WIN32_WINNT=0x0A00 -ffile-prefix-map=$W/src=dawn -ffile-prefix-map=$W/build=dawn-build"
		"-DCMAKE_CXX_FLAGS=-D_WIN32_WINNT=0x0A00 -ffile-prefix-map=$W/src=dawn -ffile-prefix-map=$W/build=dawn-build"
		-DCMAKE_SHARED_LINKER_FLAGS=-static)
	cmake -S "$W/src" -B "$W/build" -G Ninja "${OPTIONS[@]}"
	taskset -c "$CPUS" nice -n 10 ninja -C "$W/build" -j "$JOBS" webgpu_dawn
	echo "the build: $(( $(date +%s) - START )) s from the start"
	rm -rf "$PKG.new"
	mkdir -p "$PKG.new/include" "$PKG.new/lib" "$PKG.new/bin"
	# webgpu/webgpu.h of the sources includes dawn/webgpu.h, which the build generates.
	for part in webgpu dawn; do
		mkdir -p "$PKG.new/include/$part"
		[ -d "$W/src/include/$part" ] && cp -R "$W/src/include/$part/." "$PKG.new/include/$part/"
		[ -d "$W/build/gen/include/$part" ] && cp -R "$W/build/gen/include/$part/." "$PKG.new/include/$part/"
	done
	cp "$W/build/src/dawn/native/libwebgpu_dawn.dll.a" "$PKG.new/lib/"
	llvm-strip -o "$PKG.new/bin/libwebgpu_dawn.dll" "$W/build/libwebgpu_dawn.dll"
	{
		echo "Dawn $DAWN_TAG, commit $DAWN_COMMIT, for 32-bit Windows; recipe $DAWN_RECIPE of native/kit/build-dawn.sh"
		echo "built $(date '+%Y-%m-%d %H:%M:%S %z') on $(hostname) by $(i686-w64-mingw32-clang --version | head -1), $(cmake --version | head -1), ninja $(ninja --version)"
		echo "options: ${OPTIONS[*]}"
		echo "changes: $(sha256sum "$HERE/dawn/mingw-i686.diff" | cut -c1-16) mingw-i686.diff, $(cat "$HERE"/dawn/mingw-stubs/*.h | sha256sum | cut -c1-16) mingw-stubs"
		(cd "$PKG.new" && for f in bin/libwebgpu_dawn.dll lib/libwebgpu_dawn.dll.a; do echo "$f: $(stat -c %s "$f") bytes, sha256 $(sha256sum "$f" | cut -d' ' -f1)"; done)
	} > "$PKG.new/PACKAGE.txt"
	mv "$PKG.new" "$PKG"
	[ "${DAWN_KEEP:-0}" = 1 ] || rm -rf "$W"
	cat "$PKG/PACKAGE.txt"
) > "$LOG" 2>&1
status=$?
set -e
if [ "$status" != 0 ] || [ ! -f "$PKG/PACKAGE.txt" ]; then
	tail -40 "$LOG" >&2
	echo "Dawn did not build: $LOG" >&2
	exit 1
fi
echo "$PKG"
