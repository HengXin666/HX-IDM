// Plain node test (node --test browser/test): the extension's background against a fake browser API.
// Cookies here are fake test values; nothing real is read.
"use strict";
const test = require("node:test");
const assert = require("node:assert/strict");
const path = require("node:path");
const { fakeBrowser } = require("./fakebrowser");

globalThis.HXIDM_NO_AUTOSTART = true;
const H = require(path.join(__dirname, "..", "core.js"));
require(path.join(__dirname, "..", "background.js"));

const UA = "Mozilla/5.0 (X11; Linux x86_64; rv:162.0) Gecko/20100101 Firefox/162.0";
const COOKIES = {
  default: { "files.example": [{ name: "sid", value: "fake1", path: "/" }, { name: "pref", value: "fake2", path: "/dl" }] },
  "firefox-container-2": { "files.example": [{ name: "sid", value: "work-fake", path: "/" }] },
};
const okHost = (msg) => (msg.type === "ping" ? { ok: true, running: true } : { ok: true, via: "instance" });

function boot(opts = {}) {
  const api = fakeBrowser({ cookies: COOKIES, native: okHost, ...opts });
  const bg = H.start(api, { userAgent: UA, now: () => 1000, fetch: opts.fetch });
  return { api, bg };
}

function item(extra = {}) {
  return {
    id: 1,
    url: "https://files.example/dl/big.iso",
    referrer: "https://files.example/page",
    filename: "/home/u/Downloads/big.iso",
    totalBytes: 734003200,
    fileSize: -1,
    incognito: false,
    ...extra,
  };
}

const adds = (api) => api.named("native").map((c) => c.args[1]).filter((m) => m.type === "add");

test("core: exclude rules, cookie header, link groups", () => {
  const rules = H.parseExclude("# comment\n.exe\n*.cdn.example\nhttps://a.example/private/*\nplain.example\n");
  assert.deepEqual(rules.map((r) => r.kind), ["ext", "host", "url", "host"]);
  assert.ok(H.excludedBy(rules, "https://x.example/setup.EXE", ""));
  assert.ok(H.excludedBy(rules, "https://img.cdn.example/a.zip", ""));
  assert.ok(H.excludedBy(rules, "https://cdn.example/a.zip", ""));
  assert.ok(H.excludedBy(rules, "https://a.example/private/x.zip", ""));
  assert.ok(H.excludedBy(rules, "https://dl.plain.example/a.zip", ""));
  assert.equal(H.excludedBy(rules, "https://a.example/public/x.zip", "x.zip"), null);
  assert.equal(H.excludedBy(rules, "https://notplain.example/a", ""), null);

  assert.equal(H.cookieHeader(COOKIES.default["files.example"]), "pref=fake2; sid=fake1");
  const many = Array.from({ length: 600 }, (_, i) => `https://h${i % 2}.example/f${i}`);
  const groups = H.groupLinks(["magnet:?xt=urn:btih:00", "https://h0.example/f0#x", "javascript:void(0)", ...many]);
  assert.equal(groups.reduce((n, g) => n + g.urls.length, 0), H.MAX_LINKS);
  assert.deepEqual(groups.map((g) => g.host), ["", "h0.example", "h1.example"]);
});

test("firefox: a download is paused, handed over with cookies, then cancelled and erased", async () => {
  const { api, bg } = boot();
  api.downloads.onCreated.fire(item({ cookieStoreId: "firefox-container-2" }));
  await bg.settle();
  const [msg] = adds(api);
  assert.deepEqual(msg, {
    type: "add",
    url: "https://files.example/dl/big.iso",
    referer: "https://files.example/page",
    fileName: "big.iso",
    size: 734003200,
    cookie: "sid=work-fake",
    userAgent: UA,
  });
  assert.equal(api.named("cookies")[0].args[0].storeId, "firefox-container-2");
  assert.deepEqual(api.calls.map((c) => c.name).filter((n) => n !== "cookies"), ["pause", "native", "cancel", "erase"]);
  assert.equal(api.named("download").length, 0);
});

