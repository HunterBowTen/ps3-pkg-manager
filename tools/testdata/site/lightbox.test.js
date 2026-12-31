const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const { beforeEach, test } = require("node:test");
const vm = require("node:vm");

const script = fs.readFileSync(path.join(__dirname, "../../../site/lightbox.js"), "utf8");
let page;

class Element {
  constructor(tag) {
    this.tag = tag;
    this.attributes = {};
    this.children = [];
    this.listeners = {};
    this.classes = new Set();
    this.classList = { add: (name) => this.classes.add(name), remove: (name) => this.classes.delete(name) };
  }
  setAttribute(name, value) { this.attributes[name] = value; }
  append(...children) {
    children.forEach((child) => { child.parent = this; });
    this.children.push(...children);
  }
  querySelector(tag) { return this.children.find((child) => child.tag === tag) || null; }
  addEventListener(type, listener) { (this.listeners[type] ||= []).push(listener); }
  focus() { page.focused = this; }
  dispatch(type, details = {}) {
    const event = { target: this, defaultPrevented: false, preventDefault() { this.defaultPrevented = true; }, ...details };
    for (let node = this; node; node = ["click", "keydown"].includes(type) ? node.parent : null) {
      (node.listeners[type] || []).forEach((listener) => listener(event));
    }
    return event;
  }
  showModal() {
    assert.ok(!this.open);
    this.open = true;
  }
  close() {
    if (!this.open) return;
    this.open = false;
    this.dispatch("close");
  }
  pressEscape() {
    if (!this.dispatch("cancel").defaultPrevented) this.close();
  }
}

function imageLink(name, alt) {
  const link = new Element("a");
  link.href = `https://example.com/img/${name}`;
  const image = new Element("img");
  image.alt = alt;
  link.append(image);
  return link;
}

function load({ dialogSupported = true } = {}) {
  const textLink = new Element("a");
  textLink.href = "https://example.com/img/text.png";
  page = {
    root: new Element("html"),
    body: new Element("body"),
    links: [imageLink("one.png", "First screenshot"), imageLink("two.png", "Second screenshot")],
    textLink,
    focused: null,
  };
  const document = {
    documentElement: page.root,
    body: page.body,
    createElement: (tag) => new Element(tag),
    querySelectorAll: (selector) => {
      assert.equal(selector, 'a[href^="img/"], a[href^="../img/"]');
      return [...page.links, textLink];
    },
  };
  vm.runInNewContext(script, { document, window: dialogSupported ? { HTMLDialogElement: Element } : {} });
  page.dialog = page.body.querySelector("dialog");
}

function assertClosedBackAt(link) {
  assert.equal(page.dialog.open, false);
  assert.equal(page.focused, link);
  assert.ok(!page.root.classes.has("lightbox-open"));
}

beforeEach(() => load());

test("a click opens the described image without leaving the page", () => {
  const event = page.links[0].querySelector("img").dispatch("click");
  const picture = page.dialog.querySelector("img");
  const button = page.dialog.querySelector("button");
  assert.ok(event.defaultPrevented);
  assert.ok(page.dialog.open);
  assert.equal(picture.src, "https://example.com/img/one.png");
  assert.equal(picture.alt, "First screenshot");
  assert.equal(page.focused, button);
  assert.ok(page.dialog.attributes["aria-label"]);
  assert.ok(button.attributes["aria-label"]);
  assert.ok(page.root.classes.has("lightbox-open"));
});

test("the close button closes it and returns the focus", () => {
  page.links[0].dispatch("click");
  page.dialog.querySelector("button").dispatch("click");
  assertClosedBackAt(page.links[0]);
});

test("Escape closes it and returns the focus", () => {
  page.links[0].dispatch("click");
  page.dialog.pressEscape();
  assertClosedBackAt(page.links[0]);
});

test("a click on the background closes it, a click on the image does not", () => {
  page.links[0].dispatch("click");
  page.dialog.querySelector("img").dispatch("click");
  assert.ok(page.dialog.open);
  page.dialog.dispatch("click");
  assertClosedBackAt(page.links[0]);
});

test("Tab stays on the close button and other keys are left alone", () => {
  page.links[0].dispatch("click");
  const button = page.dialog.querySelector("button");
  page.focused = null;
  assert.ok(button.dispatch("keydown", { key: "Tab" }).defaultPrevented);
  assert.equal(page.focused, button);
  assert.ok(!button.dispatch("keydown", { key: "Enter" }).defaultPrevented);
});

test("another image can be opened afterwards", () => {
  page.links[0].dispatch("click");
  page.dialog.pressEscape();
  page.links[1].dispatch("click");
  assert.equal(page.dialog.querySelector("img").alt, "Second screenshot");
  page.dialog.pressEscape();
  assertClosedBackAt(page.links[1]);
});

test("clicks with a modifier key and text links keep the browser's behaviour", () => {
  for (const key of ["ctrlKey", "metaKey", "shiftKey", "altKey"]) {
    assert.ok(!page.links[0].dispatch("click", { [key]: true }).defaultPrevented, key);
  }
  assert.ok(!page.textLink.dispatch("click").defaultPrevented);
  assert.ok(!page.dialog.open);
});

test("without dialog support the links are left alone", () => {
  load({ dialogSupported: false });
  assert.ok(!page.dialog);
  assert.ok(!page.links[0].dispatch("click").defaultPrevented);
});
