# The game server of Commanders Online as a Linux program, without Wine: see docs/linux-server/PLAN.md.
# A project of its own beside the build of the game, which it leaves as it is. It takes the lists of
# sources from the CMakeLists.txt of the game, and the Windows headers from compat/.
#   cmake -S linux-server -B build/linux-server -G Ninja -DDEPS_DIR=<folder with gamemath-src, lzhl-src, zlib-1.1.4-src>
#   ninja -C build/linux-server
cmake_minimum_required(VERSION 3.25)

# Optimized as the Release of the game (-O3), with the symbols for the debugger and for profiles.
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

set(CMAKE_C_COMPILER clang)
set(CMAKE_CXX_COMPILER clang++)
project(commanders_server C CXX)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(DEPS_DIR "" CACHE PATH "The sources that the build of the game fetches: gamemath-src, lzhl-src, zlib-1.1.4-src")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# x86_64, or 32-bit x86 like the game. Both with the floating point of its Windows build: SSE2, no
# fused operations. wchar_t of two bytes, as on Windows: the strings of the game and of its files are
# UTF-16. No position independent code on 32-bit x86, where it takes a register; on x86_64 the server
# is a position independent executable, so that its addresses differ from start to start, with the
# guards of the stack and of the C library, and the tables of the linker read only: a server that the
# internet reaches makes a fault in the old code of the game hard to turn into code of its own.
set(SERVER_ARCH "x86_64" CACHE STRING "The processor of the server: x86_64 or i686")
set(SERVER_MARCH "x86-64" CACHE STRING "The instructions of the x86_64 server: x86-64, x86-64-v2, x86-64-v3")
if(SERVER_ARCH STREQUAL "i686")
	set(ARCH_FLAGS -m32 -msse2 -mfpmath=sse)
	set(ARCH_PIE_COMPILE -fno-pic -fno-pie)
	set(ARCH_PIE_LINK -no-pie)
elseif(SERVER_ARCH STREQUAL "x86_64")
	# The pools of the engine hand out objects with the alignment of their pointers, eight bytes: the
	# compiler may not take the sixteen of the ABI for granted from new.
	set(ARCH_FLAGS -m64)
	set(ARCH_COMPILE_FLAGS -fnew-alignment=8 -march=${SERVER_MARCH})
	set(ARCH_PIE_COMPILE -fPIE)
	set(ARCH_PIE_LINK -pie)
else()
	message(FATAL_ERROR "SERVER_ARCH is x86_64 or i686, not ${SERVER_ARCH}")
endif()
set(SERVER_FLAGS ${ARCH_FLAGS} ${ARCH_COMPILE_FLAGS} -ffp-contract=off -fno-strict-aliasing -fshort-wchar
	-fno-delete-null-pointer-checks ${ARCH_PIE_COMPILE} -fstack-protector-strong -D_FORTIFY_SOURCE=2 -g -w)
# For the profiles of perf record --call-graph fp: the same code, with the frame pointer in every function.
option(SERVER_FRAME_POINTERS "Keep the frame pointers, for the call stacks of profiles" OFF)
if(SERVER_FRAME_POINTERS)
	list(APPEND SERVER_FLAGS -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer)
endif()
add_compile_options(${SERVER_FLAGS})
# TheSuperHackers @tweak tedovichka 21/12/2026 __FILE__ names a source file by its path in the tree, as in the build of the
# game (cmake/compilers.cmake). This project of its own names its sources by their absolute paths: the game server of the kits
# kept the folders of the build machine in its strings, where the random values of the game name their file.
get_filename_component(ROOT_ABSOLUTE "${ROOT}" ABSOLUTE)
add_compile_options("-fmacro-prefix-map=${ROOT_ABSOLUTE}/=")
add_link_options(${ARCH_FLAGS} -fuse-ld=lld ${ARCH_PIE_LINK} -Wl,-z,relro,-z,now)

