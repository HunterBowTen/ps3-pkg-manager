#!/usr/bin/env python3
import argparse
import datetime
import json
import os
import re
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
VERSION_JSON = os.path.join(ROOT, "version.json")
FIRST_RELEASE = os.path.join(ROOT, "tools", "changelog-0.0.1.txt")
NOTES_DIR = os.path.join(ROOT, "changelog")

SEMVER = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
VERSIONED = re.compile(r"^(\d+\.\d+\.\d+):\s+(.+)$")

INSTALL = """
### Install

To update on PS3, open **Settings → System → Software update** and follow the on-screen instructions.

For a fresh install, download `{pkg}` from Assets below.

- **PS3** — Copy the package to the root of a FAT32 USB drive or to `/dev_hdd0/packages/`. On the XMB, select **Game → Package Manager → Install Package Files** and choose the package. Launch PKG Manager from **Network**.
- **RPCS3** — Choose **File → Install Packages/Raps/Edats** and select the package.
"""


class Error(Exception):
    pass


def check_version(version):
    m = SEMVER.match(version)
    if not m or int(m[1]) > 99 or int(m[2]) > 9 or int(m[3]) > 9:
        raise Error(f'"{version}" must be MAJOR.MINOR.PATCH with MAJOR 0-99 and MINOR and PATCH 0-9 (PARAM.SFO takes NN.NN)')
    return int(m[1]), int(m[2]), int(m[3])


def version_key(version):
    return tuple(int(part) for part in version.split("."))


def split_subject(subject):
    m = VERSIONED.match(subject.strip())
    return (m.group(1), m.group(2).strip()) if m else (None, subject.strip())


def parse_release(text, where):
    name, lines = "", []
    for n, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line:
            continue
        if line.startswith("# ") and not name and not lines:
            name = line[2:].strip()
            if not name or "·" in name:
                raise Error(f"{where}:{n}: the release name after '# ' must be text without '·'")
            continue
        if line.startswith("## ") and line[3:].strip():
            if lines and is_section(lines[-1]):
                raise Error(f"{where}:{n}: the section '{lines[-1][3:]}' has no changes under it")
            lines.append("## " + line[3:].strip())
            continue
        if not line.startswith(("* ", "- ")) or not line[2:].strip():
            raise Error(f"{where}:{n}: write each change on its own line, starting with '* '")
        lines.append(line[2:].strip())
    if lines and is_section(lines[-1]):
        raise Error(f"{where}: the section '{lines[-1][3:]}' has no changes under it")
    if not lines:
        raise Error(f"{where}: no changes in it: add a '* ' line for each change users will notice")
    return name, lines


def is_section(line):
    return line.startswith("## ")


def app_line(line):
    return line[3:] if is_section(line) else f"- {line}"


def parse_notes(text, where):
    return parse_release(text, where)[1]


def read_release(version, notes_dir=NOTES_DIR):
    path = os.path.join(notes_dir, f"{version}.md")
    where = os.path.relpath(path, ROOT)
    if not os.path.exists(path):
        raise Error(f"no release notes for {version}: write {where}, one '* ' line per change, for the people "
                    f"who install it (docs/DEVELOPMENT.md, Releases)")
    return parse_release(read(path), where)


def read_notes(version, notes_dir=NOTES_DIR):
    return read_release(version, notes_dir)[1]


def release_title(version, name=""):
    return f"PKG Manager {version}" + (f" — {name}" if name else "")


def app_log(commits, current, first_release="", notes=None):
    releases = {}
    for date, subject in commits:
        version, text = split_subject(subject)
        if not version or version_key(version) > version_key(current) or version in (notes or {}):
            continue
        entry = releases.setdefault(version, {"date": date, "lines": []})
        entry["lines"].append(text.replace("`", "").replace("**", ""))
    for version, (date, lines, *name) in (notes or {}).items():
        if version_key(version) <= version_key(current):
            releases[version] = {"date": date, "name": name[0] if name else "",
                                 "lines": [line.replace("`", "").replace("**", "") for line in lines]}

    out = []
    for version in sorted(releases, key=version_key, reverse=True):
        entry = releases[version]
        name = f" · {entry['name']}" if entry.get("name") else ""
        out.append(f"# {version}{name} · {entry['date']}")
        out += [app_line(line) for line in entry["lines"]]
    text = "\n".join(out) + ("\n" if out else "")
    return text + first_release


