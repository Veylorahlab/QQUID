# Copyright (c) 2024-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

set(CMAKE_AUTOMOC_MOC_OPTIONS "-p${CMAKE_CURRENT_SOURCE_DIR}")

add_executable(test_quidpay-qt
  apptests.cpp
  optiontests.cpp
  rpcnestedtests.cpp
  test_main.cpp
  uritests.cpp
  util.cpp
  ../../init/quidpay-qt.cpp
)
set_target_properties(test_quidpay-qt PROPERTIES OUTPUT_NAME test_quidpay-qt)

target_link_libraries(test_quidpay-qt
  core_interface
  quidpayqt
  test_util
  quidpay_node
  Boost::headers
  Qt6::Test
)

import_plugins(test_quidpay-qt)

if(ENABLE_WALLET)
  target_sources(test_quidpay-qt
    PRIVATE
      addressbooktests.cpp
      wallettests.cpp
      ../../wallet/test/wallet_test_fixture.cpp
  )
endif()

add_test(NAME test_quidpay-qt
  COMMAND test_quidpay-qt
)
set_tests_properties(test_quidpay-qt PROPERTIES
  RUN_SERIAL TRUE
)
if(WIN32 AND VCPKG_TARGET_TRIPLET)
  # On Windows, vcpkg configures Qt with `-opengl dynamic`, which makes
  # the "minimal" platform plugin unusable due to internal Qt bugs.
  set_tests_properties(test_quidpay-qt PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=windows"
  )
endif()

install_binary_component(test_quidpay-qt INTERNAL)
