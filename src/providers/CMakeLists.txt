file(GLOB_RECURSE QPK_PROVIDER_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

if(NOT QPK_PROVIDER_SOURCES)
  message(FATAL_ERROR "No provider sources found under src/providers/src")
endif()

qpk_add_module(qpk_providers ${QPK_PROVIDER_SOURCES})

target_include_directories(qpk_providers
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(qpk_providers PUBLIC
  qpk_preview
  windowscodecs
  ole32
  oleaut32
  dwrite
  d2d1
  propsys
  mfplat
  mfreadwrite
  mfuuid
  shlwapi
  version
  user32
  gdi32
)

if(QPK_ENABLE_MARKDOWN AND TARGET qpk_md4c)
  target_link_libraries(qpk_providers PRIVATE qpk_md4c)
  target_compile_definitions(qpk_providers PRIVATE QPK_HAVE_MD4C=1)
endif()

if(QPK_ENABLE_PDFIUM AND TARGET qpk_pdfium)
  target_link_libraries(qpk_providers PRIVATE qpk_pdfium)
  target_compile_definitions(qpk_providers PRIVATE QPK_HAVE_PDFIUM=1)
endif()

if(QPK_ENABLE_ARCHIVE AND TARGET LibArchive::LibArchive)
  target_link_libraries(qpk_providers PRIVATE LibArchive::LibArchive)
  target_compile_definitions(qpk_providers PRIVATE QPK_HAVE_LIBARCHIVE=1)
endif()
