#!/usr/bin/env python3
import argparse
import datetime
import hashlib
import html
import json
import os
import re
import shutil
import string
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
TEMPLATE_DIR = os.path.join(ROOT, "site")
I18N_DIR = os.path.join(TEMPLATE_DIR, "i18n")
TESTDATA = os.path.join(ROOT, "tools", "testdata", "site")
REPO = os.environ.get("GITHUB_REPOSITORY") or "HunterBowTen/ps3-pkg-manager"

TITLE = "PKG Manager for PS3"
PAGE_TITLE = "PKG Manager for PS3: homebrew package manager and PKG installer"
SECTIONS = ("Install", "Features", "Add your lists")
NEW_VERSION = "2.0"
NEW_NAME = "Homebrew edition"
NEW_LEAD = ("A major update. The Homebrew tab now comes with a catalog of its own, the homebrew you have gets "
            "updates, and downloads are checked against their SHA-256 checksum when there is one.")
HERO_SHOT = ("docs/screenshots/homebrew-catalog.png",
             "PKG Manager 2.0: the Homebrew tab's Emulators, with ScummVM, Cell64, PPSSPP, pSNES and more")
HIGHLIGHTS = (
    ("docs/screenshots/theme-ember.png", "A homebrew catalog, built in",
     "The Homebrew tab starts with free homebrew apps, emulators and games, taken from their authors' own "
     "releases and refreshed every 6 hours. No list to find, no address to type.",
     "The Homebrew tab in the Ember theme: multiMAN, webMAN MOD, Apollo Save Tool, IRISMAN and Movian"),
    ("docs/screenshots/homebrew-update.png", "Updates for your homebrew",
     "Installed apps show Update available when a newer version is out. Their page shows the version you "
     "have and offers Download update.",
     "Apollo Save Tool's page: Update available, version 2.4.0 against the installed 02.10"),
    ("docs/screenshots/homebrew-categories.png", "Browse by category",
     "Utilities, media, emulators, games and more, from Sort & filter. In RPCS3, apps that need a real "
     "console are marked Real PS3.",
     "Homebrew categories: All, Utilities, Media, Emulators, Games and Other, with how many apps each has"),
    ("docs/screenshots/downloads-install-all.png", "Checked downloads, installed in one go",
     "When a list gives a SHA-256 checksum, as most of the catalog does, the download is checked against it "
     "and deleted if it does not match. START installs every finished download at once.",
     "The Downloads tab: Apollo Save Tool and ezRemote Client ready to install, with Install all on START"),
    ("docs/screenshots/settings.png", "A new look, simpler settings",
     "The tabs are a column of icons, homebrew without a cover gets an icon for its kind of app, and Settings "
     "has four sections. On the XMB, PKG Manager has a new icon, background and music preview, and you pick "
     "the icon: Gamepad box, Gear or Box.",
     "Settings in four sections: General, Content, Look & sound and System"),
)
MORE_NEW = (
    ("Sort & filter:", "one Sort by list, an Install status filter and Clear filters."),
    ("Search:", "on □, with I'm feeling lucky beside the search field."),
    ("Free space:", "on the store and title pages, in red when a title does not fit."),
    ("USB drives:", "choose the console or a USB drive with ← and →, and delete a PKG once it "
                    "is installed."),
    ("Diagnostics:", "CPU and RSX temperature, frame rate, fan speed and download speed on screen."),
    ("Title pages:", "key facts under the cover, pictures in a row, and how many critics and players rated a game."),
    ("Update check:", "PKG Manager offers its own new versions shortly after it starts."),
    ("Faster:", "reopening a tab is instant, and Japanese, Chinese and Korean text no longer stalls."),
)
SCREENSHOTS = (
    ("docs/screenshots/store-grid.png",
     "Every other tab shows the lists you add, with covers (made-up titles here)"),
    ("docs/screenshots/game-details.png",
     "A title's page: overview, publisher, release date, genre and players"),
    ("docs/screenshots/sort-filter.png",
     "Sort & filter: one Sort by list, and filters for region, genre, score and install status"),
    ("docs/screenshots/downloads.png",
     "Downloads: 4 connections per file, and a queue you can reorder"),
    ("docs/screenshots/theme-tide.png",
     "The Tide theme, one of 7"),
    ("docs/screenshots/sound.png",
     "Look & sound: theme, colours, grid size, music and sound effects"),
)
VIDEO_ID = "m9YGpDkvAw0"
VIDEO_TITLE = "PKG Manager 2.7 | The PS3 Homebrew Store, Now on Your PC (Trailer)"
VIDEO_DESCRIPTION = ("A two-minute trailer for PKG Manager 2.7, a free, open-source homebrew app for a PS3 with HEN or "
                     "CFW: browse the Homebrew catalog, download packages on a computer, copy them to a USB drive "
                     "and install them on the console.")
