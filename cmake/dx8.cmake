FetchContent_Declare(
    dx8
    GIT_REPOSITORY https://github.com/TheSuperHackers/min-dx8-sdk.git
    GIT_TAG        7bddff8c01f5fb931c3cb73d4aa8e66d303d97bc
)

FetchContent_MakeAvailable(dx8)

# TheSuperHackers @build tedovichka 31/10/2026 MinGW links the MSVC compiled d3dx8.lib statically, like MSVC
# builds do, with a few MSVC runtime helpers. min-dx8-sdk otherwise links MinGW builds against the import
# library of d3dx8d.dll, a debug DLL that neither Windows nor Wine provides, so those builds could not start.
if(MINGW)
    enable_language(ASM)
    add_library(deps_d3dx8compat STATIC
        ${CMAKE_SOURCE_DIR}/Dependencies/D3DX8Compat/d3dx8_msvc_compat.c
        ${CMAKE_SOURCE_DIR}/Dependencies/D3DX8Compat/d3dx8_msvc_compat.S
    )

    # d3dx8.lib asks for the MSVC library libci.lib, which MSVC builds exclude as well. An empty archive satisfies it.
    set(_d3dx8compat_dir "${CMAKE_BINARY_DIR}/d3dx8compat")
    file(MAKE_DIRECTORY "${_d3dx8compat_dir}")
    file(WRITE "${_d3dx8compat_dir}/liblibci.a" "!<arch>\n")

    get_target_property(_d3d8lib_libs d3d8lib INTERFACE_LINK_LIBRARIES)
    list(REMOVE_ITEM _d3d8lib_libs d3dx8d)
    set_target_properties(d3d8lib PROPERTIES INTERFACE_LINK_LIBRARIES "${_d3d8lib_libs}")
    target_link_libraries(d3d8lib INTERFACE "${dx8_SOURCE_DIR}/d3dx8.lib" deps_d3dx8compat gdi32)
    target_link_directories(d3d8lib INTERFACE "${_d3dx8compat_dir}")

    if(TARGET d3dx8)
        set_target_properties(d3dx8 PROPERTIES INTERFACE_LINK_LIBRARIES d3d8lib)
    endif()
endif()
