#!/usr/bin/env python3
import argparse
import concurrent.futures as cf
import datetime
import difflib
import hashlib
import json
import math
import os
import re
import sys
import threading
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request

UA = "Mozilla/5.0 (Macintosh; Intel Mac OS X 14_0) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/130 Safari/537.36"
CHIHIRO = "https://store.playstation.com/store/api/chihiro/00_09_000/container/"
MC = "https://backend.metacritic.com"
STORES = {"UP": "US/en", "EP": "GB/en", "JP": "JP/ja", "HP": "HK/en", "KP": "KR/ko"}
MC_PLATFORMS = {
    "ps3": (1500000113, "playstation-3"),
    "ps2": (1500000094, "playstation-2"),
    "ps1": (1500000078, "playstation"),
    "psp": (1500000109, "psp"),
}


class Fetcher:
    def __init__(self, cache_dir, refresh, rate, max_age_days=0):
        self.cache_dir = cache_dir
        self.refresh = refresh
        self.max_age_days = max_age_days
        self.min_gap = 1.0 / rate if rate > 0 else 0
        self.lock = threading.Lock()
        self.next_at = {}
        self.stats = {"cached": 0, "fetched": 0, "failed": 0, "renewed": 0}
        os.makedirs(cache_dir, exist_ok=True)

    def _path(self, url):
        h = hashlib.sha1(url.encode()).hexdigest()
        return os.path.join(self.cache_dir, h[:2], h + ".json")

    def _wait(self, host):
        with self.lock:
            now = time.monotonic()
            at = max(now, self.next_at.get(host, 0))
            self.next_at[host] = at + self.min_gap
        if at > now:
            time.sleep(at - now)

    def expired(self, url, path):
        if not self.max_age_days:
            return False
        spread = 0.5 + int(hashlib.sha1(url.encode()).hexdigest()[:8], 16) / 0xFFFFFFFF
        return time.time() - os.path.getmtime(path) > self.max_age_days * spread * 86400

    def json(self, url):
        path = self._path(url)
        renew = False
        if not self.refresh and os.path.exists(path):
            if not self.expired(url, path):
                with open(path, encoding="utf-8") as f:
                    self.stats["cached"] += 1
                    return json.load(f)
            renew = True
        host = urllib.parse.urlsplit(url).netloc
        data = None
        for attempt in range(5):
            self._wait(host)
            try:
                req = urllib.request.Request(url, headers={"User-Agent": UA, "Accept": "application/json"})
                with urllib.request.urlopen(req, timeout=30) as r:
                    data = json.loads(r.read().decode("utf-8"))
                break
            except urllib.error.HTTPError as e:
                if e.code in (400, 404, 410):
                    data = {"_status": e.code}
                    break
                time.sleep(2 ** attempt * (5 if e.code in (403, 429) else 1))
            except Exception:
                time.sleep(2 ** attempt)
        if data is None:
            self.stats["failed"] += 1
            if renew:
                with open(path, encoding="utf-8") as f:
                    return json.load(f)
            return None
        self.stats["fetched"] += 1
        self.stats["renewed"] += renew
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = path + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f)
        os.replace(tmp, path)
        return data


def read_text(src):
    if re.match(r"https?://", src):
        req = urllib.request.Request(src, headers={"User-Agent": UA})
        with urllib.request.urlopen(req, timeout=60) as r:
            return r.read().decode("utf-8", "replace")
    with open(os.path.expanduser(src), encoding="utf-8", errors="replace") as f:
        return f.read()


PLACEHOLDER = re.compile(r"^\s*(\(no name found\).*|this file is no longer needed\b.*)$", re.I)


def list_name(name):
    name = name.strip().strip('"')
    return "" if PLACEHOLDER.match(name) else name


