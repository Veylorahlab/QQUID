# Copyright (c) 2023-present The Bitcoin Core developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.

include(AddWindowsResources)

configure_file(${PROJECT_SOURCE_DIR}/cmake/quidpay-build-config.h.in quidpay-build-config.h USE_SOURCE_PERMISSIONS @ONLY)
target_include_directories(core_interface INTERFACE
  ${CMAKE_CURRENT_BINARY_DIR}
  ${CMAKE_CURRENT_SOURCE_DIR}
)

#=============================
# Subprojects
#=============================
# Subprojects include subdirectories that do or could have tests
# and/or benchmark binaries, such as all subtrees and univalue.
# These need to be included before CMAKE_*_OUTPUT_DIRECTORY variables
# are set, so output locations of subproject tests and libraries are
# not overridden.
include(../cmake/crc32c.cmake)
include(../cmake/leveldb.cmake)
include(../cmake/minisketch.cmake)
add_subdirectory(univalue)
if (ENABLE_IPC AND NOT WITH_EXTERNAL_LIBMULTIPROCESS)
  include(../cmake/libmultiprocess.cmake)
  add_libmultiprocess(ipc/libmultiprocess)
endif()

# Set top-level target output locations.
if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/bin)
endif()
if(NOT CMAKE_LIBRARY_OUTPUT_DIRECTORY)
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib)
endif()
if(NOT CMAKE_ARCHIVE_OUTPUT_DIRECTORY)
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/lib)
endif()

add_custom_target(generate_build_info
  BYPRODUCTS ${PROJECT_BINARY_DIR}/src/quidpay-build-info.h
  COMMAND ${CMAKE_COMMAND} -DBUILD_INFO_HEADER_PATH=${PROJECT_BINARY_DIR}/src/quidpay-build-info.h -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -P ${PROJECT_SOURCE_DIR}/cmake/script/GenerateBuildInfo.cmake
  COMMENT "Generating quidpay-build-info.h"
  VERBATIM
)
add_library(quidpay_clientversion STATIC EXCLUDE_FROM_ALL
  clientversion.cpp
)
target_link_libraries(quidpay_clientversion
  PRIVATE
    core_interface
)
add_dependencies(quidpay_clientversion generate_build_info)

add_subdirectory(crypto)
add_subdirectory(util)
add_subdirectory(pq)
if(WITH_SIGAGG)
  add_subdirectory(sigagg)
endif()
if(ENABLE_IPC)
  add_subdirectory(ipc)
endif()

add_library(quidpay_consensus STATIC EXCLUDE_FROM_ALL
  arith_uint256.cpp
  consensus/merkle.cpp
  consensus/tx_check.cpp
  hash.cpp
  primitives/block.cpp
  primitives/pureheader.cpp
  primitives/transaction.cpp
  pubkey.cpp
  script/interpreter.cpp
  script/script.cpp
  script/script_error.cpp
  uint256.cpp
)
target_link_libraries(quidpay_consensus
  PRIVATE
    core_interface
    quidpay_crypto
  PUBLIC
    quidpay_quantum
)

if(WITH_ZMQ)
  add_subdirectory(zmq)
endif()

