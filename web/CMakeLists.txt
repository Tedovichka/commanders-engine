# Zero Hour in the browser: the engine compiled to WebAssembly with Emscripten, see docs/web-port/PLAN.md.
# A project of its own beside the build of the game, which it leaves as it is. As linux-server/ of
# feature/linux-server, it takes the lists of sources from the CMakeLists.txt of the game, and the
# Windows headers from compat/.
#   web/build.sh      (emcmake cmake -S web -B build/web -G Ninja -DDEPS_DIR=<...>; ninja -C build/web)
cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

project(commanders_web C CXX)

if(NOT EMSCRIPTEN)
	message(FATAL_ERROR "The browser port builds with Emscripten: emcmake cmake -S web -B build/web")
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(DEPS_DIR "" CACHE PATH "The sources that the build of the game fetches: dx8-src, gamemath-src, lzhl-src, stb-src")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# wasm32 has the sizes of Win32: int, long and pointers of 32 bits. The floating point of the Windows
# build: no fused operations. wchar_t of two bytes, as on Windows: the strings of the game and of its
# files are UTF-16. The game throws C++ exceptions, as when it parses its INI files: the exceptions of
# WebAssembly itself.
set(WEB_FLAGS -ffp-contract=off -fno-strict-aliasing -fshort-wchar -fno-delete-null-pointer-checks
	-fwasm-exceptions -sUSE_ZLIB=1 -w)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	list(APPEND WEB_FLAGS -O1 -g)
else()
	list(APPEND WEB_FLAGS -O2 -g1)
endif()
add_compile_options(${WEB_FLAGS})
# TheSuperHackers @tweak tedovichka 21/12/2026 __FILE__ names a source file by its path in the tree, as in the build of the
# game (cmake/compilers.cmake). This project of its own names its sources by their absolute paths: the engine that the site gives out
# kept the folders of the build machine in its strings, where the random values of the game name their file.
get_filename_component(ROOT_ABSOLUTE "${ROOT}" ABSOLUTE)
add_compile_options("-fmacro-prefix-map=${ROOT_ABSOLUTE}/=")
# TheSuperHackers @performance tedovichka 10/11/2026 WEB_THREADS: the engine with threads (the pthreads of Emscripten,
# its memory a SharedArrayBuffer), commanders-mt.js and .wasm beside commanders.js, a build of its own (build/web-mt):
# every object of it has the atomics. A page isolated from other origins (COOP and COEP, the lobby's) loads it, and
# the hierarchies of the animated objects go on the threads of RTS3DScene's pool, as in the native engine. The pool of
# workers, loaded before main(): the render thread of the device (dx8threaded.cpp), whose worker gets the canvas as a
# message and so must be loaded when it starts, and the three of the hierarchies, and one more.
option(WEB_THREADS "The engine with threads (commanders-mt)" OFF)
if(WEB_THREADS)
	add_compile_options(-pthread)
	add_link_options(-pthread -sPTHREAD_POOL_SIZE=5)
endif()
# The log of the engine (DEBUG_LOG) on the page, for its errors: a build of its own.
option(WEB_DEBUG_LOGGING "Write the log of the engine to the page" OFF)
if(WEB_DEBUG_LOGGING)
	add_compile_definitions(DEBUG_LOGGING=1)
endif()

add_compile_definitions(
	RTS_ZEROHOUR=1 RTS_RELEASE NDEBUG RTS_WEB=1 RTS_HAS_AUTHORITATIVE_SERVER
	RETAIL_COMPATIBLE_CRC=0 RETAIL_COMPATIBLE_XFER_SAVE=0 RETAIL_COMPATIBLE_PATHFINDING=0
	RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION=0 RETAIL_COMPATIBLE_AIGROUP=0 RETAIL_COMPATIBLE_DATA=0
	RETAIL_COMPATIBLE_NETWORKING=0 RETAIL_COMPATIBLE_CIRCLE_FILL_ALGORITHM=0
	DISABLE_MEMORYPOOL_CHECKPOINTING=1 DISABLE_MEMORYPOOL_STACKTRACE=1 _USE_MATH_DEFINES
	# The code that the engine has for Unix; musl has strlcpy and strlcat of its own.
	_UNIX HAVE_STRLCPY HAVE_STRLCAT
	"__int64=long long" "_int64=long long"
)

