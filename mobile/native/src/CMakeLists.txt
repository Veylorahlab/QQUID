# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

# Builds libqpwallet: the node's own post-quantum key derivation and signing
# code (src/pq), wrapped in the small C interface declared in qpwallet.h.
# The same file is used for Android (through Gradle) and for the desktop test
# build. The iOS build compiles the same sources through ios/sources; keep
# the two lists in step (ios/make_forwarders.py regenerates that side).

cmake_minimum_required(VERSION 3.22)
project(qpwallet LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

get_filename_component(QP_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../../src" ABSOLUTE)
set(QP_PQ "${QP_SRC}/pq")

set(QP_PQ_C_SOURCES
  ${QP_PQ}/fips202.c
  ${QP_PQ}/falcon512.c
  ${QP_PQ}/falcon1024.c
  ${QP_PQ}/mldsa44.c
  ${QP_PQ}/mldsa65.c
  ${QP_PQ}/mldsa87.c
  ${QP_PQ}/slhdsa128s.c
)
foreach(dir falcon-512 falcon-1024)
  foreach(f codec common fft fpr keygen pqclean rng sign vrfy)
    list(APPEND QP_PQ_C_SOURCES ${QP_PQ}/${dir}/${f}.c)
  endforeach()
endforeach()
foreach(dir ml-dsa-44 ml-dsa-65 ml-dsa-87)
  foreach(f ntt packing poly polyvec reduce rounding sign symmetric-shake)
    list(APPEND QP_PQ_C_SOURCES ${QP_PQ}/${dir}/${f}.c)
  endforeach()
endforeach()

set(QP_SLH_SOURCES
  ${QP_PQ}/slh-dsa/slh_dsa.c
  ${QP_PQ}/slh-dsa/slh_shake.c
  ${QP_PQ}/slh-dsa/slh_sha2.c
  ${QP_PQ}/slh-dsa/sha3_api.c
  ${QP_PQ}/slh-dsa/sha3_f1600.c
  ${QP_PQ}/slh-dsa/sha2_256.c
  ${QP_PQ}/slh-dsa/sha2_512.c
)
# Same symbol renaming the node build applies to these files.
set_source_files_properties(${QP_SLH_SOURCES} PROPERTIES
  COMPILE_OPTIONS "-include;${QP_PQ}/slh-dsa/quidpay_slh_rename.h")

add_library(qpwallet SHARED
  qpwallet.cpp
  qpw_random.cpp
  ${QP_PQ_C_SOURCES}
  ${QP_SLH_SOURCES}
  ${QP_PQ}/pqhd_kdf.cpp
  ${QP_PQ}/pqhd_keygen.cpp
  ${QP_SRC}/crypto/sha256.cpp
  ${QP_SRC}/crypto/sha512.cpp
  ${QP_SRC}/crypto/hmac_sha512.cpp
  ${QP_SRC}/support/cleanse.cpp
  ${QP_SRC}/support/lockedpool.cpp
)
target_include_directories(qpwallet PRIVATE ${QP_SRC} ${QP_PQ} ${CMAKE_CURRENT_SOURCE_DIR})
# The portable SHA-256 is enough here and keeps the source list the same on
# every processor.
target_compile_definitions(qpwallet PRIVATE DISABLE_OPTIMIZED_SHA256)
target_compile_options(qpwallet PRIVATE -O2 -fstack-protector-strong)
if(ANDROID)
  # Required for devices with 16 KB memory pages.
  target_link_options(qpwallet PRIVATE "-Wl,-z,max-page-size=16384")
endif()
