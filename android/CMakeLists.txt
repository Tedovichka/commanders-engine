# Commanders Online for Android: the engine built for arm64 with the NDK, see docs/android/PLAN.md. A project of its own
# beside the build of the game, which it leaves as it is. As web/ and linux-server/, it takes the lists of sources from
# the CMakeLists.txt of the game, the Windows headers from web/compat (whose __LP64__ branches are those of the x86_64
# server), and the D3D8 device of web/device, whose GL half draws with GLES3 here.
#   android/build.sh   (cmake -S android -B build/android with the NDK's toolchain; ninja)
cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

project(commanders_android C CXX)

if(NOT ANDROID)
	message(FATAL_ERROR "The Android app builds with the NDK: android/build.sh")
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(WEB ${ROOT}/web)
set(DEPS_DIR "" CACHE PATH "The sources that the build of the game fetches: dx8-src, gamemath-src, gamespy-src, lzhl-src, stb-src")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The flags of the other ports. The floating point of the Windows build: no fused operations (arm64 has them).
# wchar_t of two bytes, as on Windows: the strings of the game and of its files are UTF-16; wchar16.cpp has the
# wide functions of 16 bits, which bionic's of 32 bits must never answer (-Bsymbolic below). The pools of the engine
# hand out objects with the alignment of their pointers, eight bytes, as on the x86_64 server.
# Plain char is signed, as on x86 where the game was written (arm64 has it unsigned): the data checksum and the parsing
# of the game's files take char's values as Windows does.
set(ANDROID_FLAGS -ffp-contract=off -fno-strict-aliasing -fshort-wchar -fno-delete-null-pointer-checks -fnew-alignment=8
	-fsigned-char -fexceptions -frtti -w)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
	list(APPEND ANDROID_FLAGS -O1 -g -fno-omit-frame-pointer)
else()
	list(APPEND ANDROID_FLAGS -O2 -g)
endif()
# The source files by their place in the tree, not by where the tree is on the machine that built it, in what the engine
# says of them and in its debug information, as macos/CMakeLists.txt has it: the APK goes to the players.
get_filename_component(ROOT_ABSOLUTE ${ROOT} ABSOLUTE)
list(APPEND ANDROID_FLAGS -ffile-prefix-map=${ROOT_ABSOLUTE}/=)
if(DEPS_DIR)
	list(APPEND ANDROID_FLAGS -ffile-prefix-map=${DEPS_DIR}/=deps/)
endif()
option(ANDROID_ASAN "The engine with the AddressSanitizer (a debuggable APK with wrap.sh)" OFF)
if(ANDROID_ASAN)
	list(APPEND ANDROID_FLAGS -fsanitize=address -fno-omit-frame-pointer)
	add_link_options(-fsanitize=address)
	# Every allocation of the engine from the C library, so that the sanitizer sees its bounds: the memory pools of the
	# game hand out pieces of large blocks (GameMemoryNull.inl, made for such checks).
	add_compile_definitions(DISABLE_GAMEMEMORY=1)
endif()
# The log of the engine (DEBUG_LOG) in its output, for its errors: a build of its own, as WEB_DEBUG_LOGGING of web/.
option(ANDROID_DEBUG_LOGGING "Write the log of the engine to its output" OFF)
if(ANDROID_DEBUG_LOGGING)
	add_compile_definitions(DEBUG_LOGGING=1)
endif()
add_compile_options(${ANDROID_FLAGS})

add_compile_definitions(
	RTS_ZEROHOUR=1 RTS_RELEASE NDEBUG RTS_ANDROID=1 RTS_HAS_AUTHORITATIVE_SERVER
	RETAIL_COMPATIBLE_CRC=0 RETAIL_COMPATIBLE_XFER_SAVE=0 RETAIL_COMPATIBLE_PATHFINDING=0
	RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION=0 RETAIL_COMPATIBLE_AIGROUP=0 RETAIL_COMPATIBLE_DATA=0
	RETAIL_COMPATIBLE_NETWORKING=0 RETAIL_COMPATIBLE_CIRCLE_FILL_ALGORITHM=0
	DISABLE_MEMORYPOOL_CHECKPOINTING=1 DISABLE_MEMORYPOOL_STACKTRACE=1 _USE_MATH_DEFINES
	# The code that the engine has for Unix; bionic has strlcpy and strlcat of its own.
	_UNIX HAVE_STRLCPY HAVE_STRLCAT
	"__int64=long long" "_int64=long long"
)

