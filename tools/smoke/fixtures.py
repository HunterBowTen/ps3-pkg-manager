import os
import sys

out, port = sys.argv[1], sys.argv[2]
www = os.path.join(out, "www")
lists = os.path.join(out, "lists")
usb = os.path.join(out, "usb", "usb0")
for d in (www, lists, usb):
    os.makedirs(d, exist_ok=True)

sizes = [2, 12, 1]
rows = []
for i, mb in enumerate(sizes):
    data = b"\x7fPKG" + os.urandom(mb * 1024 * 1024 - 4)
    with open(os.path.join(www, f"T{i}.pkg"), "wb") as f:
        f.write(data)
    title_id = f"NPUB9000{i}"
    content_id = f"UP0000-{title_id}_00-000000000000000{i}"
    rows.append(f"{content_id};0;Test Title {i};A local test package.;;http://127.0.0.1:{port}/T{i}.pkg;{len(data)};")

with open(os.path.join(lists, "pkgi_games.txt"), "w") as f:
    f.write("\n".join(rows) + "\n")

with open(os.path.join(usb, "pkg-manager-sources.json"), "w") as f:
    f.write('{"DLC": "http://127.0.0.1:%s/dlc.txt", "demos": "https://example.invalid/demos.txt"}\n' % port)