VIDEO_UPLOADED = "2026-12-30T18:44:26-08:00"
VIDEO_DURATION = "PT2M4S"
VIDEO_PLAY_LABEL = "Play the PKG Manager 2.7 trailer"
VIDEO_LINK_LABEL = "Watch the PKG Manager 2.7 trailer on YouTube"
VIDEO_POSTER = "site/video-poster.jpg"
ICON = "assets/ps3/ICON0.PNG"
# The site's own files. indexnow-key.txt is the IndexNow key (public by design): the pages workflow sends
# it to Bing, Yandex, Naver and Seznam with the page's address after a deploy, and they read this file to check it.
STATIC = ("style.css", "video.js", "lightbox.js", "lang.js", "indexnow-key.txt")
# What search engines and AI assistants read about the app (schema.org's SoftwareApplication).
APP_CATEGORY = "UtilitiesApplication"
APP_SYSTEM = "PlayStation 3 with HEN or custom firmware (CFW)"
APP_LICENSE_FILE = "LICENSE"
# The app's main site. This page tells search engines that the same page there is the one to show
# (canonical, hreflang, og:url, the app's url); its languages have the same folders as LANGUAGES.
MAIN_SITE = "https://pkg-manager.pages.dev/"
# The page's languages, the ones the app has: the folder on the site (English is the root), what search
# engines read (hreflang) and the language's name in itself. Every language but English has
# site/i18n/<folder>.json, the page's texts, and site/i18n/<folder>.html, the README's SECTIONS;
# docs/DEVELOPMENT.md says how to translate a text that changed.
LANGUAGES = (
    ("en", "en", "English"), ("uk", "uk", "Українська"), ("de", "de", "Deutsch"), ("fr", "fr", "Français"),
    ("es", "es", "Español"), ("it", "it", "Italiano"), ("pt-pt", "pt-PT", "Português (Portugal)"),
    ("pt-br", "pt-BR", "Português (Brasil)"), ("pl", "pl", "Polski"), ("cs", "cs", "Čeština"),
    ("nl", "nl", "Nederlands"), ("ru", "ru", "Русский"), ("ja", "ja", "日本語"), ("ko", "ko", "한국어"),
    ("zh-hans", "zh-Hans", "简体中文"), ("zh-hant", "zh-Hant", "繁體中文"), ("vi", "vi", "Tiếng Việt"),
    ("fil", "fil", "Filipino"), ("id", "id", "Bahasa Indonesia"),
)
# The page's own words, in English. A name that ends in _html holds tags; {names} are filled in.
UI = {
    "download": "Download",
    "download_named": "Download {name}",
    "no_release": "No release yet",
    "first_release_html": 'The first version will be on the <a href="{releases}">Releases page</a>.',
    "all_releases": "All releases",
    "nightly": "Test builds (nightly)",
    "needs": "Runs on a PS3 with HEN or CFW, and in the RPCS3 emulator.",
    "version": "Version",
    "released": "Released",
    "size": "Size",
    "whats_new": "What's new in {version}",
    "every_change": "Every change in this version",
    "every_change_release": "Every change in this release",
    "no_notes": "No notes for this version.",
    "release_on_github": "This release on GitHub",
    "see_releases": "See the releases",
    "watch_tour": "Watch the tour",
    "fine": "Free and open source. For a PS3 with HEN or CFW, and the RPCS3 emulator.",
    "new": "New",
    "badge": "Version {version}: {name}",
    "new_in": "New in {version}: {name}",
    "and_more": "And more",
    "video": "Video",
    "screenshots": "Screenshots",
    "languages": "Languages",
    "footer_license_html": 'Free software under the <a href="{license}">GNU GPL v3</a>. '
                           '<a href="{repo}">Source on GitHub</a>.',
    "footer_legal": "It comes with no games: its only built-in list is the free homebrew catalog. "
                    "Not affiliated with or endorsed by Sony Interactive Entertainment.",
}
MONTHS = ("January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
          "November", "December")
DATE = "{day} {month} {year}"
COPIED = ((ICON, VIDEO_POSTER, HERO_SHOT[0]) + tuple(path for path, *_ in HIGHLIGHTS)
          + tuple(path for path, _ in SCREENSHOTS))


class Error(Exception):
    pass


def english_texts(description):
    """Every text of the page, in the shape of site/i18n/<folder>.json."""
    return {
        "page_title": PAGE_TITLE,
        "description": description,
        "new_name": NEW_NAME,
        "new_lead": NEW_LEAD,
        "hero_alt": HERO_SHOT[1],
        "highlights": [{"title": title, "text": text, "alt": alt} for _, title, text, alt in HIGHLIGHTS],
        "more": [{"title": title, "text": text} for title, text in MORE_NEW],
        "screenshots": [caption for _, caption in SCREENSHOTS],
        "video_play_label": VIDEO_PLAY_LABEL,
        "video_link_label": VIDEO_LINK_LABEL,
        "ui": dict(UI),
        "months": list(MONTHS),
        "date": DATE,
    }


