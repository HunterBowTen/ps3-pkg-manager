#!/usr/bin/env python3
import os
import sys
import tempfile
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
    def test_lines_become_changes_then_install(self):
        notes = changelog.release_notes(["Stop one server holding up others", "Fix `icon` on **Downloads**"], "P.pkg")
        self.assertTrue(notes.startswith(
            "### Changes\n\n"
            "* Stop one server holding up others\n"
            "* Fix `icon` on **Downloads**\n"))
        changes, install = notes.split("### Install")
        self.assertNotIn("`P.pkg`", changes)
        self.assertIn("`P.pkg`", install)
        self.assertIn("Software update", install)
        self.assertIn("Install Package Files", install)
        self.assertIn("Install Packages/Raps/Edats", install)

    def test_refuses_no_changes(self):
        with self.assertRaises(changelog.Error):
            changelog.release_notes([], "P.pkg")


class NotesFiles(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def write(self, version, text):
        with open(os.path.join(self.dir.name, f"{version}.md"), "w", encoding="utf-8") as f:
            f.write(text)

    def test_reads_star_and_dash_lines(self):
        self.write("1.3.0", "* One change\n\n- Another change  \n")
        self.assertEqual(changelog.read_notes("1.3.0", self.dir.name), ["One change", "Another change"])

    def test_a_missing_file_stops_the_release(self):
        with self.assertRaises(changelog.Error) as e:
            changelog.read_notes("1.3.1", self.dir.name)
        self.assertIn("1.3.1.md", str(e.exception))

    def test_an_empty_file_or_loose_text_is_refused(self):
        self.write("1.3.0", "\n\n")
        with self.assertRaises(changelog.Error):
            changelog.read_notes("1.3.0", self.dir.name)
        self.write("1.3.0", "Some words without a bullet\n")
        with self.assertRaises(changelog.Error):
            changelog.read_notes("1.3.0", self.dir.name)
        self.write("1.3.0", "* \n")
        with self.assertRaises(changelog.Error):
            changelog.read_notes("1.3.0", self.dir.name)


class ReleaseNames(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)

    def write(self, version, text):
        with open(os.path.join(self.dir.name, f"{version}.md"), "w", encoding="utf-8") as f:
            f.write(text)

    def test_an_optional_first_heading_names_the_release(self):
        self.write("2.0.0", "# Homebrew edition\n\n* One change\n")
        self.assertEqual(changelog.read_release("2.0.0", self.dir.name), ("Homebrew edition", ["One change"]))
        self.assertEqual(changelog.read_notes("2.0.0", self.dir.name), ["One change"])
        self.write("2.0.1", "* One change\n")
        self.assertEqual(changelog.read_release("2.0.1", self.dir.name), ("", ["One change"]))

    def test_sections_group_changes(self):
        self.write("2.0.0", "## Added\n* A\n## Fixed\n* B\n")
        self.assertEqual(changelog.read_notes("2.0.0", self.dir.name), ["## Added", "A", "## Fixed", "B"])
        notes = changelog.release_notes(["## Added", "A", "## Fixed", "B"], "P.pkg")
        self.assertTrue(notes.startswith("### Added\n\n* A\n\n### Fixed\n\n* B\n"))
        self.assertNotIn("### Changes", notes)
        log = changelog.app_log([], "2.0.0", notes={"2.0.0": ("2026-01-01", ["## Added", "A"], "")})
        self.assertEqual(log, "# 2.0.0 · 2026-01-01\nAdded\n- A\n")
        for text in ("## Added\n", "## Added\n## Fixed\n* B\n"):
            self.write("2.0.0", text)
            with self.assertRaises(changelog.Error):
                changelog.read_release("2.0.0", self.dir.name)

    def test_a_heading_anywhere_else_is_refused(self):
        self.write("2.0.0", "* One change\n# Late name\n")
        with self.assertRaises(changelog.Error):
            changelog.read_release("2.0.0", self.dir.name)
        self.write("2.0.0", "# One\n# Two\n* One change\n")
        with self.assertRaises(changelog.Error):
            changelog.read_release("2.0.0", self.dir.name)
        self.write("2.0.0", "# A · B\n* One change\n")
        with self.assertRaises(changelog.Error):
            changelog.read_release("2.0.0", self.dir.name)

    def test_the_name_goes_into_the_title_the_notes_and_the_app_log(self):
        self.assertEqual(changelog.release_title("2.0.0", "Homebrew edition"), "PKG Manager 2.0.0 — Homebrew edition")
        self.assertEqual(changelog.release_title("2.0.1"), "PKG Manager 2.0.1")
        self.assertTrue(changelog.release_notes(["A"], "P.pkg", "Homebrew edition").startswith(
            "## Homebrew edition\n\n### Changes\n\n* A\n"))
        self.assertTrue(changelog.release_notes(["A"], "P.pkg").startswith("### Changes\n\n* A\n"))
        notes = {"0.0.3": ("2026-12-08", ["Downloads keep going"], "Homebrew edition")}
        self.assertTrue(changelog.app_log(COMMITS, "0.0.3", notes=notes).startswith(
            "# 0.0.3 · Homebrew edition · 2026-12-08\n- Downloads keep going\n"))


class AppLogWithNotes(unittest.TestCase):
    def test_a_notes_file_replaces_that_versions_subjects(self):
        notes = {"0.0.3": ("2026-12-08", ["Downloads keep going when one server is down", "Fix `this`"])}
        self.assertEqual(changelog.app_log(COMMITS, "0.0.3", notes=notes),
                         "# 0.0.3 · 2026-12-08\n"
                         "- Downloads keep going when one server is down\n"
                         "- Fix this\n"
                         "# 0.0.2 · 2026-12-05\n"
                         "- Fix another title's icon on Downloads rows\n")

    def test_notes_after_the_current_version_are_left_out(self):
        notes = {"0.0.4": ("2026-12-09", ["Later"])}
        self.assertNotIn("0.0.4", changelog.app_log(COMMITS, "0.0.3", notes=notes))


if __name__ == "__main__":
    unittest.main()