# Home for common functionality shared by different executables and libraries.
# Similar to `quidpay_util` library, but higher-level.
add_library(quidpay_common STATIC EXCLUDE_FROM_ALL
  addresstype.cpp
  auxpow.cpp
  base58.cpp
  bech32.cpp
  chain.cpp
  chainparams.cpp
  chainparamsbase.cpp
  coins.cpp
  common/args.cpp
  common/bloom.cpp
  common/config.cpp
  common/init.cpp
  common/interfaces.cpp
  common/messages.cpp
  common/netif.cpp
  common/pcp.cpp
  common/run_command.cpp
  common/settings.cpp
  common/signmessage.cpp
  common/system.cpp
  common/transaction_rules.cpp
  common/url.cpp
  # Fee-diagram comparison uses consensus's wide integer arithmetic.
  util/feefrac.cpp
  compressor.cpp
  core_read.cpp
  core_write.cpp
  deploymentinfo.cpp
  external_signer.cpp
  init/common.cpp
  kernel/chainparams.cpp
  key.cpp
  key_io.cpp
  merkleblock.cpp
  net_permissions.cpp
  net_types.cpp
  netaddress.cpp
  netbase.cpp
  outputtype.cpp
  policy/feerate.cpp
  policy/policy.cpp
  pow.cpp
  protocol.cpp
  psbt.cpp
  pq/hybrid_kem.cpp
  pq/kem.cpp
  pq/pqhd_kdf.cpp
  pq/pqhd_keygen.cpp
  rpc/rawtransaction_util.cpp
  rpc/request.cpp
  rpc/util.cpp
  scheduler.cpp
  script/descriptor.cpp
  script/miniscript.cpp
  script/parsing.cpp
  script/sign.cpp
  script/signingprovider.cpp
  script/solver.cpp
)
target_link_libraries(quidpay_common
  PRIVATE
    core_interface
    quidpay_consensus
    quidpay_crypto
    quidpay_util
    univalue
    Boost::headers
    $<TARGET_NAME_IF_EXISTS:USDT::headers>
    $<$<PLATFORM_ID:Windows>:ws2_32>
  PUBLIC
    quidpay_quantum
)

include(InstallBinaryComponent)

if(ENABLE_WALLET)
  add_subdirectory(wallet)

  if(BUILD_WALLET_TOOL)
    add_executable(quidpay-wallet
      quidpay-wallet.cpp
      init/quidpay-wallet.cpp
      wallet/wallettool.cpp
    )
    set_target_properties(quidpay-wallet PROPERTIES OUTPUT_NAME quidpay-wallet)
    add_windows_resources(quidpay-wallet quidpay-wallet-res.rc)
    add_windows_application_manifest(quidpay-wallet)
    target_link_libraries(quidpay-wallet
      core_interface
      quidpay_wallet
      quidpay_node
      quidpay_common
      quidpay_util
      Boost::headers
    )
    install_binary_component(quidpay-wallet HAS_MANPAGE)
  endif()
endif()