_t = english_texts("")  # the texts of the page being written: English, or a language's load_texts()


def marks(text):
    """A text's {names} and tags: a translation has the same ones."""
    return sorted(re.findall(r"\{\w+\}|<[^>]+>", text))


def same_shape(english, other, where, problems):
    if isinstance(english, str):
        if not isinstance(other, str) or not other.strip():
            problems.append(f"{where}: empty or not a text")
        elif marks(english) != marks(other):
            problems.append(f"{where}: its {{names}} or tags differ from the English ones")
    elif isinstance(english, list):
        if not isinstance(other, list) or len(other) != len(english):
            problems.append(f"{where}: needs {len(english)} items")
        else:
            for i, item in enumerate(english):
                same_shape(item, other[i], f"{where}[{i}]", problems)
    else:
        if not isinstance(other, dict):
            problems.append(f"{where}: missing")
            return
        for key, value in english.items():
            same_shape(value, other.get(key), f"{where}.{key}" if where else key, problems)
        for key in other:
            if key not in english:
                problems.append(f"{where}.{key}: not in the English texts")


def load_texts(folder, english):
    path = os.path.join(I18N_DIR, folder + ".json")
    try:
        with open(path, encoding="utf-8") as f:
            texts = json.load(f)
    except (OSError, ValueError) as e:
        raise Error(f"{os.path.relpath(path, ROOT)}: {e}")
    problems = []
    same_shape(english, texts, "", problems)
    if problems:
        raise Error(f"{os.path.relpath(path, ROOT)}: " + "; ".join(problems[:8]))
    return texts


def ui(key, **values):
    """One of the page's own words in the page's language, ready for HTML."""
    text = _t["ui"][key]
    if not key.endswith("_html"):
        text = html.escape(text, quote=False).replace('"', "&quot;")  # an apostrophe stays as it is written
    for name, value in values.items():
        text = text.replace("{%s}" % name, esc(value))
    return text


def local_date(iso):
    """A release's day as the page's language writes it: 31 December 2026."""
    if not re.match(r"\d{4}-\d{2}-\d{2}", iso or ""):
        return ""
    year, month, day = int(iso[:4]), int(iso[5:7]), int(iso[8:10])
    return (_t["date"].replace("{day}", str(day)).replace("{month}", _t["months"][month - 1])
            .replace("{year}", str(year)))


def readme_source(markdown):
    """A mark of the English text of SECTIONS (not their screenshots): it changes when a translation is out of date."""
    kept, keep = [], False
    for line in markdown.splitlines():
        if line.startswith("## "):
            keep = line[3:].strip() in SECTIONS
        if keep and line.strip() and "docs/screenshots/" not in line:
            # A link to a release's file names the version: a new release is not a new text.
            kept.append(re.sub(r"/releases/[^)\s]*", "/releases/", " ".join(line.split())))
    return hashlib.sha256("\n".join(kept).encode("utf-8")).hexdigest()[:16]


def load_sections(folder, source):
    """A language's copy of the README's SECTIONS, or None when the README changed since it was translated."""
    path = os.path.join(I18N_DIR, folder + ".html")
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError as e:
        raise Error(f"{os.path.relpath(path, ROOT)}: {e}")
    m = re.match(r"\s*<!--.*?\bsource (\w+).*?-->", text, re.S)
    if not m:
        raise Error(f"{os.path.relpath(path, ROOT)}: its first line must say which README it was translated from")
    starts = [h.start() for h in re.finditer(r'(?:<div class="markdown-heading"[^>]*>\s*)?<h2\b', text)]
    if len(starts) != len(SECTIONS):
        raise Error(f"{os.path.relpath(path, ROOT)}: needs {len(SECTIONS)} sections (h2), has {len(starts)}")
    if m.group(1) != source:
        return None
    return [text[a:b].strip() for a, b in zip(starts, starts[1:] + [len(text)])]


def english_sections(readme_html):
    """What a language translates: each of SECTIONS without its screenshots, its headings named as on the page."""
    return [heading_ids(drop_screenshot_paragraphs(section)) for section in readme_sections(readme_html).values()]


def in_folder(page):
    """A language's page is one folder down: its own files (style, scripts, pictures) are one up."""
    return re.sub(r'\b(src|href)="(?!#|/|[a-z][a-z0-9+.-]*:)([^"]*)"', r'\1="../\2"', page, flags=re.I)


def site_url(repo):
    owner, name = repo.split("/", 1)
    return f"https://{owner.lower()}.github.io/{name}/"


