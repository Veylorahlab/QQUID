// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:async';
import 'dart:convert';
import 'dart:isolate';
import 'dart:typed_data';

import 'address.dart';
import 'bytes.dart';
import 'electrum.dart';
import 'keys.dart';
import 'native.dart';
import 'network.dart';
import 'tx.dart';

const int coinbaseMaturity = 100;

/// Where the wallet keeps what it has learned from the server. It holds
/// public data only (scripts, transactions), never the seed.
abstract class WalletStore {
  Future<String?> read();
  Future<void> write(String json);
}

class MemoryStore implements WalletStore {
  String? _v;
  @override
  Future<String?> read() async => _v;
  @override
  Future<void> write(String json) async => _v = json;
}

class WalletError implements Exception {
  WalletError(this.message);
  final String message;
  @override
  String toString() => message;
}

/// A coin the wallet can spend.
class OwnedOutput {
  OwnedOutput(this.txid, this.vout, this.value, this.script, this.height, this.coinbase);
  final String txid;
  final int vout;
  final int value;
  final WalletScript script;

  /// Block height, or 0 or less while unconfirmed.
  final int height;
  final bool coinbase;

  bool get confirmed => height > 0;
  bool matureAt(int tip) => !coinbase || (confirmed && tip - height + 1 > coinbaseMaturity);
}

class HistoryItem {
  HistoryItem(this.txid, this.height, this.delta, this.fee, this.time, this.coinbase);
  final String txid;
  final int height;

  /// Change to the wallet balance in quidlets (negative for a payment sent).
  final int delta;

  /// Known only for payments this wallet made.
  final int? fee;

  /// Block time in seconds, when confirmed and known.
  final int? time;
  final bool coinbase;

  bool get confirmed => height > 0;
  int confirmationsAt(int tip) => confirmed ? tip - height + 1 : 0;
}

/// A payment worked out but not yet signed.
class PaymentPlan {
  PaymentPlan({
    required this.inputs,
    required this.destination,
    required this.amount,
    required this.fee,
    required this.change,
    required this.changeScript,
    required this.vsize,
    required this.feeRate,
    this.warnings = const [],
  });
  final List<OwnedOutput> inputs;
  final Uint8List destination;

  /// What the recipient gets.
  final int amount;
  final int fee;
  final int change;
  final WalletScript? changeScript;
  final int vsize;
  final int feeRate;

  int get total => amount + fee;

  /// Things the user should read before confirming, such as an address that
  /// was used before. Empty for an ordinary payment.
  final List<String> warnings;

  /// True when one of the coins needs a slow hash-based signature.
  bool get slowToSign => inputs.any((i) => i.script.kind.slowToSign);
}

String _chainKey(AddressKind k, int change) => '${k.id}/$change';

/// Version of the cache layout. A cache with another number is dropped and
/// rebuilt from the server.
const int _cacheVersion = 2;

class WalletEngine {
  WalletEngine(this.net, this.store);

  final QuidpayNetwork net;
  final WalletStore store;

  /// Derived scripts per chain ("kind/change"), in index order.
  final Map<String, List<WalletScript>> _chains = {};
  final Map<String, WalletScript> _byScriptHash = {};
  final Map<String, WalletScript> _byScriptHex = {};
  final Map<String, String?> _status = {};
  final Map<String, List<({String txid, int height})>> _histories = {};
  final Map<String, String> _rawTx = {};
  final Map<String, Transaction> _parsed = {};
  final Map<int, int> _blockTimes = {};

  int tipHeight = 0;
  List<OwnedOutput> utxos = [];
  List<HistoryItem> history = [];
  DateTime? lastSynced;

  final StreamController<void> _changes = StreamController.broadcast();

  /// Fires whenever balances or history may have changed.
  Stream<void> get changes => _changes.stream;

  // ---- balances -----------------------------------------------------------

