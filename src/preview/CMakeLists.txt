add_library(qpk_preview INTERFACE)
target_include_directories(qpk_preview INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(qpk_preview INTERFACE qpk_common qpk_imgui)
