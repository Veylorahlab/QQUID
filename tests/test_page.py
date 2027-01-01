"""Tests of the website page maker on a small copy of the site's layout."""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(os.path.dirname(HERE), "make-hashrate-page.py")

PAGE = '''<!doctype html>
<html lang="en-GB">
<head>
  <meta charset="utf-8">
  <title>%(title)s</title>
  <meta name="description" content="About %(title)s.">
  <meta property="og:title" content="%(title)s">
  <meta property="og:url" content="https://quidpay.org/%(file)s">
  <link rel="canonical" href="https://quidpay.org/%(file)s">
  <link rel="stylesheet" href="style.css?v=1">
  <script src="js/common.js?v=1" defer></script>
%(extra)s</head>
<body data-live-page="1">
  <header class="site-header">
    <div class="wrap">
      <nav class="nav" id="nav" aria-label="Main">
        <a href="index.html"%(home)s>Home</a>
        <a href="explorer.html"%(explorer)s>Explorer</a>
        <a href="mining.html">Mining guide</a>
        <a class="nav-cta" href="mining.html">Start mining</a>
      </nav>
    </div>
  </header>
  <main id="main">
    <section><h1>%(title)s</h1></section>
  </main>
  <footer>
    <div class="wrap"><a href="explorer.html">Block explorer</a></div>
  </footer>
</body>
</html>
'''