  /// Everything the wallet holds, including coins still confirming.
  int get balance => utxos.fold(0, (a, u) => a + u.value);

  /// Part of [balance] in transactions not yet in a block.
  int get pending => utxos.where((u) => !u.confirmed).fold(0, (a, u) => a + u.value);

  /// Newly mined coins that cannot be spent for 100 blocks.
  int get immature => utxos.where((u) => !u.matureAt(tipHeight)).fold(0, (a, u) => a + u.value);

  int get spendable => utxos.where((u) => u.matureAt(tipHeight)).fold(0, (a, u) => a + u.value);

  // ---- persistence --------------------------------------------------------

  Future<void> load() async {
    final text = await store.read();
    if (text == null) return;
    try {
      final j = jsonDecode(text) as Map<String, dynamic>;
      if (j['net'] != net.id || j['v'] != _cacheVersion) return;
      (j['chains'] as Map<String, dynamic>).forEach((k, v) {
        _chains[k] = [for (final e in v as List) WalletScript.fromJson(Map<String, dynamic>.from(e as Map))];
      });
      (j['status'] as Map<String, dynamic>).forEach((k, v) => _status[k] = v as String?);
      (j['hist'] as Map<String, dynamic>).forEach((k, v) {
        _histories[k] = [for (final e in v as List) (txid: e[0] as String, height: e[1] as int)];
      });
      (j['tx'] as Map<String, dynamic>).forEach((k, v) => _rawTx[k] = v as String);
      (j['times'] as Map<String, dynamic>).forEach((k, v) => _blockTimes[int.parse(k)] = v as int);
      tipHeight = j['tip'] as int? ?? 0;
      _reindexScripts();
      _rebuild();
    } catch (_) {
      // A damaged cache is only a cache: start again from the server.
      _chains.clear();
      _status.clear();
      _histories.clear();
      _rawTx.clear();
      _blockTimes.clear();
    }
  }

  Future<void> _save() => store.write(jsonEncode({
        'net': net.id,
        'v': _cacheVersion,
        'tip': tipHeight,
        'chains': _chains.map((k, v) => MapEntry(k, [for (final s in v) s.toJson()])),
        'status': _status,
        'hist': _histories.map((k, v) => MapEntry(k, [
              for (final e in v) [e.txid, e.height]
            ])),
        'tx': _rawTx,
        'times': _blockTimes.map((k, v) => MapEntry('$k', v)),
      }));

  void _reindexScripts() {
    _byScriptHash.clear();
    _byScriptHex.clear();
    for (final list in _chains.values) {
      for (final s in list) {
        _byScriptHash[s.scriptHash] = s;
        _byScriptHex[hexEncode(s.scriptPubKey)] = s;
      }
    }
  }

  // ---- derivation ---------------------------------------------------------

  /// Change addresses of payments this wallet has just sent. They count as
  /// used at once, so the next payment gets a fresh one even before the
  /// server has reported the first.
  final Set<String> _handedOut = {};

  bool _isUsed(WalletScript s) => (_histories[s.scriptHash] ?? const []).isNotEmpty || _handedOut.contains(s.scriptHash);

  int _usedCount(AddressKind kind, int change) {
    final list = _chains[_chainKey(kind, change)] ?? const [];
    var last = -1;
    for (final s in list) {
      if (_isUsed(s)) last = s.index;
    }
    return last + 1;
  }

