// HX-IDM extension: the decisions, free of browser APIs (tested in node by browser/test/background.test.js).
// Loaded before background.js (Firefox "scripts", Chrome importScripts) and by options.html.
(function (root) {
  "use strict";

  const DEFAULTS = {
    enabled: true, // take over browser downloads
    captureMagnet: true, // a click on a magnet: link goes to HX-IDM
    includePrivate: false, // also take over downloads from private windows
    minSizeKb: 0, // leave smaller downloads (known size only) to the browser
    exclude: "", // one rule per line: .ext | host | *.host | url prefix (may contain *)
    preferNative: true,
    apiUrl: "http://127.0.0.1:17800",
    token: "",
  };

  const TAKE_SCHEMES = /^(https?|ftp):/i;
  const LINK_SCHEMES = /^(https?|ftp|magnet):/i;
  const MAX_LINKS = 500;

  function globToRegExp(glob) {
    const body = glob.replace(/[.+?^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*");
    return new RegExp(`^${body}`, "i");
  }

  // "  .exe\n*.example.com\n# note\nhttps://a.example/private/*" -> rules
  function parseExclude(text) {
    const rules = [];
    for (const raw of String(text || "").split(/\r?\n/)) {
      const line = raw.trim();
      if (!line || line.startsWith("#")) continue;
      if (/^\.[\w-]+$/.test(line)) rules.push({ kind: "ext", value: line.slice(1).toLowerCase() });
      else if (line.includes("/")) rules.push({ kind: "url", re: globToRegExp(line) });
      else rules.push({ kind: "host", value: line.replace(/^\*\./, "").toLowerCase() });
    }
    return rules;
  }

  function extensionOf(name) {
    const m = /\.([\w-]+)$/.exec(name || "");
    return m ? m[1].toLowerCase() : "";
  }

  function hostOf(url) {
    try {
      return new URL(url).hostname.toLowerCase();
    } catch {
      return "";
    }
  }

  function baseName(path) {
    return String(path || "").split(/[\\/]/).pop();
  }

  function urlFileName(url) {
    try {
      return decodeURIComponent(new URL(url).pathname.split("/").pop() || "");
    } catch {
      return "";
    }
  }

  function excludedBy(rules, url, fileName) {
    const host = hostOf(url);
    const ext = extensionOf(fileName) || extensionOf(urlFileName(url));
    return (
      rules.find(
        (r) =>
          (r.kind === "ext" && r.value === ext) ||
          (r.kind === "host" && host && (host === r.value || host.endsWith(`.${r.value}`))) ||
          (r.kind === "url" && r.re.test(url))
      ) || null
    );
  }

  // item: a downloads.DownloadItem. ctx: { selfId, bypassed(url) -> bool }.
  // -> { take: true } | { take: false, reason }
  function decide(item, cfg, ctx) {
    const url = item.finalUrl || item.url || "";
    if (!cfg.enabled) return { take: false, reason: "disabled" };
    if (item.byExtensionId && item.byExtensionId === ctx.selfId) return { take: false, reason: "own" };
    if (!TAKE_SCHEMES.test(url)) return { take: false, reason: "scheme" };
    if (ctx.bypassed(url) || ctx.bypassed(item.url)) return { take: false, reason: "bypass" };
    if (item.incognito && !cfg.includePrivate) return { take: false, reason: "private" };
    const size = item.fileSize > 0 ? item.fileSize : item.totalBytes;
    if (size > 0 && size < cfg.minSizeKb * 1024) return { take: false, reason: "small" };
    if (excludedBy(parseExclude(cfg.exclude), url, baseName(item.filename))) return { take: false, reason: "excluded" };
    return { take: true };
  }

  // RFC 6265 order: longer paths first; one header line.
  function cookieHeader(cookies) {
    const seen = new Set();
    return [...(cookies || [])]
      .sort((a, b) => (b.path || "").length - (a.path || "").length)
      .filter((c) => !seen.has(c.name) && seen.add(c.name))
      .map((c) => `${c.name}=${c.value}`)
      .join("; ");
  }

  // The message for the native host / REST body (minus type) for one browser download.
  function addMessage(item, cookie, userAgent) {
    const url = item.finalUrl || item.url;
    const msg = { type: "add", url, referer: item.referrer || "", fileName: baseName(item.filename) };
    const size = item.fileSize > 0 ? item.fileSize : item.totalBytes;
    if (size > 0) msg.size = size;
    if (cookie) msg.cookie = cookie;
    if (userAgent) msg.userAgent = userAgent;
    return msg;
  }

  // Links a page offers, deduplicated, magnet: included, at most MAX_LINKS, grouped per host so each add carries the
  // cookies of its own host. -> [{ host, urls }]
  function groupLinks(urls) {
    const groups = new Map();
    const seen = new Set();
    for (const raw of urls || []) {
      const url = String(raw || "").split("#")[0];
      if (!LINK_SCHEMES.test(url) || seen.has(url)) continue;
      seen.add(url);
      if (seen.size > MAX_LINKS) break;
      const host = url.startsWith("magnet:") ? "" : hostOf(url);
      if (!groups.has(host)) groups.set(host, []);
      groups.get(host).push(url);
    }
    return [...groups].map(([host, list]) => ({ host, urls: list }));
  }

  // Runs inside the page (scripting.executeScript): the links in the selection, or every link when nothing is selected.
  function collectPageLinks() {
    const sel = window.getSelection();
    const anchors = [...document.querySelectorAll("a[href]")];
    const picked = sel && !sel.isCollapsed ? anchors.filter((a) => sel.containsNode(a, true)) : anchors;
    return picked.map((a) => a.href);
  }

  const api = { DEFAULTS, MAX_LINKS, parseExclude, excludedBy, decide, cookieHeader, addMessage, groupLinks, collectPageLinks, baseName };
  root.HXIDM = Object.assign(root.HXIDM || {}, api);
  if (typeof module !== "undefined" && module.exports) module.exports = root.HXIDM;
})(typeof globalThis !== "undefined" ? globalThis : this);
