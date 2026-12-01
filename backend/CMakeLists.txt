cmake_minimum_required(VERSION 3.20)
project(CityPulseBackend VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---------------------------------------------------------------------------
# Third-party (header-only, downloaded once at configure time, pinned versions)
#   - nlohmann/json : JSON parsing/serialisation
#   - Crow + Asio   : HTTP server (Crow uses standalone Asio)
# SOURCE_SUBDIR points at a folder without a CMakeLists.txt so FetchContent only
# downloads the sources; we add the include paths ourselves.
# ---------------------------------------------------------------------------
# OneDrive locks freshly extracted folders, which makes FetchContent's rename step
# fail with "Access is denied". Keep downloaded sources in a local, non-synced folder.
# (Must run before include(FetchContent), which defines FETCHCONTENT_BASE_DIR itself.)
if(WIN32 AND NOT DEFINED CACHE{FETCHCONTENT_BASE_DIR} AND CMAKE_BINARY_DIR MATCHES "OneDrive" AND DEFINED ENV{LOCALAPPDATA})
  file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/citypulse/deps" _citypulse_deps)
  set(FETCHCONTENT_BASE_DIR "${_citypulse_deps}" CACHE PATH "FetchContent download directory")
  message(STATUS "OneDrive folder detected: dependencies go to ${_citypulse_deps}")
endif()
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

FetchContent_Declare(nlohmann_json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
  SOURCE_SUBDIR _headers_only)
FetchContent_Declare(asio
  URL https://github.com/chriskohlhoff/asio/archive/refs/tags/asio-1-30-2.tar.gz
  SOURCE_SUBDIR _headers_only)
FetchContent_Declare(crow
  URL https://github.com/CrowCpp/Crow/archive/refs/tags/v1.3.4.tar.gz
  SOURCE_SUBDIR _headers_only)
FetchContent_MakeAvailable(nlohmann_json asio crow)

add_library(json_headers INTERFACE)
target_include_directories(json_headers SYSTEM INTERFACE ${nlohmann_json_SOURCE_DIR}/single_include)

add_library(crow_headers INTERFACE)
target_include_directories(crow_headers SYSTEM INTERFACE
  ${crow_SOURCE_DIR}/include
  ${asio_SOURCE_DIR}/asio/include)
target_compile_definitions(crow_headers INTERFACE ASIO_STANDALONE)
find_package(Threads REQUIRED)
target_link_libraries(crow_headers INTERFACE Threads::Threads)
if(WIN32)
  target_compile_definitions(crow_headers INTERFACE _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(crow_headers INTERFACE ws2_32 mswsock)
endif()

# ---------------------------------------------------------------------------
# Core library: data structures, routing, simulation, API handlers (no HTTP)
# ---------------------------------------------------------------------------
add_library(citypulse_core STATIC
  src/HashTable.cpp
  src/MinHeap.cpp
  src/Graph.cpp
  src/Router.cpp
  src/TrafficSimulator.cpp
  src/Api.cpp)
target_include_directories(citypulse_core PUBLIC include)
target_link_libraries(citypulse_core PUBLIC json_headers)

if(MSVC)
  target_compile_options(citypulse_core PRIVATE /W4)
else()
  target_compile_options(citypulse_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Static runtime on MinGW so the .exe runs without the compiler's DLLs on PATH
function(citypulse_static_runtime target)
  if(MINGW)
    target_link_options(${target} PRIVATE -static)
  endif()
endfunction()

# ---------------------------------------------------------------------------
# HTTP server
# ---------------------------------------------------------------------------
add_executable(citypulse_server src/main.cpp)
target_link_libraries(citypulse_server PRIVATE citypulse_core crow_headers)
target_compile_definitions(citypulse_server PRIVATE CITYPULSE_VERSION="${PROJECT_VERSION}")
citypulse_static_runtime(citypulse_server)

# ---------------------------------------------------------------------------
# Tests (ctest)
# ---------------------------------------------------------------------------
enable_testing()
add_executable(citypulse_tests tests/test_main.cpp)
target_link_libraries(citypulse_tests PRIVATE citypulse_core)
target_compile_definitions(citypulse_tests PRIVATE
  CITYPULSE_DATA_FILE="${CMAKE_CURRENT_SOURCE_DIR}/data/network.json")
citypulse_static_runtime(citypulse_tests)
add_test(NAME unit_and_api_tests COMMAND citypulse_tests)