# GameSpy, whose services the menus of online games reach: they find no network in a browser. Before the
# include folders of the engine, whose md5.h is another.
set(GS_OPENSSL OFF CACHE BOOL "" FORCE)
set(GS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GAMESPY_SERVER_NAME "server.cnc-online.net")
add_subdirectory(${DEPS_DIR}/gamespy-src ${CMAKE_CURRENT_BINARY_DIR}/gamespy EXCLUDE_FROM_ALL)
# The SDK knows the systems of its time; Emscripten has the C library and the sockets of its Linux.
target_compile_definitions(gsinterface INTERFACE __linux__=1)

# The Windows headers of the engine resolve to compat/, before anything else.
include_directories(BEFORE ${CMAKE_CURRENT_SOURCE_DIR}/compat)
include_directories(
	${ROOT}/GeneralsMD/Code/GameEngine/Include
	${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas
	${ROOT}/Core/GameEngine/Include
	${ROOT}/Core/Libraries/Source/Lib/Include
	${ROOT}/Core/Libraries/Source/Lib/Include/Precompiled
	${ROOT}/Core/Libraries/Source/Compression
	${ROOT}/Core/Libraries/Source/NetAuthority
	${ROOT}/Core/Libraries/Source/WWVegas
	${ROOT}/Core/Libraries/Source/WWVegas/WWLib
	${ROOT}/Core/Libraries/Source/WWVegas/WWMath
	${ROOT}/Core/Libraries/Source/WWVegas/WWDebug
	${ROOT}/Core/Libraries/Source/profile/Include
	${ROOT}/Dependencies/Precompiled
	${ROOT}/Dependencies/Utility
	# The loaders of Bink and Miles, which find no DLL in the browser: no videos, and the sound of device/.
	${ROOT}/Dependencies/Bink
	${ROOT}/Dependencies/Miles
	${ROOT}/Dependencies/Miles/mss
	${ROOT}/resources/gitinfo
	${DEPS_DIR}/gamemath-src/include
	${DEPS_DIR}/lzhl-src
	${DEPS_DIR}/lzhl-src/CompLibHeader
	${DEPS_DIR}/stb-src
	${DEPS_DIR}/gamespy-src/include
	# The types of DirectX 8, which device/ implements on WebGL2.
	${DEPS_DIR}/dx8-src
)

# The .cpp and .c files of the list NAME in the CMakeLists.txt of DIR, without those commented out.
function(sources_of OUT DIR NAME)
	# A list that changes, as a merge that adds a file to it, configures the build again.
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${DIR}/CMakeLists.txt)
	file(READ ${DIR}/CMakeLists.txt TEXT)
	string(FIND "${TEXT}" "set(${NAME}" START)
	if(START EQUAL -1)
		message(FATAL_ERROR "No list ${NAME} in ${DIR}/CMakeLists.txt")
	endif()
	string(SUBSTRING "${TEXT}" ${START} -1 TEXT)
	string(FIND "${TEXT}" ")" END)
	string(SUBSTRING "${TEXT}" 0 ${END} TEXT)
	string(REPLACE "\n" ";" LINES "${TEXT}")
	set(FILES)
	foreach(LINE ${LINES})
		string(STRIP "${LINE}" LINE)
		if(LINE MATCHES "^[^#].*\\.(cpp|c)$")
			list(APPEND FILES ${DIR}/${LINE})
		endif()
	endforeach()
	set(${OUT} ${FILES} PARENT_SCOPE)
endfunction()

