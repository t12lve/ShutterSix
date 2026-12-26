cmake_minimum_required(VERSION 3.20)

project(ShutterSix VERSION 0.11.2 LANGUAGES C CXX)

# One version source: project(VERSION) (+ prerelease suffix) -> build/gen/version.h, used by code, version.rc and packaging.
set(VICECAM_VERSION_SUFFIX "")
configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/gen/version.h" @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/gen")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Enforce static MSVC runtime (/MT in Release, /MTd in Debug) across all targets
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

include(FetchContent)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(minhook)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.93.1
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_dx12 STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp"
)
target_include_directories(imgui_dx12 PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)
# The backend would poll XInput itself (through our hook, and stalling on empty slots).
target_compile_definitions(imgui_dx12 PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

# Vendored miniz (for tinyexr ZIP compression) compiled cleanly with warnings suppressed.
add_library(s6_miniz STATIC
    third_party/tinyexr/deps/miniz/miniz.c
)
target_include_directories(s6_miniz PUBLIC third_party/tinyexr/deps/miniz)
if(MSVC)
    target_compile_options(s6_miniz PRIVATE /W0)
endif()

set(S6_THIRD_PARTY_DIRS
    third_party
    third_party/vise
    third_party/reshade
    third_party/tinyexr
    third_party/tinyexr/deps/miniz
    third_party/stb
    third_party/nlohmann
)

set(VICECAM_DEFS WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)

# ----------------------------------------------------------------------------
# Target 1: ShutterSix.asi (Core Camera Runtime, VISE + Standalone + DX12 UI)
# ----------------------------------------------------------------------------
add_library(ShutterSix SHARED
    src/dllmain.cpp
    src/backend.h
    src/tick_arbiter.h
    src/backend.cpp
    src/config.h
    src/config.cpp
    src/keybinds.h
    src/keybinds.cpp
    src/camera.h
    src/camera.cpp
    src/hotsample.h
    src/hotsample.cpp
    src/waypoints.h
    src/waypoints.cpp
    src/ipc/shuttersix_ipc.h
    src/ipc/ipc_channel.h
    src/ipc/ipc_channel.cpp
    src/optics/focal_math.h
    src/optics/dlss_nr_presets.h
    src/paths/spline_path.h
    src/paths/spline_path.cpp
    src/paths/shot_presets.h
    src/paths/shot_presets.cpp
    src/lights/light_rig.h
    src/lights/light_rig.cpp
    src/world/scene_preset.h
    src/world/scene_preset.cpp
    src/world/stage.h
    src/world/stage.cpp
    src/world/pose_catalog.h
    src/world/weapon_hold.h
    src/world/ped_catalog.h
    src/world/situations.h
    src/world/studio_cast.h
    src/world/studio_cast.cpp
    src/world/real_box.h
    src/world/real_box.cpp
    src/mcp/mcp_framing.h
    src/mcp/mcp_bridge.h
    src/mcp/mcp_bridge.cpp
    src/lut/cube_lut.h
    src/lut/cube_lut.cpp
    src/ui/rangefinder_style.h
    src/ui/rangefinder_style.cpp
    src/ui/rangefinder_ui.h
    src/ui/rangefinder_ui.cpp
    src/ui/stage_tab.h
    src/ui/stage_tab.cpp
    src/ui/drawer_state.h
    src/rage/vise_sdk.h
    src/rage/fault_guard.h
    src/rage/fault_guard.cpp
    src/rage/inline_hook.h
    src/rage/inline_hook.cpp
    src/rage/script_scheduler.h
    src/rage/photo_cam.h
    src/rage/photo_pause.h
    src/rage/time_fold.h
    src/rage/rage_runtime.h
    src/rage/photo_cam.cpp
    src/rage/ped_spawn.h
    src/rage/ped_spawn.cpp
    src/rage/material.h
    src/rage/shadow_light.h
    src/rage/material.cpp
    src/rage/shadow_light.cpp
    src/rage/rage_runtime.cpp
    src/rage_cam_session.h
    src/rage_cam_session.cpp
    src/freecam.h
    src/freecam.cpp
    src/input.h
    src/input.cpp
    src/inspector.h
    src/inspector.cpp
    src/overlay.h
    src/overlay.cpp
    src/update_check.h
    src/update_check.cpp
    src/dxgi_hook.h
    src/dxgi_hook.cpp
    src/vtable_indices.h
    src/vtable_check.c
    ${CMAKE_CURRENT_BINARY_DIR}/gen/version.h
    src/version.rc
)

set_target_properties(ShutterSix PROPERTIES
    C_STANDARD 11
    COMPILE_WARNING_AS_ERROR ON
    OUTPUT_NAME "ShutterSix"
    PREFIX ""
    SUFFIX ".asi"
)

target_include_directories(ShutterSix PRIVATE src ${S6_THIRD_PARTY_DIRS})
target_compile_definitions(ShutterSix PRIVATE ${VICECAM_DEFS})
if(MSVC)
    target_compile_options(ShutterSix PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()

target_link_libraries(ShutterSix PRIVATE
    minhook
    imgui_dx12
    d3d12.lib
    dxgi.lib
    dxguid.lib
    winhttp.lib
    delayimp.lib
)
# Direct3D and WinHTTP are bound only after the host has loaded (see dllmain.cpp / update_check.cpp).
target_link_options(ShutterSix PRIVATE /DELAYLOAD:d3d12.dll /DELAYLOAD:dxgi.dll /DELAYLOAD:winhttp.dll)

# ----------------------------------------------------------------------------
# Target 2: ShutterSix_Pipe.addon64 (Optional ReShade 6.8+ Companion Add-on)
# ----------------------------------------------------------------------------
add_library(ShutterSix_Pipe SHARED
    src/pipe/pipe_state.h
    src/pipe/pipe_dlss_nr.h
    src/pipe/pipe_dlss_nr.cpp
    src/pipe/pipe_game_ui.h
    src/pipe/pipe_game_ui.cpp
    src/pipe/pipe_lut_upload.h
    src/pipe/pipe_lut_upload.cpp
    src/pipe/pipe_capture.h
    src/pipe/pipe_capture.cpp
    src/pipe/pipe_dx12_ui.h
    src/pipe/pipe_dx12_ui.cpp
    src/pipe/pipe_runtime_filter.h
    src/pipe/pipe_viewport.h
    src/pipe/pipe_main.cpp
    src/config.h
    src/config.cpp
    src/keybinds.h
    src/keybinds.cpp
    src/ipc/shuttersix_ipc.h
    src/ipc/ipc_channel.h
    src/ipc/ipc_channel.cpp
    src/optics/focal_math.h
    src/optics/dlss_nr_presets.h
    src/lut/cube_lut.h
    src/lut/cube_lut.cpp
    src/capture/tiff_writer.h
    src/capture/tiff_writer.cpp
    src/capture/exr_writer.h
    src/capture/exr_writer.cpp
    src/capture/png_writer.h
    src/capture/png_writer.cpp
    src/capture/cutout_mask.h
    src/capture/cutout_mask.cpp
    src/capture/capture_bundle.h
    src/capture/capture_bundle.cpp
    src/ui/rangefinder_style.h
    src/ui/rangefinder_style.cpp
    src/ui/rangefinder_ui.h
    src/ui/rangefinder_ui.cpp
    src/ui/stage_tab.h
    src/ui/stage_tab.cpp
    src/ui/drawer_state.h
    src/world/stage.h
    src/world/stage.cpp
)

set_target_properties(ShutterSix_Pipe PROPERTIES
    COMPILE_WARNING_AS_ERROR ON
    OUTPUT_NAME "ShutterSix_Pipe"
    PREFIX ""
    SUFFIX ".addon64"
)

target_include_directories(ShutterSix_Pipe PRIVATE
    src
    ${S6_THIRD_PARTY_DIRS}
)
target_compile_definitions(ShutterSix_Pipe PRIVATE ${VICECAM_DEFS})
if(MSVC)
    target_compile_options(ShutterSix_Pipe PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()

# Owns an isolated ImGuiContext* inside reshade_present (zero conflict with ReShade's internal ImGui).
target_link_libraries(ShutterSix_Pipe PRIVATE
    s6_miniz
    minhook
    imgui_dx12
    d3d12.lib
    dxgi.lib
)

# ----------------------------------------------------------------------------
# Target 3: ShutterSixTestHost.exe (Local DX12 test host, never packaged)
# ----------------------------------------------------------------------------
add_executable(ShutterSixTestHost WIN32 tests/dx12_test_host.cpp)
target_compile_definitions(ShutterSixTestHost PRIVATE ${VICECAM_DEFS})
set_target_properties(ShutterSixTestHost PROPERTIES COMPILE_WARNING_AS_ERROR ON)
if(MSVC)
    target_compile_options(ShutterSixTestHost PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()
target_link_libraries(ShutterSixTestHost PRIVATE d3d12.lib dxgi.lib)
add_dependencies(ShutterSixTestHost ShutterSix)

# ----------------------------------------------------------------------------
# Target 4: shuttersix_tests.exe (Upstream + ShutterSix Unit Tests)
# ----------------------------------------------------------------------------
enable_testing()
add_executable(shuttersix_tests
    tests/vicecam_tests.cpp
    tests/shuttersix_unit_tests.h
    tests/shuttersix_unit_tests.cpp
    tests/stage_tests.cpp
    src/backend.cpp
    src/config.cpp
    src/keybinds.cpp
    src/camera.cpp
    src/hotsample.cpp
    src/waypoints.cpp
    src/ipc/ipc_channel.cpp
    src/paths/spline_path.cpp
    src/paths/shot_presets.cpp
    src/lights/light_rig.cpp
    src/world/scene_preset.cpp
    src/world/stage.cpp
    src/world/studio_cast.cpp
    src/world/real_box.cpp
    src/lut/cube_lut.cpp
    src/lut/starter_luts.cpp
    src/capture/tiff_writer.cpp
    src/capture/exr_writer.cpp
    src/capture/png_writer.cpp
    src/capture/cutout_mask.cpp
    src/capture/capture_bundle.cpp
    src/rage/fault_guard.cpp
    src/rage/inline_hook.cpp
    src/rage/photo_cam.cpp
    src/rage/ped_spawn.cpp
    src/rage/material.cpp
    src/rage/shadow_light.cpp
    src/rage/rage_runtime.cpp
    src/rage_cam_session.cpp
    src/update_check.cpp
)
target_include_directories(shuttersix_tests PRIVATE src ${S6_THIRD_PARTY_DIRS})
set_target_properties(shuttersix_tests PROPERTIES COMPILE_WARNING_AS_ERROR ON)
target_compile_definitions(shuttersix_tests PRIVATE ${VICECAM_DEFS})
if(MSVC)
    target_compile_options(shuttersix_tests PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()
target_link_libraries(shuttersix_tests PRIVATE s6_miniz winhttp.lib)
add_test(NAME shuttersix_tests COMMAND shuttersix_tests)