  /// Makes sure every chain has its look-ahead of unused addresses derived.
  /// Returns true when new scripts were added. Key generation runs on a
  /// background isolate so the screen stays responsive.
  Future<bool> _extendChains(Uint8List seed) async {
    var added = false;
    for (final kind in AddressKind.values) {
      for (final change in [0, if (kind.hasChange) 1]) {
        final key = _chainKey(kind, change);
        final list = _chains.putIfAbsent(key, () => []);
        final want = _usedCount(kind, change) + (change == 0 ? kind.gapLimit : kind.changeGapLimit);
        if (list.length >= want) continue;
        final from = list.length;
        final netId = net.id;
        final kindId = kind.id;
        final seedCopy = Uint8List.fromList(seed);
        final scripts = await Isolate.run(() {
          final n = QuidpayNetwork.byId(netId);
          final k = AddressKind.fromId(kindId);
          final out = [for (var i = from; i < want; i++) deriveScript(n, seedCopy, k, change, i).witnessScript];
          seedCopy.fillRange(0, seedCopy.length, 0);
          return out;
        });
        for (var i = 0; i < scripts.length; i++) {
          list.add(WalletScript(kind: kind, change: change, index: from + i, witnessScript: scripts[i]));
        }
        added = true;
        // Each chain is usable, and kept, as soon as it is made: the kinds
        // with an SLH-DSA key take seconds each on a phone.
        _reindexScripts();
        await _save();
        if (!_changes.isClosed) _changes.add(null);
      }
    }
    return added;
  }

  /// Derives the first addresses of a new or restored wallet.
  Future<void> prepare(Uint8List seed) async {
    await _extendChains(seed);
  }

  /// The next receiving address that has never been paid. Everyday
  /// (ML-DSA-65 with a recovery key) unless another kind is asked for.
  WalletScript receiveScript([AddressKind kind = AddressKind.everyday]) => _firstUnused(kind, 0);

  /// The first receiving address of [kind]. It never changes, so it is the
  /// one to give a miner or a mining pool.
  WalletScript firstReceiveScript([AddressKind kind = AddressKind.everyday]) {
    final list = _chains[_chainKey(kind, 0)] ?? const [];
    if (list.isEmpty) throw WalletError('The wallet is still preparing its addresses.');
    return list.first;
  }

  /// False while the addresses of [kind] are still being made (the first
  /// seconds after a wallet is created or restored).
  bool hasAddresses(AddressKind kind) => (_chains[_chainKey(kind, 0)] ?? const []).isNotEmpty;

  WalletScript _firstUnused(AddressKind kind, int change) {
    final list = _chains[_chainKey(kind, change)] ?? const [];
    if (list.isEmpty) throw WalletError('The wallet is still preparing its addresses.');
    final used = _usedCount(kind, change);
    return list[used < list.length ? used : list.length - 1];
  }

  /// Warnings about an address that was used before, in the words of the
  /// desktop wallet (AddressReuseWarnings in src/wallet/spend.cpp). The
  /// wallet knows only its own payments, so no warning does not prove that
  /// somebody else's address is new.
  List<String> addressWarnings(String address) {
    final dest = addressToScript(net, address);
    if (dest == null) return const [];
    final out = <String>[];
    // Addresses are over a hundred characters long: enough of one to recognise it.
    final full = address.trim();
    final shown = full.length > 24 ? '${full.substring(0, 12)}…${full.substring(full.length - 8)}' : full;
    if (dest.length != 66 || dest[0] != 0x51) {
      out.add('$shown is an older kind of address, behind a 160-bit or 256-bit hash. '
          'It has less protection against quantum attacks than a ${net.pqHrp}1… address.');
    }
    final destHex = hexEncode(dest);
    final own = _byScriptHex[destHex];
    if (own != null) {
      if (_spentFrom.contains(destHex)) {
        out.add('Address $shown has already been spent from, so its public key is on the chain. '
            'Create a new address for each payment.');
      } else if (_isUsed(own)) {
        out.add('Your address $shown has already received a payment. Create a new address for each payment.');
      }
    } else if (_paidBefore.contains(destHex)) {
      out.add('You have paid address $shown before. Ask the recipient for a new address for each payment. '
          'Once they spend from an address, its public key is on the chain.');
    }
    return out;
  }

  /// Scripts of other people this wallet has paid, and own scripts it has
  /// spent from. Rebuilt with the history.
  final Set<String> _paidBefore = {};
  final Set<String> _spentFrom = {};

