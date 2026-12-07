// Copyright (c) 2026-present The QQuid developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <chainparams.h>
#include <core_io.h>
#include <interfaces/chain.h>
#include <key_io.h>
#include <primitives/block.h>
#include <rpc/server.h>
#include <rpc/util.h>
#include <script/descriptor.h>
#include <util/strencodings.h>
#include <wallet/coincontrol.h>
#include <wallet/rpc/util.h>
#include <wallet/stealth.h>
#include <wallet/wallet.h>

#include <univalue.h>

namespace wallet {
UniValue SendMoney(CWallet& wallet, const CCoinControl& coin_control, std::vector<CRecipient>& recipients, mapValue_t map_value, bool verbose);
RPCHelpMan importdescriptors();

namespace {
void DeriveStealthKeys(const CWallet& wallet, uint32_t index, stealth::StealthKeys& keys) EXCLUSIVE_LOCKS_REQUIRED(wallet.cs_wallet)
{
    const auto policy{wallet.GetPQHDPolicy()};
    if (!policy) throw JSONRPCError(RPC_WALLET_ERROR, "Wallet has no PQHD seed; stealth addresses need one");
    const auto seed{wallet.GetPQHDSeed(policy->default_seed_id)};
    if (!seed) throw JSONRPCError(RPC_WALLET_UNLOCK_NEEDED, "Cannot read the wallet's PQHD seed. Unlock the wallet first.");
    if (!stealth::DeriveKeys(seed->Span(), index, keys)) throw JSONRPCError(RPC_WALLET_ERROR, "Stealth key derivation failed");
}

uint32_t ParseIndex(const UniValue& v)
{
    if (v.isNull()) return 0;
    const int64_t i{v.getInt<int64_t>()};
    if (i < 0 || i > 0x7fffffff) throw JSONRPCError(RPC_INVALID_PARAMETER, "index out of range");
    return static_cast<uint32_t>(i);
}
} // namespace

RPCHelpMan getstealthaddress()
{
    return RPCHelpMan{"getstealthaddress",
        "Return this wallet's reusable quantum-safe stealth address (ML-KEM-1024 + SLH-DSA).\n"
        "Payments to it land in fresh, unlinkable outputs that only this wallet can find (see scanstealth).\n"
        "Keys are derived from the wallet's PQHD seed, so a wallet backup also backs up stealth funds.",
        {
            {"index", RPCArg::Type::NUM, RPCArg::Default{0}, "Address index. Different indexes give unrelated addresses."},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::STR, "address", "The stealth address"},
            {RPCResult::Type::NUM, "index", "The address index"},
        }},
        RPCExamples{HelpExampleCli("getstealthaddress", "") + HelpExampleRpc("getstealthaddress", "0")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            const std::shared_ptr<CWallet> pwallet = GetWalletForJSONRPCRequest(request);
            if (!pwallet) return UniValue::VNULL;
            LOCK(pwallet->cs_wallet);
            const uint32_t index{ParseIndex(request.params[0])};
            stealth::StealthKeys keys;
            DeriveStealthKeys(*pwallet, index, keys);
            UniValue result(UniValue::VOBJ);
            result.pushKV("address", stealth::EncodeAddress(keys.address, Params().GetChainType()));
            result.pushKV("index", static_cast<int64_t>(index));
            return result;
        },
    };
}

RPCHelpMan sendtostealthaddress()
{
    return RPCHelpMan{"sendtostealthaddress",
        "Send an amount to a QQuid stealth address. The transaction carries one extra OP_RETURN output\n"
        "(1,572 bytes) that lets the recipient find the payment.",
        {
            {"address", RPCArg::Type::STR, RPCArg::Optional::NO, "The stealth address"},
            {"amount", RPCArg::Type::AMOUNT, RPCArg::Optional::NO, "The amount in " + CURRENCY_UNIT},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::STR_HEX, "txid", "The transaction id"},
            {RPCResult::Type::NUM, "vout", "Output index of the stealth payment"},
        }},
        RPCExamples{HelpExampleCli("sendtostealthaddress", "\"qqs1...\" 1.5")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            const std::shared_ptr<CWallet> pwallet = GetWalletForJSONRPCRequest(request);
            if (!pwallet) return UniValue::VNULL;
            pwallet->BlockUntilSyncedToCurrentChain();
            LOCK(pwallet->cs_wallet);
            const auto addr{stealth::DecodeAddress(request.params[0].get_str(), Params().GetChainType())};
            if (!addr) throw JSONRPCError(RPC_INVALID_ADDRESS_OR_KEY, "Invalid stealth address");
            const CAmount amount{AmountFromValue(request.params[1])};
            if (amount <= 0) throw JSONRPCError(RPC_TYPE_ERROR, "Invalid amount for send");
            const auto payment{stealth::MakePayment(*addr)};
            if (!payment) throw JSONRPCError(RPC_WALLET_ERROR, "Encapsulation failed");

            std::vector<CRecipient> recipients{
                {WitnessV1ScriptHash512{payment->witness_script}, amount, false},
                {CNoDestination{payment->announce_script}, 0, false},
            };
            CCoinControl coin_control;
            UniValue sent = SendMoney(*pwallet, coin_control, recipients, {}, /*verbose=*/false);
            const Txid txid{Txid::FromHex(sent.get_str()).value()};
            const CWalletTx* wtx = pwallet->GetWalletTx(txid);
            int64_t vout{-1};
            if (wtx) {
                for (size_t i = 0; i < wtx->tx->vout.size(); ++i) {
                    if (wtx->tx->vout[i].scriptPubKey == payment->output_script) vout = static_cast<int64_t>(i);
                }
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("txid", sent.get_str());
            result.pushKV("vout", vout);
            return result;
        },
    };
}