test("firefox: HX-IDM unreachable -> the paused download resumes in the browser", async () => {
  const { api, bg } = boot({ native: null });
  api.downloads.onCreated.fire(item());
  await bg.settle();
  assert.deepEqual(api.calls.map((c) => c.name).filter((n) => n !== "cookies"), ["pause", "native", "resume"]);
});

test("firefox: not resumable -> re-downloaded by the browser, and that download is left alone", async () => {
  const { api, bg } = boot({ native: () => ({ ok: false, error: "HX-IDM is not running" }), resumeFails: true });
  api.downloads.onCreated.fire(item({ cookieStoreId: "firefox-container-2" }));
  await bg.settle();
  const [again] = api.named("download");
  assert.deepEqual(again.args[0], { url: "https://files.example/dl/big.iso", cookieStoreId: "firefox-container-2" });
  const before = api.calls.length;
  api.downloads.onCreated.fire(item({ id: 99, byExtensionId: "hx-idm@hengxin666" }));
  api.downloads.onCreated.fire(item({ id: 100 })); // same url within the bypass window
  await bg.settle();
  assert.equal(api.calls.length, before);
});

test("firefox: a download that finished before it could be paused stays with the browser", async () => {
  const { api, bg } = boot({ pauseFails: true, state: "complete" });
  api.downloads.onCreated.fire(item({ totalBytes: 900 }));
  await bg.settle();
  assert.deepEqual(api.calls.map((c) => c.name), ["pause", "search"]);

  const running = boot({ pauseFails: true });
  running.api.downloads.onCreated.fire(item());
  await running.bg.settle();
  assert.deepEqual(running.api.calls.map((c) => c.name).filter((n) => n !== "cookies"), ["pause", "search", "cancel", "erase", "native"]);
});

test("left to the browser: disabled, small, excluded, private, blob:, Alt+Click", async () => {
  const cases = [
    [{ enabled: false }, item()],
    [{ minSizeKb: 1024 }, item({ totalBytes: 4096 })],
    [{ exclude: ".iso" }, item()],
    [{ exclude: "files.example" }, item()],
    [{}, item({ incognito: true })],
    [{}, item({ url: "blob:https://files.example/1234" })],
  ];
  for (const [storage, it] of cases) {
    const { api, bg } = boot({ storage });
    api.downloads.onCreated.fire(it);
    await bg.settle();
    assert.equal(api.calls.length, 0, JSON.stringify(storage));
  }
  const { api, bg } = boot();
  await api.message({ type: "bypass", url: "https://files.example/dl/big.iso" });
  api.downloads.onCreated.fire(item());
  await bg.settle();
  assert.equal(api.calls.length, 0);

  const priv = boot({ storage: { includePrivate: true } });
  priv.api.downloads.onCreated.fire(item({ incognito: true }));
  await priv.bg.settle();
  assert.equal(adds(priv.api).length, 1);
});

test("unknown size is taken over even with a minimum size", async () => {
  const { api, bg } = boot({ storage: { minSizeKb: 1024 } });
  api.downloads.onCreated.fire(item({ totalBytes: -1 }));
  await bg.settle();
  assert.equal(adds(api).length, 1);
  assert.equal(adds(api)[0].size, undefined);
});

test("REST fallback when no native host is registered", async () => {
  const posts = [];
  const fetch = async (url, init) => {
    posts.push({ url, init });
    return { ok: true, json: async () => ({ tasks: [{ id: "1" }] }) };
  };
  const { api, bg } = boot({ native: null, fetch, storage: { token: "test-token", apiUrl: "http://127.0.0.1:17800/" } });
  api.downloads.onCreated.fire(item());
  await bg.settle();
  assert.equal(posts.length, 1);
  assert.equal(posts[0].url, "http://127.0.0.1:17800/api/v1/tasks");
  assert.equal(posts[0].init.headers.Authorization, "Bearer test-token");
  const body = JSON.parse(posts[0].init.body);
  assert.equal(body.type, undefined);
  assert.equal(body.url, "https://files.example/dl/big.iso");
  assert.deepEqual(api.calls.map((c) => c.name).filter((n) => n !== "cookies"), ["pause", "native", "cancel", "erase"]);
});

