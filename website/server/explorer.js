#!/usr/bin/env node
// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// Quidpay website and explorer API.
//
// Serves the static site from ../public and a small read-only JSON API under
// /api/ that talks to a local quidpayd node over JSON-RPC. Only the RPC
// methods listed in ALLOWED_RPC are ever called, and no wallet method is one
// of them. No npm packages are needed: Node.js 18 or newer is enough.
//
// Settings (environment variables):
//   HOST, PORT              where this server listens (default 127.0.0.1:8090)
//   QPAY_RPC_URL            node RPC address (default http://127.0.0.1:7585)
//   QPAY_RPC_COOKIE         path to the node's .cookie file
//                           (default ~/.quidpay/.cookie)
//   QPAY_RPC_USER, QPAY_RPC_PASSWORD
//                           used instead of the cookie when both are set
//   QPAY_STATIC_DIR         folder with the site files (default ../public)
//   QPAY_SERVE_STATIC       set to 0 when nginx serves the files itself
//   QPAY_LAUNCH_TIME        optional ISO date of the planned mainnet launch,
//                           shown while the chain has no blocks yet

'use strict';

const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');
const os = require('node:os');

const HOST = process.env.HOST || '127.0.0.1';
const PORT = Number(process.env.PORT || 8090);
const RPC_URL = process.env.QPAY_RPC_URL || 'http://127.0.0.1:7585';
const RPC_COOKIE = process.env.QPAY_RPC_COOKIE || path.join(os.homedir(), '.quidpay', '.cookie');
const RPC_USER = process.env.QPAY_RPC_USER || '';
const RPC_PASSWORD = process.env.QPAY_RPC_PASSWORD || '';
const STATIC_DIR = path.resolve(process.env.QPAY_STATIC_DIR || path.join(__dirname, '..', 'public'));
const SERVE_STATIC = process.env.QPAY_SERVE_STATIC !== '0';
const LAUNCH_TIME = process.env.QPAY_LAUNCH_TIME || '';

// ---------------------------------------------------------------------------
// Emission schedule (mirrors GetBlockSubsidy in src/validation.cpp).
// 40 QPAY per block, quartering three times on a doubling interval that starts
// at 512,500 blocks, then a permanent tail of 0.625 QPAY per block.

const COIN = 100000000n;
const MAINNET_INTERVAL = 512500n;
const TAIL_STEP = 3;

function stageBoundaries(interval) {
  // Heights where the reward changes: 512,500; 1,537,500; 3,587,500.
  const out = [];
  let high = 0n, step = interval;
  for (let i = 0; i < TAIL_STEP; i++) { high += step; out.push(high); step *= 2n; }
  return out;
}

function subsidyAt(height, interval = MAINNET_INTERVAL) {
  const b = stageBoundaries(interval);
  let steps = 0;
  for (const h of b) if (BigInt(height) >= h) steps++;
  return (40n * COIN) >> BigInt(steps * 2);
}

// Coins created by the schedule in blocks 1..height. The genesis block's
// output is OP_RETURN with value 0, so block 0 adds nothing. This ignores the
// small amounts miners give up through the block size penalty, so it is an
// upper bound on the real supply.
function scheduledSupply(height, interval = MAINNET_INTERVAL) {
  const h = BigInt(Math.max(0, height));
  const b = stageBoundaries(interval);
  let total = 0n, from = 1n, reward = 40n * COIN;
  for (const boundary of b) {
    if (h < from) return total;
    const to = h < boundary - 1n ? h : boundary - 1n;
    if (to >= from) total += (to - from + 1n) * reward;
    from = boundary;
    reward >>= 2n;
  }
  if (h >= from) total += (h - from + 1n) * reward;
  return total;
}

function nextRewardChange(height, interval = MAINNET_INTERVAL) {
  for (const boundary of stageBoundaries(interval)) {
    if (BigInt(height) < boundary) {
      return { height: Number(boundary), reward: subsidyAt(boundary, interval).toString() };
    }
  }
  return null; // tail reached: 0.625 QPAY forever
}

// ---------------------------------------------------------------------------
// JSON-RPC client

