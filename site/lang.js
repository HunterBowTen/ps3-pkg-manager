// The page's languages.
//
// The English page sends a first-time visitor to their browser's language, when the page has it: the
// versions are the <link rel="alternate" hreflang> tags above this script. They name the pages of the main
// site; this site has the same folders, and the visitor stays on it. A language chosen in the menu
// or in the footer is remembered, and after that nobody is sent anywhere. A page in another language
// never moves: a link to it opens it, whoever follows the link.
(function () {
  "use strict";
  var KEY = "site-language";

  function chosen() {
    try { return localStorage.getItem(KEY); } catch (e) { return "no storage"; }
  }

  function remember(language) {
    try { localStorage.setItem(KEY, language); } catch (e) { /* private mode: nothing to keep */ }
  }

  // A browser's language as the page names it: zh-TW is zh-hant, pt-AO is pt-pt, uk-UA is uk.
  function named(tag) {
    tag = String(tag).toLowerCase();
    var base = tag.split("-")[0];
    if (base === "zh") return /hant|-tw|-hk|-mo/.test(tag) ? "zh-hant" : "zh-hans";
    if (base === "pt") return tag === "pt" || tag === "pt-br" ? "pt-br" : "pt-pt";
    if (base === "tl") return "fil";
    return base;
  }

  // The address for the first of the browser's languages the page has; none when that one is English.
  function pick(languages, versions) {
    for (var i = 0; i < languages.length; i++) {
      var name = named(languages[i]);
      if (name === "en") return null;
      if (versions[name]) return versions[name];
    }
    return null;
  }

  if (document.documentElement.lang === "en" && !chosen()) {
    var versions = {};
    var links = document.querySelectorAll('link[rel="alternate"][hreflang]');
    for (var i = 0; i < links.length; i++) {
      versions[links[i].getAttribute("hreflang").toLowerCase()] = links[i].getAttribute("href");
    }
    var languages = navigator.languages && navigator.languages.length ? navigator.languages : [navigator.language || ""];
    var address = pick(languages, versions);
    // The same folder next to this page (the English page is the root), so a visitor stays on this site.
    var folder = address && new URL(address, location.href).pathname.split("/").filter(Boolean).pop();
    if (folder) location.replace(new URL(folder + "/", location.href).pathname + location.search + location.hash);
  }

  document.addEventListener("click", function (event) {
    var target = event.target;
    var link = target && target.closest ? target.closest("a[hreflang]") : null;
    if (link) remember(link.getAttribute("hreflang"));
    var menu = document.querySelector("details.lang-menu[open]");
    if (menu && !menu.contains(target)) menu.open = false;
  });

  document.addEventListener("keydown", function (event) {
    var menu = event.key === "Escape" && document.querySelector("details.lang-menu[open]");
    if (menu) {
      menu.open = false;
      menu.querySelector("summary").focus();
    }
  });
})();