sources_of(CORE_ENGINE ${ROOT}/Core/GameEngine GAMEENGINE_SRC)
sources_of(ZH_ENGINE ${ROOT}/GeneralsMD/Code/GameEngine GAMEENGINE_SRC)
# What a browser cannot have: the web browser of the shell (ActiveX), the input methods of Windows, the
# processes of the replay workers. The networks stay compiled, GameSpy with its SDK, and find no
# network in a browser: a later step plays over the WebSocket tunnel of the lobby.
set(NOT_FOR_WEB "GameNetwork/WOLBrowser/|INI/INIWebpageURL|GUI/IMEManager|Common/WorkerProcess")
list(FILTER CORE_ENGINE EXCLUDE REGEX "${NOT_FOR_WEB}")
list(FILTER ZH_ENGINE EXCLUDE REGEX "${NOT_FOR_WEB}")
sources_of(WWLIB ${ROOT}/Core/Libraries/Source/WWVegas/WWLib WWLIB_SRC)
sources_of(WWMATH ${ROOT}/Core/Libraries/Source/WWVegas/WWMath WWMATH_SRC)
sources_of(WWDEBUG ${ROOT}/Core/Libraries/Source/WWVegas/WWDebug WWDEBUG_SRC)
sources_of(COMPRESSION ${ROOT}/Core/Libraries/Source/Compression COMPRESSION_SRC)
# The protocol of the authoritative servers gains files of its own: a build that exists sees them too.
file(GLOB NETAUTHORITY CONFIGURE_DEPENDS ${ROOT}/Core/Libraries/Source/NetAuthority/*.cpp)
sources_of(WWDOWNLOAD ${ROOT}/Core/Libraries/Source/WWVegas/WWDownload WWDOWNLOAD_SRC)

add_library(web_engine OBJECT ${CORE_ENGINE} ${ZH_ENGINE})
target_include_directories(web_engine PRIVATE
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled)
target_precompile_headers(web_engine PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
target_link_libraries(web_engine PRIVATE gamespy::gamespy)
# The tunnel of the lobby, which the authoritative client takes in place of UDP.
target_include_directories(web_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/device)

add_library(web_wwlib OBJECT ${WWLIB} ${WWMATH} ${WWDEBUG} ${WWDOWNLOAD})
# NetAuthority stands on its own, as in the game, without the headers of the engine.
add_library(web_netauthority OBJECT ${NETAUTHORITY})
target_precompile_headers(web_wwlib PRIVATE [["Precompiled/BasePrecomp.h"]])
# WWDownload takes the types of Windows for granted, as the Windows build has them from windows.h.
target_compile_options(web_wwlib PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/windows.h)

# With the base library of the engine: its crash handler and its trigonometry.
add_library(web_support OBJECT ${COMPRESSION} compat/win32_compat.cpp compat/win32_web.cpp compat/gdi_web.cpp compat/wchar16.cpp
	${ROOT}/Core/Libraries/Source/Lib/Debug.cpp ${ROOT}/Core/Libraries/Source/Lib/Trig.cpp)
target_precompile_headers(web_support PRIVATE [["Precompiled/BasePrecomp.h"]])
set_source_files_properties(compat/wchar16.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# The libraries that the build of the game fetches, from DEPS_DIR: the math of the simulation and
# the compression of LZHL. zlib is the port of Emscripten (-sUSE_ZLIB), without the prefix Z_PREFIX.
set(GM_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${DEPS_DIR}/gamemath-src ${CMAKE_CURRENT_BINARY_DIR}/gamemath EXCLUDE_FROM_ALL)
# WebAssembly has no exceptions of the floating point: its fenv.h has no flags, which gamemath only
# raises and tests around its roundings.
target_compile_definitions(gamemath PRIVATE FE_INVALID=0 FE_INEXACT=0 FE_UNDERFLOW=0 FE_OVERFLOW=0 FE_DIVBYZERO=0)
set(LZHL_DIR ${DEPS_DIR}/lzhl-src/CompLibHeader)
add_library(web_libs OBJECT ${LZHL_DIR}/Huff.cpp ${LZHL_DIR}/Lz.cpp ${LZHL_DIR}/Lzhl.cpp
	${ROOT}/Dependencies/Bink/BinkLoader.cpp ${ROOT}/Dependencies/Miles/MilesLoader.cpp)

# The commit of the build: web/build.sh writes the lines of web/build-info.sh into build-info.txt of the build
# when they change, and gitinfo.cpp is made again of them then.
set(BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/build-info.txt)
if(NOT EXISTS ${BUILD_INFO})
	file(WRITE ${BUILD_INFO} "")
endif()
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	COMMAND ${CMAKE_COMMAND} -DIN=${ROOT}/resources/gitinfo/gitinfo.cpp.in -DINFO=${BUILD_INFO}
		-DOUT=${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp -P ${CMAKE_CURRENT_SOURCE_DIR}/gitinfo.cmake
	DEPENDS ${BUILD_INFO} ${ROOT}/resources/gitinfo/gitinfo.cpp.in ${CMAKE_CURRENT_SOURCE_DIR}/gitinfo.cmake
	COMMENT "The commit of the build")

# The device: WW3D2 and the W3D side of the device, drawing through device/ on WebGL2. What a
# browser cannot have of it: the web browser of the shell, the capture of frames and the screenshots
# of a thread, the sounds of WWAudio, Miles and DirectInput. The mouse of Windows stays, fed by
# device/WebInput.cpp, and Bink, which finds no DLL.
sources_of(CORE_WW3D2 ${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(ZH_WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(CORE_DEVICE ${ROOT}/Core/GameEngineDevice GAMEENGINEDEVICE_SRC)
sources_of(ZH_DEVICE ${ROOT}/GeneralsMD/Code/GameEngineDevice GAMEENGINEDEVICE_SRC)
list(FILTER CORE_DEVICE INCLUDE REGEX "W3DDevice|StdDevice|Win32Device/GameClient/Win32Mouse|VideoDevice/Bink")
list(FILTER ZH_DEVICE INCLUDE REGEX "W3DDevice|StdDevice")
set(NOT_FOR_WEB_DEVICE "W3DWebBrowser|dx8webbrowser|FramGrab|W3DScreenshot|W3DProfilerFrameCapture|soundrobj|animatedsoundmgr")
foreach(LIST CORE_WW3D2 ZH_WW3D2 CORE_DEVICE ZH_DEVICE)
	list(FILTER ${LIST} EXCLUDE REGEX "${NOT_FOR_WEB_DEVICE}")
endforeach()
# The local file system of the standard library, which the device lists for other compilers than VC6.
list(APPEND CORE_DEVICE ${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFile.cpp
	${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFileSystem.cpp)
list(REMOVE_DUPLICATES CORE_DEVICE)
add_library(web_w3d OBJECT ${CORE_WW3D2} ${ZH_WW3D2} ${CORE_DEVICE} ${ZH_DEVICE})
target_include_directories(web_w3d PRIVATE
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main ${DEPS_DIR}/dx8-src/extra)
target_precompile_headers(web_w3d PRIVATE [["Precompiled/BasePrecomp.h"]])
# Its headers take the types of Windows for granted, as the Windows build has them from windows.h in
# every file.
target_compile_options(web_w3d PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/win32_compat.h)

# The parts of the browser: the engine of the game with its subsystems for the web, the D3D8 device on
# WebGL2, the input, the fonts, the files of the page.
file(GLOB WEB_DEVICE CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/device/*.cpp)
add_executable(commanders ${WEB_DEVICE} ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	$<TARGET_OBJECTS:web_engine> $<TARGET_OBJECTS:web_wwlib> $<TARGET_OBJECTS:web_support>
	$<TARGET_OBJECTS:web_w3d> $<TARGET_OBJECTS:web_libs> $<TARGET_OBJECTS:web_netauthority>)
target_include_directories(commanders PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/device
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main)
# webgpu.h for the device on WebGPU, from the port of Emscripten (Dawn's emdawnwebgpu).
target_compile_options(commanders PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/win32_compat.h --use-port=emdawnwebgpu)
target_precompile_headers(commanders PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(commanders PRIVATE gamemath gamespy::gamespy)
set_target_properties(commanders PROPERTIES SUFFIX ".js")
if(WEB_THREADS)
	set_target_properties(commanders PROPERTIES OUTPUT_NAME commanders-mt)
endif()
# The engine runs in a worker of the page (page/engine-worker.js), which imports it as a module, with
# the folder of the game mounted by WORKERFS and the canvas as an OffscreenCanvas.
target_link_options(commanders PRIVATE
	-fwasm-exceptions -sUSE_ZLIB=1 --profiling-funcs
	-sENVIRONMENT=worker -sMODULARIZE=1 -sEXPORT_ES6=1 -sEXPORT_NAME=createEngine
	-sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=256MB -sMAXIMUM_MEMORY=4GB -sSTACK_SIZE=8MB
	-sMAX_WEBGL_VERSION=2 -sMIN_WEBGL_VERSION=2 -sFULL_ES3=0 --use-port=emdawnwebgpu
	-lworkerfs.js -lidbfs.js -lwebsocket.js -sFORCE_FILESYSTEM=1
	"-sEXPORTED_RUNTIME_METHODS=FS,WORKERFS,IDBFS,callMain,ccall,cwrap,GL"
	-sINVOKE_RUN=0 -sEXIT_RUNTIME=0
	--js-library ${CMAKE_CURRENT_SOURCE_DIR}/device/web_library.js
	-sERROR_ON_UNDEFINED_SYMBOLS=1
	-Wl,--error-limit=0)
set_property(TARGET commanders APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/device/web_library.js)

# The page: copied next to the engine, so that build/web/page is what a web server serves. Its files are
# copied on every build, the engine when it changed.
file(GLOB WEB_PAGE CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/page/*)
add_custom_target(page ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/page
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${WEB_PAGE} ${CMAKE_CURRENT_BINARY_DIR}/page
	COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:commanders>
		$<TARGET_FILE_DIR:commanders>/$<TARGET_FILE_BASE_NAME:commanders>.wasm ${CMAKE_CURRENT_BINARY_DIR}/page
	DEPENDS commanders)
