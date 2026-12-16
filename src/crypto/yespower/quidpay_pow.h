// Copyright (c) 2024-present The Tidecoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_CRYPTO_YESPOWER_QUIDPAY_POW_H
#define QUIDPAY_CRYPTO_YESPOWER_QUIDPAY_POW_H

#include <span.h>
#include <uint256.h>

#include <cstddef>

bool QuidpayYespowerHash(std::span<const unsigned char> input, uint256& out);

#endif // QUIDPAY_CRYPTO_YESPOWER_QUIDPAY_POW_H
