# Copyright (c) 2026 The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

# Builds libqpaypow: the node's yespower code (src/crypto/yespower) behind one
# C function, for the pool server in contrib/pool.

cmake_minimum_required(VERSION 3.22)
project(qpaypow LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(QP_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../../../src" ABSOLUTE)

add_library(qpaypow SHARED
  qpaypow.c
  ${QP_SRC}/crypto/yespower/yespower-opt.c
  ${QP_SRC}/crypto/yespower/sha256.c
)
target_include_directories(qpaypow PRIVATE ${QP_SRC})
