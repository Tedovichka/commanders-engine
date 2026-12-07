# The shell of the native client of Commanders Online (docs/native-client/DESIGN.md).
# Windows: a static exe for x64, built with llvm-mingw, on WebView2. Its third-party parts are header-only, given as
# folders (native/kit/build-shell.sh fetches them at their pinned versions):
#   WEBVIEW_DIR   webview/webview (MIT)
#   WEBVIEW2_DIR  the NuGet package Microsoft.Web.WebView2, unpacked (its headers only: webview loads WebView2 itself)
#   JSON_DIR      the folder of json.hpp of nlohmann/json (MIT)
# Linux: on WebKitGTK 4.1 (GTK 3) and libsoup 3, of the system; WEBVIEW_DIR and JSON_DIR as above.
cmake_minimum_required(VERSION 3.20)
if(WIN32)
	project(CommandersOnlineShell CXX RC)
else()
	project(CommandersOnlineShell CXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(WEBVIEW_DIR "" CACHE PATH "webview/webview")
set(WEBVIEW2_DIR "" CACHE PATH "Microsoft.Web.WebView2")
set(JSON_DIR "" CACHE PATH "nlohmann/json single header")
# The commit the shell is built from, which it compares with the version of its site's /download/index.json to update
# itself (src/SelfUpdate.h): 8 hex digits, as the kits name it. Empty, or <commit>-dirty for uncommitted changes, for a
# build that never updates itself. Only SelfUpdate.cpp has it, so that a new commit rebuilds that file alone.
set(SHELL_COMMIT "" CACHE STRING "the commit of the shell's build")

set(SHELL_SOURCES src/Shell.cpp src/EngineHost.cpp src/GameFiles.cpp src/GameTunnel.cpp src/WatchRelay.cpp src/SelfUpdate.cpp)
set_property(SOURCE src/SelfUpdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "SHELL_COMMIT=\"${SHELL_COMMIT}\"")

if(WIN32)
	# Two exes of the same sources:
	#   CommandersOnline.exe       the site's (site/download of the kits): stripped, its symbols and debug information in
	#                              CommandersOnline.exe.debug beside it (cmake/debug_strip.cmake of the tree)
	#   CommandersOnline-test.exe  the suite's (native/buildhost/test; test/ of the kits, which the site does not serve):
	#                              SHELL_TEST_HOOKS gives it --screenshot and --test-script, and it keeps its symbols for
	#                              the stacks that Wine prints
	# Antivirus heuristics took the site's exe for spyware (VirusTotal, 9 Nov 2026): pictures of the window, scripts from
	# files, and a symbol table of 11,500 names after the sections, an overlay to them. Both have the icon, the version and
	# the manifest of src/CommandersOnline.rc; the version is the commit (cmake/commanders_version.cmake).
	set(TREE "${CMAKE_CURRENT_SOURCE_DIR}/../..")
	include("${TREE}/cmake/commanders_version.cmake")
	include("${TREE}/cmake/debug_strip.cmake")
	if(NOT DEBUG_STRIP_AVAILABLE)
		message(FATAL_ERROR "no objcopy and strip of llvm-mingw: the site's exe would keep its symbols")
	endif()
	commanders_version_header(shell_version "${CMAKE_CURRENT_BINARY_DIR}/CommandersVersion.h" "${TREE}")
	# windres reports no dependencies: the files that the resources take in.
	set_property(SOURCE src/CommandersOnline.rc APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/CommandersVersion.h"
		"${CMAKE_CURRENT_SOURCE_DIR}/src/CommandersOnline.manifest" "${TREE}/resources/commanders/CommandersOnline.ico")
	foreach(target CommandersOnline CommandersOnline-test)
		add_executable(${target} WIN32 ${SHELL_SOURCES} src/PlatformWin.cpp src/WindowWin.cpp src/CommandersOnline.rc)
		add_dependencies(${target} shell_version)
		target_include_directories(${target} PRIVATE
			"${WEBVIEW_DIR}/core/include"
			"${WEBVIEW_DIR}/compatibility/mingw/include"
			"${WEBVIEW2_DIR}/build/native/include"
			"${JSON_DIR}"
			"${CMAKE_CURRENT_BINARY_DIR}")
		target_compile_definitions(${target} PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
		# The debug information of the .debug file; windres takes no -g.
		target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-g>)
		target_link_libraries(${target} PRIVATE ws2_32 winhttp bcrypt crypt32 shlwapi ole32 shell32 user32 advapi32 version comctl32)
		target_link_options(${target} PRIVATE -static)
	endforeach()
	add_debug_strip_target(CommandersOnline)
	target_compile_definitions(CommandersOnline-test PRIVATE SHELL_TEST_HOOKS)
	# The names of the functions, without the debug information: the size of the shell of before.
	target_link_options(CommandersOnline-test PRIVATE -Wl,--strip-debug)
else()
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(WEBKIT REQUIRED IMPORTED_TARGET gtk+-3.0 webkit2gtk-4.1 libsoup-3.0 x11)
	find_package(Threads REQUIRED)
	add_executable(commanders-online ${SHELL_SOURCES} src/PlatformLinux.cpp src/WindowGtk.cpp)
	# The Linux shell is the site's and the suite's at once: --screenshot and --test-script, as before.
	target_compile_definitions(commanders-online PRIVATE SHELL_TEST_HOOKS)
	target_include_directories(commanders-online PRIVATE "${WEBVIEW_DIR}/core/include" "${JSON_DIR}")
	target_link_libraries(commanders-online PRIVATE PkgConfig::WEBKIT Threads::Threads ${CMAKE_DL_LIBS})
endif()
