add_executable(QuickPeek.Core WIN32
  main.cpp
  selection.cpp
  selection_hooks.cpp
  broker.cpp
  config.cpp
  tray.cpp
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
  advapi32
  uuid
)

set_target_properties(QuickPeek.Core PROPERTIES OUTPUT_NAME "QuickPeek.Core")
