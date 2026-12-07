// Copyright (c) 2026-present The QQuid developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef QQUID_WALLET_STEALTH_H
#define QQUID_WALLET_STEALTH_H

#include <key.h>
#include <pq/pq_api.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <util/chaintype.h>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <vector>

/**
 * QQuid quantum-safe stealth addresses, version 1.
 *
 * A stealth address is a reusable public address. Payments to it land in
 * fresh, unlinkable outputs, and only the recipient can find them.
 *
 * Address = bech32m(hrp, 0x01 || ek || spend_pubkey)
 *   ek           ML-KEM-1024 encapsulation key (1568 bytes, FIPS 203)
 *   spend_pubkey prefixed SLH-DSA-SHAKE-128s public key (33 bytes, FIPS 205)
 *
 * Paying (sender):
 *   (ct, ss) = ML-KEM-1024.Encaps(ek)
 *   tag      = SHA512("QQuid/stealth/v1/tag" || ss || ct)[0:32]
 *   D        = 0x0C || tag          (a well-formed SLH-DSA public key nobody can sign for)
 *   output   = wsh512(multi(1, spend_pubkey, D))   witness v1 SHA-512 script hash
 *   announce = OP_RETURN "QQS1" || ct
 *
 * Every payment has a different D, so every output script hash is different
 * and unrelated to the address. Only the holder of the ML-KEM decapsulation
 * key can recompute D. Spending uses the hash-based SLH-DSA spend key.
 *
 * Limits (documented in doc/qquid.md): spending reveals spend_pubkey, so a
 * recipient's *spent* stealth outputs become linkable to each other (not to
 * the address). Amounts are not hidden.
 */
namespace stealth {

static constexpr uint8_t ADDRESS_VERSION{0x01};
static constexpr std::array<uint8_t, 4> ANNOUNCE_MAGIC{'Q', 'Q', 'S', '1'};
static constexpr size_t SPEND_PUBKEY_BYTES{pq::kSLHDSA128SInfo.pubkey_bytes + 1};
static constexpr size_t ADDRESS_PAYLOAD_BYTES{1 + pq::MLKEM_PUBLICKEY_BYTES + SPEND_PUBKEY_BYTES};
static constexpr size_t ANNOUNCE_DATA_BYTES{ANNOUNCE_MAGIC.size() + pq::MLKEM_CIPHERTEXT_BYTES};

struct StealthAddress {
    std::vector<uint8_t> ek;          //!< ML-KEM-1024 encapsulation key
    std::vector<uint8_t> spend_pubkey; //!< prefixed SLH-DSA public key
};

/** Recipient secrets, derived deterministically from a 64-byte master. */
struct StealthKeys {
    pq::MLKEMKeypair kem;
    CKey spend_key;
    StealthAddress address;
};

std::string HrpForChain(ChainType chain);
std::string EncodeAddress(const StealthAddress& addr, ChainType chain);
std::optional<StealthAddress> DecodeAddress(const std::string& str, ChainType chain);

/** Derive the recipient keys from a wallet seed and an address index. */
bool DeriveKeys(std::span<const uint8_t> wallet_seed, uint32_t index, StealthKeys& out);

/** Build the one-time witness script for a payment, from the shared secret. */
CScript OneTimeScript(std::span<const uint8_t> spend_pubkey, std::span<const uint8_t> ss, std::span<const uint8_t> ct);
/** The one-time "dummy" public key D used in the script (hex, for descriptors). */
std::vector<uint8_t> OneTimeTagKey(std::span<const uint8_t> ss, std::span<const uint8_t> ct);

struct Payment {
    CScript witness_script; //!< multi(1, spend, D)
    CScript output_script;  //!< witness v1 SHA-512 script hash of witness_script
    CScript announce_script; //!< OP_RETURN magic || ct
};
/** Sender side: encapsulate to the address and build the scripts. */
std::optional<Payment> MakePayment(const StealthAddress& addr);
/** Sender side, deterministic (tests): coins must be 32 bytes. */
std::optional<Payment> MakePaymentDeterministic(const StealthAddress& addr, std::span<const uint8_t> coins);

/** If `script` is a QQuid stealth announcement, return its ciphertext. */
std::optional<std::vector<uint8_t>> ParseAnnouncement(const CScript& script);

struct Found {
    uint32_t vout;
    CAmount amount;
    CScript witness_script;
    std::vector<uint8_t> tag_key; //!< D
};
/** Recipient side: check one transaction for payments to `keys`. */
std::vector<Found> ScanTransaction(const CTransaction& tx, const StealthKeys& keys);

} // namespace stealth

#endif // QQUID_WALLET_STEALTH_H
