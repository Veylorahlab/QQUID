// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <addresstype.h>
#include <coins.h>
#include <crypto/sha256.h>
#include <crypto/sha512.h>
#include <key.h>
#include <policy/policy.h>
#include <pq/pq_api.h>
#include <pq/pq_scheme.h>
#include <primitives/transaction.h>
#include <pubkey.h>
#include <script/descriptor.h>
#include <script/interpreter.h>
#include <script/script.h>
#include <script/script_error.h>
#include <script/signingprovider.h>
#include <test/util/setup_common.h>
#include <test/util/transaction_utils.h>
#include <uint256.h>
#include <util/strencodings.h>

#include <boost/test/unit_test.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <utility>
#include <vector>

// Quidpay: SLH-DSA-192s and SLH-DSA-256s signatures are over the general
// 8,192-byte limit on script elements. The limit is raised for them alone, and
// only in wsh512 scripts that hold a key of the same scheme.

namespace {
using Item = std::vector<unsigned char>;

constexpr unsigned int FLAGS{SCRIPT_VERIFY_P2SH | SCRIPT_VERIFY_WITNESS | SCRIPT_VERIFY_PQ_STRICT | SCRIPT_VERIFY_WITNESS_V1_512 |
                             SCRIPT_VERIFY_PQ_STRONG_SCHEMES};
constexpr std::array LARGE_SCHEMES{pq::SchemeId::SLHDSA_192S, pq::SchemeId::SLHDSA_256S};
constexpr size_t SIG_192S{16'225}; //!< signature and hash type byte
constexpr size_t SIG_256S{29'793};

/** Making a key takes a third of a second, so every test uses the same few. */
const CKey& MakeKey(pq::SchemeId scheme, uint8_t salt)
{
    static std::map<std::pair<pq::SchemeId, uint8_t>, CKey> keys;
    auto [it, inserted]{keys.try_emplace({scheme, salt})};
    if (inserted) {
        std::array<unsigned char, 64> material{};
        const std::array<unsigned char, 2> in{static_cast<unsigned char>(scheme), salt};
        CSHA512().Write(in.data(), in.size()).Finalize(material.data());
        std::vector<unsigned char> pk;
        pq::SecureKeyBytes sk;
        BOOST_REQUIRE(pq::KeyGenFromSeed(1, scheme, material, pk, sk));
        it->second.Set(sk.begin(), sk.end());
        BOOST_REQUIRE(it->second.IsValid());
    }
    return it->second;
}

Item PubKey(pq::SchemeId scheme, uint8_t salt = 0) { return ToByteVector(MakeKey(scheme, salt).GetPubKey()); }

/** A spend of an output that commits to `witness_script`. */
struct Spend {
    CMutableTransaction credit;
    CMutableTransaction tx;
    CScript witness_script;
    SigVersion version;
    PrecomputedTransactionData txdata;

    Spend(const CScript& script, SigVersion version_in) : witness_script{script}, version{version_in}
    {
        CScript script_pubkey;
        if (version == SigVersion::WITNESS_V1_512) {
            script_pubkey = GetScriptForDestination(WitnessV1ScriptHash512{script});
        } else {
            uint256 program;
            CSHA256().Write(script.data(), script.size()).Finalize(program.begin());
            script_pubkey = CScript() << OP_0 << ToByteVector(program);
        }
        credit = BuildCreditingTransaction(script_pubkey, 1);
        tx = BuildSpendingTransaction(CScript(), CScriptWitness(), CTransaction(credit));
        txdata.Init(tx, {credit.vout[0]}, /*force=*/true);
    }

    Item Sign(const CKey& key) const
    {
        Item sig;
        if (version == SigVersion::WITNESS_V1_512) {
            uint512 hash;
            BOOST_REQUIRE(SignatureHash512(hash, witness_script, tx, 0, SIGHASH_ALL, credit.vout[0].nValue, &txdata));
            BOOST_REQUIRE(key.Sign512(hash, sig));
        } else {
            BOOST_REQUIRE(key.Sign(SignatureHash(witness_script, tx, 0, SIGHASH_ALL, credit.vout[0].nValue, version), sig));
        }
        sig.push_back(SIGHASH_ALL);
        return sig;
    }

    ScriptError Verify(std::vector<Item> stack)
    {
        stack.emplace_back(witness_script.begin(), witness_script.end());
        tx.vin[0].scriptWitness.stack = std::move(stack);
        const MutableTransactionSignatureChecker checker{&tx, 0, credit.vout[0].nValue, txdata, MissingDataBehavior::ASSERT_FAIL, /*allow_legacy=*/false};
        ScriptError err;
        const bool ok{VerifyScript(tx.vin[0].scriptSig, credit.vout[0].scriptPubKey, &tx.vin[0].scriptWitness, FLAGS, checker, &err)};
        BOOST_CHECK_EQUAL(ok, err == SCRIPT_ERR_OK);
        return err;
    }

    /** Whether policy takes the witness that the last Verify() call set. */
    bool IsStandard() const
    {
        CCoinsView base;
        CCoinsViewCache coins{&base};
        coins.AddCoin(tx.vin[0].prevout, Coin{credit.vout[0], 1, false}, false);
        return IsWitnessStandard(CTransaction{tx}, coins);
    }
};
} // namespace

BOOST_FIXTURE_TEST_SUITE(pq_large_signature_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(sizes)
{
    BOOST_CHECK_EQUAL(pq::kSLHDSA192SInfo.prefix, 0x0D);
    BOOST_CHECK_EQUAL(pq::kSLHDSA256SInfo.prefix, 0x0E);
    BOOST_CHECK_EQUAL(pq::kSLHDSA192SInfo.sig_bytes_max + 1, SIG_192S);
    BOOST_CHECK_EQUAL(pq::kSLHDSA256SInfo.sig_bytes_max + 1, SIG_256S);
    // Every other signature fits the general limit, so needs no exception.
    for (const auto* info : pq::kKnownSchemes) {
        BOOST_CHECK_EQUAL(info->sig_bytes_max + 1 > MAX_SCRIPT_ELEMENT_SIZE, pq::IsLargeSignatureScheme(info->prefix));
    }
}

BOOST_AUTO_TEST_CASE(single_key_spend)
{
    for (const auto scheme : LARGE_SCHEMES) {
        BOOST_TEST_CONTEXT(pq::SchemeFromId(scheme)->name) {
            Spend spend{CScript() << PubKey(scheme) << OP_CHECKSIG, SigVersion::WITNESS_V1_512};
            const Item sig{spend.Sign(MakeKey(scheme, 0))};
            BOOST_CHECK_EQUAL(sig.size(), pq::SchemeFromId(scheme)->sig_bytes_max + 1);
            BOOST_CHECK_EQUAL(spend.Verify({sig}), SCRIPT_ERR_OK);
            BOOST_CHECK(spend.IsStandard());

            Item bad{sig};
            bad[1000] ^= 1;
            BOOST_CHECK_EQUAL(spend.Verify({bad}), SCRIPT_ERR_EVAL_FALSE);
            // One byte more or less is over the general limit and gets no exception.
            for (const size_t size : {sig.size() - 1, sig.size() + 1}) {
                Item resized{sig};
                resized.resize(size);
                BOOST_CHECK_EQUAL(spend.Verify({resized}), SCRIPT_ERR_PUSH_SIZE);
                BOOST_CHECK(!spend.IsStandard());
            }
        }
    }
}

BOOST_AUTO_TEST_CASE(only_in_wsh512)
{
    // The same script behind a version 0 witness program keeps the general limit.
    for (const auto scheme : LARGE_SCHEMES) {
        Spend spend{CScript() << PubKey(scheme) << OP_CHECKSIG, SigVersion::WITNESS_V0};
        BOOST_CHECK_EQUAL(spend.Verify({Item(pq::SchemeFromId(scheme)->sig_bytes_max + 1, 0x01)}), SCRIPT_ERR_PUSH_SIZE);
    }
}

BOOST_AUTO_TEST_CASE(element_limit)
{
    const auto allowed = [](const std::vector<Item>& stack, const CScript& script, SigVersion version = SigVersion::WITNESS_V1_512) {
        return CheckWitnessElementSizes(stack, script, version);
    };
    const Item sig192(SIG_192S, 0x01), sig256(SIG_256S, 0x01);
    // Keys of the right length and prefix. Whether they are good keys does not matter here.
    Item key192(49, 0x02), key256(65, 0x03);
    key192[0] = 0x0D;
    key256[0] = 0x0E;
    const CScript script192{CScript() << key192 << OP_CHECKSIG};
    const CScript script256{CScript() << key256 << OP_CHECKSIG};
    const CScript no_key{CScript() << PubKey(pq::SchemeId::MLDSA_87) << OP_CHECKSIG};

    // Without a large key, the limit is what it always was.
    BOOST_CHECK(allowed({}, no_key));
    BOOST_CHECK(allowed({Item(MAX_SCRIPT_ELEMENT_SIZE)}, no_key));
    BOOST_CHECK(!allowed({Item(MAX_SCRIPT_ELEMENT_SIZE + 1)}, no_key));
    BOOST_CHECK(!allowed({sig192}, no_key));
    BOOST_CHECK(!allowed({sig256}, no_key));

    // A key allows a signature of its own scheme, and one only.
    BOOST_CHECK(allowed({sig192}, script192));
    BOOST_CHECK(allowed({sig256}, script256));
    BOOST_CHECK(!allowed({sig256}, script192));
    BOOST_CHECK(!allowed({sig192}, script256));
    BOOST_CHECK(!allowed({sig192, sig192}, script192));
    BOOST_CHECK(!allowed({Item(MAX_SCRIPT_ELEMENT_SIZE + 1)}, script192));
    BOOST_CHECK(allowed({sig192, sig256}, CScript() << key192 << OP_CHECKSIGVERIFY << key256 << OP_CHECKSIG));
    BOOST_CHECK(allowed({sig192, sig192}, CScript() << OP_2 << key192 << key192 << OP_2 << OP_CHECKMULTISIG));

    // The key can be on the stack, for a script that has only its hash.
    const CScript by_hash{CScript() << OP_DUP << OP_HASH160 << Item(20) << OP_EQUALVERIFY << OP_CHECKSIG};
    BOOST_CHECK(!allowed({sig192}, by_hash));
    BOOST_CHECK(allowed({sig192, key192}, by_hash));

    // Not in any other script version.
    for (const auto version : {SigVersion::BASE, SigVersion::WITNESS_V0}) {
        BOOST_CHECK(!allowed({sig192}, script192, version));
        BOOST_CHECK(allowed({Item(MAX_SCRIPT_ELEMENT_SIZE)}, script192, version));
    }

    // Something that only looks like a key: wrong length, wrong prefix, or cut off.
    Item short_key(key192.begin(), key192.end() - 1);
    BOOST_CHECK(!allowed({sig192}, CScript() << short_key << OP_CHECKSIG));
    Item other_prefix{key192};
    other_prefix[0] = 0x0C;
    BOOST_CHECK(!allowed({sig192}, CScript() << other_prefix << OP_CHECKSIG));
    CScript cut_off;
    cut_off.insert(cut_off.end(), 49);
    cut_off.insert(cut_off.end(), key192.begin(), key192.end() - 1);
    BOOST_CHECK(!allowed({sig192}, cut_off));
}

BOOST_AUTO_TEST_CASE(vault_and_multisig)
{
    // Both must sign: ML-DSA-87 and SLH-DSA-256s over the same transaction.
    const CKey& ml{MakeKey(pq::SchemeId::MLDSA_87, 1)};
    const CKey& slh{MakeKey(pq::SchemeId::SLHDSA_256S, 0)};
    Spend vault{GetScriptForMultisig(2, {ml.GetPubKey(), slh.GetPubKey()}), SigVersion::WITNESS_V1_512};
    const Item ml_sig{vault.Sign(ml)}, slh_sig{vault.Sign(slh)};
    BOOST_CHECK_EQUAL(vault.Verify({{}, ml_sig, slh_sig}), SCRIPT_ERR_OK);
    BOOST_CHECK(vault.IsStandard());
    BOOST_CHECK(vault.Verify({{}, ml_sig, ml_sig}) != SCRIPT_ERR_OK);
    BOOST_CHECK(vault.Verify({{}, {}, slh_sig}) != SCRIPT_ERR_OK);

    // One of three, signed by the key that is tried last: three checks of the
    // larger weight fit the budget one signature brings.
    for (const auto scheme : LARGE_SCHEMES) {
        Spend multi{GetScriptForMultisig(1, {MakeKey(scheme, 0).GetPubKey(), MakeKey(scheme, 1).GetPubKey(), MakeKey(scheme, 2).GetPubKey()}), SigVersion::WITNESS_V1_512};
        BOOST_CHECK_EQUAL(multi.Verify({{}, multi.Sign(MakeKey(scheme, 0))}), SCRIPT_ERR_OK);
    }
}

BOOST_AUTO_TEST_CASE(check_weight)
{
    for (const auto scheme : LARGE_SCHEMES) {
        BOOST_CHECK_EQUAL(SigCheckWeight(PubKey(scheme)), SLHDSA_LARGE_CHECK_WEIGHT);
        // Many different checks of one signature: refused once the budget is gone.
        CScript script{CScript() << PubKey(scheme)};
        for (int i = 0; i < 50; ++i) script << OP_2DUP << OP_CHECKSIG << OP_DROP << OP_CODESEPARATOR;
        script << OP_CHECKSIG;
        Spend spend{script, SigVersion::WITNESS_V1_512};
        BOOST_CHECK_EQUAL(spend.Verify({Item(pq::SchemeFromId(scheme)->sig_bytes_max + 1, 0x01)}), SCRIPT_ERR_SIG_CHECK_LIMIT);
    }
}

BOOST_AUTO_TEST_CASE(multisig_fits_check_limit)
{
    const auto fits = [](size_t required, size_t keys, const pq::SchemeInfo& scheme) {
        return SLHDSAMultisigFitsCheckLimit(required, std::vector<uint8_t>(keys, scheme.prefix));
    };
    BOOST_CHECK(fits(1, 3, pq::kSLHDSA128SInfo) && !fits(1, 4, pq::kSLHDSA128SInfo));
    BOOST_CHECK(fits(1, 3, pq::kSLHDSA192SInfo) && !fits(1, 4, pq::kSLHDSA192SInfo));
    BOOST_CHECK(fits(1, 4, pq::kSLHDSA256SInfo) && !fits(1, 5, pq::kSLHDSA256SInfo));
    BOOST_CHECK(fits(2, 5, pq::kSLHDSA192SInfo) && !fits(2, 6, pq::kSLHDSA192SInfo));
    BOOST_CHECK(fits(1, 20, pq::kMLDSA65Info));

    // The limit is where consensus puts it: with the signature of the key that
    // is tried last, 1-of-3 is accepted and 1-of-4 is not.
    for (const size_t keys : {3, 4}) {
        CScript script{CScript() << OP_1};
        for (size_t i = 0; i < keys; ++i) script << PubKey(pq::SchemeId::SLHDSA_192S, i);
        script << static_cast<int64_t>(keys) << OP_CHECKMULTISIG;
        Spend spend{script, SigVersion::WITNESS_V1_512};
        BOOST_CHECK_EQUAL(spend.Verify({{}, spend.Sign(MakeKey(pq::SchemeId::SLHDSA_192S, 0))}), keys == 3 ? SCRIPT_ERR_OK : SCRIPT_ERR_SIG_CHECK_LIMIT);

        std::string descriptor{"wsh512(multi(1"};
        for (size_t i = 0; i < keys; ++i) descriptor += "," + HexStr(PubKey(pq::SchemeId::SLHDSA_192S, i));
        FlatSigningProvider provider;
        std::string error;
        BOOST_CHECK_EQUAL(Parse(descriptor + "))", provider, error).empty(), keys == 4);
    }
}

BOOST_AUTO_TEST_CASE(descriptors)
{
    // Outside wsh512() such a key could never sign, so coins would be lost.
    for (const auto scheme : LARGE_SCHEMES) {
        const std::string key{HexStr(PubKey(scheme))};
        const auto parses = [&](const std::string& descriptor) {
            FlatSigningProvider provider;
            std::string error;
            const bool ok{!Parse(descriptor, provider, error).empty()};
            if (!ok) BOOST_CHECK_MESSAGE(error.find("can only be used inside wsh512()") != std::string::npos, descriptor.substr(0, 20) << ": " << error);
            return ok;
        };
        BOOST_CHECK(parses("wsh512(pk(" + key + "))"));
        BOOST_CHECK(parses("wsh512(pkh(" + key + "))"));
        BOOST_CHECK(parses("wsh512(multi(1," + key + "))"));
        BOOST_CHECK(parses("wsh512(and_v(v:pk(" + key + "),older(10)))"));
        for (const std::string function : {"pk(", "pkh(", "wpkh(", "sh(wpkh(", "sh(pk(", "wsh(pk(", "sh(wsh(pk(", "multi(1,", "wsh(multi(1,", "combo("}) {
            const auto depth{std::count(function.begin(), function.end(), '(')};
            BOOST_CHECK_MESSAGE(!parses(function + key + std::string(depth, ')')), function);
        }
        BOOST_CHECK(!parses("wsh(and_v(v:pk(" + key + "),older(10)))"));
    }
}

BOOST_AUTO_TEST_SUITE_END()
