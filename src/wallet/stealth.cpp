// Copyright (c) 2026-present The QQuid developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <wallet/stealth.h>

#include <addresstype.h>
#include <bech32.h>
#include <crypto/hmac_sha512.h>
#include <crypto/sha512.h>
#include <pq/pq_api.h>
#include <pq/slhdsa128s.h>
#include <script/solver.h>
#include <support/cleanse.h>
#include <util/strencodings.h>

#include <algorithm>
#include <cstring>

namespace stealth {
namespace {
constexpr char kMasterKey[] = "QQuid/stealth/v1/master";
constexpr char kTagDomain[] = "QQuid/stealth/v1/tag";
constexpr bech32::CharLimit kAddressCharLimit{static_cast<bech32::CharLimit>(3000)};

std::array<uint8_t, 64> Hmac(std::span<const uint8_t> key, std::span<const uint8_t> data)
{
    std::array<uint8_t, 64> out{};
    CHMAC_SHA512(key.data(), key.size()).Write(data.data(), data.size()).Finalize(out.data());
    return out;
}
} // namespace

std::string HrpForChain(ChainType chain)
{
    switch (chain) {
    case ChainType::MAIN: return "qqs";
    case ChainType::REGTEST: return "rqqs";
    default: return "tqqs";
    }
}

std::string EncodeAddress(const StealthAddress& addr, ChainType chain)
{
    std::vector<uint8_t> payload;
    payload.reserve(ADDRESS_PAYLOAD_BYTES);
    payload.push_back(ADDRESS_VERSION);
    payload.insert(payload.end(), addr.ek.begin(), addr.ek.end());
    payload.insert(payload.end(), addr.spend_pubkey.begin(), addr.spend_pubkey.end());
    std::vector<uint8_t> data5;
    ConvertBits<8, 5, true>([&](uint8_t c) { data5.push_back(c); }, payload.begin(), payload.end());
    return bech32::Encode(bech32::Encoding::BECH32M, HrpForChain(chain), data5);
}

std::optional<StealthAddress> DecodeAddress(const std::string& str, ChainType chain)
{
    const auto dec = bech32::Decode(str, kAddressCharLimit);
    if (dec.encoding != bech32::Encoding::BECH32M || dec.hrp != HrpForChain(chain)) return std::nullopt;
    std::vector<uint8_t> payload;
    if (!ConvertBits<5, 8, false>([&](uint8_t c) { payload.push_back(c); }, dec.data.begin(), dec.data.end())) return std::nullopt;
    if (payload.size() != ADDRESS_PAYLOAD_BYTES || payload[0] != ADDRESS_VERSION) return std::nullopt;
    StealthAddress addr;
    const auto ek_begin = payload.begin() + 1;
    addr.ek.assign(ek_begin, ek_begin + pq::MLKEM_PUBLICKEY_BYTES);
    addr.spend_pubkey.assign(ek_begin + pq::MLKEM_PUBLICKEY_BYTES, payload.end());
    if (addr.spend_pubkey[0] != pq::kSchemePrefixSLHDSA128S) return std::nullopt;
    // Reject an encapsulation key that ML-KEM would refuse (FIPS 203 7.2).
    std::array<uint8_t, pq::MLKEM_CIPHERTEXT_BYTES> ct{};
    std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> ss{}, coins{};
    if (!pq::MLKEMEncapsDeterministic(addr.ek, coins, ct, ss)) return std::nullopt;
    memory_cleanse(ss.data(), ss.size());
    return addr;
}

bool DeriveKeys(std::span<const uint8_t> wallet_seed, uint32_t index, StealthKeys& out)
{
    std::vector<uint8_t> input(wallet_seed.begin(), wallet_seed.end());
    for (int i = 0; i < 4; ++i) input.push_back(static_cast<uint8_t>(index >> (8 * i)));
    auto master = Hmac(std::span{reinterpret_cast<const uint8_t*>(kMasterKey), sizeof(kMasterKey) - 1}, input);
    memory_cleanse(input.data(), input.size());

    static constexpr uint8_t kKem[] = {'k', 'e', 'm'};
    static constexpr uint8_t kSpend[] = {'s', 'p', 'e', 'n', 'd'};
    auto kem_coins = Hmac(master, kKem);   // 64 bytes = d || z (FIPS 203 KeyGen_internal)
    auto spend_seed = Hmac(master, kSpend); // first 48 bytes = SLH-DSA SK.seed || SK.prf || PK.seed
    memory_cleanse(master.data(), master.size());

    bool ok = out.kem.GenerateDeterministic(kem_coins);
    memory_cleanse(kem_coins.data(), kem_coins.size());

    std::array<uint8_t, QQUID_SLHDSA128S_PUBLICKEYBYTES> pk{};
    std::array<uint8_t, 1 + QQUID_SLHDSA128S_SECRETKEYBYTES> sk{};
    sk[0] = pq::kSchemePrefixSLHDSA128S;
    ok = ok && qquid_slhdsa128s_keypair_from_seed(pk.data(), sk.data() + 1, spend_seed.data(), QQUID_SLHDSA128S_SEEDBYTES) == 0;
    memory_cleanse(spend_seed.data(), spend_seed.size());
    if (ok) out.spend_key.Set(sk.begin(), sk.end());
    memory_cleanse(sk.data(), sk.size());
    if (!ok || !out.spend_key.IsValid()) return false;

    const CPubKey spend_pub{out.spend_key.GetPubKey()};
    out.address.ek.assign(out.kem.PublicKey().begin(), out.kem.PublicKey().end());
    out.address.spend_pubkey.assign(spend_pub.begin(), spend_pub.end());
    return out.address.spend_pubkey.size() == SPEND_PUBKEY_BYTES;
}

std::vector<uint8_t> OneTimeTagKey(std::span<const uint8_t> ss, std::span<const uint8_t> ct)
{
    std::array<uint8_t, CSHA512::OUTPUT_SIZE> h{};
    CSHA512()
        .Write(reinterpret_cast<const uint8_t*>(kTagDomain), sizeof(kTagDomain) - 1)
        .Write(ss.data(), ss.size())
        .Write(ct.data(), ct.size())
        .Finalize(h.data());
    std::vector<uint8_t> d;
    d.push_back(pq::kSchemePrefixSLHDSA128S);
    d.insert(d.end(), h.begin(), h.begin() + QQUID_SLHDSA128S_PUBLICKEYBYTES);
    return d;
}

CScript OneTimeScript(std::span<const uint8_t> spend_pubkey, std::span<const uint8_t> ss, std::span<const uint8_t> ct)
{
    const std::vector<uint8_t> d{OneTimeTagKey(ss, ct)};
    return GetScriptForMultisig(1, {CPubKey{spend_pubkey}, CPubKey{d}});
}

static std::optional<Payment> BuildPayment(const StealthAddress& addr, std::span<const uint8_t> ct, std::span<const uint8_t> ss)
{
    Payment p;
    p.witness_script = OneTimeScript(addr.spend_pubkey, ss, ct);
    p.output_script = GetScriptForDestination(WitnessV1ScriptHash512{p.witness_script});
    std::vector<uint8_t> data(ANNOUNCE_MAGIC.begin(), ANNOUNCE_MAGIC.end());
    data.insert(data.end(), ct.begin(), ct.end());
    p.announce_script = CScript() << OP_RETURN << data;
    return p;
}

std::optional<Payment> MakePayment(const StealthAddress& addr)
{
    std::array<uint8_t, pq::MLKEM_CIPHERTEXT_BYTES> ct{};
    std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> ss{};
    if (!pq::MLKEMEncaps(addr.ek, ct, ss)) return std::nullopt;
    auto p = BuildPayment(addr, ct, ss);
    memory_cleanse(ss.data(), ss.size());
    return p;
}

std::optional<Payment> MakePaymentDeterministic(const StealthAddress& addr, std::span<const uint8_t> coins)
{
    std::array<uint8_t, pq::MLKEM_CIPHERTEXT_BYTES> ct{};
    std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> ss{};
    if (!pq::MLKEMEncapsDeterministic(addr.ek, coins, ct, ss)) return std::nullopt;
    auto p = BuildPayment(addr, ct, ss);
    memory_cleanse(ss.data(), ss.size());
    return p;
}

std::optional<std::vector<uint8_t>> ParseAnnouncement(const CScript& script)
{
    CScript::const_iterator it = script.begin();
    opcodetype op;
    std::vector<uint8_t> data;
    if (!script.GetOp(it, op) || op != OP_RETURN) return std::nullopt;
    if (!script.GetOp(it, op, data) || it != script.end()) return std::nullopt;
    if (data.size() != ANNOUNCE_DATA_BYTES || !std::equal(ANNOUNCE_MAGIC.begin(), ANNOUNCE_MAGIC.end(), data.begin())) return std::nullopt;
    return std::vector<uint8_t>(data.begin() + ANNOUNCE_MAGIC.size(), data.end());
}

std::vector<Found> ScanTransaction(const CTransaction& tx, const StealthKeys& keys)
{
    std::vector<Found> found;
    for (const CTxOut& out : tx.vout) {
        const auto ct = ParseAnnouncement(out.scriptPubKey);
        if (!ct) continue;
        std::array<uint8_t, pq::MLKEM_SHARED_SECRET_BYTES> ss{};
        // ML-KEM decapsulation never fails on a well-formed ciphertext; a
        // ciphertext for someone else gives an unrelated (implicit-reject) secret.
        if (!pq::MLKEMDecaps(*ct, keys.kem.SecretKey(), ss)) continue;
        const CScript witness_script{OneTimeScript(keys.address.spend_pubkey, ss, *ct)};
        const std::vector<uint8_t> tag_key{OneTimeTagKey(ss, *ct)};
        memory_cleanse(ss.data(), ss.size());
        const CScript expected{GetScriptForDestination(WitnessV1ScriptHash512{witness_script})};
        for (uint32_t i = 0; i < tx.vout.size(); ++i) {
            if (tx.vout[i].scriptPubKey == expected) {
                found.push_back({i, tx.vout[i].nValue, witness_script, tag_key});
            }
        }
    }
    return found;
}

} // namespace stealth
