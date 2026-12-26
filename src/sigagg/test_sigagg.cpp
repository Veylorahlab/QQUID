// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

// Signs with the node's own ML-DSA code, aggregates through the C interface,
// and checks that only the untouched proof passes.

#include <sigagg/sigagg.h>

#include <pq/pq_api.h>
#include <util/translation.h>

#include <tinyformat.h>

#include <iostream>
#include <cstdlib>
#include <vector>

const TranslateFn G_TRANSLATION_FUN{nullptr};

namespace {
int g_failures{0};

void Check(bool ok, const char* what)
{
    std::cout << (ok ? "ok" : "FAILED") << ": " << what << "\n";
    if (!ok) ++g_failures;
}

sigagg::SignedMessage MakeSigned(const pq::SchemeInfo& info, sigagg::Scheme scheme, unsigned char tag)
{
    std::vector<unsigned char> pk(info.pubkey_bytes), sk(info.seckey_bytes), sig;
    std::vector<unsigned char> msg(32, tag);
    if (!pq::GenerateKeyPair(info, pk, sk) || !pq::Sign(info, msg, sk, sig, false) ||
        !pq::Verify(info, msg, sig, pk, false)) {
        std::cout << "FAILED: signing\n";
        std::exit(1);
    }
    return {scheme, pk, msg, sig};
}
} // namespace

int main()
{
    std::vector<sigagg::SignedMessage> sigs;
    for (unsigned char i = 0; i < 3; ++i) {
        sigs.push_back(MakeSigned(pq::kMLDSA65Info, sigagg::Scheme::MLDSA65, i));
        sigs.push_back(MakeSigned(pq::kMLDSA87Info, sigagg::Scheme::MLDSA87, 100 + i));
    }

    std::vector<unsigned char> proof, claims;
    Check(sigagg::Prove(sigs, proof, claims), "proof made for 3 ML-DSA-65 and 3 ML-DSA-87 signatures");
    tfm::format(std::cout, "proof %u bytes, signatures %u bytes\n", proof.size(),
                sigs.size() / 2 * (pq::kMLDSA65Info.sig_bytes_max + pq::kMLDSA87Info.sig_bytes_max));
    Check(sigagg::Verify(proof, claims), "valid proof accepted");

    auto claims_bad = claims;
    claims_bad.back() ^= 1;
    Check(!sigagg::Verify(proof, claims_bad), "changed commitment refused");

    auto claims_msg = claims;
    claims_msg[1 + pq::kMLDSA65Info.pubkey_bytes + 4] ^= 1;
    Check(!sigagg::Verify(proof, claims_msg), "changed message refused");

    auto proof_bad = proof;
    proof_bad[proof_bad.size() / 3] ^= 1;
    Check(!sigagg::Verify(proof_bad, claims), "changed proof refused");
    Check(!sigagg::Verify({}, claims), "empty proof refused");

    // A forged signature: the prover still runs, the checker refuses.
    auto forged = sigs;
    forged[2].sig[100] ^= 1;
    Check(!pq::Verify(pq::kMLDSA65Info, forged[2].msg, forged[2].sig, forged[2].pubkey, false), "forged signature fails the normal check");
    std::vector<unsigned char> p2, c2;
    if (sigagg::Prove(forged, p2, c2)) {
        Check(!sigagg::Verify(p2, c2), "proof over a forged signature refused");
    } else {
        Check(true, "forged signature refused before proving");
    }

    std::cout << g_failures << " failure(s)\n";
    return g_failures == 0 ? 0 : 1;
}
