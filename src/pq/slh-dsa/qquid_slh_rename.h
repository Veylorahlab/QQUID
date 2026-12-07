/* QQuid: rename slhdsa-c's global C symbols so they cannot clash with other
 * libraries linked into the node. Force-included for the slh-dsa sources only. */
#ifndef QQUID_SLH_RENAME_H
#define QQUID_SLH_RENAME_H
#define keccak_f1600 qquid_slh_keccak_f1600
#define keccak_f1600_extract_bytes qquid_slh_keccak_f1600_extract_bytes
#define keccak_f1600_xor_bytes qquid_slh_keccak_f1600_xor_bytes
#define sha2_224 qquid_slh_sha2_224
#define sha2_224_init qquid_slh_sha2_224_init
#define sha2_256 qquid_slh_sha2_256
#define sha2_256_compress qquid_slh_sha2_256_compress
#define sha2_256_copy qquid_slh_sha2_256_copy
#define sha2_256_final_len qquid_slh_sha2_256_final_len
#define sha2_256_final_pad qquid_slh_sha2_256_final_pad
#define sha2_256_init qquid_slh_sha2_256_init
#define sha2_256_update qquid_slh_sha2_256_update
#define sha2_384 qquid_slh_sha2_384
#define sha2_384_init qquid_slh_sha2_384_init
#define sha2_512 qquid_slh_sha2_512
#define sha2_512_224 qquid_slh_sha2_512_224
#define sha2_512_224_init qquid_slh_sha2_512_224_init
#define sha2_512_256 qquid_slh_sha2_512_256
#define sha2_512_256_init qquid_slh_sha2_512_256_init
#define sha2_512_compress qquid_slh_sha2_512_compress
#define sha2_512_copy qquid_slh_sha2_512_copy
#define sha2_512_final_len qquid_slh_sha2_512_final_len
#define sha2_512_final_pad qquid_slh_sha2_512_final_pad
#define sha2_512_init qquid_slh_sha2_512_init
#define sha2_512_update qquid_slh_sha2_512_update
#define sha3 qquid_slh_sha3
#define sha3_final qquid_slh_sha3_final
#define sha3_init qquid_slh_sha3_init
#define sha3_update qquid_slh_sha3_update
#define shake qquid_slh_shake
#define shake_out qquid_slh_shake_out
#endif
