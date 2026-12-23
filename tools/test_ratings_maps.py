#!/usr/bin/env python3
import importlib.util
import os
import tempfile
import time
import unittest

_spec = importlib.util.spec_from_file_location(
    "ratings_maps", os.path.join(os.path.dirname(os.path.abspath(__file__)), "ratings-maps.py"))
rm = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(rm)


def title(cid, name):
    return {"content_id": cid, "title_id": cid[7:16], "name": name, "region": ""}


class Names(unittest.TestCase):
    def test_norm_drops_marks_tags_and_roman_numerals(self):
        self.assertEqual(rm.norm("inFAMOUS™ 2 (US)"), "infamous 2")
        self.assertEqual(rm.norm("Final Fantasy XIII (EU)"), "final fantasy 13")
        self.assertEqual(rm.norm("Ratchet & Clank"), "ratchet and clank")

    def test_editions_are_stripped(self):
        self.assertEqual(rm.strip_editions("Assassin's Creed 2 - Deluxe Edition (US)"), "Assassin's Creed 2")
        self.assertEqual(rm.strip_editions("Deus Ex: Human Revolution - Director's Cut (EU)"),
                         "Deus Ex: Human Revolution")
        self.assertIn("deus ex human revolution", rm.keys_for("Deus Ex: Human Revolution - Director's Cut (EU)"))

    def test_subtitles_are_kept(self):
        self.assertNotIn("tokyo twilight ghost hunters",
                         rm.keys_for("Tokyo Twilight Ghost Hunters: Daybreak Special Gigs (EU)"))

    def test_fuzzy_needs_the_same_numbers(self):
        self.assertFalse(rm.fuzzy_ok(rm.norm("Madden NFL 16", True), rm.norm("Madden NFL 13", True)))
        self.assertFalse(rm.fuzzy_ok(rm.norm("Pro Evolution Soccer 2018", True),
                                     rm.norm("Pro Evolution Soccer 2014", True)))
        self.assertTrue(rm.fuzzy_ok(rm.norm("Castlevania Lords of the Shadows 2", True),
                                    rm.norm("Castlevania: Lords of Shadow 2", True)))

    def test_demos(self):
        self.assertTrue(rm.is_demo("Uncharted 2 Among Thieves Demo (EU)"))
        self.assertTrue(rm.is_demo("Flower™ 體驗版 (ASIA)") or rm.is_demo("PixelJunk™ Shooter 체험판 (ASIA)"))
        self.assertFalse(rm.is_demo("Max and The Magic Marker (Trial to Full) (EU)"))

    def test_best_match_prefers_exact(self):
        cands = {"ac": "Assassin's Creed", "ac2": "Assassin's Creed II"}
        self.assertEqual(rm.best_match("Assassin's Creed II (US)", cands), ("ac2", "exact"))
        self.assertEqual(rm.best_match("Assassin's Creed 2 - Deluxe Edition (US)", cands)[0], "ac2")


