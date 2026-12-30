# Quidpay pre-launch security audit: scope

This is the brief to send to an outside security firm. Quidpay is derived from
Bitcoin Core v30 through an intermediate code base that has no public
third-party audit, so the audit covers both Quidpay's changes and the inherited
post-quantum code.

## Priority 1: consensus and new cryptography (Quidpay changes)

| Area | Files | What to check |
| --- | --- | --- |
| Rule-era split | `src/consensus/params.h`, `src/kernel/chainparams.cpp`, `src/validation.cpp`, `src/pq/pq_scheme.h`, `src/common/transaction_rules.cpp`, wallet uses of `nPQRulesStartHeight` | AuxPoW can never activate on mainnet or testnet; PQ strict rules apply from block 0; no code path still assumes the old single era. |
| Supply and genesis | `src/validation.cpp` (`GetBlockSubsidy`), `src/consensus/amount.h`, `src/kernel/chainparams.cpp` | Subsidy is 40, 10, 2.5 QPAY by stage, then exactly 0.625 QPAY at every later height (never zero); `MAX_MONEY` (200M) is a per-amount bound and cluster fee sums fit int64; genesis is unspendable; no hidden allocation. |
| Proof of work | `src/crypto/yespower/quidpay_pow.cpp`, `src/pow.cpp`, `src/headerssync.cpp` | yespower personalization is applied correctly; difficulty adjustment with AuxPoW disabled forever: per-block retarget from height 1 (`UsePerBlockRetarget`, `CalculateNextWorkRequiredNew`), no overflow, behaviour under hash-and-run. |
| scriptSig consensus rules | `GetBlockScriptFlags`, `GetMempoolScriptFlags`, `PolicyScriptChecks` in `src/validation.cpp` | Push-only, minimal-push and clean-stack rules are enforced in blocks and the mempool from genesis. For standard scripts they stop third parties from adding opcodes, re-encoding pushes or adding unused stack items; scripts that discard an input (e.g. `OP_DROP`) or accept a variable number of inputs (e.g. `OP_DEPTH`) can still be rewritten. Mempool entries are rechecked when the rules switch on. |
| SLH-DSA integration | `src/pq/slhdsa.{h,c}`, `src/pq/slh-dsa/` (vendored slhdsa-c), `src/pq/pq_api.h`, `src/pq/pqhd_keygen.cpp` | Correct FIPS 205 use (pure mode, empty context), hedged signing randomness, secret wiping, symbol renaming, PQHD seed use (48, 72 or 96 bytes; the last two take a second block of the key stream in `KeyGenFromLeafMaterial`). |
| Larger SLH-DSA signatures | `CheckWitnessElementSizes` and `SigCheckWeight` in `src/script/interpreter.cpp`, `IsWitnessStandard` in `src/policy/policy.cpp`, `IsLargeSignatureScheme` users in `src/script/descriptor.cpp`, `src/rpc/util.cpp` and `src/wallet/`. Tests: `pq_large_signature_tests`, `wallet_slhdsa_large.py` | The raised element limit reaches nothing but SLH-DSA-192s and -256s signatures in witness v1. What the rule allows to be stored or copied in a script. That no wallet path makes an address of an older type with such a key, because its coins would be lost. |
| Hybrid ML-KEM-1024 and X25519 transport | `src/pq/ml-kem-1024/`, `src/pq/kem.cpp`, `src/pq/hybrid_kem.{h,cpp}`, `src/pq/x25519/` (from Monocypher 4.0.3), `src/net.cpp`, `src/bip324_pq.cpp` | Port of the inherited ML-KEM-512 patches is complete; encapsulation-key validation for k=4; handshake framing with larger messages; the way the two secrets are combined, refusal of an all-zero X25519 result, wiping of secrets, constant-time X25519. |
| Adaptive block size | `src/consensus/blockweight.h`, `GetPenaltyFreeBlockWeight` and the `ConnectBlock` weight/coinbase checks in `src/validation.cpp`, `nBlockWeight` in `src/chain.h` and `src/node/blockstorage.cpp`, `src/node/miner.cpp`, `src/rpc/mining.cpp` | Median and growth-cap maths, 128-bit penalty arithmetic and rounding, cache correctness across reorgs, block index persistence of weights, miners able to game the median, behaviour when weights are missing, exclusion of AuxPoW proof bytes (`AdaptiveBlockWeight`). |
| Signature check cost limit | `SigCheckWeight` and `CheckPQSignatureLimited` in `src/script/interpreter.cpp`, `VerifyScript` budget | Result reuse and per-scheme budget for every signature scheme: worst-case block verification time, that honest spends (including multisig) always fit, and that the rule is deterministic across nodes. Measured figures for 8M and 16M blocks are in `doc/design/sig-check-cost.md`. |
| Size limits | `src/consensus/consensus.h`, `src/net.h`, `src/policy/policy.h` | 16M weight ceiling, 16MB block messages and 4MB for all other messages (3-byte v2 length field; long v2 packets are checked by message type from their first bytes via `BIP324PQCipher::PeekContents`) and 8,192-byte witness items: validation cost, memory and relay DoS; `MAX_BLOCK_SIGOPS_COST` (80,000) is unchanged from Bitcoin. |
| Wallet defaults | `src/wallet/wallet.h`, `src/wallet/scriptpubkeyman.h` (`SLHDSA_KEYPOOL_SIZE`, `SLHDSA_UNUSED_KEYPOOL_SIZE`), `DescriptorScriptPubKeyMan::TopUpWithDB` in `src/wallet/scriptpubkeyman.cpp` | `bech32pq` default. SLH-DSA lookahead (the rescan gap limit): a descriptor with an SLH-DSA key (every everyday address has one) that has not handed out an address keeps 20 keys, and grows to 50 once the first address is used. Check when a restore can miss coins because of the short lookahead, and the thread use in `DeriveKeysInParallel`. |
| Recovery keys | `PQHDRecoveryDescriptor` and `GetRecoveryDescriptorMainPath` in `src/wallet/walletutil.cpp`, `FindPQHDDescriptorForPath` in `src/wallet/wallet.cpp`, the multisig case of `SignStep` in `src/script/sign.cpp`, `MultisigDescriptor::MaxSatSize` in `src/script/descriptor.cpp`, `-spendwithrecoverykeys` (`RecoverySpendExtraWeight` in `src/wallet/spend.cpp`, `RecoveryModeScheme` in `src/wallet/wallet.cpp`), and the stored-key checks `VerifyCache` and `CheckSLHDSAKeys` in `src/wallet/scriptpubkeyman.cpp`. Tests: `slhdsa_cache_checked_on_load_and_before_use`, `wallet_recovery_default.py`, `wallet_recovery_spend.py`, `wallet_recovery_address.py` | Every new ML-DSA address on mainnet accepts an SLH-DSA key too. That either-key trade-off, that normal spends never show an SLH-DSA signature, that no key is in two kinds of script, and that fees are for the ML-DSA signature. On load, only the half of each stored SLH-DSA public key that is copied from the seed is compared; the other half is compared before an address is handed out while the wallet is unlocked. |
| Used addresses and coin selection | `CWallet::GetAddressUse`, `AddressReuseWarnings`, `SelectCoinsLargestFirst` and `BestSelection`. Tests: `wallet_address_reuse.py`, `wallet_fewest_inputs.py`, `coinselector_tests` | That warnings are not missed for the wallet's own transactions, and that selection covers the amount, the fee and the weight limit. |
| Fair launch rules | `src/consensus/params.h` (`nLaunchTime`, `nSubsidySlowStartBlocks`, `powStartLimit`, `nPowEarlyBlocks`, `nPowEarlyAveragingWindow`), `src/kernel/chainparams.cpp`, `GetNextWorkRequiredLaunch` in `src/pow.cpp`, `GetBlockSubsidy` and the `time-before-launch` header check in `src/validation.cpp`, `src/headerssync.cpp`. Tests: `pow_tests` (`quidpay_launch_*`), `validation_tests` (`slow_start_subsidy_test`, `launch_time_rule`, `launch_time_parameters`), `headers_sync_chainwork_tests`, `test/functional/feature_fair_launch.py` | No block above genesis is valid before the launch time. The full subsidy is paid from block 1 on mainnet and testnet (`nSubsidySlowStartBlocks` is 0; the slow start code stays for tests). Block 1 starts at `powStartLimit`, not at the easiest target. The first 1,440 blocks use an 8-block averaging window, then the normal 17-block window, with no overflow or stall at the change. Headers presync does not apply its retarget check to about the first 1,470 blocks: check this cannot be used to make a node store or follow a low-work chain. Accepted residual risk, for review and not for fixing: a miner can prepare blocks in private before the launch time with timestamps at or after it and publish them at launch. Nodes refuse blocks dated more than two hours ahead, which limits when such blocks can be published, not how many can be prepared. The mainnet launch time is set in `src/kernel/chainparams.cpp`. |
| Testnet launch path | `CTestNetParams` in `src/kernel/chainparams.cpp`, `contrib/seeds/nodes_test.txt`, `src/chainparamsseeds.h`, `src/quidpay-chainstate.cpp`, `contrib/seednode/`. Tests: `validation_tests` (`testnet_is_separate_from_mainnet`), `test/functional/mining_mainnet.py` (replays stored testnet blocks), `test/functional/tool_quidpay_chainstate.py`, `test/functional/p2p_seednode.py`; guide `doc/testnet-2day.md` | Testnet uses the same launch rules as mainnet, with its own launch time and an easier start target, and no minimum-difficulty exception. Check that testnet and mainnet cannot be confused (magic bytes, ports, address prefixes, genesis, seeds) and that nothing in the testnet settings weakens mainnet. |
| Wallet signature scheme choice | `EnsureOfferedPQHDDescriptors` and `SyncActiveScriptPubKeyMansWithPQHDPolicy` in `src/wallet/wallet.cpp`, `CWallet::Unlock`, `CWallet::LoadWallet`, `src/wallet/rpc/addresses.cpp`, `src/qt/receivecoinsdialog.cpp`. Tests: `test/functional/wallet_scheme_choice.py`, `wallet_fast_rescan.py`, `wallet_backup.py`, `wallet_pqhd_policy.py`, `wallet_pqhd_rpc.py`; unit suites `scriptpubkeyman_tests` and `wallet_persistence_tests*` | A user can pick ML-DSA-65 (default), ML-DSA-87 or SLH-DSA per address. Receive and change descriptors for all three are created from the same seed when a wallet is created, loaded, or unlocked. Check that this never changes existing descriptors or active bindings, that it is atomic when a database write fails, that a backup made at any time restores coins of all three schemes, and that fees are sized from the real scheme of each input. Known limit: an encrypted backup made by an earlier version gets the descriptors only at unlock, after the load-time scan, so it needs one unlock and one `rescanblockchain`. |

