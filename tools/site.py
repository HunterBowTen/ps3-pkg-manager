#!/usr/bin/env python3
import argparse
import datetime
import html
import json
import os
import re
import shutil
import string
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
TEMPLATE_DIR = os.path.join(ROOT, "site")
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
COPIED = ((ICON, VIDEO_POSTER, HERO_SHOT[0]) + tuple(path for path, *_ in HIGHLIGHTS)
          + tuple(path for path, _ in SCREENSHOTS))


class Error(Exception):
    pass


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
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
            f"<url><loc>{esc(url)}</loc>{lastmod}</url>\n"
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
    links = (f'<p class="links"><a href="{esc(releases)}">All releases</a>'
             f' · <a href="{esc(releases)}/tag/nightly">Test builds (nightly)</a></p>')
    needs = '<p class="needs">Runs on a PS3 with HEN or CFW, and in the RPCS3 emulator.</p>'
    if info is None:
        return ('<div class="download none">\n'
                '  <p class="button disabled">No release yet</p>\n'
                f'  <p>The first version will be on the <a href="{esc(releases)}">Releases page</a>.</p>\n'
                f"  {needs}\n  {links}\n</div>")
    if not info["asset_url"]:
        return ('<div class="download">\n'
                f'  <a class="button" href="{esc(info["url"] or releases)}">Download {esc(info["tag"])}</a>\n'
                f"  {needs}\n  {links}\n</div>")
    facts = [f'<dt>Version</dt><dd>{esc(info["version"])}</dd>']
    if info["date"]:
        facts.append(f'<dt>Released</dt><dd>{esc(info["date"])}</dd>')
    if info["size"]:
        facts.append(f'<dt>Size</dt><dd>{esc(info["size"])}</dd>')
    if info["sha256"]:
        facts.append(f'<dt>SHA-256</dt><dd><code class="sha">{esc(info["sha256"])}</code></dd>')
    return ('<div class="download">\n'
            f'  <a class="button" href="{esc(info["asset_url"])}">Download {esc(info["asset_name"])}</a>\n'
            f'  <dl class="facts">{"".join(facts)}</dl>\n'
            f"  {needs}\n  {links}\n</div>")


def release_name(notes_html):
    m = re.match(r'\s*(?:<div class="markdown-heading"[^>]*>\s*)?<h2\b[^>]*>(.*?)</h2>(?:\s*<a\b[^>]*>.*?</a>)?'
                 r'(?:\s*</div>)?', notes_html or "", re.S)
    if not m:
        return "", notes_html or ""
    name = html.unescape(re.sub(r"<[^>]+>", "", m.group(1))).strip()
    return name, (notes_html or "")[m.end():]


def whats_new_block(info, notes_html, repo, copies=None):
    if info is None:
        return ""
    name, notes_html = release_name(notes_html)
    body = strip_section(prepare_fragment(notes_html or "", repo, ids=False, copies=copies), "Install")
    if not body:
        body = "<p>No notes for this version.</p>"
    title = f"What's new in {esc(info['tag'])}" + (f": {esc(name)}" if name else "")
    more = f'<p class="more"><a href="{esc(info["url"])}">This release on GitHub</a></p>' if info["url"] else ""
    return ('<section id="whats-new" class="card">\n'
            f'<h2>{title}</h2>\n'
            '<details>\n<summary>Every change in this version</summary>\n'
            f'<div class="markdown-body">\n{body}\n</div>\n</details>\n{more}\n</section>')


def cta_block(info, repo):
    releases = f"{repo_url(repo)}/releases"
    if info is None:
        target, label = releases, "See the releases"
    else:
        target = info["asset_url"] or info["url"] or releases
        label = f"Download {info['version']}"
    tour = '<a class="button ghost" href="#video">Watch the tour</a>' if VIDEO_ID else ""
    return ('<p class="cta">'
            f'<a class="button" href="{esc(target)}">{esc(label)}</a>'
            f'{tour}</p>\n'
            '<p class="fine">Free and open source. For a PS3 with HEN or CFW, and the RPCS3 emulator.</p>')


def hero_shot_block():
    name = os.path.basename(HERO_SHOT[0])
    return (f'<a class="hero-shot" href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(HERO_SHOT[1])}" '
            'width="1280" height="720"></a>')


def badge_block():
    return (f'<a class="badge" href="#new"><span>New</span> Version {esc(NEW_VERSION)}: '
            f'{esc(NEW_NAME)}</a>')


