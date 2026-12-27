#!/usr/bin/env python3
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from contextlib import redirect_stdout, redirect_stderr
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("pages_site", os.path.join(HERE, "site.py"))
site = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(site)

DATA = os.path.join(HERE, "testdata", "site")
REPO = "HunterBowTen/ps3-pkg-manager"


def data(name):
    with open(os.path.join(DATA, name), encoding="utf-8") as f:
        return f.read()


class Build(unittest.TestCase):

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.out = os.path.join(self.tmp.name, "site")

    def tearDown(self):
        self.tmp.cleanup()

    def build(self, release, notes=""):
        return site.build(data("README.md"), data("readme.html"), release, notes, self.out, REPO)


class Release(Build):
    def setUp(self):
        super().setUp()
        self.release = site.load_release(os.path.join(DATA, "release.json"))
        self.page = self.build(self.release, data("notes.html"))

    def test_files(self):
        for name in ("index.html", "sitemap.xml", "style.css", "video.js", "lightbox.js", ".nojekyll", "img/ICON0.PNG",
                     "img/video-poster.jpg",
                     "img/homebrew-catalog.png", "img/homebrew-update.png", "img/homebrew-categories.png",
                     "img/downloads-install-all.png", "img/theme-ember.png", "img/settings.png",
                     "img/store-grid.png", "img/game-details.png", "img/downloads.png"):
            self.assertTrue(os.path.isfile(os.path.join(self.out, name)), name)
        total = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(self.out) for f in fs)
        self.assertLess(total, 1_500_000)

    def test_download_button(self):
        self.assertIn('<a class="button" href="https://github.com/HunterBowTen/ps3-pkg-manager/releases/download/'
                      'v0.1.1/PKGManager-0.1.1.pkg">Download PKGManager-0.1.1.pkg</a>', self.page)
        self.assertIn("<dd>0.1.1</dd>", self.page)
        self.assertIn("<dd>3 December 2026</dd>", self.page)
        self.assertIn("<dd>10.5 MB</dd>", self.page)
        self.assertIn("c916b53ec948e8f46a897ceb653020836a06bda3b7f8e1c77c513f13acda98ae", self.page)
        self.assertIn("Runs on a PS3 with HEN or CFW, and in the RPCS3 emulator.", self.page)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/releases/tag/nightly"', self.page)

    def test_whats_new_without_install(self):
        news = self.page[self.page.index('id="whats-new"'):self.page.index('id="screenshots"')]
        self.assertIn("<h2>What's new in v0.1.1</h2>", news)
        self.assertIn("<summary>Every change in this version</summary>", news)
        self.assertIn(">Misc</h3>", news)
        self.assertIn("nightly pre-release", news)
        self.assertNotIn(">Install</h3>", news)
        self.assertNotIn("RPCS3", news)

    def test_order(self):
        marks = ['class="hero"', 'id="new"', 'id="video"', 'id="download"', 'id="whats-new"', 'id="screenshots"',
                 'id="install"', 'id="features"', 'id="add-your-lists"', "<footer>"]
        positions = [self.page.index(m) for m in marks]
        self.assertEqual(positions, sorted(positions))

    def test_video_plays_in_the_page_after_a_click(self):
        video = self.page[self.page.index('id="video"'):self.page.index('id="whats-new"')]
        self.assertEqual(video.count('href="https://youtu.be/VIXc48DAbrs"'), 2)
        self.assertIn('src="img/video-poster.jpg"', video)
        self.assertIn('data-embed="https://www.youtube-nocookie.com/embed/VIXc48DAbrs"', video)
        self.assertIn(f'data-title="{site.VIDEO_TITLE}"', video)
        self.assertIn('<script src="video.js" defer></script>', video)
        self.assertNotIn("<iframe", self.page)

    def test_video_schema(self):
        blocks = re.findall(r'<script type="application/ld\+json">(.*?)</script>', self.page, re.S)
        self.assertEqual(len(blocks), 1)
        schema = json.loads(blocks[0])
        self.assertEqual(schema["@type"], "VideoObject")
        self.assertEqual(schema["name"], site.VIDEO_TITLE)
        self.assertEqual(schema["thumbnailUrl"],
                         "https://hunterbowten.github.io/ps3-pkg-manager/img/video-poster.jpg")
        self.assertEqual(schema["embedUrl"], "https://www.youtube-nocookie.com/embed/VIXc48DAbrs")
        self.assertRegex(schema["uploadDate"], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d[+-]\d\d:\d\d$")
        self.assertRegex(schema["duration"], r"^PT(\d+M)?\d+S$")

    def test_page_without_a_video(self):
        with mock.patch.object(site, "VIDEO_ID", ""):
            page = self.build(self.release, data("notes.html"))
        self.assertNotIn('id="video"', page)
        self.assertNotIn('href="#video"', page)
        self.assertNotIn("video.js", page)
        self.assertNotIn("application/ld+json", page)
        self.assertIn('id="download"', page)

    def test_head(self):
        self.assertIn("<title>PKG Manager for PS3: homebrew package manager and PKG installer</title>", self.page)
        self.assertIn("<h1>PKG Manager for PS3</h1>", self.page)
        self.assertIn('<a class="badge" href="#new"><span>New</span> Version 2.0: Homebrew edition</a>', self.page)
        self.assertIn('<meta name="google-site-verification" content="', self.page)
        self.assertIn('<meta name="description" content="A package manager for the PlayStation 3:', self.page)
        self.assertIn('<meta property="og:image" content="https://hunterbowten.github.io/ps3-pkg-manager/'
                      'img/homebrew-catalog.png">', self.page)

    def test_paths(self):
        self.assertNotIn('src="docs/', self.page)
        self.assertNotIn('src="assets/', self.page)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/blob/main/docs/DEVELOPMENT.md'
                      '#making-your-own-lists"', self.page)
        for url in re.findall(r'(?:href|src)="([^"]*)"', self.page):
            self.assertTrue(url.startswith(("#", "https://", "img/", "style.css", "video.js", "lightbox.js")), url)

    def test_no_third_party_requests(self):
        for tag in re.findall(r"<(?:img|link|script|iframe|source)\b[^>]*>", self.page):
            if 'rel="canonical"' in tag:
                continue
            self.assertNotRegex(tag, r'(?:src|href)="(?:https?:)?//', tag)
        self.assertEqual(re.findall(r"<script\b[^>]*>", self.page),
                         ['<script src="lightbox.js" defer>', '<script type="application/ld+json">', '<script src="video.js" defer>'])
        self.assertNotIn("camo.githubusercontent", self.page)
        self.assertNotIn("@import", data_css())

    def test_screenshots(self):
        shots = self.page[self.page.index('id="screenshots"'):self.page.index('id="features"')]
        self.assertEqual(len(re.findall(r"<img\b", shots)), len(site.SCREENSHOTS))
        self.assertIn('alt="Sort &amp; filter: one Sort by list, and filters for region, genre, score and install '
                      'status"', shots)
        for tag in re.findall(r"<img\b[^>]*>", shots):
            self.assertIn('width="1280"', tag)
            self.assertIn('height="720"', tag)
            self.assertIn('loading="lazy"', tag)
        self.assertEqual(self.page.count('src="img/settings.png"'), 1)

    def test_hero(self):
        hero = self.page[self.page.index('class="hero"'):self.page.index('id="new"')]
        self.assertIn('<a class="button" href="https://github.com/HunterBowTen/ps3-pkg-manager/releases/download/'
                      'v0.1.1/PKGManager-0.1.1.pkg">Download 0.1.1</a>', hero)
        self.assertIn('<a class="button ghost" href="#video">Watch the tour</a>', hero)
        self.assertIn('src="img/homebrew-catalog.png"', hero)
        self.assertNotIn("loading=", hero)

    def test_highlights(self):
        new = self.page[self.page.index('id="new"'):self.page.index('id="video"')]
        self.assertIn("<h2>New in 2.0: Homebrew edition</h2>", new)
        self.assertEqual(new.count('<article class="feature">'), len(site.HIGHLIGHTS))
        self.assertEqual(new.count("<li><strong>"), len(site.MORE_NEW))
        self.assertIn('<a href="#whats-new">Every change in this release</a>', new)
        for path, *_ in site.HIGHLIGHTS:
            self.assertTrue(os.path.isfile(os.path.join(site.ROOT, path)), path)
            self.assertIn(f'src="img/{os.path.basename(path)}"', new)

    def test_anchors(self):
        self.assertIn('<h2 id="install" dir="auto">Install</h2>', self.page)
        self.assertIn('id="three-ways-to-add-a-list"', self.page)
        self.assertEqual(len(re.findall(r'\bid="install"', self.page)), 1)


