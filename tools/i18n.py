#!/usr/bin/env python3
"""The interface's translations: the template made from the code, and the
language files checked and kept in step with it. Standard library only.

The code writes English. A text a person reads is marked where it is written:

    T("Settings")                       translated where it is used
    Tf("Downloading {1}", {name})       {1}..{9} filled in after translating
    Tn(n, "{1} title", "{1} titles", {count})   a count: singular and plural
    N_("Store")                         marked only: translated later, through
                                        a variable, by T(label)
    Nn_("{1} title", "{1} titles")      the same for a count

The template (assets/i18n/pkg-manager.pot) lists every such text in
source/, in the order first met. Each language is assets/i18n/<code>.po.

    python3 -I tools/i18n.py extract        write the template
    python3 -I tools/i18n.py check          the template matches the code, and
                                            every .po is sound (exit 1 if not)
    python3 -I tools/i18n.py update         bring every .po in step with the
                                            template (keeps translations, drops
                                            texts the code no longer has)
    python3 -I tools/i18n.py coverage       each language's share translated
"""

import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE_DIR = "source"
I18N_DIR = os.path.join("assets", "i18n")
TEMPLATE = os.path.join(I18N_DIR, "pkg-manager.pot")
SOURCE_EXTENSIONS = (".cpp", ".h", ".c", ".hpp")
SKIP_FILES = {"source/core/i18n.cpp", "source/core/i18n.h", "source/ui/i18n.h"}

MARKERS = {"T": (0, 1), "Tf": (0, 1), "N_": (0, 1), "Tn": (1, 2), "Nn_": (0, 2)}

PLACEHOLDER = re.compile(r"\{[1-9]\}")


class Message:
    def __init__(self, msgid, plural=None):
        self.msgid = msgid
        self.plural = plural
        self.files = []

    @property
    def key(self):
        return self.plural if self.plural is not None else self.msgid


class Token:
    __slots__ = ("kind", "value", "line", "start", "end")

    def __init__(self, kind, value, line, start=0, end=0):
        self.kind, self.value, self.line = kind, value, line
        self.start, self.end = start, end


_SIMPLE_ESCAPES = {
    "n": 0x0A, "t": 0x09, "r": 0x0D, "a": 0x07, "b": 0x08, "f": 0x0C, "v": 0x0B,
    "\\": 0x5C, "'": 0x27, '"': 0x22, "?": 0x3F, "0": 0x00,
}


def _decode_literal(body, where):
    out = bytearray()
    i = 0
    while i < len(body):
        c = body[i]
        if c != "\\":
            out += c.encode("utf-8")
            i += 1
            continue
        i += 1
        if i >= len(body):
            raise ValueError("%s: a literal ends in a backslash" % where)
        c = body[i]
        if c == "x":
            j = i + 1
            while j < len(body) and body[j] in "0123456789abcdefABCDEF":
                j += 1
            if j == i + 1:
                raise ValueError("%s: \\x without digits" % where)
            value = int(body[i + 1:j], 16)
            if value > 0xFF:
                raise ValueError("%s: \\x escape runs into the next characters: split the literal" % where)
            out.append(value)
            i = j
        elif c in "01234567":
            j = i
            while j < len(body) and j < i + 3 and body[j] in "01234567":
                j += 1
            out.append(int(body[i:j], 8) & 0xFF)
            i = j
        elif c in "uU":
            n = 4 if c == "u" else 8
            out += chr(int(body[i + 1:i + 1 + n], 16)).encode("utf-8")
            i += 1 + n
        elif c in _SIMPLE_ESCAPES:
            out.append(_SIMPLE_ESCAPES[c])
            i += 1
        else:
            raise ValueError("%s: unknown escape \\%s" % (where, c))
    return bytes(out)


_IDENT = re.compile(r"[A-Za-z_][A-Za-z_0-9]*")
_NUMBER = re.compile(r"[0-9][0-9A-Za-z_.']*")
_PREFIXES = ("u8", "u", "U", "L", "")