def repo_url(repo):
    return f"https://github.com/{repo}"


def esc(value):
    return html.escape(str(value), quote=True)


def load_release(path):
    if not path or not os.path.exists(path):
        return None
    with open(path, encoding="utf-8") as f:
        text = f.read().strip()
    data = json.loads(text) if text else {}
    if not isinstance(data, dict) or not data.get("tag_name"):
        return None
    return data


def human_size(size):
    size = float(size)
    for unit in ("bytes", "KB", "MB", "GB"):
        if size < 1000 or unit == "GB":
            return f"{int(size)} bytes" if unit == "bytes" else f"{size:.1f} {unit}"
        size /= 1000.0
    return ""


def human_date(iso):
    if not iso:
        return ""
    day = datetime.datetime.strptime(iso[:10], "%Y-%m-%d").date()
    return f"{day.day} {day.strftime('%B')} {day.year}"


def release_info(release):
    tag = str(release.get("tag_name") or "")
    pkgs = [a for a in release.get("assets") or [] if str(a.get("name", "")).lower().endswith(".pkg")]
    asset = pkgs[0] if pkgs else None
    sha = ""
    if asset and str(asset.get("digest") or "").startswith("sha256:"):
        sha = str(asset["digest"])[len("sha256:"):]
    return {
        "tag": tag,
        "version": tag[1:] if tag[:1] in ("v", "V") else tag,
        "date": human_date(str(release.get("published_at") or "")),
        "published": str(release.get("published_at") or ""),
        "url": str(release.get("html_url") or ""),
        "asset_name": str(asset.get("name")) if asset else "",
        "asset_url": str(asset.get("browser_download_url") or "") if asset else "",
        "size": human_size(asset["size"]) if asset and asset.get("size") is not None else "",
        "sha256": sha,
    }


def readme_description(markdown):
    for line in markdown.splitlines():
        s = line.strip()
        if len(s) > 4 and s.startswith("**") and s.endswith("**"):
            s = s[2:-2].strip()
        if s and not s.startswith(("<", ">", "#", "!", "[", "|", "-", "*", "`")):
            return s.replace("`", "")
    return ""


def sitemap(url, release):
    day = str((release or {}).get("published_at") or "")[:10]
    lastmod = f"<lastmod>{esc(day)}</lastmod>" if re.fullmatch(r"\d{4}-\d{2}-\d{2}", day) else ""
    # This site's own addresses, so that search engines read the pages again and find MAIN_SITE in them.
    # The languages are paired (hreflang) on MAIN_SITE only.
    pages = [url + ("" if folder == "en" else folder + "/") for folder, _, _ in LANGUAGES]
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
            + "".join(f"<url><loc>{esc(u)}</loc>{lastmod}</url>\n" for u in pages) +
            "</urlset>\n")


def slug(text):
    text = html.unescape(re.sub(r"<[^>]+>", "", text)).strip().lower()
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def heading_ids(fragment):
    fragment = re.sub(r'<a\b[^>]*\bclass="anchor"[^>]*>.*?</a>', "", fragment, flags=re.S)
    fragment = re.sub(r'\bid="user-content-([^"]*)"', r'id="\1"', fragment)

    def add_id(m):
        attrs, text = m.group(2), m.group(3)
        if re.search(r"\bid=", attrs):
            return m.group(0)
        return f'<h{m.group(1)} id="{esc(slug(text))}"{attrs}>{text}</h{m.group(1)}>'

    return re.sub(r"<h([1-6])\b([^>]*)>(.*?)</h\1>", add_id, fragment, flags=re.S)


IMAGE_TYPES = (".png", ".jpg", ".jpeg", ".gif", ".webp", ".svg")


def rewrite_paths(fragment, repo, copies=None):
    if copies is None:
        copies = set()

    def target(url, is_src):
        if not url or url.startswith(("#", "mailto:", "data:")) or re.match(r"^[a-z][a-z0-9+.-]*://", url, re.I):
            return url
        if url.startswith("//"):
            return url
        if url.startswith("/"):
            return "https://github.com" + url
        path, sep, frag = url.partition("#")
        path = os.path.normpath(path[2:] if path.startswith("./") else path).replace(os.sep, "/")
        if path in COPIED or (path.lower().endswith(IMAGE_TYPES) and os.path.isfile(os.path.join(ROOT, path))):
            copies.add(path)
            return "img/" + os.path.basename(path)
        kind = "raw" if is_src else "blob"
        return f"{repo_url(repo)}/{kind}/main/{path}{sep}{frag}"

    def attr(m):
        name, quote, url = m.group(1), m.group(2), m.group(3)
        new = target(html.unescape(url), name.lower() == "src")
        return f"{name}={quote}{esc(new)}{quote}"

    return re.sub(r'\b(href|src)=(["\'])(.*?)\2', attr, fragment, flags=re.I)


