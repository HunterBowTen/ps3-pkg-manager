#!/usr/bin/env python3

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import i18n


def extract(text, path="source/x.cpp"):
    found, dynamic = {}, []
    i18n.extract_file(path, text, found, dynamic)
    return list(found.values()), dynamic


class Extract(unittest.TestCase):
    def test_marked_literals(self):
        messages, dynamic = extract(r'''
            const char* a = T("Settings");
            std::string b = lib::Tf("Downloading {1}", {name});
            auto c = ui::T(std::string("not this"));
            const char* d = N_("Store");
            static const Hint kHints[] = {{N_("Back"), 1}, {N_("Open"), 2}};
            std::string e = Tn(n, "{1} title", "{1} titles", {count});
            const char* f[] = {Nn_("{1} file", "{1} files")};
            T(label);
            Tf(x ? "a" : "b", {});
        ''')
        self.assertEqual([m.key for m in messages],
                         ["Settings", "Downloading {1}", "Store", "Back", "Open", "{1} titles", "{1} files"])
        plural = next(m for m in messages if m.key == "{1} titles")
        self.assertEqual(plural.msgid, "{1} title")
        self.assertEqual(len(dynamic), 3)

    def test_joined_lines_and_escapes(self):
        messages, _ = extract('T("Open \\xC2\\xB7 downloaded");\n'
                              'T("A long text " "on two lines, "\n  "and a third.");\n'
                              'T("Say \\"hi\\"\\n");\n'
                              'T("Refreshing the lists\\xE2\\x80\\xA6");')
        self.assertEqual([m.key for m in messages],
                         ["Open · downloaded", "A long text on two lines, and a third.", 'Say "hi"\n',
                          "Refreshing the lists…"])

    def test_comments_and_declarations_are_not_calls(self):
        messages, dynamic = extract('''
            // T("in a comment")
            /* N_("in a block") */
            const char* T(const char* en);
            std::string Tf(const std::string& en, std::initializer_list<std::string> args);
            obj.T("a member");
            other::T("another namespace");
            char c = '"'; T("after a quote character");
            TEST(T_case) {}
        ''')
        self.assertEqual([m.key for m in messages], ["after a quote character"])
        self.assertEqual(dynamic, [])

    def test_a_hex_escape_must_not_run_on(self):
        with self.assertRaises(ValueError):
            extract('T("\\xC2\\xB7abc");')

    def test_marker_needs_literals(self):
        with self.assertRaises(ValueError):
            extract("N_(name);")

    def test_one_key_two_meanings(self):
        with self.assertRaises(ValueError):
            extract('T("{1} titles"); Tn(n, "{1} title", "{1} titles", {c});')

    def test_files_listed_once_in_order(self):
        found, dynamic = {}, []
        i18n.extract_file("source/b.cpp", 'T("x"); T("x");', found, dynamic)
        i18n.extract_file("source/a.cpp", 'N_("x");', found, dynamic)
        self.assertEqual(found["x"].files, ["source/b.cpp", "source/a.cpp"])