def parse_list(text):
    out = []
    t = text.lstrip("﻿").strip()
    if t.startswith("{"):
        data = json.loads(t)
        entries = data.get("DATA", data)
        for url, e in (entries.items() if isinstance(entries, dict) else []):
            if isinstance(e, dict):
                out.append({"content_id": e.get("content_id", ""), "title_id": e.get("title_id", ""),
                            "name": list_name(e.get("name", "")), "region": e.get("region", "")})
        return out
    lines = t.splitlines()
    if lines and "\t" in lines[0]:
        head = [h.strip().lower() for h in lines[0].split("\t")]
        col = {h: i for i, h in enumerate(head)}
        cid_at, name_at = col.get("content id", col.get("contentid", 5)), col.get("name", 2)
        region_at = col.get("region", 1)
        for line in lines[1:]:
            parts = line.split("\t")
            cid = parts[cid_at].strip() if len(parts) > cid_at else ""
            if not re.match(r"^[A-Z]{2}\d{4}-[A-Z]{4}\d{5}_\d{2}-", cid):
                continue
            out.append({"content_id": cid, "title_id": cid[7:16],
                        "name": list_name(parts[name_at]) if len(parts) > name_at else "",
                        "region": parts[region_at].strip() if len(parts) > region_at else ""})
        return out
    for line in lines:
        if not line or line.startswith(("#", ";")) or line.lower().startswith("contentid"):
            continue
        parts = line.split(";") if line.count(";") >= 3 else line.split(",")
        cid = parts[0].strip()
        if not re.match(r"^[A-Z]{2}\d{4}-[A-Z]{4}\d{5}_\d{2}-", cid):
            continue
        out.append({"content_id": cid, "title_id": cid[7:16], "name": list_name(parts[2]) if len(parts) > 2 else "",
                    "region": ""})
    return out


def lists_from_config(path):
    cfg = json.loads(read_text(path))
    urls = cfg.get("PREFERENCES", {}).get("CONTENT_URLS", {})
    keep = ("games", "PS1", "PS2", "PSP", "demos")
    return [u for k, u in urls.items() if k in keep and u]


SAVED_LISTS = ("GAMES", "PS1", "PS2", "PSP", "OTHER", "DEMOS")


def saved_lists(data_dir):
    folder = os.path.join(os.path.expanduser(data_dir), "ContentJSONs")
    paths = [os.path.join(folder, name + ".web.json") for name in SAVED_LISTS]
    return [p for p in paths if os.path.exists(p)]


def disc_platform(serial):
    kind, number = serial[:4], int(serial[4:]) if serial[4:].isdigit() else 0
    if kind == "SCUS":
        return "ps2" if 97000 <= number < 98000 else "ps1"
    if kind in ("SLUS", "SLPS"):
        return "ps2" if 20000 <= number < 80000 else "ps1"
    if kind in ("SLES", "SCES"):
        return "ps2" if 50000 <= number < 60000 else "ps1"
    if kind == "SCPS":
        return "ps2" if 11000 <= number < 20000 or 50000 <= number < 60000 else "ps1"
    if kind == "SLPM":
        return "ps2" if 55000 <= number < 80000 else "ps1"
    return "ps2"


def platform_of(title_id):
    if title_id[:2] in ("UL", "UC"):
        return "psp"
    if title_id[:2] in ("SL", "SC"):
        return disc_platform(title_id)
    if title_id[:2] != "NP":
        return "ps3"
    kind = title_id[3:4]
    if kind in ("C", "D"):
        return "ps2"
    if kind in ("E", "I", "J") or title_id[:4] == "NPEF":
        return "ps1"
    if kind in ("Z", "G", "H"):
        return "psp"
    return "ps3"


ROMAN = {"i": "1", "ii": "2", "iii": "3", "iv": "4", "v": "5", "vi": "6", "vii": "7", "viii": "8", "ix": "9",
         "x": "10", "xi": "11", "xii": "12", "xiii": "13"}
TAGS = re.compile(r"\s*[\(\[][^\)\]]*[\)\]]")
NOISE = re.compile(r"\b(the|a|an|edition|full game|digital|psn|ps3|ps2|psp|playstation\s*\d?|hd|remaster(ed)?|"
                   r"classic|classics|game|version|trial|demo|bundle)\b")


