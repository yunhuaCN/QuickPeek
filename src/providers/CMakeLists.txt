qpk_add_module(qpk_providers
  src/registry.cpp
  src/image_provider.cpp
  src/text_provider.cpp
  src/metadata_provider.cpp
)

target_include_directories(qpk_providers PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(qpk_providers PUBLIC qpk_preview windowscodecs ole32 oleaut32)
