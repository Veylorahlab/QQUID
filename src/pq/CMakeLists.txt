# Copyright (c) 2024-present The Tidecoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

add_library(quidpay_quantum STATIC EXCLUDE_FROM_ALL
  fips202.c
  randombytes.cpp
  falcon512.c
  falcon1024.c
  mldsa44.c
  mldsa65.c
  mldsa87.c
  falcon-512/codec.c
  falcon-512/common.c
  falcon-512/fft.c
  falcon-512/fpr.c
  falcon-512/keygen.c
  falcon-512/pqclean.c
  falcon-512/rng.c
  falcon-512/sign.c
  falcon-512/vrfy.c
  falcon-1024/codec.c
  falcon-1024/common.c
  falcon-1024/fft.c
  falcon-1024/fpr.c
  falcon-1024/keygen.c
  falcon-1024/pqclean.c
  falcon-1024/rng.c
  falcon-1024/sign.c
  falcon-1024/vrfy.c
  ml-dsa-44/ntt.c
  ml-dsa-44/packing.c
  ml-dsa-44/poly.c
  ml-dsa-44/polyvec.c
  ml-dsa-44/reduce.c
  ml-dsa-44/rounding.c
  ml-dsa-44/sign.c
  ml-dsa-44/symmetric-shake.c
  ml-dsa-65/ntt.c
  ml-dsa-65/packing.c
  ml-dsa-65/poly.c
  ml-dsa-65/polyvec.c
  ml-dsa-65/reduce.c
  ml-dsa-65/rounding.c
  ml-dsa-65/sign.c
  ml-dsa-65/symmetric-shake.c
  ml-dsa-87/ntt.c
  ml-dsa-87/packing.c
  ml-dsa-87/poly.c
  ml-dsa-87/polyvec.c
  ml-dsa-87/reduce.c
  ml-dsa-87/rounding.c
  ml-dsa-87/sign.c
  ml-dsa-87/symmetric-shake.c
  ml-kem-1024/cbd.c
  ml-kem-1024/indcpa.c
  ml-kem-1024/kem.c
  ml-kem-1024/ntt.c
  ml-kem-1024/poly.c
  ml-kem-1024/polyvec.c
  ml-kem-1024/reduce.c
  ml-kem-1024/symmetric-shake.c
  ml-kem-1024/verify.c
  x25519/x25519.c
  slhdsa128s.c
  slh-dsa/slh_dsa.c
  slh-dsa/slh_shake.c
  slh-dsa/slh_sha2.c
  slh-dsa/sha3_api.c
  slh-dsa/sha3_f1600.c
  slh-dsa/sha2_256.c
  slh-dsa/sha2_512.c
)
# Quidpay: prefix slhdsa-c's generic global symbol names (sha3, shake, sha2_*).
set_source_files_properties(
  slh-dsa/slh_dsa.c slh-dsa/slh_shake.c slh-dsa/slh_sha2.c slh-dsa/sha3_api.c
  slh-dsa/sha3_f1600.c slh-dsa/sha2_256.c slh-dsa/sha2_512.c
  PROPERTIES COMPILE_OPTIONS
    "$<IF:$<C_COMPILER_ID:MSVC>,/FI${CMAKE_CURRENT_SOURCE_DIR}/slh-dsa/quidpay_slh_rename.h,-include;${CMAKE_CURRENT_SOURCE_DIR}/slh-dsa/quidpay_slh_rename.h>"
)
set_target_properties(quidpay_quantum PROPERTIES
  C_STANDARD 11
  C_STANDARD_REQUIRED ON
)

target_link_libraries(quidpay_quantum
  PRIVATE
    core_interface
    quidpay_util
)

if(SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "Clang")
  # PQ arithmetic intentionally uses unsigned wraparound and rotations.
  # Limit exceptions to those optional integer diagnostics; keep ASan, TSan and
  # all undefined-behavior checks (including signed overflow/shifts) enabled.
  set(pq_integer_ignorelist "${PROJECT_SOURCE_DIR}/test/sanitizer_suppressions/pq_integer")
  add_library(pq_integer_interface INTERFACE)
  try_append_c_flags("-fsanitize-ignorelist=\"${pq_integer_ignorelist}\"" TARGET pq_integer_interface
    RESULT_VAR c_supports_pq_integer_ignorelist
  )
  if(NOT c_supports_pq_integer_ignorelist)
    message(FATAL_ERROR "Clang did not accept the PQ integer sanitizer exceptions.")
  endif()
  target_link_libraries(quidpay_quantum PRIVATE pq_integer_interface)
  get_target_property(pq_sources quidpay_quantum SOURCES)
  foreach(source IN LISTS pq_sources)
    if(source MATCHES "\\.c$")
      set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS "${pq_integer_ignorelist}")
    endif()
  endforeach()
endif()

target_include_directories(quidpay_quantum
  PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)