def norm(name, drop_noise=False):
    s = re.sub(r"[™®©℠]", "", name)
    s = unicodedata.normalize("NFKD", s).encode("ascii", "ignore").decode().lower()
    s = TAGS.sub(" ", s)
    s = s.replace("&", " and ").replace("'", "")
    s = re.sub(r"[^a-z0-9]+", " ", s)
    words = [ROMAN.get(w, w) for w in s.split()]
    s = " ".join(words)
    if drop_noise:
        s = NOISE.sub(" ", s)
    return re.sub(r"\s+", " ", s).strip()


EDITION = re.compile(
    r"\s*(?:[-:–]\s*)?\b(?:(?:digital\s+)?deluxe|gold|complete|ultimate|special|collector'?s|limited|definitive|"
    r"standard|premium|anniversary|legendary|platinum|game of the year|goty)(?:\s+edition)?\s*$"
    r"|\s*(?:[-:–]\s*)?\bdirector'?s cut\s*$|\s*(?:[-:–]\s*)?\b(?:full game|demo|trial|bundle)\s*$", re.I)
DEMO = re.compile(r"\b(demo|trial|beta)\b|체험판|体験版", re.I)


def is_demo(name):
    return bool(DEMO.search(name.replace("Trial to Full", "").replace("trial to full", "")))


def strip_editions(name):
    s = TAGS.sub("", name.replace("™", "").replace("®", "")).strip()
    for _ in range(3):
        t = EDITION.sub("", s).strip(" -:–")
        if t == s:
            break
        s = t
    return s


CJK = re.compile(r"[぀-ヿ一-鿿가-힯]")


def is_latin(name):
    return bool(re.search(r"[A-Za-z]{3}", name)) and not CJK.search(name)


def keys_for(name):
    out = []
    shortest = 4 if CJK.search(name) else 1
    for k in (norm(name), norm(name, True), norm(strip_editions(name), True)):
        if len(k) >= shortest and k not in out:
            out.append(k)
    return out


def digits(key):
    return re.findall(r"\d+", key)


def fuzzy_ok(a, b):
    return digits(a) == digits(b) and difflib.SequenceMatcher(None, a, b).ratio() >= 0.92


def store_entry(fetch, cid):
    store = STORES.get(cid[:2])
    if not store:
        return None
    data = fetch.json(CHIHIRO + store + "/999/" + cid)
    if data is None:
        return None
    if "_status" in data or not data.get("id"):
        return {"found": False}
    sr = data.get("star_rating") or {}
    stars = [0] * 5
    for c in sr.get("count") or []:
        if 1 <= int(c.get("star", 0)) <= 5:
            stars[int(c["star"]) - 1] = int(c.get("count", 0))
    genres = (((data.get("metadata") or {}).get("genre") or {}).get("values")) or []
    return {
        "found": True,
        "name": data.get("name", ""),
        "score": float(sr["score"]) if sr.get("score") else None,
        "votes": int(sr.get("total") or 0),
        "stars": stars,
        "release_date": (data.get("release_date") or "")[:10],
        "genres": genres,
        "platforms": data.get("playable_platform") or [],
    }


def build_store(fetch, titles, workers):
    out = {}
    cids = sorted({t["content_id"] for t in titles if t["content_id"]})
    done = 0
    with cf.ThreadPoolExecutor(workers) as ex:
        for cid, e in zip(cids, ex.map(lambda c: store_entry(fetch, c), cids)):
            done += 1
            if done % 250 == 0:
                print(f"  store {done}/{len(cids)}", file=sys.stderr)
            if e is not None:
                out[cid] = e
    return out


def mc_catalogue(fetch, platform):
    pid = MC_PLATFORMS[platform][0]
    games = {}
    for sort in ("-metaScore", "-popularityCount"):
        offset, total = 0, None
        rank = 0
        while total is None or offset < total:
            url = (f"{MC}/finder/metacritic/web?sortBy={sort}&productType=games&gamePlatformIds={pid}"
                   f"&offset={offset}&limit=50")
            data = fetch.json(url)
            if not data or "data" not in data:
                break
            total = data["data"].get("totalResults", 0)
            items = data["data"].get("items") or []
            if not items:
                break
            for it in items:
                rank += 1
                g = games.setdefault(it["slug"], it)
                if sort == "-popularityCount":
                    g["_popularity_rank"] = rank
            offset += len(items)
    return games


