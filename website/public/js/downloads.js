// Download table on the home page.
//
// The release packages and their SHA256SUMS file are served by this website
// from downloads/<version>/. The table is built from that SHA256SUMS file, so
// the page switches itself on when the files are copied to the server and
// the checksums are never typed by hand.
(function () {
  'use strict';
  var section = document.getElementById('download');
  if (!section) return;
  var version = section.getAttribute('data-version');
  var base = 'downloads/' + version + '/';
  var LABELS = [
    ['x86_64-w64-mingw32.zip', 'Windows 10 or 11 (64-bit)'],
    ['arm64-apple-darwin.tar.gz', 'Mac with Apple chip (M1 or newer)'],
    ['x86_64-apple-darwin.tar.gz', 'Mac with Intel chip'],
    ['x86_64-pc-linux-gnu.tar.gz', 'Linux (64-bit Intel or AMD)'],
    ['aarch64-linux-gnu.tar.gz', 'Linux (64-bit ARM)'],
  ];
  function cell(text, cls) {
    var td = document.createElement('td');
    if (cls) td.className = cls;
    td.textContent = text;
    return td;
  }
  fetch(base + 'SHA256SUMS', { cache: 'no-store' }).then(function (r) {
    if (!r.ok) throw new Error('not published');
    return r.text();
  }).then(function (text) {
    var sums = {};
    text.split('\n').forEach(function (line) {
      var m = line.trim().match(/^([0-9a-f]{64})\s+\*?(quidpay-[0-9A-Za-z._-]+)$/);
      if (m) sums[m[2]] = m[1];
    });
    var rows = document.getElementById('dl-rows');
    LABELS.forEach(function (l) {
      var name = 'quidpay-' + version + '-' + l[0];
      if (!sums[name]) return;
      var tr = document.createElement('tr');
      tr.appendChild(cell(l[1]));
      var td = document.createElement('td');
      var a = document.createElement('a');
      a.href = base + name;
      a.textContent = name;
      td.appendChild(a);
      tr.appendChild(td);
      tr.appendChild(cell(sums[name], 'hash sum'));
      rows.appendChild(tr);
    });
    if (!rows.children.length) return;
    document.getElementById('dl-wait').hidden = true;
    document.getElementById('dl-card').hidden = false;
    document.getElementById('dl-note').hidden = false;
  }).catch(function () { /* not published yet: keep the notice */ });
})();
