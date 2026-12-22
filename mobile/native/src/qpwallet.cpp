// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

#include <qpwallet.h>

#include <pq/pq_api.h>
#include <pq/pq_scheme.h>
#include <pq/pqhd_kdf.h>
#include <support/cleanse.h>

#include <algorithm>
#include <array>
#include <span>
#include <vector>

int qpw_scheme_sizes(uint8_t scheme_prefix, size_t* pubkey_len, size_t* seckey_len, size_t* sig_max)
{
    const pq::SchemeInfo* info = pq::SchemeFromPrefix(scheme_prefix);
    if (!info) return 0;
    if (pubkey_len) *pubkey_len = info->pubkey_bytes + 1;
    if (seckey_len) *seckey_len = info->seckey_bytes;
    if (sig_max) *sig_max = info->sig_bytes_max;
    return 1;
}

int qpw_seed_id(const uint8_t seed32[32], uint8_t seed_id_out[32])
{
    if (!seed32 || !seed_id_out) return 0;
    const pqhd::SeedID32 id = pqhd::ComputeSeedID32(std::span<const uint8_t, 32>(seed32, 32));
    std::copy(id.begin(), id.end(), seed_id_out);
    return 1;
}

int qpw_derive_keypair(const uint8_t seed32[32], const uint32_t path[6],
                       uint8_t* pubkey_out, size_t pubkey_cap, size_t* pubkey_len,
                       uint8_t* seckey_out, size_t seckey_cap, size_t* seckey_len)
{
    if (!seed32 || !path || !pubkey_out || !pubkey_len || !seckey_out || !seckey_len) return 0;
    const std::span<const uint32_t> path_span(path, 6);
    if (!pqhd::ValidateV1LeafPath(path_span)) return 0;

    const pqhd::Node master = pqhd::MakeMasterNode(std::span<const uint8_t, 32>(seed32, 32));
    const auto leaf = pqhd::DerivePath(master, path_span);
    if (!leaf) return 0;
    const auto material = pqhd::DeriveLeafMaterialV1(leaf->node_secret, path_span);
    if (!material) return 0;

    std::vector<uint8_t> pk;
    pq::SecureKeyBytes sk;
    if (!pq::KeyGenFromLeafMaterial(/*pqhd_version=*/1, *material, pk, sk)) return 0;

    std::vector<unsigned char> prefixed;
    if (!pq::EncodePubKey(material->scheme_id, pk, prefixed)) return 0;
    if (prefixed.size() > pubkey_cap || sk.size() > seckey_cap) return 0;

    std::copy(prefixed.begin(), prefixed.end(), pubkey_out);
    *pubkey_len = prefixed.size();
    std::copy(sk.begin(), sk.end(), seckey_out);
    *seckey_len = sk.size();
    return 1;
}

int qpw_sign64(uint8_t scheme_prefix, const uint8_t* seckey, size_t seckey_len,
               const uint8_t msg64[64], uint8_t* sig_out, size_t sig_cap, size_t* sig_len)
{
    if (!seckey || !msg64 || !sig_out || !sig_len) return 0;
    const pq::SchemeInfo* info = pq::SchemeFromPrefix(scheme_prefix);
    if (!info) return 0;
    std::vector<unsigned char> sig;
    if (!pq::Sign64(*info, std::span<const unsigned char>(msg64, 64),
                    std::span<const unsigned char>(seckey, seckey_len), sig, /*legacy_mode=*/false)) {
        return 0;
    }
    if (sig.size() > sig_cap) return 0;
    std::copy(sig.begin(), sig.end(), sig_out);
    *sig_len = sig.size();
    return 1;
}

int qpw_verify64(const uint8_t* pubkey, size_t pubkey_len, const uint8_t msg64[64],
                 const uint8_t* sig, size_t sig_len)
{
    if (!pubkey || !msg64 || !sig) return 0;
    return pq::VerifyPrefixed64(std::span<const unsigned char>(msg64, 64),
                                std::span<const unsigned char>(sig, sig_len),
                                std::span<const unsigned char>(pubkey, pubkey_len),
                                /*legacy_mode=*/false) ? 1 : 0;
}

void qpw_wipe(void* ptr, size_t len)
{
    if (ptr && len) memory_cleanse(ptr, len);
}
