#!/usr/bin/env python3
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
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
        with redirect_stderr(io.StringIO()) as err:  # the saved README is older than the translations
            page = site.build(data("README.md"), data("readme.html"), release, notes, self.out, REPO)
        for line in err.getvalue().splitlines():
            if "show them in English" not in line:
                print(line, file=sys.stderr)
        return page


class Languages(Build):
    """The page in the other languages: site/i18n/<folder>.json and <folder>.html."""
    MAIN = "https://pkg-manager.pages.dev/"  # the main site, which every page names as its canonical

    def setUp(self):
        super().setUp()
        self.release = site.load_release(os.path.join(DATA, "release.json"))
        # The saved README is older than the translations: build them as if they were made from it.
        with mock.patch.object(site, "readme_source", return_value=self.source()):
            self.english = self.build(self.release, data("notes.html"))

    @staticmethod
    def source():
        with open(os.path.join(site.I18N_DIR, "de.html"), encoding="utf-8") as f:
            return re.search(r"source (\w+)", f.read()).group(1)

    def page(self, folder):
        with open(os.path.join(self.out, folder, "index.html"), encoding="utf-8") as f:
            return f.read()

    def test_every_language_has_its_page(self):
        english = site.english_texts(site.readme_description(data("README.md")))
        for folder, hreflang, name in site.LANGUAGES[1:]:
            page, texts = self.page(folder), site.load_texts(folder, english)
            self.assertIn(f'<html lang="{hreflang}">', page, folder)
            self.assertIn(f"<title>{site.esc(texts['page_title'])}</title>", page, folder)
            self.assertIn(f'<link rel="canonical" href="{self.MAIN}{folder}/">', page)
            self.assertIn(f'<meta property="og:url" content="{self.MAIN}{folder}/">', page)
            self.assertNotEqual(texts["page_title"], english["page_title"], folder)
            self.assertNotIn("${", page, folder)
            self.assertNotRegex(page, r"\{[a-z_]+\}", folder)
            self.assertIn(f'aria-current="true">{name}</a>', page, folder)
            self.assertNotIn('<section class="readme" lang="en">', page, folder)
            self.assertEqual(page.count("<div"), page.count("</div>"), folder)
            schema = json.loads(re.search(r'<script type="application/ld\+json">(.*?)</script>', page, re.S).group(1))
            self.assertEqual(schema["inLanguage"], hreflang)
            self.assertEqual(schema["url"], f"{self.MAIN}{folder}/")
            self.assertEqual(schema["description"], texts["description"])

    def test_the_translations_are_of_this_readme(self):
        with open(os.path.join(site.ROOT, "README.md"), encoding="utf-8") as f:
            readme = f.read()
        with redirect_stdout(io.StringIO()) as out:
            self.assertEqual(site.check_languages(readme), 0, out.getvalue())

    def test_a_language_page_finds_the_sites_files(self):
        page = self.page("de")
        self.assertIn('<link rel="stylesheet" href="../style.css">', page)
        self.assertIn('<script src="../lightbox.js" defer></script>', page)
        self.assertIn('src="../img/ICON0.PNG"', page)
        self.assertIn('<a href=".././" lang="en" hreflang="en">English</a>', page)
        self.assertIn('<a href="../fr/" lang="fr" hreflang="fr">Français</a>', page)
        self.assertIn(' href="#video"', page)                         # links inside the page stay
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/releases"', page)
        for url in re.findall(r'\b(?:src|href)="(\.\./[^"#]*)"', page):  # and every file is there
            self.assertTrue(os.path.exists(os.path.normpath(os.path.join(self.out, "de", url))), url)
        with open(os.path.join(self.out, "lightbox.js"), encoding="utf-8") as f:
            self.assertIn('a[href^="../img/"]', f.read())             # its pictures open in the viewer too

    def test_the_language_menu_and_the_script_for_the_browsers_language(self):
        for page, prefix in ((self.english, ""), (self.page("ja"), "../")):
            head = page[:page.index("</head>")]
            self.assertIn(f'<script src="{prefix}lang.js"></script>', head)   # not deferred: it runs before the page shows
            self.assertLess(head.rindex('rel="alternate"'), head.index("lang.js"))  # and reads the versions above it
            menu = page[page.index('<details class="lang-menu">'):page.index("</details>")]
            self.assertLess(page.index('<details class="lang-menu">'), page.index("<h1>"))
            self.assertEqual(len(re.findall(r'<a href="[^"]+" lang="[^"]+" hreflang="[^"]+"', menu)), len(site.LANGUAGES))
        self.assertIn("<span>日本語</span>", self.page("ja"))
        self.assertIn('hreflang="ja" aria-current="true">日本語</a>', self.page("ja"))
        self.assertTrue(os.path.exists(os.path.join(self.out, "lang.js")))

    @unittest.skipUnless(shutil.which("node"), "node is not installed")  # a node script; CI's runners have node
    def test_where_the_english_page_sends_a_browser(self):
        result = subprocess.run(["node", "--test", os.path.join(HERE, "testdata", "site", "lang.test.js")],
                                capture_output=True, text=True, encoding="utf-8", timeout=60,
                                env={**os.environ, "LANG_JS": os.path.join(site.TEMPLATE_DIR, "lang.js")})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_every_page_names_the_others(self):
        for page in (self.english, self.page("ja")):
            links = re.findall(r'<link rel="alternate" hreflang="([^"]+)" href="([^"]+)">', page)
            self.assertEqual(len(links), len(site.LANGUAGES) + 1)
            self.assertIn(("x-default", self.MAIN), links)
            self.assertIn(("zh-Hant", self.MAIN + "zh-hant/"), links)
        self.assertIn(f'<link rel="canonical" href="{self.MAIN}">', self.english)
        self.assertIn('<a href="de/" lang="de" hreflang="de">Deutsch</a>', self.english)
        self.assertIn('<a href="./" lang="en" hreflang="en" aria-current="true">English</a>', self.english)

    def test_the_notes_stay_english_and_say_so(self):
        self.assertIn('<div class="markdown-body" lang="en">', self.page("es"))
        self.assertNotIn('<div class="markdown-body" lang="en">', self.english)

    def test_sections_of_an_older_readme_are_shown_in_english(self):
        with redirect_stderr(io.StringIO()) as err:
            site.build(data("README.md"), data("readme.html"), self.release, data("notes.html"), self.out, REPO)
        self.assertIn("show them in English", err.getvalue())
        page = self.page("fr")
        self.assertIn('<section class="readme" lang="en">', page)
        self.assertIn('<html lang="fr">', page)

    def test_a_translation_keeps_the_names_and_tags(self):
        english = site.english_texts("d")
        broken = json.loads(json.dumps(english))
        broken["ui"]["new_in"] = "New"
        problems = []
        site.same_shape(english, broken, "", problems)
        self.assertEqual(problems, ["ui.new_in: its {names} or tags differ from the English ones"])

    def test_dates(self):
        with mock.patch.object(site, "_t", {"months": [f"m{i}" for i in range(1, 13)], "date": "{year}/{month}/{day}"}):
            self.assertEqual(site.local_date("2027-01-05T10:00:00Z"), "2027/m1/5")
            self.assertEqual(site.local_date(""), "")


