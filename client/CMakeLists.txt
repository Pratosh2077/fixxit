cmake_minimum_required(VERSION 3.24)
project(fixit VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# reproc runs other programs (the compiler, later the debugger) on every OS.
# Pinned to one exact commit (v14.2.7) so everyone builds the same code.
include(FetchContent)
if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW) # avoids a warning about file times in downloads
endif()
set(REPROC++ ON)
FetchContent_Declare(
  reproc
  GIT_REPOSITORY https://github.com/DaanDeMeyer/reproc.git
  GIT_TAG 06034a7fca1ec46eddb4997f7764db89380c5216
)

# nlohmann/json reads and writes JSON. The hash makes sure everyone gets exactly this file.
FetchContent_Declare(
  json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
)

# cpr sends the request to our server. Pinned to one exact commit (1.15.1).
# It uses the curl library: macOS has one built in, elsewhere cpr builds its own.
FetchContent_Declare(
  cpr
  GIT_REPOSITORY https://github.com/libcpr/cpr.git
  GIT_TAG 3139b2682f0b1d6af8c7ae48cf400f9d9988deec
)
if(APPLE)
  set(CPR_USE_SYSTEM_CURL ON)
endif()
set(BUILD_SHARED_LIBS OFF) # put the libraries inside fixit, so it is one file
set(CPR_ENABLE_INSTALL OFF)
set(CPR_CURL_USE_LIBPSL OFF) # only needed for cookies
# Extra curl parts that we do not use. Without them the build is faster.
set(CURL_ZLIB OFF CACHE STRING "")
set(CURL_BROTLI OFF CACHE STRING "")
set(CURL_ZSTD OFF CACHE STRING "")
set(USE_NGHTTP2 OFF CACHE BOOL "")
set(USE_LIBIDN2 OFF CACHE BOOL "")
set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "")
set(BUILD_MISC_DOCS OFF CACHE BOOL "")

FetchContent_MakeAvailable(reproc json cpr)

# Put the collector scripts inside the fixit program, so users have nothing extra to install.
# CMake runs again by itself when a script changes.
set(COLLECTORS ${CMAKE_CURRENT_SOURCE_DIR}/../collector)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  ${COLLECTORS}/fixit_collect_gdb.py ${COLLECTORS}/fixit_collect_lldb.py)
file(READ ${COLLECTORS}/fixit_collect_gdb.py GDB_COLLECTOR_TEXT)
file(READ ${COLLECTORS}/fixit_collect_lldb.py LLDB_COLLECTOR_TEXT)
configure_file(src/collector_script.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/collector_script.cpp @ONLY)

# Turned on after the libraries so that only our own code gets extra warnings.
add_compile_options(-Wall -Wextra)

# The fixit program
add_executable(fixit
  src/main.cpp src/args.cpp src/compile.cpp src/consent.cpp src/display.cpp src/platform.cpp
  src/process.cpp src/request.cpp src/run.cpp src/server.cpp src/verify.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/collector_script.cpp)
target_include_directories(fixit PRIVATE src)
target_compile_definitions(fixit PRIVATE FIXIT_VERSION="${PROJECT_VERSION}")
target_link_libraries(fixit PRIVATE reproc++ nlohmann_json::nlohmann_json cpr::cpr)

# Tests: run with "ctest --test-dir build"
enable_testing()
find_package(Threads REQUIRED)

add_executable(test_args tests/test_args.cpp src/args.cpp)
target_include_directories(test_args PRIVATE src)
add_test(NAME args COMMAND test_args)

add_executable(test_display tests/test_display.cpp src/display.cpp)
target_include_directories(test_display PRIVATE src)
add_test(NAME display COMMAND test_display)

add_executable(test_platform tests/test_platform.cpp src/platform.cpp)
target_include_directories(test_platform PRIVATE src)
add_test(NAME platform COMMAND test_platform)

add_executable(test_request tests/test_request.cpp src/request.cpp)
target_include_directories(test_request PRIVATE src)
target_link_libraries(test_request PRIVATE nlohmann_json::nlohmann_json)
add_test(NAME request COMMAND test_request)

add_executable(test_consent tests/test_consent.cpp src/consent.cpp)
target_include_directories(test_consent PRIVATE src)
add_test(NAME consent COMMAND test_consent)

add_executable(test_server tests/test_server.cpp src/server.cpp)
target_include_directories(test_server PRIVATE src)
target_link_libraries(test_server PRIVATE nlohmann_json::nlohmann_json cpr::cpr)
add_test(NAME server COMMAND test_server)

add_executable(test_verify tests/test_verify.cpp src/compile.cpp src/process.cpp src/run.cpp
  src/verify.cpp ${CMAKE_CURRENT_BINARY_DIR}/collector_script.cpp)
target_include_directories(test_verify PRIVATE src)
target_link_libraries(test_verify PRIVATE reproc++ nlohmann_json::nlohmann_json Threads::Threads)
add_test(NAME verify COMMAND test_verify)

add_executable(test_compile tests/test_compile.cpp src/compile.cpp src/process.cpp)
target_include_directories(test_compile PRIVATE src)
target_link_libraries(test_compile PRIVATE reproc++ Threads::Threads)
add_test(NAME compile COMMAND test_compile ${CMAKE_CURRENT_SOURCE_DIR}/../tests/programs)

# Runs all test programs in the debugger. LLDB also works on Linux, so if it is installed,
# the part for macOS is tested there too.
add_executable(test_run tests/test_run.cpp src/compile.cpp src/process.cpp src/run.cpp
  ${CMAKE_CURRENT_BINARY_DIR}/collector_script.cpp)
target_include_directories(test_run PRIVATE src)
target_link_libraries(test_run PRIVATE reproc++ nlohmann_json::nlohmann_json Threads::Threads)
set(PROGRAMS ${CMAKE_CURRENT_SOURCE_DIR}/../tests/programs)
if(NOT APPLE)
  add_test(NAME run_gdb COMMAND test_run ${PROGRAMS} gdb)
endif()
find_program(LLDB lldb)
if(APPLE OR LLDB)
  add_test(NAME run_lldb COMMAND test_run ${PROGRAMS} lldb)
endif()

# Runs the real fixit program against a small fake server.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME fixit COMMAND Python3::Interpreter
  ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_fixit.py $<TARGET_FILE:fixit> ${PROGRAMS})
