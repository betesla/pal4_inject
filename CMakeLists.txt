cmake_minimum_required(VERSION 3.19)
project(pal4_inject VERSION 0.3.4 LANGUAGES CXX)

# Public branding is separate from stable internal target, payload, config, and IPC names.
set(PAL4PLUS_LAUNCHER_BASENAME "PAL4Mods")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PAL4_INJECT_BUILD_TESTS "Build PAL4 inject tests" ON)
option(PAL4_INJECT_ENABLE_DEV_PUBLISH "Auto-publish build outputs into a local PAL4 install layout." OFF)
set(PAL4_INJECT_DEV_PUBLISH_ROOT "I:/Games/original" CACHE PATH
    "Target PAL4 install root used by dev auto-publish. Leave empty to disable.")

if(NOT WIN32)
    message(FATAL_ERROR "pal4_inject requires Windows.")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "pal4_inject requires a 32-bit / Win32 generator.")
endif()

include(cmake/sdl_gamepad.cmake)

set(PAL4_INJECT_IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
if(NOT EXISTS "${PAL4_INJECT_IMGUI_DIR}/imgui.cpp")
    message(FATAL_ERROR
        "Dear ImGui is missing. Run: git submodule update --init third_party/imgui")
endif()

add_library(pal4_inject_imgui STATIC
    ${PAL4_INJECT_IMGUI_DIR}/imgui.cpp
    ${PAL4_INJECT_IMGUI_DIR}/imgui_draw.cpp
    ${PAL4_INJECT_IMGUI_DIR}/imgui_tables.cpp
    ${PAL4_INJECT_IMGUI_DIR}/imgui_widgets.cpp
    ${PAL4_INJECT_IMGUI_DIR}/backends/imgui_impl_dx9.cpp
    ${PAL4_INJECT_IMGUI_DIR}/backends/imgui_impl_win32.cpp
)
target_include_directories(pal4_inject_imgui PUBLIC
    ${PAL4_INJECT_IMGUI_DIR}
    ${PAL4_INJECT_IMGUI_DIR}/backends
)
target_link_libraries(pal4_inject_imgui PUBLIC d3d9 dwmapi gdi32)
target_compile_definitions(pal4_inject_imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

set(PAL4_INJECT_REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(_PAL4_INJECT_DEFAULT_PAL4_RE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/vendor/pal4_re")
if(NOT EXISTS "${_PAL4_INJECT_DEFAULT_PAL4_RE_ROOT}/rebuild/include" AND
   EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../pal4_re/rebuild/include")
    set(_PAL4_INJECT_DEFAULT_PAL4_RE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../pal4_re")
endif()
set(PAL4_INJECT_PAL4_RE_ROOT "${_PAL4_INJECT_DEFAULT_PAL4_RE_ROOT}" CACHE PATH
    "PAL4 reverse-engineering source root containing rebuild/include.")
if(NOT EXISTS "${PAL4_INJECT_PAL4_RE_ROOT}/rebuild/include/pal4/runtime_layouts.h")
    message(FATAL_ERROR
        "PAL4_INJECT_PAL4_RE_ROOT does not contain rebuild/include/pal4/runtime_layouts.h")
endif()

set(PAL4_INJECT_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(PAL4_INJECT_BUILD_INFO_HEADER ${PAL4_INJECT_GENERATED_DIR}/pal4inject_build_info.h)

function(pal4_inject_add_dev_publish target destination_dir destination_name)
    if(NOT PAL4_INJECT_ENABLE_DEV_PUBLISH)
        return()
    endif()
    if(PAL4_INJECT_DEV_PUBLISH_ROOT STREQUAL "")
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${destination_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${target}>"
            "${destination_dir}/${destination_name}"
        VERBATIM
    )
endfunction()

add_custom_target(pal4_inject_build_info ALL
    COMMAND ${CMAKE_COMMAND}
        -DVERSION=v${PROJECT_VERSION}
        -DOUTPUT=${PAL4_INJECT_BUILD_INFO_HEADER}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/generate_build_info.cmake
    BYPRODUCTS ${PAL4_INJECT_BUILD_INFO_HEADER}
    COMMENT "Generating PAL4 inject build info"
)

add_library(pal4_inject_common STATIC
    src/common/vr_comfort.cpp
    src/common/vr_math.cpp
    src/common/aspect_ratio_layout.cpp
    src/common/borderless_window.cpp
    src/common/host_display_settings.cpp
    src/common/bug_report.cpp
    src/common/camera_pitch_guard.cpp
    src/common/camera_unlock_patch.cpp
    src/common/cegui_font_resync.cpp
    src/common/cegui_widescreen.cpp
    src/common/crash_capture.cpp
    src/common/dpi_awareness.cpp
    src/common/dialogue_voice_volume.cpp
    src/common/gamepad.cpp
    src/common/four_party_layout.cpp
    src/common/hook_inventory.cpp
    src/common/inject_feature_catalog.cpp
    src/common/inject_settings.cpp
    src/common/input_logic.cpp
    src/common/input_queue.cpp
    src/common/launcher.cpp
    src/common/loose_file_overlay.cpp
    src/common/memory_debug.cpp
    src/common/protocol.cpp
    src/common/runtime_paths.cpp
    src/common/script_mode_override.cpp
    src/common/ui_coordinate_space.cpp
    src/common/ui_input_plan.cpp
    src/common/ui_snapshot.cpp
    src/common/types.cpp
    src/common/widescreen_ui_layout.cpp
)
target_include_directories(pal4_inject_common
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${PAL4_INJECT_GENERATED_DIR}
        ${PAL4_INJECT_PAL4_RE_ROOT}/rebuild/include
)
target_link_libraries(pal4_inject_common PUBLIC advapi32 user32)
add_dependencies(pal4_inject_common pal4_inject_build_info)

add_library(pal4_inject_runtime_core STATIC
    src/runtime/background_window_hooks.cpp
    src/runtime/battle_ui_layout_hooks.cpp
    src/runtime/bink_video_hooks.cpp
    src/runtime/bootstrap.cpp
    src/runtime/cegui_font_hooks.cpp
    src/runtime/d3d9_quality_hooks.cpp
    src/runtime/borderless_window_runtime.cpp
    src/runtime/dialogue_voice_osd.cpp
    src/runtime/four_party_provider.cpp
    src/runtime/gamepad_control_hooks.cpp
    src/runtime/gamepad_runtime.cpp
    src/runtime/cegui_renderer_hooks.cpp
    src/runtime/camera_hooks.cpp
    src/runtime/camera_unlock.cpp
    src/runtime/combat_observation_hooks.cpp
    src/runtime/cegui_bindings.cpp
    src/runtime/crash_handler.cpp
    src/runtime/hook_logging.cpp
    src/runtime/hook_manager.cpp
    src/runtime/input_hooks.cpp
    src/runtime/ipc_server.cpp
    src/runtime/legacy_mod_adapters.cpp
    src/runtime/loose_file_load_log.cpp
    src/runtime/loose_file_hooks.cpp
    src/runtime/main_menu_branding_patch.cpp
    src/runtime/media_observation_hooks.cpp
    src/runtime/memory_debug_runtime.cpp
    src/runtime/minimap_hooks.cpp
    src/runtime/mod_overlay.cpp
    src/runtime/mod_session.cpp
    src/runtime/feature_providers.cpp
    src/runtime/mssrsx_abort_hook.cpp
    src/runtime/process_failure_hooks.cpp
    src/runtime/movement_collision_observation_hooks.cpp
    src/runtime/runtime_preferences.cpp
    src/runtime/runtime_state.cpp
    src/runtime/system_message_box_hook.cpp
    src/runtime/ui_snapshot_runtime.cpp
    src/runtime/ui_layout_runtime.cpp
    src/runtime/vr_runtime.cpp
    src/runtime/x86_trampoline.cpp
)
target_include_directories(pal4_inject_runtime_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${PAL4_INJECT_GENERATED_DIR}
        ${PAL4_INJECT_PAL4_RE_ROOT}/rebuild/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime
)
set(PAL4_OPENVR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openvr")
target_include_directories(pal4_inject_runtime_core PUBLIC "${PAL4_OPENVR_DIR}/headers")
target_link_libraries(pal4_inject_runtime_core
    PUBLIC pal4_inject_common advapi32 user32 winmm d3d9 d3d11 dxgi
)
add_dependencies(pal4_inject_runtime_core pal4_inject_build_info)

set(PAL4_OFFICIAL_IMPLEMENTATIONS "")
function(pal4_add_official_mod feature interface provider)
    set(implementation pal4mod_${feature}_implementation)
    set(plugin pal4mod_${feature})
    add_library(${implementation} STATIC ${ARGN})
    target_link_libraries(${implementation} PUBLIC pal4_inject_common)
    target_include_directories(${implementation} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime)
    set(entry_source src/official/feature_entry.cpp)
    if(feature STREQUAL "widescreen")
        set(entry_source src/official/widescreen/entry.cpp)
    endif()
    add_library(${plugin} SHARED ${entry_source} src/official/feature_entry.def)
    target_compile_definitions(${plugin} PRIVATE
        PAL4_FEATURE_ID=${interface} PAL4_FEATURE_IMPLEMENTATION=${provider})
    target_link_libraries(${plugin} PRIVATE ${implementation})
    if(MSVC)
        target_compile_options(${implementation} PRIVATE /W4 /permissive- /FS /utf-8)
        target_compile_options(${plugin} PRIVATE /W4 /permissive- /FS /utf-8)
    endif()
    target_compile_definitions(${implementation} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    set(PAL4_OFFICIAL_IMPLEMENTATIONS ${PAL4_OFFICIAL_IMPLEMENTATIONS} ${implementation} PARENT_SCOPE)
endfunction()

pal4_add_official_mod(dialogue_volume PAL4_FEATURE_DIALOGUE_V1 LegacyDialogueImplementation
    src/official/dialogue_volume/implementation.cpp)
target_compile_definitions(pal4mod_dialogue_volume PRIVATE PAL4_MOD_REGISTER_HOOK=RegisterDialogueSettings)
pal4_add_official_mod(graphics PAL4_FEATURE_GRAPHICS_V1 LegacyGraphicsImplementation
    src/official/graphics/implementation.cpp)
target_compile_definitions(pal4mod_graphics PRIVATE PAL4_FEATURE_GRAPHICS_CONFIG)
pal4_add_official_mod(four_party PAL4_FEATURE_FOUR_PARTY_V1 LegacyFourPartyImplementation
    src/official/four_party/combat.cpp
    src/official/four_party/hud.cpp
    src/runtime/cegui_bindings.cpp)
pal4_add_official_mod(cs_scripts PAL4_FEATURE_CS_V1 LegacyCsImplementation
    src/official/cs_scripts/implementation.cpp)
target_compile_definitions(pal4mod_cs_scripts PRIVATE PAL4_MOD_REGISTER_HOOK=RegisterCsBootstrap)
pal4_add_official_mod(gamepad PAL4_FEATURE_GAMEPAD_V1 LegacyGamepadImplementation
    src/official/gamepad/implementation.cpp
    src/official/gamepad/camera_pitch.cpp
    src/official/gamepad/gamepad_runtime.cpp)
target_link_libraries(pal4mod_gamepad_implementation PRIVATE pal4_sdl_gamepad)
target_compile_definitions(pal4mod_gamepad PRIVATE PAL4_FEATURE_GAMEPAD_CONFIG)
target_include_directories(pal4mod_gamepad PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime)
pal4_add_official_mod(widescreen PAL4_FEATURE_WIDESCREEN_V1 LegacyWidescreenImplementation
    src/official/widescreen/implementation.cpp
    src/official/widescreen/layout.cpp)
pal4_add_official_mod(steamvr PAL4_FEATURE_STEAMVR_V1 LegacySteamVrImplementation
    src/official/steamvr/implementation.cpp src/runtime/vr_session.cpp
    src/official/steamvr/render_engine.cpp
    src/official/steamvr/vr_story_camera.cpp
    src/runtime/vr_eye_target.cpp
    src/runtime/vr_frame_pacing.cpp
    src/runtime/vr_gpu_bridge.cpp
    src/runtime/vr_input.cpp
    src/runtime/hosted_vr_session.cpp
    src/runtime/vr_texture_bridge.cpp)
target_link_libraries(pal4mod_steamvr_implementation PRIVATE pal4_update d3d9 d3d11 dxgi)
target_include_directories(pal4mod_steamvr_implementation PRIVATE "${PAL4_OPENVR_DIR}/headers" "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
target_compile_definitions(pal4mod_steamvr PRIVATE PAL4_MOD_REGISTER_HOOK=RegisterVrSettings)

add_library(pal4_runtime_x86 SHARED
    src/runtime/dll_main.cpp
)
target_link_libraries(pal4_runtime_x86 PRIVATE pal4_inject_runtime_core ${PAL4_OFFICIAL_IMPLEMENTATIONS})
set_target_properties(pal4_runtime_x86 PROPERTIES
    OUTPUT_NAME "runtime"
)
add_custom_command(TARGET pal4_runtime_x86 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${PAL4_OPENVR_DIR}/bin/win32/openvr_api.dll"
        "$<TARGET_FILE_DIR:pal4_runtime_x86>/openvr_api.dll"
    VERBATIM
)
if(PAL4_INJECT_ENABLE_DEV_PUBLISH AND NOT PAL4_INJECT_DEV_PUBLISH_ROOT STREQUAL "")
    add_custom_command(TARGET pal4_runtime_x86 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PAL4_OPENVR_DIR}/bin/win32/openvr_api.dll"
            "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods/openvr_api.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PAL4_OPENVR_DIR}/LICENSE"
            "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods/OPENVR_LICENSE.txt"
        VERBATIM
    )
endif()
pal4_inject_add_dev_publish(
    pal4_runtime_x86
    "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods"
    "runtime.dll"
)

add_library(pal4_update STATIC
    src/launcher/update_manifest.cpp
    src/launcher/update_installer.cpp
    src/launcher/update_client.cpp
)
target_include_directories(pal4_update PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/launcher
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(pal4_update PUBLIC bcrypt winhttp ole32 user32)

add_library(pal4_mod_services STATIC
    src/mods/game_profile.cpp
    src/mods/panel.cpp
    src/mods/store.cpp
)
target_include_directories(pal4_mod_services PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/mods
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)
target_compile_definitions(pal4_mod_services PUBLIC WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(pal4_mod_services PUBLIC pal4_update pal4_inject_imgui pal4_inject_common)
target_link_libraries(pal4_inject_runtime_core PRIVATE pal4_mod_services)

add_library(pal4_launcher_cli STATIC
    src/launcher/bundled_mods.cpp
    src/launcher/game_config.cpp
    src/launcher/game_directory.cpp
    src/launcher/host_cli.cpp
    src/launcher/mod_cli.cpp
)
target_include_directories(pal4_launcher_cli PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/launcher)
target_link_libraries(pal4_launcher_cli PUBLIC pal4_mod_services shell32)

add_library(pal4_d3d9_proxy SHARED src/proxy/d3d9_proxy.cpp src/proxy/d3d9_proxy.def)
target_include_directories(pal4_d3d9_proxy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
set_target_properties(pal4_d3d9_proxy PROPERTIES OUTPUT_NAME "d3d9" ARCHIVE_OUTPUT_NAME "pal4_d3d9_proxy")
target_compile_definitions(pal4_d3d9_proxy PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

add_library(pal4_mod_host SHARED src/runtime/mod_host_entry.cpp src/runtime/mod_host.def)
set_target_properties(pal4_mod_host PROPERTIES OUTPUT_NAME "modhost")
target_compile_definitions(pal4_mod_host PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(pal4_mod_host PRIVATE pal4_inject_runtime_core)


add_executable(pal4_injector_launcher
    src/launcher/imgui_host.cpp
    src/launcher/launcher_development_page.cpp
    src/launcher/launcher_mods_page.cpp
    src/launcher/launcher_ui.cpp
    src/launcher/main.cpp
    src/launcher/launcher_resources.rc
)
target_include_directories(pal4_injector_launcher PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/launcher
)
target_link_libraries(pal4_injector_launcher PRIVATE pal4_inject_common pal4_inject_imgui)
target_link_libraries(pal4_injector_launcher PRIVATE
    gdi32 comdlg32 dwmapi ole32 windowscodecs pal4_launcher_cli pal4_sdl_gamepad)
set_target_properties(pal4_injector_launcher PROPERTIES
    OUTPUT_NAME "${PAL4PLUS_LAUNCHER_BASENAME}"
    WIN32_EXECUTABLE TRUE
)
pal4_inject_add_dev_publish(
    pal4_injector_launcher
    "${PAL4_INJECT_DEV_PUBLISH_ROOT}"
    "${PAL4PLUS_LAUNCHER_BASENAME}.exe"
)
if(MSVC)
    target_link_options(pal4_injector_launcher PRIVATE /ENTRY:mainCRTStartup)
endif()

add_executable(pal4_inject_cli
    src/cli/main.cpp
)
target_link_libraries(pal4_inject_cli PRIVATE pal4_inject_common pal4_launcher_cli)
set_target_properties(pal4_inject_cli PROPERTIES
    OUTPUT_NAME "cli"
)
pal4_inject_add_dev_publish(
    pal4_inject_cli
    "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods"
    "cli.exe"
)

add_executable(pal4_vr_probe src/vr_probe/main.cpp)
target_include_directories(pal4_vr_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime)
target_link_libraries(pal4_vr_probe PRIVATE pal4_inject_runtime_core pal4mod_steamvr_implementation)
set_target_properties(pal4_vr_probe PROPERTIES OUTPUT_NAME "vr_probe")
add_dependencies(pal4_vr_probe pal4_runtime_x86)
pal4_inject_add_dev_publish(
    pal4_vr_probe
    "${PAL4_INJECT_DEV_PUBLISH_ROOT}/mods"
    "vr_probe.exe"
)

if(PAL4_INJECT_BUILD_TESTS)
    enable_testing()
    add_executable(pal4_widescreen_layout_tests tests/widescreen_layout_tests.cpp)
    target_link_libraries(pal4_widescreen_layout_tests PRIVATE pal4mod_widescreen_implementation)
    add_test(NAME pal4_widescreen_layout_tests COMMAND pal4_widescreen_layout_tests)

    add_executable(pal4_gamepad_routing_tests tests/gamepad_routing_tests.cpp)
    target_link_libraries(pal4_gamepad_routing_tests PRIVATE pal4mod_gamepad_implementation)
    add_test(NAME pal4_gamepad_routing_tests COMMAND pal4_gamepad_routing_tests)

    add_executable(pal4_graphics_video_tests tests/graphics_video_tests.cpp)
    target_link_libraries(pal4_graphics_video_tests PRIVATE pal4mod_graphics_implementation)
    add_test(NAME pal4_graphics_video_tests COMMAND pal4_graphics_video_tests)

    add_executable(pal4_game_config_tests tests/game_config_tests.cpp src/launcher/game_config.cpp)
    target_include_directories(pal4_game_config_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/launcher)
    target_link_libraries(pal4_game_config_tests PRIVATE pal4_inject_common)
    add_test(NAME pal4_game_config_tests COMMAND pal4_game_config_tests)

    add_executable(pal4_mod_panel_tests tests/mod_panel_tests.cpp)
    target_link_libraries(pal4_mod_panel_tests PRIVATE pal4_mod_services)
    add_test(NAME pal4_mod_panel_tests COMMAND pal4_mod_panel_tests)
    add_executable(pal4_mod_store_tests tests/mod_store_tests.cpp)
    target_link_libraries(pal4_mod_store_tests PRIVATE pal4_mod_services)
    target_compile_definitions(pal4_mod_store_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    add_test(NAME pal4_mod_store_tests COMMAND pal4_mod_store_tests)
    set_tests_properties(pal4_mod_store_tests PROPERTIES TIMEOUT 150)


    add_executable(pal4_vr_tests tests/vr_tests.cpp)
    target_include_directories(pal4_vr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime)
    target_link_libraries(pal4_vr_tests PRIVATE pal4_inject_runtime_core pal4mod_steamvr_implementation)
    add_test(NAME pal4_vr_tests COMMAND pal4_vr_tests)
    add_executable(pal4_sdl_gamepad_tests tests/sdl_gamepad_virtual_test.cpp)
    target_link_libraries(pal4_sdl_gamepad_tests PRIVATE pal4_sdl_gamepad)
    target_compile_definitions(pal4_sdl_gamepad_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    add_test(NAME pal4_sdl_gamepad_tests COMMAND pal4_sdl_gamepad_tests)
    add_executable(pal4_inject_tests
        tests/inject_tests_main.cpp
        tests/widescreen_profile_fixture.cpp
    )
    target_include_directories(pal4_inject_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/runtime
    )
    target_link_libraries(pal4_inject_tests PRIVATE pal4_inject_runtime_core ${PAL4_OFFICIAL_IMPLEMENTATIONS})
    add_dependencies(pal4_inject_tests pal4_inject_build_info)
    add_test(NAME pal4_inject_tests COMMAND pal4_inject_tests)
    add_test(NAME pal4_release_script_tests
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass
            -File ${CMAKE_CURRENT_SOURCE_DIR}/tests/release_script_tests.ps1
    )
    add_executable(pal4_update_tests tests/update_tests.cpp)
    target_include_directories(pal4_update_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
    target_link_libraries(pal4_update_tests PRIVATE pal4_update)
    target_link_libraries(pal4_update_tests PRIVATE shell32)
    target_compile_definitions(pal4_update_tests PRIVATE PAL4_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_executable(pal4_update_fixture tests/update_fixture.cpp)
    add_dependencies(pal4_update_tests pal4_update_fixture)
    add_test(NAME pal4_update_tests COMMAND pal4_update_tests)
    set_tests_properties(pal4_update_tests PROPERTIES TIMEOUT 180)
endif()

foreach(target
    pal4_vr_probe
    pal4_vr_tests
    pal4_mod_host
    pal4_d3d9_proxy
    pal4_mod_services
    pal4_update
    pal4_update_tests
    pal4_launcher_cli
    pal4_game_config_tests
    pal4_inject_imgui
    pal4_inject_common
    pal4_inject_runtime_core
    pal4_runtime_x86
    pal4_inject_cli
    pal4_injector_launcher
    pal4_inject_tests
)
    if(TARGET ${target})
        if(MSVC)
            target_compile_options(${target} PRIVATE /W4 /permissive- /FS /utf-8)
        else()
            target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
        endif()
        target_compile_definitions(${target} PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
endforeach()
