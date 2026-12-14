// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

'use strict';
// Explorer page: search, block and transaction detail, and a paged block list.

(() => {
  const { $, el, link, int, coins, qpay, difficulty, ago, dateTime, shortHash, api, setLive } = Q;
  const PAGE = 20;

  function kv(pairs) {
    const dl = el('dl', null, 'kv');
    for (const [k, v] of pairs) {
      const dd = el('dd');
      if (v instanceof Node) dd.append(v); else dd.textContent = v === null || v === undefined ? '—' : String(v);
      dl.append(el('dt', k), dd);
    }
    return dl;
  }
  const q = s => 'explorer.html?q=' + encodeURIComponent(s);

  function showBlock(b) {
    const box = $('detail');
    box.replaceChildren();
    box.append(el('span', 'Block', 'eyebrow'), el('h2', 'Block ' + int(b.height)));
    const prev = b.previousblockhash ? link(b.previousblockhash, q(b.previousblockhash)) : 'None (genesis)';
    const next = b.nextblockhash ? link(b.nextblockhash, q(b.nextblockhash)) : 'Not yet mined';
    box.append(kv([
      ['Hash', b.hash],
      ['Confirmations', int(b.confirmations)],
      ['Time', dateTime(b.time) + ' (' + ago(b.time) + ')'],
      ['Transactions', int(b.txs)],
      ['Weight', b.weight === null ? '—' : int(b.weight) + ' WU'],
      ['Difficulty', difficulty(b.difficulty) + ' (' + Number(b.difficulty).toPrecision(8) + ')'],
      ['Block subsidy', coins(b.subsidy) + ' QPAY'],
      ['Fees', coins(b.fees) + ' QPAY'],
      ['Miner can claim', coins(b.reward) + ' QPAY'],
      ['Bits / nonce', b.bits + ' / ' + b.nonce],
      ['Merkle root', b.merkleroot],
      ['Previous block', prev],
      ['Next block', next],
    ]));
    if (b.coinbase && b.coinbase.length) {
      const cb = el('div');
      cb.append(el('h3', 'Miner payout'));
      for (const o of b.coinbase) {
        const p = el('p');
        p.append(el('span', o.address || (o.type === 'nulldata' ? 'Data output (no coins)' : o.type)), el('span', qpay(o.value) + ' QPAY', 'gold'));
        cb.append(p);
      }
      const io = el('div', null, 'io'); io.style.gridTemplateColumns = '1fr'; io.append(cb); box.append(io);
    }
    const txs = el('div');
    txs.append(el('h3', 'Transactions'));
    for (const t of b.tx) { const p = el('p', null, 'hash'); p.append(link(t, q(t))); txs.append(p); }
    if (b.tx_truncated) txs.append(el('p', 'Showing the first 500 transactions.', 'small'));
    const wrap = el('div', null, 'io'); wrap.style.gridTemplateColumns = '1fr'; wrap.append(txs); box.append(wrap);
    const nav = el('div', null, 'pager');
    if (b.height > 0) nav.append(link('← Block ' + int(b.height - 1), q(String(b.height - 1)), 'btn btn-ghost'));
    if (b.nextblockhash) nav.append(link('Block ' + int(b.height + 1) + ' →', q(String(b.height + 1)), 'btn btn-ghost'));
    box.append(nav);
    box.hidden = false;
  }

  function showTx(t) {
    const box = $('detail');
    box.replaceChildren();
    box.append(el('span', t.coinbase ? 'Coinbase transaction' : 'Transaction', 'eyebrow'), el('h2', shortHash(t.txid)));
    const status = t.in_mempool
      ? Object.assign(el('span', 'Waiting in the mempool', 'badge warn'))
      : Object.assign(el('span', int(t.confirmations) + ' confirmations', 'badge ok'));
    const outTotal = t.outputs.reduce((s, o) => s + Number(o.value || 0), 0);
    box.append(kv([
      ['Transaction id', t.txid],
      ['Status', status],
      ['Block', t.blockhash ? link(int(t.block_height) + ' · ' + shortHash(t.blockhash), q(t.blockhash)) : 'Not yet in a block'],
      ['Time', t.time ? dateTime(t.time) : '—'],
      ['Size', int(t.size) + ' bytes · ' + int(t.vsize) + ' vbytes'],
      ['Fee', t.fee === null ? (t.coinbase ? 'None (new coins)' : 'Unknown') : qpay(t.fee) + ' QPAY' + (t.vsize ? ' (' + Math.round(t.fee * 1e8 / t.vsize).toLocaleString('en-GB') + ' quidlet/vB)' : '')],
      ['Total output', qpay(outTotal) + ' QPAY'],
    ]));
    const io = el('div', null, 'io');
    const ins = el('div'); ins.append(el('h3', 'Inputs (' + int(t.input_count) + ')'));
    for (const i of t.inputs) {
      const p = el('p');
      if (i.coinbase) p.append(el('span', 'New coins (block reward)'));
      else {
        const left = el('span');
        left.append(i.address ? document.createTextNode(i.address) : link(shortHash(i.txid) + ':' + i.vout, q(i.txid)));
        p.append(left, el('span', i.value === null ? '' : qpay(i.value) + ' QPAY'));
      }
      ins.append(p);
    }
    const outs = el('div'); outs.append(el('h3', 'Outputs (' + int(t.output_count) + ')'));
    for (const o of t.outputs) {
      const p = el('p');
      p.append(el('span', o.address || (o.type === 'nulldata' ? 'Data output' : o.type)), el('span', qpay(o.value) + ' QPAY', 'gold'));
      outs.append(p);
    }
    io.append(ins, outs); box.append(io);
    box.append(el('p', 'Quidpay is a public ledger. Addresses and amounts are visible to everyone. Use a fresh address for each payment.', 'small'));
    box.hidden = false;
  }

  async function search(query) {
    const status = $('search-status');
    $('detail').hidden = true;
    if (!/^(\d{1,10}|[0-9a-fA-F]{64})$/.test(query)) {
      status.textContent = 'Enter a block height, or a 64-character block or transaction hash. Address look-ups are not offered: check balances in your own wallet.';
      return;
    }
    status.textContent = 'Searching…';
    try {
      const data = await api('/api/search/' + encodeURIComponent(query.toLowerCase()));
      if (data.kind === 'block') showBlock(data.block); else showTx(data.tx);
      status.textContent = '';
      $('detail').scrollIntoView({ behavior: 'smooth', block: 'start' });
    } catch (e) {
      status.textContent = e.message;
    }
  }

  let top = null;
  async function loadList(before) {
    const body = $('all-blocks');
    try {
      const data = await api('/api/blocks?limit=' + PAGE + (before !== undefined ? '&before=' + before : ''));
      body.replaceChildren();
      for (const b of data.blocks) {
        const tr = el('tr');
        const h = el('td'); h.append(link(int(b.height), q(String(b.height))));
        const hs = el('td', null, 'hash'); hs.append(link(shortHash(b.hash), q(b.hash)));
        tr.append(h, hs, el('td', dateTime(b.time)), el('td', int(b.txs), 'num'),
          el('td', b.weight === null ? '—' : int(b.weight), 'num'), el('td', difficulty(b.difficulty), 'num'), el('td', coins(b.reward, 4), 'num'));
        body.append(tr);
      }
      if (!data.blocks.length) { const tr = el('tr'), td = el('td', 'No blocks yet.'); td.colSpan = 7; tr.append(td); body.append(tr); }
      const first = data.blocks[0], lastB = data.blocks[data.blocks.length - 1];
      if (top === null && first) top = first.height;
      $('newer').hidden = !first || first.height >= top;
      $('older').hidden = !lastB || lastB.height === 0;
      $('newer').onclick = () => loadList(first.height + PAGE);
      $('older').onclick = () => loadList(lastB.height - 1);
      setLive('on', 'Block ' + int(top));
    } catch (e) {
      const tr = el('tr'), td = el('td', e.message); td.colSpan = 7; tr.append(td); body.replaceChildren(tr);
      setLive('off', 'Network offline');
    }
  }

  document.addEventListener('DOMContentLoaded', () => {
    $('search-form').addEventListener('submit', ev => {
      ev.preventDefault();
      const v = $('query').value.trim();
      history.replaceState(null, '', v ? q(v) : 'explorer.html');
      search(v);
    });
    const start = new URLSearchParams(location.search).get('q');
    if (start) { $('query').value = start; search(start.trim()); }
    loadList();
  });
})();
