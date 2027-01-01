// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

'use strict';
// The hashrate page: reads hashrate-data/hashrate.json, which the server's
// monitor writes every five minutes, and shows each miner's share of the
// recent blocks. Everything is put on the page as text, never as markup.

(() => {
  const DATA = 'hashrate-data/hashrate.json';
  const COLOURS = 8;
  const $ = id => document.getElementById(id);

  function hashrate(h) {
    if (h === null || h === undefined || !Number.isFinite(Number(h)) || Number(h) <= 0) return '—';
    const units = ['H/s', 'kH/s', 'MH/s', 'GH/s', 'TH/s', 'PH/s'];
    let v = Number(h), i = 0;
    while (v >= 1000 && i < units.length - 1) { v /= 1000; i++; }
    return v.toLocaleString('en-GB', { maximumFractionDigits: v < 10 ? 2 : 1 }) + ' ' + units[i];
  }
  const whole = v => (v === null || v === undefined || !Number.isFinite(Number(v))) ? '—' : Number(v).toLocaleString('en-GB');
  const percent = v => (v === null || v === undefined || !Number.isFinite(Number(v))) ? '—' : Number(v).toFixed(1) + '%';
  const blocks = v => Number(v).toLocaleString('en-GB', { maximumFractionDigits: 2 });

  function ago(iso) {
    const s = (Date.now() - Date.parse(iso)) / 1000;
    if (!Number.isFinite(s)) return '—';
    if (s < 90) return 'just now';
    if (s < 5400) return Math.round(s / 60) + ' minutes ago';
    if (s < 172800) return Math.round(s / 3600) + ' hours ago';
    return Math.round(s / 86400) + ' days ago';
  }

  function duration(seconds) {
    if (!seconds || seconds < 60) return '';
    if (seconds < 7200) return 'about ' + Math.round(seconds / 60) + ' minutes';
    if (seconds < 172800) return 'about ' + Math.round(seconds / 3600) + ' hours';
    return 'about ' + Math.round(seconds / 86400) + ' days';
  }

  function cell(row, text, className) {
    const td = document.createElement('td');
    if (className) td.className = className;
    td.textContent = text;
    row.appendChild(td);
    return td;
  }

  function colourOf(miner, index) {
    return miner.kind === 'others' ? 'hr-rest' : 'hr-c' + (index % COLOURS);
  }

  function renderWindow(prefix, win, limit) {
    const body = $(prefix + '-rows'), bar = $(prefix + '-bar'), sub = $(prefix + '-sub');
    body.replaceChildren();
    bar.replaceChildren();
    if (!win || !win.miners || !win.miners.length) {
      const row = document.createElement('tr');
      cell(row, 'No blocks to show yet.').colSpan = 4;
      body.appendChild(row);
      sub.textContent = '';
      return;
    }
    const span = duration(win.seconds);
    sub.textContent = 'Blocks ' + whole(win.from_height) + ' to ' + whole(win.to_height)
      + (span ? ', ' + span : '') + '. ' + whole(win.payout_addresses) + ' payout address'
      + (win.payout_addresses === 1 ? '' : 'es') + '.';
    win.miners.forEach((m, i) => {
      const colour = colourOf(m, i);
      const share = Number(m.share_percent) || 0;
      if (share > 0) {
        const piece = document.createElement('span');
        piece.className = colour;
        piece.style.width = Math.min(100, share) + '%';
        piece.title = m.name + ' ' + percent(share);
        bar.appendChild(piece);
      }
      const row = document.createElement('tr');
      const who = document.createElement('td');
      const dot = document.createElement('span');
      dot.className = 'hr-dot ' + colour;
      who.appendChild(dot);
      const name = document.createElement('span');
      name.textContent = m.name;
      name.className = m.kind === 'pool' ? 'hr-pool' : (m.kind === 'address' ? 'mono' : '');
      who.appendChild(name);
      row.appendChild(who);
      cell(row, blocks(m.blocks), 'num');
      cell(row, percent(share), 'num' + (m.kind !== 'others' && share > limit ? ' hr-hot' : ''));
      cell(row, hashrate(m.hashps_estimate), 'num');
      body.appendChild(row);
    });
  }

  function render(d) {
    const limit = Number(d.share_alert_percent) || 40;
    const short = d.windows && d.windows[String(d.alert_window || 200)];
    $('hr-net').textContent = hashrate(d.network_hashps);
    $('hr-height').textContent = whole(d.height);
    $('hr-miners').textContent = short ? whole(short.payout_addresses) : '—';
    $('hr-top').textContent = short && short.miners && short.miners.length ? percent(short.top_share_percent) : '—';
    $('hr-updated').textContent = 'Updated ' + ago(d.generated);
    $('hr-limit').textContent = limit + '%';

    const names = Object.keys(d.windows || {}).map(Number).sort((a, b) => a - b);
    renderWindow('hr-a', d.windows[String(names[0])], limit);
    renderWindow('hr-b', names.length > 1 ? d.windows[String(names[names.length - 1])] : null, limit);
    $('hr-a-title').textContent = 'Last ' + whole(names[0] || 200) + ' blocks';
    $('hr-b-title').textContent = 'Last ' + whole(names[names.length - 1] || 1000) + ' blocks';
    $('hr-b-block').hidden = names.length < 2;

    const warn = $('hr-warn');
    const lines = [];
    const old = (Date.now() - Date.parse(d.generated)) / 1000 > 1800;
    if (d.node_ok === false || old) {
      lines.push('These figures are from ' + ago(d.generated) + '. The node behind this page is not answering at the moment; they will refresh when it is back.');
    }
    (d.alerts || []).forEach(a => lines.push(a + ' A healthy network has no single miner near half of the blocks.'));
    warn.replaceChildren();
    lines.forEach(text => {
      const p = document.createElement('div');
      p.textContent = text;
      warn.appendChild(p);
    });
    warn.hidden = lines.length === 0;

    const reorgs = d.recent_reorgs || [];
    $('hr-reorgs').textContent = reorgs.length
      ? 'Recent chain reorganisations seen by this node: ' + reorgs.map(r =>
          r.depth + ' block' + (r.depth === 1 ? '' : 's') + ' at height ' + whole(r.height) + ' (' + String(r.time).replace('T', ' ').replace('Z', ' UTC') + ')').join('; ') + '.'
      : 'No chain reorganisations seen by this node recently.';
  }

  function unavailable() {
    ['hr-a', 'hr-b'].forEach(prefix => {
      const body = $(prefix + '-rows');
      body.replaceChildren();
      const row = document.createElement('tr');
      cell(row, 'The figures are not available right now. Please try again in a few minutes.').colSpan = 4;
      body.appendChild(row);
    });
  }

  async function load() {
    try {
      // The file changes every five minutes; ask past any cache.
      const res = await fetch(DATA + '?t=' + Math.floor(Date.now() / 60000), { cache: 'no-store', credentials: 'omit' });
      if (!res.ok) throw new Error('HTTP ' + res.status);
      render(await res.json());
    } catch (e) {
      if (!$('hr-height').textContent || $('hr-height').textContent === '…') unavailable();
    }
  }

  function start() {
    load();
    setInterval(load, 60000);
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', start);
  else start();
})();