const ALLOWED_RPC = new Set([
  'getblockchaininfo', 'getnetworkinfo', 'getmempoolinfo', 'getnetworkhashps',
  'getblockhash', 'getblockheader', 'getblock', 'getblockstats',
  'getrawtransaction', 'getmempoolentry', 'getconnectioncount', 'getchaintips',
]);

function rpcAuth() {
  if (RPC_USER && RPC_PASSWORD) return Buffer.from(`${RPC_USER}:${RPC_PASSWORD}`).toString('base64');
  // The node rewrites the cookie on every start, so read it each time.
  const cookie = fs.readFileSync(RPC_COOKIE, 'utf8').trim();
  return Buffer.from(cookie).toString('base64');
}

let rpcId = 0;
async function rpc(method, params = []) {
  if (!ALLOWED_RPC.has(method)) throw new Error('RPC method not allowed');
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 8000);
  try {
    const res = await fetch(RPC_URL, {
      method: 'POST',
      headers: { 'content-type': 'application/json', authorization: 'Basic ' + rpcAuth() },
      body: JSON.stringify({ jsonrpc: '1.0', id: ++rpcId, method, params }),
      signal: controller.signal,
    });
    const text = await res.text();
    let data;
    try { data = JSON.parse(text); } catch { throw new NodeError('Node returned an unreadable answer'); }
    if (data.error) {
      const err = new RpcError(data.error.message || 'RPC error');
      err.code = data.error.code;
      throw err;
    }
    return data.result;
  } catch (e) {
    if (e instanceof RpcError || e instanceof NodeError) throw e;
    throw new NodeError('Node unavailable');
  } finally {
    clearTimeout(timer);
  }
}
class RpcError extends Error {}
class NodeError extends Error {}

// ---------------------------------------------------------------------------
// Small caches. Block data is cached by hash, which never changes meaning.

const blockCache = new Map(); // hash -> summary
const headerCache = new Map(); // hash -> header
function remember(map, key, value, max = 5000) {
  map.set(key, value);
  if (map.size > max) map.delete(map.keys().next().value);
  return value;
}

let healthCache = { at: 0, value: null, pending: null };

async function getHeader(hash) {
  if (headerCache.has(hash)) return headerCache.get(hash);
  const h = await rpc('getblockheader', [hash, true]);
  // Confirmations change, so keep only the fixed fields.
  const keep = {
    hash: h.hash, height: h.height, time: h.time, mediantime: h.mediantime,
    difficulty: h.difficulty, bits: h.bits, nTx: h.nTx, previousblockhash: h.previousblockhash,
  };
  return remember(headerCache, hash, keep, 20000);
}

async function blockSummary(hash) {
  if (blockCache.has(hash)) return blockCache.get(hash);
  const header = await getHeader(hash);
  const block = await rpc('getblock', [hash, 1]);
  let stats = null;
  try {
    stats = await rpc('getblockstats', [hash, ['subsidy', 'totalfee']]);
  } catch { /* pruned or not yet available: fall back to the header */ }
  const subsidy = stats ? BigInt(stats.subsidy) : subsidyAt(header.height);
  const fees = stats ? BigInt(stats.totalfee) : 0n;
  const summary = {
    height: header.height,
    hash: header.hash,
    time: header.time,
    difficulty: header.difficulty,
    txs: header.nTx,
    weight: block.weight,
    size: block.size,
    reward: (subsidy + fees).toString(), // quidlets the miner could claim
    subsidy: subsidy.toString(),
    fees: fees.toString(),
  };
  return remember(blockCache, hash, summary);
}

// ---------------------------------------------------------------------------
// API handlers

