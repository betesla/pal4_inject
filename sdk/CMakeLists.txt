cmake_minimum_required(VERSION 3.20)
project(PAL4PlusModExamples LANGUAGES CXX)

if(MSVC)
    # Keep example native MODs independent of the player's VC++ runtime version.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "The native MOD examples require Windows x86 (-A Win32).")
endif()

set(PAL4MODS_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(NOT EXISTS "${PAL4MODS_INCLUDE_DIR}/pal4mods/host.h")
    set(PAL4MODS_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../include")
endif()

function(add_mod_example target folder)
    add_library(${target} SHARED "${folder}/entry.cpp" "${folder}/exports.def")
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_include_directories(${target} PRIVATE "${PAL4MODS_INCLUDE_DIR}")
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    endif()
endfunction()

add_mod_example(p4mod_native examples/native)
add_mod_example(p4mod_panel examples/panel)