class Release(Build):
    def setUp(self):
        super().setUp()
        self.release = site.load_release(os.path.join(DATA, "release.json"))
        self.page = self.build(self.release, data("notes.html"))

    def test_files(self):
        for name in ("index.html", "sitemap.xml", "style.css", "video.js", "lightbox.js", ".nojekyll", "img/ICON0.PNG",
                     "indexnow-key.txt", "de/index.html", "pt-br/index.html", "zh-hant/index.html",
                     "img/video-poster.jpg",
                     "img/homebrew-catalog.png", "img/homebrew-update.png", "img/homebrew-categories.png",
                     "img/downloads-install-all.png", "img/theme-ember.png", "img/settings.png",
                     "img/store-grid.png", "img/game-details.png", "img/downloads.png"):
            self.assertTrue(os.path.isfile(os.path.join(self.out, name)), name)
        total = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(self.out) for f in fs)
        self.assertLess(total, 2_500_000)  # 19 languages of the page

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
        self.assertEqual(video.count('href="https://youtu.be/m9YGpDkvAw0"'), 2)
        self.assertIn('src="img/video-poster.jpg"', video)
        self.assertIn('data-embed="https://www.youtube-nocookie.com/embed/m9YGpDkvAw0"', video)
        self.assertIn(f'data-title="{site.VIDEO_TITLE}"', video)
        self.assertIn('<script src="video.js" defer></script>', video)
        self.assertNotIn("<iframe", self.page)

    def test_video_schema(self):
        blocks = re.findall(r'<script type="application/ld\+json">(.*?)</script>', self.page, re.S)
        self.assertEqual(len(blocks), 2)  # the app, in the head, then the video
        schema = json.loads(blocks[1])
        self.assertEqual(schema["@type"], "VideoObject")
        self.assertEqual(schema["name"], site.VIDEO_TITLE)
        self.assertEqual(schema["thumbnailUrl"],
                         "https://hunterbowten.github.io/ps3-pkg-manager/img/video-poster.jpg")
        self.assertEqual(schema["embedUrl"], "https://www.youtube-nocookie.com/embed/m9YGpDkvAw0")
        self.assertRegex(schema["uploadDate"], r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d[+-]\d\d:\d\d$")
        self.assertRegex(schema["duration"], r"^PT(\d+M)?\d+S$")

    def test_the_app_for_search_engines(self):
        head = self.page[:self.page.index("</head>")]
        schema = json.loads(re.search(r'<script type="application/ld\+json">(.*?)</script>', head, re.S).group(1))
        info = site.release_info(self.release)
        self.assertEqual(schema["@type"], "SoftwareApplication")
        self.assertEqual(schema["name"], "PKG Manager for PS3")
        self.assertEqual(schema["url"], "https://pkg-manager.pages.dev/")
        self.assertEqual(schema["softwareVersion"], info["version"])
        self.assertEqual(schema["datePublished"], self.release["published_at"])
        self.assertEqual(schema["downloadUrl"], info["asset_url"])
        self.assertEqual(schema["offers"]["price"], "0")
        self.assertEqual(schema["sameAs"], ["https://github.com/HunterBowTen/ps3-pkg-manager"])
        self.assertTrue(schema["description"].startswith("A package manager for the PlayStation 3:"))

    def test_the_indexnow_key(self):
        # The engines accept 8 to 128 characters of a-z, A-Z, 0-9 and "-", and the file holds only the key.
        with open(os.path.join(self.out, "indexnow-key.txt"), encoding="utf-8") as f:
            self.assertRegex(f.read(), r"\A[A-Za-z0-9-]{8,128}\n?\Z")

    def test_page_without_a_video(self):
        with mock.patch.object(site, "VIDEO_ID", ""):
            page = self.build(self.release, data("notes.html"))
        self.assertNotIn('id="video"', page)
        self.assertNotIn('href="#video"', page)
        self.assertNotIn("video.js", page)
        self.assertNotIn("VideoObject", page)
        self.assertIn('id="download"', page)

    def test_head(self):
        self.assertIn("<title>PKG Manager for PS3: homebrew package manager and PKG installer</title>", self.page)
        self.assertIn("<h1>PKG Manager for PS3</h1>", self.page)
        self.assertIn('<a class="badge" href="#new"><span>New</span> Version 2.0: Homebrew edition</a>', self.page)
        self.assertIn('<meta name="google-site-verification" content="', self.page)
        self.assertIn('<meta name="msvalidate.01" content="', self.page)
        self.assertIn('<meta name="description" content="A package manager for the PlayStation 3:', self.page)
        self.assertIn('<meta property="og:image" content="https://hunterbowten.github.io/ps3-pkg-manager/'
                      'img/homebrew-catalog.png">', self.page)

    def test_paths(self):
        self.assertNotIn('src="docs/', self.page)
        self.assertNotIn('src="assets/', self.page)
        self.assertIn('href="https://github.com/HunterBowTen/ps3-pkg-manager/blob/main/docs/DEVELOPMENT.md'
                      '#making-your-own-lists"', self.page)
        for url in re.findall(r'(?:href|src)="([^"]*)"', self.page):
            if url == "./" or url.rstrip("/") in [folder for folder, *_ in site.LANGUAGES]:
                continue  # the page in another language
            self.assertTrue(url.startswith(("#", "https://", "img/", "style.css", "video.js", "lightbox.js", "lang.js")), url)

    def test_no_third_party_requests(self):
        for tag in re.findall(r"<(?:img|link|script|iframe|source)\b[^>]*>", self.page):
            if 'rel="canonical"' in tag or 'rel="alternate"' in tag:
                continue
            self.assertNotRegex(tag, r'(?:src|href)="(?:https?:)?//', tag)
        self.assertEqual(re.findall(r"<script\b[^>]*>", self.page),
                         ['<script src="lang.js">', '<script src="lightbox.js" defer>', '<script type="application/ld+json">',
                          '<script type="application/ld+json">', '<script src="video.js" defer>'])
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
        schema = json.loads(re.search(r'<script type="application/ld\+json">(.*?)</script>', page, re.S).group(1))
        self.assertEqual(schema["@type"], "SoftwareApplication")
        for key in ("softwareVersion", "datePublished", "downloadUrl"):
            self.assertNotIn(key, schema)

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
        text = site.sitemap(url, {"published_at": "2026-12-03T05:55:29Z"})
        self.assertIn(f"<url><loc>{url}</loc><lastmod>2026-12-03</lastmod>", text)
        self.assertEqual(text.count("<loc>"), len(site.LANGUAGES))
        self.assertIn(f"<loc>{url}pt-br/</loc>", text)
        self.assertNotIn("hreflang", text)  # the languages are paired on the main site
        self.assertIn(f"<url><loc>{url}</loc></url>", site.sitemap(url, None))

    def test_sizes(self):
        self.assertEqual(site.human_size(512), "512 bytes")
        self.assertEqual(site.human_size(10537904), "10.5 MB")
        self.assertEqual(site.human_size(1_500_000_000), "1.5 GB")


if __name__ == "__main__":
    unittest.main()