add_compile_definitions(
	RTS_ZEROHOUR=1 RTS_RELEASE NDEBUG RTS_HAS_AUTHORITATIVE_SERVER RTS_LINUX_SERVER=1
	RETAIL_COMPATIBLE_CRC=0 RETAIL_COMPATIBLE_XFER_SAVE=0 RETAIL_COMPATIBLE_PATHFINDING=0
	RETAIL_COMPATIBLE_PATHFINDING_ALLOCATION=0 RETAIL_COMPATIBLE_AIGROUP=0 RETAIL_COMPATIBLE_DATA=0
	RETAIL_COMPATIBLE_NETWORKING=0 RETAIL_COMPATIBLE_CIRCLE_FILL_ALGORITHM=0
	DISABLE_MEMORYPOOL_CHECKPOINTING=1 DISABLE_MEMORYPOOL_STACKTRACE=1 _USE_MATH_DEFINES Z_PREFIX
	# The code that the engine has for Unix, and glibc that has strlcpy and strlcat of its own.
	_UNIX HAVE_STRLCPY HAVE_STRLCAT
	"__int64=long long" "_int64=long long"
)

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
	${ROOT}/resources/gitinfo
	${DEPS_DIR}/gamemath-src/include
	${DEPS_DIR}/lzhl-src
	${DEPS_DIR}/lzhl-src/CompLibHeader
	${DEPS_DIR}/zlib-1.1.4-src/ZLib
	# The types of DirectX 8, for the data code of the models and the terrain; no Direct3D runs.
	${DEPS_DIR}/dx8-src
)

