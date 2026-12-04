cmake_minimum_required(VERSION 3.16)
# CMake 4 removed compatibility with cmake_minimum_required(<3.5) used by some
# fetched dependencies (doctest 2.4.x); opt back in explicitly.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.0)
  set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()
project(slotfill VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(MSVC)
  add_compile_options(/W3 /EHsc /utf-8)
else()
  add_compile_options(-Wall -Wextra -Wpedantic)
  # Self-contained binaries (no MinGW runtime DLLs needed on PATH).
  add_link_options(-static-libgcc -static-libstdc++ -static)
endif()

include(FetchContent)
# Dependencies are fetched from pinned upstream releases with hashes.
# If CMake's downloader cannot reach the network, set DEPS_CACHE_DIR to a
# directory holding the pre-downloaded archives (scripts/fetch_deps.sh).
set(DEPS_CACHE_DIR "" CACHE PATH "Directory with pre-downloaded dependency archives")
if(DEPS_CACHE_DIR)
  set(JSON_URL "${DEPS_CACHE_DIR}/json.tar.xz")
  set(HTTPLIB_URL "${DEPS_CACHE_DIR}/httplib.zip")
  set(DOCTEST_URL "${DEPS_CACHE_DIR}/doctest.zip")
else()
  set(JSON_URL "https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz")
  set(HTTPLIB_URL "https://github.com/yhirose/cpp-httplib/archive/refs/tags/v0.15.3.zip")
  set(DOCTEST_URL "https://github.com/doctest/doctest/archive/refs/tags/v2.4.11.zip")
endif()
FetchContent_Declare(json
  URL ${JSON_URL} URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_Declare(httplib
  URL ${HTTPLIB_URL} URL_HASH SHA256=ead4fe8f6c9cba406c82dc55e3ed49174b43b643e3418a43311d00739637fbf4)
FetchContent_Declare(doctest
  URL ${DOCTEST_URL} URL_HASH SHA256=6745e17682d6e2be1ea31ec8bf1814a3d7cb17d61d120e5f2ee5a075926634ad)
FetchContent_MakeAvailable(json httplib doctest)

add_library(slotfill_core
  src/types.cpp
  src/normalize.cpp
  src/money_date.cpp
  src/schema.cpp
  src/parser.cpp
  src/validate.cpp
  src/confidence.cpp
  src/evidence.cpp
  src/model.cpp
  src/pipeline.cpp
  src/batch.cpp
  src/store.cpp
  src/metrics.cpp
)
target_include_directories(slotfill_core PUBLIC include)
target_link_libraries(slotfill_core PUBLIC nlohmann_json::nlohmann_json)

add_library(slotfill_http src/http_model.cpp)
target_include_directories(slotfill_http PUBLIC include)
target_link_libraries(slotfill_http PUBLIC slotfill_core httplib)

add_executable(slotfill apps/slotfill_cli.cpp)
target_link_libraries(slotfill PRIVATE slotfill_core slotfill_http)

add_executable(slotfill_tests
  tests/main.cpp
  tests/test_normalize.cpp
  tests/test_schema.cpp
  tests/test_parser.cpp
  tests/test_validate.cpp
  tests/test_confidence.cpp
  tests/test_evidence.cpp
  tests/test_model_fixture.cpp
  tests/test_pipeline_integration.cpp
  tests/test_metrics.cpp
  tests/test_store.cpp
)
target_link_libraries(slotfill_tests PRIVATE slotfill_core slotfill_http doctest::doctest)

enable_testing()
add_test(NAME unit_tests COMMAND slotfill_tests)
