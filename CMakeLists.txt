cmake_minimum_required(VERSION 3.28)

project(QuickPeek VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "QuickPeek targets Windows 10 1809+ only.")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerOptions)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(QPK_BUILD_TESTS "Build unit and integration tests" ON)
option(QPK_ENABLE_MARKDOWN "Enable Markdown rendering via md4c" ON)
option(QPK_ENABLE_PDFIUM "Enable PDF preview via prebuilt PDFium" OFF)
option(QPK_ENABLE_ARCHIVE "Enable archive preview via libarchive" OFF)
option(QPK_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)

include(Dependencies)

add_subdirectory(src)

if(QPK_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

message(STATUS "QuickPeek ${PROJECT_VERSION} | tests=${QPK_BUILD_TESTS} pdfium=${QPK_ENABLE_PDFIUM} archive=${QPK_ENABLE_ARCHIVE}")
