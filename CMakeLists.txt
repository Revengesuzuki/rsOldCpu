cmake_minimum_required(VERSION 3.20)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
project(rsoldcpu VERSION 3.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
if(MSVC)
  # one file without a runtime to install, and no newer instructions than any x64 CPU has
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options(/utf-8)
endif()

include(FetchContent)
foreach(option ZYDIS_BUILD_TOOLS ZYDIS_BUILD_EXAMPLES ZYDIS_BUILD_SHARED_LIB ZYDIS_BUILD_DOXYGEN
               ZYDIS_BUILD_TESTS ZYCORE_BUILD_SHARED_LIB ZYCORE_BUILD_EXAMPLES ZYCORE_BUILD_TESTS)
  set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
FetchContent_Declare(zycore URL https://codeload.github.com/zyantific/zycore-c/tar.gz/refs/tags/v1.5.2
  URL_HASH SHA256=943f91eb9ab2a8cc01ab9f8b785e769a273502071e0ee8011cdfcaad93947cec
  SOURCE_SUBDIR none) # only the path is needed, Zydis builds it
FetchContent_MakeAvailable(zycore)
set(ZYAN_ZYCORE_PATH "${zycore_SOURCE_DIR}" CACHE PATH "" FORCE)
FetchContent_Declare(zydis URL https://codeload.github.com/zyantific/zydis/tar.gz/refs/tags/v4.1.1
  URL_HASH SHA256=45c6d4d499a1cc80780f7834747c637509777c01dca1e98c5e7c0bfaccdb1514)
FetchContent_MakeAvailable(zydis)
find_package(Threads REQUIRED)

add_library(rsoldcpu_core STATIC src/pe.cpp src/isa.cpp src/names.cpp src/disasm.cpp src/tracking.cpp
  src/levels.cpp src/symbols.cpp src/package.cpp src/inflate.cpp src/report.cpp
  src/pretend.cpp src/run.cpp)
target_include_directories(rsoldcpu_core PUBLIC src)
target_link_libraries(rsoldcpu_core PUBLIC Zydis)
add_executable(rsoldcpu src/main.cpp)
if(MSVC)
  target_sources(rsoldcpu PRIVATE src/rsoldcpu.manifest) # paths of more than 260 characters
elseif(WIN32)
  target_link_options(rsoldcpu PRIVATE -municode -static)
endif()
target_compile_definitions(rsoldcpu PRIVATE RSOLDCPU_VERSION="${PROJECT_VERSION}")
target_link_libraries(rsoldcpu PRIVATE rsoldcpu_core Threads::Threads)
foreach(t rsoldcpu_core rsoldcpu)
  if(MSVC)
    target_compile_options(${t} PRIVATE /W4)
  else()
    target_compile_options(${t} PRIVATE -Wall -Wextra)
  endif()
endforeach()

option(RSOLDCPU_TESTS "Build the tests" ON)
if(RSOLDCPU_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
