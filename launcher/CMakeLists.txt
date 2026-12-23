# N+ Recomp launcher: unpacks the game and DLC zips, builds the recomp,
# edits graphics settings and starts the game.
#
# Built by build_launcher.bat (Windows). It uses the SDL3 and Dear ImGui
# copies that ship inside the vendored ReXGlue SDK.

cmake_minimum_required(VERSION 3.25)
project(nplus_launcher LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Release builds (made by .github/workflows/release.yml) download the source of
# their own version and build it in an install folder. A local build leaves these
# empty and builds the source tree it sits in.
option(NPLUS_RELEASE "Build the standalone release launcher" OFF)
set(NPLUS_VERSION "dev" CACHE STRING "Release version without the leading v")
set(NPLUS_REPO "HawKDesigns/n-Overclocked" CACHE STRING "GitHub owner/repo the releases come from")
set(NPLUS_SOURCE_URL "" CACHE STRING "URL of this release's source zip")
set(NPLUS_SOURCE_SHA256 "" CACHE STRING "SHA-256 of that zip")
if (NPLUS_RELEASE AND (NPLUS_SOURCE_URL STREQUAL "" OR NOT NPLUS_SOURCE_SHA256 MATCHES "^[0-9a-f]+$"))
  message(FATAL_ERROR "NPLUS_RELEASE needs NPLUS_SOURCE_URL and a lowercase hex NPLUS_SOURCE_SHA256")
endif ()

# One self-contained exe: the C++ runtime is linked in.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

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
  src/release.cpp
  src/sha256.cpp
  src/stfs_package.cpp)
if (WIN32)
  string(REGEX MATCHALL "[0-9]+" NPLUS_VERSION_PARTS "${NPLUS_VERSION}.0.0.0.0")
  list(GET NPLUS_VERSION_PARTS 0 NPLUS_V0)
  list(GET NPLUS_VERSION_PARTS 1 NPLUS_V1)
  list(GET NPLUS_VERSION_PARTS 2 NPLUS_V2)
  list(GET NPLUS_VERSION_PARTS 3 NPLUS_V3)
  configure_file(res/launcher.rc.in "${CMAKE_CURRENT_BINARY_DIR}/launcher.rc" @ONLY)
  target_sources(nplus_launcher PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/launcher.rc")
  target_link_libraries(nplus_launcher PRIVATE shell32)
endif ()
target_include_directories(nplus_launcher PRIVATE src)
target_link_libraries(nplus_launcher PRIVATE launcher_imgui)
target_compile_definitions(nplus_launcher PRIVATE
  NPLUS_VERSION="${NPLUS_VERSION}" NPLUS_REPO="${NPLUS_REPO}"
  NPLUS_SOURCE_URL="${NPLUS_SOURCE_URL}" NPLUS_SOURCE_SHA256="${NPLUS_SOURCE_SHA256}")
if (NOT NPLUS_RELEASE)
  # Lets a local build find its tree even when started from elsewhere. Left out of
  # releases, which would otherwise carry the build machine's folder names.
  target_compile_definitions(nplus_launcher PRIVATE NPLUS_ROOT_HINT="${NPLUS_ROOT}")
endif ()
if (WIN32)
  target_compile_definitions(nplus_launcher PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif ()

# Put the launcher in the repository root so it finds game/, dlc/ and project/.
set_target_properties(nplus_launcher PROPERTIES
  OUTPUT_NAME "NPlusLauncher"
  RUNTIME_OUTPUT_DIRECTORY "${NPLUS_ROOT}"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE "${NPLUS_ROOT}"
  RUNTIME_OUTPUT_DIRECTORY_DEBUG "${NPLUS_ROOT}")
