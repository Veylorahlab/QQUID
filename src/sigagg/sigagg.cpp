// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <sigagg/sigagg.h>

#include <qsagg.h>

#if defined(__has_feature)
#if __has_feature(memory_sanitizer)
#include <sanitizer/msan_interface.h>
#define QSAGG_MSAN_UNPOISON(p, n) __msan_unpoison((p), (n))
#endif
#endif
#ifndef QSAGG_MSAN_UNPOISON
#define QSAGG_MSAN_UNPOISON(p, n) ((void)0)
#endif

namespace sigagg {

namespace {
void PutLE32(std::vector<unsigned char>& out, uint32_t v)
{
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>(v >> (8 * i)));
}

std::vector<unsigned char> TakeBuffer(uint8_t* ptr, size_t len)
{
    // Written by the library, which the memory sanitizer does not see.
    QSAGG_MSAN_UNPOISON(ptr, len);
    std::vector<unsigned char> v(ptr, ptr + len);
    qsagg_free(ptr, len);
    return v;
}
} // namespace

namespace {
std::vector<unsigned char> ProverInput(const std::vector<SignedMessage>& sigs)
{
    std::vector<unsigned char> in;
    for (const auto& s : sigs) {
        in.push_back(static_cast<unsigned char>(s.scheme));
        in.insert(in.end(), s.pubkey.begin(), s.pubkey.end());
        PutLE32(in, static_cast<uint32_t>(s.msg.size()));
        in.insert(in.end(), s.msg.begin(), s.msg.end());
        in.insert(in.end(), s.sig.begin(), s.sig.end());
    }
    return in;
}
} // namespace

bool Commit(const std::vector<SignedMessage>& sigs, std::vector<unsigned char>& claims)
{
    const std::vector<unsigned char> in{ProverInput(sigs)};
    uint8_t* c{nullptr};
    size_t cl{0};
    if (in.empty() || qsagg_claims(in.data(), in.size(), &c, &cl) != 1) return false;
    claims = TakeBuffer(c, cl);
    return true;
}

bool Prove(const std::vector<SignedMessage>& sigs,
           std::vector<unsigned char>& proof,
           std::vector<unsigned char>& claims,
           Profile profile)
{
    const std::vector<unsigned char> in{ProverInput(sigs)};
    uint8_t *p{nullptr}, *c{nullptr};
    size_t pl{0}, cl{0};
    if (qsagg_prove(in.data(), in.size(), static_cast<int>(profile), &p, &pl, &c, &cl) != 1) return false;
    proof = TakeBuffer(p, pl);
    claims = TakeBuffer(c, cl);
    return true;
}

size_t PubKeySize(Scheme scheme) { return scheme == Scheme::MLDSA65 ? 1952 : 2592; }
size_t SignatureSize(Scheme scheme) { return scheme == Scheme::MLDSA65 ? 3309 : 4627; }
size_t CommitmentSize(Scheme scheme) { return scheme == Scheme::MLDSA65 ? 768 : 1024; }

std::vector<unsigned char> EncodeClaims(const std::vector<Claim>& claims)
{
    std::vector<unsigned char> out;
    for (const auto& c : claims) {
        out.push_back(static_cast<unsigned char>(c.scheme));
        out.insert(out.end(), c.pubkey.begin(), c.pubkey.end());
        PutLE32(out, static_cast<uint32_t>(c.msg.size()));
        out.insert(out.end(), c.msg.begin(), c.msg.end());
        out.insert(out.end(), c.w1.begin(), c.w1.end());
    }
    return out;
}

bool DecodeClaims(std::span<const unsigned char> bytes, std::vector<Claim>& claims)
{
    claims.clear();
    size_t pos{0};
    auto take = [&](size_t n, std::vector<unsigned char>& v) {
        if (bytes.size() - pos < n) return false;
        v.assign(bytes.begin() + pos, bytes.begin() + pos + n);
        pos += n;
        return true;
    };
    while (pos < bytes.size()) {
        Claim c;
        const unsigned char tag{bytes[pos++]};
        if (tag != static_cast<unsigned char>(Scheme::MLDSA65) && tag != static_cast<unsigned char>(Scheme::MLDSA87)) return false;
        c.scheme = static_cast<Scheme>(tag);
        std::vector<unsigned char> len;
        if (!take(PubKeySize(c.scheme), c.pubkey) || !take(4, len)) return false;
        const uint32_t msg_len{uint32_t(len[0]) | uint32_t(len[1]) << 8 | uint32_t(len[2]) << 16 | uint32_t(len[3]) << 24};
        if (!take(msg_len, c.msg) || !take(CommitmentSize(c.scheme), c.w1)) return false;
        claims.push_back(std::move(c));
    }
    return true;
}

bool Verify(std::span<const unsigned char> proof, std::span<const unsigned char> claims)
{
    return qsagg_verify(proof.data(), proof.size(), claims.data(), claims.size()) == 1;
}

} // namespace sigagg