async function health() {
  const now = Date.now();
  if (healthCache.value && now - healthCache.at < 5000) return healthCache.value;
  if (healthCache.pending) return healthCache.pending;
  healthCache.pending = (async () => {
    const [chain, net, mempool, hashps] = await Promise.all([
      rpc('getblockchaininfo'),
      rpc('getnetworkinfo'),
      rpc('getmempoolinfo'),
      rpc('getnetworkhashps', [120]).catch(() => 0),
    ]);
    const height = chain.blocks;
    const interval = chain.chain === 'regtest' ? 20n : MAINNET_INTERVAL;
    const tip = await getHeader(chain.bestblockhash);

    // Average block time over (up to) the last 60 blocks.
    let avgBlockTime = null;
    const span = Math.min(60, height);
    if (span > 0) {
      const oldHash = await rpc('getblockhash', [height - span]);
      const old = await getHeader(oldHash);
      avgBlockTime = (tip.time - old.time) / span;
    }
    const genesis = await rpc('getblockhash', [0]);
    const value = {
      ok: true,
      network: { main: 'Quidpay mainnet', test: 'Quidpay testnet', regtest: 'Quidpay regtest' }[chain.chain] || `Quidpay ${chain.chain}`,
      chain: chain.chain,
      height,
      headers: chain.headers,
      best_hash: chain.bestblockhash,
      tip_time: tip.time,
      difficulty: chain.difficulty,
      hashrate: Number(hashps) || 0,
      avg_block_time: avgBlockTime,
      target_block_time: 60,
      peers: net.connections,
      mempool_tx: mempool.size,
      mempool_bytes: mempool.bytes,
      synchronized: !chain.initialblockdownload && chain.headers === chain.blocks,
      verification_progress: chain.verificationprogress,
      reward: subsidyAt(height + 1, interval).toString(),
      supply: scheduledSupply(height, interval).toString(),
      next_change: nextRewardChange(height + 1, interval),
      tail_reward: (COIN * 625n / 1000n).toString(),
      genesis,
      launch_time: LAUNCH_TIME || null,
      observed_at: Math.floor(now / 1000),
    };
    healthCache = { at: Date.now(), value, pending: null };
    return value;
  })();
  try { return await healthCache.pending; } finally { healthCache.pending = null; }
}

async function blocks(limit, before) {
  const h = await health();
  const top = Number.isInteger(before) ? Math.min(before, h.height) : h.height;
  const out = [];
  for (let height = top; height >= 0 && out.length < limit; height--) {
    const hash = await rpc('getblockhash', [height]);
    out.push(await blockSummary(hash));
  }
  return { blocks: out };
}

const chartCache = new Map(); // `${tip}:${count}` -> result
async function chart(count) {
  // Header-only data for the charts: block intervals and difficulty.
  const h = await health();
  const key = `${h.best_hash}:${count}`;
  if (chartCache.has(key)) return chartCache.get(key);
  const from = Math.max(0, h.height - count);
  const points = [];
  let prev = null;
  for (let height = from; height <= h.height; height++) {
    const hash = await rpc('getblockhash', [height]);
    const head = await getHeader(hash);
    if (prev) points.push({ height, time: head.time, interval: head.time - prev.time, difficulty: head.difficulty, txs: head.nTx });
    prev = head;
  }
  chartCache.clear();
  return remember(chartCache, key, { points });
}

async function blockDetail(id) {
  let hash = id;
  if (/^\d{1,10}$/.test(id)) hash = await rpc('getblockhash', [Number(id)]);
  const block = await rpc('getblock', [hash, 1]);
  const summary = await blockSummary(block.hash);
  let coinbase = [];
  try {
    const cb = await rpc('getrawtransaction', [block.tx[0], true, block.hash]);
    coinbase = cb.vout.map(o => ({ value: o.value, address: o.scriptPubKey.address || null, type: o.scriptPubKey.type }));
  } catch { /* coinbase lookup needs the block, which we passed; ignore if pruned */ }
  return {
    kind: 'block',
    block: {
      ...summary,
      confirmations: block.confirmations,
      mediantime: block.mediantime,
      bits: block.bits,
      nonce: block.nonce,
      version: block.version,
      merkleroot: block.merkleroot,
      previousblockhash: block.previousblockhash || null,
      nextblockhash: block.nextblockhash || null,
      tx: block.tx.slice(0, 500),
      tx_truncated: block.tx.length > 500,
      coinbase,
    },
  };
}