  // ---- synchronisation ----------------------------------------------------

  final Set<String> _subscribed = {};
  ElectrumClient? _client;
  StreamSubscription<({String method, List<dynamic> params})>? _notifySub;
  Future<void> _queue = Future.value();

  /// Runs jobs one after another so two syncs never interleave.
  Future<T> _serial<T>(Future<T> Function() job) {
    final c = Completer<T>();
    _queue = _queue.then((_) async {
      try {
        c.complete(await job());
      } catch (e, st) {
        c.completeError(e, st);
      }
    });
    return c.future;
  }

  /// Attaches to a connected server, checks it serves the right chain, and
  /// brings the wallet up to date. Later changes arrive by notification.
  Future<void> attach(ElectrumClient client, Uint8List seed) => _serial(() async {
        await _notifySub?.cancel();
        _subscribed.clear();
        _client = client;
        if (net.genesisHash.isNotEmpty) {
          final f = await client.features();
          if (f['genesis_hash'] != net.genesisHash) {
            throw WalletError('This server is for a different network.');
          }
        }
        final seedCopy = Uint8List.fromList(seed);
        _notifySub = client.notifications.listen((n) {
          if (n.method == 'blockchain.headers.subscribe' && n.params.isNotEmpty) {
            final h = (n.params[0] as Map)['height'] as int;
            _serial(() async {
              tipHeight = h;
              _rebuild();
              await _save();
            }).catchError((Object _) {});
          } else if (n.method == 'blockchain.scripthash.subscribe' && n.params.length >= 2) {
            final sh = n.params[0] as String;
            final status = n.params[1] as String?;
            _serial(() async {
              if (_client != client) return;
              await _refreshScript(client, sh, status);
              await _finishSync(client, seedCopy);
            }).catchError((Object _) {});
          }
        });
        final tip = await client.subscribeHeaders();
        tipHeight = tip.height;
        await _finishSync(client, seedCopy);
      });

  Future<void> detach() async {
    await _notifySub?.cancel();
    _notifySub = null;
    _client = null;
    _subscribed.clear();
  }

  /// Asks the server again for everything (pull to refresh).
  Future<void> refresh(Uint8List seed) {
    final client = _client;
    if (client == null || !client.isConnected) throw WalletError('Not connected to the wallet server.');
    return _serial(() async {
      for (final sh in _byScriptHash.keys.toList()) {
        if (_subscribed.contains(sh)) {
          final status = await client.subscribeScript(sh);
          await _refreshScript(client, sh, status);
        }
      }
      await _finishSync(client, seed);
    });
  }

  Future<void> _refreshScript(ElectrumClient client, String sh, String? status) async {
    if (!_byScriptHash.containsKey(sh)) return;
    if (_status.containsKey(sh) && _status[sh] == status && _histories.containsKey(sh)) return;
    _histories[sh] = status == null ? [] : await client.history(sh);
    _status[sh] = status;
  }

  Future<void> _finishSync(ElectrumClient client, Uint8List seed) async {
    // Subscribe to every script, extending the look-ahead until no chain
    // has activity inside its last gapLimit addresses.
    while (true) {
      await _extendChains(seed);
      final todo = _byScriptHash.keys.where((sh) => !_subscribed.contains(sh)).toList();
      if (todo.isEmpty) break;
      // Requests are pipelined in modest batches.
      for (var i = 0; i < todo.length; i += 20) {
        final batch = todo.sublist(i, i + 20 > todo.length ? todo.length : i + 20);
        final statuses = await Future.wait(batch.map(client.subscribeScript));
        for (var k = 0; k < batch.length; k++) {
          _subscribed.add(batch[k]);
          await _refreshScript(client, batch[k], statuses[k]);
        }
      }
    }
    // Fetch transactions we have not seen.
    final wanted = <String>{};
    for (final h in _histories.values) {
      for (final e in h) {
        if (!_rawTx.containsKey(e.txid)) wanted.add(e.txid);
      }
    }
    for (final txid in wanted) {
      final raw = await client.rawTransaction(txid);
      // Never trust the server's word for what a transaction is.
      final tx = Transaction.parse(hexDecode(raw));
      if (tx.txid != txid) throw WalletError('The wallet server sent a transaction that does not match its id.');
      _rawTx[txid] = raw;
      _parsed[txid] = tx;
    }
    // Block times for the history list.
    final heights = <int>{};
    for (final h in _histories.values) {
      for (final e in h) {
        if (e.height > 0 && !_blockTimes.containsKey(e.height)) heights.add(e.height);
      }
    }
    for (final height in heights) {
      final header = hexDecode(await client.blockHeader(height));
      if (header.length >= 80) {
        _blockTimes[height] = ByteData.sublistView(header, 68, 72).getUint32(0, Endian.little);
      }
    }
    lastSynced = DateTime.now();
    _rebuild();
    await _save();
  }

