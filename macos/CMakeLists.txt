# Commanders Online for macOS, a test build: the engine as a native arm64 program that draws through Metal, see
# docs/macos/PLAN.md. A project of its own beside the build of the game, which it leaves as it is. As android/, it takes
# the lists of sources from the CMakeLists.txt of the game and the Windows headers from web/compat (whose __LP64__
# branches are those of the x86_64 server and of the Android app). The Direct3D 8 device is the one of web/device on
# its WebGPU half, over Dawn's Metal backend (macos/tools/build-dawn.sh), as the Windows engine has it over Dawn's
# Vulkan (web/device/native/NativeDevice.cpp); its GL half compiles against headers that do nothing and never runs.
# Two sides, compiled apart: macos/device is the engine's (its headers of Windows, its wchar_t of two bytes),
# macos/platform the system's (AppKit, Metal, CoreText, CoreAudio), with macos/platform/MacPlatform.h between them.
#   macos/build.sh   (cmake -S macos -B build/macos; ninja; the .app)
cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
# The engine parses numbers with std::from_chars, which Apple's C++ library has for floats from macOS 26 on.
set(CMAKE_OSX_DEPLOYMENT_TARGET 26.0 CACHE STRING "" FORCE)

project(commanders_macos C CXX OBJCXX)

if(NOT APPLE)
	message(FATAL_ERROR "The macOS app builds on a Mac, with Apple's SDK: macos/build.sh")
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(WEB ${ROOT}/web)
set(ANDROID ${ROOT}/android)
set(DEPS_DIR "" CACHE PATH "The sources that the build of the game fetches: dx8-src, gamemath-src, gamespy-src, lzhl-src, stb-src")
set(DAWN_DIR "" CACHE PATH "The tree of Dawn that macos/tools/build-dawn.sh made: src and build-macos-arm64")
set(DAWN_BUILD ${DAWN_DIR}/build-macos-arm64)
set(DAWN_LIBRARY ${DAWN_BUILD}/src/dawn/native/libwebgpu_dawn.dylib)
if(NOT EXISTS ${DAWN_LIBRARY})
	message(FATAL_ERROR "No ${DAWN_LIBRARY}: macos/tools/build-dawn.sh fetch")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

# The flags of the other ports (android/CMakeLists.txt tells why each): the floating point of the Windows build with no
# fused operations, wchar_t of two bytes with the wide functions of wchar16.cpp, the alignment of the pools, plain char
# signed.
set(MACOS_FLAGS -ffp-contract=off -fno-strict-aliasing -fno-delete-null-pointer-checks -fnew-alignment=8
	-fsigned-char -fexceptions -frtti -w)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	list(APPEND MACOS_FLAGS -O1 -g -fno-omit-frame-pointer)
else()
	list(APPEND MACOS_FLAGS -O2 -g)
endif()
# The source files by their place in the tree, not by where the tree is on the machine that built it, in what the engine
# says of them (its errors name their file) and in its debug information: the app goes to the players. The fetched
# sources and Dawn's headers the same way.
get_filename_component(ROOT_ABSOLUTE ${ROOT} ABSOLUTE)
list(APPEND MACOS_FLAGS -ffile-prefix-map=${ROOT_ABSOLUTE}/=)
if(DEPS_DIR)
	list(APPEND MACOS_FLAGS -ffile-prefix-map=${DEPS_DIR}/=deps/)
endif()
if(DAWN_DIR)
	list(APPEND MACOS_FLAGS -ffile-prefix-map=${DAWN_DIR}/=dawn/)
endif()
option(MACOS_ASAN "The engine with the AddressSanitizer" OFF)
if(MACOS_ASAN)
	list(APPEND MACOS_FLAGS -fsanitize=address -fno-omit-frame-pointer)
	add_link_options(-fsanitize=address)
	# Every allocation of the engine from the C library, so that the sanitizer sees its bounds (GameMemoryNull.inl).
	add_compile_definitions(DISABLE_GAMEMEMORY=1)
endif()
# The log of the engine (DEBUG_LOG) in its output, for its errors: a build of its own, as WEB_DEBUG_LOGGING of web/.
option(MACOS_DEBUG_LOGGING "Write the log of the engine to its output" OFF)
if(MACOS_DEBUG_LOGGING)
	add_compile_definitions(DEBUG_LOGGING=1)
endif()
add_compile_options(${MACOS_FLAGS})