async function txDetail(txid) {
  let tx, inMempool = false;
  try {
    tx = await rpc('getrawtransaction', [txid, 2]);
  } catch (e) {
    // Without -txindex the node only knows mempool and wallet transactions.
    throw e;
  }
  if (!tx.blockhash) inMempool = true;
  let height = null;
  if (tx.blockhash) height = (await getHeader(tx.blockhash)).height;
  return {
    kind: 'transaction',
    tx: {
      txid: tx.txid,
      in_mempool: inMempool,
      blockhash: tx.blockhash || null,
      block_height: height,
      confirmations: tx.confirmations || 0,
      time: tx.blocktime || null,
      size: tx.size,
      vsize: tx.vsize,
      weight: tx.weight,
      fee: tx.fee !== undefined ? tx.fee : null,
      coinbase: Boolean(tx.vin[0] && tx.vin[0].coinbase),
      inputs: tx.vin.slice(0, 200).map(i => i.coinbase ? { coinbase: true } : {
        txid: i.txid, vout: i.vout,
        value: i.prevout ? i.prevout.value : null,
        address: i.prevout && i.prevout.scriptPubKey ? i.prevout.scriptPubKey.address || null : null,
      }),
      outputs: tx.vout.slice(0, 200).map(o => ({ n: o.n, value: o.value, address: o.scriptPubKey.address || null, type: o.scriptPubKey.type })),
      input_count: tx.vin.length,
      output_count: tx.vout.length,
    },
  };
}

async function search(q) {
  if (/^\d{1,10}$/.test(q)) {
    const h = await health();
    if (Number(q) > h.height) throw new UserError(`No block at height ${Number(q).toLocaleString('en-GB')} yet. The chain is at ${h.height.toLocaleString('en-GB')}.`, 404);
    return blockDetail(q);
  }
  if (/^[0-9a-f]{64}$/.test(q)) {
    try { return await blockDetail(q); } catch (e) { if (!(e instanceof RpcError)) throw e; }
    try { return await txDetail(q); } catch (e) { if (!(e instanceof RpcError)) throw e; }
    throw new UserError('No block or transaction with that hash was found.', 404);
  }
  throw new UserError('Enter a block height, or a 64-character block or transaction hash.', 400);
}
class UserError extends Error { constructor(msg, status) { super(msg); this.status = status; } }

// ---------------------------------------------------------------------------
// HTTP server

const MIME = {
  '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8', '.svg': 'image/svg+xml', '.png': 'image/png',
  '.ico': 'image/x-icon', '.pdf': 'application/pdf', '.json': 'application/json',
  '.txt': 'text/plain; charset=utf-8', '.xml': 'application/xml; charset=utf-8', '.woff2': 'font/woff2', '.webmanifest': 'application/manifest+json',
  '.zip': 'application/zip', '.gz': 'application/gzip',
};

const SECURITY_HEADERS = {
  'x-content-type-options': 'nosniff',
  'referrer-policy': 'no-referrer',
  'x-frame-options': 'DENY',
  'permissions-policy': 'camera=(), microphone=(), geolocation=()',
  'content-security-policy': "default-src 'self'; img-src 'self' data:; style-src 'self'; script-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'",
};

// Simple per-address rate limit for the API: 120 requests a minute.
const hits = new Map();
function limited(ip) {
  const now = Date.now();
  let e = hits.get(ip);
  if (!e || now - e.start > 60000) { e = { start: now, n: 0 }; hits.set(ip, e); }
  e.n++;
  if (hits.size > 50000) hits.clear();
  return e.n > 120;
}

