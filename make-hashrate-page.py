#!/usr/bin/env python3
"""QuidPay website: add /hashrate.html (who is mining) and a "Hashrate" nav link.

Check only (changes nothing):  sudo python3 make-hashrate-page.py --check
Apply:                          sudo python3 make-hashrate-page.py

The page takes its head, header, menu and footer from the site's own
index.html, so it looks like the rest of quidpay.org. The site allows no
inline styles or scripts, so the page's own are two files beside the site's:
hashrate.css and js/hashrate.js. It reads hashrate-data/hashrate.json, which
the quidpay-hashrate timer writes every 5 minutes.

Every existing file that is changed is copied first to <file>.before-hashrate-page.
"""
import glob
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("QPAY_WEBROOT", "/opt/quidpay/website/public")
CHECK = "--check" in sys.argv
PAGE = "hashrate.html"
LABEL = "Hashrate"
TAG = "hashrate-page"
TITLE = "Hashrate | Quidpay"
DESCRIPTION = "Who is mining Quidpay: each miner's share of the recent blocks, read from the chain itself and updated every 5 minutes."
DATA_DIR = "hashrate-data"
ASSET_VERSION = "1"

MAIN = '''<main id="main">
    <section class="page-hero">
      <div class="wrap">
        <span class="eyebrow">Network</span>
        <h1>Who is mining. <span class="grad">In the open.</span></h1>
        <p class="lead">Every block names the address its reward was paid to. This page counts them: each miner's share of the most recent blocks, read from the chain by this site's own node.</p>
      </div>
    </section>
    <section class="wrap pad-b">
      <div class="stats">
        <div class="stat"><span>Network hashrate</span><strong id="hr-net">…</strong><em>estimated by the node</em></div>
        <div class="stat"><span>Block height</span><strong id="hr-height">…</strong><em id="hr-updated">&nbsp;</em></div>
        <div class="stat"><span>Payout addresses</span><strong id="hr-miners">…</strong><em>in the most recent blocks</em></div>
        <div class="stat accent"><span>Largest share</span><strong id="hr-top">…</strong><em>of the most recent blocks</em></div>
      </div>
      <div class="notice hr-warn" id="hr-warn" hidden></div>

      <div class="hr-block">
        <span class="eyebrow">Right now</span>
        <h2 id="hr-a-title">Last 200 blocks</h2>
        <p class="hr-sub" id="hr-a-sub"></p>
        <div class="hr-bar" id="hr-a-bar" aria-hidden="true"></div>
        <div class="table-card">
          <div class="table-scroll">
            <table>
              <thead><tr><th>Miner</th><th class="num">Blocks</th><th class="num">Share</th><th class="num">Hashrate, estimated</th></tr></thead>
              <tbody id="hr-a-rows"><tr><td colspan="4">Loading…</td></tr></tbody>
            </table>
          </div>
        </div>
      </div>

      <div class="hr-block" id="hr-b-block">
        <span class="eyebrow">Longer view</span>
        <h2 id="hr-b-title">Last 1,000 blocks</h2>
        <p class="hr-sub" id="hr-b-sub"></p>
        <div class="hr-bar" id="hr-b-bar" aria-hidden="true"></div>
        <div class="table-card">
          <div class="table-scroll">
            <table>
              <thead><tr><th>Miner</th><th class="num">Blocks</th><th class="num">Share</th><th class="num">Hashrate, estimated</th></tr></thead>
              <tbody id="hr-b-rows"><tr><td colspan="4">Loading…</td></tr></tbody>
            </table>
          </div>
        </div>
      </div>

      <div class="hr-note small">
        <p>A miner here is a payout address, shortened. One person can mine to several addresses, and a pool pays many people from one, so a row is not always one person. The pool run with this site is shown by name. A share above <span id="hr-limit">40%</span> is marked.</p>
        <p>Hashrate is each share of the network's estimated hashrate; over a few hundred blocks luck moves it by several percent either way.</p>
        <p id="hr-reorgs"></p>
        <p>Want to help keep Quidpay spread out? See the <a href="mining.html">mining guide</a>.</p>
      </div>
    </section>
  </main>'''