add_compile_definitions(
	RTS_ZEROHOUR=1 RTS_RELEASE NDEBUG RTS_MACOS=1 RTS_HAS_AUTHORITATIVE_SERVER
	RETAIL_COMPATIBLE_CRC=0 RETAIL_COMPATIBLE_XFER_SAVE=0 RETAIL_COMPATIBLE_PATHFINDING=0
	RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION=0 RETAIL_COMPATIBLE_AIGROUP=0 RETAIL_COMPATIBLE_DATA=0
	RETAIL_COMPATIBLE_NETWORKING=0 RETAIL_COMPATIBLE_CIRCLE_FILL_ALGORITHM=0
	DISABLE_MEMORYPOOL_CHECKPOINTING=1 DISABLE_MEMORYPOOL_STACKTRACE=1 _USE_MATH_DEFINES
	# The code that the engine has for Unix; macOS has strlcpy and strlcat of its own.
	_UNIX HAVE_STRLCPY HAVE_STRLCAT
	"__int64=long long" "_int64=long long"
)

# GameSpy, whose services the menus of online games reach: they find nothing to reach under the shell. Before the
# include folders of the engine, whose md5.h is another. Its SDK knows macOS.
set(GS_OPENSSL OFF CACHE BOOL "" FORCE)
set(GS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GAMESPY_SERVER_NAME "server.cnc-online.net")
add_subdirectory(${DEPS_DIR}/gamespy-src ${CMAKE_CURRENT_BINARY_DIR}/gamespy EXCLUDE_FROM_ALL)
# wchar_t of two bytes for everything after GameSpy. Its SDK is C, for which the headers of macOS poison the wide
# functions when wchar_t has two bytes (wchar.h); the few it calls, on its own strings of 16 bits, are those of
# wchar16.cpp in the program all the same.
add_compile_options(-fshort-wchar)

# The Windows headers of the engine resolve to web/compat; before them what macOS adds to them (macos/compat), and what
# the device of web/ includes of Emscripten and of OpenGL ES, answered as for the Windows engine on WebGPU
# (web/device/native). webgpu.h is Dawn's.
include_directories(BEFORE ${WEB}/compat)
include_directories(BEFORE ${WEB}/device/native)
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
	# The loaders of Bink and Miles, which find no library here: no videos, and the sound of macos/device.
	${ROOT}/Dependencies/Bink
	${ROOT}/Dependencies/Miles
	${ROOT}/Dependencies/Miles/mss
	${ROOT}/resources/gitinfo
	${DEPS_DIR}/gamemath-src/include
	${DEPS_DIR}/stb-src
	${DEPS_DIR}/gamespy-src/include
	# The types of DirectX 8, which web/device implements on WebGPU.
	${DEPS_DIR}/dx8-src
	${DAWN_BUILD}/gen/include
	${DAWN_DIR}/src/include
)

