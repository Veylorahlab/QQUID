// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-present The Bitcoin Core developers
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#ifndef BITCOIN_SCRIPT_INTERPRETER_H
#define BITCOIN_SCRIPT_INTERPRETER_H

#include <consensus/amount.h>
#include <hash.h>
#include <primitives/transaction.h>
#include <script/script.h>
#include <script/script_error.h> // IWYU pragma: export
#include <span.h>
#include <uint256.h>
#include <uint512.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

class CPubKey;
class CScript;
class CScriptNum;
struct CScriptWitness;

/** Signature hash types/flags */
enum
{
    SIGHASH_ALL = 1,
    SIGHASH_NONE = 2,
    SIGHASH_SINGLE = 3,
    SIGHASH_ANYONECANPAY = 0x80,
};

/** Script verification flags.
 *
 *  Most flags only add restrictions. PQ_STRICT, WITNESS_V1_512 and SHA512
 *  instead select activation rules and can change acceptance in either
 *  direction. Comparisons that add or remove restrictions must hold these
 *  three flags fixed.
 */
enum : uint32_t {
    SCRIPT_VERIFY_NONE      = 0,

    // Evaluate P2SH subscripts (BIP16).
    SCRIPT_VERIFY_P2SH      = (1U << 0),

    // verify dummy stack item consumed by CHECKMULTISIG is of zero-length (BIP62 rule 7).
    SCRIPT_VERIFY_NULLDUMMY = (1U << 1),

    // Using a non-push operator in the scriptSig causes script failure (BIP62 rule 2).
    SCRIPT_VERIFY_SIGPUSHONLY = (1U << 2),

    // Require minimal encodings for all push operations (OP_0... OP_16, OP_1NEGATE where possible, direct
    // pushes up to 75 bytes, OP_PUSHDATA up to 255 bytes, OP_PUSHDATA2 for anything larger). Evaluating
    // any other push causes the script to fail (BIP62 rule 3).
    // In addition, whenever a stack element is interpreted as a number, it must be of minimal length (BIP62 rule 4).
    SCRIPT_VERIFY_MINIMALDATA = (1U << 3),

    // Discourage use of NOPs reserved for upgrades (NOP1-10)
    //
    // Provided so that nodes can avoid accepting or mining transactions
    // containing executed NOP's whose meaning may change after a soft-fork,
    // thus rendering the script invalid; with this flag set executing
    // discouraged NOPs fails the script. This verification flag will never be
    // a mandatory flag applied to scripts in a block. NOPs that are not
    // executed, e.g.  within an unexecuted IF ENDIF block, are *not* rejected.
    // NOPs that have associated forks to give them new meaning (CLTV, CSV)
    // are not subject to this rule.
    SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_NOPS  = (1U << 4),

    // Require that only a single stack element remains after evaluation. This changes the success criterion from
    // "At least one stack element must remain, and when interpreted as a boolean, it must be true" to
    // "Exactly one stack element must remain, and when interpreted as a boolean, it must be true".
    // (BIP62 rule 6)
    // Note: CLEANSTACK should never be used without P2SH or WITNESS.
    // Note: WITNESS_V0 script execution has behavior similar to CLEANSTACK as part of its
    //       consensus rules. It is automatic there and does not need this flag.
    SCRIPT_VERIFY_CLEANSTACK = (1U << 5),

    // Verify CHECKLOCKTIMEVERIFY
    //
    // See BIP65 for details.
    SCRIPT_VERIFY_CHECKLOCKTIMEVERIFY = (1U << 6),

    // support CHECKSEQUENCEVERIFY opcode
    //
    // See BIP112 for details
    SCRIPT_VERIFY_CHECKSEQUENCEVERIFY = (1U << 7),

    // Support segregated witness
    //
    SCRIPT_VERIFY_WITNESS = (1U << 8),

