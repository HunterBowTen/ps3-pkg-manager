// lang.js: where the English page sends a browser, and what stops it. The script's path is in LANG_JS.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const { test } = require("node:test");
const vm = require("node:vm");

const script = fs.readFileSync(process.env.LANG_JS, "utf8");
const SITE = "https://main.example/";  // the main site, at a root; the page under test is in /app/
const FOLDERS = ["uk", "de", "fr", "es", "it", "pt-PT", "pt-BR", "pl", "cs", "nl", "ru", "ja", "ko", "zh-Hans", "zh-Hant",
  "vi", "fil", "id"];

// Opens a page as a browser with these languages would; returns where it was sent and what it kept.
function open({ languages, lang = "en", stored = null, storage = true, alternates = true, at = "http://localhost:8000/app/?a=1#download" }) {
  const links = alternates
    ? [["en", SITE], ...FOLDERS.map((f) => [f, SITE + f.toLowerCase() + "/"]), ["x-default", SITE]]
    : [];
  const listeners = {};
  const page = { sent: null, kept: stored, listeners };
  const url = new URL(at);
  vm.runInNewContext(script, {
    URL,
    navigator: { languages, language: languages[0] },
    location: { href: url.href, search: url.search, hash: url.hash, replace: (to) => { page.sent = to; } },
    localStorage: {
      getItem: () => { if (!storage) throw new Error("denied"); return page.kept; },
      setItem: (key, value) => { if (!storage) throw new Error("denied"); page.kept = value; },
    },
    document: {
      documentElement: { lang },
      querySelectorAll: () => links.map(([hreflang, href]) => ({ getAttribute: (n) => (n === "hreflang" ? hreflang : href) })),
      querySelector: () => page.menu || null,
      addEventListener: (type, listener) => { listeners[type] = listener; },
    },
  });
  return page;
}

const sent = (languages, rest = {}) => open({ languages, ...rest }).sent;

test("the English page follows the browser's language, on the host it was opened on", () => {
  assert.equal(sent(["uk-UA", "en"]), "/app/uk/?a=1#download");
  assert.equal(sent(["ja"]), "/app/ja/?a=1#download");
  assert.equal(sent(["de-AT"], { at: "http://localhost:8000/app/" }), "/app/de/");
});

test("Chinese and Portuguese go to the right one of their two versions", () => {
  assert.equal(sent(["zh-CN"]), "/app/zh-hans/?a=1#download");
  assert.equal(sent(["zh"]), "/app/zh-hans/?a=1#download");
  assert.equal(sent(["zh-TW"]), "/app/zh-hant/?a=1#download");
  assert.equal(sent(["zh-Hant-HK"]), "/app/zh-hant/?a=1#download");
  assert.equal(sent(["pt"]), "/app/pt-br/?a=1#download");
  assert.equal(sent(["pt-BR"]), "/app/pt-br/?a=1#download");
  assert.equal(sent(["pt-PT"]), "/app/pt-pt/?a=1#download");
  assert.equal(sent(["pt-AO"]), "/app/pt-pt/?a=1#download");
  assert.equal(sent(["tl-PH"]), "/app/fil/?a=1#download");
});

test("English first, or no language the page has, stays on the English page", () => {
  assert.equal(sent(["en-US", "uk"]), null);
  assert.equal(sent(["en"]), null);
  assert.equal(sent(["sv-SE", "nb"]), null);
  assert.equal(sent(["sv", "en-GB", "de"]), null);
  assert.equal(sent([]), null);
});

test("a language the page lacks is passed over for the next one", () => {
  assert.equal(sent(["sv", "pl", "en"]), "/app/pl/?a=1#download");
});

test("a page in another language never moves, nor a page with no versions", () => {
  assert.equal(sent(["uk"], { lang: "de" }), null);
  assert.equal(sent(["uk"], { alternates: false }), null);
});

test("a chosen language is kept and ends the sending", () => {
  assert.equal(sent(["uk"], { stored: "en" }), null);
  const page = open({ languages: ["en"], lang: "uk" });
  const link = { getAttribute: () => "en" };
  page.listeners.click({ target: { closest: (selector) => (selector === "a[hreflang]" ? link : null) } });
  assert.equal(page.kept, "en");
  page.listeners.click({ target: { closest: () => null } });
  assert.equal(page.kept, "en");
});

test("a browser that refuses storage is sent nowhere, so its choice in the menu holds", () => {
  const page = open({ languages: ["uk"], storage: false });
  assert.equal(page.sent, null);
  page.listeners.click({ target: { closest: () => ({ getAttribute: () => "de" }) } });
});

test("a click beside the open menu closes it, and so does Escape", () => {
  const page = open({ languages: ["en"] });
  let focused = false;
  page.menu = { open: true, contains: (node) => node === "inside", querySelector: () => ({ focus: () => { focused = true; } }) };
  page.listeners.click({ target: "inside" });
  assert.equal(page.menu.open, true);
  page.listeners.click({ target: "outside" });
  assert.equal(page.menu.open, false);
  page.menu.open = true;
  page.listeners.keydown({ key: "a" });
  assert.equal(page.menu.open, true);
  page.listeners.keydown({ key: "Escape" });
  assert.equal(page.menu.open, false);
  assert.equal(focused, true);
});
