# N+ Recomp launcher: unpacks the game and DLC zips, builds the recomp,
# edits graphics settings and starts the game.
#
# Built by build_launcher.bat (Windows). It uses the SDL3 and Dear ImGui
# copies that ship inside the vendored ReXGlue SDK.

cmake_minimum_required(VERSION 3.25)
project(nplus_launcher LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(NPLUS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." CACHE PATH "Repository root")
set(REX_THIRDPARTY "${NPLUS_ROOT}/thirdparty/rexglue-sdk/thirdparty")

# SDL3, static so the launcher is one file.
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${REX_THIRDPARTY}/sdl3" sdl3 EXCLUDE_FROM_ALL)

set(IMGUI_DIR "${REX_THIRDPARTY}/imgui")
add_library(launcher_imgui STATIC
  "${IMGUI_DIR}/imgui.cpp"
  "${IMGUI_DIR}/imgui_draw.cpp"
  "${IMGUI_DIR}/imgui_tables.cpp"
  "${IMGUI_DIR}/imgui_widgets.cpp"
  "${IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
  "${IMGUI_DIR}/backends/imgui_impl_sdlrenderer3.cpp")
target_include_directories(launcher_imgui PUBLIC "${IMGUI_DIR}" "${IMGUI_DIR}/backends")
target_link_libraries(launcher_imgui PUBLIC SDL3::SDL3-static)

add_executable(nplus_launcher WIN32
  src/main.cpp
  src/pipeline.cpp
  src/proc_runner.cpp
  src/launcher_config.cpp
  src/stfs_package.cpp)
target_include_directories(nplus_launcher PRIVATE src)
target_link_libraries(nplus_launcher PRIVATE launcher_imgui)
target_compile_definitions(nplus_launcher PRIVATE NPLUS_ROOT_HINT="${NPLUS_ROOT}")
if (WIN32)
  target_compile_definitions(nplus_launcher PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif ()

# Put the launcher in the repository root so it finds game/, dlc/ and project/.
set_target_properties(nplus_launcher PROPERTIES
  OUTPUT_NAME "NPlusLauncher"
  RUNTIME_OUTPUT_DIRECTORY "${NPLUS_ROOT}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${NPLUS_ROOT}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${NPLUS_ROOT}")
