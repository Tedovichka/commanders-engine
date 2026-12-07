add_executable(z_generals WIN32)

# Use a binary name that doesn't conflict with original game.
if("${CMAKE_SYSTEM}" MATCHES "Windows")
    set_target_properties(z_generals PROPERTIES OUTPUT_NAME "generalszh${RTS_BUILD_OUTPUT_SUFFIX}")
else()
    set_target_properties(z_generals PROPERTIES OUTPUT_NAME "generalszh${RTS_BUILD_OUTPUT_SUFFIX}")
endif()

target_link_libraries(z_generals PRIVATE
    comctl32
    imm32
    vfw32
    winmm
    z_gameenginedevice
    zi_always
)

# TODO Originally referred to build host and user, replace with git info perhaps?
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/GeneratedVersion.h
"#pragma once

#define VERSION_LOCALBUILDNUM 0
#define VERSION_BUILDUSER \"\"
#define VERSION_BUILDLOC \"\"
"
)

# Based on original binary values for these variables.
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/BuildVersion.h
"#pragma once

#define VERSION_MAJOR 1
#define VERSION_MINOR 4
#define VERSION_BUILDNUM 601
"
)

if(MSVC)
    target_link_options(z_generals PRIVATE "/NODEFAULTLIB:libci.lib")
endif()

target_include_directories(z_generals PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_sources(z_generals PRIVATE
    WinMain.cpp
    WinMain.h
)

# RTS.RC for MSVC builds; MinGW builds take CommandersEngine.rc below
# Icon: LoadIcon() handles missing resource gracefully (uses default system icon)
# Manifest: DPI awareness metadata (nice to have but not essential)
if(MSVC)
    # VS2005 and later adds default manifest, we need to turn it off to prevent conflict with custom manifest
    if(NOT IS_VS6_BUILD)
        target_link_options(z_generals PRIVATE
            "/MANIFEST:NO"
        )
    endif()

    target_sources(z_generals PRIVATE
        RTS.RC
    )
endif()

# TheSuperHackers @build tedovichka 09/11/2026 The llvm-mingw builds of Commanders Online have the icon of the site and a
# version (CommandersEngine.rc): antivirus heuristics distrust an exe without them. Since 10/11/2026 also the fonts of the
# lobby's page, for what the engine draws over a match of the native client (LobbyFrontend::pageFont). windres runs here with its own
# arguments, because the compile options of the C++ code (-fno-strict-aliasing, -msse2 ...) would reach a .rc source of
# the target too, and windres takes none of them.
if(MINGW)
    include(${CMAKE_SOURCE_DIR}/cmake/commanders_version.cmake)
    set(COMMANDERS_VERSION_HEADER ${CMAKE_CURRENT_BINARY_DIR}/CommandersVersion.h)
    commanders_version_header(z_generals_version ${COMMANDERS_VERSION_HEADER} ${CMAKE_SOURCE_DIR})
    set(COMMANDERS_ENGINE_RESOURCES ${CMAKE_CURRENT_BINARY_DIR}/CommandersEngine.res.obj)
    add_custom_command(OUTPUT ${COMMANDERS_ENGINE_RESOURCES}
        COMMAND ${CMAKE_RC_COMPILER} -O coff -I ${CMAKE_CURRENT_BINARY_DIR} -I ${CMAKE_CURRENT_SOURCE_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/CommandersEngine.rc ${COMMANDERS_ENGINE_RESOURCES}
        DEPENDS CommandersEngine.rc resource.h ${COMMANDERS_VERSION_HEADER} ${CMAKE_SOURCE_DIR}/resources/commanders/CommandersOnline.ico
            ${CMAKE_SOURCE_DIR}/resources/commanders/fonts/IBMPlexSans-Regular.ttf
            ${CMAKE_SOURCE_DIR}/resources/commanders/fonts/IBMPlexSans-SemiBold.ttf
            ${CMAKE_SOURCE_DIR}/resources/commanders/fonts/IBMPlexSansCondensed-Bold.ttf
        COMMENT "The icon, the version and the fonts of the engine"
        VERBATIM)
    set_source_files_properties(${COMMANDERS_ENGINE_RESOURCES} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(z_generals PRIVATE ${COMMANDERS_ENGINE_RESOURCES})
    add_dependencies(z_generals z_generals_version)
endif()

# Strip debug symbols to separate file for MinGW Release builds
# This creates generalszh${RTS_BUILD_OUTPUT_SUFFIX}.exe.debug (similar to MSVC .pdb files)
if(MINGW AND COMMAND add_debug_strip_target)
    add_debug_strip_target(z_generals)
endif()
