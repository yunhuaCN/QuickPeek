include(FetchContent)

# Anchor third-party sources on the build tree so parallel worktrees can reuse
# an already populated checkout instead of cloning again.
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "" FORCE)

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
# md4c (MIT) - Markdown parsing for the Markdown preview provider
# ---------------------------------------------------------------------------
if(QPK_ENABLE_MARKDOWN)
  FetchContent_Declare(
    md4c
    GIT_REPOSITORY https://github.com/mity/md4c.git
    GIT_TAG master
    GIT_SHALLOW TRUE
    # Only the sources are consumed: md4c.c is compiled into qpk_md4c directly so
    # the upstream demo/tool targets never enter this build.
    SOURCE_SUBDIR no-cmake-integration
  )
  FetchContent_MakeAvailable(md4c)
  add_library(qpk_md4c STATIC ${md4c_SOURCE_DIR}/src/md4c.c)
  target_include_directories(qpk_md4c PUBLIC ${md4c_SOURCE_DIR}/src)
  target_compile_features(qpk_md4c PUBLIC c_std_11)
endif()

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
#
# Expected layout after extraction: include/ headers, bin/pdfium.dll,
# lib/pdfium.dll.lib. A failed download or an unexpected layout degrades to
# OFF with a warning instead of failing configure, so the default offline
# build still succeeds. Downloaded artifacts live under the build tree only.
# ---------------------------------------------------------------------------
if(QPK_ENABLE_PDFIUM)
  set(_pdfium_root "${FETCHCONTENT_BASE_DIR}/pdfium")
  set(_pdfium_tgz "${FETCHCONTENT_BASE_DIR}/pdfium-win-x64.tgz")

  if(NOT EXISTS "${_pdfium_root}/include/fpdfview.h" AND
     NOT EXISTS "${_pdfium_root}/include/pdfium/fpdfview.h")
    message(STATUS "Downloading optional PDFium prebuilt package...")
    file(DOWNLOAD
      "https://github.com/bblanchon/pdfium-binaries/releases/latest/download/pdfium-win-x64.tgz"
      "${_pdfium_tgz}"
      STATUS _pdfium_dl_status
      TLS_VERIFY ON)
    list(GET _pdfium_dl_status 0 _pdfium_dl_code)
    if(_pdfium_dl_code EQUAL 0)
      file(MAKE_DIRECTORY "${_pdfium_root}")
      execute_process(
        COMMAND "${CMAKE_COMMAND}" -E tar xzf "${_pdfium_tgz}"
        WORKING_DIRECTORY "${_pdfium_root}"
        RESULT_VARIABLE _pdfium_extract_code)
    else()
      set(_pdfium_extract_code 1)
    endif()
  endif()

  find_path(_pdfium_include_dir
    NAMES fpdfview.h
    PATHS "${_pdfium_root}/include" "${_pdfium_root}/include/pdfium" "${_pdfium_root}"
    NO_DEFAULT_PATH)
  find_library(_pdfium_implib
    NAMES pdfium.dll.lib pdfium.lib
    PATHS "${_pdfium_root}/lib" "${_pdfium_root}/lib/x64" "${_pdfium_root}"
    NO_DEFAULT_PATH)
  find_file(_pdfium_dll
    NAMES pdfium.dll
    PATHS "${_pdfium_root}/bin" "${_pdfium_root}/bin/x64" "${_pdfium_root}"
    NO_DEFAULT_PATH)

  if(_pdfium_include_dir AND _pdfium_implib AND _pdfium_dll)
    add_library(qpk_pdfium SHARED IMPORTED)
    set_target_properties(qpk_pdfium PROPERTIES
      IMPORTED_LOCATION "${_pdfium_dll}"
      IMPORTED_IMPLIB "${_pdfium_implib}"
      INTERFACE_INCLUDE_DIRECTORIES "${_pdfium_include_dir}")
    message(STATUS "PDFium enabled from ${_pdfium_root}")
  else()
    message(WARNING "PDFium package unavailable or incomplete; PDF preview stays in degraded mode")
    set(QPK_ENABLE_PDFIUM OFF CACHE BOOL "" FORCE)
  endif()
endif()

# ---------------------------------------------------------------------------
# libarchive (BSD-2-Clause) - optional, expected from vcpkg or system prefix.
# A missing package degrades to OFF with a warning instead of failing configure.
# ---------------------------------------------------------------------------
if(QPK_ENABLE_ARCHIVE)
  find_package(LibArchive QUIET)
  if(LibArchive_FOUND AND TARGET LibArchive::LibArchive)
    message(STATUS "libarchive enabled from system/vcpkg prefix")
  else()
    message(WARNING "libarchive not found; archive preview stays in degraded mode")
    set(QPK_ENABLE_ARCHIVE OFF CACHE BOOL "" FORCE)
  endif()
endif()

message(STATUS "QuickPeek optional components: pdfium=${QPK_ENABLE_PDFIUM} "
  "archive=${QPK_ENABLE_ARCHIVE} markdown=${QPK_ENABLE_MARKDOWN}")
