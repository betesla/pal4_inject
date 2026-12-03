include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
set(SDL_SHARED OFF CACHE BOOL "Build SDL as a shared library")
set(SDL_STATIC ON CACHE BOOL "Build SDL as a static library")
set(SDL_INSTALL OFF CACHE BOOL "Install SDL as a separate product")
set(SDL_TESTS OFF CACHE BOOL "Build SDL's own tests")
set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build SDL's test library")
# Only SDL's controller and event services are used; PAL4 owns the window and audio.
foreach(subsystem AUDIO VIDEO GPU RENDER CAMERA HAPTIC SENSOR POWER DIALOG TRAY)
    set(SDL_${subsystem} OFF CACHE BOOL "Unused SDL subsystem in PAL4 Inject")
endforeach()

FetchContent_Declare(SDL3
    URL https://www.libsdl.org/release/SDL3-3.4.20.tar.gz
    URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
)
FetchContent_MakeAvailable(SDL3)

add_library(pal4_sdl_gamepad STATIC src/common/sdl_gamepad.cpp)
target_include_directories(pal4_sdl_gamepad PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(pal4_sdl_gamepad PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(pal4_sdl_gamepad PUBLIC SDL3::SDL3-static)