def mc_details(fetch, slug, platform):
    pslug = MC_PLATFORMS[platform][1]
    pid = MC_PLATFORMS[platform][0]
    prod = fetch.json(f"{MC}/games/metacritic/{urllib.parse.quote(slug)}/web?componentName=product")
    user = fetch.json(f"{MC}/reviews/metacritic/user/games/{urllib.parse.quote(slug)}/platform/{pslug}/stats/web")
    if prod is None or user is None:
        return None
    item = (prod.get("data") or {}).get("item") or {}
    crit = {}
    release = item.get("releaseDate") or ""
    for p in item.get("platforms") or []:
        if p.get("id") == pid:
            crit = p.get("criticScoreSummary") or {}
            release = p.get("releaseDate") or release
    u = (user.get("data") or {}).get("item") or {}
    lead = item.get("criticScoreSummary") or {}
    lead_platform = (item.get("platform") or {}).get("name") if isinstance(item.get("platform"), dict) else item.get("platform")
    other = {}
    if crit.get("score") is None and lead.get("score") is not None:
        other = {"other_metascore": lead.get("score"), "other_critics": lead.get("reviewCount") or 0,
                 "other_platform": lead_platform or ""}
    return {
        **other,
        "metascore": crit.get("score"),
        "critics": crit.get("reviewCount") or 0,
        "user_score": u.get("score"),
        "users": u.get("reviewCount") or 0,
        "release_date": release,
        "must_play": bool(item.get("mustPlay")),
        "genres": [g.get("name") for g in item.get("genres") or [] if g.get("name")],
    }


MC_NAMES = {"ps3": "PlayStation 3", "ps2": "PlayStation 2", "ps1": "PlayStation", "psp": "PSP"}


def best_match(name, candidates):
    tkeys = keys_for(name)
    ckeys = {slug: keys_for(title) for slug, title in candidates.items()}
    for i, k in enumerate(tkeys):
        for slug, ks in ckeys.items():
            if k in ks:
                return slug, ("exact" if i == 0 and ks[0] == k else "loose")
    k = tkeys[-1] if tkeys else ""
    if len(k) >= 6:
        for slug, ks in ckeys.items():
            if fuzzy_ok(k, ks[-1]):
                return slug, "fuzzy:%.2f" % difflib.SequenceMatcher(None, k, ks[-1]).ratio()
    return None


def search_candidates(fetch, name, platform):
    q = strip_editions(name)
    if not re.search(r"[A-Za-z]{2}", q):
        return {}, {}
    url = (f"{MC}/finder/metacritic/search/{urllib.parse.quote(q, safe='')}/web"
           f"?mcoTypeId=13&offset=0&limit=10")
    data = fetch.json(url)
    items = ((data or {}).get("data") or {}).get("items") or []
    items = [i for i in items if MC_NAMES[platform] in [p.get("name") for p in i.get("platforms") or []]]
    return {i["slug"]: i["title"] for i in items}, {i["slug"]: i for i in items}


def names_of(titles):
    out = {}
    for t in titles:
        if t["title_id"]:
            names = out.setdefault(t["title_id"], [])
            if t["name"] and t["name"] not in names:
                names.append(t["name"])
    return {tid: sorted(names, key=lambda n: not is_latin(n)) or [""] for tid, names in out.items()}


MAX_NAMES = 6


def is_container(names):
    return len({norm(n, True) for n in names if is_latin(n)}) > MAX_NAMES


def same_game(a, b):
    a, b = norm(a, True), norm(b, True)
    return a in b or b in a or difflib.SequenceMatcher(None, a, b).ratio() >= 0.6