def tokenize(text, path):
    tokens = []
    i, line, n = 0, 1, len(text)
    while i < n:
        c = text[i]
        if c == "\n":
            line += 1
            i += 1
        elif c in " \t\r\f\v\\":
            i += 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
            line += text.count("\n", i, j)
            i = j
        elif c == '"' or (c == "R" and text.startswith('R"', i)):
            raw = c == "R"
            begin = i
            start_line = line
            if raw:
                close = text.index("(", i + 2)
                delim = ")" + text[i + 2:close] + '"'
                end = text.index(delim, close)
                value = text[close + 1:end].encode("utf-8")
                line += text.count("\n", i, end)
                i = end + len(delim)
            else:
                j = i + 1
                while text[j] != '"':
                    if text[j] == "\\":
                        j += 1
                    elif text[j] == "\n":
                        raise ValueError("%s:%d: unterminated string" % (path, line))
                    j += 1
                value = _decode_literal(text[i + 1:j], "%s:%d" % (path, line))
                i = j + 1
            tokens.append(Token("str", value, start_line, begin, i))
        elif c == "'":
            j = i + 1
            while text[j] != "'":
                j += 2 if text[j] == "\\" else 1
            i = j + 1
        elif c.isalpha() or c == "_":
            m = _IDENT.match(text, i)
            word = m.group(0)
            if m.end() < n and text[m.end()] == '"' and word in _PREFIXES:
                i = m.end()
                continue
            if word in ("u8R", "uR", "UR", "LR") and text[m.end()] == '"':
                i = m.end() - 1
                continue
            tokens.append(Token("id", word, line))
            i = m.end()
        elif c.isdigit():
            i = _NUMBER.match(text, i).end()
        elif text.startswith("::", i) or text.startswith("->", i):
            tokens.append(Token("op", text[i:i + 2], line))
            i += 2
        else:
            tokens.append(Token("op", c, line))
            i += 1
    return tokens


def _argument(tokens, i):
    depth, j, literal, only_strings = 0, i, b"", True
    while j < len(tokens):
        t = tokens[j]
        if t.kind == "op" and t.value in "([{":
            depth += 1
        elif t.kind == "op" and t.value in ")]}":
            if depth == 0:
                break
            depth -= 1
        elif t.kind == "op" and t.value == "," and depth == 0:
            break
        if t.kind == "str" and depth == 0:
            literal += t.value
        else:
            only_strings = False
        j += 1
    if j == i or not only_strings:
        return None, j
    return literal, j


def extract_file(path, text, found, dynamic):
    tokens = tokenize(text, path)
    for k, t in enumerate(tokens):
        if t.kind != "id" or t.value not in MARKERS:
            continue
        if k + 1 >= len(tokens) or tokens[k + 1].value != "(":
            continue
        before = tokens[k - 1] if k else None
        if before is not None and before.kind == "op" and before.value in (".", "->"):
            continue
        if before is not None and before.kind == "id" and before.value not in ("return", "case", "else"):
            continue
        if before is not None and before.value in ("*", "&") and k >= 2 and tokens[k - 2].kind == "id":
            continue
        if before is not None and before.value == "::":
            scope = tokens[k - 2].value if k >= 2 else ""
            if scope not in ("lib", "ui"):
                continue
        first, count = MARKERS[t.value]
        i = k + 2
        args = []
        for a in range(first + count):
            literal, end = _argument(tokens, i)
            if a >= first:
                args.append(literal)
            i = end + 1
            if end >= len(tokens) or tokens[end].value == ")":
                break
        where = "%s:%d" % (path, t.line)
        if len(args) < count or any(a is None for a in args):
            if t.value in ("N_", "Nn_"):
                raise ValueError("%s: %s takes string literals only" % (where, t.value))
            dynamic.append(where)
            continue
        try:
            texts = [a.decode("utf-8") for a in args]
        except UnicodeDecodeError:
            raise ValueError("%s: not UTF-8" % where)
        if any(not s for s in texts):
            raise ValueError("%s: an empty text" % where)
        msg = Message(texts[0], texts[1] if count == 2 else None)
        old = found.get(msg.key)
        if old is None:
            found[msg.key] = msg
            old = msg
        elif (old.msgid, old.plural) != (msg.msgid, msg.plural):
            raise ValueError("%s: %r is marked both as a text and as a count's plural, or with two singulars"
                             % (where, msg.key))
        if path not in old.files:
            old.files.append(path)


