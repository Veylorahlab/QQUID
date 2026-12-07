# QQuid

QQuid is a CPU-mined, post-quantum cryptocurrency forked from Tidecoin Core 1.0.0
(MIT licence). This file lists every place QQuid deliberately differs from Tidecoin.

## Launch rules

| Rule | QQuid | Tidecoin |
| --- | --- | --- |
| Supply cap | 41,000,000 QQD (`MAX_MONEY`) | 21,000,000 |
| Block reward | 40 QQD, quartering on a doubling interval starting at 512,500 blocks | Same shape, 262,800 blocks |
| Block time | 60 seconds | 60 seconds |
| Premine | None. The genesis output is `OP_RETURN` with value 0 | None |
| Proof of work | yespower 1.0 (N=2048, r=8) with personalization `QQuid-yespower-v1` | yespower 1.0, no personalization |
| Merged mining (AuxPoW, scrypt) | Permanently disabled on mainnet and testnet | Planned |
| Post-quantum rule era | Active from genesis (`nPQRulesStartHeight = 0`) | Tied to AuxPoW activation |
| Default wallet signature | ML-DSA-87 (FIPS 204, category 5) | Falcon-512 |
| Max block weight | 12,000,000 | 6,000,000 |

`nPQRulesStartHeight` (in `src/consensus/params.h`) splits Tidecoin's single
"AuxPoW era" into two switches. The post-quantum script and signature rules
(strict PQ verification, witness v1 512-bit, `OP_SHA512`, all signature schemes)
apply from block 0. AuxPoW, which would switch proof of work to scrypt and let
Litecoin ASICs mine QQuid, stays at `AUXPOW_DISABLED`. Regtest keeps both tied
to `-auxpowactivationheight` so the inherited test suite still covers both eras.

## Network identity

| | Mainnet | Testnet |
| --- | --- | --- |
| P2P port | 41410 | 41420 |
| Message start | `d1 9a 41 c7` | `d1 9a 42 7e` |
| Bech32 HRP / PQ HRP | `qqd` / `qq` | `tqqd` / `tqq` |
| Base58 P2PKH / P2SH / P2SH2 / WIF | 58 / 50 / 52 / 190 | 111 / 196 / 198 / 239 |
| Genesis hash | `ab80afac886166ef49c663217ccb748487d2660982771f75e8d36d17844d6b86` | `0ad354fdfc327f1e56ea2b1fa0c9031119d68084a76ccc002eeff4c0fa427e22` |

Data directory `~/.qquid`, config file `qquid.conf`. Binary names are still
`tidecoind` and friends; renaming them is a later step.

## Planned (in progress)

- SLH-DSA (FIPS 205, hash-based) as a second signature family.
- Quantum-safe stealth addresses (ML-KEM based one-time receiving addresses).
- Pre-launch independent audit (see `doc/qquid-audit-scope.md`).
