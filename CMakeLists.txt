cmake_minimum_required(VERSION 3.25)

include(cmake/Version.cmake)
project(hail_hydra VERSION ${HAIL_HYDRA_VERSION} LANGUAGES CXX)

if(NOT WIN32)
  message(FATAL_ERROR "Hail Hydra C++ targets Windows 10/11 x64 only.")
endif()
enable_language(RC)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerFlags)
include(CopyAssets)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT (/MT, /MTd) to match the vcpkg x64-windows-static triplet.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Generated headers live under build/generated/hail_hydra/.
set(HAIL_HYDRA_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/src/core/version.h.in"
  "${HAIL_HYDRA_GENERATED_DIR}/hail_hydra/version.h"
  @ONLY
)

function(hail_hydra_add_version_resource target internal_name description)
  set(HAIL_HYDRA_RC_NAME "${internal_name}")
  set(HAIL_HYDRA_RC_DESCRIPTION "${description}")
  set(HAIL_HYDRA_RC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/icon_hz.ico")
  set(rc_file "${HAIL_HYDRA_GENERATED_DIR}/version_${target}.rc")
  configure_file("${CMAKE_CURRENT_SOURCE_DIR}/cmake/version.rc.in" "${rc_file}" @ONLY)
  target_sources(${target} PRIVATE "${rc_file}")
endfunction()

find_package(OpenCV CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(cppwinrt CONFIG REQUIRED)
find_package(doctest CONFIG REQUIRED)

# ---------------------------------------------------------------------------
# hail_hydra_core (static library shared by CLI, GUI and tests)
# ---------------------------------------------------------------------------
add_library(hail_hydra_core STATIC
  src/core/version.cpp
  src/core/update.cpp
  src/core/utf8.cpp
  src/core/paths.cpp
  src/core/config.cpp
  src/core/state.cpp
  src/core/accounts.cpp
  src/core/time_util.cpp
  src/core/logging.cpp
  src/core/imgio.cpp
  src/core/screenshots.cpp
  src/device/win_process.cpp
  src/device/adb_client.cpp
  src/device/mumu_device.cpp
  src/vision/vision.cpp
  src/vision/annotate.cpp
  src/ocr/ocr.cpp
  src/bot/actions.cpp
  src/bot/engine.cpp
  src/bot/handlers/popups.cpp
  src/bot/handlers/dialogue.cpp
  src/bot/handlers/class_login.cpp
  src/bot/handlers/quest_guide.cpp
  src/bot/handlers/board_brave.cpp
  src/bot/handlers/wish_forge_pet_photo.cpp
  src/bot/handlers/resist_inventory.cpp
  src/bot/handlers/misc.cpp
  src/cli/roi_picker.cpp
  src/harvest/paths.cpp
  src/harvest/items.cpp
  src/harvest/settings.cpp
  src/harvest/ipc.cpp
  src/harvest/logic.cpp
  src/harvest/worker.cpp
  src/harvest/pick.cpp
  src/gui/settings_form.cpp
  src/gui/harvest_controller.cpp
  src/gui/gui_core.cpp
  src/gui/gui_backend.cpp
)

target_include_directories(hail_hydra_core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${HAIL_HYDRA_GENERATED_DIR}"
)

target_compile_definitions(hail_hydra_core
  PUBLIC
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)

target_link_libraries(hail_hydra_core
  PUBLIC
    nlohmann_json::nlohmann_json
    opencv_core
    opencv_imgproc
    opencv_imgcodecs
    ws2_32
    winhttp
    bcrypt
    user32
    gdi32
    shell32
    Microsoft::CppWinRT
    windowsapp
)

hail_hydra_set_target_flags(hail_hydra_core)

# ---------------------------------------------------------------------------
# hail-hydra.exe (CLI)
# ---------------------------------------------------------------------------
add_executable(hail-hydra
  src/cli/main_cli.cpp
  src/cli/bench.cpp
)
target_link_libraries(hail-hydra PRIVATE
  hail_hydra_core
  user32
  gdi32
)
hail_hydra_set_target_flags(hail-hydra)
hail_hydra_add_version_resource(hail-hydra "hail-hydra" "Hail Hydra CLI")
set_target_properties(hail-hydra PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/dist"
  OUTPUT_NAME "hail-hydra"
)

# ---------------------------------------------------------------------------
# hail-hydra-gui.exe (Win32 GUI, no console)
# ---------------------------------------------------------------------------
add_executable(hail-hydra-gui WIN32
  src/gui/main_gui.cpp
  src/gui/app.cpp
  src/gui/tab_home.cpp
  src/gui/tab_accounts.cpp
  src/gui/tab_settings.cpp
  src/gui/tab_tools.cpp
  src/gui/tab_harvest.cpp
  src/gui/d3d11.cpp
  src/gui/font.cpp
  src/gui/log_view.cpp
  src/gui/gui_updater.cpp
)
target_link_libraries(hail-hydra-gui PRIVATE
  hail_hydra_core
  imgui::imgui
  winhttp
  bcrypt
  user32
  gdi32
  d3d11
  dxgi
  d3dcompiler
  imm32
  shell32
  dwmapi
)
hail_hydra_set_target_flags(hail-hydra-gui)
hail_hydra_add_version_resource(hail-hydra-gui "hail-hydra-gui" "Hail Hydra GUI")
set_target_properties(hail-hydra-gui PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/dist"
  OUTPUT_NAME "hail-hydra-gui"
)

# ---------------------------------------------------------------------------
# hail-hydra-updater.exe (standalone apply helper, run from staging)
# ---------------------------------------------------------------------------
add_executable(hail-hydra-updater WIN32
  src/updater/main_updater.cpp
)
target_include_directories(hail-hydra-updater PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_compile_definitions(hail-hydra-updater PRIVATE
  NOMINMAX
  WIN32_LEAN_AND_MEAN
  UNICODE
  _UNICODE
)
target_link_libraries(hail-hydra-updater PRIVATE
  shell32
  user32
)
hail_hydra_set_target_flags(hail-hydra-updater)
hail_hydra_add_version_resource(hail-hydra-updater "hail-hydra-updater" "Hail Hydra Update Helper")
set_target_properties(hail-hydra-updater PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/dist"
  OUTPUT_NAME "hail-hydra-updater"
)

# ---------------------------------------------------------------------------
# Tests (doctest + CTest)
# ---------------------------------------------------------------------------
enable_testing()
add_subdirectory(tests)