def lazy_images(fragment):
    def fix(m):
        tag = m.group(0)
        if "loading=" not in tag:
            tag = tag[:-1].rstrip("/").rstrip() + ' loading="lazy">'
        return tag

    return re.sub(r"<img\b[^>]*>", fix, fragment)


def external_images(fragment):
    return [src for src in re.findall(r'<img\b[^>]*\bsrc="([^"]*)"', fragment)
            if re.match(r"^(https?:)?//", src)]


def readme_sections(readme_html, names=SECTIONS):
    starts = []
    for m in re.finditer(r'(?:<div class="markdown-heading"[^>]*>\s*)?<h2\b[^>]*>(.*?)</h2>', readme_html, re.S):
        title = html.unescape(re.sub(r"<[^>]+>", "", m.group(1))).strip()
        starts.append((m.start(), title))
    sections = {}
    for i, (start, title) in enumerate(starts):
        end = starts[i + 1][0] if i + 1 < len(starts) else len(readme_html)
        sections[title] = readme_html[start:end].strip()
    missing = [n for n in names if n not in sections]
    if missing:
        raise Error(f"README has no section {', '.join(missing)} (its sections: {', '.join(sections) or 'none'})")
    return {n: sections[n] for n in names}


def drop_screenshot_paragraphs(fragment):
    return re.sub(
        r'<p\b[^>]*>\s*(?:<a\b[^>]*>)?\s*<img\b[^>]*\bsrc="docs/screenshots/[^"]*"[^>]*>\s*(?:</a>)?\s*</p>\s*',
        "", fragment, flags=re.S)


def strip_section(fragment, title):
    heading = r'(<div class="markdown-heading"[^>]*>\s*)?<h([1-6])\b[^>]*>(.*?)</h\2>(?(1)\s*</div>)'
    for m in re.finditer(heading, fragment, re.S):
        text = html.unescape(re.sub(r"<[^>]+>", "", m.group(3))).strip()
        if text.lower() != title.lower():
            continue
        level = int(m.group(2))
        nxt = re.compile(r"(?:<div class=\"markdown-heading\"[^>]*>\s*)?<h([1-%d])\b" % level)
        after = nxt.search(fragment, m.end())
        end = after.start() if after else len(fragment)
        return (fragment[:m.start()] + fragment[end:]).strip()
    return fragment.strip()


def prepare_fragment(fragment, repo, ids=True, copies=None):
    if ids:
        fragment = heading_ids(fragment)
    out = lazy_images(rewrite_paths(fragment, repo, copies))
    bad = external_images(out)
    if bad:
        raise Error("the page may not load images from other hosts: " + ", ".join(bad))
    return out


def download_block(info, repo):
    releases = f"{repo_url(repo)}/releases"
    links = (f'<p class="links"><a href="{esc(releases)}">{ui("all_releases")}</a>'
             f' · <a href="{esc(releases)}/tag/nightly">{ui("nightly")}</a></p>')
    needs = f'<p class="needs">{ui("needs")}</p>'
    if info is None:
        return ('<div class="download none">\n'
                f'  <p class="button disabled">{ui("no_release")}</p>\n'
                f'  <p>{ui("first_release_html", releases=releases)}</p>\n'
                f"  {needs}\n  {links}\n</div>")
    if not info["asset_url"]:
        return ('<div class="download">\n'
                f'  <a class="button" href="{esc(info["url"] or releases)}">{ui("download_named", name=info["tag"])}</a>\n'
                f"  {needs}\n  {links}\n</div>")
    facts = [f'<dt>{ui("version")}</dt><dd>{esc(info["version"])}</dd>']
    when = local_date(info.get("published", "")) or info["date"]
    if when:
        facts.append(f'<dt>{ui("released")}</dt><dd>{esc(when)}</dd>')
    if info["size"]:
        facts.append(f'<dt>{ui("size")}</dt><dd>{esc(info["size"])}</dd>')
    if info["sha256"]:
        facts.append(f'<dt>SHA-256</dt><dd><code class="sha">{esc(info["sha256"])}</code></dd>')
    return ('<div class="download">\n'
            f'  <a class="button" href="{esc(info["asset_url"])}">{ui("download_named", name=info["asset_name"])}</a>\n'
            f'  <dl class="facts">{"".join(facts)}</dl>\n'
            f"  {needs}\n  {links}\n</div>")


def release_name(notes_html):
    m = re.match(r'\s*(?:<div class="markdown-heading"[^>]*>\s*)?<h2\b[^>]*>(.*?)</h2>(?:\s*<a\b[^>]*>.*?</a>)?'
                 r'(?:\s*</div>)?', notes_html or "", re.S)
    if not m:
        return "", notes_html or ""
    name = html.unescape(re.sub(r"<[^>]+>", "", m.group(1))).strip()
    return name, (notes_html or "")[m.end():]


