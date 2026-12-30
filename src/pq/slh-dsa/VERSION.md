# Vendored SLH-DSA (FIPS 205)

- Upstream: https://github.com/pq-code-package/slhdsa-c
- Commit: 4d41884ab277ad7511fdc54123744a565b79b9a1 (2026-11-29)
- Licence: see LICENSE (ISC / MIT / Apache-2.0)
- Files copied unchanged. `quidpay_slh_rename.h` (Quidpay) is force-included to
  prefix the library's generic C symbol names (sha3, shake, keccak_f1600, sha2_*).
- Quidpay uses SLH-DSA-SHAKE-128s, -192s and -256s, pure mode, empty context string.
