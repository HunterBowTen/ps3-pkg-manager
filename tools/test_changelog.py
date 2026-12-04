#!/usr/bin/env python3
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout, redirect_stderr

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import changelog

BEFORE = """# Changelog

Intro.

## [Unreleased]()

### Added

* New thing

### Fixed

* Old bug

---

## [v0.1.0](https://github.com/o/r/releases/tag/v0.1.0) - 2026-12-01

### Added

* First

---
"""


class Versions(unittest.TestCase):
    def test_limits(self):
        for bad in ("1.10.0", "1.0.10", "100.0.0", "1.0", "v1.0.0"):
            with self.assertRaises(changelog.Error):
                changelog.check_version(bad)


class Sections(unittest.TestCase):
    def test_release_moves_unreleased(self):
        out = changelog.release(BEFORE, "0.1.1", "2026-12-03")
        _, sections = changelog.parse(out)
        self.assertEqual(changelog.unreleased(sections), [])
        heading, notes = changelog.find(sections, "0.1.1")
        self.assertIn("- 2026-12-03", heading)
        self.assertEqual(notes, ["### Added", "", "* New thing", "", "### Fixed", "", "* Old bug"])
        self.assertTrue(changelog.find(sections, "0.1.0"))
        self.assertLess(out.index("[v0.1.1]"), out.index("[v0.1.0]"))
        self.assertEqual(changelog.render(*changelog.parse(out)), out)

    def test_release_refuses_empty_or_existing(self):
        out = changelog.release(BEFORE, "0.1.1", "2026-12-03")
        with self.assertRaises(changelog.Error):
            changelog.release(out, "0.1.2", "2026-12-03")
        with self.assertRaises(changelog.Error):
            changelog.release(BEFORE, "0.1.0", "2026-12-03")

    def test_app_log(self):
        log = changelog.app_log(changelog.release(BEFORE, "0.1.1", "2026-12-03"))
        self.assertEqual(log, "# 0.1.1 · 2026-12-03\nAdded:\n- New thing\nFixed:\n- Old bug\n"
                              "# 0.1.0 · 2026-12-01\nAdded:\n- First\n")
        self.assertEqual(changelog.app_log("# Changelog\n\n## [Unreleased]()\n\n* x\n"), "")

    def test_app_log_drops_code_marks(self):
        text = "## [v0.1.1](u) - 2026-12-03\n\n### Misc\n\n* Get `PKGManager-<version>.pkg` and ``EBOOT.BIN``\n"
        self.assertEqual(changelog.app_log(text),
                         "# 0.1.1 · 2026-12-03\nMisc:\n- Get PKGManager-<version>.pkg and EBOOT.BIN\n")
        self.assertIn("`PKGManager-<version>.pkg`", "\n".join(changelog.find(changelog.parse(text)[1], "0.1.1")[1]))


class Cli(unittest.TestCase):
    def run_cli(self, *args):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            code = changelog.main(["--changelog", self.cl, "--app-log", self.log,
                                   "--version-json", self.vj, *args])
        return code, out.getvalue()

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.cl = os.path.join(self.dir.name, "CHANGELOG.md")
        self.log = os.path.join(self.dir.name, "changelog.txt")
        self.vj = os.path.join(self.dir.name, "version.json")
        changelog.write(self.cl, BEFORE)
        changelog.write(self.vj, '{"app_version":"0.1.0"}\n')

    def tearDown(self):
        self.dir.cleanup()

    def test_release_flow(self):
        self.assertEqual(self.run_cli("unreleased")[0], 0)
        self.assertEqual(self.run_cli("release", "0.1.1", "--date", "2026-12-03")[0], 0)
        self.assertEqual(json.loads(changelog.read(self.vj)),
                         {"app_version": "0.1.1"})
        self.assertEqual(self.run_cli("unreleased")[0], 3)
        self.assertEqual(self.run_cli("app-log", "--check")[0], 0)
        code, notes = self.run_cli("notes", "0.1.1", "--pkg", "P.pkg")
        self.assertEqual(code, 0)
        self.assertTrue(notes.startswith("### Added"))
        self.assertIn("`P.pkg`", notes)

    def test_notes_fallback_to_commits(self):
        commits = os.path.join(self.dir.name, "commits.txt")
        changelog.write(commits, "* Fix downloads\n* Faster covers\n")
        self.assertEqual(self.run_cli("notes", "0.2.0")[0], 1)
        code, notes = self.run_cli("notes", "0.2.0", "--fallback", commits)
        self.assertEqual(code, 0)
        self.assertTrue(notes.startswith("### Changes\n\n* Fix downloads\n* Faster covers"))
        code, notes = self.run_cli("notes", "0.1.0", "--fallback", commits)
        self.assertTrue(notes.startswith("### Added\n\n* First"))

    def test_app_log_check_fails_when_stale(self):
        changelog.write(self.log, "")
        self.assertEqual(self.run_cli("app-log", "--check")[0], 1)
        self.assertEqual(self.run_cli("app-log")[0], 0)
        self.assertEqual(self.run_cli("app-log", "--check")[0], 0)


if __name__ == "__main__":
    unittest.main()
