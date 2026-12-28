add_executable(hail_hydra_tests
  main.cpp
  smoke_test.cpp
)

target_link_libraries(hail_hydra_tests PRIVATE
  hail_hydra_core
  doctest::doctest
)

hail_hydra_set_target_flags(hail_hydra_tests)

add_test(NAME hail_hydra_tests COMMAND hail_hydra_tests)