def whats_new_block(info, notes_html, repo, copies=None, english=True):
    if info is None:
        return ""
    name, notes_html = release_name(notes_html)
    body = strip_section(prepare_fragment(notes_html or "", repo, ids=False, copies=copies), "Install")
    # The notes and the release's name are written in English: another language's page marks them as English.
    lang = "" if english else ' lang="en"'
    if not body:
        body, lang = f"<p>{ui('no_notes')}</p>", ""
    title = ui("whats_new", version=info["tag"])
    if name:
        title += f": {esc(name)}" if english else f': <span lang="en">{esc(name)}</span>'
    more = f'<p class="more"><a href="{esc(info["url"])}">{ui("release_on_github")}</a></p>' if info["url"] else ""
    return ('<section id="whats-new" class="card">\n'
            f'<h2>{title}</h2>\n'
            f'<details>\n<summary>{ui("every_change")}</summary>\n'
            f'<div class="markdown-body"{lang}>\n{body}\n</div>\n</details>\n{more}\n</section>')


def cta_block(info, repo):
    releases = f"{repo_url(repo)}/releases"
    if info is None:
        target, label = releases, ui("see_releases")
    else:
        target = info["asset_url"] or info["url"] or releases
        label = ui("download_named", name=info["version"])
    tour = f'<a class="button ghost" href="#video">{ui("watch_tour")}</a>' if VIDEO_ID else ""
    return ('<p class="cta">'
            f'<a class="button" href="{esc(target)}">{label}</a>'
            f'{tour}</p>\n'
            f'<p class="fine">{ui("fine")}</p>')


def hero_shot_block():
    name = os.path.basename(HERO_SHOT[0])
    return (f'<a class="hero-shot" href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(_t["hero_alt"])}" '
            'width="1280" height="720"></a>')


def badge_block():
    return (f'<a class="badge" href="#new"><span>{ui("new")}</span> '
            f'{ui("badge", version=NEW_VERSION, name=_t["new_name"])}</a>')


def highlights_block(info):
    rows = []
    for (path, *_), words in zip(HIGHLIGHTS, _t["highlights"]):
        name = os.path.basename(path)
        rows.append('<article class="feature">\n'
                    f'<a href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(words["alt"])}" width="1280" '
                    'height="720" loading="lazy"></a>\n'
                    f'<div>\n<h3>{esc(words["title"])}</h3>\n<p>{esc(words["text"])}</p>\n</div>\n</article>')
    more = "\n".join(f'<li><strong>{esc(m["title"])}</strong> {esc(m["text"])}</li>' for m in _t["more"])
    link = f'<p class="more"><a href="#whats-new">{ui("every_change_release")}</a></p>\n' if info else ""
    return (f'<section id="new">\n<h2>{ui("new_in", version=NEW_VERSION, name=_t["new_name"])}</h2>\n'
            f'<p class="lead">{esc(_t["new_lead"])}</p>\n' + "\n".join(rows) +
            f'\n<h3 class="more-title">{ui("and_more")}</h3>\n<ul class="more-new">\n{more}\n</ul>\n{link}</section>')


def json_ld(data):
    return json.dumps(data, ensure_ascii=False, indent=2).replace("<", "\\u003c")


def app_schema(description, url, info, release, repo, hreflang="en", page_url=None):
    """The app itself, for search engines and AI assistants: what it is, its version and where to get it."""
    data = {
        "@context": "https://schema.org",
        "@type": "SoftwareApplication",
        "name": TITLE,
        "description": description,
        "inLanguage": hreflang,
        "url": page_url or url,
        "image": url + "img/" + os.path.basename(HERO_SHOT[0]),
        "applicationCategory": APP_CATEGORY,
        "operatingSystem": APP_SYSTEM,
        "softwareVersion": (info or {}).get("version", ""),
        "datePublished": str((release or {}).get("published_at") or ""),
        "downloadUrl": (info or {}).get("asset_url", ""),
        "license": f"{repo_url(repo)}/blob/main/{APP_LICENSE_FILE}",
        "isAccessibleForFree": True,
        "offers": {"@type": "Offer", "price": "0", "priceCurrency": "USD"},
        "sameAs": [repo_url(repo)],
    }
    return json_ld({k: v for k, v in data.items() if v})


def video_schema(poster_url, embed_url):
    data = {
        "@context": "https://schema.org",
        "@type": "VideoObject",
        "name": VIDEO_TITLE,
        "description": VIDEO_DESCRIPTION,
        "thumbnailUrl": poster_url,
        "uploadDate": VIDEO_UPLOADED,
        "duration": VIDEO_DURATION,
        "embedUrl": embed_url,
    }
    return json_ld(data)


