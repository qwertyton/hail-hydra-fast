# Runtime asset helpers.
#
# Assets (templates, harvest templates, bot/ocr.ps1, example accounts, ...) are
# copied from the reference project into dist/ by scripts/sync-assets.ps1, not
# by the build. These helpers only handle files that live in this repository.

# Copy a file next to the built executables (dist/) at build time.
function(hail_hydra_copy_to_dist target)
  set(options)
  set(oneValueArgs DESTINATION)
  set(multiValueArgs FILES)
  cmake_parse_arguments(HH "" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
  if(NOT HH_DESTINATION)
    set(HH_DESTINATION ".")
  endif()
  foreach(f IN LISTS HH_FILES)
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist/${HH_DESTINATION}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${f}" "${CMAKE_SOURCE_DIR}/dist/${HH_DESTINATION}"
      COMMENT "Copying ${f} to dist/${HH_DESTINATION}"
    )
  endforeach()
endfunction()
