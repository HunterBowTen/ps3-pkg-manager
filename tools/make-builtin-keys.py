#!/usr/bin/env python3
"""Write the keys PKG Manager builds in, from a keys file outside the repository.

The repository holds no key values: source/content/ps3/ps3_keys_builtin.cpp
includes build/generated/ps3_keys_builtin.inc when it exists, and builds with
an empty table when it does not. This script writes that file from a keys file
(PKGM_KEYS_FILE, else ~/.config/pkg-manager/keys.txt, or the path given), with
each key checked against its SHA-256 in source/content/ps3/ps3_keys.cpp.

Without a keys file it changes nothing, so a build inside a container that has
no keys keeps the file a release step wrote before it. --clear deletes it.
Key values are never printed.
"""
import hashlib
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = os.path.join(ROOT, "source", "content", "ps3", "ps3_keys.cpp")
SOURCE = os.path.join(ROOT, "source", "content", "ps3", "ps3_keys_builtin.cpp")
OUT = os.path.join(ROOT, "build", "generated", "ps3_keys_builtin.inc")

BUILT_IN = [
    ("PkgPs3", "pkg_key_ps3"),
    ("PkgPsp", "pkg_key_psp"),
    ("RapInit", "rap_init_key"),
    ("RapPbox", "rap_pbox"),
    ("RapE1", "rap_e1"),
    ("RapE2", "rap_e2"),
    ("NpdrmConst", "npdrm_const"),
    ("RifKey", "rif_key"),
    ("RifSignPrivate", "rif_sign_private"),
]


def say(quiet, text):
    if not quiet:
        print("make-builtin-keys: " + text, file=sys.stderr)


def touch_source():
    os.utime(SOURCE, None)


def main(argv):
    quiet = "--quiet" in argv
    args = [a for a in argv if not a.startswith("--")]
    if "--clear" in argv:
        if os.path.exists(OUT):
            os.remove(OUT)
            touch_source()
        say(quiet, "built-in keys cleared")
        return 0
    path = args[0] if args else os.environ.get("PKGM_KEYS_FILE") or os.path.expanduser("~/.config/pkg-manager/keys.txt")
    if not os.path.isfile(path):
        say(quiet, "no keys file at %s; built-in keys unchanged" % path)
        return 0
    sums = dict(re.findall(r'\{"([a-z0-9_]+)", \d+, "([0-9a-f]{64})"\}', open(TABLE).read()))
    values = {}
    for line in open(path):
        line = line.split("#", 1)[0].strip()
        if "=" in line:
            name, value = line.split("=", 1)
            values[name.strip().lower()] = value.strip().lower()
    lines = []
    for ident, name in BUILT_IN:
        try:
            data = bytes.fromhex(values.get(name, ""))
        except ValueError:
            data = b""
        if not data or hashlib.sha256(data).hexdigest() != sums.get(name):
            say(False, "%s is missing or does not match its checksum; built-in keys unchanged" % name)
            return 1
        lines.append("    {Id::%s, {%s}}," % (ident, ", ".join("0x%02x" % b for b in data)))
    text = "// Written by tools/make-builtin-keys.py. Never commit this file.\n" + "\n".join(lines) + "\n"
    old = open(OUT).read() if os.path.exists(OUT) else None
    if old != text:
        os.makedirs(os.path.dirname(OUT), exist_ok=True)
        with open(OUT, "w") as f:
            f.write(text)
        touch_source()
    say(quiet, "%d built-in keys ready" % len(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