def release_notes(lines, pkg, name=""):
    if not lines:
        raise Error("no changes to publish")
    head = f"## {name}\n\n" if name else ""
    if not any(is_section(line) for line in lines):
        return head + "### Changes\n\n" + "\n".join(f"* {line}" for line in lines) + "\n" + INSTALL.format(pkg=pkg)
    body = "\n".join(f"\n### {line[3:]}\n" if is_section(line) else f"* {line}" for line in lines)
    return head + body.lstrip("\n") + "\n" + INSTALL.format(pkg=pkg)


def git(*args):
    try:
        result = subprocess.run(["git", "-c", "safe.directory=*", "-C", ROOT, *args],
                                capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as e:
        raise Error(f"git {' '.join(args)} failed: {getattr(e, 'stderr', '') or e}".strip())
    return result.stdout


def history(since=None):
    if git("rev-parse", "--is-shallow-repository").strip() == "true":
        raise Error("the clone is shallow: fetch the whole history (actions/checkout with fetch-depth: 0)")
    out = git("log", "--no-merges", "--format=%cs%x09%s", *([f"{since}..HEAD"] if since else []))
    return [tuple(line.split("\t", 1)) for line in out.splitlines() if "\t" in line]


def previous_tag(version):
    for tag in git("tag", "--list", "v[0-9]*", "--merged", "HEAD", "--sort=-v:refname").split():
        if tag != f"v{version}":
            return tag
    return None


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def write(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def current_version(path):
    return json.loads(read(path))["app_version"]


def release_date(version, path):
    for args in (("log", "-1", "--format=%cs", f"v{version}", "--"), ("log", "-1", "--format=%cs", "--", path)):
        try:
            date = git(*args).strip()
        except Error:
            continue
        if date:
            return date
    return datetime.date.today().isoformat()


def notes_by_version(current, notes_dir=NOTES_DIR):
    notes = {}
    if not os.path.isdir(notes_dir):
        return notes
    for name in sorted(os.listdir(notes_dir)):
        version = name[:-3] if name.endswith(".md") else ""
        if not SEMVER.match(version) or version_key(version) > version_key(current):
            continue
        path = os.path.join(notes_dir, name)
        release_name, lines = read_release(version, notes_dir)
        notes[version] = (release_date(version, path), lines, release_name)
    return notes


def main(argv=None):
    ap = argparse.ArgumentParser(description="Release notes and the app's update log, from changelog/<version>.md "
                                             "(and, for versions without one, versioned commit subjects).")
    ap.add_argument("--version-json", default=VERSION_JSON)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check-version").add_argument("version")
    sub.add_parser("check-notes").add_argument("version")
    sub.add_parser("title").add_argument("version")
    sub.add_parser("unreleased")
    p = sub.add_parser("notes")
    p.add_argument("version")
    p.add_argument("--pkg", default="PKGManager.pkg")
    sub.add_parser("app-log").add_argument("--out")
    a = ap.parse_args(argv)

    try:
        if a.cmd == "check-version":
            check_version(a.version)
        elif a.cmd == "check-notes":
            check_version(a.version)
            read_notes(a.version)
        elif a.cmd == "title":
            check_version(a.version)
            print(release_title(a.version, read_release(a.version)[0]))
        elif a.cmd == "unreleased":
            commits = history(previous_tag(None))
            if not commits:
                return 3
            print("\n".join(f"* {subject}" for _, subject in commits))
        elif a.cmd == "notes":
            check_version(a.version)
            release_name, lines = read_release(a.version)
            print(release_notes(lines, a.pkg, release_name), end="")
        elif a.cmd == "app-log":
            version = current_version(a.version_json)
            check_version(version)
            first = read(FIRST_RELEASE) if os.path.exists(FIRST_RELEASE) else ""
            text = app_log(history(), version, first, notes_by_version(version))
            if a.out:
                write(a.out, text)
            else:
                print(text, end="")
    except Error as e:
        print(f"changelog: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