class Lists(unittest.TestCase):
    def test_json_list(self):
        got = rm.parse_list('{"DATA": {"http://x/a.pkg": {"title_id": "NPUB30638", '
                            '"content_id": "UP1004-NPUB30638_00-PSNREDDEAD2V0004", "name": "RDR (US)"}}}')
        self.assertEqual(got[0]["title_id"], "NPUB30638")

    def test_pkgi_semicolons_and_commas(self):
        semi = "contentid;type;name\nUP9000-NPUA80848_00-UFGLBPKARTING001;1;LBP Karting;;;http://x;1;"
        comma = "UP9000-NPUA80848_00-UFGLBPKARTING001,1,LBP Karting,,,http://x,1,"
        for text in (semi, comma):
            got = rm.parse_list(text)
            self.assertEqual((got[0]["title_id"], got[0]["name"]), ("NPUA80848", "LBP Karting"))

    def test_pkgi_tsv(self):
        text = ("Title ID\tRegion\tName\tPKG direct link\tRAP\tContent ID\tLast Modification Date\n"
                "NPEB00113\tEU\tCall of Duty Classic\thttp://x\tMISSING\tEP0002-NPEB00113_00-CALLOFDUTYCLSCFR\t\n"
                "BAD\tUS\tNo content ID\thttp://x\t\t\t\n")
        got = rm.parse_list(text)
        self.assertEqual(len(got), 1)
        self.assertEqual((got[0]["title_id"], got[0]["name"], got[0]["region"]),
                         ("NPEB00113", "Call of Duty Classic", "EU"))

    def test_tsv_with_a_contentid_header(self):
        got = rm.parse_list("contentid\ttype\tname\tdescription\trap\turl\tsize\tchecksum\n"
                            "EP0002-NPEB00113_00-CALLOFDUTYCLSCFR\t1\tCall of Duty Classic\t\t\thttp://x\t1\t\n")
        self.assertEqual([(t["title_id"], t["name"]) for t in got], [("NPEB00113", "Call of Duty Classic")])

    def test_placeholder_names_are_no_names(self):
        self.assertEqual(rm.list_name("(no name found) JP0106-NPJH50864_00-5139852497316001"), "")
        self.assertEqual(rm.list_name("This file is no longer needed. Re-download the License file"), "")
        self.assertEqual(rm.list_name('"Canabalt"'), "Canabalt")

    def test_names_of_puts_latin_names_first(self):
        ts = [title("JP9000-NPJA90248_00-SOUNDSHAPESDEMO1", "サウンドシェイプ体験版"),
              title("JP9000-NPJA90248_00-SOUNDSHAPESDEMO1", "Sound Shapes Demo"),
              title("JP9000-NPJA00001_00-NONAME0000000001", "")]
        got = rm.names_of(ts)
        self.assertEqual(got["NPJA90248"], ["Sound Shapes Demo", "サウンドシェイプ体験版"])
        self.assertEqual(got["NPJA00001"], [""])

    def test_a_number_left_of_a_japanese_name_is_no_key(self):
        self.assertEqual(rm.keys_for("無双 2"), [])
        self.assertEqual(rm.keys_for("N+"), ["n"])

    def test_saved_lists(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(rm.saved_lists(d), [])
            os.makedirs(os.path.join(d, "ContentJSONs"))
            for name in ("GAMES", "DLC", "OTHER"):
                open(os.path.join(d, "ContentJSONs", name + ".web.json"), "w").close()
            self.assertEqual([os.path.basename(p) for p in rm.saved_lists(d)], ["GAMES.web.json", "OTHER.web.json"])

    def test_classic_and_disc_platforms(self):
        for tid, platform in (("NPEE00008", "ps1"), ("NPEF00131", "ps1"), ("NPUF30033", "ps3"), ("NPUC97123", "ps2"),
                              ("SLUS00713", "ps1"), ("SLUS20591", "ps2"), ("SCUS94154", "ps1"), ("SCUS97128", "ps2"),
                              ("SLES02895", "ps1"), ("SLES50650", "ps2"), ("SLPS25527", "ps2"), ("SLPM86291", "ps1"),
                              ("SCPS15115", "ps2"), ("ULED90040", "psp"), ("BCED00001", "ps3")):
            self.assertEqual(rm.platform_of(tid), platform, tid)

    def test_platforms(self):
        self.assertEqual(rm.platform_of("NPUB30638"), "ps3")
        self.assertEqual(rm.platform_of("NPUD20123"), "ps2")
        self.assertEqual(rm.platform_of("NPUJ00123"), "ps1")
        self.assertEqual(rm.platform_of("NPUZ00123"), "psp")


class Regions(unittest.TestCase):
    def test_same_game_in_two_regions(self):
        ts = [title("UP4040-NPUB30001_00-SWITCHBALL000001", "Switchball (US)"),
              title("EP4040-NPEB00001_00-SWITCHBALL000001", "Switchball (EU)")]
        g = rm.region_groups(ts)
        self.assertEqual(g["NPUB30001"], g["NPEB00001"])

    def test_reused_labels_and_numbers_do_not_join(self):
        ts = [title("UP9000-NPUA00001_00-GODOFWARLIVE0001", "God of War: Game Directors Live Part 1 (US)"),
              title("EP9000-NPEA00001_00-GODOFWARLIVE0001", "God of War: Game Directors Live Part 2 (EU)"),
              title("UP0700-NPUA00002_00-QOREPS3EPISODE01", "Qore Episode 34 (US)"),
              title("UP0700-NPUA00003_00-QOREPS3EPISODE01", "Naruto Demo (US)"),
              title("EP0700-NPEA00004_00-QOREPS3EPISODE01", "Qore Episode 35 (EU)")]
        g = rm.region_groups(ts)
        self.assertNotEqual(g["NPUA00001"], g["NPEA00001"])
        self.assertNotEqual(g["NPUA00002"], g["NPEA00004"])
        self.assertNotEqual(g["NPUA00002"], g["NPUA00003"])

    def test_japanese_names_join_by_label_only(self):
        ts = [title("JP0102-NPJB00001_00-BIOREVELATIONS01", "バイオハザード リベレーションズ (JP)"),
              title("EP0102-NPEB00001_00-BIOREVELATIONS01", "Resident Evil Revelations (EU)"),
              title("JP0106-NPJB00002_00-TRAILSCOLD000001", "英雄伝説 閃の軌跡 PlayStation3 the Best (JP)"),
              title("JP0103-NPJB00003_00-ATELIERSHALLIE01", "シャリーのアトリエ PlayStation3 the Best (JP)")]
        g = rm.region_groups(ts)
        self.assertEqual(g["NPJB00001"], g["NPEB00001"])
        self.assertNotEqual(g["NPJB00002"], g["NPJB00003"])

    def test_a_title_id_with_many_games_joins_nothing(self):
        demos = ["Naruto Storm Demo", "MotorStorm Demo", "Flock Demo", "Dirt 2 Demo", "Vanquish Demo", "Terrover Demo",
                 "Calling All Cars Demo"]
        ts = [title(f"UP9000-NPUA80191_00-DEMO{i}FORQORE0000", n) for i, n in enumerate(demos)]
        ts += [title("UP0700-NPUB90107_00-NARUTOSTORM00001", "Naruto Storm Demo"),
               title("EP9000-NPEA90030_00-MOTORSTORM000001", "MotorStorm Demo")]
        g = rm.region_groups(ts)
        self.assertEqual(g["NPUB90107"], {"NPUB90107"})
        self.assertEqual(g["NPUA80191"], {"NPUA80191"})

    def test_an_unrelated_second_name_joins_nothing(self):
        ts = [title("HP0102-NPHB00157_00-FINALFIGHT000001", "Final Fight: Double Impact"),
              title("HP0102-NPHB00157_00-MOTOGP15COMPACT1", "MotoGP 15 Compact"),
              title("EP4008-NPEB02209_00-MOTOGP15COMPACT2", "MotoGP 15 Compact")]
        self.assertEqual(rm.region_groups(ts)["NPEB02209"], {"NPEB02209"})

    def test_store_rating_is_shared(self):
        ts = [title("UP4040-NPUB30001_00-SWITCHBALL000001", "Switchball (US)"),
              title("EP4040-NPEB00001_00-SWITCHBALL000001", "Switchball (EU)")]
        items = {ts[0]["content_id"]: {"found": True, "score": 4.5, "votes": 100, "stars": [0, 0, 0, 50, 50]},
                 ts[1]["content_id"]: {"found": False}}
        self.assertEqual(rm.share_store_ratings(ts, items), 1)
        self.assertEqual(items[ts[1]["content_id"]]["rating_from"], ts[0]["content_id"])


class CacheAge(unittest.TestCase):
    def test_max_age(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "answer.json")
            with open(path, "w") as f:
                f.write("{}")
            day = 86400
            keep = rm.Fetcher(d, False, 0)
            renew = rm.Fetcher(d, False, 0, max_age_days=1)
            os.utime(path, (time.time() - 100 * day,) * 2)
            self.assertFalse(keep.expired("https://example.org/a", path))
            self.assertTrue(renew.expired("https://example.org/a", path))
            os.utime(path, (time.time() - 2 * day,) * 2)
            self.assertTrue(renew.expired("https://example.org/a", path))
            os.utime(path, (time.time() - 0.4 * day,) * 2)
            self.assertFalse(renew.expired("https://example.org/a", path))
            os.utime(path, (time.time() - day,) * 2)
            due = sum(renew.expired(f"https://example.org/{i}", path) for i in range(400))
            self.assertTrue(100 < due < 300, due)


class Compact(unittest.TestCase):
    def test_user_score(self):
        self.assertEqual(rm.user_score(None, 0, 0, 0), 0)
        self.assertLess(rm.user_score(None, 0, 5.0, 3), 70)
        self.assertEqual(rm.user_score(9.0, 100000, 0, 0), 90)
        self.assertEqual(rm.user_score(None, 0, 5.0, 100000), 100)

    def test_popularity(self):
        pops = rm.popularity({
            "huge_store": (2_000_000, 400),
            "both": (20_000, 18_000),
            "reviews_only": (0, 9_000),
            "small": (50, 2),
            "rate_a": (100, 10), "rate_b": (300, 10),
            "none": (0, 0),
        })
        self.assertEqual(pops["huge_store"], 100)
        self.assertEqual(pops["none"], 0)
        self.assertEqual(pops["small"], 1)
        self.assertGreater(pops["both"], pops["reviews_only"])
        self.assertGreater(pops["reviews_only"], pops["rate_b"])
        self.assertTrue(all(1 <= v <= 100 for t, v in pops.items() if t != "none"))
        self.assertEqual(rm.popularity({"a": (5, 0)}), {"a": 100})
        self.assertEqual(rm.popularity({"a": (0, 0)}), {"a": 0})

    def test_genres(self):
        self.assertEqual(rm.genre_keys(["Action RPG", "Action"]), ["rpg", "action"])
        self.assertEqual(rm.genre_keys(["2D Platformer"]), ["platformer"])
        self.assertEqual(rm.genre_keys(["対戦格闘"]), ["fighting"])
        self.assertEqual(rm.genre_keys(["Auto Racing Sim"]), ["racing"])

    def test_rows_and_file(self):
        ts = [title("UP1004-NPUB30638_00-PSNREDDEAD2V0004", "Red Dead Redemption (US)"),
              title("UP9000-NPUA90001_00-SOMEGAMEDEMO0001", "Some Game Demo (US)")]
        store = {ts[0]["content_id"]: {"found": True, "score": 4.82, "votes": 6740, "release_date": "2010-05-18",
                                       "genres": ["Action"]}}
        games = {"red-dead-redemption@ps3": {"metascore": 95, "critics": 73, "user_score": 9, "users": 3915,
                                             "release_date": "2010-05-18", "must_play": True,
                                             "genres": ["Open-World Action"]},
                 "some-game@ps3": {"metascore": None, "other_metascore": 61, "other_critics": 12,
                                   "other_platform": "PlayStation 4", "user_score": None, "users": 0,
                                   "release_date": "2014-01-01", "genres": ["Puzzle"]}}
        titles_map = {"NPUB30638": {"game": "red-dead-redemption@ps3", "match": "exact"},
                      "NPUA90001": {"game": "some-game@ps3", "match": "exact", "demo": True}}
        rows = rm.compact_rows(ts, store, games, titles_map)
        rdr, demo = rows["NPUB30638"], rows["NPUA90001"]
        self.assertEqual((rdr["critic"], rdr["critic_n"], rdr["flags"], rdr["year"]), (95, 73, "M", 2010))
        self.assertEqual((rdr["stars"], rdr["votes"], rdr["user_n"]), (482, 6740, 6740 + 3915))
        self.assertEqual(rdr["pop"], 100)
        self.assertEqual((demo["critic"], demo["flags"], demo["user"], demo["pop"]), (61, "OD", 0, 0))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "ratings.tsv")
            rm.write_compact(path, rows, "2026-12-02T00:00:00Z")
            with open(path, encoding="utf-8") as f:
                lines = f.read().splitlines()
        self.assertTrue(lines[0].startswith("# pkg-manager-ratings 1\tgenerated=2026-12-02T00:00:00Z"))
        self.assertEqual(lines[1], "# " + "\t".join(rm.COLUMNS))
        self.assertEqual(lines[2].split("\t")[0], "NPUA90001")
        self.assertEqual(len(lines[3].split("\t")), len(rm.COLUMNS))


if __name__ == "__main__":
    unittest.main()