# P2P and RPC server functionality used by `quidpayd` and `quidpay-qt` executables.
add_library(quidpay_node STATIC EXCLUDE_FROM_ALL
  addrdb.cpp
  addrman.cpp
  banman.cpp
  bip324_pq.cpp
  blockencodings.cpp
  blockfilter.cpp
  consensus/tx_verify.cpp
  dbwrapper.cpp
  deploymentstatus.cpp
  flatfile.cpp
  headerssync.cpp
  httprpc.cpp
  httpserver.cpp
  i2p.cpp
  index/base.cpp
  index/blockfilterindex.cpp
  index/coinstatsindex.cpp
  index/txindex.cpp
  init.cpp
  kernel/chain.cpp
  kernel/checks.cpp
  kernel/coinstats.cpp
  kernel/context.cpp
  kernel/cs_main.cpp
  kernel/disconnected_transactions.cpp
  kernel/mempool_removal_reason.cpp
  mapport.cpp
  net.cpp
  net_processing.cpp
  netgroup.cpp
  node/abort.cpp
  node/blockmanager_args.cpp
  node/blockstorage.cpp
  node/caches.cpp
  node/chainstate.cpp
  node/chainstatemanager_args.cpp
  node/coin.cpp
  node/coins_view_args.cpp
  node/connection_types.cpp
  node/context.cpp
  node/database_args.cpp
  node/eviction.cpp
  node/interface_ui.cpp
  node/interfaces.cpp
  node/kernel_notifications.cpp
  node/mempool_args.cpp
  node/mempool_persist.cpp
  node/mempool_persist_args.cpp
  node/internal_miner.cpp
  node/miner.cpp
  node/mini_miner.cpp
  node/minisketchwrapper.cpp
  node/peerman_args.cpp
  node/psbt.cpp
  node/timeoffsets.cpp
  node/transaction.cpp
  node/txdownloadman_impl.cpp
  node/txorphanage.cpp
  node/txreconciliation.cpp
  node/utxo_snapshot.cpp
  node/warnings.cpp
  noui.cpp
  policy/ephemeral_policy.cpp
  policy/fees.cpp
  policy/fees_args.cpp
  policy/packages.cpp
  policy/rbf.cpp
  policy/settings.cpp
  policy/truc_policy.cpp
  rest.cpp
  rpc/blockchain.cpp
  rpc/auxpow_miner.cpp
  rpc/external_signer.cpp
  rpc/fees.cpp
  rpc/mempool.cpp
  rpc/mining.cpp
  rpc/net.cpp
  rpc/node.cpp
  rpc/output_script.cpp
  rpc/rawtransaction.cpp
  rpc/server.cpp
  rpc/server_util.cpp
  rpc/signmessage.cpp
  rpc/txoutproof.cpp
  script/sigcache.cpp
  torcontrol.cpp
  txdb.cpp
  txgraph.cpp
  txmempool.cpp
  txrequest.cpp
  validation.cpp
  validationinterface.cpp
  versionbits.cpp
  $<$<TARGET_EXISTS:quidpay_wallet>:wallet/init.cpp>
  $<$<NOT:$<TARGET_EXISTS:quidpay_wallet>>:dummywallet.cpp>
)
target_link_libraries(quidpay_node
  PRIVATE
    core_interface
    quidpay_common
    quidpay_util
    $<TARGET_NAME_IF_EXISTS:quidpay_zmq>
    leveldb
    minisketch
    univalue
    Boost::headers
    $<TARGET_NAME_IF_EXISTS:libevent::core>
    $<TARGET_NAME_IF_EXISTS:libevent::extra>
    $<TARGET_NAME_IF_EXISTS:libevent::pthreads>
    $<TARGET_NAME_IF_EXISTS:USDT::headers>
)
if(WITH_SIGAGG)
  # Proved blocks: block validation checks their aggregate proof, and hidden
  # research RPCs prove, strip and check blocks.
  target_sources(quidpay_node PRIVATE sigagg/block.cpp sigagg/rpc.cpp)
  target_compile_definitions(quidpay_node PRIVATE ENABLE_SIGAGG)
  target_link_libraries(quidpay_node PRIVATE quidpay_sigagg)
endif()

# Bitcoin wrapper executable that can call other executables.
if(BUILD_QUIDPAY_BIN)
  add_executable(quidpay quidpay.cpp)
  set_target_properties(quidpay PROPERTIES OUTPUT_NAME quidpay)
  add_windows_resources(quidpay quidpay-res.rc)
  add_windows_application_manifest(quidpay)
  target_link_libraries(quidpay core_interface quidpay_util)
  install_binary_component(quidpay HAS_MANPAGE)
endif()

# Quidpay daemon.
if(BUILD_DAEMON)
  add_executable(quidpayd
    quidpayd.cpp
    init/quidpayd.cpp
  )
  set_target_properties(quidpayd PROPERTIES OUTPUT_NAME quidpayd)
  add_windows_resources(quidpayd quidpayd-res.rc)
  add_windows_application_manifest(quidpayd)
  target_link_libraries(quidpayd
    core_interface
    quidpay_node
    $<TARGET_NAME_IF_EXISTS:quidpay_wallet>
  )
  install_binary_component(quidpayd HAS_MANPAGE)
endif()
if(ENABLE_IPC AND BUILD_DAEMON)
  add_executable(quidpay-node
    quidpayd.cpp
    init/quidpay-node.cpp
  )
  set_target_properties(quidpay-node PROPERTIES OUTPUT_NAME quidpay-node)
  target_link_libraries(quidpay-node
    core_interface
    quidpay_node
    quidpay_ipc
    $<TARGET_NAME_IF_EXISTS:quidpay_wallet>
  )
  install_binary_component(quidpay-node INTERNAL)
endif()