def match_titles(fetch, titles, catalogues, workers):
    by_platform = {p: {slug: g["title"] for slug, g in games.items()} for p, games in catalogues.items()}
    index = {}
    for p, cands in by_platform.items():
        idx = {}
        for slug, title in cands.items():
            for k in keys_for(title):
                idx.setdefault(k, slug)
        index[p] = idx
    out, missing = {}, {}
    for tid, names in names_of(titles).items():
        platform = platform_of(tid)
        if platform not in index or is_container(names):
            continue
        hits = [(not same_game(names[0], name), i > 0, index[platform][k]) for name in names for i, k in enumerate(keys_for(name)) if k in index[platform]]
        if hits:
            _, loose, slug = min(hits, key=lambda h: h[:2])
            out[tid] = (platform, slug, "loose" if loose else "exact")
        else:
            missing[tid] = (platform, [n for n in names if is_latin(n)][:3] or names[:1])
    print(f"  matched by catalogue: {len(out)}, searching for {len(missing)}", file=sys.stderr)

    def look(item):
        tid, (platform, names) = item
        for name in names:
            cands, raw = search_candidates(fetch, name, platform)
            hit = best_match(name, cands) if cands else None
            if hit:
                return tid, platform, hit, raw
        return tid, platform, None, {}

    with cf.ThreadPoolExecutor(workers) as ex:
        for i, (tid, platform, hit, raw) in enumerate(ex.map(look, missing.items()), 1):
            if i % 500 == 0:
                print(f"  search {i}/{len(missing)}", file=sys.stderr)
            if hit:
                catalogues[platform].setdefault(hit[0], raw[hit[0]])
                out[tid] = (platform, hit[0], "search-" + hit[1])
    return out


def build_metacritic(fetch, titles, workers):
    platforms = sorted({platform_of(t["title_id"]) for t in titles if t["title_id"]})
    catalogues = {}
    for p in platforms:
        catalogues[p] = mc_catalogue(fetch, p)
        print(f"  metacritic {p}: {len(catalogues[p])} games", file=sys.stderr)
    matches = match_titles(fetch, titles, catalogues, workers)
    wanted = sorted({(p, s) for p, s, _ in matches.values()})
    details = {}
    with cf.ThreadPoolExecutor(workers) as ex:
        for i, (key, d) in enumerate(zip(wanted, ex.map(lambda ps: mc_details(fetch, ps[1], ps[0]), wanted)), 1):
            if i % 200 == 0:
                print(f"  metacritic details {i}/{len(wanted)}", file=sys.stderr)
            details[key] = d
    games, by_title = {}, {}
    for (p, slug) in wanted:
        d = details.get((p, slug))
        if d is None:
            continue
        g = catalogues[p][slug]
        games[f"{slug}@{p}"] = dict(title=g["title"], slug=slug, platform=p,
                                    popularity_rank=g.get("_popularity_rank"),
                                    platform_games=len(catalogues[p]), **d)
    names = {tid: ns[0] for tid, ns in names_of(titles).items()}
    for tid, (p, slug, method) in sorted(matches.items()):
        if f"{slug}@{p}" in games:
            by_title[tid] = {"game": f"{slug}@{p}", "match": method, "name": names.get(tid, "")}
            if is_demo(names.get(tid, "")):
                by_title[tid]["demo"] = True
    return games, by_title


GENERIC_LABEL = re.compile(r"^(0+|[A-Z]*0{6,}\d*|FULLGAME\w*|GAME0+\d*)$")


