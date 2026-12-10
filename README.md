# Quidpay (QPAY)

Quidpay is a CPU-mined cryptocurrency designed to resist known quantum attacks
from its first block. It is forked from Tidecoin Core 1.0.0, which is derived
from Bitcoin Core. No part of Quidpay has had an independent security audit yet.

| | |
|---|---|
| **Ticker** | QPAY |
| **Smallest unit** | quidlet (0.00000001 QPAY) |
| **Proof of work** | yespower, CPU-friendly and memory-hard |
| **Block time** | 60 seconds |
| **Emission** | 40 QPAY per block, quartering three times (10, then 2.5), then 0.625 QPAY per block forever. No hard cap |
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
independently audited in Quidpay yet. See the checklist in
[doc/quidpay.md](doc/quidpay.md).

Quidpay is not a privacy coin. Amounts, addresses and payments are all public.

## Documentation

- [doc/quidpay.md](doc/quidpay.md): every change from Tidecoin, launch rules,
  fees, SLH-DSA and the quantum resistance checklist.
- [doc/quidpay-audit-scope.md](doc/quidpay-audit-scope.md): scope for the outside
  security audit.
- [doc/](doc/): build guides and developer notes.

## Security

Report vulnerabilities privately. Do **not** open a public issue. See
[SECURITY.md](SECURITY.md).

## License

Quidpay is released under the MIT License. See [COPYING](COPYING).
