// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

'use strict';
// Shared helpers for every Quidpay page: formatting, the API client, the
// menu, the live status pill, scroll reveals and the lattice background.

const Q = (() => {
  const $ = id => document.getElementById(id);
  const QUIDLETS = 100000000n;

  const int = v => (v === null || v === undefined || v === '' || Number.isNaN(Number(v)))
    ? '—' : Number(v).toLocaleString('en-GB');

  // Quidlet string or bigint -> "1,234.5678 QPAY"
  function coins(v, maxDecimals = 8) {
    if (v === null || v === undefined || !/^-?\d+$/.test(String(v))) return '—';
    let n = BigInt(v);
    const neg = n < 0n; if (neg) n = -n;
    const whole = (n / QUIDLETS).toLocaleString('en-GB');
    let frac = (n % QUIDLETS).toString().padStart(8, '0').slice(0, maxDecimals).replace(/0+$/, '');
    return (neg ? '-' : '') + whole + (frac ? '.' + frac : '');
  }
  // QPAY number (float from RPC) -> string
  const qpay = v => (v === null || v === undefined) ? '—'
    : Number(v).toLocaleString('en-GB', { minimumFractionDigits: 0, maximumFractionDigits: 8 });

  function hashrate(h) {
    if (!h || !Number.isFinite(h)) return '—';
    const units = ['H/s', 'kH/s', 'MH/s', 'GH/s', 'TH/s', 'PH/s'];
    let i = 0;
    while (h >= 1000 && i < units.length - 1) { h /= 1000; i++; }
    return h.toLocaleString('en-GB', { maximumFractionDigits: h < 10 ? 2 : 1 }) + ' ' + units[i];
  }
  function difficulty(d) {
    if (d === null || d === undefined) return '—';
    if (d > 0 && d < 0.01) return Number(d).toPrecision(4);
    if (d < 1000) return Number(d).toLocaleString('en-GB', { maximumSignificantDigits: 5 });
    const units = ['', 'K', 'M', 'G', 'T', 'P'];
    let i = 0;
    while (d >= 1000 && i < units.length - 1) { d /= 1000; i++; }
    return d.toLocaleString('en-GB', { maximumFractionDigits: 2 }) + units[i];
  }
  function ago(seconds) {
    if (seconds === null || seconds === undefined) return '—';
    const s = Math.max(0, Math.round(Date.now() / 1000 - seconds));
    if (s < 60) return s + 's ago';
    if (s < 3600) return Math.floor(s / 60) + 'm ' + (s % 60) + 's ago';
    if (s < 86400) return Math.floor(s / 3600) + 'h ' + Math.floor((s % 3600) / 60) + 'm ago';
    return Math.floor(s / 86400) + 'd ago';
  }
  function duration(seconds) {
    if (!Number.isFinite(seconds)) return '—';
    const d = Math.floor(seconds / 86400), h = Math.floor((seconds % 86400) / 3600), m = Math.floor((seconds % 3600) / 60);
    if (d > 0) return d.toLocaleString('en-GB') + ' days ' + h + ' h';
    if (h > 0) return h + ' h ' + m + ' min';
    return m + ' min';
  }
  const shortHash = h => h ? h.slice(0, 10) + '…' + h.slice(-8) : '—';
  const dateTime = t => t ? new Date(t * 1000).toLocaleString('en-GB') : '—';

  function el(tag, text, cls) {
    const n = document.createElement(tag);
    if (text !== undefined && text !== null) n.textContent = String(text);
    if (cls) n.className = cls;
    return n;
  }
  function link(text, href, cls) { const a = el('a', text, cls); a.href = href; return a; }

  async function api(path) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 12000);
    try {
      const res = await fetch(path, { signal: controller.signal, cache: 'no-store', credentials: 'omit' });
      if (!(res.headers.get('content-type') || '').includes('application/json')) throw new Error('The network data service is not reachable.');
      const data = await res.json();
      if (!res.ok || data.ok === false) throw new Error(data.error || 'The node could not answer.');
      return data;
    } catch (e) {
      if (e.name === 'AbortError') throw new Error('The node took too long to answer. Try again.');
      throw e;
    } finally { clearTimeout(timer); }
  }

  function setLive(state, text) {
    document.querySelectorAll('.live-dot').forEach(d => { d.classList.toggle('on', state === 'on'); d.classList.toggle('off', state === 'off'); });
    document.querySelectorAll('.live-text').forEach(t => { t.textContent = text; });
  }

  function toast(html) {
    let t = $('toast');
    if (!t) { t = el('div'); t.id = 'toast'; t.setAttribute('role', 'status'); document.body.append(t); }
    t.replaceChildren(...html);
    t.classList.add('show');
    clearTimeout(toast.timer);
    toast.timer = setTimeout(() => t.classList.remove('show'), 5000);
  }

  // Mobile menu
  function initMenu() {
    const btn = document.querySelector('.menu-btn'), nav = document.querySelector('.nav');
    if (!btn || !nav) return;
    btn.addEventListener('click', () => {
      const open = nav.classList.toggle('open');
      btn.setAttribute('aria-expanded', String(open));
    });
  }

  // Header pill: a light health check on pages without their own poller.
  async function headerPulse() {
    try {
      const h = await api('/api/health');
      setLive('on', h.height > 0 ? 'Block ' + int(h.height) : 'Node online');
    } catch {
      setLive('off', 'Network offline');
    }
  }

  function initReveal() {
    const items = document.querySelectorAll('.reveal');
    if (!('IntersectionObserver' in window)) { items.forEach(i => i.classList.add('in')); return; }
    const io = new IntersectionObserver(entries => {
      for (const e of entries) if (e.isIntersecting) { e.target.classList.add('in'); io.unobserve(e.target); }
    }, { threshold: .12 });
    items.forEach(i => io.observe(i));
  }

  // Copy buttons on code blocks
  function initCopy() {
    document.querySelectorAll('.prose pre').forEach(pre => {
      const b = el('button', 'Copy', 'copy'); b.type = 'button';
      b.addEventListener('click', async () => {
        try { await navigator.clipboard.writeText(pre.querySelector('code').innerText); b.textContent = 'Copied'; }
        catch { b.textContent = 'Select and copy'; }
        setTimeout(() => { b.textContent = 'Copy'; }, 1600);
      });
      pre.append(b);
    });
  }

  // Animated lattice behind the hero: points drift, nearby points link up,
  // and pulses travel along links. Pauses when off screen or hidden.
  function initLattice() {
    const canvas = $('lattice');
    if (!canvas || !canvas.getContext) return;
    const reduce = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    const ctx = canvas.getContext('2d');
    let w = 0, h = 0, dpr = 1, pts = [], pulses = [], running = true, visible = true;
    const colors = ['124,244,255', '139,123,255', '255,122,217'];
    function size() {
      dpr = Math.min(window.devicePixelRatio || 1, 2);
      w = canvas.clientWidth; h = canvas.clientHeight;
      canvas.width = w * dpr; canvas.height = h * dpr; ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
      const count = Math.round(Math.min(110, (w * h) / 11000));
      pts = Array.from({ length: count }, () => ({
        x: Math.random() * w, y: Math.random() * h,
        vx: (Math.random() - .5) * .25, vy: (Math.random() - .5) * .25,
        c: colors[Math.floor(Math.random() * 3)], r: 1 + Math.random() * 1.6,
      }));
    }
    const LINK = 130;
    function frame() {
      if (!running || !visible) return;
      ctx.clearRect(0, 0, w, h);
      for (const p of pts) {
        p.x += p.vx; p.y += p.vy;
        if (p.x < 0 || p.x > w) p.vx *= -1;
        if (p.y < 0 || p.y > h) p.vy *= -1;
      }
      for (let i = 0; i < pts.length; i++) {
        for (let j = i + 1; j < pts.length; j++) {
          const a = pts[i], b = pts[j], dx = a.x - b.x, dy = a.y - b.y, d = Math.hypot(dx, dy);
          if (d < LINK) {
            ctx.strokeStyle = `rgba(${a.c},${(1 - d / LINK) * .22})`;
            ctx.lineWidth = 1;
            ctx.beginPath(); ctx.moveTo(a.x, a.y); ctx.lineTo(b.x, b.y); ctx.stroke();
            if (!reduce && Math.random() < .0009 && pulses.length < 24) pulses.push({ a, b, t: 0 });
          }
        }
      }
      for (const p of pts) {
        ctx.fillStyle = `rgba(${p.c},.85)`;
        ctx.beginPath(); ctx.arc(p.x, p.y, p.r, 0, Math.PI * 2); ctx.fill();
      }
      pulses = pulses.filter(p => p.t <= 1);
      for (const p of pulses) {
        p.t += .02;
        const x = p.a.x + (p.b.x - p.a.x) * p.t, y = p.a.y + (p.b.y - p.a.y) * p.t;
        const g = ctx.createRadialGradient(x, y, 0, x, y, 9);
        g.addColorStop(0, 'rgba(255,211,107,.95)'); g.addColorStop(1, 'rgba(255,211,107,0)');
        ctx.fillStyle = g; ctx.beginPath(); ctx.arc(x, y, 9, 0, Math.PI * 2); ctx.fill();
      }
      if (!reduce) requestAnimationFrame(frame);
    }
    // A burst of pulses, used when a new block arrives.
    Q.latticeBurst = () => {
      for (let k = 0; k < 18 && pts.length > 1; k++) {
        const a = pts[Math.floor(Math.random() * pts.length)];
        let best = null, bd = 1e9;
        for (const b of pts) { const d = Math.hypot(a.x - b.x, a.y - b.y); if (b !== a && d < bd) { bd = d; best = b; } }
        if (best) pulses.push({ a, b: best, t: 0 });
      }
    };
    size();
    window.addEventListener('resize', () => { size(); if (reduce) frame(); });
    document.addEventListener('visibilitychange', () => { running = !document.hidden; if (running) requestAnimationFrame(frame); });
    if ('IntersectionObserver' in window) {
      new IntersectionObserver(([e]) => { const was = visible; visible = e.isIntersecting; if (visible && !was) requestAnimationFrame(frame); }).observe(canvas);
    }
    requestAnimationFrame(frame);
  }

  // When the site runs somewhere other than quidpay.org (a test server or a
  // local copy), point the guide's download commands at that copy instead.
  function fillOrigin() {
    document.querySelectorAll('code').forEach(c => {
      if (location.origin !== 'https://quidpay.org' && c.textContent.includes('https://quidpay.org/downloads')) c.textContent = c.textContent.replaceAll('https://quidpay.org', location.origin);
    });
  }

  document.addEventListener('DOMContentLoaded', () => {
    fillOrigin(); initMenu(); initReveal(); initCopy(); initLattice();
    if (!document.body.dataset.livePage) { headerPulse(); setInterval(headerPulse, 60000); }
    const y = $('year'); if (y) y.textContent = new Date().getFullYear();
  });

  return { $, el, link, int, coins, qpay, hashrate, difficulty, ago, duration, shortHash, dateTime, api, setLive, toast, QUIDLETS };
})();