def highlights_block(info):
    rows = []
    for path, title, text, alt in HIGHLIGHTS:
        name = os.path.basename(path)
        rows.append('<article class="feature">\n'
                    f'<a href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(alt)}" width="1280" '
                    'height="720" loading="lazy"></a>\n'
                    f'<div>\n<h3>{esc(title)}</h3>\n<p>{esc(text)}</p>\n</div>\n</article>')
    more = "\n".join(f"<li><strong>{esc(t)}</strong> {esc(d)}</li>" for t, d in MORE_NEW)
    notes = "#whats-new" if info else ""
    link = f'<p class="more"><a href="{notes}">Every change in this release</a></p>\n' if notes else ""
    return (f'<section id="new">\n<h2>New in {esc(NEW_VERSION)}: {esc(NEW_NAME)}</h2>\n'
            f'<p class="lead">{esc(NEW_LEAD)}</p>\n' + "\n".join(rows) +
            f'\n<h3 class="more-title">And more</h3>\n<ul class="more-new">\n{more}\n</ul>\n{link}</section>')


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
    return json.dumps(data, ensure_ascii=False, indent=2).replace("<", "\\u003c")


def video_block(url):
    if not VIDEO_ID:
        return ""
    poster = f"img/{os.path.basename(VIDEO_POSTER)}"
    watch_url = f"https://youtu.be/{VIDEO_ID}"
    embed_url = f"https://www.youtube-nocookie.com/embed/{VIDEO_ID}"
    return ('<section id="video">\n<h2>Video</h2>\n'
            f'<a class="video" href="{esc(watch_url)}" data-embed="{esc(embed_url)}" data-title="{esc(VIDEO_TITLE)}">'
            f'<img src="{esc(poster)}" alt="{esc(VIDEO_PLAY_LABEL)}" width="1280" height="720" loading="lazy">'
            '<span class="play" aria-hidden="true"></span></a>\n'
            f'<p class="more"><a href="{esc(watch_url)}">{esc(VIDEO_LINK_LABEL)}</a></p>\n'
            f'<script type="application/ld+json">\n{video_schema(url + poster, embed_url)}\n</script>\n'
            '<script src="video.js" defer></script>\n</section>')


def screenshots_block():
    items = []
    for path, caption in SCREENSHOTS:
        name = os.path.basename(path)
        items.append(f'<figure><a href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(caption)}" '
                     f'width="1280" height="720" loading="lazy"></a><figcaption>{esc(caption)}</figcaption></figure>')
    return ('<section id="screenshots">\n<h2>Screenshots</h2>\n<div class="shots">\n' + "\n".join(items)
            + "\n</div>\n</section>")


def build(readme_md, readme_html, release, notes_html, out_dir, repo=REPO):
    description = readme_description(readme_md)
    if not description:
        raise Error("README has no one-line description")
    sections = readme_sections(readme_html)
    copies = set(COPIED)
    body = "\n".join(f'<section class="readme">\n{prepare_fragment(drop_screenshot_paragraphs(s), repo, copies=copies)}'
                     "\n</section>" for s in sections.values())
    info = release_info(release) if release else None
    url = site_url(repo)

    with open(os.path.join(TEMPLATE_DIR, "index.html"), encoding="utf-8") as f:
        template = string.Template(f.read())
    page = template.substitute(
        title=esc(TITLE),
        page_title=esc(PAGE_TITLE),
        description=esc(description),
        site_url=esc(url),
        og_image=esc(url + "img/" + os.path.basename(HERO_SHOT[0])),
        repo_url=esc(repo_url(repo)),
        license_url=esc(f"{repo_url(repo)}/blob/main/LICENSE"),
        badge=badge_block(),
        cta=cta_block(info, repo),
        hero_shot=hero_shot_block(),
        highlights=highlights_block(info),
        download=download_block(info, repo),
        video=video_block(url),
        whats_new=whats_new_block(info, notes_html, repo, copies),
        screenshots=screenshots_block(),
        readme=body,
    )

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
    for name in ("style.css", "video.js", "lightbox.js"):
        shutil.copyfile(os.path.join(TEMPLATE_DIR, name), os.path.join(out_dir, name))
    with open(os.path.join(out_dir, ".nojekyll"), "w", encoding="utf-8"):
        pass
    with open(os.path.join(out_dir, "sitemap.xml"), "w", encoding="utf-8") as f:
        f.write(sitemap(url, release))
    with open(os.path.join(out_dir, "index.html"), "w", encoding="utf-8") as f:
        f.write(page)
    return page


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
    args = p.parse_args(argv)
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