def source_files(root):
    out = []
    for directory, subdirs, files in os.walk(os.path.join(root, SOURCE_DIR)):
        subdirs.sort()
        for name in sorted(files):
            if name.endswith(SOURCE_EXTENSIONS):
                rel = os.path.relpath(os.path.join(directory, name), root).replace(os.sep, "/")
                if rel not in SKIP_FILES:
                    out.append(rel)
    return out


def extract(root=ROOT):
    found, dynamic = {}, []
    for rel in source_files(root):
        with open(os.path.join(root, rel), encoding="utf-8") as f:
            text = f.read()
        if not any(m + "(" in text for m in MARKERS):
            continue
        extract_file(rel, text, found, dynamic)
    return list(found.values()), dynamic


def po_quote(text):
    escaped = (text.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t")
               .replace("\r", "\\r"))
    parts = escaped.split("\n")
    if len(parts) == 1:
        return ['"%s"' % parts[0]]
    lines = ['""']
    for i, p in enumerate(parts):
        last = i == len(parts) - 1
        if last and not p:
            break
        lines.append('"%s%s"' % (p, "" if last else "\\n"))
    return lines


def _field(name, text):
    lines = po_quote(text)
    return ["%s %s" % (name, lines[0])] + lines[1:]


def po_unquote(s, where):
    if len(s) < 2 or s[0] != '"' or s[-1] != '"':
        raise ValueError("%s: expected a quoted string" % where)
    out, i, body = [], 0, s[1:-1]
    while i < len(body):
        c = body[i]
        if c == "\\" and i + 1 < len(body):
            e = body[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", '"': '"', "\\": "\\"}.get(e, "\\" + e))
            i += 2
        elif c == '"':
            raise ValueError('%s: a " inside a string must be written \\"' % where)
        else:
            out.append(c)
            i += 1
    return "".join(out)


class Entry:
    def __init__(self):
        self.msgid = None
        self.plural = None
        self.msgstr = []
        self.comments = []
        self.flags = set()
        self.obsolete = False
        self.line = 0

    @property
    def key(self):
        return self.plural if self.plural is not None else self.msgid

    @property
    def translated(self):
        return "fuzzy" not in self.flags and bool(self.msgstr) and all(self.msgstr)


def parse_po(text, path="<po>"):
    entries, cur, field = [], None, None

    def finish():
        if cur is not None and cur.msgid is not None:
            entries.append(cur)

    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        where = "%s:%d" % (path, number)
        if not line:
            continue
        if line.startswith("#~"):
            continue
        if line.startswith("#"):
            if cur is None or cur.msgid is not None:
                finish()
                cur, field = Entry(), None
                cur.line = number
            if line.startswith("#,"):
                cur.flags.update(f.strip() for f in line[2:].split(","))
            cur.comments.append(raw)
            continue
        if line.startswith('"'):
            if field is None:
                raise ValueError("%s: a string with no keyword before it" % where)
            value = po_unquote(line, where)
            if field == "msgid":
                cur.msgid += value
            elif field == "msgid_plural":
                cur.plural += value
            elif field == "msgctxt":
                pass
            else:
                cur.msgstr[field] += value
            continue
        m = re.match(r"(msgctxt|msgid_plural|msgid|msgstr)(?:\[(\d+)\])?\s+(.*)$", line)
        if not m:
            raise ValueError("%s: cannot read %r" % (where, line))
        keyword, index, rest = m.group(1), m.group(2), m.group(3)
        value = po_unquote(rest, where)
        if keyword in ("msgctxt", "msgid") and cur is not None and cur.msgid is not None and cur.msgstr:
            finish()
            cur = None
        if cur is None:
            cur = Entry()
            cur.line = number
        if keyword == "msgctxt":
            raise ValueError("%s: msgctxt is not used here (the English text is the key)" % where)
        if keyword == "msgid":
            cur.msgid, field = value, "msgid"
        elif keyword == "msgid_plural":
            cur.plural, field = value, "msgid_plural"
        else:
            i = int(index) if index is not None else 0
            if i != len(cur.msgstr):
                raise ValueError("%s: msgstr[%d] out of order" % (where, i))
            cur.msgstr.append(value)
            field = i
    finish()
    return entries


def header_fields(entries):
    for e in entries:
        if e.msgid == "":
            out = {}
            for line in (e.msgstr[0] if e.msgstr else "").split("\n"):
                if ":" in line:
                    k, v = line.split(":", 1)
                    out[k.strip()] = v.strip()
            return out
    return {}


def nplurals(fields):
    m = re.search(r"nplurals\s*=\s*(\d+)", fields.get("Plural-Forms", ""))
    return int(m.group(1)) if m else None


def plural_expression(fields):
    m = re.search(r"plural\s*=\s*([^;]+);?", fields.get("Plural-Forms", ""))
    return m.group(1).strip() if m else None


def compile_plural(expression):
    tokens = re.findall(r"\s*(\d+|n|&&|\|\||==|!=|<=|>=|[-+*/%<>!?:()])", expression)
    if "".join(tokens).replace(" ", "") != re.sub(r"\s+", "", expression):
        raise ValueError("cannot read the plural rule %r" % expression)
    pos = [0]

    def peek():
        return tokens[pos[0]] if pos[0] < len(tokens) else None

    def take(expected=None):
        t = peek()
        if t is None or (expected is not None and t != expected):
            raise ValueError("cannot read the plural rule %r" % expression)
        pos[0] += 1
        return t

    def primary():
        t = take()
        if t == "(":
            e = ternary()
            take(")")
            return e
        if t == "!":
            e = primary()
            return lambda n: int(not e(n))
        if t == "-":
            e = primary()
            return lambda n: -e(n)
        if t == "n":
            return lambda n: n
        if t.isdigit():
            v = int(t)
            return lambda n: v
        raise ValueError("cannot read the plural rule %r" % expression)

    ops = {
        "*": lambda a, b: a * b, "/": lambda a, b: a // b if b else 0, "%": lambda a, b: a % b if b else 0,
        "+": lambda a, b: a + b, "-": lambda a, b: a - b,
        "<": lambda a, b: int(a < b), ">": lambda a, b: int(a > b),
        "<=": lambda a, b: int(a <= b), ">=": lambda a, b: int(a >= b),
        "==": lambda a, b: int(a == b), "!=": lambda a, b: int(a != b),
    }
    levels = [("*", "/", "%"), ("+", "-"), ("<", ">", "<=", ">="), ("==", "!=")]

    def binary(level):
        if level < 0:
            return primary()
        left = binary(level - 1)
        while peek() in levels[level]:
            f, right, l = ops[take()], binary(level - 1), left
            left = (lambda f, l, r: lambda n: f(l(n), r(n)))(f, l, right)
        return left

    def logical_and():
        left = binary(len(levels) - 1)
        while peek() == "&&":
            take()
            l, r = left, binary(len(levels) - 1)
            left = (lambda l, r: lambda n: int(bool(l(n)) and bool(r(n))))(l, r)
        return left

    def logical_or():
        left = logical_and()
        while peek() == "||":
            take()
            l, r = left, logical_and()
            left = (lambda l, r: lambda n: int(bool(l(n)) or bool(r(n))))(l, r)
        return left

    def ternary():
        cond = logical_or()
        if peek() != "?":
            return cond
        take("?")
        yes = ternary()
        take(":")
        no = ternary()
        return lambda n: yes(n) if cond(n) else no(n)

    result = ternary()
    if peek() is not None:
        raise ValueError("cannot read the plural rule %r" % expression)
    return result


def evaluate_plural(expression, n):
    return compile_plural(expression)(n)


TEMPLATE_HEADER = """\
# The texts of PKG Manager's interface, made from the code by
# tools/i18n.py extract. Do not edit: translate in assets/i18n/<code>.po.
# {1}..{9} are filled in by the app: keep each, in the place the language
# needs. Keep translations about as short as the English: most fill fixed
# buttons, tabs and rows.
msgid ""
msgstr ""
"Project-Id-Version: PKG Manager\\n"
"Report-Msgid-Bugs-To: https://github.com/ HunterBowTen/ps3-pkg-manager/issues\\n"
"MIME-Version: 1.0\\n"
"Content-Type: text/plain; charset=UTF-8\\n"
"Content-Transfer-Encoding: 8bit\\n"
"Plural-Forms: nplurals=2; plural=(n != 1);\\n"
"""


def render_template(messages):
    out = [TEMPLATE_HEADER]
    for m in messages:
        out.append("")
        out.append("#: " + " ".join(m.files))
        if "{" in m.key and PLACEHOLDER.search(m.key):
            out.append("#, c-format")
        out += _field("msgid", m.msgid)
        if m.plural is not None:
            out += _field("msgid_plural", m.plural)
            out.append('msgstr[0] ""')
            out.append('msgstr[1] ""')
        else:
            out.append('msgstr ""')
    return "\n".join(out) + "\n"


def render_po(header_entry, messages, translations, forms):
    out = []
    out += [c for c in header_entry.comments]
    out.append('msgid ""')
    out += _field("msgstr", header_entry.msgstr[0])
    for m in messages:
        old = translations.get(m.key)
        out.append("")
        out.append("#: " + " ".join(m.files))
        flags = []
        if PLACEHOLDER.search(m.key):
            flags.append("c-format")
        if old is not None and "fuzzy" in old.flags:
            flags.append("fuzzy")
        if flags:
            out.append("#, " + ", ".join(flags))
        out += _field("msgid", m.msgid)
        if m.plural is not None:
            out += _field("msgid_plural", m.plural)
            values = list(old.msgstr) if old is not None and old.plural is not None else []
            if old is not None and old.plural is None and old.msgstr and old.msgstr[0]:
                values = [old.msgstr[0]] * forms
            values = (values + [""] * forms)[:forms]
            for i, v in enumerate(values):
                out += _field("msgstr[%d]" % i, v)
        else:
            value = old.msgstr[0] if old is not None and old.msgstr else ""
            out += _field("msgstr", value)
    return "\n".join(out) + "\n"


def language_files(root=ROOT):
    directory = os.path.join(root, I18N_DIR)
    if not os.path.isdir(directory):
        return []
    return sorted(os.path.join(directory, f) for f in os.listdir(directory) if f.endswith(".po"))


def check_po(path, messages, text=None):
    problems = []
    rel = os.path.relpath(path, ROOT) if os.path.isabs(path) else path
    if text is None:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    try:
        entries = parse_po(text, rel)
    except ValueError as e:
        return [str(e)], (0, len(messages))
    fields = header_fields(entries)
    if not fields:
        problems.append("%s: no header (msgid \"\")" % rel)
    forms = nplurals(fields)
    rule = plural_expression(fields)
    if not forms or not rule:
        problems.append("%s: the header has no Plural-Forms: nplurals=N; plural=...;" % rel)
    else:
        try:
            for n in list(range(0, 230)) + [1000, 1001, 1002, 1005, 1011, 1021, 100000]:
                v = evaluate_plural(rule, n)
                if not 0 <= v < forms:
                    problems.append("%s: the plural rule gives form %d for %d (nplurals=%d)" % (rel, v, n, forms))
                    break
        except Exception as e:
            problems.append("%s: plural rule: %s" % (rel, e))
    wanted = {m.key: m for m in messages}
    seen = set()
    translated = 0
    for e in entries:
        if e.msgid == "":
            continue
        where = "%s:%d" % (rel, e.line)
        if e.key in seen:
            problems.append("%s: %r twice" % (where, e.key))
        seen.add(e.key)
        m = wanted.get(e.key)
        if m is None:
            problems.append("%s: %r is not in the code (tools/i18n.py update drops it)" % (where, e.key))
            continue
        if (m.plural is None) != (e.plural is None) or (m.plural is not None and m.msgid != e.msgid):
            problems.append("%s: %r: singular and plural differ from the code" % (where, e.key))
            continue
        if m.plural is not None and forms and len(e.msgstr) != forms:
            problems.append("%s: %r has %d forms, the header says %d" % (where, e.key, len(e.msgstr), forms))
        if not e.translated:
            continue
        translated += 1
        sources = [m.msgid, m.plural] if m.plural is not None else [m.msgid]
        need = set(PLACEHOLDER.findall(m.key))
        for i, s in enumerate(e.msgstr):
            got = set(PLACEHOLDER.findall(s))
            allowed = need | set(PLACEHOLDER.findall(sources[0]))
            if not got <= allowed or (len(e.msgstr) == 1 and got != need) or \
                    (m.plural is None and got != need):
                problems.append("%s: %r: the translation has %s, the English %s"
                                % (where, e.key, sorted(got) or "no {n}", sorted(need) or "no {n}"))
                break
            if "|" in s and "|" not in m.key:
                problems.append("%s: %r: a '|' in the translation (forms go in msgstr[N])" % (where, e.key))
                break
    missing = [k for k in wanted if k not in seen]
    if missing:
        problems.append("%s: %d texts of the template missing (run tools/i18n.py update): %r..."
                        % (rel, len(missing), missing[0]))
    return problems, (translated, len(messages))


def main(argv):
    command = argv[1] if len(argv) > 1 else "check"
    os.chdir(ROOT)
    try:
        messages, dynamic = extract()
    except ValueError as e:
        print("i18n: %s" % e, file=sys.stderr)
        return 1
    template = render_template(messages)
    if command == "extract":
        os.makedirs(I18N_DIR, exist_ok=True)
        with open(TEMPLATE, "w", encoding="utf-8") as f:
            f.write(template)
        print("i18n: %d texts written to %s (%d calls pass a variable: their texts are marked with N_)"
              % (len(messages), TEMPLATE, len(dynamic)))
        return 0
    if command == "update":
        for path in language_files():
            with open(path, encoding="utf-8") as f:
                entries = parse_po(f.read(), path)
            head = next(e for e in entries if e.msgid == "")
            forms = nplurals(header_fields(entries)) or 2
            translations = {e.key: e for e in entries if e.msgid}
            with open(path, "w", encoding="utf-8") as f:
                f.write(render_po(head, messages, translations, forms))
            print("i18n: %s updated" % os.path.relpath(path, ROOT))
        return 0
    if command in ("check", "coverage"):
        failed = False
        if command == "check":
            try:
                with open(TEMPLATE, encoding="utf-8") as f:
                    current = f.read()
            except OSError:
                current = None
            if current != template:
                print("i18n: %s does not match the code: run python3 -I tools/i18n.py extract (and update)"
                      % TEMPLATE)
                failed = True
        for path in language_files():
            problems, (done, total) = check_po(path, messages)
            code = os.path.basename(path)[:-3]
            with open(path, encoding="utf-8") as f:
                draft = header_fields(parse_po(f.read(), path)).get("X-Draft") if not problems else None
            print("i18n: %-8s %3d/%d translated (%5.1f%%)%s"
                  % (code, done, total, 100.0 * done / max(1, total), "  draft: " + draft if draft else ""))
            if command == "check":
                for p in problems:
                    print("  " + p)
                failed = failed or bool(problems)
        if command == "check" and not failed:
            print("i18n: %d texts; the template matches the code" % len(messages))
        return 1 if failed else 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