# GameSpy, whose services the menus of online games reach: they find nothing to reach under the shell. Before the
# include folders of the engine, whose md5.h is another.
set(GS_OPENSSL OFF CACHE BOOL "" FORCE)
set(GS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GAMESPY_SERVER_NAME "server.cnc-online.net")
add_subdirectory(${DEPS_DIR}/gamespy-src ${CMAKE_CURRENT_BINARY_DIR}/gamespy EXCLUDE_FROM_ALL)
target_compile_definitions(gsinterface INTERFACE __linux__=1)
target_compile_options(gsinterface INTERFACE -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/gamespy_android.h)

# The Windows headers of the engine resolve to web/compat, and before them the few headers of Emscripten that the
# device of web/ includes, which android/compat answers with the NDK's.
include_directories(BEFORE ${WEB}/compat)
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
	# The loaders of Bink and Miles, which find no library here: no videos, and the sound of android/device.
	${ROOT}/Dependencies/Bink
	${ROOT}/Dependencies/Miles
	${ROOT}/Dependencies/Miles/mss
	${ROOT}/resources/gitinfo
	${DEPS_DIR}/gamemath-src/include
	${DEPS_DIR}/stb-src
	${DEPS_DIR}/gamespy-src/include
	# The types of DirectX 8, which web/device implements on GLES3.
	${DEPS_DIR}/dx8-src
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
# What an Android app cannot have, as the browser: the web browser of the shell (ActiveX), the input methods of
# Windows, the processes of the replay workers.
set(NOT_FOR_ANDROID "GameNetwork/WOLBrowser/|INI/INIWebpageURL|GUI/IMEManager|Common/WorkerProcess")
list(FILTER CORE_ENGINE EXCLUDE REGEX "${NOT_FOR_ANDROID}")
list(FILTER ZH_ENGINE EXCLUDE REGEX "${NOT_FOR_ANDROID}")
sources_of(WWLIB ${ROOT}/Core/Libraries/Source/WWVegas/WWLib WWLIB_SRC)
sources_of(WWMATH ${ROOT}/Core/Libraries/Source/WWVegas/WWMath WWMATH_SRC)
sources_of(WWDEBUG ${ROOT}/Core/Libraries/Source/WWVegas/WWDebug WWDEBUG_SRC)
sources_of(COMPRESSION ${ROOT}/Core/Libraries/Source/Compression COMPRESSION_SRC)
file(GLOB NETAUTHORITY CONFIGURE_DEPENDS ${ROOT}/Core/Libraries/Source/NetAuthority/*.cpp)
sources_of(WWDOWNLOAD ${ROOT}/Core/Libraries/Source/WWVegas/WWDownload WWDOWNLOAD_SRC)

add_library(android_engine OBJECT ${CORE_ENGINE} ${ZH_ENGINE})
target_include_directories(android_engine PRIVATE
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled ${WEB}/device)
target_precompile_headers(android_engine PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
target_link_libraries(android_engine PRIVATE gamespy::gamespy)

add_library(android_wwlib OBJECT ${WWLIB} ${WWMATH} ${WWDEBUG} ${WWDOWNLOAD})
add_library(android_netauthority OBJECT ${NETAUTHORITY})
target_precompile_headers(android_wwlib PRIVATE [["Precompiled/BasePrecomp.h"]])
target_compile_options(android_wwlib PRIVATE -include ${WEB}/compat/windows.h)

add_library(android_support OBJECT ${COMPRESSION} ${WEB}/compat/win32_compat.cpp ${WEB}/compat/win32_web.cpp
	${WEB}/compat/gdi_web.cpp ${WEB}/compat/wchar16.cpp
	${ROOT}/Core/Libraries/Source/Lib/Debug.cpp ${ROOT}/Core/Libraries/Source/Lib/Trig.cpp)
target_precompile_headers(android_support PRIVATE [["Precompiled/BasePrecomp.h"]])
set_source_files_properties(${WEB}/compat/wchar16.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)

# The math of the simulation, from DEPS_DIR. zlib is the NDK's.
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
add_library(android_libs OBJECT ${LZHL_DIR}/Huff.cpp ${LZHL_DIR}/Lz.cpp ${LZHL_DIR}/Lzhl.cpp
	${ROOT}/Dependencies/Bink/BinkLoader.cpp ${ROOT}/Dependencies/Miles/MilesLoader.cpp)

# The commit of the build: android/build.sh writes the lines of web/build-info.sh into build-info.txt of the build when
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

# The device: WW3D2 and the W3D side of the device, drawing through web/device on GLES3. As in the browser: no web
# browser of the shell, no capture of frames or screenshots of a thread, no sounds of WWAudio, Miles and DirectInput.
# The mouse of Windows stays, fed by WebInput.cpp, and Bink, which finds no library.
sources_of(CORE_WW3D2 ${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(ZH_WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(CORE_DEVICE ${ROOT}/Core/GameEngineDevice GAMEENGINEDEVICE_SRC)
sources_of(ZH_DEVICE ${ROOT}/GeneralsMD/Code/GameEngineDevice GAMEENGINEDEVICE_SRC)
list(FILTER CORE_DEVICE INCLUDE REGEX "W3DDevice|StdDevice|Win32Device/GameClient/Win32Mouse|VideoDevice/Bink")
list(FILTER ZH_DEVICE INCLUDE REGEX "W3DDevice|StdDevice")
set(NOT_FOR_ANDROID_DEVICE "W3DWebBrowser|dx8webbrowser|FramGrab|W3DScreenshot|W3DProfilerFrameCapture|soundrobj|animatedsoundmgr")
foreach(LIST CORE_WW3D2 ZH_WW3D2 CORE_DEVICE ZH_DEVICE)
	list(FILTER ${LIST} EXCLUDE REGEX "${NOT_FOR_ANDROID_DEVICE}")
endforeach()
list(APPEND CORE_DEVICE ${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFile.cpp
	${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFileSystem.cpp)
list(REMOVE_DUPLICATES CORE_DEVICE)
add_library(android_w3d OBJECT ${CORE_WW3D2} ${ZH_WW3D2} ${CORE_DEVICE} ${ZH_DEVICE})
target_include_directories(android_w3d PRIVATE
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main ${DEPS_DIR}/dx8-src/extra)
target_precompile_headers(android_w3d PRIVATE [["Precompiled/BasePrecomp.h"]])
target_compile_options(android_w3d PRIVATE -include ${WEB}/compat/win32_compat.h)

# The engine: the device of web/ that draws with GL, its input, its fonts and its sound, and android/device in place of
# the page (web_library.js) and of the main of the browser (WebMain.cpp). The device on WebGPU, the WebSocket tunnel and
# the watch of the page stay in the browser: the app's engine sends UDP to the shell's tunnel, as on the desktop.
set(WEB_DEVICE ${WEB}/device/WebD3D8.cpp ${WEB}/device/WebD3D8Resources.cpp ${WEB}/device/WebD3DX.cpp
	${WEB}/device/WebFixedFunction.cpp ${WEB}/device/WebFormats.cpp ${WEB}/device/WebInput.cpp ${WEB}/device/WebCursor.cpp
	${WEB}/device/WebCut.cpp ${WEB}/device/WebAudio.cpp ${WEB}/device/WebGameEngine.cpp)
file(GLOB ANDROID_DEVICE CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/device/*.cpp)
# The game read in place from the player's zip, as the shell reads it too.
list(APPEND ANDROID_DEVICE ${CMAKE_CURRENT_SOURCE_DIR}/common/GameZip.cpp)
add_library(commanders SHARED ${WEB_DEVICE} ${ANDROID_DEVICE} ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	$<TARGET_OBJECTS:android_engine> $<TARGET_OBJECTS:android_wwlib> $<TARGET_OBJECTS:android_support>
	$<TARGET_OBJECTS:android_w3d> $<TARGET_OBJECTS:android_libs> $<TARGET_OBJECTS:android_netauthority>)
target_include_directories(commanders PRIVATE ${WEB}/device ${CMAKE_CURRENT_SOURCE_DIR}/device ${CMAKE_CURRENT_SOURCE_DIR}/common
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled
	${ROOT}/GeneralsMD/Code/Main)
target_compile_options(commanders PRIVATE -include ${WEB}/compat/win32_compat.h)
target_precompile_headers(commanders PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(commanders PRIVATE gamemath gamespy::gamespy GLESv3 EGL android aaudio mediandk log z)
# Every call of the library to its own functions stays in it: the wide functions of 16 bits of wchar16.cpp over those
# of bionic, whose wchar_t has 32. No symbol is undefined at link time.
target_link_options(commanders PRIVATE -Wl,-Bsymbolic -Wl,--no-undefined -Wl,--error-limit=0 -Wl,--build-id=sha1)
