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
SECTIONS = ("Features", "Runs everywhere: PS3 and RPCS3", "Install", "Add your lists")
SCREENSHOTS = (
    ("docs/screenshots/store-grid.png",
     "A store tab: PS3 games with their covers"),
    ("docs/screenshots/game-details.png",
     "A game's page: its overview, size, release date, publisher and genre"),
    ("docs/screenshots/downloads.png",
     "The Downloads tab: a download in progress and the queue, with the destination and its free space"),
    ("docs/screenshots/settings.png",
     "Settings: theme, colours, grid size and cover caching"),
)
VIDEO_URL = "https://youtu.be/UHViSKpCRJs"
VIDEO_LABEL = "Watch PKG Manager in one minute on YouTube"
ICON = "assets/ps3/ICON0.PNG"
COPIED = (ICON,) + tuple(path for path, _ in SCREENSHOTS)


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


def readme_alts(markdown):
    alts = {}
    for tag in re.findall(r"<img\b[^>]*>", markdown):
        src = re.search(r'\bsrc="([^"]*)"', tag)
        alt = re.search(r'\balt="([^"]*)"', tag)
        if src and alt:
            alts[src.group(1)] = html.unescape(alt.group(1))
    for alt, src in re.findall(r"!\[([^\]]*)\]\(([^)\s]+)", markdown):
        alts.setdefault(src, alt)
    return alts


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


def whats_new_block(info, notes_html, repo, copies=None):
    if info is None:
        return ""
    body = strip_section(prepare_fragment(notes_html or "", repo, ids=False, copies=copies), "Install")
    if not body:
        body = "<p>No notes for this version.</p>"
    more = f'<p class="more"><a href="{esc(info["url"])}">This release on GitHub</a></p>' if info["url"] else ""
    return ('<section id="whats-new" class="card">\n'
            f'<h2>What\'s new in {esc(info["tag"])}</h2>\n'
            f'<div class="markdown-body">\n{body}\n</div>\n{more}\n</section>')


def video_block():
    poster = os.path.basename(SCREENSHOTS[0][0])
    return ('<section id="video">\n<h2>Video</h2>\n'
            f'<a class="video" href="{esc(VIDEO_URL)}">'
            f'<img src="img/{esc(poster)}" alt="{esc(VIDEO_LABEL)}" width="960" height="540">'
            '<span class="play" aria-hidden="true"></span></a>\n'
            f'<p class="more"><a href="{esc(VIDEO_URL)}">{esc(VIDEO_LABEL)}</a></p>\n</section>')


def screenshots_block(alts):
    items = []
    for path, caption in SCREENSHOTS:
        alt = alts.get(path) or caption
        name = os.path.basename(path)
        items.append(f'<figure><a href="img/{esc(name)}"><img src="img/{esc(name)}" alt="{esc(alt)}" '
                     f'width="960" height="540" loading="lazy"></a><figcaption>{esc(alt)}</figcaption></figure>')
    return '<section id="screenshots">\n<h2>Screenshots</h2>\n<div class="shots">\n' + "\n".join(items) + "\n</div>\n</section>"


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
        og_image=esc(url + "img/store-grid.png"),
        repo_url=esc(repo_url(repo)),
        license_url=esc(f"{repo_url(repo)}/blob/main/LICENSE"),
        download=download_block(info, repo),
        video=video_block(),
        whats_new=whats_new_block(info, notes_html, repo, copies),
        screenshots=screenshots_block(readme_alts(readme_md)),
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
    shutil.copyfile(os.path.join(TEMPLATE_DIR, "style.css"), os.path.join(out_dir, "style.css"))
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