# The .cpp and .c files of the list NAME in the CMakeLists.txt of DIR, without those commented out.
function(sources_of OUT DIR NAME)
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
# What this app cannot have, as the browser and the Android app: the web browser of the shell (ActiveX), the input
# methods of Windows, the processes of the replay workers.
set(NOT_FOR_MACOS "GameNetwork/WOLBrowser/|INI/INIWebpageURL|GUI/IMEManager|Common/WorkerProcess")
list(FILTER CORE_ENGINE EXCLUDE REGEX "${NOT_FOR_MACOS}")
list(FILTER ZH_ENGINE EXCLUDE REGEX "${NOT_FOR_MACOS}")
sources_of(WWLIB ${ROOT}/Core/Libraries/Source/WWVegas/WWLib WWLIB_SRC)
sources_of(WWMATH ${ROOT}/Core/Libraries/Source/WWVegas/WWMath WWMATH_SRC)
sources_of(WWDEBUG ${ROOT}/Core/Libraries/Source/WWVegas/WWDebug WWDEBUG_SRC)
sources_of(COMPRESSION ${ROOT}/Core/Libraries/Source/Compression COMPRESSION_SRC)
file(GLOB NETAUTHORITY CONFIGURE_DEPENDS ${ROOT}/Core/Libraries/Source/NetAuthority/*.cpp)
sources_of(WWDOWNLOAD ${ROOT}/Core/Libraries/Source/WWVegas/WWDownload WWDOWNLOAD_SRC)

add_library(macos_engine OBJECT ${CORE_ENGINE} ${ZH_ENGINE})
target_include_directories(macos_engine PRIVATE
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled ${WEB}/device)
target_precompile_headers(macos_engine PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
target_link_libraries(macos_engine PRIVATE gamespy::gamespy)

add_library(macos_wwlib OBJECT ${WWLIB} ${WWMATH} ${WWDEBUG} ${WWDOWNLOAD})
add_library(macos_netauthority OBJECT ${NETAUTHORITY})
target_precompile_headers(macos_wwlib PRIVATE [["Precompiled/BasePrecomp.h"]])
target_compile_options(macos_wwlib PRIVATE -include ${WEB}/compat/windows.h)

add_library(macos_support OBJECT ${COMPRESSION} ${WEB}/compat/win32_compat.cpp ${WEB}/compat/win32_web.cpp
	${WEB}/compat/gdi_web.cpp ${WEB}/compat/wchar16.cpp
	${ROOT}/Core/Libraries/Source/Lib/Debug.cpp ${ROOT}/Core/Libraries/Source/Lib/Trig.cpp)
target_precompile_headers(macos_support PRIVATE [["Precompiled/BasePrecomp.h"]])
set_source_files_properties(${WEB}/compat/wchar16.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# The math of the simulation, from DEPS_DIR. zlib is the system's.
set(GM_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${DEPS_DIR}/gamemath-src ${CMAKE_CURRENT_BINARY_DIR}/gamemath EXCLUDE_FROM_ALL)
# LZHL takes long for its types of 32 bits, which has 64 on arm64: built from a copy with int, as the x86_64 server does.
set(LZHL_SOURCE_DIR ${DEPS_DIR}/lzhl-src/CompLibHeader)
set(LZHL_DIR ${CMAKE_CURRENT_BINARY_DIR}/lzhl/CompLibHeader)
file(GLOB LZHL_FILES ${LZHL_SOURCE_DIR}/*.h ${LZHL_SOURCE_DIR}/*.cpp ${LZHL_SOURCE_DIR}/*.tbl)
file(MAKE_DIRECTORY ${LZHL_DIR})
foreach(FILE ${LZHL_FILES})
	file(READ ${FILE} TEXT)
	string(REPLACE "#define INT32 signed long" "#define INT32 signed int" TEXT "${TEXT}")
	string(REPLACE "#define UINT32 unsigned long" "#define UINT32 unsigned int" TEXT "${TEXT}")
	get_filename_component(NAME ${FILE} NAME)
	set(OLD "")
	if(EXISTS ${LZHL_DIR}/${NAME})
		file(READ ${LZHL_DIR}/${NAME} OLD)
	endif()
	if(NOT OLD STREQUAL TEXT)
		file(WRITE ${LZHL_DIR}/${NAME} "${TEXT}")
	endif()
endforeach()
include_directories(${CMAKE_CURRENT_BINARY_DIR}/lzhl ${LZHL_DIR})
add_library(macos_libs OBJECT ${LZHL_DIR}/Huff.cpp ${LZHL_DIR}/Lz.cpp ${LZHL_DIR}/Lzhl.cpp
	${ROOT}/Dependencies/Bink/BinkLoader.cpp ${ROOT}/Dependencies/Miles/MilesLoader.cpp)

# The commit of the build: macos/build.sh writes the lines of web/build-info.sh into build-info.txt of the build when
# they change, and gitinfo.cpp is made again of them then, as in the browser build.
set(BUILD_INFO ${CMAKE_CURRENT_BINARY_DIR}/build-info.txt)
if(NOT EXISTS ${BUILD_INFO})
	file(WRITE ${BUILD_INFO} "")
endif()
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	COMMAND ${CMAKE_COMMAND} -DIN=${ROOT}/resources/gitinfo/gitinfo.cpp.in -DINFO=${BUILD_INFO}
		-DOUT=${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp -P ${WEB}/gitinfo.cmake
	DEPENDS ${BUILD_INFO} ${ROOT}/resources/gitinfo/gitinfo.cpp.in ${WEB}/gitinfo.cmake
	COMMENT "The commit of the build")

# The device: WW3D2 and the W3D side of the device, drawing through web/device on WebGPU. As in the browser: no web
# browser of the shell, no capture of frames or screenshots of a thread, no sounds of WWAudio, Miles and DirectInput.
# The mouse of Windows stays, fed by WebInput.cpp, and Bink, which finds no library.
sources_of(CORE_WW3D2 ${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(ZH_WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(CORE_DEVICE ${ROOT}/Core/GameEngineDevice GAMEENGINEDEVICE_SRC)
sources_of(ZH_DEVICE ${ROOT}/GeneralsMD/Code/GameEngineDevice GAMEENGINEDEVICE_SRC)
list(FILTER CORE_DEVICE INCLUDE REGEX "W3DDevice|StdDevice|Win32Device/GameClient/Win32Mouse|VideoDevice/Bink")
list(FILTER ZH_DEVICE INCLUDE REGEX "W3DDevice|StdDevice")
set(NOT_FOR_MACOS_DEVICE "W3DWebBrowser|dx8webbrowser|FramGrab|W3DScreenshot|W3DProfilerFrameCapture|soundrobj|animatedsoundmgr")
foreach(LIST CORE_WW3D2 ZH_WW3D2 CORE_DEVICE ZH_DEVICE)
	list(FILTER ${LIST} EXCLUDE REGEX "${NOT_FOR_MACOS_DEVICE}")
endforeach()
list(APPEND CORE_DEVICE ${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFile.cpp
	${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFileSystem.cpp)
list(REMOVE_DUPLICATES CORE_DEVICE)
add_library(macos_w3d OBJECT ${CORE_WW3D2} ${ZH_WW3D2} ${CORE_DEVICE} ${ZH_DEVICE})
target_include_directories(macos_w3d PRIVATE
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main ${DEPS_DIR}/dx8-src/extra)
target_precompile_headers(macos_w3d PRIVATE [["Precompiled/BasePrecomp.h"]])
target_compile_options(macos_w3d PRIVATE -include ${WEB}/compat/win32_compat.h)

# The system's side: the app and its window, the device's layer over Dawn, the fonts and the sound. Apple's headers with
# the wchar_t and the names of the system: no -fshort-wchar, no headers of Windows, no precompiled header of the engine.
file(GLOB MACOS_PLATFORM CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/*.mm ${CMAKE_CURRENT_SOURCE_DIR}/platform/*.cpp)
add_library(macos_platform OBJECT ${MACOS_PLATFORM})
target_compile_options(macos_platform PRIVATE -fno-short-wchar)
file(GLOB MACOS_OBJC CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/*.mm)
set_source_files_properties(${MACOS_OBJC} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")

# The engine: the device of web/ on WebGPU, its input, its cursors and its sound logic, and macos/device in place of
# the page (web_library.js), of the main of the browser (WebMain.cpp) and of the Windows layer of the native device
# (native/NativeDevice.cpp). The WebSocket tunnel and the watch of the page stay in the browser: the engine sends UDP,
# as on the desktop.
set(WEB_DEVICE ${WEB}/device/WebD3D8.cpp ${WEB}/device/WebD3D8Resources.cpp ${WEB}/device/WebD3DX.cpp
	${WEB}/device/WebFixedFunction.cpp ${WEB}/device/WebFormats.cpp ${WEB}/device/WebGpuDevice.cpp
	${WEB}/device/WebGpuShaders.cpp ${WEB}/device/WebInput.cpp ${WEB}/device/WebCursor.cpp ${WEB}/device/WebCut.cpp
	${WEB}/device/WebAudio.cpp ${WEB}/device/WebGameEngine.cpp)
file(GLOB MACOS_DEVICE CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/device/*.cpp)
# What the engine has on the desktop that neither app has: the worker processes of the replays.
list(APPEND MACOS_DEVICE ${ANDROID}/device/AndroidCut.cpp)
# The game read in place from the player's zip, as the app for Android reads it and as the shell reads it too
# (device/MacGameZip.cpp, shell/GameZipMac.mm).
list(APPEND MACOS_DEVICE ${ANDROID}/common/GameZip.cpp)
add_executable(CommandersEngine ${WEB_DEVICE} ${MACOS_DEVICE} ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	$<TARGET_OBJECTS:macos_engine> $<TARGET_OBJECTS:macos_wwlib> $<TARGET_OBJECTS:macos_support>
	$<TARGET_OBJECTS:macos_w3d> $<TARGET_OBJECTS:macos_libs> $<TARGET_OBJECTS:macos_netauthority>
	$<TARGET_OBJECTS:macos_platform>)
target_include_directories(CommandersEngine PRIVATE ${WEB}/device ${CMAKE_CURRENT_SOURCE_DIR}/device ${ANDROID}/common
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main)
target_compile_options(CommandersEngine PRIVATE -include ${WEB}/compat/win32_compat.h)
target_precompile_headers(CommandersEngine PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(CommandersEngine PRIVATE gamemath gamespy::gamespy z ${DAWN_LIBRARY}
	"-framework AppKit" "-framework QuartzCore" "-framework Metal" "-framework CoreText" "-framework CoreGraphics"
	"-framework CoreFoundation" "-framework ImageIO" "-framework AudioToolbox" "-framework CoreAudio"
	"-framework AudioUnit")
# Dawn's library is in the app's Frameworks folder, or beside the program.
set_target_properties(CommandersEngine PROPERTIES BUILD_RPATH "@executable_path/../Frameworks;@executable_path"
	INSTALL_RPATH "@executable_path/../Frameworks;@executable_path")