def video_block(url):
    if not VIDEO_ID:
        return ""
    poster = f"img/{os.path.basename(VIDEO_POSTER)}"
    watch_url = f"https://youtu.be/{VIDEO_ID}"
    embed_url = f"https://www.youtube-nocookie.com/embed/{VIDEO_ID}"
    return (f'<section id="video">\n<h2>{ui("video")}</h2>\n'
            f'<a class="video" href="{esc(watch_url)}" data-embed="{esc(embed_url)}" data-title="{esc(VIDEO_TITLE)}">'
            f'<img src="{esc(poster)}" alt="{esc(_t["video_play_label"])}" width="1280" height="720" loading="lazy">'
            '<span class="play" aria-hidden="true"></span></a>\n'
            f'<p class="more"><a href="{esc(watch_url)}">{esc(_t["video_link_label"])}</a></p>\n'
            f'<script type="application/ld+json">\n{video_schema(url + poster, embed_url)}\n</script>\n'
            '<script src="video.js" defer></script>\n</section>')


def screenshots_block():
    items = []
    for (path, _), caption in zip(SCREENSHOTS, _t["screenshots"]):
        name = os.path.basename(path)
        items.append(f'<figure><a href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(caption)}" '
                     f'width="1280" height="720" loading="lazy"></a><figcaption>{esc(caption)}</figcaption></figure>')
    return (f'<section id="screenshots">\n<h2>{ui("screenshots")}</h2>\n<div class="shots">\n' + "\n".join(items)
            + "\n</div>\n</section>")


def language_links(folder):
    """A link to the page in each language. Addresses are written from the root of the site."""
    links = []
    for other, hreflang, name in LANGUAGES:
        current = ' aria-current="true"' if other == folder else ""
        href = "./" if other == "en" else other + "/"
        links.append(f'<a href="{esc(href)}" lang="{esc(hreflang)}" hreflang="{esc(hreflang)}"{current}>{esc(name)}</a>')
    return "\n".join(links)


def languages_block(folder):
    """The list of the page's languages, in the footer: plain links, which a search engine follows."""
    return f'<nav class="langs" id="languages" aria-label="{ui("languages")}">\n{language_links(folder)}\n</nav>'


GLOBE = ('<svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true" fill="none" stroke="currentColor" '
         'stroke-width="1.7" stroke-linecap="round"><circle cx="12" cy="12" r="9.5"/><path d="M2.5 12h19M12 2.5c2.8 2.6 '
         '4.2 5.8 4.2 9.5s-1.4 6.9-4.2 9.5c-2.8-2.6-4.2-5.8-4.2-9.5s1.4-6.9 4.2-9.5Z"/></svg>')


def language_menu(folder):
    """The language menu at the top of the page: the language in use, and the others under it.
    It opens and closes without a script (details); lang.js closes it on a click beside it."""
    name = next(name for other, _, name in LANGUAGES if other == folder)
    return (f'<div class="topbar">\n<details class="lang-menu">\n'
            f'<summary aria-label="{ui("languages")}: {esc(name)}">{GLOBE}<span>{esc(name)}</span></summary>\n'
            f'<nav aria-label="{ui("languages")}">\n{language_links(folder)}\n</nav>\n</details>\n</div>')


def alternates_block(url):
    links = [f'<link rel="alternate" hreflang="{esc(hreflang)}" href="{esc(url + ("" if folder == "en" else folder + "/"))}">'
             for folder, hreflang, _ in LANGUAGES]
    links.append(f'<link rel="alternate" hreflang="x-default" href="{esc(url)}">')
    return "\n".join(links)


