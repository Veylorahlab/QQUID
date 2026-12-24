# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

# Builds the aggregate signature proof library with cargo, its C++ wrapper,
# and a test that calls it. Block validation uses it to check proved blocks
# (see sigagg/commitment.h); the node also gets hidden research RPCs (see
# src/CMakeLists.txt).

find_program(CARGO_EXECUTABLE cargo)
if(NOT CARGO_EXECUTABLE)
  message(FATAL_ERROR "cargo (Rust 1.85 or later) is needed for the aggregate signature proof library. Install it from https://rustup.rs, or configure with -DWITH_SIGAGG=OFF for a build that rejects proved blocks.")
endif()
set(QSAGG_DIR ${PROJECT_SOURCE_DIR}/contrib/signature-aggregation)
set(QSAGG_TARGET_DIR ${CMAKE_CURRENT_BINARY_DIR}/cargo)

# The Rust target: the host's, or for cross builds one derived from the C
# compiler's target triple. Set QSAGG_RUST_TARGET to override.
set(QSAGG_RUST_TARGET "" CACHE STRING "Rust target triple for the proof library (empty: derive it)")
set(qsagg_target "${QSAGG_RUST_TARGET}")
if(NOT qsagg_target AND CMAKE_CROSSCOMPILING)
  set(c_triple "${CMAKE_C_COMPILER_TARGET}")
  if(NOT c_triple)
    get_filename_component(cc_name "${CMAKE_C_COMPILER}" NAME)
    string(REGEX REPLACE "-(gcc|clang|cc)(-[0-9.]+)?(\\.exe)?$" "" c_triple "${cc_name}")
  endif()
  if(c_triple MATCHES "^x86_64-.*mingw32")
    set(qsagg_target x86_64-pc-windows-gnu)
  elseif(c_triple MATCHES "^(x86_64)-apple-darwin")
    set(qsagg_target x86_64-apple-darwin)
  elseif(c_triple MATCHES "^(arm64|aarch64)-apple-darwin")
    set(qsagg_target aarch64-apple-darwin)
  elseif(c_triple MATCHES "^aarch64-.*linux")
    set(qsagg_target aarch64-unknown-linux-gnu)
  elseif(c_triple MATCHES "^arm.*-linux-gnueabihf")
    set(qsagg_target armv7-unknown-linux-gnueabihf)
  elseif(c_triple MATCHES "^(i[3-6]86)-.*linux")
    set(qsagg_target i686-unknown-linux-gnu)
  elseif(c_triple MATCHES "^riscv64-.*linux")
    set(qsagg_target riscv64gc-unknown-linux-gnu)
  elseif(c_triple MATCHES "^powerpc64le-.*linux")
    set(qsagg_target powerpc64le-unknown-linux-gnu)
  elseif(c_triple MATCHES "^s390x-.*linux")
    set(qsagg_target s390x-unknown-linux-gnu)
  else()
    message(FATAL_ERROR "No Rust target known for '${c_triple}'; set QSAGG_RUST_TARGET.")
  endif()
endif()
if(NOT qsagg_target AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$" AND CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(qsagg_target i686-unknown-linux-gnu)
endif()

set(qsagg_cargo_args build --release --lib --locked)
# The library's threads are invisible to the thread and memory sanitizers.
if(SANITIZERS MATCHES "thread|memory")
  list(APPEND qsagg_cargo_args --no-default-features)
endif()
if(qsagg_target)
  list(APPEND qsagg_cargo_args --target ${qsagg_target})
  set(QSAGG_OUT ${QSAGG_TARGET_DIR}/${qsagg_target}/release)
else()
  set(QSAGG_OUT ${QSAGG_TARGET_DIR}/release)
endif()
if(MSVC)
  set(QSAGG_LIB ${QSAGG_OUT}/qsagg.lib)
else()
  set(QSAGG_LIB ${QSAGG_OUT}/libqsagg.a)
endif()
set(qsagg_rustflags "")
if(SIGAGG_NATIVE_CPU)
  string(APPEND qsagg_rustflags " -C target-cpu=native")
endif()
# Match a static MSVC run-time library.
if(MSVC AND NOT CMAKE_MSVC_RUNTIME_LIBRARY MATCHES "DLL")
  string(APPEND qsagg_rustflags " -C target-feature=+crt-static")
endif()
string(STRIP "${qsagg_rustflags}" qsagg_rustflags)
if(qsagg_target)
  message(STATUS "Proof library: Rust target ${qsagg_target}")
else()
  message(STATUS "Proof library: Rust host target")
endif()

file(GLOB_RECURSE QSAGG_SOURCES CONFIGURE_DEPENDS ${QSAGG_DIR}/src/*.rs)
add_custom_command(
  OUTPUT ${QSAGG_LIB}
  COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${QSAGG_TARGET_DIR} "RUSTFLAGS=${qsagg_rustflags}"
          ${CARGO_EXECUTABLE} ${qsagg_cargo_args}
  WORKING_DIRECTORY ${QSAGG_DIR}
  DEPENDS ${QSAGG_SOURCES} ${QSAGG_DIR}/Cargo.toml ${QSAGG_DIR}/Cargo.lock
  COMMENT "Building the aggregate signature proof library with cargo"
  VERBATIM
)
add_custom_target(qsagg_build DEPENDS ${QSAGG_LIB})

add_library(qsagg STATIC IMPORTED GLOBAL)
set_target_properties(qsagg PROPERTIES IMPORTED_LOCATION ${QSAGG_LIB})
add_dependencies(qsagg qsagg_build)
target_include_directories(qsagg INTERFACE ${QSAGG_DIR}/include)
# System libraries the Rust standard library needs.
if(WIN32)
  target_link_libraries(qsagg INTERFACE ws2_32 userenv ntdll bcrypt advapi32 kernel32)
elseif(APPLE)
  target_link_libraries(qsagg INTERFACE Threads::Threads m)
else()
  target_link_libraries(qsagg INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m)
endif()

add_library(quidpay_sigagg STATIC EXCLUDE_FROM_ALL sigagg.cpp)
target_link_libraries(quidpay_sigagg PUBLIC core_interface qsagg)

if(BUILD_TESTS)
  add_executable(test_sigagg test_sigagg.cpp)
  target_link_libraries(test_sigagg PRIVATE core_interface quidpay_sigagg quidpay_quantum quidpay_crypto quidpay_util)
  add_test(NAME test_sigagg COMMAND test_sigagg)
endif()