    // Reject non-v0 witness programs (segwit v1+ disabled).
    //
    SCRIPT_VERIFY_DISCOURAGE_UPGRADABLE_WITNESS_PROGRAM = (1U << 9),

    // Segwit script only: Require the argument of OP_IF/NOTIF to be exactly 0x01 or empty vector
    //
    // Note: WITNESS_V0 script execution has behavior similar to MINIMALIF as part of its policy
    //       rules. It is automatic there and does not depend on this flag.
    SCRIPT_VERIFY_MINIMALIF = (1U << 10),

    // Signature(s) must be empty vector if a CHECK(MULTI)SIG operation failed
    //
    SCRIPT_VERIFY_NULLFAIL = (1U << 11),

    // Making OP_CODESEPARATOR and FindAndDelete fail any non-segwit scripts
    //
    SCRIPT_VERIFY_CONST_SCRIPTCODE = (1U << 12),

    // Activate additional PQ schemes and reject legacy Falcon-512 signatures.
    // Without this flag, only Falcon-512 may authorize signature checks.
    SCRIPT_VERIFY_PQ_STRICT = (1U << 13),

    // Enable native witness v1 64-byte scripthash validation (post-auxpow).
    SCRIPT_VERIFY_WITNESS_V1_512 = (1U << 14),

    // Enable OP_SHA512 opcode (post-auxpow).
    SCRIPT_VERIFY_SHA512 = (1U << 15),

    // Require defined hash-type bytes for nonempty legacy/v0 signatures.
    // Mempool policy only; active witness v1 enforces this without the flag.
    SCRIPT_VERIFY_DEFINED_HASHTYPE = (1U << 16),

    // Refuse old noncanonical Falcon-512 encodings before strict activation.
    // Mempool policy only; strict signature verification is unchanged.
    SCRIPT_VERIFY_FALCON_CANONICAL = (1U << 17),

    // Quidpay: a signature check against a Falcon-512 or ML-DSA-44 public key
    // (NIST categories 1 and 2) fails the script. Consensus on networks whose
    // parameters set fPQStrongSchemesOnly.
    SCRIPT_VERIFY_PQ_STRONG_SCHEMES = (1U << 18),

    // Constants to point to the highest flag in use. Add new flags above this line.
    //
    SCRIPT_VERIFY_END_MARKER
};

struct PrecomputedTransactionData
{
    // Single-SHA256 precomputed data shared by witness v0 sighash.
    uint256 m_prevouts_single_hash;
    uint256 m_sequences_single_hash;
    uint256 m_outputs_single_hash;

    // BIP143 precomputed data (double-SHA256).
    uint256 hashPrevouts, hashSequence, hashOutputs;
    //! Whether the 3 fields above are initialized.
    bool m_bip143_segwit_ready = false;

    // SHA-512 precomputed data for witness v1_512 sighash.
    uint512 hashPrevouts_512, hashSequence_512, hashOutputs_512;
    //! Amounts and locking scripts of all spent outputs, in input order.
    uint512 hashSpentAmounts_512, hashSpentScripts_512;
    //! Whether transaction hashes are initialized; spent-output hashes additionally
    //! require m_spent_outputs_ready.
    bool m_bip143_segwit512_ready = false;

    std::vector<CTxOut> m_spent_outputs;
    //! Whether m_spent_outputs is initialized.
    bool m_spent_outputs_ready = false;

    PrecomputedTransactionData() = default;

    /** Initialize this PrecomputedTransactionData with transaction data.
     *
     * @param[in]   tx             The transaction for which data is being precomputed.
     * @param[in]   spent_outputs  The CTxOuts being spent, one for each tx.vin, in order.
     * @param[in]   force          Whether to precompute data for all optional features,
     *                             regardless of what is in the inputs (used at signing
     *                             time, when the inputs aren't filled in yet). */
    template <class T>
    void Init(const T& tx, std::vector<CTxOut>&& spent_outputs, bool force = false);

    template <class T>
    explicit PrecomputedTransactionData(const T& tx);
};

