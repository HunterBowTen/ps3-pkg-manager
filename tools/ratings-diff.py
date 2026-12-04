#!/usr/bin/env python3
import sys

COLUMNS = ("title_id", "critic", "critic_n", "flags", "user", "user_n", "pop", "stars", "votes", "year", "genres")
SHOWN = ("critic", "user", "pop", "year", "genres")


def rows(path):
    out = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            cells = line.rstrip("\n").split("\t")
            out[cells[0]] = dict(zip(COLUMNS, cells + [""] * (len(COLUMNS) - len(cells))))
    return out


def main():
    if len(sys.argv) != 3:
        print("usage: ratings-diff.py OLD NEW", file=sys.stderr)
        return 2
    old, new = rows(sys.argv[1]), rows(sys.argv[2])
    added = sorted(set(new) - set(old))
    removed = sorted(set(old) - set(new))
    changed = sorted(t for t in set(old) & set(new) if old[t] != new[t])
    if not (added or removed or changed):
        print("No title's ratings changed.")
        return 3
    by_column = {c: 0 for c in COLUMNS[1:]}
    for t in changed:
        for c in COLUMNS[1:]:
            by_column[c] += old[t][c] != new[t][c]
    print(f"{len(new)} title IDs (was {len(old)}): {len(added)} added, {len(removed)} removed, {len(changed)} changed.\n")
    if changed:
        print("| Column | Titles changed |\n| --- | --- |")
        for c, n in by_column.items():
            if n:
                print(f"| {c} | {n} |")
        print()
        listed = [t for t in changed if any(old[t][c] != new[t][c] for c in SHOWN)]
        if listed:
            print("<details><summary>Changes in critic, user, popularity, year or genres</summary>\n")
            print("| Title ID | " + " | ".join(SHOWN) + " |\n| --- |" + " --- |" * len(SHOWN))
            for t in listed[:300]:
                cells = [old[t][c] if old[t][c] == new[t][c] else f"{old[t][c] or '-'} → {new[t][c] or '-'}" for c in SHOWN]
                print(f"| {t} | " + " | ".join(cells) + " |")
            if len(listed) > 300:
                print(f"\n…and {len(listed) - 300} more.")
            print("\n</details>\n")
    if added:
        print(f"Added: {', '.join(added[:100])}{' …' if len(added) > 100 else ''}\n")
    if removed:
        print(f"Removed: {', '.join(removed[:100])}{' …' if len(removed) > 100 else ''}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
