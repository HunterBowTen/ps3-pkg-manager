#!/usr/bin/env python3
import hashlib
import pathlib
import sys

MANIFEST = "SOURCES.sha256"


def sources(shader_dir):
    return sorted(p for p in shader_dir.iterdir() if p.suffix in (".vcg", ".fcg"))


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main(argv):
    if len(argv) != 3 or argv[1] not in ("check", "record"):
        print("usage: ps3-shaders.py check|record <shader dir>", file=sys.stderr)
        return 2
    shader_dir = pathlib.Path(argv[2])
    manifest = shader_dir / "compiled" / MANIFEST
    current = {p.name: digest(p) for p in sources(shader_dir)}
    if argv[1] == "record":
        manifest.write_text("".join(f"{h}  {n}\n" for n, h in sorted(current.items())))
        return 0
    recorded = {}
    if manifest.exists():
        for line in manifest.read_text().splitlines():
            h, _, n = line.partition("  ")
            recorded[n] = h
    stale = sorted(n for n in current.keys() | recorded.keys() if current.get(n) != recorded.get(n))
    if stale:
        print(f"shaders: {', '.join(stale)} changed since {shader_dir}/compiled/ was made.\n"
              "  Compile them again with Cg (the Docker image) and commit the result:\n"
              "    PS3_BUILD=docker tools/build-ps3.sh update-shaders", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