enum class SigVersion
{
    BASE = 0,        //!< Bare scripts and BIP16 P2SH-wrapped redeemscripts
    WITNESS_V0 = 1,  //!< Witness v0 (P2WPKH and P2WSH); see BIP 141
    WITNESS_V1_512 = 2, //!< Witness v1 (P2WSH-512)
};

/**
 * Quidpay: cost limit on signature checks.
 *
 * Post-quantum signatures are slow to verify, and a script can repeat
 * OP_CHECKSIG, so without a limit a block of such inputs could take longer to
 * verify than the block interval. Within one input, for every signature scheme:
 *  - a check repeated with the same signature, key, script code and signature
 *    version reuses the first result and does not verify again;
 *  - every check that does run (a valid public key of a known scheme and a
 *    non-empty signature) uses SigCheckWeight() of the key's scheme from the
 *    input's budget. Running out fails the script (SCRIPT_ERR_SIG_CHECK_LIMIT).
 * The budget is S + SIG_CHECK_BUDGET_OFFSET, where S is the input's scriptSig
 * size plus its serialized witness size in bytes.
 *
 * A check costs the size of the scheme's public key (SLH-DSA: SLHDSA_CHECK_WEIGHT,
 * or SLHDSA_LARGE_CHECK_WEIGHT for the -192s and -256s sets, since their short keys
 * are far cheaper than their verification). In a P2WSH or P2SH
 * spend every key checked is in the input, so the spend can always try every key.
 * In a bare script the offset covers the keys held in the output: a standard bare
 * multisig (up to 3 keys) can try every key. One SLH-DSA signature leaves room
 * for three checks, of every SLH-DSA set.
 * Extra checks need extra input bytes one-for-one, so verification time stays
 * bounded per byte of block space for every scheme.
 */
static constexpr int64_t SLHDSA_CHECK_WEIGHT{4000};
//! An SLH-DSA-256s check runs about twice as many hashes as a -128s check, and a
//! -192s check about 1.4 times as many. Both use the higher weight.
static constexpr int64_t SLHDSA_LARGE_CHECK_WEIGHT{8000};
static constexpr int64_t SIG_CHECK_BUDGET_OFFSET{8000};

/** Quidpay: the budget a signature check with this public key uses, or 0 when the
 *  key is not a valid key of a known scheme (such a check fails without work). */
int64_t SigCheckWeight(std::span<const unsigned char> pubkey);

/**
 * Quidpay: whether a multisig that contains SLH-DSA keys can always be spent
 * within the budget above, whichever keys sign. OP_CHECKMULTISIG may have to
 * check every key, and an SLH-DSA key adds far less to the input than its check
 * costs, so with too many of them the coins could not be moved. The wallet and
 * the RPCs refuse to make such an address; this is not a consensus rule.
 * Always true when no key is an SLH-DSA key.
 */
bool SLHDSAMultisigFitsCheckLimit(size_t required, std::span<const uint8_t> scheme_prefixes);

/**
 * Quidpay: the size limit on the items of a witness stack (without the witness
 * script itself). An item may be MAX_SCRIPT_ELEMENT_SIZE bytes at most, with one
 * exception: in a wsh512 script, an SLH-DSA-192s or SLH-DSA-256s signature with
 * its hash type byte (exactly 16,225 or 29,793 bytes). There can be as many such
 * items as there are public keys of that scheme in the script and on the stack,
 * so a script without such a key keeps the general limit.
 */
bool CheckWitnessElementSizes(std::span<const std::vector<unsigned char>> stack, const CScript& script, SigVersion sigversion);

struct ScriptExecutionData
{
    //! Quidpay: signature check budget left for this input. Unset only when a single
    //! script is evaluated outside VerifyScript (no transaction input to size it from).
    std::optional<int64_t> m_sig_check_budget;
    //! Quidpay: a signature check already run in this input, and its result.
    struct SigCheck {
        SigVersion sigversion;
        std::vector<unsigned char> sig;
        std::vector<unsigned char> pubkey;
        CScript script_code;
        bool result;
    };
    //! Quidpay: the signature checks already run in this input. At most one entry
    //! per check that used budget, so at most a few hundred (the opcode limit).
    std::vector<SigCheck> m_sig_checks;
};