class Po(unittest.TestCase):
    HEADER = ('msgid ""\nmsgstr ""\n"Language: xx\\n"\n'
              '"Plural-Forms: nplurals=3; plural=(n==1 ? 0 : n%10>=2 && n%10<=4 && (n%100<12 || n%100>14) ? 1 : 2);\\n"\n')

    def messages(self):
        a = i18n.Message("Settings")
        b = i18n.Message("{1} of {2}")
        c = i18n.Message("{1} title", "{1} titles")
        d = i18n.Message("Line one\nline two")
        for m in (a, b, c, d):
            m.files = ["source/x.cpp"]
        return [a, b, c, d]

    def test_template_round_trip(self):
        text = i18n.render_template(self.messages())
        entries = i18n.parse_po(text)
        self.assertEqual([e.key for e in entries if e.msgid],
                         ["Settings", "{1} of {2}", "{1} titles", "Line one\nline two"])
        self.assertIn('msgid ""\n"Line one\\n"\n"line two"', text)
        self.assertIn("#, c-format\nmsgid \"{1} of {2}\"", text)

    def test_update_keeps_translations_and_drops_the_rest(self):
        old = i18n.parse_po(self.HEADER + '\nmsgid "Settings"\nmsgstr "Ustawienia"\n'
                            '\nmsgid "Gone"\nmsgstr "Nie ma"\n'
                            '\n#, fuzzy\nmsgid "{1} of {2}"\nmsgstr "{1} z {2}"\n')
        head = old[0]
        text = i18n.render_po(head, self.messages(), {e.key: e for e in old if e.msgid}, 3)
        entries = {e.key: e for e in i18n.parse_po(text) if e.msgid}
        self.assertEqual(entries["Settings"].msgstr, ["Ustawienia"])
        self.assertNotIn("Gone", entries)
        self.assertIn("fuzzy", entries["{1} of {2}"].flags)
        self.assertFalse(entries["{1} of {2}"].translated)
        self.assertEqual(entries["{1} titles"].msgstr, ["", "", ""])
        self.assertIn("Plural-Forms: nplurals=3", text)

    def test_check_finds_problems(self):
        po = self.HEADER + (
            '\nmsgid "Settings"\nmsgstr "Ustawienia"\n'
            '\nmsgid "{1} of {2}"\nmsgstr "{1} z"\n'
            '\nmsgid "{1} title"\nmsgid_plural "{1} titles"\n'
            'msgstr[0] "{1} tytuł"\nmsgstr[1] "{1} tytuły"\n'
            '\nmsgid "Not in the code"\nmsgstr "x"\n')
        problems, (done, total) = i18n.check_po("xx.po", self.messages(), po)
        text = "\n".join(problems)
        self.assertIn("'{1} of {2}': the translation has", text)
        self.assertIn("has 2 forms, the header says 3", text)
        self.assertIn("is not in the code", text)
        self.assertIn("1 texts of the template missing", text)
        self.assertEqual(total, 4)

    def test_check_passes_a_sound_file(self):
        po = self.HEADER + (
            '\nmsgid "Settings"\nmsgstr "Ustawienia"\n'
            '\nmsgid "{1} of {2}"\nmsgstr "{2}: {1}"\n'
            '\nmsgid "{1} title"\nmsgid_plural "{1} titles"\n'
            'msgstr[0] "jeden tytuł"\nmsgstr[1] "{1} tytuły"\nmsgstr[2] "{1} tytułów"\n'
            '\nmsgid ""\n"Line one\\n"\n"line two"\nmsgstr ""\n')
        problems, (done, total) = i18n.check_po("xx.po", self.messages(), po)
        self.assertEqual(problems, [])
        self.assertEqual((done, total), (3, 4))

    def test_bad_syntax(self):
        for text in ('msgid "a\nmsgstr "b"\n', 'msgctxt "x"\nmsgid "a"\nmsgstr "b"\n', '"loose"\n',
                     'msgid "a"\nmsgstr[1] "b"\n'):
            with self.assertRaises(ValueError, msg=text):
                i18n.parse_po(text)


class Plural(unittest.TestCase):
    def test_rules(self):
        uk = "(n%10==1 && n%100!=11 ? 0 : n%10>=2 && n%10<=4 && (n%100<12 || n%100>14) ? 1 : 2)"
        self.assertEqual([i18n.evaluate_plural(uk, n) for n in (0, 1, 2, 5, 11, 21, 22, 112, 1253)],
                         [2, 0, 1, 2, 2, 0, 1, 2, 1])
        self.assertEqual([i18n.evaluate_plural("(n > 1)", n) for n in (0, 1, 2)], [0, 0, 1])
        self.assertEqual([i18n.evaluate_plural("n != 1", n) for n in (0, 1, 2)], [1, 0, 1])
        self.assertEqual(i18n.evaluate_plural("0", 7), 0)
        self.assertEqual(i18n.evaluate_plural("!(n == 1)", 1), 0)
        self.assertEqual(i18n.evaluate_plural("n % 0", 3), 0)

    def test_unreadable(self):
        for rule in ("n ? 1", "n !! 1", "import os", "(n", "n == "):
            with self.assertRaises(ValueError, msg=rule):
                i18n.evaluate_plural(rule, 1)


class Repository(unittest.TestCase):
    def test_template_matches_the_code(self):
        messages, _ = i18n.extract()
        with open(os.path.join(i18n.ROOT, i18n.TEMPLATE), encoding="utf-8") as f:
            self.assertEqual(f.read(), i18n.render_template(messages),
                             "run: python3 -I tools/i18n.py extract")


if __name__ == "__main__":
    unittest.main()