## Priority 2: inherited post-quantum code

- Falcon-512/1024 and ML-DSA-44/65/87 integrations (`src/pq/`), including
  the inherited local patches (`src/pq/patches/`) and side-channel behaviour of
  signing on real hardware.
- PQHD wallet (`src/wallet/pqhd*`, `src/pq/pqhd_*`): derivation, seed storage
  and encryption.
- Witness v1 512-bit scripts, `OP_SHA512`, PQ multisig limits.
- Transaction size estimation for large signatures (`src/pq/pq_txsize.h`).

## Out of scope

- Bitcoin Core code that Quidpay and its base code did not change (networking, LevelDB,
  mempool logic), unless a finding depends on the larger PQ sizes.
- GUI (`src/qt/`).

## What the firm receives

- Repository: `Veylorahlab/QQUID` (the repository may be renamed later; the old
  address will then redirect).
- Audit commit: agreed and fixed at audit start. The review pack
  (`doc/audit/REVIEW-PACK.md`) names it, lists what changed since version
  1.0.0, and covers the aggregate signature proof, which has no row in the
  table above: its files, consensus rules, threat model, known limits, and a
  section for the outside proof-system specialist.
- `doc/quidpay.md` (every change from the base code, quantum safety checklist),
  `doc/design/sig-check-cost.md` (measured signature check cost).
