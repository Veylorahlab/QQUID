# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

# Research only: builds the aggregation prototype with cargo and a test that
# calls it from C++. The node gets two hidden research RPCs (see
# src/CMakeLists.txt); block validation does not use any of this.

find_program(CARGO_EXECUTABLE cargo REQUIRED)
set(QSAGG_DIR ${PROJECT_SOURCE_DIR}/contrib/signature-aggregation)
set(QSAGG_TARGET_DIR ${CMAKE_CURRENT_BINARY_DIR}/cargo)
set(QSAGG_LIB ${QSAGG_TARGET_DIR}/release/libqsagg.a)

file(GLOB_RECURSE QSAGG_SOURCES CONFIGURE_DEPENDS ${QSAGG_DIR}/src/*.rs)
add_custom_command(
  OUTPUT ${QSAGG_LIB}
  COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${QSAGG_TARGET_DIR}
          ${CARGO_EXECUTABLE} build --release --lib --locked
  WORKING_DIRECTORY ${QSAGG_DIR}
  DEPENDS ${QSAGG_SOURCES} ${QSAGG_DIR}/Cargo.toml ${QSAGG_DIR}/Cargo.lock
  COMMENT "Building the signature aggregation prototype with cargo"
  VERBATIM
)
add_custom_target(qsagg_build DEPENDS ${QSAGG_LIB})

add_library(qsagg STATIC IMPORTED GLOBAL)
set_target_properties(qsagg PROPERTIES IMPORTED_LOCATION ${QSAGG_LIB})
add_dependencies(qsagg qsagg_build)
target_include_directories(qsagg INTERFACE ${QSAGG_DIR}/include)
target_link_libraries(qsagg INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m)

add_library(quidpay_sigagg STATIC EXCLUDE_FROM_ALL sigagg.cpp)
target_link_libraries(quidpay_sigagg PUBLIC core_interface qsagg)

add_executable(test_sigagg test_sigagg.cpp)
target_link_libraries(test_sigagg PRIVATE core_interface quidpay_sigagg quidpay_quantum quidpay_crypto quidpay_util)
