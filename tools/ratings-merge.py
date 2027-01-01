#!/usr/bin/env python3
import os
import sys


def read(path):
    header, rows = [], {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line.strip():
                continue
            if line.startswith("#"):
                header.append(line)
            else:
                rows[line.split("\t", 1)[0]] = line
    return header, rows


def main():
    if len(sys.argv) != 4:
        print("usage: ratings-merge.py OLD NEW OUT", file=sys.stderr)
        return 2
    _, old = read(sys.argv[1])
    header, new = read(sys.argv[2])
    if not header or len(new) * 2 < len(old):
        print(f"{sys.argv[2]}: {len(new)} title IDs against {len(old)} before: not used", file=sys.stderr)
        return 4
    kept = {t: line for t, line in old.items() if t not in new}
    rows = {**kept, **new}
    tmp = sys.argv[3] + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(header + [rows[t] for t in sorted(rows)]) + "\n")
    os.replace(tmp, sys.argv[3])
    print(f"{len(rows)} title IDs: {len(new)} fresh, {len(kept)} kept from before", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