  Transaction? _tx(String txid) {
    final cached = _parsed[txid];
    if (cached != null) return cached;
    final raw = _rawTx[txid];
    if (raw == null) return null;
    return _parsed[txid] = Transaction.parse(hexDecode(raw));
  }

  void _rebuild() {
    final heights = <String, int>{};
    for (final h in _histories.values) {
      for (final e in h) {
        heights[e.txid] = e.height;
      }
    }
    final owned = <String, OwnedOutput>{};
    final coinbaseTx = <String>{};
    for (final entry in heights.entries) {
      final tx = _tx(entry.key);
      if (tx == null) continue;
      final isCoinbase = tx.inputs.length == 1 && tx.inputs[0].txid == '00' * 32;
      if (isCoinbase) coinbaseTx.add(entry.key);
      for (var i = 0; i < tx.outputs.length; i++) {
        final s = _byScriptHex[hexEncode(tx.outputs[i].script)];
        if (s != null) {
          owned['${entry.key}:$i'] = OwnedOutput(entry.key, i, tx.outputs[i].value, s, entry.value, isCoinbase);
        }
      }
    }
    final spent = <String>{};
    final items = <HistoryItem>[];
    _paidBefore.clear();
    _spentFrom.clear();
    for (final entry in heights.entries) {
      final tx = _tx(entry.key);
      if (tx == null) continue;
      var inOurs = 0, outOurs = 0, outAll = 0;
      var allInputsOurs = true;
      for (final input in tx.inputs) {
        final o = owned['${input.txid}:${input.vout}'];
        if (o != null) {
          spent.add('${input.txid}:${input.vout}');
          _spentFrom.add(hexEncode(o.script.scriptPubKey));
          inOurs += o.value;
        } else {
          allInputsOurs = false;
        }
      }
      for (var i = 0; i < tx.outputs.length; i++) {
        outAll += tx.outputs[i].value;
        if (owned.containsKey('${entry.key}:$i')) {
          outOurs += tx.outputs[i].value;
        } else if (inOurs > 0) {
          _paidBefore.add(hexEncode(tx.outputs[i].script));
        }
      }
      final isCoinbase = coinbaseTx.contains(entry.key);
      items.add(HistoryItem(
        entry.key,
        entry.value,
        outOurs - inOurs,
        allInputsOurs && !isCoinbase ? inOurs - outAll : null,
        entry.value > 0 ? _blockTimes[entry.value] : null,
        isCoinbase,
      ));
    }
    items.sort((a, b) {
      if (a.confirmed != b.confirmed) return a.confirmed ? 1 : -1;
      if (a.height != b.height) return b.height.compareTo(a.height);
      return a.txid.compareTo(b.txid);
    });
    history = items;
    utxos = [
      for (final e in owned.entries)
        if (!spent.contains(e.key)) e.value
    ];
    if (!_changes.isClosed) _changes.add(null);
  }

  // ---- paying -------------------------------------------------------------