- Build and test commands, run from the repository root on Ubuntu 24.04:

      cmake -B build -DENABLE_IPC=OFF -DBUILD_BENCH=ON
      cmake --build build -j "$(nproc)"
      QUIDPAY_RUN_WALLET_TESTS=1 ctest --test-dir build -j "$(nproc)"
      build/test/functional/test_runner.py -j "$(nproc)" --extended
      build/bin/bench_quidpay -filter='.*SigCheck.*'

  `QUIDPAY_RUN_WALLET_TESTS=1` turns on the slow wallet unit tests, which are
  skipped without it.
- Fuzz build (clang, libFuzzer, with sanitizers) and a run of every target:

      cmake --preset=libfuzzer
      cmake --build build_fuzz -j "$(nproc)"
      mkdir -p corpus
      build_fuzz/test/fuzz/test_runner.py -j "$(nproc)" --empty_min_time=60 corpus
      FUZZ=pow_transition build_fuzz/bin/fuzz -max_total_time=600 corpus/pow_transition

## Expected deliverables

Findings ranked by severity, fixes reviewed, and a public report published before
mainnet launch.

## Free tools for each area

Every tool below is free and open source. The commands are for Ubuntu 24.04,
run from the repository root. They do not replace the review; they are the
cheap checks to run first and to rerun on every fix.