RPCHelpMan scanstealth()
{
    return RPCHelpMan{"scanstealth",
        "Scan the block chain for payments to this wallet's stealth address and, by default, import them\n"
        "into the wallet so they show in the balance and can be spent with the normal send commands.",
        {
            {"index", RPCArg::Type::NUM, RPCArg::Default{0}, "Stealth address index"},
            {"start_height", RPCArg::Type::NUM, RPCArg::Default{0}, "First block height to scan"},
            {"import", RPCArg::Type::BOOL, RPCArg::Default{true}, "Import found payments into the wallet"},
        },
        RPCResult{RPCResult::Type::OBJ, "", "", {
            {RPCResult::Type::NUM, "scanned_to", "Last block height scanned"},
            {RPCResult::Type::ARR, "found", "", {
                {RPCResult::Type::OBJ, "", "", {
                    {RPCResult::Type::STR_HEX, "txid", "Transaction id"},
                    {RPCResult::Type::NUM, "vout", "Output index"},
                    {RPCResult::Type::STR_AMOUNT, "amount", "Amount"},
                    {RPCResult::Type::NUM, "height", "Block height"},
                }},
            }},
            {RPCResult::Type::BOOL, "imported", "Whether payments were imported"},
        }},
        RPCExamples{HelpExampleCli("scanstealth", "0 0 true")},
        [&](const RPCHelpMan& self, const JSONRPCRequest& request) -> UniValue {
            const std::shared_ptr<CWallet> pwallet = GetWalletForJSONRPCRequest(request);
            if (!pwallet) return UniValue::VNULL;
            pwallet->BlockUntilSyncedToCurrentChain();
            const uint32_t index{ParseIndex(request.params[0])};
            const int start_height{request.params[1].isNull() ? 0 : request.params[1].getInt<int>()};
            const bool do_import{request.params[2].isNull() ? true : request.params[2].get_bool()};

            stealth::StealthKeys keys;
            {
                LOCK(pwallet->cs_wallet);
                DeriveStealthKeys(*pwallet, index, keys);
            }
            const std::string spend_wif{EncodeSecret(keys.spend_key)};

            const int tip{pwallet->chain().getHeight().value_or(-1)};
            UniValue found(UniValue::VARR);
            UniValue requests(UniValue::VARR);
            for (int h = std::max(0, start_height); h <= tip; ++h) {
                CBlock block;
                int64_t block_time{0};
                if (!pwallet->chain().findBlock(pwallet->chain().getBlockHash(h), interfaces::FoundBlock().data(block).time(block_time))) continue;
                for (const auto& tx : block.vtx) {
                    for (const auto& f : stealth::ScanTransaction(*tx, keys)) {
                        UniValue e(UniValue::VOBJ);
                        e.pushKV("txid", tx->GetHash().GetHex());
                        e.pushKV("vout", static_cast<int64_t>(f.vout));
                        e.pushKV("amount", ValueFromAmount(f.amount));
                        e.pushKV("height", h);
                        found.push_back(std::move(e));

                        std::string desc{"wsh512(multi(1," + spend_wif + "," + HexStr(f.tag_key) + "))"};
                        desc += "#" + GetDescriptorChecksum(desc);
                        UniValue r(UniValue::VOBJ);
                        r.pushKV("desc", desc);
                        r.pushKV("timestamp", block_time);
                        r.pushKV("label", "stealth");
                        requests.push_back(std::move(r));
                    }
                }
            }

            bool imported{false};
            if (do_import && !requests.empty()) {
                JSONRPCRequest import_req{request};
                import_req.strMethod = "importdescriptors";
                import_req.params = UniValue(UniValue::VARR);
                import_req.params.push_back(requests);
                const UniValue res{importdescriptors().HandleRequest(import_req)};
                imported = true;
                for (const auto& r : res.getValues()) {
                    if (!r.find_value("success").get_bool()) {
                        imported = false;
                        throw JSONRPCError(RPC_WALLET_ERROR, "Importing a stealth payment failed: " + r.write());
                    }
                }
            }
            UniValue result(UniValue::VOBJ);
            result.pushKV("scanned_to", tip);
            result.pushKV("found", std::move(found));
            result.pushKV("imported", imported);
            return result;
        },
    };
}
} // namespace wallet