# The .cpp and .c files of the list NAME in the CMakeLists.txt of DIR, without those commented out.
function(sources_of OUT DIR NAME)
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
# The networks of the original game, its lockstep games, LAN and GameSpy, and the window of the
# lobby: the server has its own, in AuthoritativeServer.cpp and NetAuthority.
set(NOT_FOR_SERVER "GameNetwork/(GameSpy|GameSpyOverlay|LANAPI|LANGameInfo|NAT|Transport|udp|FirewallHelper|IPEnumeration|DownloadManager|FileTransfer|WOLBrowser|Connection|ConnectionManager|DisconnectManager|FrameData|FrameDataManager|FrameMetrics|NetCommand|NetMessageStream|NetPacket|Network|User|GUIUtil|LobbyFrontend)")
# The callbacks of the windows and the menus, which the windows of headless mode do not call; the
# server keeps those of the control bar, the chat and the message boxes, which the game calls itself.
# With them the screens of the connections of the lockstep network, and the translators of what the
# player clicks: commands come to the server from its clients.
set(NOT_FOR_SERVER "${NOT_FOR_SERVER}|GUI/GUICallbacks/(Menus/|Diplomacy|ExtendedMessageBox|GeneralsExpPoints|IMECandidate|InGamePopupMessage|ReplayControls|SaveLoadFeedback)")
set(NOT_FOR_SERVER "${NOT_FOR_SERVER}|GUI/DisconnectMenu/|GUI/EstablishConnectionsMenu/|MessageStream/(GUICommandTranslator|PlaceEventTranslator)")
# The rest that a server without a window does not need: the input methods, the pages of the web,
# the workers of the replay simulation.
set(NOT_FOR_SERVER "${NOT_FOR_SERVER}|GUI/IMEManager|INI/INIWebpageURL|Common/WorkerProcess")
# The screens of the client that bring GameSpy along: loading, the shell, the commands of the player.
set(NOT_FOR_SERVER "${NOT_FOR_SERVER}|GUI/LoadScreen|GUI/Shell/Shell|MessageStream/CommandXlat")
# The pad of a player (GameClient/Gamepad.h).
set(NOT_FOR_SERVER "${NOT_FOR_SERVER}|Input/Gamepad")
list(FILTER CORE_ENGINE EXCLUDE REGEX "${NOT_FOR_SERVER}")
list(FILTER ZH_ENGINE EXCLUDE REGEX "${NOT_FOR_SERVER}")
sources_of(WWLIB ${ROOT}/Core/Libraries/Source/WWVegas/WWLib WWLIB_SRC)
sources_of(WWMATH ${ROOT}/Core/Libraries/Source/WWVegas/WWMath WWMATH_SRC)
sources_of(WWDEBUG ${ROOT}/Core/Libraries/Source/WWVegas/WWDebug WWDEBUG_SRC)
sources_of(COMPRESSION ${ROOT}/Core/Libraries/Source/Compression COMPRESSION_SRC)
file(GLOB NETAUTHORITY ${ROOT}/Core/Libraries/Source/NetAuthority/*.cpp)

# Every file of the engine starts with the base header, and the engine with its own, as in the game.
add_library(server_engine OBJECT ${CORE_ENGINE} ${ZH_ENGINE})
target_include_directories(server_engine PRIVATE
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled)
target_precompile_headers(server_engine PRIVATE [["Precompiled/BasePrecomp.h"]] [["PreRTS.h"]])

add_library(server_wwlib OBJECT ${WWLIB} ${WWMATH} ${WWDEBUG})
target_precompile_headers(server_wwlib PRIVATE [["Precompiled/BasePrecomp.h"]])

# With the base library of the engine: its crash handler and its trigonometry.
add_library(server_support OBJECT ${COMPRESSION} compat/win32_compat.cpp compat/wchar16.cpp
	${ROOT}/Core/Libraries/Source/Lib/Debug.cpp ${ROOT}/Core/Libraries/Source/Lib/Trig.cpp)
target_precompile_headers(server_support PRIVATE [["Precompiled/BasePrecomp.h"]])
# The wide strings of two bytes stand on the C library alone.
# The wide functions of 16 bits replace those of glibc, whose fortified inline wrappers would clash with them.
set_source_files_properties(compat/wchar16.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_OPTIONS -U_FORTIFY_SOURCE)

# NetAuthority stands on its own, as in the game, without the headers of the engine.
add_library(server_netauthority OBJECT ${NETAUTHORITY})

# The libraries that the build of the game fetches, from DEPS_DIR: the math of the simulation, and
# the compression of LZHL and zlib.
set(GM_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${DEPS_DIR}/gamemath-src ${CMAKE_CURRENT_BINARY_DIR}/gamemath EXCLUDE_FROM_ALL)
# LZHL takes long for its types of 32 bits, which has 64 on x86_64: the server builds it from a copy
# with int, which has 32 bits on both.
set(LZHL_SOURCE_DIR ${DEPS_DIR}/lzhl-src/CompLibHeader)
set(LZHL_DIR ${CMAKE_CURRENT_BINARY_DIR}/lzhl)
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
set(ZLIB_DIR ${DEPS_DIR}/zlib-1.1.4-src/ZLib)
set(ZLIB_SRC adler32.c compress.c crc32.c gzio.c uncompr.c deflate.c trees.c zutil.c inflate.c infblock.c
	inftrees.c infcodes.c infutil.c inffast.c)
list(TRANSFORM ZLIB_SRC PREPEND ${ZLIB_DIR}/)
# zlib 1.1.4 is C of before C99.
set_source_files_properties(${ZLIB_SRC} PROPERTIES COMPILE_OPTIONS -std=gnu89)
add_library(server_libs OBJECT ${LZHL_DIR}/Huff.cpp ${LZHL_DIR}/Lz.cpp ${LZHL_DIR}/Lzhl.cpp ${ZLIB_SRC})

# The commit of the build, which the server writes first into its log. The tree is copied without
# git, so sync-and-build.sh hands it over.
set(GIT_HEAD_SHA1 "unknown" CACHE STRING "")
set(GIT_HEAD_SHORT_SHA1 "unknown" CACHE STRING "")
set(GIT_COMMIT_DATE_ISO8601 "" CACHE STRING "")
set(GIT_AUTHOR_NAME "" CACHE STRING "")
set(GIT_TAG "" CACHE STRING "")
set(GIT_COMMIT_TSTAMP 0 CACHE STRING "")
set(GIT_IS_DIRTY false CACHE STRING "")
set(GIT_RETRIEVED_STATE true CACHE STRING "")
set(GIT_REV_LIST_COUNT 0 CACHE STRING "")
configure_file(${ROOT}/resources/gitinfo/gitinfo.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp @ONLY)

add_executable(commanders-server main.cpp CutSingletons.cpp ServerHost.cpp ${CMAKE_CURRENT_BINARY_DIR}/gitinfo.cpp
	$<TARGET_OBJECTS:server_engine> $<TARGET_OBJECTS:server_wwlib> $<TARGET_OBJECTS:server_support>
	$<TARGET_OBJECTS:server_netauthority> $<TARGET_OBJECTS:server_w3d> $<TARGET_OBJECTS:server_libs>)
target_include_directories(commanders-server PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled)
target_precompile_headers(commanders-server PRIVATE [["Precompiled/BasePrecomp.h"]])
target_link_libraries(commanders-server PRIVATE gamemath pthread)
# The C++ library goes into the program, which then needs only the C library of the system.
target_link_options(commanders-server PRIVATE -static-libstdc++ -static-libgcc)

# Clients that play nothing, for test games of the server with clients, under the sanitizers too.
add_executable(fake-clients fake-clients.cpp $<TARGET_OBJECTS:server_netauthority>)
target_include_directories(fake-clients PRIVATE ${ROOT}/Core/Libraries/Source/NetAuthority)
target_link_libraries(fake-clients PRIVATE pthread)
target_link_options(commanders-server PRIVATE -Wl,--error-limit=0)

# The device: the model library of the game and the W3D side of the device, whose data code the
# logic needs (models, terrain, bridges) and whose drawing headless mode never reaches; with the
# types of DirectX 8 and no Direct3D behind them. The local file system is the standard one.
sources_of(CORE_WW3D2 ${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(ZH_WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2 WW3D2_SRC)
sources_of(CORE_DEVICE ${ROOT}/Core/GameEngineDevice GAMEENGINEDEVICE_SRC)
sources_of(ZH_DEVICE ${ROOT}/GeneralsMD/Code/GameEngineDevice GAMEENGINEDEVICE_SRC)
list(FILTER CORE_DEVICE INCLUDE REGEX "W3DDevice|StdDevice")
list(FILTER ZH_DEVICE INCLUDE REGEX "W3DDevice|StdDevice")
# What the server cuts of it: the browser, the screenshots, the capture of frames, the sound
# objects of Miles, the mouse of Windows, the callbacks of the menus.
set(NOT_FOR_SERVER_DEVICE "W3DWebBrowser|W3DScreenshot|stb_image_write_impl|dx8webbrowser|FramGrab|soundrobj|animatedsoundmgr|W3DMouse|GUI/GUICallbacks/")
foreach(LIST CORE_WW3D2 ZH_WW3D2 CORE_DEVICE ZH_DEVICE)
	list(FILTER ${LIST} EXCLUDE REGEX "${NOT_FOR_SERVER_DEVICE}")
endforeach()
# The local file system of the standard library, which the device lists for other compilers than VC6.
list(APPEND CORE_DEVICE ${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFile.cpp
	${ROOT}/Core/GameEngineDevice/Source/StdDevice/Common/StdLocalFileSystem.cpp)
add_library(server_w3d OBJECT ${CORE_WW3D2} ${ZH_WW3D2} ${CORE_DEVICE} ${ZH_DEVICE} device/ServerGameEngine.cpp
	device/ServerD3DX.cpp device/HostPreload.cpp)
target_include_directories(server_w3d PRIVATE
	${ROOT}/Core/Libraries/Source/WWVegas/WW3D2 ${ROOT}/GeneralsMD/Code/Libraries/Source/WWVegas/WW3D2
	${ROOT}/Core/GameEngineDevice/Include ${ROOT}/GeneralsMD/Code/GameEngineDevice/Include
	${ROOT}/GeneralsMD/Code/GameEngine/Include/Precompiled ${ROOT}/Core/GameEngine/Include/Precompiled)
target_precompile_headers(server_w3d PRIVATE [["Precompiled/BasePrecomp.h"]])
# Its headers take the types of Windows for granted, as the Windows build has them from windows.h in
# every file; ddraw.h of DirectX gives the header of DDS files.
target_compile_options(server_w3d PRIVATE -include ${CMAKE_CURRENT_SOURCE_DIR}/compat/win32_compat.h)
target_include_directories(server_w3d PRIVATE ${DEPS_DIR}/dx8-src/extra)