### Install once

    sudo apt install build-essential cmake pkgconf python3 python3-pip libevent-dev libboost-dev libsqlite3-dev libzmq3-dev
    sudo apt install clang llvm clang-tidy clang-tools lld valgrind cppcheck lcov gcovr afl++ honggfuzz
    python3 -m pip install --user semgrep
    go install github.com/google/osv-scanner/v2/cmd/osv-scanner@latest
    go install github.com/zricethezav/gitleaks/v8@latest

`osv-scanner` and `gitleaks` need Go (`sudo apt install golang-go`); both also
publish ready-made binaries on their GitHub release pages.

### Tools for the whole code base

Sanitizers. These are the same settings as the CI jobs in `ci/test/`. Each
needs its own build directory.

    cmake -B build_asan -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DSANITIZERS=address,float-divide-by-zero,integer,undefined
    cmake --build build_asan -j "$(nproc)"
    UBSAN_OPTIONS="suppressions=$PWD/test/sanitizer_suppressions/ubsan:print_stacktrace=1:halt_on_error=1" QUIDPAY_RUN_WALLET_TESTS=1 ctest --test-dir build_asan -j "$(nproc)"
    cmake -B build_tsan -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DSANITIZERS=thread
    cmake --build build_tsan -j "$(nproc)"
    TSAN_OPTIONS="suppressions=$PWD/test/sanitizer_suppressions/tsan:halt_on_error=1" ctest --test-dir build_tsan -j "$(nproc)"

MemorySanitizer needs an instrumented libc++, which the CI container builds.
Run that job as CI does, with Docker installed:

    env -i HOME="$HOME" PATH="$PATH" USER="$USER" bash -c 'FILE_ENV="./ci/test/00_setup_env_native_msan.sh" ./ci/test_run_all.sh'

Valgrind memcheck, with the suppression file of this repository:

    valgrind --suppressions=contrib/valgrind.supp --error-exitcode=1 build/bin/test_quidpay --run_test=pow_tests
    build/test/functional/test_runner.py --valgrind feature_fair_launch.py

Static analysis:

    cmake -B build_tidy -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    cmake --build build_tidy -j "$(nproc)"
    ( cd src && run-clang-tidy -p ../build_tidy -j "$(nproc)" )
    scan-build cmake -B build_scan
    scan-build -o scan-report cmake --build build_scan -j "$(nproc)"
    cppcheck --project=build_tidy/compile_commands.json --enable=warning,portability --inline-suppr -j "$(nproc)" 2> cppcheck-report.txt
    semgrep scan --config p/c --config p/security-audit --error src/pow.cpp src/validation.cpp src/headerssync.cpp src/script src/consensus src/pq src/wallet

Coverage of the unit and functional tests (shows which scope rows the tests
do not reach):

    cmake -B build_cov -DCMAKE_BUILD_TYPE=Coverage
    cmake --build build_cov -j "$(nproc)"
    cmake -DJOBS="$(nproc)" -P build_cov/Coverage.cmake
    gcovr --root . --filter src/pow.cpp --filter src/validation.cpp --filter src/wallet/ build_cov

Dependencies and secrets:

    osv-scanner scan source -r .
    gitleaks git .

Repository checks that already exist:

    python3 contrib/devtools/check_pq_vendor.py
    RUN_PQ_VENDOR_DEEP=1 python3 test/lint/lint-pq-vendor.py

The first rebuilds the vendored post-quantum sources from their upstream
origins and patches and compares them; the second is the lint wrapper for it.

### Fuzzing

libFuzzer is the default (`cmake --preset=libfuzzer`, see above and
`doc/fuzzing.md`). One target, for ten minutes:

    FUZZ=<target> build_fuzz/bin/fuzz -max_total_time=600 corpus/<target>

