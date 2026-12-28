# Shared compiler / linker flags (MSVC v143, C++20).
# Call hail_hydra_set_target_flags(<target>) for every project target.

option(HAIL_HYDRA_WERROR "Treat compiler warnings as errors" ON)

function(hail_hydra_set_target_flags target)
  target_compile_features(${target} PRIVATE cxx_std_20)
  if(MSVC)
    target_compile_options(${target} PRIVATE
      /utf-8
      /permissive-
      /W4
      /Zc:__cplusplus
      /Zc:preprocessor
      /EHsc
    )
    if(HAIL_HYDRA_WERROR)
      target_compile_options(${target} PRIVATE /WX)
    endif()
    # C++20: make std::format / __cplusplus accurate and use conforming preprocessor.
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()