class PageMaker(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = os.path.join(self.tmp.name, "public")
        os.makedirs(os.path.join(self.root, "js"))
        cur = ' aria-current="page"'
        self.write("index.html", PAGE % {"title": "Quidpay", "file": "", "home": cur, "explorer": "",
                                          "extra": '  <script src="js/home.js?v=1" defer></script>\n'})
        self.write("explorer.html", PAGE % {"title": "Explorer", "file": "explorer.html", "home": "", "explorer": cur, "extra": ""})
        self.write("plain.html", "<!doctype html><html><body><p>No menu here.</p></body></html>\n")
        self.write("other-menu.html", '<html><body><nav><a href="a.html">A</a><a href="b.html">B</a></nav></body></html>\n')
        self.write("sitemap.xml", '<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
                   '  <url><loc>https://quidpay.org/</loc></url>\n  <url><loc>https://quidpay.org/explorer.html</loc></url>\n</urlset>\n')

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text):
        with open(os.path.join(self.root, name), "w", encoding="utf-8") as f:
            f.write(text)

    def read(self, name):
        with open(os.path.join(self.root, name), encoding="utf-8") as f:
            return f.read()

    def make(self, *args):
        env = dict(os.environ, QPAY_WEBROOT=self.root)
        return subprocess.run([sys.executable, "-I", SCRIPT, *args], env=env, capture_output=True, text=True)

    def test_check_changes_nothing(self):
        before = sorted(os.listdir(self.root))
        r = self.make("--check")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("CHECK OK", r.stdout)
        self.assertEqual(sorted(os.listdir(self.root)), before)

    def test_page_links_backups_and_second_run(self):
        index_before = self.read("index.html")
        r = self.make()
        self.assertEqual(r.returncode, 0, r.stderr)
        page = self.read("hashrate.html")
        # The site allows no inline style or script: the page has none.
        self.assertNotIn("<style", page)
        self.assertNotIn(" style=", page)
        self.assertEqual(re.findall(r"<script(?![^>]*\bsrc=)", page), [])
        self.assertNotIn("onclick", page)
        # Its own files are linked, the home page's script is not, the shared one is.
        self.assertIn('<link rel="stylesheet" href="hashrate.css?v=1">', page)
        self.assertIn('<script src="js/hashrate.js?v=1" defer></script>', page)
        self.assertNotIn("home.js", page)
        self.assertIn("js/common.js", page)
        self.assertTrue(os.path.isfile(os.path.join(self.root, "hashrate.css")))
        self.assertTrue(os.path.isfile(os.path.join(self.root, "js", "hashrate.js")))
        self.assertTrue(os.path.isdir(os.path.join(self.root, "hashrate-data")))
        # Head and menu are the site's, pointed at this page.
        self.assertIn("<title>Hashrate | Quidpay</title>", page)
        self.assertIn('<link rel="canonical" href="https://quidpay.org/hashrate.html">', page)
        self.assertIn('<meta property="og:url" content="https://quidpay.org/hashrate.html">', page)
        self.assertEqual(page.count('aria-current="page"'), 1)
        self.assertIn('<a href="hashrate.html" aria-current="page">Hashrate</a>', page)
        self.assertIn("<footer>", page)
        self.assertEqual(page.count("<main"), 1)
        for element in ("hr-net", "hr-height", "hr-miners", "hr-top", "hr-updated", "hr-warn", "hr-limit", "hr-reorgs",
                        "hr-a-title", "hr-a-sub", "hr-a-bar", "hr-a-rows", "hr-b-block", "hr-b-title", "hr-b-sub", "hr-b-bar", "hr-b-rows"):
            self.assertEqual(page.count(f'id="{element}"'), 1, element)
        # Every id the script asks for is on the page.
        with open(os.path.join(os.path.dirname(HERE), "web", "hashrate.js"), encoding="utf-8") as f:
            js = f.read()
        for wanted in set(re.findall(r"\$\('(hr-[a-z-]+)'\)", js)):
            self.assertIn(f'id="{wanted}"', page, wanted)
        for suffix in set(re.findall(r"prefix \+ '(-[a-z]+)'", js)):
            for prefix in ("hr-a", "hr-b"):
                self.assertIn(f'id="{prefix}{suffix}"', page)
        # The other pages get the link once, before the button; pages without
        # the site's menu are left alone.
        for name in ("index.html", "explorer.html"):
            text = self.read(name)
            self.assertEqual(text.count("hashrate.html"), 1, name)
            self.assertRegex(text, r'<a href="hashrate.html">Hashrate</a>\n\s+<a class="nav-cta"')
            self.assertTrue(os.path.isfile(os.path.join(self.root, name + ".before-hashrate-page")))
        self.assertEqual(self.read("index.html.before-hashrate-page"), index_before)
        self.assertNotIn("hashrate", self.read("plain.html"))
        self.assertNotIn("hashrate", self.read("other-menu.html"))
        self.assertFalse(os.path.exists(os.path.join(self.root, "plain.html.before-hashrate-page")))
        self.assertIn("<url><loc>https://quidpay.org/hashrate.html</loc></url>\n</urlset>", self.read("sitemap.xml"))
        self.assertIn("sudo cp -p", r.stdout)
        # A second run changes nothing and keeps the first backups.
        snapshot = {n: self.read(n) for n in os.listdir(self.root) if os.path.isfile(os.path.join(self.root, n))}
        r = self.make()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("nothing to do", r.stdout)
        self.assertEqual({n: self.read(n) for n in snapshot}, snapshot)
        self.assertEqual(self.read("index.html.before-hashrate-page"), index_before)
        # If the site is put up again without the page, a run puts it back.
        shutil.copy(os.path.join(self.root, "index.html.before-hashrate-page"), os.path.join(self.root, "index.html"))
        os.remove(os.path.join(self.root, "hashrate.html"))
        r = self.make()
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.read("index.html").count("hashrate.html"), 1)
        self.assertEqual(self.read("hashrate.html"), page)

    def test_no_website_or_no_main_changes_nothing(self):
        os.remove(os.path.join(self.root, "index.html"))
        r = self.make()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("NOTHING CHANGED", r.stderr)
        self.write("index.html", "<html><head></head><body>no main</body></html>")
        r = self.make()
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("NOTHING CHANGED", r.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.root, "hashrate.html")))


if __name__ == "__main__":
    unittest.main()