def region_groups(titles):
    parent = {}
    all_names = names_of(titles)
    containers = {tid for tid, names in all_names.items() if is_container(names)}

    def find(x):
        while parent.setdefault(x, x) != x:
            parent[x] = parent[parent[x]]
            x = parent[x]
        return x

    def union(a, b):
        parent[find(a)] = find(b)

    def label_key(t):
        cid = t["content_id"]
        label = cid[20:] if len(cid) >= 36 else ""
        if not label or GENERIC_LABEL.match(label):
            return None
        return (platform_of(t["title_id"]), is_demo(t["name"]), cid[2:6], label)

    per_region = {}
    for t in titles:
        k = label_key(t)
        if k and t["title_id"]:
            per_region.setdefault((k[2:], t["content_id"][:2]), set()).add(t["title_id"])
    reused = {k for (k, _), tids in per_region.items() if len(tids) > 1}
    latin = is_latin
    by_label = {}
    for t in titles:
        tid = t["title_id"]
        if not tid:
            continue
        find(tid)
        if tid in containers:
            continue
        k = label_key(t)
        if k and k[2:] not in reused:
            by_label.setdefault(k, []).append(t)
        key = norm(t["name"], True)
        if latin(t["name"]) and len(key) >= 4 and same_game(all_names[tid][0], t["name"]):
            union(tid, ("name", platform_of(tid), is_demo(t["name"]), key))
    for k, ts in by_label.items():
        first = ts[0]
        for t in ts[1:]:
            a, b = norm(first["name"], True), norm(t["name"], True)
            if latin(first["name"]) and latin(t["name"]) and (
                    digits(a) != digits(b) or difflib.SequenceMatcher(None, a, b).ratio() < 0.6):
                continue
            union(first["title_id"], t["title_id"])
    groups = {}
    for t in titles:
        if t["title_id"]:
            groups.setdefault(find(t["title_id"]), set()).add(t["title_id"])
    return {tid: g for g in groups.values() for tid in g}


def share_store_ratings(titles, items):
    groups = region_groups(titles)
    cids_of = {}
    for t in titles:
        if t["content_id"]:
            cids_of.setdefault(t["title_id"], []).append(t["content_id"])
    shared = 0
    for t in titles:
        cid = t["content_id"]
        if not cid or (items.get(cid) or {}).get("votes"):
            continue
        best = None
        for tid in groups.get(t["title_id"], ()):
            for other in cids_of.get(tid, ()):
                e = items.get(other) or {}
                if e.get("votes") and (best is None or e["votes"] > items[best]["votes"]):
                    best = other
        if best:
            e = dict(items.get(cid) or {"found": False})
            for k in ("score", "votes", "stars"):
                e[k] = items[best][k]
            if not e.get("genres"):
                e["genres"] = items[best].get("genres", [])
            e["rating_from"] = best
            items[cid] = e
            shared += 1
    return shared


def share_metacritic(titles, by_title):
    groups = region_groups(titles)
    names = {tid: ns[0] for tid, ns in names_of(titles).items()}
    shared = 0
    for tid in names:
        if not tid or tid in by_title:
            continue
        donors = [o for o in groups.get(tid, ()) if o in by_title and not by_title[o]["match"].startswith("region")]
        if donors:
            d = by_title[sorted(donors)[0]]
            by_title[tid] = {"game": d["game"], "match": "region:" + sorted(donors)[0], "name": names[tid]}
            if is_demo(names[tid]):
                by_title[tid]["demo"] = True
            shared += 1
    return shared


GENRE_KEYS = ("action", "adventure", "shooter", "rpg", "racing", "sports", "fighting", "platformer",
              "puzzle", "strategy", "simulation", "music", "party", "horror")
GENRE_RULES = (
    ("platformer", "platformer"), ("beat-'em-up", "fighting"), ("fighting", "fighting"), ("対戦格闘", "fighting"),
    ("格闘", "fighting"), ("shoot", "shooter"), ("fps", "shooter"), ("light gun", "shooter"),
    ("シューティング", "shooter"), ("rpg", "rpg"), ("role-playing", "rpg"), ("roguelike", "rpg"),
    ("ロールプレイング", "rpg"), ("racing", "racing"), ("レース", "racing"), ("driving", "racing"),
    ("soccer", "sports"), ("football", "sports"), ("basketball", "sports"), ("baseball", "sports"),
    ("hockey", "sports"), ("golf", "sports"), ("tennis", "sports"), ("wrestling", "sports"),
    ("skate", "sports"), ("snowboard", "sports"), ("sports", "sports"), ("スポーツ", "sports"),
    ("puzzle", "puzzle"), ("パズル", "puzzle"), ("tactics", "strategy"), ("strategy", "strategy"),
    ("tower defense", "strategy"), ("4x", "strategy"), ("ストラテジー", "strategy"), ("simulat", "simulation"),
    ("sim", "simulation"), ("tycoon", "simulation"), ("シミュレーション", "simulation"),
    ("シミュレーター", "simulation"), ("rhythm", "music"), ("music", "music"), ("音楽", "music"),
    ("party", "party"), ("board", "party"), ("trivia", "party"), ("card", "party"), ("ボード", "party"),
    ("horror", "horror"), ("survival", "horror"), ("adventure", "adventure"), ("point-and-click", "adventure"),
    ("visual novel", "adventure"), ("アドベンチャー", "adventure"), ("action", "action"), ("arcade", "action"),
    ("アクション", "action"),
)