if(ENABLE_IPC AND BUILD_TESTS)
    # quidpay_ipc_test library target is defined here in src/CMakeLists.txt
    # instead of src/test/CMakeLists.txt so capnp files in src/test/ are able to
    # reference capnp files in src/ipc/capnp/ by relative path. The Cap'n Proto
    # compiler only allows importing by relative path when the importing and
    # imported files are underneath the same compilation source prefix, so the
    # source prefix must be src/, not src/test/
    add_library(quidpay_ipc_test STATIC EXCLUDE_FROM_ALL
      test/ipc_test.cpp
    )
    target_capnp_sources(quidpay_ipc_test ${PROJECT_SOURCE_DIR}
      test/ipc_test.capnp
    )
    add_dependencies(quidpay_ipc_test quidpay_ipc_headers)
endif()


add_library(quidpay_cli STATIC EXCLUDE_FROM_ALL
  compat/stdin.cpp
  rpc/client.cpp
)
target_link_libraries(quidpay_cli
  PUBLIC
    core_interface
    univalue
)


# Bitcoin Core RPC client
if(BUILD_CLI)
  add_executable(quidpay-cli quidpay-cli.cpp)
  set_target_properties(quidpay-cli PROPERTIES OUTPUT_NAME quidpay-cli)
  add_windows_resources(quidpay-cli quidpay-cli-res.rc)
  add_windows_application_manifest(quidpay-cli)
  target_link_libraries(quidpay-cli
    core_interface
    quidpay_cli
    quidpay_common
    quidpay_util
    libevent::core
    libevent::extra
  )
  install_binary_component(quidpay-cli HAS_MANPAGE)
endif()


if(BUILD_TX)
  add_executable(quidpay-tx quidpay-tx.cpp)
  set_target_properties(quidpay-tx PROPERTIES OUTPUT_NAME quidpay-tx)
  add_windows_resources(quidpay-tx quidpay-tx-res.rc)
  add_windows_application_manifest(quidpay-tx)
  target_link_libraries(quidpay-tx
    core_interface
    quidpay_common
    quidpay_util
    univalue
  )
  install_binary_component(quidpay-tx HAS_MANPAGE)
endif()


if(BUILD_UTIL)
  add_executable(quidpay-util quidpay-util.cpp)
  set_target_properties(quidpay-util PROPERTIES OUTPUT_NAME quidpay-util)
  add_windows_resources(quidpay-util quidpay-util-res.rc)
  add_windows_application_manifest(quidpay-util)
  target_link_libraries(quidpay-util
    core_interface
    quidpay_common
    quidpay_util
  )
  install_binary_component(quidpay-util HAS_MANPAGE)
endif()


if(BUILD_GUI)
  add_subdirectory(qt)
endif()


if(BUILD_KERNEL_LIB)
  add_subdirectory(kernel)
endif()

if(BUILD_UTIL_CHAINSTATE)
  add_executable(quidpay-chainstate
    quidpay-chainstate.cpp
  )
  set_target_properties(quidpay-chainstate PROPERTIES OUTPUT_NAME quidpay-chainstate)
  # TODO: The `SKIP_BUILD_RPATH` property setting can be deleted
  #       in the future after reordering Guix script commands to
  #       perform binary checks after the installation step.
  # Relevant discussions:
  # - https://github.com/hebasto/bitcoin/pull/236#issuecomment-2183120953
  # - https://github.com/bitcoin/bitcoin/pull/30312#issuecomment-2191235833
  set_target_properties(quidpay-chainstate PROPERTIES
    SKIP_BUILD_RPATH OFF
  )
  target_link_libraries(quidpay-chainstate
    PRIVATE
      core_interface
      quidpaykernel
  )
  install_binary_component(quidpay-chainstate INTERNAL)
endif()


add_subdirectory(test/util)
if(BUILD_BENCH)
  add_subdirectory(bench)
endif()

if(BUILD_TESTS)
  add_subdirectory(test)
endif()

if(BUILD_FUZZ_BINARY)
  add_subdirectory(test/fuzz)
endif()
