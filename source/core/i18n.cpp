#include "core/i18n.h"

#include <pthread.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

#include "core/fs.h"
#include "core/log.h"

namespace lib {

namespace {

const Language kLanguages[] = {
    {"en", "English"},
    {"uk", "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0"},
    {"de", "Deutsch"},
    {"fr", "Fran\xC3\xA7" "ais"},
    {"es", "Espa\xC3\xB1ol"},
    {"it", "Italiano"},
    {"pt-PT", "Portugu\xC3\xAAs (Portugal)"},
    {"pt-BR", "Portugu\xC3\xAAs (Brasil)"},
    {"pl", "Polski"},
    {"cs", "\xC4\x8C" "e\xC5\xA1tina"},
    {"nl", "Nederlands"},
    {"ru", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"},
    {"ja", "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E"},
    {"ko", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"},
    {"zh-Hans", "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87"},
    {"zh-Hant", "\xE7\xB9\x81\xE9\xAB\x94\xE4\xB8\xAD\xE6\x96\x87"},
    {"vi", "Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t"},
    {"fil", "Filipino"},
    {"id", "Bahasa Indonesia"},
};

struct Node {
    enum Kind : uint8_t { Number, N, Not, Negate, Binary, And, Or, Choose } kind = Number;
    char op[3] = {};
    uint64_t value = 0;
    int a = -1, b = -1, c = -1;
};

class PluralRule {
public:
    bool parse(std::string_view text) {
        text_ = text;
        pos_ = 0;
        nodes_.clear();
        ok_ = true;
        root_ = choose();
        skip_space();
        return ok_ && pos_ == text_.size() && root_ >= 0;
    }
    uint64_t eval(uint64_t n) const { return root_ < 0 ? 0 : eval(root_, n); }

private:
    uint64_t eval(int i, uint64_t n) const {
        const Node& x = nodes_[(size_t)i];
        switch (x.kind) {
            case Node::Number: return x.value;
            case Node::N: return n;
            case Node::Not: return eval(x.a, n) == 0;
            case Node::Negate: return (uint64_t)0 - eval(x.a, n);
            case Node::And: return eval(x.a, n) && eval(x.b, n);
            case Node::Or: return eval(x.a, n) || eval(x.b, n);
            case Node::Choose: return eval(x.a, n) ? eval(x.b, n) : eval(x.c, n);
            case Node::Binary: break;
        }
        const uint64_t l = eval(x.a, n), r = eval(x.b, n);
        const std::string_view op(x.op);
        if (op == "*") return l * r;
        if (op == "/") return r ? l / r : 0;
        if (op == "%") return r ? l % r : 0;
        if (op == "+") return l + r;
        if (op == "-") return l - r;
        if (op == "<") return l < r;
        if (op == ">") return l > r;
        if (op == "<=") return l <= r;
        if (op == ">=") return l >= r;
        if (op == "==") return l == r;
        return l != r;
    }
    void skip_space() {
        while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t')) ++pos_;
    }
    bool accept(std::string_view token) {
        skip_space();
        if (text_.substr(pos_, token.size()) != token) return false;
        if (token.size() == 1 && pos_ + 1 < text_.size() && text_[pos_ + 1] == '=' &&
            (token == "<" || token == ">" || token == "!" || token == "="))
            return false;
        pos_ += token.size();
        return true;
    }
    int add(Node node) {
        if (nodes_.size() > 256) {
            ok_ = false;
            return -1;
        }
        nodes_.push_back(node);
        return (int)nodes_.size() - 1;
    }
    int node(Node::Kind kind, int a, int b = -1, int c = -1) {
        if (a < 0 || (kind >= Node::Binary && b < 0) || (kind == Node::Choose && c < 0)) {
            ok_ = false;
            return -1;
        }
        Node x;
        x.kind = kind;
        x.a = a;
        x.b = b;
        x.c = c;
        return add(x);
    }
    int primary() {
        if (!ok_ || ++depth_ > 64) {
            ok_ = false;
            return -1;
        }
        int out = -1;
        skip_space();
        if (accept("(")) {
            out = choose();
            if (!accept(")")) ok_ = false;
        } else if (accept("!")) {
            out = node(Node::Not, primary());
        } else if (accept("-")) {
            out = node(Node::Negate, primary());
        } else if (accept("n")) {
            Node x;
            x.kind = Node::N;
            out = add(x);
        } else if (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
            Node x;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')
                x.value = x.value * 10 + (uint64_t)(text_[pos_++] - '0');
            out = add(x);
        } else {
            ok_ = false;
        }
        --depth_;
        return out;
    }
    int binary(int level) {
        static const char* const kLevels[4][4] = {
            {"*", "/", "%", nullptr}, {"+", "-", nullptr, nullptr}, {"<=", ">=", "<", ">"}, {"==", "!=", nullptr, nullptr}};
        if (level < 0) return primary();
        int left = binary(level - 1);
        for (bool more = true; more && ok_;) {
            more = false;
            for (const char* op : kLevels[level]) {
                if (!op || !accept(op)) continue;
                const int right = binary(level - 1);
                const int i = node(Node::Binary, left, right);
                if (i >= 0) std::snprintf(nodes_[(size_t)i].op, sizeof nodes_[(size_t)i].op, "%s", op);
                left = i;
                more = true;
                break;
            }
        }
        return left;
    }
    int logical_and() {
        int left = binary(3);
        while (ok_ && accept("&&")) left = node(Node::And, left, binary(3));
        return left;
    }
    int logical_or() {
        int left = logical_and();
        while (ok_ && accept("||")) left = node(Node::Or, left, logical_and());
        return left;
    }
    int choose() {
        const int cond = logical_or();
        if (!ok_ || !accept("?")) return cond;
        const int yes = choose();
        if (!accept(":")) {
            ok_ = false;
            return -1;
        }
        return node(Node::Choose, cond, yes, choose());
    }

    std::string_view text_;
    size_t pos_ = 0;
    int depth_ = 0;
    bool ok_ = true;
    int root_ = -1;
    std::vector<Node> nodes_;
};

bool read_plural_forms(std::string_view header, int& count, PluralRule& rule) {
    const size_t at = header.find("nplurals=");
    if (at == std::string_view::npos) return false;
    count = 0;
    size_t i = at + 9;
    while (i < header.size() && header[i] >= '0' && header[i] <= '9') count = count * 10 + (header[i++] - '0');
    const size_t p = header.find("plural=", i);
    if (count < 1 || count > 6 || p == std::string_view::npos) return false;
    std::string_view expr = header.substr(p + 7);
    expr = expr.substr(0, expr.find_first_of(";\n"));
    while (!expr.empty() && (expr.back() == ' ' || expr.back() == '\r')) expr.remove_suffix(1);
    return rule.parse(expr);
}

struct Catalog {
    std::string code;
    int forms = 2;
    PluralRule plural;
    std::deque<std::string> texts;
    std::unordered_map<std::string_view, std::vector<const char*>> index;

    size_t form(uint64_t n) const { return (size_t)plural.eval(n); }
};

bool unquote(std::string_view s, std::string& out) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') return false;
    for (size_t i = 1; i + 1 < s.size(); ++i) {
        char c = s[i];
        if (c == '\\' && i + 2 < s.size()) {
            c = s[++i];
            switch (c) {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case '"':
                case '\\': break;
                default: out += '\\'; break;
            }
        }
        out += c;
    }
    return true;
}

struct PoEntry {
    std::string msgid, plural;
    std::vector<std::string> msgstr;
    bool has_id = false, has_plural = false, fuzzy = false;
};

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool parse_po(std::string_view text, Catalog& out, std::string& problem) {
    PoEntry e;
    std::string* field = nullptr;
    bool have_header = false;
    int line_number = 0;
    auto fail = [&](const char* what) {
        problem = "line " + std::to_string(line_number) + ": " + what;
        return false;
    };
    auto finish = [&]() -> bool {
        if (!e.has_id) return true;
        if (e.msgid.empty()) {
            if (!e.msgstr.empty() && !read_plural_forms(e.msgstr[0], out.forms, out.plural))
                return fail("the header's Plural-Forms cannot be read");
            have_header = !e.msgstr.empty();
        } else if (!e.fuzzy && !e.msgstr.empty()) {
            bool all = true;
            for (const auto& s : e.msgstr) all = all && !s.empty();
            if (all) {
                out.texts.push_back(e.has_plural ? e.plural : e.msgid);
                const std::string_view key = out.texts.back();
                std::vector<const char*> forms;
                for (auto& s : e.msgstr) {
                    out.texts.push_back(std::move(s));
                    forms.push_back(out.texts.back().c_str());
                }
                out.index[key] = std::move(forms);
            }
        }
        e = PoEntry();
        field = nullptr;
        return true;
    };
    while (!text.empty()) {
        ++line_number;
        const size_t nl = text.find('\n');
        const std::string_view line = trim(text.substr(0, nl));
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (line.empty() || line.substr(0, 2) == "#~") continue;
        if (line[0] == '#') {
            if (e.has_id && !e.msgstr.empty() && !finish()) return false;
            if (line.substr(0, 2) == "#," && line.find("fuzzy") != std::string_view::npos) e.fuzzy = true;
            continue;
        }
        if (line[0] == '"') {
            if (!field) return fail("a string with no keyword before it");
            if (!unquote(line, *field)) return fail("not a quoted string");
            continue;
        }
        const size_t space = line.find_first_of(" \t");
        if (space == std::string_view::npos) return fail("a keyword with no string");
        const std::string_view keyword = line.substr(0, space), rest = trim(line.substr(space));
        if (keyword == "msgid") {
            if (e.has_id && !finish()) return false;
            e.has_id = true;
            field = &e.msgid;
        } else if (keyword == "msgid_plural") {
            if (!e.has_id) return fail("msgid_plural before msgid");
            e.has_plural = true;
            field = &e.plural;
        } else if (keyword == "msgstr" || keyword.substr(0, 7) == "msgstr[") {
            if (!e.has_id) return fail("msgstr before msgid");
            if (e.msgstr.size() >= 8) return fail("too many forms");
            e.msgstr.emplace_back();
            field = &e.msgstr.back();
        } else if (keyword == "msgctxt") {
            return fail("msgctxt is not used (the English text is the key)");
        } else {
            return fail("an unknown keyword");
        }
        if (!unquote(rest, *field)) return fail("not a quoted string");
    }
    if (!finish()) return false;
    if (!have_header) {
        problem = "no header (msgid \"\") with Plural-Forms";
        return false;
    }
    return true;
}

const Catalog& english() {
    static const Catalog* const catalog = [] {
        auto* c = new Catalog;
        c->code = "en";
        c->plural.parse("n != 1");
        return c;
    }();
    return *catalog;
}

pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
std::vector<std::unique_ptr<Catalog>>& loaded() {
    static auto* all = new std::vector<std::unique_ptr<Catalog>>;
    return *all;
}
std::string g_directory = "assets/i18n";
std::atomic<const Catalog*> g_current{nullptr};

const Catalog& current() {
    const Catalog* c = g_current.load(std::memory_order_acquire);
    return c ? *c : english();
}

const Catalog* find_loaded(const std::string& code) {
    auto& all = loaded();
    for (auto it = all.rbegin(); it != all.rend(); ++it)
        if ((*it)->code == code) return it->get();
    return nullptr;
}

const std::vector<const char*>* lookup(std::string_view en) {
    const Catalog* c = g_current.load(std::memory_order_acquire);
    if (!c) return nullptr;
    const auto found = c->index.find(en);
    return found == c->index.end() ? nullptr : &found->second;
}

}

const Language* languages(size_t& count) {
    count = sizeof kLanguages / sizeof kLanguages[0];
    return kLanguages;
}

std::string supported_language(const std::string& system) {
    std::string s;
    for (char c : system) s += c == '_' ? '-' : (char)std::tolower((unsigned char)c);
    s = s.substr(0, s.find('.'));
    const std::string lang = s.substr(0, s.find('-'));
    const std::string rest = s.size() > lang.size() ? s.substr(lang.size() + 1) : std::string();
    if (lang == "zh") {
        if (rest.find("hant") != std::string::npos || rest == "tw" || rest == "hk" || rest == "mo") return "zh-Hant";
        return "zh-Hans";
    }
    if (lang == "pt") return rest == "pt" ? "pt-PT" : "pt-BR";
    if (lang == "tl") return "fil";
    if (lang == "in") return "id";
    if (lang == "nb" || lang == "no") return "";
    size_t count = 0;
    const Language* all = languages(count);
    for (size_t i = 0; i < count; ++i)
        if (lang == all[i].code) return lang;
    return "";
}

void set_language_directory(const std::string& directory) {
    pthread_mutex_lock(&g_lock);
    g_directory = directory;
    pthread_mutex_unlock(&g_lock);
}

bool load_language(const std::string& code, std::string_view po, std::string* problem) {
    auto catalog = std::make_unique<Catalog>();
    catalog->code = code;
    std::string why;
    if (!parse_po(po, *catalog, why)) {
        if (problem) *problem = why;
        return false;
    }
    pthread_mutex_lock(&g_lock);
    loaded().push_back(std::move(catalog));
    const Catalog* now = g_current.load(std::memory_order_acquire);
    if (now && now->code == code) g_current.store(loaded().back().get(), std::memory_order_release);
    pthread_mutex_unlock(&g_lock);
    return true;
}

void set_language(const std::string& code) {
    if (code.empty() || code == "en") {
        g_current.store(nullptr, std::memory_order_release);
        return;
    }
    pthread_mutex_lock(&g_lock);
    const Catalog* found = find_loaded(code);
    const std::string path = join_path(g_directory, code + ".po");
    pthread_mutex_unlock(&g_lock);
    if (!found && supported_language(code) != code) {
        LOG("i18n: no language %s: English", code.c_str());
    } else if (!found) {
        std::string text, problem;
        if (!read_file(path, text, 4 << 20)) {
            LOG("i18n: %s missing: English", path.c_str());
        } else if (!load_language(code, text, &problem)) {
            LOG("i18n: %s: %s: English", path.c_str(), problem.c_str());
        } else {
            pthread_mutex_lock(&g_lock);
            found = find_loaded(code);
            pthread_mutex_unlock(&g_lock);
            LOG("i18n: %s: %zu texts, %zu KB", code.c_str(), found->index.size(), text.size() / 1024);
        }
    }
    g_current.store(found, std::memory_order_release);
}

const std::string& language() { return current().code; }

const char* T(const char* en) {
    if (!en) return "";
    const auto* forms = lookup(en);
    return forms ? (*forms)[0] : en;
}

std::string T(const std::string& en) {
    const auto* forms = lookup(en);
    return forms ? std::string((*forms)[0]) : en;
}

std::string fill(std::string text, std::initializer_list<std::string> args) {
    std::string out;
    out.reserve(text.size() + 32);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '{' && i + 2 < text.size() && text[i + 1] >= '1' && text[i + 1] <= '9' && text[i + 2] == '}') {
            const size_t n = (size_t)(text[i + 1] - '1');
            if (n < args.size()) {
                out += *(args.begin() + n);
                i += 2;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

std::string Tf(const char* en, std::initializer_list<std::string> args) { return fill(T(en), args); }

std::string Tf(const std::string& en, std::initializer_list<std::string> args) { return fill(T(en), args); }

std::string Tn(uint64_t n, const char* one, const char* other, std::initializer_list<std::string> args) {
    const Catalog* c = g_current.load(std::memory_order_acquire);
    if (c) {
        const auto found = c->index.find(other);
        if (found != c->index.end()) {
            const auto& forms = found->second;
            const size_t i = forms.size() == 1 ? 0 : std::min(c->form(n), forms.size() - 1);
            return fill(forms[i], args);
        }
    }
    return fill(n == 1 ? one : other, args);
}

int plural_form(const std::string& plural_forms, uint64_t n) {
    int count = 0;
    PluralRule rule;
    if (!read_plural_forms(plural_forms, count, rule)) return -1;
    const uint64_t form = rule.eval(n);
    return form < (uint64_t)count ? (int)form : -1;
}

}