def genre_keys(names, limit=3):
    out = []
    for n in names:
        low = (n or "").lower()
        for sub, key in GENRE_RULES:
            if sub in low:
                if key not in out:
                    out.append(key)
                break
    if "action" in out and len(out) > 1:
        out.remove("action")
        out.append("action")
    return out[:limit]


def user_score(mc_user, mc_users, stars, votes, prior=65.0, weight=25):
    total, n = prior * weight, weight
    if mc_user is not None and mc_users:
        total += mc_user * 10 * mc_users
        n += mc_users
    if stars and votes:
        total += (stars - 1) * 25 * votes
        n += votes
    if n == weight:
        return 0
    return max(1, min(100, round(total / n)))


def popularity(counts):
    ratios = sorted(c[0] / c[1] for c in counts.values() if c[0] > 0 and c[1] > 0)
    rate = ratios[len(ratios) // 2] if ratios else 1.0
    audience = {t: math.log1p(c[0] + rate * c[1]) for t, c in counts.items() if c[0] > 0 or c[1] > 0}
    out = {t: 0 for t in counts}
    if not audience:
        return out
    low, high = min(audience.values()), max(audience.values())
    for t, v in audience.items():
        out[t] = 100 if high == low else 1 + round(99 * (v - low) / (high - low))
    return out


def compact_rows(titles, store_items, mc_games, mc_titles):
    cids_of = {}
    names = {tid: ns[0] for tid, ns in names_of(titles).items()}
    for t in titles:
        if t["title_id"]:
            if t["content_id"]:
                cids_of.setdefault(t["title_id"], []).append(t["content_id"])
    rows = {}
    for tid, name in names.items():
        store = None
        for cid in cids_of.get(tid, ()):
            e = store_items.get(cid) or {}
            if e.get("votes") and (store is None or e["votes"] > store["votes"]):
                store = e
        m = mc_titles.get(tid)
        g = mc_games.get(m["game"]) if m else None
        if not store and not g:
            continue
        flags = ""
        critic, critic_n = 0, 0
        if g and g.get("metascore") is not None:
            critic, critic_n = g["metascore"], g.get("critics", 0)
        elif g and g.get("other_metascore") is not None:
            critic, critic_n, flags = g["other_metascore"], g.get("other_critics", 0), flags + "O"
        if g and g.get("must_play"):
            flags += "M"
        if (m and m.get("demo")) or is_demo(name):
            flags += "D"
        if store and store.get("rating_from"):
            flags += "S"
        mc_user = g.get("user_score") if g else None
        mc_users = (g.get("users") or 0) if g else 0
        stars = store["score"] if store and store.get("score") else 0
        votes = store["votes"] if store else 0
        year = ""
        for d in ((g or {}).get("release_date"), (store or {}).get("release_date")):
            if d and re.match(r"^\d{4}", d) and d[:4] > "1990":
                year = d[:4]
                break
        genres = genre_keys(((g or {}).get("genres") or []) + ((store or {}).get("genres") or []))
        rows[tid] = {
            "title_id": tid, "critic": critic, "critic_n": critic_n, "flags": flags,
            "user": user_score(mc_user, mc_users, stars, votes), "user_n": mc_users + votes,
            "stars": round(stars * 100), "votes": votes, "year": int(year or 0), "genres": genres,
            "_platform": platform_of(tid), "_mc_users": mc_users,
        }
    for p in {r["_platform"] for r in rows.values()}:
        rs = {r["title_id"]: r for r in rows.values() if r["_platform"] == p}
        pops = popularity({t: (r["votes"], r["_mc_users"]) for t, r in rs.items()})
        for t, r in rs.items():
            r["pop"] = pops[t]
    return rows


COLUMNS = ("title_id", "critic", "critic_n", "flags", "user", "user_n", "pop", "stars", "votes", "year", "genres")


def write_compact(path, rows, generated):
    lines = [f"# pkg-manager-ratings 1\tgenerated={generated}\tsources=Metacritic,PlayStation Store",
             "# " + "\t".join(COLUMNS)]
    for tid in sorted(rows):
        r = rows[tid]
        lines.append("\t".join(",".join(r[c]) if c == "genres" else str(r[c]) for c in COLUMNS))
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, path)


