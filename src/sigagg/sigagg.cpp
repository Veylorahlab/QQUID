// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/sigagg.h>

#include <qsagg.h>

namespace sigagg {

namespace {
void PutLE32(std::vector<unsigned char>& out, uint32_t v)
{
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>(v >> (8 * i)));
}

std::vector<unsigned char> TakeBuffer(uint8_t* ptr, size_t len)
{
    std::vector<unsigned char> v(ptr, ptr + len);
    qsagg_free(ptr, len);
    return v;
}
} // namespace

bool Prove(const std::vector<SignedMessage>& sigs,
           std::vector<unsigned char>& proof,
           std::vector<unsigned char>& claims)
{
    std::vector<unsigned char> in;
    for (const auto& s : sigs) {
        in.push_back(static_cast<unsigned char>(s.scheme));
        in.insert(in.end(), s.pubkey.begin(), s.pubkey.end());
        PutLE32(in, static_cast<uint32_t>(s.msg.size()));
        in.insert(in.end(), s.msg.begin(), s.msg.end());
        in.insert(in.end(), s.sig.begin(), s.sig.end());
    }
    uint8_t *p{nullptr}, *c{nullptr};
    size_t pl{0}, cl{0};
    if (qsagg_prove(in.data(), in.size(), &p, &pl, &c, &cl) != 1) return false;
    proof = TakeBuffer(p, pl);
    claims = TakeBuffer(c, cl);
    return true;
}

bool Verify(std::span<const unsigned char> proof, std::span<const unsigned char> claims)
{
    return qsagg_verify(proof.data(), proof.size(), claims.data(), claims.size()) == 1;
}

} // namespace sigagg