test("chrome: cancelled before suggest(), re-downloaded when HX-IDM cannot take it", async () => {
  const { api, bg } = boot({ firefox: false, native: null });
  api.downloads.onDeterminingFilename.fns[0](item(), () => api.calls.push({ name: "suggest" }));
  await bg.settle();
  const names = api.calls.map((c) => c.name);
  assert.ok(names.indexOf("cancel") >= 0 && names.indexOf("cancel") < names.indexOf("suggest"), names.join());
  assert.deepEqual(api.named("download")[0].args[0], { url: "https://files.example/dl/big.iso" });
  assert.equal(api.named("pause").length, 0);
});

test("context menus: link, media, all links grouped per host with each host's cookies", async () => {
  const links = ["https://files.example/a.zip", "https://other.example/b.zip", "magnet:?xt=urn:btih:abc", "https://files.example/a.zip"];
  const { api, bg } = boot({ links });
  api.runtime.onInstalled.fire();
  assert.deepEqual(api.menus.map((m) => m.id), ["hxidm-link", "hxidm-media", "hxidm-all"]);
  assert.equal(api.menus[2].title, "用 HX-IDM 下载全部链接");

  const tab = { id: 5, url: "https://files.example/page" };
  api.contextMenus.onClicked.fire({ menuItemId: "hxidm-link", linkUrl: "https://files.example/a.zip", pageUrl: tab.url }, tab);
  api.contextMenus.onClicked.fire({ menuItemId: "hxidm-link", linkUrl: "magnet:?xt=urn:btih:abc", pageUrl: tab.url }, tab);
  await bg.settle();
  let sent = adds(api);
  const byUrl = (u) => sent.find((m) => m.url === u);
  assert.equal(byUrl("https://files.example/a.zip").cookie, "pref=fake2; sid=fake1");
  assert.equal(byUrl("magnet:?xt=urn:btih:abc").cookie, undefined);

  api.calls.length = 0;
  api.contextMenus.onClicked.fire({ menuItemId: "hxidm-all", pageUrl: tab.url }, tab);
  await bg.settle();
  sent = adds(api);
  assert.deepEqual(api.named("executeScript")[0].args[0], { tabId: 5 });
  assert.deepEqual(sent.map((m) => m.urls), [["https://files.example/a.zip"], ["https://other.example/b.zip"], ["magnet:?xt=urn:btih:abc"]]);
  assert.equal(sent[0].cookie, "pref=fake2; sid=fake1");
  assert.equal(sent[1].cookie, undefined);
  assert.equal(sent[2].cookie, undefined);
  assert.ok(sent.every((m) => m.referer === tab.url));
});

test("magnet clicks go to HX-IDM unless switched off", async () => {
  const on = boot();
  assert.equal(await on.api.message({ type: "magnet", url: "magnet:?xt=urn:btih:abc" }, { tab: { url: "https://t.example/" } }), true);
  assert.equal(adds(on.api)[0].referer, "https://t.example/");

  const down = boot({ native: null });
  assert.equal(await down.api.message({ type: "magnet", url: "magnet:?xt=urn:btih:abc" }), false); // page opens it itself

  const off = boot({ storage: { captureMagnet: false } });
  assert.equal(await off.api.message({ type: "magnet", url: "magnet:?xt=urn:btih:abc" }), false);
  assert.equal(off.api.named("native").length, 0);
});

test("diagnose tells running, stopped and missing hosts apart", async () => {
  assert.equal((await boot().api.message({ type: "diagnose" })).native, "ok");
  const stopped = boot({ native: () => ({ ok: false, host: true, running: false }) });
  assert.equal((await stopped.api.message({ type: "diagnose" })).native, "stopped");
  const missing = await boot({ native: null }).api.message({ type: "diagnose" });
  assert.equal(missing.native, "missing");
  assert.match(missing.nativeError, /No such native application/);
});
