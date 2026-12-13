cmake_minimum_required(VERSION 3.24)
project(foo_deezer_rank LANGUAGES C CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "foobar2000 components must be built with MSVC (Visual Studio).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# foobar2000 SDK projects use the static runtime (/MT).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(EXT ${CMAKE_CURRENT_SOURCE_DIR}/external)
set(FB2K ${EXT}/foobar2000)

# 32-bit foobar2000 loads the DLL from the package root, 64-bit from x64/.
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(FB2K_SHARED_LIB ${FB2K}/shared/shared-Win32.lib)
else()
    set(FB2K_SHARED_LIB ${FB2K}/shared/shared-x64.lib)
endif()

add_compile_definitions(UNICODE _UNICODE $<$<CONFIG:Release>:NDEBUG>)
add_compile_options(/utf-8 /MP /permissive- /Zc:__cplusplus)

# ---- pfc
file(GLOB PFC_SOURCES ${EXT}/pfc/*.cpp)
list(FILTER PFC_SOURCES EXCLUDE REGEX ".*/synchro_nix\\.cpp$")
add_library(pfc STATIC ${PFC_SOURCES})
target_include_directories(pfc PUBLIC ${EXT})

# ---- foobar2000 SDK
file(GLOB SDK_SOURCES ${FB2K}/SDK/*.cpp)
add_library(fb2k_sdk STATIC ${SDK_SOURCES})
target_include_directories(fb2k_sdk PUBLIC ${FB2K} ${EXT})
target_link_libraries(fb2k_sdk PUBLIC pfc)

# ---- the component
add_library(foo_deezer_rank SHARED
    src/main.cpp
    src/glue.cpp
    src/results_dialog.cpp
    src/manual_dialog.cpp
    src/core/text.cpp
    src/core/matcher.cpp
    src/foo_deezer_rank.rc
    ${FB2K}/foobar2000_component_client/component_client.cpp
)
target_include_directories(foo_deezer_rank PRIVATE src third_party ${FB2K} ${EXT})
target_link_libraries(foo_deezer_rank PRIVATE
    fb2k_sdk
    pfc
    ${FB2K_SHARED_LIB}
    comctl32
    uxtheme
    shlwapi
    ws2_32
)
set_target_properties(foo_deezer_rank PROPERTIES OUTPUT_NAME foo_deezer_rank)
