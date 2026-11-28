add_executable(QuickPeek.Core WIN32
  main.cpp
  selection.cpp
  host_launcher.cpp
)
qpk_set_target_options(QuickPeek.Core)
target_link_libraries(QuickPeek.Core PRIVATE
  qpk_common
  shell32
  ole32
  oleaut32
  shlwapi
  imm32
  user32
  dwmapi
)

set_target_properties(QuickPeek.Core PROPERTIES OUTPUT_NAME "QuickPeek.Core")