AFL++ and honggfuzz run the same targets. Build with their compilers, as
`doc/fuzzing.md` describes, then:

    cmake -B build_afl -DCMAKE_C_COMPILER=afl-clang-fast -DCMAKE_CXX_COMPILER=afl-clang-fast++ -DBUILD_FOR_FUZZING=ON
    cmake --build build_afl -j "$(nproc)"
    mkdir -p inputs && echo 0 > inputs/seed
    FUZZ=pow_transition afl-fuzz -i inputs -o outputs -- build_afl/bin/fuzz
    cmake -B build_hfuzz -DCMAKE_C_COMPILER=hfuzz-clang -DCMAKE_CXX_COMPILER=hfuzz-clang++ -DBUILD_FOR_FUZZING=ON
    cmake --build build_hfuzz -j "$(nproc)"
    FUZZ=process_message honggfuzz -i inputs -- build_hfuzz/bin/fuzz

List every target name with:

    PRINT_ALL_FUZZ_TARGETS_AND_ABORT=1 build_fuzz/bin/fuzz

### Tools and tests per scope row

Fuzz targets are named as in `src/test/fuzz/`. Where a row has no fuzz target
of its own, that is said, because it is a gap the audit should weigh.

| Scope row | Fuzz targets | Unit and functional tests | Other tools |
| --- | --- | --- | --- |
| Rule-era split | `script_flags`, `block`, `process_message` | `pow_tests` (`regtest_auxpow_activation_override`), `feature_auxpow_activation.py`, `feature_pq_scheme_activation.py` | clang-tidy, Semgrep |
| Supply and genesis | `utxo_total_supply` | `validation_tests`, `feature_tail_emission.py`, `mining_basic.py` | UBSan integer checks, coverage of `GetBlockSubsidy` |
| Proof of work | `pow`, `pow_transition`, `headers_sync_state`, `p2p_headers_presync`, `block_header` | `pow_tests`, `headers_sync_chainwork_tests`, `mining_mainnet.py`, `p2p_headers_sync_with_minchainwork.py` | ASan and UBSan build, Valgrind on `pow_tests` |
| Fair launch rules | `pow`, `pow_transition`, `headers_sync_state`, `p2p_headers_presync` | `pow_tests` (`quidpay_launch_*`), `validation_tests`, `feature_fair_launch.py` | UBSan integer checks. Note that the `pow` targets skip targets below 2^32 and block indexes with missing ancestors |
| Testnet launch path | none of its own (the fuzz build runs on mainnet parameters) | `validation_tests` (`testnet_is_separate_from_mainnet`), `mining_mainnet.py`, `tool_quidpay_chainstate.py`, `p2p_seednode.py` | `shellcheck contrib/seednode/*.sh` |
| scriptSig consensus rules | `script`, `script_flags`, `script_interpreter`, `eval_script`, `script_ops`, `parse_script`, `tx_pool_standard` | `script_tests`, `transaction_tests`, `feature_quidpay_scriptsig_rules.py`, `feature_pq_script_assets.py` | ASan and UBSan build |
| SLH-DSA integration | none of its own (reached through `script_sign`, `signature_checker`, `key`) | `slhdsa_tests` (known-answer tests), `pq_large_signature_tests`, `pqhd_keygen_tests`, `pq_random_key_tests` | ACVP vectors, constant-time check with Valgrind (below), MSan job |
| Hybrid ML-KEM-1024 and X25519 transport | `bip324_pq_cipher_roundtrip`, `p2p_transport_serialization`, `p2p_transport_bidirectional`, `p2p_transport_bidirectional_v2`, `p2p_transport_bidirectional_v1v2`, `p2p_handshake` | `bip324_pq_tests`, `net_tests`, `p2p_v2_transport.py`, `p2p_v2_encrypted.py`, `p2p_v2_misbehaving.py` | ACVP and Wycheproof ML-KEM vectors, MSan job |
| Adaptive block size | none of its own (reached through `block`, `utxo_total_supply`, `process_message`) | `blockweight_tests`, `blockweight_validation_tests`, `feature_block.py`, `mining_basic.py` | UBSan integer checks, coverage of `src/consensus/blockweight.h` |
| Signature check cost limit | `script_interpreter`, `eval_script`, `script_sigcache`, `signature_checker` | `sig_check_limit_tests`, `pq_multisig_tests`, bench `SigCheck*` | `doc/design/sig-check-cost.md` for the measured figures |
| Size limits | `process_message`, `process_messages`, `p2p_transport_serialization`, `block`, `partially_downloaded_block` | `net_tests`, `p2p_invalid_messages.py`, `feature_maxuploadtarget.py` | ASan build, Valgrind |
| Wallet defaults and signature scheme choice | `scriptpubkeyman`, `wallet_create_transaction`, `wallet_fees`, `descriptor_parse`, `coinselection_bnb`, `coinselection_knapsack`, `coinselection_srd` | `scriptpubkeyman_tests`, `wallet_persistence_tests*` (with `QUIDPAY_RUN_WALLET_TESTS=1`), `wallet_scheme_choice.py`, `wallet_fast_rescan.py`, `wallet_backup.py`, `wallet_pqhd_*.py` | TSan build, Valgrind |
| Priority 2: Falcon and ML-DSA | none of their own (reached through `script_sign`, `signature_checker`, `key`, `psbt`) | `pq_multisig_tests`, `pq_pubkey_container_tests`, `pq_txsize_tests`, `pqhd_kdf_tests`, `pqhd_keygen_tests` | ACVP and Wycheproof ML-DSA vectors, constant-time check, vendored source check |

