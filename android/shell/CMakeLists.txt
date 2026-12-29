# The Android app's shell, libshell.so: the shell of native/shell (the bridge of the lobby, the engine's host, the game's
# files, the game tunnel) in the app's process, with the Android parts of this folder in place of its Windows and Linux
# ones (docs/android/PLAN.md). A project of its own: the engine's flags (16-bit wchar_t) are not the shell's.
#   android/build.sh builds it beside the engine, in build/android-shell.
cmake_minimum_required(VERSION 3.25)

if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

project(commanders_android_shell CXX)

if(NOT ANDROID)
	message(FATAL_ERROR "The Android app builds with the NDK: android/build.sh")
endif()

set(JSON_DIR "" CACHE PATH "The folder of json.hpp of nlohmann/json (MIT)")
# The commit the app is built from (8 hex digits, <commit>-dirty for uncommitted changes), which the lobby shows.
set(SHELL_COMMIT "" CACHE STRING "The commit of the app")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(NATIVE ${CMAKE_CURRENT_SOURCE_DIR}/../../native/shell/src)
add_library(shell SHARED
	${NATIVE}/Shell.cpp ${NATIVE}/EngineHost.cpp ${NATIVE}/GameFiles.cpp ${NATIVE}/GameTunnel.cpp ${NATIVE}/WatchRelay.cpp
	${NATIVE}/SelfUpdate.cpp
	AndroidShell.cpp PlatformAndroid.cpp WindowAndroid.cpp ../common/GameZip.cpp)
set_property(SOURCE ${NATIVE}/SelfUpdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "SHELL_COMMIT=\"${SHELL_COMMIT}\"")
target_include_directories(shell PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR} ${NATIVE} ${JSON_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/../common)
target_compile_options(shell PRIVATE -fexceptions -frtti -Wno-deprecated-declarations)
target_link_libraries(shell PRIVATE android log)
target_link_options(shell PRIVATE -Wl,--no-undefined -Wl,--build-id=sha1)