function sendJson(res, status, body) {
  const text = JSON.stringify(body);
  res.writeHead(status, { ...SECURITY_HEADERS, 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store' });
  res.end(text);
}

function clampInt(v, def, min, max) {
  const n = Number.parseInt(v, 10);
  if (!Number.isFinite(n)) return def;
  return Math.max(min, Math.min(max, n));
}

async function handleApi(req, res, url) {
  const ip = (req.headers['x-real-ip'] || req.socket.remoteAddress || '').toString();
  if (limited(ip)) return sendJson(res, 429, { ok: false, error: 'Too many requests. Wait a minute and try again.' });
  const p = url.pathname;
  try {
    if (p === '/api/health') return sendJson(res, 200, await health());
    if (p === '/api/blocks') {
      const before = url.searchParams.has('before') ? clampInt(url.searchParams.get('before'), 0, 0, 1e10) : undefined;
      return sendJson(res, 200, await blocks(clampInt(url.searchParams.get('limit'), 10, 1, 25), before));
    }
    if (p === '/api/chart') return sendJson(res, 200, await chart(clampInt(url.searchParams.get('n'), 120, 10, 360)));
    if (p === '/api/emission') {
      return sendJson(res, 200, {
        stages: [
          { from: 1, to: 512499, reward: '4000000000' },
          { from: 512500, to: 1537499, reward: '1000000000' },
          { from: 1537500, to: 3587499, reward: '250000000' },
          { from: 3587500, to: null, reward: '62500000' },
        ],
      });
    }
    let m;
    if ((m = p.match(/^\/api\/search\/([^/]{1,80})$/))) return sendJson(res, 200, await search(decodeURIComponent(m[1]).trim().toLowerCase()));
    if ((m = p.match(/^\/api\/block\/([0-9a-f]{64}|\d{1,10})$/))) return sendJson(res, 200, await blockDetail(m[1]));
    if ((m = p.match(/^\/api\/tx\/([0-9a-f]{64})$/))) return sendJson(res, 200, await txDetail(m[1]));
    return sendJson(res, 404, { ok: false, error: 'Unknown API path.' });
  } catch (e) {
    if (e instanceof UserError) return sendJson(res, e.status, { ok: false, error: e.message });
    if (e instanceof RpcError) {
      const notFound = e.code === -5 || e.code === -8;
      const msg = notFound
        ? 'Not found. Transactions in older blocks can only be looked up when the node runs with txindex=1.'
        : 'The node could not answer that request.';
      return sendJson(res, notFound ? 404 : 502, { ok: false, error: msg });
    }
    return sendJson(res, 503, { ok: false, error: 'Network data unavailable. The node may be starting or not yet launched.' });
  }
}

function serveStatic(req, res, url) {
  let rel = decodeURIComponent(url.pathname);
  if (rel.endsWith('/')) rel += 'index.html';
  const file = path.resolve(STATIC_DIR, '.' + rel);
  if (!file.startsWith(STATIC_DIR + path.sep)) { res.writeHead(403); return res.end(); }
  fs.stat(file, (err, st) => {
    let target = file;
    if (!err && st.isDirectory()) target = path.join(file, 'index.html');
    else if (err && !path.extname(file)) target = file + '.html';
    fs.stat(target, (err2, st2) => {
      if (err2 || !st2.isFile()) {
        res.writeHead(404, { ...SECURITY_HEADERS, 'content-type': 'text/html; charset=utf-8' });
        return fs.createReadStream(path.join(STATIC_DIR, '404.html')).on('error', () => res.end('Not found')).pipe(res);
      }
      const ext = path.extname(target);
      // Release checksum lists have no extension; show them as text and
      // never cache them, so a corrected list is seen at once.
      const sums = path.basename(target) === 'SHA256SUMS';
      res.writeHead(200, {
        ...SECURITY_HEADERS,
        'content-type': sums ? MIME['.txt'] : (MIME[ext] || 'application/octet-stream'),
        'content-length': st2.size,
        'cache-control': ext === '.html' || sums ? 'no-cache' : 'public, max-age=3600',
      });
      if (req.method === 'HEAD') return res.end();
      // Stream, so large release packages are not held in memory.
      fs.createReadStream(target).on('error', () => res.destroy()).pipe(res);
    });
  });
}

const server = http.createServer((req, res) => {
  if (req.method !== 'GET' && req.method !== 'HEAD') { res.writeHead(405, { allow: 'GET, HEAD' }); return res.end(); }
  let url;
  try { url = new URL(req.url, 'http://localhost'); } catch { res.writeHead(400); return res.end(); }
  if (url.pathname.startsWith('/api/')) return void handleApi(req, res, url);
  if (SERVE_STATIC) return serveStatic(req, res, url);
  res.writeHead(404); res.end();
});

if (require.main === module) {
  server.listen(PORT, HOST, () => {
    console.log(`Quidpay site listening on http://${HOST}:${PORT} (node RPC ${RPC_URL})`);
  });
}

module.exports = { subsidyAt, scheduledSupply, nextRewardChange, stageBoundaries };
