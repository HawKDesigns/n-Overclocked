# N+ (Xbox 360 / XBLA) static recompilation
#
# Game code:   ReXGlue recompiles assets/default.xex into C++ (generated/default).
# Graphics:    a native Plume renderer (D3D12 or Vulkan) draws the game's effects,
#              which tools/fxconv converts from the game's own .fx files at build time.
# Fallback:    NPLUS_XENOS_FALLBACK keeps ReXGlue's Xenos GPU drivers available as a
#              runtime choice for bring-up and comparison.
#
# The launcher drives this build. By hand:
#   cmake --preset win-amd64
#   cmake --build --preset win-amd64-release

cmake_minimum_required(VERSION 3.25)
project(nplus LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(NPLUS_XENOS_FALLBACK "Ship ReXGlue's Xenos GPU drivers as a runtime fallback renderer" ON)
set(NPLUS_THIRDPARTY "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty" CACHE PATH "Vendored dependencies")
set(NPLUS_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders_out" CACHE PATH
    "Converted game effects written by fxconv (the launcher fills it)")

# ---------------------------------------------------------------- ReXGlue
if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG)
endif ()
rexglue_project(nplus OUTPUT_DIR generated/default)

# ---------------------------------------------------------------- Plume
if (UNIX AND NOT APPLE)
  set(PLUME_SDL3_VULKAN_ENABLED OFF CACHE BOOL "" FORCE)
