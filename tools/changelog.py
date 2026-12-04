#!/usr/bin/env python3
import argparse
import datetime
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
CHANGELOG = os.path.join(ROOT, "CHANGELOG.md")
APP_LOG = os.path.join(ROOT, "assets", "changelog.txt")
VERSION_JSON = os.path.join(ROOT, "version.json")
REPO = os.environ.get("GITHUB_REPOSITORY") or "AndriiKr/ps3-pkg-manager"

SEMVER = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
HEADING = re.compile(r"^##\s+\[([^\]]+)\]")
RELEASE = re.compile(r"^##\s+\[v?(\d+\.\d+\.\d+)\](?:\([^)]*\))?(?:\s*-\s*(\S+))?")

INSTALL = """
### Install

- **PS3:** copy `{pkg}` to a USB drive (or `/dev_hdd0/packages`) and install it from the XMB: Game > Package Manager > Install Package Files. Once installed, later versions are offered in Settings > System > Software update.
- **RPCS3:** File > Install Packages/Raps/Edats, then choose `{pkg}`. The same package works in the emulator.
"""


class Error(Exception):
    pass


def check_version(version):
    m = SEMVER.match(version)
    if not m or int(m[1]) > 99 or int(m[2]) > 9 or int(m[3]) > 9:
        raise Error(f'"{version}" must be MAJOR.MINOR.PATCH with MAJOR 0-99 and MINOR and PATCH 0-9 (PARAM.SFO takes NN.NN)')
    return int(m[1]), int(m[2]), int(m[3])


def parse(text):
    preamble, sections = [], []
    for line in text.splitlines():
        if HEADING.match(line):
            sections.append((line, []))
        elif sections:
            sections[-1][1].append(line)
        else:
            preamble.append(line)
    return preamble, sections


def clean(body):
    lines = [l.rstrip() for l in body if l.strip() != "---"]
    while lines and not lines[0]:
        lines.pop(0)
    while lines and not lines[-1]:
        lines.pop()
    return lines


def is_unreleased(heading):
    return HEADING.match(heading).group(1).strip().lower() == "unreleased"


def find(sections, version):
    for heading, body in sections:
        m = RELEASE.match(heading)
        if m and m.group(1) == version:
            return heading, clean(body)
    return None


def unreleased(sections):
    for heading, body in sections:
        if is_unreleased(heading):
            return clean(body)
    raise Error("CHANGELOG.md has no ## [Unreleased]() section")


def render(preamble, sections):
    out = list(preamble)
    while out and not out[-1].strip():
        out.pop()
    for heading, body in sections:
        out += ["", heading, ""]
        lines = clean(body)
        if lines:
            out += lines + [""]
        out.append("---")
    return "\n".join(out) + "\n"


def release(text, version, date):
    check_version(version)
    preamble, sections = parse(text)
    if find(sections, version):
        raise Error(f"CHANGELOG.md has a [v{version}] section already")
    notes = unreleased(sections)
    if not notes:
        raise Error("[Unreleased] is empty: nothing to release")
    out = []
    for heading, body in sections:
        if is_unreleased(heading):
            out.append((heading, []))
            out.append((f"## [v{version}](https://github.com/{REPO}/releases/tag/v{version}) - {date}", notes))
        else:
            out.append((heading, body))
    return render(preamble, out)


def app_log(text):
    _, sections = parse(text)
    out = []
    for heading, body in sections:
        m = RELEASE.match(heading)
        if not m:
            continue
        out.append(f"# {m.group(1)}" + (f" · {m.group(2)}" if m.group(2) else ""))
        for line in clean(body):
            line = line.replace("`", "").replace("**", "").strip()
            if not line:
                continue
            if line.startswith("### "):
                out.append(line[4:].strip() + ":")
            elif line[:2] in ("* ", "- "):
                out.append("- " + line[2:].strip())
            else:
                out.append(line)
    return "\n".join(out) + ("\n" if out else "")


def read(path):
    with open(path, encoding="utf-8") as f:
        return f.read()


def write(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def set_version_json(path, version):
    data = json.loads(read(path))
    data["app_version"] = version
    write(path, json.dumps(data, separators=(",", ":")) + "\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description="Reads and changes CHANGELOG.md for releases.")
    ap.add_argument("--changelog", default=CHANGELOG)
    ap.add_argument("--app-log", default=APP_LOG)
    ap.add_argument("--version-json", default=VERSION_JSON)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check-version").add_argument("version")
    sub.add_parser("unreleased")
    p = sub.add_parser("release")
    p.add_argument("version")
    p.add_argument("--date", default=datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d"))
    p = sub.add_parser("notes")
    p.add_argument("version")
    p.add_argument("--pkg", default="PKGManager.pkg")
    p.add_argument("--fallback", help="notes to use when there is no section for the version")
    sub.add_parser("app-log").add_argument("--check", action="store_true")
    a = ap.parse_args(argv)

    try:
        if a.cmd == "check-version":
            check_version(a.version)
        elif a.cmd == "unreleased":
            notes = unreleased(parse(read(a.changelog))[1])
            if not notes:
                return 3
            print("\n".join(notes))
        elif a.cmd == "release":
            text = release(read(a.changelog), a.version, a.date)
            write(a.changelog, text)
            write(a.app_log, app_log(text))
            set_version_json(a.version_json, a.version)
        elif a.cmd == "notes":
            found = find(parse(read(a.changelog))[1], a.version)
            fallback = read(a.fallback).strip() if a.fallback else ""
            if found and found[1]:
                body = "\n".join(found[1])
            elif fallback:
                body = "### Changes\n\n" + fallback
            else:
                raise Error(f"CHANGELOG.md has no [v{a.version}] section with notes, and no commits were given")
            print(body + "\n" + INSTALL.format(pkg=a.pkg))
        elif a.cmd == "app-log":
            want = app_log(read(a.changelog))
            have = read(a.app_log) if os.path.exists(a.app_log) else ""
            if a.check:
                if have != want:
                    raise Error(f"{a.app_log} is out of date with CHANGELOG.md: run tools/changelog.py app-log")
            else:
                write(a.app_log, want)
    except Error as e:
        print(f"changelog: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
