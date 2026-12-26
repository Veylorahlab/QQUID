// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// The proof-of-work hash of a Quidpay block header, for the pool server.
// It calls the node's own yespower code with the node's parameters
// (src/crypto/yespower/quidpay_pow.cpp), so the pool and the node always
// agree on whether a share is a block.

#include <stddef.h>
#include <stdint.h>

#include <crypto/yespower/yespower.h>

#if defined(_WIN32)
#define QPAYPOW_EXPORT __declspec(dllexport)
#else
#define QPAYPOW_EXPORT __attribute__((visibility("default")))
#endif

/** Hash a serialized block header (80 bytes). Returns 1 on success. */
QPAYPOW_EXPORT int qpay_pow_hash(const uint8_t* header, size_t header_len, uint8_t out[32])
{
    static const char pers[] = "Quidpay-yespower-v1";
    const yespower_params_t params = {
        YESPOWER_1_0,
        2048,
        8,
        (const uint8_t*)pers,
        sizeof(pers) - 1,
    };
    yespower_binary_t dst;
    if (!header || !out) return 0;
    if (yespower_tls(header, header_len, &params, &dst) != 0) return 0;
    for (size_t i = 0; i < sizeof(dst.uc); i++) out[i] = dst.uc[i];
    return 1;
}