def build(readme_md, readme_html, release, notes_html, out_dir, repo=REPO):
    """Writes the page in every language into out_dir and returns the English one."""
    global _t
    description = readme_description(readme_md)
    if not description:
        raise Error("README has no one-line description")
    sections = readme_sections(readme_html)
    copies = set(COPIED)
    info = release_info(release) if release else None
    url = site_url(repo)
    english = english_texts(description)
    source = readme_source(readme_md)

    with open(os.path.join(TEMPLATE_DIR, "index.html"), encoding="utf-8") as f:
        template = string.Template(f.read())
    pages, stale = {}, []
    try:
        for folder, hreflang, _ in LANGUAGES:
            is_english = folder == "en"
            translated = None
            if is_english:
                _t = english
            else:
                _t = load_texts(folder, english)
                translated = load_sections(folder, source)
                if translated is None:  # the README moved on: English is right, an old translation may not be
                    stale.append(folder)
            if translated is None:
                parts = [drop_screenshot_paragraphs(s) for s in sections.values()]
                lang = "" if is_english else ' lang="en"'
            else:
                parts, lang = translated, ""
            body = "\n".join(f'<section class="readme"{lang}>\n{prepare_fragment(s, repo, copies=copies)}\n</section>'
                             for s in parts)
            main_url = MAIN_SITE if is_english else f"{MAIN_SITE}{folder}/"
            page = template.substitute(
                lang=esc(hreflang),
                title=esc(TITLE),
                page_title=esc(_t["page_title"]),
                description=esc(_t["description"]),
                main_url=esc(main_url),
                alternates=alternates_block(MAIN_SITE),
                og_image=esc(url + "img/" + os.path.basename(HERO_SHOT[0])),
                app_schema=app_schema(_t["description"], url, info, release, repo, hreflang, main_url),
                badge=badge_block(),
                cta=cta_block(info, repo),
                hero_shot=hero_shot_block(),
                highlights=highlights_block(info),
                download_title=ui("download"),
                download=download_block(info, repo),
                video=video_block(url),
                whats_new=whats_new_block(info, notes_html, repo, copies, english=is_english),
                screenshots=screenshots_block(),
                readme=body,
                footer_license=ui("footer_license_html", license=f"{repo_url(repo)}/blob/main/LICENSE",
                                  repo=repo_url(repo)),
                footer_legal=ui("footer_legal"),
                languages=languages_block(folder),
                language_menu=language_menu(folder),
            )
            pages[folder] = page if is_english else in_folder(page)
    finally:
        _t = english
    if stale:
        print(f"site.py: the README's sections changed since they were translated, so these languages show them "
              f"in English: {' '.join(stale)} (docs/DEVELOPMENT.md)", file=sys.stderr)

    if os.path.isdir(out_dir):
        shutil.rmtree(out_dir)
    os.makedirs(os.path.join(out_dir, "img"))
    names = {}
    for path in sorted(copies):
        other = names.setdefault(os.path.basename(path), path)
        if other != path:
            raise Error(f"two images would both be img/{os.path.basename(path)}: {other} and {path}")
    for path in copies:
        shutil.copyfile(os.path.join(ROOT, path), os.path.join(out_dir, "img", os.path.basename(path)))
    for name in STATIC:
        shutil.copyfile(os.path.join(TEMPLATE_DIR, name), os.path.join(out_dir, name))
    with open(os.path.join(out_dir, ".nojekyll"), "w", encoding="utf-8"):
        pass
    with open(os.path.join(out_dir, "sitemap.xml"), "w", encoding="utf-8") as f:
        f.write(sitemap(url, release))
    for folder, page in pages.items():
        where = out_dir if folder == "en" else os.path.join(out_dir, folder)
        os.makedirs(where, exist_ok=True)
        with open(os.path.join(where, "index.html"), "w", encoding="utf-8") as f:
            f.write(page)
    return pages["en"]


def check_languages(readme_md):
    """Says, for each language, whether its texts are complete and its README sections up to date."""
    english, source, failed = english_texts(readme_description(readme_md)), readme_source(readme_md), False
    for folder, _, name in LANGUAGES[1:]:
        try:
            load_texts(folder, english)
            current = load_sections(folder, source) is not None
            print(f"{folder}: OK" if current else
                  f"{folder}: texts OK; the README's sections changed since they were translated (source {source})")
            failed = failed or not current
        except Error as e:
            print(f"{folder}: {e}")
            failed = True
    return 1 if failed else 0


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def main(argv=None):
    p = argparse.ArgumentParser(description="Build the GitHub Pages landing page into build/site/.")
    p.add_argument("--readme", default=os.path.join(TESTDATA, "README.md"), help="README.md (Markdown)")
    p.add_argument("--readme-html", default=os.path.join(TESTDATA, "readme.html"), help="README.md rendered by GitHub")
    p.add_argument("--release", default=os.path.join(TESTDATA, "release.json"),
                   help="GET /repos/{repo}/releases/latest; {} or missing: no release yet")
    p.add_argument("--notes-html", default=None, help="the release notes rendered by GitHub")
    p.add_argument("--out", default=os.path.join(ROOT, "build", "site"))
    p.add_argument("--repo", default=REPO)
    p.add_argument("--check", action="store_true",
                   help="only check the languages in site/i18n against the English texts and the README")
    args = p.parse_args(argv)
    if args.check:
        return check_languages(read(args.readme))
    notes = args.notes_html
    if notes is None and args.release == p.get_default("release"):
        notes = os.path.join(TESTDATA, "notes.html")
    try:
        release = load_release(args.release)
        build(read(args.readme), read(args.readme_html), release, read(notes) if notes and release else "",
              args.out, args.repo)
    except (Error, OSError, ValueError) as e:
        print(f"site.py: {e}", file=sys.stderr)
        return 1
    print(f"site.py: wrote {os.path.relpath(args.out)}"
          f" ({'release ' + release['tag_name'] if release else 'no release yet'})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
