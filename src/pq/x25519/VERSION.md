# Vendored X25519 (RFC 7748)

- Upstream: Monocypher 4.0.3, https://monocypher.org
- Taken from `src/monocypher.c` in the pymonocypher 4.0.3.7 source package
  (SHA-256 `1b549569ca5e36f26cb4e0281bf8ce8eb91a9ebb8d865b38fd8a856ecb47dfbc`)
- Licence: BSD-2-Clause or CC0-1.0, see the header of `x25519.c`
- `x25519.c` holds the parts X25519 needs, with no change to the code. The two
  public functions are renamed `quidpay_x25519` and `quidpay_x25519_public_key`;
  everything else is `static`. `x25519.h` is Quidpay's own.
- Used only for the classical half of the hybrid key exchange between nodes
  (`src/pq/hybrid_kem.h`), never for coins or addresses.