class Lightbox(Build):
    def test_every_screenshot_keeps_its_link_and_description(self):
        page = self.build(None)
        links = re.findall(r'<a\b[^>]*href="(img/[^"]+)"[^>]*><img src="([^"]+)" alt="([^"]+)"', page)
        self.assertEqual(len(links), 1 + len(site.HIGHLIGHTS) + len(site.SCREENSHOTS))
        for target, source, _ in links:
            self.assertEqual(target, source)

    @unittest.skipUnless(shutil.which("node"), "node is not installed")
    def test_interaction(self):
        result = subprocess.run(["node", "--test", os.path.join(HERE, "testdata", "site", "lightbox.test.js")],
                                capture_output=True, text=True, encoding="utf-8", timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


def data_css():
    with open(os.path.join(site.TEMPLATE_DIR, "style.css"), encoding="utf-8") as f:
        return f.read()


class NoRelease(Build):
    def test_missing_file(self):
        self.assertIsNone(site.load_release(os.path.join(self.tmp.name, "nothing.json")))

    def test_404_body_and_empty(self):
        path = os.path.join(self.tmp.name, "release.json")
        for body in ('{"message": "Not Found", "documentation_url": "https://docs.github.com", "status": "404"}',
                     "{}", ""):
            with open(path, "w", encoding="utf-8") as f:
                f.write(body)
            self.assertIsNone(site.load_release(path), body)

    def test_page(self):
        page = self.build(None)
        self.assertIn("No release yet", page)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/releases"', page)
        self.assertNotIn('id="whats-new"', page)
        self.assertNotIn('href="#whats-new"', page)
        self.assertIn('<a class="button" href="https://github.com/HunterBowTen/ps3-pkg-manager/releases">'
                      'See the releases</a>', page)
        self.assertNotIn("/releases/download/", page)
        self.assertIn('id="features"', page)

    def test_command_line(self):
        empty = os.path.join(self.tmp.name, "release.json")
        with open(empty, "w", encoding="utf-8") as f:
            f.write("{}")
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            status = site.main(["--readme", os.path.join(DATA, "README.md"),
                                "--readme-html", os.path.join(DATA, "readme.html"),
                                "--release", empty, "--out", self.out])
        self.assertEqual(status, 0, err.getvalue())
        self.assertIn("no release yet", out.getvalue())
        with open(os.path.join(self.out, "index.html"), encoding="utf-8") as f:
            self.assertIn("No release yet", f.read())

    def test_release_without_pkg(self):
        release = json.loads(data("release.json"))
        release["assets"] = []
        page = self.build(release, data("notes.html"))
        self.assertIn('<a class="button" href="https://github.com/HunterBowTen/ps3-pkg-manager/releases/tag/v0.1.1">'
                      'Download v0.1.1</a>', page)


class Escaping(Build):
    def test_release_fields(self):
        evil = '"><script>alert(1)</script>'
        release = {
            "tag_name": "v1.0.0" + evil,
            "published_at": "2026-12-03T05:55:29Z",
            "html_url": "https://github.com/x/y/releases/tag/v1" + evil,
            "assets": [{"name": "PKGManager<b>.pkg", "size": 1234,
                        "digest": "sha256:ab<i>cd", "browser_download_url": "https://example.com/a.pkg?x=1&y=" + evil}],
        }
        page = self.build(release, "<p>notes</p>")
        self.assertNotIn("<script>", page)
        self.assertNotIn("<b>", page)
        self.assertNotIn("<i>", page)
        self.assertIn("Download PKGManager&lt;b&gt;.pkg", page)
        self.assertIn("v1.0.0&quot;&gt;&lt;script&gt;", page)
        self.assertIn("ab&lt;i&gt;cd", page)
        self.assertIn('href="https://example.com/a.pkg?x=1&amp;y=&quot;&gt;&lt;script&gt;', page)


class ReleaseName(Build):
    def test_name_moves_into_the_heading(self):
        release = json.loads(data("release.json"))
        notes = ('<div class="markdown-heading" dir="auto"><h2 class="heading-element" dir="auto">Homebrew edition'
                 '</h2><a id="user-content-homebrew-edition" class="anchor" href="#homebrew-edition"><svg></svg></a>'
                 '</div>\n' + data("notes.html"))
        page = self.build(release, notes)
        news = page[page.index('id="whats-new"'):page.index('id="screenshots"')]
        self.assertIn("<h2>What's new in v0.1.1: Homebrew edition</h2>", news)
        self.assertEqual(news.count("<h2"), 1)
        self.assertIn(">Misc</h3>", news)

    def test_without_a_name(self):
        self.assertEqual(site.release_name("<h3>Misc</h3>"), ("", "<h3>Misc</h3>"))


class Units(unittest.TestCase):
    def test_rewrite_paths(self):
        frag = ('<a href="LICENSE">l</a> <a href="docs/DETAILS.md#x">d</a> <a href="#install">i</a> '
                '<img src="docs/screenshots/downloads.png"> <img src="./assets/ps3/ICON0.PNG"> '
                '<img src="docs/other.png"> <a href="https://example.com/a">e</a> <a href="/o/r/issues">r</a>')
        out = site.rewrite_paths(frag, REPO)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/blob/main/LICENSE"', out)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/blob/main/docs/DETAILS.md#x"', out)
        self.assertIn('href="#install"', out)
        self.assertIn('src="img/downloads.png"', out)
        self.assertIn('src="img/ICON0.PNG"', out)
        self.assertIn('src="https://github.com/HunterBowTen/ps3-pkg-manager/raw/main/docs/other.png"', out)
        self.assertIn('href="https://example.com/a"', out)
        self.assertIn('href="https://github.com/o/r/issues"', out)

    def test_other_repository_images_copied(self):
        copies = set()
        out = site.rewrite_paths('<img src="assets/ps3/PIC1.PNG"><a href="assets/ps3/PIC1.PNG">x</a>', REPO, copies)
        self.assertEqual(out, '<img src="img/PIC1.PNG"><a href="img/PIC1.PNG">x</a>')
        self.assertEqual(copies, {"assets/ps3/PIC1.PNG"})

    def test_external_image_refused(self):
        with self.assertRaises(site.Error):
            site.prepare_fragment('<p><img src="https://camo.githubusercontent.com/x"></p>', REPO)

    def test_heading_ids_github_wrapper(self):
        frag = ('<div class="markdown-heading" dir="auto"><h2 class="heading-element" dir="auto">Add your lists</h2>'
                '<a id="user-content-add-your-lists" class="anchor" aria-label="Permalink" href="#add-your-lists">'
                '<svg></svg></a></div>')
        out = site.heading_ids(frag)
        self.assertNotIn("user-content-", out)
        self.assertNotIn("<svg", out)
        self.assertIn('<h2 id="add-your-lists" class="heading-element" dir="auto">Add your lists</h2>', out)

    def test_strip_section(self):
        frag = "<h3>Added</h3><ul><li>a</li></ul><h3>Install</h3><ul><li>b</li></ul><h3>Fixed</h3><p>c</p>"
        self.assertEqual(site.strip_section(frag, "Install"),
                         "<h3>Added</h3><ul><li>a</li></ul><h3>Fixed</h3><p>c</p>")
        wrapped = ('<p>x</p><div class="markdown-heading"><h3 class="heading-element">Install</h3></div>'
                   "<ul><li>b</li></ul>")
        self.assertEqual(site.strip_section(wrapped, "Install"), "<p>x</p>")
        self.assertEqual(site.strip_section("<p>only</p>", "Install"), "<p>only</p>")

    def test_published_sections_exist_in_current_readme(self):
        with open(os.path.join(site.ROOT, "README.md"), encoding="utf-8") as f:
            markdown = f.read()
        headings = re.findall(r"^## (.+)$", markdown, re.MULTILINE)
        for section in site.SECTIONS:
            self.assertEqual(headings.count(section), 1, section)
        self.assertTrue(site.readme_description(markdown))

    def test_sections_missing(self):
        with self.assertRaises(site.Error):
            site.readme_sections("<h2>Features</h2><p>x</p>")

    def test_description_and_slug(self):
        self.assertEqual(site.readme_description(data("README.md")),
                         "A package manager for the PlayStation 3: browse the content lists you add, "
                         "download PKG files and install them through the XMB.")
        self.assertEqual(site.readme_description("# Title\n\n**It installs `.pkg` files.**\n\nSecond line.\n"),
                         "It installs .pkg files.")
        self.assertEqual(site.readme_description("* **Bold:** a list item\n\nPlain line.\n"), "Plain line.")
        self.assertEqual(site.slug("What's <code>new</code> here?"), "whats-new-here")

    def test_sitemap(self):
        url = "https://hunterbowten.github.io/ps3-pkg-manager/"
        self.assertIn(f"<url><loc>{url}</loc><lastmod>2026-12-03</lastmod></url>",
                      site.sitemap(url, {"published_at": "2026-12-03T05:55:29Z"}))
        self.assertIn(f"<url><loc>{url}</loc></url>", site.sitemap(url, None))

    def test_sizes(self):
        self.assertEqual(site.human_size(512), "512 bytes")
        self.assertEqual(site.human_size(10537904), "10.5 MB")
        self.assertEqual(site.human_size(1_500_000_000), "1.5 GB")


if __name__ == "__main__":
    unittest.main()
