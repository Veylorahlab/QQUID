# QQuid (QQD)

QQuid is a CPU-mined cryptocurrency designed to resist known quantum attacks
from its first block. It is forked from Tidecoin Core 1.0.0, which is derived
from Bitcoin Core. No part of QQuid has had an independent security audit yet.

| | |
|---|---|
| **Ticker** | QQD |
| **Smallest unit** | quidlet (0.00000001 QQD) |
| **Proof of work** | yespower, CPU-friendly and memory-hard |
| **Block time** | 60 seconds |
| **Max supply** | 41,000,000 QQD |
| **Premine** | None. The genesis output is unspendable |
| **Default port** | 41410 |
| **License** | MIT |

## Cryptography

| Layer | Algorithm | Standard |
|---|---|---|
| Default signatures | ML-DSA-87 | NIST FIPS 204 |
| Other signatures | Falcon-512/1024, ML-DSA-44/65 | FIPS 204; FN-DSA (FIPS 206) in preparation |
| Hash-based backup signatures | SLH-DSA-SHAKE-128s | NIST FIPS 205 |
| P2P transport encryption | ML-KEM-1024 | NIST FIPS 203 |
| Default address scripts | SHA-512 witness script hash | NIST FIPS 180-4 |
| Wallet key derivation | PQHD (hardened-only, hash-based) | |

All of these are designed to resist known quantum attacks. None has been
independently audited in QQuid yet. See the checklist in
[doc/qquid.md](doc/qquid.md).

QQuid is not a privacy coin. Amounts are public, and stealth payments can be
seen on chain as stealth payments.

## Documentation

- [doc/qquid.md](doc/qquid.md): every change from Tidecoin, launch rules,
  fees, SLH-DSA, stealth addresses and the quantum resistance checklist.
- [doc/qquid-audit-scope.md](doc/qquid-audit-scope.md): scope for the outside
  security audit.
- [doc/](doc/): build guides and developer notes.

## Security

Report vulnerabilities privately. Do **not** open a public issue. See
[SECURITY.md](SECURITY.md).

## License

QQuid is released under the MIT License. See [COPYING](COPYING).
