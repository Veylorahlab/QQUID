// Copyright (c) 2026-present The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or https://opensource.org/license/mit/.

import 'dart:async';
import 'dart:convert';
import 'dart:io';

/// Error returned by the wallet server for one request.
class ServerError implements Exception {
  ServerError(this.message);
  final String message;
  @override
  String toString() => message;
}

class ServerAddress {
  ServerAddress(this.host, this.port, {required this.tls});
  final String host;
  final int port;
  final bool tls;

  /// "host:port" means TLS; a "tcp://" prefix means an unencrypted
  /// connection, which is only meant for a server on the same machine.
  static ServerAddress? parse(String text) {
    var s = text.trim();
    var tls = true;
    if (s.startsWith('tcp://')) {
      tls = false;
      s = s.substring(6);
    } else if (s.startsWith('ssl://')) {
      s = s.substring(6);
    }
    final colon = s.lastIndexOf(':');
    if (colon <= 0) return null;
    final port = int.tryParse(s.substring(colon + 1));
    final host = s.substring(0, colon);
    if (port == null || port < 1 || port > 65535 || host.isEmpty) return null;
    return ServerAddress(host, port, tls: tls);
  }

  @override
  String toString() => '${tls ? '' : 'tcp://'}$host:$port';
}

/// Minimal client for the Electrum protocol (newline-delimited JSON-RPC)
/// spoken by the Quidpay wallet server.
class ElectrumClient {
  ElectrumClient(this.address);
  final ServerAddress address;

  Socket? _socket;
  int _nextId = 1;
  final Map<int, Completer<dynamic>> _pending = {};
  final StreamController<({String method, List<dynamic> params})> _notifications = StreamController.broadcast();
  final Completer<void> _closed = Completer<void>();
  Timer? _keepAlive;

  /// Server-initiated messages (new block headers, script status changes).
  Stream<({String method, List<dynamic> params})> get notifications => _notifications.stream;
  Future<void> get closed => _closed.future;
  bool get isConnected => _socket != null && !_down;

  Future<void> connect({Duration timeout = const Duration(seconds: 15)}) async {
    final Socket s = address.tls
        ? await SecureSocket.connect(address.host, address.port, timeout: timeout)
        : await Socket.connect(address.host, address.port, timeout: timeout);
    s.setOption(SocketOption.tcpNoDelay, true);
    _socket = s;
    s.cast<List<int>>().transform(utf8.decoder).transform(const LineSplitter()).listen(
          _onLine,
          onError: (Object e) => _shutdown(e),
          onDone: () => _shutdown(const SocketException('connection closed')),
          cancelOnError: true,
        );
    await request('server.version', ['Quidpay Wallet', '1.4']);
    _keepAlive = Timer.periodic(const Duration(seconds: 60), (_) {
      request('server.ping').catchError((Object _) => null);
    });
  }

  void _onLine(String line) {
    dynamic msg;
    try {
      msg = jsonDecode(line);
    } catch (_) {
      return;
    }
    if (msg is! Map) return;
    final id = msg['id'];
    if (id is int && _pending.containsKey(id)) {
      final c = _pending.remove(id)!;
      final err = msg['error'];
      if (err != null) {
        c.completeError(ServerError(err is Map ? '${err['message']}' : '$err'));
      } else {
        c.complete(msg['result']);
      }
    } else if (msg['method'] is String && msg['params'] is List) {
      _notifications.add((method: msg['method'] as String, params: msg['params'] as List));
    }
  }

  bool _down = false;

  void _shutdown(Object error) {
    if (_down) return;
    _down = true;
    _keepAlive?.cancel();
    _socket?.destroy();
    for (final c in _pending.values) {
      c.completeError(error);
    }
    _pending.clear();
    _closed.complete();
    _notifications.close();
  }

  Future<void> close() async => _shutdown(const SocketException('closed'));

  Future<dynamic> request(String method, [List<dynamic> params = const [], Duration timeout = const Duration(seconds: 30)]) {
    final s = _socket;
    if (s == null || _down) return Future.error(const SocketException('not connected'));
    final id = _nextId++;
    final c = Completer<dynamic>();
    _pending[id] = c;
    s.write('${jsonEncode({'jsonrpc': '2.0', 'id': id, 'method': method, 'params': params})}\n');
    return c.future.timeout(timeout, onTimeout: () {
      _pending.remove(id);
      throw TimeoutException('The wallet server did not answer in time');
    });
  }

  Future<Map<String, dynamic>> features() async =>
      Map<String, dynamic>.from(await request('server.features') as Map);

  /// Subscribes to new blocks; returns the current tip.
  Future<({int height, String headerHex})> subscribeHeaders() async {
    final r = await request('blockchain.headers.subscribe') as Map;
    return (height: r['height'] as int, headerHex: r['hex'] as String);
  }

  /// Subscribes to a script; returns its status (null when it has no history).
  Future<String?> subscribeScript(String scriptHash) async =>
      await request('blockchain.scripthash.subscribe', [scriptHash]) as String?;

  Future<List<({String txid, int height})>> history(String scriptHash) async {
    final r = await request('blockchain.scripthash.get_history', [scriptHash]) as List;
    return [for (final e in r) (txid: e['tx_hash'] as String, height: e['height'] as int)];
  }

  Future<String> rawTransaction(String txid) async =>
      await request('blockchain.transaction.get', [txid]) as String;

  Future<String> blockHeader(int height) async => await request('blockchain.block.header', [height]) as String;

  Future<String> broadcast(String rawHex) async =>
      await request('blockchain.transaction.broadcast', [rawHex]) as String;

  /// Fee estimate in QPAY per 1000 virtual bytes, or a negative number when
  /// the node has no estimate yet.
  Future<double> estimateFee(int blocks) async => (await request('blockchain.estimatefee', [blocks]) as num).toDouble();
}
