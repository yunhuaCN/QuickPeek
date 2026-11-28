include(FetchContent)

# ---------------------------------------------------------------------------
# Dear ImGui (MIT) - UI drawing, DX11 + Win32 backends
# ---------------------------------------------------------------------------
FetchContent_Declare(
  imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.8
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(qpk_imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
)
target_include_directories(qpk_imgui PUBLIC
  ${imgui_SOURCE_DIR}
  ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(qpk_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(qpk_imgui PUBLIC d3d11 dxgi d3dcompiler dwmapi imm32)
target_compile_features(qpk_imgui PUBLIC cxx_std_17)

# ---------------------------------------------------------------------------
# Catch2 (BSL-1.0) - unit tests, only when tests are enabled
# ---------------------------------------------------------------------------
if(QPK_BUILD_TESTS)
  FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.5.4
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()

# ---------------------------------------------------------------------------
# PDFium (BSD-3-Clause) - optional prebuilt binaries, enable with -DQPK_ENABLE_PDFIUM=ON
# ---------------------------------------------------------------------------
if(QPK_ENABLE_PDFIUM)
  FetchContent_Declare(
    pdfium
    URL https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-win-x64.tgz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(pdfium)
  message(STATUS "PDFium headers: ${pdfium_SOURCE_DIR}/include")
endif()

# ---------------------------------------------------------------------------
# libarchive (BSD-2-Clause) - optional, expected from vcpkg or system prefix
# ---------------------------------------------------------------------------
if(QPK_ENABLE_ARCHIVE)
  find_package(LibArchive REQUIRED)
endif()
