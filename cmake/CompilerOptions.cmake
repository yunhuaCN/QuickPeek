function(qpk_set_target_options target)
  target_compile_features(${target} PUBLIC cxx_std_20)
  target_compile_definitions(${target} PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
  )
  if(MSVC)
    target_compile_options(${target} PRIVATE
      /W4
      /permissive-
      /utf-8
      /Zc:__cplusplus
      /EHsc
      $<$<BOOL:${QPK_WARNINGS_AS_ERRORS}>:/WX>
    )
    target_compile_options(${target} PRIVATE
      $<$<CONFIG:Release>:/O2>
      $<$<CONFIG:RelWithDebInfo>:/O2>
    )
    target_link_options(${target} PRIVATE
      /DYNAMICBASE /NXCOMPAT /guard:cf
    )
  endif()
endfunction()

function(qpk_add_module target)
  add_library(${target} STATIC ${ARGN})
  qpk_set_target_options(${target})
endfunction()