/** Signature hash sizes */
static constexpr size_t WITNESS_V0_SCRIPTHASH_SIZE = 32;
static constexpr size_t WITNESS_V0_KEYHASH_SIZE = 20;
static constexpr size_t WITNESS_V1_SCRIPTHASH_512_SIZE = 64;

/** Data structure to cache SHA256 midstates for the Post Quantum sighash calculations
 *  (bare, P2SH, P2WPKH, P2WSH). */
class SigHashCache
{
    /** For each sighash mode (ALL, SINGLE, NONE, ALL|ANYONE, SINGLE|ANYONE, NONE|ANYONE),
     *  optionally store a scriptCode which the hash is for, plus a midstate for the SHA256
     *  computation just before adding the hash_type itself. */
    std::optional<std::pair<CScript, HashWriter>> m_cache_entries[6];

    /** Given a hash_type, find which of the 6 cache entries is to be used. */
    int CacheIndex(int32_t hash_type) const noexcept;

public:
    /** Load into writer the SHA256 midstate if found in this cache. */
    [[nodiscard]] bool Load(int32_t hash_type, const CScript& script_code, HashWriter& writer) const noexcept;
    /** Store into this cache object the provided SHA256 midstate. */
    void Store(int32_t hash_type, const CScript& script_code, const HashWriter& writer) noexcept;
};

template <class T>
uint256 SignatureHash(const CScript& scriptCode, const T& txTo, unsigned int nIn, int32_t nHashType, const CAmount& amount, SigVersion sigversion, const PrecomputedTransactionData* cache = nullptr, SigHashCache* sighash_cache = nullptr);

/** Returns false when required spent outputs or the SIGHASH_SINGLE output are missing.
 *  single_output_hash caches the selected output's SHA512 on demand. It must only
 *  be reused for the same transaction and input index, with unchanged outputs. */
template <class T>
bool SignatureHash512(uint512& hash_out, const CScript& scriptCode, const T& txTo, unsigned int nIn, int32_t nHashType, const CAmount& amount, const PrecomputedTransactionData* cache = nullptr, std::optional<uint512>* single_output_hash = nullptr);

class BaseSignatureChecker
{
public:
    virtual bool CheckPostQuantumSignature(const std::vector<unsigned char>& scriptSig, const std::vector<unsigned char>& vchPubKey, const CScript& scriptCode, SigVersion sigversion) const
    {
        return false;
    }

    virtual bool CheckLockTime(const CScriptNum& nLockTime) const
    {
         return false;
    }

    virtual bool CheckSequence(const CScriptNum& nSequence) const
    {
         return false;
    }

    virtual ~BaseSignatureChecker() = default;
};

/** Enum to specify what *TransactionSignatureChecker's behavior should be
 *  when dealing with missing transaction data.
 */
enum class MissingDataBehavior
{
    ASSERT_FAIL,  //!< Abort execution through assertion failure (for consensus code)
    FAIL,         //!< Just act as if the signature was invalid
};

