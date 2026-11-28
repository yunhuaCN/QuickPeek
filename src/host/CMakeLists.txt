file(GLOB_RECURSE QPK_HOST_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

if(NOT QPK_HOST_SOURCES)
  message(FATAL_ERROR "No host sources found under src/host/src")
endif()

add_executable(QuickPeek.Host WIN32 ${QPK_HOST_SOURCES})
qpk_set_target_options(QuickPeek.Host)

target_include_directories(QuickPeek.Host PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(QuickPeek.Host PRIVATE
  qpk_common
  qpk_preview
  qpk_providers
  d3d11
  dxgi
  d3dcompiler
  dxguid
  dwmapi
  dcomp
  uxtheme
  user32
  gdi32
  shcore
  ole32
  oleaut32
  windowscodecs
  dwrite
  shell32
  shlwapi
  psapi
  advapi32
)

set_target_properties(QuickPeek.Host PROPERTIES
  OUTPUT_NAME "QuickPeek.Host"
  LINK_FLAGS "/ENTRY:wWinMainCRTStartup")
