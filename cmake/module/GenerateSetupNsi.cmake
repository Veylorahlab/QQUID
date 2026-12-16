# Copyright (c) 2023-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

function(generate_setup_nsi)
  set(abs_top_srcdir ${PROJECT_SOURCE_DIR})
  set(abs_top_builddir ${PROJECT_BINARY_DIR})
  set(CLIENT_URL ${PROJECT_HOMEPAGE_URL})
  set(CLIENT_TARNAME "quidpay")
  set(QUIDPAY_WRAPPER_NAME "quidpay")
  set(QUIDPAY_GUI_NAME "quidpay-qt")
  set(QUIDPAY_DAEMON_NAME "quidpayd")
  set(QUIDPAY_CLI_NAME "quidpay-cli")
  set(QUIDPAY_TX_NAME "quidpay-tx")
  set(QUIDPAY_WALLET_TOOL_NAME "quidpay-wallet")
  set(QUIDPAY_TEST_NAME "test_quidpay")
  set(EXEEXT ${CMAKE_EXECUTABLE_SUFFIX})
  configure_file(${PROJECT_SOURCE_DIR}/share/setup.nsi.in ${PROJECT_BINARY_DIR}/quidpay-win64-setup.nsi USE_SOURCE_PERMISSIONS @ONLY)
endfunction()
