# QuickPeek test suite (Catch2 v3.x).
#
# The test executable links the real qpk_common / qpk_providers static modules
# and exercises pure routing, path normalisation, encoding detection, archive
# limits, error mapping and the qpk-1 IPC frame codec. No decoder, window or
# COM shell session is required for the bulk of the cases; the shortcut test
# initialises COM itself on its own thread.

# Catch2 is populated by FetchContent in cmake/Dependencies.cmake; its
# Catch2::Catch2WithMain target is available directly, no find_package needed.

add_executable(qpk_tests
  test_routing.cpp
  test_path.cpp
  test_shortcut.cpp
  test_encoding.cpp
  test_archive_limits.cpp
  test_error_code.cpp
  test_ipc.cpp
)

target_link_libraries(qpk_tests PRIVATE
  qpk_common
  qpk_providers
  Catch2::Catch2WithMain
)

# md4c is linked privately into qpk_providers; when it is compiled in, the
# final static link needs the same symbols from the test executable.
if(TARGET qpk_md4c)
  target_link_libraries(qpk_tests PRIVATE qpk_md4c)
endif()

qpk_set_target_options(qpk_tests)

include(Catch)
catch_discover_tests(qpk_tests)
