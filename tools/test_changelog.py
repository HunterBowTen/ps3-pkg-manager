#!/usr/bin/env python3
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import changelog

COMMITS = [
    ("2026-12-07", "Add a guide to playing in RPCS3"),
    ("2026-12-06", "0.0.3: Stop one unreachable server from holding up other downloads"),
    ("2026-12-05", "Make the Docker tool work again"),
    ("2026-12-05", "0.0.2: Fix another title's `icon` on **Downloads** rows"),
    ("2026-12-04", "PKG Manager 0.0.1"),
]

FIRST = "# 0.0.1 · 2026-12-04\nThe first release.\n"


class Versions(unittest.TestCase):
    def test_limits(self):
        for bad in ("1.10.0", "1.0.10", "100.0.0", "1.0", "v1.0.0"):
            with self.assertRaises(changelog.Error):
                changelog.check_version(bad)
        self.assertEqual(changelog.check_version("99.9.9"), (99, 9, 9))

    def test_subjects(self):
        self.assertEqual(changelog.split_subject("0.1.0: Add things"), ("0.1.0", "Add things"))
        self.assertEqual(changelog.split_subject("Fix CI"), (None, "Fix CI"))


class AppLog(unittest.TestCase):
    def test_versions_newest_first_with_first_release_last(self):
        self.assertEqual(changelog.app_log(COMMITS, "0.0.3", FIRST),
                         "# 0.0.3 · 2026-12-06\n"
                         "- Stop one unreachable server from holding up other downloads\n"
                         "# 0.0.2 · 2026-12-05\n"
                         "- Fix another title's icon on Downloads rows\n" + FIRST)

    def test_leaves_out_versions_after_the_current_one(self):
        self.assertEqual(changelog.app_log(COMMITS, "0.0.2"),
                         "# 0.0.2 · 2026-12-05\n- Fix another title's icon on Downloads rows\n")

    def test_orders_by_version_not_text(self):
        commits = [("2026-12-09", "0.10.0: Ten"), ("2026-12-08", "0.9.0: Nine")]
        self.assertEqual(changelog.app_log(commits, "0.10.0"),
                         "# 0.10.0 · 2026-12-09\n- Ten\n# 0.9.0 · 2026-12-08\n- Nine\n")


class Notes(unittest.TestCase):
    def test_only_versioned_subjects(self):
        notes = changelog.release_notes(COMMITS[:4], "P.pkg")
        self.assertTrue(notes.startswith(
            "### Changes\n\n"
            "* Stop one unreachable server from holding up other downloads\n"
            "* Fix another title's `icon` on **Downloads** rows\n"))
        self.assertIn("`P.pkg`", notes)

    def test_falls_back_to_every_subject(self):
        notes = changelog.release_notes([("2026-12-07", "Bump the version")], "P.pkg")
        self.assertTrue(notes.startswith("### Changes\n\n* Bump the version\n"))

    def test_refuses_no_commits(self):
        with self.assertRaises(changelog.Error):
            changelog.release_notes([], "P.pkg")


if __name__ == "__main__":
    unittest.main()