  /// A sensible fee rate in quidlets per virtual byte, never below the
  /// network minimum. While the node has no estimate (a young chain), this
  /// is the rate the desktop wallet pays in the same situation.
  Future<int> suggestedFeeRate() async {
    final client = _client;
    if (client == null || !client.isConnected) return defaultFeeRate;
    try {
      final perKvb = await client.estimateFee(2);
      if (perKvb <= 0) return defaultFeeRate;
      final rate = (perKvb * quidletsPerQpay / 1000).ceil();
      return rate.clamp(minFeeRate, 200);
    } catch (_) {
      return defaultFeeRate;
    }
  }

  static List<int> _witnessItems(WalletScript s) => witnessItemSizes(s.kind, s.witnessScript.length);

  /// Works out which coins to spend. Set [sendAll] to empty the wallet into
  /// the destination (the fee comes out of the amount).
  PaymentPlan plan({required String address, required int amount, required int feeRate, bool sendAll = false}) {
    final dest = addressToScript(net, address);
    if (dest == null) throw WalletError('That is not a valid ${net.label} address.');
    if (feeRate < minFeeRate) throw WalletError('The fee rate is below the network minimum.');
    final candidates = utxos.where((u) => u.matureAt(tipHeight)).toList()
      ..sort((a, b) {
        if (a.confirmed != b.confirmed) return a.confirmed ? -1 : 1;
        return b.value.compareTo(a.value);
      });
    if (candidates.isEmpty) throw WalletError('There are no coins to spend yet.');
    // Change goes to a fresh everyday address of this wallet (a SHA-512
    // script hash with a recovery key), whatever the recipient uses.
    final changeScript = _firstUnused(AddressKind.everyday, 1);
    final warnings = addressWarnings(address);

    int vsizeFor(List<OwnedOutput> ins, bool withChange) => estimateVsize(
          inputWitnessItems: [for (final i in ins) _witnessItems(i.script)],
          outputScriptLens: [dest.length, if (withChange) changeScript.scriptPubKey.length],
        );

    PaymentPlan finish(List<OwnedOutput> ins, int amt, int fee, int change, int vsize) {
      if (vsize * 4 > maxStandardTxWeight) {
        throw WalletError('This payment needs too many small coins at once. Send a smaller amount first.');
      }
      if (amt < dustLimit) {
        throw WalletError('The amount is too small to send (minimum ${formatQpay(dustLimit)} QPAY).');
      }
      return PaymentPlan(
        inputs: ins,
        destination: dest,
        amount: amt,
        fee: fee,
        change: change,
        changeScript: change > 0 ? changeScript : null,
        vsize: vsize,
        feeRate: feeRate,
        warnings: warnings,
      );
    }

    if (sendAll) {
      final vsize = vsizeFor(candidates, false);
      final fee = vsize * feeRate;
      final total = candidates.fold(0, (a, u) => a + u.value);
      if (total <= fee) throw WalletError('The balance does not cover the network fee.');
      return finish(candidates, total - fee, fee, 0, vsize);
    }

    if (amount <= 0) throw WalletError('Enter an amount.');
    final chosen = <OwnedOutput>[];
    var sum = 0;
    for (final u in candidates) {
      chosen.add(u);
      sum += u.value;
      final vWith = vsizeFor(chosen, true);
      final feeWith = vWith * feeRate;
      if (sum >= amount + feeWith + dustLimit) {
        return finish(List.of(chosen), amount, feeWith, sum - amount - feeWith, vWith);
      }
      final vNo = vsizeFor(chosen, false);
      final feeNo = vNo * feeRate;
      if (sum >= amount + feeNo) {
        // Too little left over to be worth a change output: it joins the fee.
        if (sum - amount - feeNo < dustLimit + (vWith - vNo) * feeRate) {
          return finish(List.of(chosen), amount, sum - amount, 0, vNo);
        }
      }
    }
    throw WalletError('Not enough funds for this amount plus the network fee.');
  }

