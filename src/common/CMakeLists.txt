qpk_add_module(qpk_common
  src/error_code.cpp
  src/ipc.cpp
  src/log.cpp
  src/strings.cpp
)

target_include_directories(qpk_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(qpk_common PUBLIC advapi32 shell32 shlwapi)
