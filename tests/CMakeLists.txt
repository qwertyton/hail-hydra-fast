add_executable(hail_hydra_tests
  main.cpp
  smoke_test.cpp
  test_core.cpp
  test_vision.cpp
  test_adb_client.cpp
  test_cli.cpp
  test_ocr.cpp
  test_automation_death_savepoint.cpp
  test_automation_interrupt_prompt.cpp
  test_automation_popup_repeat.cpp
  test_automation_resist_soldier.cpp
  test_automation_stop.cpp
  test_automation_quest_tracking.cpp
  test_automation_login_layout.cpp
  test_template_health.cpp
  test_automation_engine.cpp
  test_harvest_ipc.cpp
  test_harvest_mode.cpp
  test_harvest_cli.cpp
  test_gui_flow.cpp
  test_phase6.cpp
  test_updater.cpp
)

target_link_libraries(hail_hydra_tests PRIVATE
  hail_hydra_core
  doctest::doctest
)

target_compile_definitions(hail_hydra_tests PRIVATE
  HAIL_HYDRA_TESTS_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  HAIL_HYDRA_DIST_DIR="${CMAKE_SOURCE_DIR}/dist"
  HAIL_HYDRA_UPDATER_PATH="$<TARGET_FILE:hail-hydra-updater>"
)
add_dependencies(hail_hydra_tests hail-hydra-updater)

target_compile_options(hail_hydra_tests PRIVATE
  $<$<CXX_COMPILER_ID:MSVC>:/wd4275>  # doctest/OpenCV headers are not ours
)

hail_hydra_set_target_flags(hail_hydra_tests)

set_target_properties(hail_hydra_tests PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

add_test(NAME hail_hydra_tests COMMAND hail_hydra_tests)

# Tiny fake adb.exe helper for process/auto transport tests.
add_executable(fake_adb fake_adb.cpp)
set_target_properties(fake_adb PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
add_dependencies(hail_hydra_tests fake_adb)
target_compile_definitions(hail_hydra_tests PRIVATE
  HAIL_HYDRA_FAKE_ADB_PATH="$<TARGET_FILE:fake_adb>"
)


