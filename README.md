# Quidpay (QPAY)

Quidpay is a CPU-mined cryptocurrency designed to resist known quantum attacks
from its first block. It is derived from Bitcoin Core. An independent security audit was carried out by
Ashar Iqbal, Independent Blockchain Security Auditor.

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
| Default signatures | ML-DSA-65 | NIST FIPS 204 |
| Larger security margin | ML-DSA-87 | NIST FIPS 204 |
| Hash-based signatures and recovery keys | SLH-DSA-SHAKE-128s, 192s and 256s | NIST FIPS 205 |
| P2P transport encryption | ML-KEM-1024 with X25519 | NIST FIPS 203, RFC 7748 |
| Default address scripts | SHA-512 witness script hash | NIST FIPS 180-4 |
| Wallet key derivation | PQHD (hardened-only, hash-based) | |

All of these are designed to resist known quantum attacks. X25519 on its own is
not; it is there so that breaking ML-KEM alone is not enough to read traffic
between nodes. The independent audit covered version 1.0.0. The code added
since then still has to be reviewed. See the checklist in
[doc/quidpay.md](doc/quidpay.md).

Quidpay is not a privacy coin. Amounts, addresses and payments are all public.

## Documentation

- [doc/quidpay.md](doc/quidpay.md): every change from the base code, launch rules,
  fees, SLH-DSA and the quantum resistance checklist.
- [doc/quidpay-audit-scope.md](doc/quidpay-audit-scope.md): scope of the independent
  security audit.
- [doc/](doc/): build guides and developer notes.

## Security

Report vulnerabilities privately. Do **not** open a public issue. See
[SECURITY.md](SECURITY.md).

## License

Quidpay is released under the MIT License. See [COPYING](COPYING).
