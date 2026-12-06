#!/usr/bin/env python3
import argparse
import json
import os
import re
import subprocess
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
VERSION_JSON = os.path.join(ROOT, "version.json")
FIRST_RELEASE = os.path.join(ROOT, "tools", "changelog-0.0.1.txt")

SEMVER = re.compile(r"^(\d+)\.(\d+)\.(\d+)$")
VERSIONED = re.compile(r"^(\d+\.\d+\.\d+):\s+(.+)$")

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


def version_key(version):
    return tuple(int(part) for part in version.split("."))


def split_subject(subject):
    m = VERSIONED.match(subject.strip())
    return (m.group(1), m.group(2).strip()) if m else (None, subject.strip())


def app_log(commits, current, first_release=""):
    releases = {}
    for date, subject in commits:
        version, text = split_subject(subject)
        if not version or version_key(version) > version_key(current):
            continue
        entry = releases.setdefault(version, {"date": date, "lines": []})
        entry["lines"].append(text.replace("`", "").replace("**", ""))
    out = []
    for version in sorted(releases, key=version_key, reverse=True):
        entry = releases[version]
        out.append(f"# {version} · {entry['date']}")
        out += [f"- {line}" for line in entry["lines"]]
    text = "\n".join(out) + ("\n" if out else "")
    return text + first_release


def release_notes(commits, pkg):
    subjects = [subject for _, subject in commits]
    lines = [text for version, text in map(split_subject, subjects) if version]
    if not lines:
        lines = [subject.strip() for subject in subjects if subject.strip()]
    if not lines:
        raise Error("no commits since the previous release")
    return "### Changes\n\n" + "\n".join(f"* {line}" for line in lines) + "\n" + INSTALL.format(pkg=pkg)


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


def main(argv=None):
    ap = argparse.ArgumentParser(description="Release notes and the app's update log, from commit subjects.")
    ap.add_argument("--version-json", default=VERSION_JSON)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("check-version").add_argument("version")
    sub.add_parser("unreleased")
    p = sub.add_parser("notes")
    p.add_argument("version")
    p.add_argument("--pkg", default="PKGManager.pkg")
    sub.add_parser("app-log").add_argument("--out")
    a = ap.parse_args(argv)

    try:
        if a.cmd == "check-version":
            check_version(a.version)
        elif a.cmd == "unreleased":
            commits = history(previous_tag(None))
            if not commits:
                return 3
            print("\n".join(f"* {subject}" for _, subject in commits))
        elif a.cmd == "notes":
            check_version(a.version)
            print(release_notes(history(previous_tag(a.version)), a.pkg), end="")
        elif a.cmd == "app-log":
            version = current_version(a.version_json)
            check_version(version)
            first = read(FIRST_RELEASE) if os.path.exists(FIRST_RELEASE) else ""
            text = app_log(history(), version, first)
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