def read(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


def write_keep_owner(path, text, like=None):
    like = like or path
    st = os.stat(like) if os.path.exists(like) else None
    tmp = path + ".tmp-" + TAG
    with open(tmp, "w", encoding="utf-8") as f:
        f.write(text)
    if st:
        try:
            os.chown(tmp, st.st_uid, st.st_gid)
        except PermissionError:
            pass
        os.chmod(tmp, st.st_mode & 0o7777)
    os.replace(tmp, path)


def nav_block(s):
    return re.search(r"<nav\b[^>]*>(.*?)</nav>", s, flags=re.S | re.I)


def hrefs(block):
    return set(re.findall(r'href="([^"#]+)', block))


def add_nav_link(s, page, label, ref_hrefs):
    """Puts the link into the main menu, before the call-to-action button if
    there is one, in the style of the links already there. Returns (text, status)."""
    m = nav_block(s)
    if not m:
        return s, "no menu"
    inner = m.group(1)
    if re.search(r'href="/?%s"' % re.escape(page), inner):
        return s, "already linked"
    if ref_hrefs and len(hrefs(inner) & ref_hrefs) < 2:
        return s, "different menu (left alone)"
    links = list(re.finditer(r'([ \t]*)<a\b[^>]*href="([^"]+)"[^>]*>', inner))
    if not links:
        return s, "empty menu (left alone)"
    absolute = all(l.group(2).startswith("/") for l in links)
    link = f'<a href="{"/" if absolute else ""}{page}">{label}</a>'
    cta = next((l for l in links if re.search(r'class="[^"]*(?:cta|btn|button)', l.group(0))), None)
    multiline = "\n" in inner
    if cta:
        pos = m.start(1) + cta.start()
        piece = (cta.group(1) + link + "\n") if multiline else link
        return s[:pos] + piece + s[pos:], "menu link added"
    last = links[-1]
    end_of_last = inner.find("</a>", last.end())
    if end_of_last < 0:
        return s, "unusual menu (left alone)"
    pos = m.start(1) + end_of_last + len("</a>")
    piece = ("\n" + last.group(1) + link) if multiline else link
    return s[:pos] + piece + s[pos:], "menu link added"


def build_page(idx):
    a = idx.find("<main")
    b = idx.rfind("</main>")
    if a < 0 or b < 0 or "</head>" not in idx[:a]:
        sys.exit("NOTHING CHANGED: index.html has no <head> ... <main> ... </main> to build the page around")
    line_start = idx.rfind("\n", 0, a) + 1
    head, tail = idx[:line_start], idx[b + len("</main>"):]
    head = re.sub(r"<title>.*?</title>", f"<title>{TITLE}</title>", head, count=1, flags=re.S)
    head = re.sub(r'(<meta\s+(?:name|property)="(?:og:|twitter:)?title"\s+content=")[^"]*"', rf'\g<1>{TITLE}"', head)
    head = re.sub(r'(<meta\s+(?:name|property)="(?:og:|twitter:)?description"\s+content=")[^"]*"', rf'\g<1>{DESCRIPTION}"', head)
    for attr in (r'<link\s+rel="canonical"\s+href="', r'<meta\s+property="og:url"\s+content="'):
        head = re.sub(r'(%s)(https?://[^/"]+)[^"]*"' % attr, rf'\g<1>\g<2>/{PAGE}"', head, count=1)
    # The home page's own scripts have no business here; the shared one stays.
    head = re.sub(r'[ \t]*<script\b[^>]*\bsrc="(?!(?:/)?js/common\.js)[^"]*"[^>]*>\s*</script>\s*\n?', "", head)
    if re.search(r"<script\b(?![^>]*\bsrc=)", head) or re.search(r"<style\b", head):
        print("  note: index.html has inline script or style in its head; it is copied as it is")
    own = (f'  <link rel="stylesheet" href="hashrate.css?v={ASSET_VERSION}">\n'
           f'  <script src="js/hashrate.js?v={ASSET_VERSION}" defer></script>\n')
    head = head.replace("</head>", own + "</head>", 1)
    head = head.replace(' aria-current="page"', "")
    head, status = add_nav_link(head, PAGE, LABEL, None)
    if status not in ("menu link added", "already linked"):
        print(f"  note: the new page's own menu: {status}")
    head = re.sub(r'(<a href="/?%s")>' % re.escape(PAGE), r'\1 aria-current="page">', head, count=1)
    return head + "  " + MAIN + tail


def add_to_sitemap(text):
    if PAGE in text:
        return text
    m = re.search(r'([ \t]*)<url><loc>(https?://[^/<]+)/[^<]*</loc></url>\n', text)
    if not m or "</urlset>" not in text:
        return text
    entry = f"{m.group(1)}<url><loc>{m.group(2)}/{PAGE}</loc></url>\n"
    pos = text.rfind("</urlset>")
    return text[:pos] + entry + text[pos:]


def main():
    idx_path = os.path.join(ROOT, "index.html")
    if not os.path.isfile(idx_path):
        sys.exit(f"NOTHING CHANGED: {idx_path} not found (set QPAY_WEBROOT)")
    for asset in ("web/hashrate.css", "web/hashrate.js"):
        if not os.path.isfile(os.path.join(HERE, asset)):
            sys.exit(f"NOTHING CHANGED: {asset} is missing beside this script")
    idx = read(idx_path)
    m = nav_block(idx)
    ref = hrefs(m.group(1)) if m else set()

    plan = []          # (path, new text, what)
    page_path = os.path.join(ROOT, PAGE)
    html = build_page(idx)
    if not os.path.exists(page_path) or read(page_path) != html:
        plan.append((page_path, html, ("replace " if os.path.exists(page_path) else "create ") + PAGE))
    for src, dst in (("web/hashrate.css", "hashrate.css"), ("web/hashrate.js", os.path.join("js", "hashrate.js"))):
        text, target = read(os.path.join(HERE, src)), os.path.join(ROOT, dst)
        if not os.path.exists(target) or read(target) != text:
            plan.append((target, text, ("replace " if os.path.exists(target) else "create ") + dst))
    for p in sorted(glob.glob(os.path.join(ROOT, "*.html"))):
        if os.path.basename(p) == PAGE:
            continue
        s = read(p)
        new, status = add_nav_link(s, PAGE, LABEL, ref)
        print(f"  {os.path.basename(p)}: {status}")
        if new != s:
            plan.append((p, new, "add the menu link to " + os.path.basename(p)))
    sm = os.path.join(ROOT, "sitemap.xml")
    if os.path.isfile(sm):
        s = read(sm)
        new = add_to_sitemap(s)
        if new != s:
            plan.append((sm, new, "add the page to sitemap.xml"))
    data_dir = os.path.join(ROOT, DATA_DIR)
    if not os.path.isdir(data_dir):
        print(f"  will create the folder {DATA_DIR}/ for the figures")
    for path, _, what in plan:
        print(f"  will {what}")
    if not plan and os.path.isdir(data_dir):
        print("  nothing to do: the page and the menu links are in place")
    if CHECK:
        print("CHECK OK. Run again without --check to apply.")
        return

    undo = []
    for path, text, _ in plan:
        if os.path.exists(path):
            bak = path + ".before-" + TAG
            if not os.path.exists(bak):
                shutil.copy2(path, bak)
                st = os.stat(path)
                try:
                    os.chown(bak, st.st_uid, st.st_gid)
                except PermissionError:
                    pass
            undo.append(f"sudo cp -p {bak} {path}")
        else:
            undo.append(f"sudo rm {path}")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        write_keep_owner(path, text, like=path if os.path.exists(path) else idx_path)
    if not os.path.isdir(data_dir):
        os.makedirs(data_dir, mode=0o755)
    print("DONE.")
    if undo:
        print("To undo:")
        for u in undo:
            print("  " + u)


if __name__ == "__main__":
    main()