template <class T>
class GenericTransactionSignatureChecker : public BaseSignatureChecker
{
private:
    const T* txTo;
    const MissingDataBehavior m_mdb;
    unsigned int nIn;
    const CAmount amount;
    const PrecomputedTransactionData* txdata;
    // Preactivation mode: Falcon-512 only, with legacy verification permitted.
    // Chain-connected callers derive this from SCRIPT_VERIFY_PQ_STRICT.
    const bool m_allow_legacy;
    mutable SigHashCache m_sighash_cache;
    //! Witness v1 SINGLE output hash, scoped to this checker's transaction/input.
    mutable std::optional<uint512> m_single_output_hash_512;

protected:
    virtual bool VerifyPostQuantumSignature(const std::vector<unsigned char>& vchSig, const CPubKey& vchPubKey, const uint256& sighash) const;
    virtual bool VerifyPostQuantumSignature512(const std::vector<unsigned char>& vchSig, const CPubKey& vchPubKey, const uint512& sighash) const;
    bool AllowLegacy() const { return m_allow_legacy; }

public:
    GenericTransactionSignatureChecker(const T* txToIn, unsigned int nInIn, const CAmount& amountIn, MissingDataBehavior mdb, bool allow_legacy = false) : txTo(txToIn), m_mdb(mdb), nIn(nInIn), amount(amountIn), txdata(nullptr), m_allow_legacy(allow_legacy) {}
    GenericTransactionSignatureChecker(const T* txToIn, unsigned int nInIn, const CAmount& amountIn, const PrecomputedTransactionData& txdataIn, MissingDataBehavior mdb, bool allow_legacy = false) : txTo(txToIn), m_mdb(mdb), nIn(nInIn), amount(amountIn), txdata(&txdataIn), m_allow_legacy(allow_legacy) {}
    bool CheckPostQuantumSignature(const std::vector<unsigned char>& scriptSig, const std::vector<unsigned char>& vchPubKey, const CScript& scriptCode, SigVersion sigversion) const override;
    bool CheckLockTime(const CScriptNum& nLockTime) const override;
    bool CheckSequence(const CScriptNum& nSequence) const override;
};

using TransactionSignatureChecker = GenericTransactionSignatureChecker<CTransaction>;
using MutableTransactionSignatureChecker = GenericTransactionSignatureChecker<CMutableTransaction>;

class DeferringSignatureChecker : public BaseSignatureChecker
{
protected:
    const BaseSignatureChecker& m_checker;

public:
    DeferringSignatureChecker(const BaseSignatureChecker& checker) : m_checker(checker) {}

    bool CheckPostQuantumSignature(const std::vector<unsigned char>& scriptSig, const std::vector<unsigned char>& vchPubKey, const CScript& scriptCode, SigVersion sigversion) const override
    {
        return m_checker.CheckPostQuantumSignature(scriptSig, vchPubKey, scriptCode, sigversion);
    }

    bool CheckLockTime(const CScriptNum& nLockTime) const override
    {
        return m_checker.CheckLockTime(nLockTime);
    }
    bool CheckSequence(const CScriptNum& nSequence) const override
    {
        return m_checker.CheckSequence(nSequence);
    }
};

bool EvalScript(std::vector<std::vector<unsigned char> >& stack, const CScript& script, unsigned int flags, const BaseSignatureChecker& checker, SigVersion sigversion, ScriptExecutionData& execdata, ScriptError* error = nullptr);
bool EvalScript(std::vector<std::vector<unsigned char> >& stack, const CScript& script, unsigned int flags, const BaseSignatureChecker& checker, SigVersion sigversion, ScriptError* error = nullptr);
bool VerifyScript(const CScript& scriptSig, const CScript& scriptPubKey, const CScriptWitness* witness, unsigned int flags, const BaseSignatureChecker& checker, ScriptError* serror = nullptr);
/** As VerifyScript, but the signature check cost limit is computed from
 *  budget_input_size instead of the size of scriptSig and witness. Only for
 *  checking a block whose signatures were replaced by shorter forms. */
bool VerifyScriptWithBudget(const CScript& scriptSig, const CScript& scriptPubKey, const CScriptWitness* witness, unsigned int flags, const BaseSignatureChecker& checker, int64_t budget_input_size, ScriptError* serror = nullptr);

size_t CountWitnessSigOps(const CScript& scriptSig, const CScript& scriptPubKey, const CScriptWitness* witness, unsigned int flags);

int FindAndDelete(CScript& script, const CScript& b);

#endif // BITCOIN_SCRIPT_INTERPRETER_H
