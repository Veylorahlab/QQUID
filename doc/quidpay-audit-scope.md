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
| SLH-DSA integration | `src/pq/slhdsa128s.{h,c}`, `src/pq/slh-dsa/` (vendored slhdsa-c), `src/pq/pq_api.h`, `src/pq/pqhd_keygen.cpp` | Correct FIPS 205 use (pure mode, empty context), hedged signing randomness, secret wiping, symbol renaming, PQHD seed use (48 of 64 bytes). |
| ML-KEM-1024 transport | `src/pq/ml-kem-1024/`, `src/pq/kem.cpp`, `src/net.cpp`, `src/bip324_pq.cpp` | Port of the inherited ML-KEM-512 patches is complete; encapsulation-key validation for k=4; handshake framing with larger messages. |
| Adaptive block size | `src/consensus/blockweight.h`, `GetPenaltyFreeBlockWeight` and the `ConnectBlock` weight/coinbase checks in `src/validation.cpp`, `nBlockWeight` in `src/chain.h` and `src/node/blockstorage.cpp`, `src/node/miner.cpp`, `src/rpc/mining.cpp` | Median and growth-cap maths, 128-bit penalty arithmetic and rounding, cache correctness across reorgs, block index persistence of weights, miners able to game the median, behaviour when weights are missing, exclusion of AuxPoW proof bytes (`AdaptiveBlockWeight`). |
| Signature check cost limit | `SigCheckWeight` and `CheckPQSignatureLimited` in `src/script/interpreter.cpp`, `VerifyScript` budget | Result reuse and per-scheme budget for every signature scheme: worst-case block verification time, that honest spends (including multisig) always fit, and that the rule is deterministic across nodes. Measured figures for 8M and 16M blocks are in `doc/design/sig-check-cost.md`. |
| Size limits | `src/consensus/consensus.h`, `src/net.h`, `src/policy/policy.h` | 16M weight ceiling, 16MB block messages and 4MB for all other messages (3-byte v2 length field; long v2 packets are checked by message type from their first bytes via `BIP324PQCipher::PeekContents`) and 8,192-byte witness items: validation cost, memory and relay DoS; `MAX_BLOCK_SIGOPS_COST` (80,000) is unchanged from Bitcoin. |
| Wallet defaults | `src/wallet/wallet.h`, `src/wallet/scriptpubkeyman.cpp` | `bech32pq` default and the 50-key SLH-DSA lookahead (rescan gap limit). |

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
  address will then redirect), commit to be fixed at audit start.
- `doc/quidpay.md` (every change from the base code, quantum safety checklist).
- Build: `cmake -B build -G Ninja -DENABLE_IPC=OFF && cmake --build build`;
  tests: `build/bin/test_quidpay`, `build/test/functional/test_runner.py`.

## Expected deliverables

Findings ranked by severity, fixes reviewed, and a public report published before
mainnet launch.