def write_json(path, data):
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1, sort_keys=True)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser(description="Builds the PS Store and Metacritic rating maps for the titles in the content lists.")
    ap.add_argument("--list", action="append", default=[], help="content list path or URL (repeatable)")
    ap.add_argument("--data", action="append", default=[], metavar="DIR",
                    help="PKG Manager data folder: the game and demo lists it saved are read (repeatable)")
    ap.add_argument("--config", help="PKG Manager config.json: its CONTENT_URLS are read")
    ap.add_argument("-o", "--out", default="build/ratings")
    ap.add_argument("--only", choices=("store", "metacritic", "none"),
                    help="build one map (none: only --compact, from the maps already in --out)")
    ap.add_argument("--compact", help="also write the app's ratings.tsv here (e.g. assets/ratings.tsv)")
    ap.add_argument("--refresh", action="store_true", help="ask again instead of using the cache")
    ap.add_argument("--max-age", type=float, default=0, metavar="DAYS",
                    help="ask again for cached answers older than about DAYS (each URL 0.5-1.5 times it)")
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--rate", type=float, default=4.0, help="requests per second per host")
    a = ap.parse_args()

    for d in a.data:
        if not saved_lists(d):
            ap.error(f"no saved lists in {d}: open the app once so that it downloads them")
    sources = list(a.list) + [p for d in a.data for p in saved_lists(d)] + (lists_from_config(a.config) if a.config else [])
    if not sources:
        ap.error("give --list, --data or --config")
    titles = []
    for s in sources:
        got = parse_list(read_text(s))
        print(f"{s}: {len(got)} titles", file=sys.stderr)
        titles += got
    os.makedirs(a.out, exist_ok=True)
    fetch = Fetcher(os.path.join(a.out, "cache"), a.refresh, a.rate, a.max_age)
    now = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")

    if a.only in (None, "store"):
        items = build_store(fetch, titles, a.workers)
        own = sum(1 for e in items.values() if e.get("votes"))
        shared = share_store_ratings(titles, items)
        print(f"  store: {own} rated, {shared} more from another region of the game", file=sys.stderr)
        write_json(os.path.join(a.out, "ps-store.json"),
                   {"source": "PlayStation Store", "generated": now, "items": items})
        rated = sum(1 for e in items.values() if e.get("votes"))
        print(f"ps-store.json: {len(items)} content IDs, {rated} with a player rating", file=sys.stderr)
    if a.only in (None, "metacritic"):
        games, by_title = build_metacritic(fetch, titles, a.workers)
        shared = share_metacritic(titles, by_title)
        print(f"  metacritic: {shared} title IDs from another region of the game", file=sys.stderr)
        write_json(os.path.join(a.out, "metacritic.json"),
                   {"source": "Metacritic", "generated": now, "games": games, "titles": by_title})
        print(f"metacritic.json: {len(by_title)} title IDs matched to {len(games)} games", file=sys.stderr)
    if a.compact:
        with open(os.path.join(a.out, "ps-store.json"), encoding="utf-8") as f:
            store_items = json.load(f)["items"]
        with open(os.path.join(a.out, "metacritic.json"), encoding="utf-8") as f:
            mc = json.load(f)
        rows = compact_rows(titles, store_items, mc["games"], mc["titles"])
        write_compact(a.compact, rows, now)
        print(f"{a.compact}: {len(rows)} title IDs, {os.path.getsize(a.compact) // 1024} KB", file=sys.stderr)
    print(f"requests: {fetch.stats}", file=sys.stderr)


if __name__ == "__main__":
    main()
