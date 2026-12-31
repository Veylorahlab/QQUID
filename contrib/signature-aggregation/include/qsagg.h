/* C interface of the aggregate signature proof library. */
#ifndef BITCOIN_SIGNATURE_AGGREGATION_INCLUDE_QSAGG_H
#define BITCOIN_SIGNATURE_AGGREGATION_INCLUDE_QSAGG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1 if the proof is valid for the claims, else 0. */
int qsagg_verify(const uint8_t *proof, size_t proof_len, const uint8_t *claims, size_t claims_len);

/* Proof settings: 0 compact proofs (more memory), 1 low memory (larger proofs). */
#define QSAGG_PROFILE_COMPACT 0
#define QSAGG_PROFILE_LOW_MEMORY 1

/* 1 on success, filling proof and claims (free each with qsagg_free); 0 on malformed input. */
int qsagg_prove(const uint8_t *input, size_t input_len, int profile, uint8_t **proof, size_t *proof_len,
                uint8_t **claims, size_t *claims_len);

/* 1 on success, filling the claims for the signatures in input (same format as for
 * qsagg_prove) without making a proof (free with qsagg_free); 0 on malformed input. */
int qsagg_claims(const uint8_t *input, size_t input_len, uint8_t **claims, size_t *claims_len);

void qsagg_free(uint8_t *ptr, size_t len);

#ifdef __cplusplus
}
#endif

#endif // BITCOIN_SIGNATURE_AGGREGATION_INCLUDE_QSAGG_H
