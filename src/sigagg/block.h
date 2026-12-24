// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QUIDPAY_SIGAGG_BLOCK_H
#define QUIDPAY_SIGAGG_BLOCK_H

#include <sigagg/sigagg.h>

#include <string>
#include <vector>

class CBlock;
class CBlockUndo;

namespace sigagg {

struct BlockSignatures {
    //! ML-DSA signatures that passed, in the order the scripts checked them.
    std::vector<SignedMessage> mldsa;
    //! Every other signature that passed (SLH-DSA and others): stays plain.
    size_t other_count{0};
    size_t other_bytes{0};
};

//! Re-runs every input script of a connected block with a checker that records
//! each signature that passes. Needs the block's undo data for the spent
//! outputs. False, with a reason, if any script fails.
bool CollectBlockSignatures(const CBlock& block, const CBlockUndo& undo, unsigned int flags,
                            BlockSignatures& out, std::string& error);

} // namespace sigagg

#endif // QUIDPAY_SIGAGG_BLOCK_H
