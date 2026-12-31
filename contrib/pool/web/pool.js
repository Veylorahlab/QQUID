// Copyright (c) 2026 The Quidpay developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.
//
// Pool page: reads the pool server's figures from /api/ (the web server
// passes that on to the pool's statistics port) and shows them.
(function () {
  "use strict";
  var API = "api/";
  var $ = function (id) { return document.getElementById(id); };

  function text(id, value) { $(id).textContent = value; }

  function rate(h) {
    if (!(h > 0)) return "0 H/s";
    var units = ["H/s", "kH/s", "MH/s", "GH/s"], i = 0;
    while (h >= 1000 && i < units.length - 1) { h /= 1000; i++; }
    return h.toFixed(h < 10 ? 2 : h < 100 ? 1 : 0) + " " + units[i];
  }

  function when(seconds) {
    if (!seconds) return "never";
    return new Date(seconds * 1000).toLocaleString("en-GB", { dateStyle: "medium", timeStyle: "short" });
  }

  function live(on, label) {
    $("live-dot").className = "live-dot " + (on ? "on" : "off");
    text("live-text", label);
  }

  function getJson(path) {
    return fetch(API + path, { cache: "no-store" }).then(function (r) {
      if (!r.ok) throw new Error("HTTP " + r.status);
      return r.json();
    });
  }

  var STATES = { immature: ["warn", "maturing"], confirmed: ["ok", "shared out"], orphaned: ["bad", "left the chain"] };

  function showBlocks(blocks) {
    var body = $("blocks-body");
    body.textContent = "";
    if (!blocks.length) {
      var row = body.insertRow(), cell = row.insertCell();
      cell.colSpan = 5; cell.className = "muted"; cell.textContent = "No blocks yet.";
      return;
    }
    blocks.forEach(function (b) {
      var row = body.insertRow();
      var c = row.insertCell(); c.className = "num"; c.textContent = b.height.toLocaleString("en-GB");
      row.insertCell().textContent = when(b.time);
      c = row.insertCell(); c.className = "num"; c.textContent = (b.reward / 1e8).toFixed(8) + " QPAY";
      var state = STATES[b.status] || ["", b.status], badge = document.createElement("span");
      badge.className = "badge " + state[0]; badge.textContent = state[1];
      row.insertCell().appendChild(badge);
      c = row.insertCell(); c.className = "mono"; c.textContent = b.hash.slice(0, 16) + "…" + b.hash.slice(-8);
      c.title = b.hash;
    });
  }

  function showPool(s) {
    text("s-hashrate", rate(s.hashrate));
    text("s-miners", String(s.miners));
    text("s-connections", s.connections + (s.connections === 1 ? " machine connected" : " machines connected"));
    text("s-height", s.height == null ? "waiting" : s.height.toLocaleString("en-GB"));
    text("s-difficulty", s.network_difficulty == null ? "no work from the node yet" :
      "network difficulty " + Number(s.network_difficulty).toPrecision(4));
    text("s-fee", s.fee_percent + "%");
    text("s-payout", "paid from " + Number(s.min_payout) + " QPAY");
    if (s.confirmations) {
      text("k-payments", "after " + s.confirmations + " confirmations, from " + Number(s.min_payout) + " QPAY");
    }
    var server = "stratum+tcp://" + location.hostname + ":" + (s.stratum_port || 3333);
    text("k-server", server);
    text("miner-cmd", 'cpuminer -a yespower -N 2048 -R 8 -K "Quidpay-yespower-v1" -o ' + server +
      " -u YOUR_QP1_ADDRESS.rig1 -p x");
    showBlocks(s.blocks || []);
  }

  function refresh() {
    getJson("stats").then(function (s) { showPool(s); live(true, "Pool online"); })
      .catch(function () { live(false, "Pool not answering"); });
  }

  function lookUp(address) {
    var status = $("miner-status"), panel = $("miner-panel");
    if (!/^[0-9a-z]{8,130}$/i.test(address)) {
      panel.hidden = true; status.textContent = "That does not look like a Quidpay address."; return;
    }
    status.textContent = "Looking…";
    getJson("miner/" + address).then(function (m) {
      text("m-hashrate", rate(m.hashrate) + " (" + m.shares_10min + " shares)");
      text("m-workers", m.workers.length ? m.workers.map(function (w) { return w || "(no name)"; }).join(", ") : "none right now");
      text("m-last", when(m.last_share));
      text("m-balance", m.balance + " QPAY");
      text("m-paid", m.paid + " QPAY");
      var list = $("m-payouts"); list.textContent = "";
      if (!m.payouts.length) list.textContent = "none yet";
      m.payouts.forEach(function (p) {
        var line = document.createElement("div");
        line.textContent = when(p.time) + "  " + p.amount + " QPAY  " + p.txid;
        list.appendChild(line);
      });
      status.textContent = ""; panel.hidden = false;
      try { localStorage.setItem("qpay-pool-address", address); } catch (e) { /* private window */ }
    }).catch(function () { panel.hidden = true; status.textContent = "The pool did not answer. Try again in a moment."; });
  }

  $("miner-form").addEventListener("submit", function (ev) {
    ev.preventDefault();
    lookUp($("miner-address").value.trim());
  });
  try {
    var saved = localStorage.getItem("qpay-pool-address");
    if (saved) $("miner-address").value = saved;
  } catch (e) { /* private window */ }

  refresh();
  setInterval(refresh, 15000);
})();
