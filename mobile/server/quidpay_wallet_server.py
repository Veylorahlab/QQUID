#!/usr/bin/env python3
# Copyright (c) 2026-present The Quidpay developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or https://opensource.org/license/mit/.
'''Wallet server for the Quidpay mobile wallet.

This is a thin launcher for the stock ElectrumX server (package "e-x" on
PyPI, MIT licence). ElectrumX follows a quidpayd node over RPC and keeps an
index from output scripts to their history, so a phone can ask for the
balance and history of its own scripts and hand over a signed transaction
for broadcast. The server never sees a key.

ElectrumX looks coins up among the classes of its own coins module, so the
Quidpay networks defined here are registered there at start-up; ElectrumX
itself is unmodified.

Quidpay facts the definitions rely on:
  * the block id is the double SHA-256 of the 80-byte header (yespower is the
    proof-of-work hash only), so the default header hashing applies;
  * transactions use the standard witness serialisation;
  * wallets look scripts up by script hash, so the bech32pq address format
    needs no support on the server.
'''

import sys

from electrumx.lib import coins as lib_coins
from electrumx.lib import tx as lib_tx
from electrumx.lib.coins import Coin


class Quidpay(Coin):
    NAME = "Quidpay"
    SHORTNAME = "QPAY"
    NET = "mainnet"
    P2PKH_VERBYTE = bytes([58])
    P2SH_VERBYTES = (bytes([50]), bytes([52]))
    WIF_BYTE = bytes([190])
    GENESIS_HASH = ('bf43476f7a4a2073825efd7c120eb424'
                    'ed10aab7b9f6c10899092b078c01967d')
    DESERIALIZER = lib_tx.DeserializerSegWit
    # Only used for sync time estimates (the height must not be zero).
    TX_COUNT = 1
    TX_COUNT_HEIGHT = 1
    TX_PER_BLOCK = 2
    RPC_PORT = 7585
    REORG_LIMIT = 1000
    # ML-DSA-87 and SLH-DSA signatures make a many-input payment large; allow
    # a wallet to broadcast up to the node's standard transaction size.
    DEFAULT_MAX_RECV = 2_000_000
    PEERS = []


class QuidpayTestnet(Quidpay):
    SHORTNAME = "TQPAY"
    NET = "testnet"
    P2PKH_VERBYTE = bytes([111])
    P2SH_VERBYTES = (bytes([196]), bytes([198]))
    WIF_BYTE = bytes([239])
    GENESIS_HASH = ('107b0cf53c708034fe207a97770f81e6'
                    '3c1066a716329b97c4ccae5fe9af3a14')
    RPC_PORT = 17585


class QuidpayRegtest(QuidpayTestnet):
    SHORTNAME = "RQPAY"
    NET = "regtest"
    P2PKH_VERBYTE = bytes([117])
    P2SH_VERBYTES = (bytes([186]), bytes([122]))
    WIF_BYTE = bytes([15])
    GENESIS_HASH = ('c19a1b559b1ea55d7c5ee23031c6a06f'
                    'b917c641ae896587f42a1847bf2a2e8b')
    RPC_PORT = 17595


for _coin in (Quidpay, QuidpayTestnet, QuidpayRegtest):
    setattr(lib_coins, _coin.__name__, _coin)


def main():
    from electrumx.cli.electrumx_server import main as electrumx_main
    return electrumx_main()


if __name__ == '__main__':
    sys.exit(main())