List all unit test names with `build/bin/test_quidpay --list_content`.

### Known-answer vectors for the post-quantum code

The repository has one known-answer test (SLH-DSA key generation). There is
no harness yet that feeds the official vectors to the vendored code; writing
one is a small task and a useful audit deliverable.

    git clone --depth 1 https://github.com/usnistgov/ACVP-Server
    ls ACVP-Server/gen-val/json-files | grep -E 'ML-DSA|SLH-DSA|ML-KEM'
    git clone --depth 1 https://github.com/C2SP/wycheproof
    ls wycheproof/testvectors_v1 | grep -E 'mldsa_(44|65|87)|mlkem_1024'

- NIST ACVP has vector sets for ML-DSA (FIPS 204: `ML-DSA-keyGen-FIPS204`,
  `ML-DSA-sigGen-FIPS204`, `ML-DSA-sigVer-FIPS204`), SLH-DSA (FIPS 205:
  `SLH-DSA-keyGen-FIPS205`, `SLH-DSA-sigGen-FIPS205`, `SLH-DSA-sigVer-FIPS205`)
  and ML-KEM (FIPS 203: `ML-KEM-keyGen-FIPS203`, `ML-KEM-encapDecap-FIPS203`).
- Wycheproof has ML-DSA sign and verify vectors for all three sizes and
  ML-KEM-1024 vectors (`mlkem_1024_test.json`, `mlkem_1024_encaps_test.json`,
  `mlkem_1024_keygen_seed_test.json`). It has no SLH-DSA vectors.
- Falcon is not a final NIST standard, so there are no ACVP or Wycheproof
  vectors for it. Use the known-answer files of the Falcon submission, which
  PQClean (`https://github.com/PQClean/PQClean`) checks its copy against.

### Constant-time checks for signing

The method is the one known as ctgrind or TIMECOP: mark the secret key as
uninitialised memory, run signing under Valgrind memcheck, and every branch or
memory index that depends on the secret is reported as a use of uninitialised
data.

- No scheme has a ready harness in this repository. For each one, a short
  test program has to call `VALGRIND_MAKE_MEM_UNDEFINED` (from
  `valgrind/memcheck.h`) on the secret key, then sign or decapsulate, and be
  run under Valgrind:

      valgrind --error-exitcode=1 --track-origins=yes ./ct_harness

- SLH-DSA: the vendored code is prepared for this. When it is compiled with
  `SLH_CONFIG_CT_TESTING_ENABLED` (see `src/pq/slh-dsa/slh_sys.h`), it marks
  the values that are public by design as defined again, so they are not
  reported:

      cmake -B build_ct -DCMAKE_C_FLAGS="-DSLH_CONFIG_CT_TESTING_ENABLED -g"

- ML-DSA, Falcon and ML-KEM have no such switch, so public values (for
  example the signature itself) have to be marked as defined in the harness
  with `VALGRIND_MAKE_MEM_DEFINED`. Falcon signing uses floating point, so
  review its results with care.
- dudect (`https://github.com/oreparaz/dudect`) is a statistical timing test
  in one header file. It also needs a short harness per scheme, and it
  measures the real machine, so run it on the hardware class that will sign.