endif ()
add_subdirectory("${NPLUS_THIRDPARTY}/plume" plume EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------- DXC (offline shader compiler)
if (WIN32)
  set(NPLUS_DXC "${NPLUS_THIRDPARTY}/dxc/bin/x64/dxc.exe")
else ()
  set(NPLUS_DXC "${NPLUS_THIRDPARTY}/dxc/bin/x64/dxc-linux")
endif ()

# Built-in renderer shaders (post-processing): HLSL -> DXIL + SPIR-V -> C headers.
set(NPLUS_BUILTIN_SHADERS
  fullscreen_vs:vs_6_0:VSMain
  present_ps:ps_6_0:PSMain
  fxaa_ps:ps_6_0:PSMain
  cas_ps:ps_6_0:PSMain)
set(_gen "${CMAKE_CURRENT_BINARY_DIR}/shaders_gen")
file(MAKE_DIRECTORY "${_gen}")
set(_shader_headers)
foreach (_entry ${NPLUS_BUILTIN_SHADERS})
  string(REPLACE ":" ";" _parts "${_entry}")
  list(GET _parts 0 _name)
  list(GET _parts 1 _profile)
  list(GET _parts 2 _main)
  set(_src "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/${_name}.hlsl")
  set(_spv_extra)
  if (_profile MATCHES "^vs_")
    set(_spv_extra -fvk-invert-y)
  endif ()
  add_custom_command(
    OUTPUT "${_gen}/${_name}.dxil.h" "${_gen}/${_name}.spirv.h"
    COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${NPLUS_THIRDPARTY}/dxc/lib/x64"
            "${NPLUS_DXC}" -nologo -HV 2021 -O3 -T ${_profile} -E ${_main} "${_src}"
            -Fh "${_gen}/${_name}.dxil.h" -Vn k_${_name}_dxil
    COMMAND "${CMAKE_COMMAND}" -E env "LD_LIBRARY_PATH=${NPLUS_THIRDPARTY}/dxc/lib/x64"
            "${NPLUS_DXC}" -nologo -HV 2021 -O3 -T ${_profile} -E ${_main} "${_src}"
            -spirv -fspv-target-env=vulkan1.1 -fvk-use-dx-layout ${_spv_extra}
            -Fh "${_gen}/${_name}.spirv.h" -Vn k_${_name}_spirv
    DEPENDS "${_src}" "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/common.hlsli"
    COMMENT "Compiling renderer shader ${_name}"
    VERBATIM)
  list(APPEND _shader_headers "${_gen}/${_name}.dxil.h" "${_gen}/${_name}.spirv.h")
endforeach ()
add_custom_target(nplus_builtin_shaders DEPENDS ${_shader_headers})

# ---------------------------------------------------------------- fxconv (host tool)
add_executable(fxconv "${CMAKE_CURRENT_SOURCE_DIR}/../tools/fxconv/fxconv.cpp")
set_target_properties(fxconv PROPERTIES CXX_STANDARD 17)

# ---------------------------------------------------------------- host code
set(NPLUS_HOST_SOURCES
  src/nplus_hooks.cpp
  src/settings.cpp
  src/gfx/renderer.cpp
  src/gfx/formats.cpp
  src/fx/effect_library.cpp
  src/fx/json.cpp
  src/d3d/engine_bridge.cpp
  src/d3d/guest_texture.cpp
  src/mods/achievement_toast.cpp
  src/mods/achievements_page.cpp
  src/mods/costumes.cpp
  src/mods/dangles.cpp
  src/mods/data_patch.cpp
  src/mods/level_backdrops.cpp
  src/mods/level_colours.cpp
  src/mods/level_life.cpp
  src/mods/mod_settings.cpp
  src/mods/profile_saves.cpp
  src/mods/nchar.cpp
  src/mods/setting_overrides.cpp
  src/mods/settings_pages.cpp
  src/mods/settings_rows.cpp
  src/mods/skin_builder.cpp
  src/mods/skins.cpp
  src/mods/trail_sprites.cpp
  src/mods/trails.cpp
  src/mods/deaths.cpp
  src/mods/replays.cpp
  src/mods/press_start.cpp
  src/mods/trailer_mode.cpp
  src/mods/ui_draw.cpp)

# OBJECT and never STATIC: an archive drops the REX_HOOK / REX_EXPORT symbols.
add_library(nplus_common OBJECT ${NPLUS_HOST_SOURCES})
rexglue_setup_host_library(nplus_common)
add_dependencies(nplus_common nplus_builtin_shaders)
target_include_directories(nplus_common PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${_gen}"
  "${NPLUS_THIRDPARTY}/plume"
  "${NPLUS_THIRDPARTY}/rexglue-sdk/thirdparty/stb")
target_link_libraries(nplus_common PRIVATE plume)
target_compile_definitions(nplus_common PRIVATE
  NPLUS_XENOS_FALLBACK=$<BOOL:${NPLUS_XENOS_FALLBACK}>)

if (WIN32)
  add_executable(nplus WIN32 src/main.cpp)
else ()
  add_executable(nplus src/main.cpp)
endif ()
target_include_directories(nplus PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src" "${NPLUS_THIRDPARTY}/plume")
target_compile_definitions(nplus PRIVATE NPLUS_XENOS_FALLBACK=$<BOOL:${NPLUS_XENOS_FALLBACK}>)

if (NPLUS_XENOS_FALLBACK)
  rexglue_setup_target(nplus)
else ()
  # Native-only build: the Xenos GPU driver modules are not copied next to the game.
  rexglue_setup_target(nplus EXCLUDE rexgpu-xenos-d3d12 rexgpu-xenos-vulkan)
endif ()
target_link_libraries(nplus PRIVATE nplus_common plume)
if (WIN32)
  # Plume's D3D12 backend calls these but leaves linking them to the application.
  target_link_libraries(nplus PRIVATE d3d12 dxgi dxguid)
endif ()
if (UNIX AND NOT APPLE)
  # Plume's Vulkan backend presents through Xlib on Linux (development builds).
  find_package(X11 REQUIRED)
  target_link_libraries(nplus PRIVATE X11::X11)
endif ()

# Converted effects ship next to the executable.
add_custom_command(TARGET nplus POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:nplus>/shaders"
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${NPLUS_SHADER_DIR}" "$<TARGET_FILE_DIR:nplus>/shaders"
  VERBATIM)
if (WIN32)
  add_custom_command(TARGET nplus POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${NPLUS_THIRDPARTY}/dxc/bin/x64/dxil.dll" "$<TARGET_FILE_DIR:nplus>"
    VERBATIM)
endif ()
