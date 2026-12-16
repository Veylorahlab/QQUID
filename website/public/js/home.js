// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

'use strict';
// Home page: live network stats, block clock, charts, recent blocks and the
// emission chart. Polls the explorer API every 10 seconds.

(() => {
  const { $, el, link, int, coins, hashrate, difficulty, ago, duration, shortHash, api, setLive, toast } = Q;
  const POLL_MS = 10000;
  const TARGET = 60;
  let last = null;        // last health response
  let lastHeight = null;  // to spot new blocks
  let busy = false;

  function setText(id, v) { const n = $(id); if (n) n.textContent = v; }

  // ----- Block clock ring -----
  const RING_LEN = 2 * Math.PI * 40;
  function tickClock() {
    const prog = $('ring-prog');
    if (!prog || !last || !last.tip_time || last.height === 0) return;
    const since = Math.max(0, Math.floor(Date.now() / 1000 - last.tip_time));
    const frac = Math.min(1, since / TARGET);
    prog.style.strokeDasharray = String(RING_LEN);
    prog.style.strokeDashoffset = String(RING_LEN * (1 - frac));
    setText('ring-text', since < 600 ? since + 's' : Math.floor(since / 60) + 'm');
    setText('tip-ago', 'Last block ' + ago(last.tip_time));
    setText('clock-note', since <= TARGET
      ? 'Next block expected in about ' + (TARGET - since) + ' seconds'
      : 'A little slower than the 60-second target. Blocks arrive at random.');
  }

  // ----- Stats -----
  function render(h) {
    const launched = h.height > 0;
    setText('hero-height', launched ? int(h.height) : 'Genesis');
    setText('mini-hashrate', hashrate(h.hashrate));
    setText('mini-difficulty', difficulty(h.difficulty));
    setText('mini-reward', coins(h.reward) + ' QPAY');
    setText('mini-peers', int(h.peers));

    setText('stat-height', int(h.height));
    setText('stat-hashrate', hashrate(h.hashrate));
    setText('stat-difficulty', difficulty(h.difficulty));
    setText('stat-difficulty-raw', 'Retargets every block');
    setText('stat-supply', coins(h.supply, 2) + ' QPAY');
    setText('stat-reward', coins(h.reward) + ' QPAY');
    setText('stat-blocktime', h.avg_block_time ? h.avg_block_time.toFixed(1) + ' s' : '—');
    setText('stat-mempool', int(h.mempool_tx));
    setText('stat-mempool-bytes', (h.mempool_bytes / 1024).toLocaleString('en-GB', { maximumFractionDigits: 1 }) + ' KB waiting');
    setText('stat-peers', int(h.peers));

    if (h.next_change) {
      const blocks = h.next_change.height - (h.height + 1);
      setText('stat-next', coins(h.next_change.reward) + ' QPAY');
      setText('stat-next-when', 'in ' + int(blocks) + ' blocks, about ' + duration(blocks * TARGET));
    } else {
      setText('stat-next', 'Tail reached');
      setText('stat-next-when', '0.625 QPAY per block, forever');
    }
    setText('sync', h.synchronized ? 'Synchronised' : 'Synchronising ' + (h.verification_progress * 100).toFixed(1) + '%');
    $('sync').className = 'badge ' + (h.synchronized ? 'ok' : 'warn');
    setText('network-name', h.network);
    setText('genesis', h.genesis);
    setText('observed', 'Updated ' + new Date().toLocaleTimeString('en-GB'));
    setLive('on', launched ? 'Block ' + int(h.height) : 'Waiting for block 1');

    // Highlight the current emission stage.
    const next = h.height + 1;
    document.querySelectorAll('.stage').forEach(s => {
      const from = Number(s.dataset.from), to = s.dataset.to ? Number(s.dataset.to) : Infinity;
      s.classList.toggle('current', next >= from && next <= to);
    });
    drawSupply(h.height);
    tickClock();
  }

  function offline(message) {
    setLive('off', 'Network offline');
    for (const id of ['stat-height', 'stat-hashrate', 'stat-difficulty', 'stat-supply', 'stat-reward', 'stat-blocktime', 'stat-mempool', 'stat-peers', 'stat-next']) setText(id, '—');
    setText('hero-height', '—');
    for (const id of ['mini-hashrate', 'mini-difficulty', 'mini-reward', 'mini-peers']) setText(id, '—');
    setText('sync', 'Unavailable'); $('sync').className = 'badge bad';
    setText('observed', message);
    setText('tip-ago', 'Live data unavailable');
    setText('clock-note', 'The explorer cannot reach a Quidpay node right now. The figures will appear as soon as it can.');
    const tr = el('tr'), td = el('td', 'No live chain data right now.'); td.colSpan = 6; tr.append(td);
    $('blocks').replaceChildren(tr);
    drawSupply(null);
  }

  // ----- Recent blocks -----
  function renderBlocks(list, newHeights) {
    const body = $('blocks');
    body.replaceChildren();
    if (!list.length) {
      const tr = el('tr'), td = el('td', 'No blocks yet.'); td.colSpan = 6; tr.append(td); body.append(tr); return;
    }
    for (const b of list) {
      const tr = el('tr');
      if (newHeights.has(b.height)) tr.className = 'new-row';
      const hTd = el('td'); hTd.append(link(int(b.height), 'explorer.html?q=' + b.height));
      const hashTd = el('td', null, 'hash'); hashTd.append(link(shortHash(b.hash), 'explorer.html?q=' + b.hash));
      const age = el('td', ago(b.time)); age.dataset.time = b.time; age.className = 'age';
      tr.append(hTd, hashTd, age,
        el('td', int(b.txs), 'num'),
        el('td', b.weight === null ? '—' : (b.weight / 1000).toLocaleString('en-GB', { maximumFractionDigits: 1 }) + ' kWU', 'num'),
        el('td', coins(b.reward, 4), 'num'));
      body.append(tr);
    }
  }
  setInterval(() => document.querySelectorAll('td.age').forEach(td => { td.textContent = ago(Number(td.dataset.time)); }), 1000);

  // ----- Charts -----
  const SVGNS = 'http://www.w3.org/2000/svg';
  function svgEl(tag, attrs) { const n = document.createElementNS(SVGNS, tag); for (const k in attrs) n.setAttribute(k, attrs[k]); return n; }

  function drawIntervals(points) {
    const svg = $('chart-intervals');
    svg.replaceChildren();
    if (points.length < 2) { svg.parentElement.querySelector('.chart-note').textContent = 'Not enough blocks yet.'; return; }
    const W = 600, H = 170, pad = 24;
    svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
    const max = Math.max(180, ...points.map(p => p.interval));
    const bw = (W - pad) / points.length;
    const defs = svgEl('defs', {});
    const g = svgEl('linearGradient', { id: 'barGrad', x1: 0, y1: 0, x2: 0, y2: 1 });
    g.append(svgEl('stop', { offset: 0, 'stop-color': '#7cf4ff' }), svgEl('stop', { offset: 1, 'stop-color': '#8b7bff', 'stop-opacity': .5 }));
    defs.append(g); svg.append(defs);
    points.forEach((p, i) => {
      const v = Math.max(0, p.interval), bh = (Math.min(v, max) / max) * (H - pad);
      const r = svgEl('rect', { x: pad + i * bw + .5, y: H - pad - bh, width: Math.max(1, bw - 1.2), height: Math.max(1, bh), fill: v > 180 ? '#ff7ad9' : 'url(#barGrad)', rx: 1.5 });
      const t = svgEl('title', {}); t.textContent = `Block ${p.height}: ${v} s`; r.append(t);
      svg.append(r);
    });
    const ty = H - pad - (TARGET / max) * (H - pad);
    svg.append(svgEl('line', { x1: pad, x2: W, y1: ty, y2: ty, class: 'target' }));
    const lbl = svgEl('text', { x: W - 4, y: ty - 5, 'text-anchor': 'end' }); lbl.textContent = '60 s target'; svg.append(lbl);
    svg.append(svgEl('line', { x1: pad, x2: W, y1: H - pad, y2: H - pad, class: 'axis' }));
    const mx = svgEl('text', { x: 0, y: 12 }); mx.textContent = Math.round(max) + 's'; svg.append(mx);
    const avg = points.reduce((s, p) => s + p.interval, 0) / points.length;
    svg.parentElement.querySelector('.chart-note').textContent = `Average ${avg.toFixed(1)} s over the last ${points.length} blocks`;
  }

  function drawDifficulty(points) {
    const svg = $('chart-difficulty');
    svg.replaceChildren();
    if (points.length < 2) { svg.parentElement.querySelector('.chart-note').textContent = 'Not enough blocks yet.'; return; }
    const W = 600, H = 170, pad = 24;
    svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
    const vals = points.map(p => p.difficulty);
    let lo = Math.min(...vals), hi = Math.max(...vals);
    if (hi === lo) { hi = hi * 1.05 || 1; lo = lo * .95; }
    const x = i => pad + (i / (points.length - 1)) * (W - pad);
    const y = v => H - pad - ((v - lo) / (hi - lo)) * (H - pad - 8);
    let d = '';
    points.forEach((p, i) => { d += (i ? 'L' : 'M') + x(i).toFixed(1) + ' ' + y(p.difficulty).toFixed(1); });
    const defs = svgEl('defs', {});
    const g = svgEl('linearGradient', { id: 'diffFill', x1: 0, y1: 0, x2: 0, y2: 1 });
    g.append(svgEl('stop', { offset: 0, 'stop-color': '#ff7ad9', 'stop-opacity': .35 }), svgEl('stop', { offset: 1, 'stop-color': '#ff7ad9', 'stop-opacity': 0 }));
    const g2 = svgEl('linearGradient', { id: 'diffLine', x1: 0, y1: 0, x2: 1, y2: 0 });
    g2.append(svgEl('stop', { offset: 0, 'stop-color': '#8b7bff' }), svgEl('stop', { offset: 1, 'stop-color': '#ff7ad9' }));
    defs.append(g, g2); svg.append(defs);
    svg.append(svgEl('path', { d: d + `L${x(points.length - 1)} ${H - pad}L${pad} ${H - pad}Z`, fill: 'url(#diffFill)' }));
    svg.append(svgEl('path', { d, fill: 'none', stroke: 'url(#diffLine)', 'stroke-width': 2.2, 'stroke-linejoin': 'round' }));
    svg.append(svgEl('line', { x1: pad, x2: W, y1: H - pad, y2: H - pad, class: 'axis' }));
    const t1 = svgEl('text', { x: 0, y: 12 }); t1.textContent = difficulty(hi); svg.append(t1);
    const t2 = svgEl('text', { x: 0, y: H - pad - 4 }); t2.textContent = difficulty(lo); svg.append(t2);
    svg.parentElement.querySelector('.chart-note').textContent = `Adjusts every block. Now ${difficulty(vals[vals.length - 1])}`;
  }

  // Supply over 30 years from the schedule, with a "now" marker.
  function drawSupply(height) {
    const svg = $('supply-chart');
    if (!svg) return;
    svg.replaceChildren();
    const W = 640, H = 280, padL = 50, padB = 34;
    svg.setAttribute('viewBox', `0 0 ${W} ${H}`);
    const perYear = 525960; // 60-second blocks
    const supplyAt = b => {
      const s = [[512500, 40], [1537500, 10], [3587500, 2.5]];
      let total = 0, from = 1;
      for (const [to, r] of s) { if (b < from) return total; total += (Math.min(b, to - 1) - from + 1) * r; from = to; }
      if (b >= from) total += (b - from + 1) * .625;
      return total;
    };
    const years = 30, maxS = 46e6;
    const x = yr => padL + (yr / years) * (W - padL - 28);
    const y = s => H - padB - (s / maxS) * (H - padB - 12);
    const defs = svgEl('defs', {});
    const g = svgEl('linearGradient', { id: 'supFill', x1: 0, y1: 0, x2: 0, y2: 1 });
    g.append(svgEl('stop', { offset: 0, 'stop-color': '#7cf4ff', 'stop-opacity': .35 }), svgEl('stop', { offset: 1, 'stop-color': '#8b7bff', 'stop-opacity': 0 }));
    const gl = svgEl('linearGradient', { id: 'supLine', x1: 0, y1: 0, x2: 1, y2: 0 });
    gl.append(svgEl('stop', { offset: 0, 'stop-color': '#7cf4ff' }), svgEl('stop', { offset: .3, 'stop-color': '#8b7bff' }), svgEl('stop', { offset: 1, 'stop-color': '#ffd36b' }));
    defs.append(g, gl); svg.append(defs);
    for (let s = 0; s <= 40e6; s += 10e6) {
      svg.append(svgEl('line', { x1: padL, x2: W - 28, y1: y(s), y2: y(s), class: 'axis' }));
      const t = svgEl('text', { x: padL - 8, y: y(s) + 4, 'text-anchor': 'end' }); t.textContent = s ? s / 1e6 + 'M' : '0'; svg.append(t);
    }
    for (let yr = 0; yr <= years; yr += 5) {
      const t = svgEl('text', { x: x(yr), y: H - 8, 'text-anchor': 'middle' }); t.textContent = yr === 0 ? 'Launch' : 'Year ' + yr; svg.append(t);
    }
    let d = '';
    for (let i = 0; i <= 300; i++) { const yr = (i / 300) * years; d += (i ? 'L' : 'M') + x(yr).toFixed(1) + ' ' + y(supplyAt(Math.round(yr * perYear))).toFixed(1); }
    svg.append(svgEl('path', { d: d + `L${x(years)} ${H - padB}L${padL} ${H - padB}Z`, fill: 'url(#supFill)' }));
    svg.append(svgEl('path', { d, fill: 'none', stroke: 'url(#supLine)', 'stroke-width': 3 }));
    const tailX = x(3587500 / perYear);
    svg.append(svgEl('line', { x1: tailX, x2: tailX, y1: 12, y2: H - padB, stroke: '#ffd36b', 'stroke-dasharray': '4 4', opacity: .7 }));
    const tl = svgEl('text', { x: tailX + 6, y: 26, fill: '#ffd36b' }); tl.textContent = 'Tail starts: 0.625 QPAY forever'; tl.style.fill = '#ffd36b'; svg.append(tl);
    if (height !== null && height !== undefined) {
      const yr = height / perYear, cx = x(yr), cy = y(supplyAt(height));
      const halo = svgEl('circle', { cx, cy, r: 11, fill: 'rgba(124,244,255,.25)' });
      svg.append(halo, svgEl('circle', { cx, cy, r: 5, fill: '#7cf4ff' }));
      const nt = svgEl('text', { x: cx + 12, y: cy - 10 }); nt.textContent = 'You are here'; nt.style.fill = '#eef1ff'; svg.append(nt);
    }
  }

  // ----- Poll loop -----
  async function refresh(manual) {
    if (busy) return; busy = true;
    const btn = $('refresh'); if (btn) btn.disabled = true;
    try {
      const h = await api('/api/health');
      last = h;
      render(h);
      const isNew = lastHeight !== null && h.height > lastHeight;
      if (isNew || lastHeight === null || manual) {
        const [list, chart] = await Promise.all([api('/api/blocks?limit=10'), api('/api/chart?n=120')]);
        const newHeights = new Set();
        if (isNew) for (let i = lastHeight + 1; i <= h.height; i++) newHeights.add(i);
        renderBlocks(list.blocks, newHeights);
        drawIntervals(chart.points);
        drawDifficulty(chart.points);
      }
      if (isNew) {
        const hh = $('hero-height'); hh.classList.remove('flash'); void hh.offsetWidth; hh.classList.add('flash');
        toast([el('b', 'New block ' + int(h.height)), el('div', 'Found ' + ago(h.tip_time) + '. Reward ' + coins(h.reward) + ' QPAY.', 'small')]);
        if (Q.latticeBurst) Q.latticeBurst();
      }
      lastHeight = h.height;
    } catch (e) {
      last = null;
      offline(e.message);
    } finally {
      busy = false; if (btn) btn.disabled = false;
    }
  }

  document.addEventListener('DOMContentLoaded', () => {
    $('refresh').addEventListener('click', () => refresh(true));
    $('search-form').addEventListener('submit', ev => {
      ev.preventDefault();
      const q = $('query').value.trim();
      if (q) location.href = 'explorer.html?q=' + encodeURIComponent(q);
    });
    drawSupply(null);
    refresh(true);
    setInterval(refresh, POLL_MS);
    setInterval(tickClock, 1000);
  });
})();