  /// Signs a planned payment. Returns the finished transaction. Signing runs
  /// on a background isolate; hash-based coins take noticeably longer.
  Future<Transaction> sign(PaymentPlan plan, Uint8List seed) async {
    final netId = net.id;
    final seedCopy = Uint8List.fromList(seed);
    final ins = [
      for (final i in plan.inputs)
        (
          txid: i.txid,
          vout: i.vout,
          value: i.value,
          spk: i.script.scriptPubKey,
          ws: i.script.witnessScript,
          kind: i.script.kind.id,
          change: i.script.change,
          index: i.script.index,
        )
    ];
    final outs = [
      (value: plan.amount, script: plan.destination),
      if (plan.changeScript != null) (value: plan.change, script: plan.changeScript!.scriptPubKey),
    ];
    final raw = await Isolate.run(() {
      final n = QuidpayNetwork.byId(netId);
      final native = QpNative.instance;
      final tx = Transaction(
        inputs: [for (final i in ins) TxIn(txid: i.txid, vout: i.vout)],
        outputs: [for (final o in outs) TxOut(o.value, o.script)],
      );
      final spent = [for (final i in ins) SpentOutput(i.value, i.spk)];
      try {
        for (var k = 0; k < ins.length; k++) {
          final i = ins[k];
          final kind = AddressKind.fromId(i.kind);
          final paths = keyPaths(n, kind, i.change, i.index);
          final hash = signatureHash512(tx: tx, inputIndex: k, scriptCode: i.ws, spent: spent);
          final sigs = <Uint8List>[];
          for (final which in signingKeys(kind)) {
            final pair = native.deriveKeyPair(seedCopy, paths[which]);
            try {
              // The key must be one the coin is locked to.
              if (!scriptHoldsKey(i.ws, pair.pubkey)) {
                throw WalletError('This recovery phrase does not control one of the coins.');
              }
              final sig = native.sign64(schemeOfPath(paths[which]), pair.seckey, hash);
              if (!native.verify64(pair.pubkey, hash, sig)) throw WalletError('A signature failed its own check.');
              sigs.add(Uint8List.fromList([...sig, sighashAll]));
            } finally {
              pair.wipe();
            }
          }
          // OP_CHECKMULTISIG takes one extra item, which must be empty.
          tx.inputs[k].witness = [if (kind.sigsRequired > 0) Uint8List(0), ...sigs, i.ws];
        }
      } finally {
        seedCopy.fillRange(0, seedCopy.length, 0);
      }
      return tx.serialize();
    });
    final tx = Transaction.parse(raw);
    // Final checks against the plan before anything leaves the phone.
    final outSum = tx.outputs.fold(0, (a, o) => a + o.value);
    final inSum = plan.inputs.fold(0, (a, i) => a + i.value);
    if (inSum - outSum != plan.fee || !bytesEqual(tx.outputs[0].script, plan.destination)) {
      throw WalletError('The signed payment does not match what was confirmed.');
    }
    if (tx.weight > maxStandardTxWeight) throw WalletError('The payment is too large for the network to relay.');
    return tx;
  }

  /// Hands a signed payment to the network. Returns its transaction id.
  Future<String> broadcast(Transaction tx) async {
    final client = _client;
    if (client == null || !client.isConnected) throw WalletError('Not connected to the wallet server.');
    final txid = tx.txid;
    final raw = hexEncode(tx.serialize());
    final answer = await client.broadcast(raw);
    if (answer != txid) throw WalletError('The wallet server answered with an unexpected transaction id.');
    // The change address is used from now on.
    for (final o in tx.outputs) {
      final own = _byScriptHex[hexEncode(o.script)];
      if (own != null) _handedOut.add(own.scriptHash);
    }
    return txid;
  }

  Future<void> dispose() async {
    await detach();
    await _changes.close();
  }
}
