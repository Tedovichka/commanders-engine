# The macOS app's shell, CommandersOnline: the shell of native/shell (the bridge of the lobby, the engine's host, the
# game's files, the game tunnel) with the macOS parts of this folder in place of its Windows and Linux ones
# (docs/macos/PLAN.md). A project of its own: the engine's flags (16-bit wchar_t) are not the shell's.
#   macos/build.sh builds it beside the engine, in build/macos-shell.
cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET 26.0 CACHE STRING "" FORCE)

project(commanders_macos_shell CXX OBJCXX)

if(NOT APPLE)
	message(FATAL_ERROR "The macOS app builds on a Mac, with Apple's SDK: macos/build.sh")
endif()

set(JSON_DIR "" CACHE PATH "The folder of json.hpp of nlohmann/json (MIT)")
# The version the app names to the lobby's page, which compares it with the site's (its /download/index.json, "version":
# the commit of the site's engine) and tells an app of another version to download the site's: the commit of the site's
# engine that the app is built for (macos/tools/package.sh). Empty for the build of this worktree, whose version the
# lobby does not compare. The app never updates itself, whatever this is (WindowMac.mm).
set(SHELL_COMMIT "" CACHE STRING "The commit of the site's engine that the app is for")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

set(NATIVE ${CMAKE_CURRENT_SOURCE_DIR}/../../native/shell/src)
# The game read in place from the player's zip, as the app for Android reads it (GameZipMac.h).
set(GAME_ZIP ${CMAKE_CURRENT_SOURCE_DIR}/../../android/common)
add_executable(CommandersOnline
	${NATIVE}/Shell.cpp ${NATIVE}/EngineHost.cpp ${NATIVE}/GameFiles.cpp ${NATIVE}/GameTunnel.cpp ${NATIVE}/WatchRelay.cpp
	${NATIVE}/SelfUpdate.cpp ${GAME_ZIP}/GameZip.cpp
	PlatformMac.mm WindowMac.mm WebViewMac.mm GameZipMac.cpp)
set_property(SOURCE ${NATIVE}/SelfUpdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "SHELL_COMMIT=\"${SHELL_COMMIT}\"")
set_source_files_properties(PlatformMac.mm WindowMac.mm WebViewMac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_include_directories(CommandersOnline PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${NATIVE} ${GAME_ZIP} ${JSON_DIR})
# --screenshot and --test-script (Shell.cpp), for the checks: the build of this worktree has them, the app of the site
# has no code for them, as the site's app for Windows has none (macos/tools/package.sh: SHELL_TEST_HOOKS=OFF).
option(SHELL_TEST_HOOKS "The shell takes --screenshot and --test-script" ON)
if(SHELL_TEST_HOOKS)
	target_compile_definitions(CommandersOnline PRIVATE SHELL_TEST_HOOKS)
endif()
target_compile_options(CommandersOnline PRIVATE -O2 -g -fexceptions -frtti -Wno-deprecated-declarations)
target_link_libraries(CommandersOnline PRIVATE "-framework AppKit" "-framework WebKit" "-framework Security" "-framework Foundation"
	"-framework UniformTypeIdentifiers")
