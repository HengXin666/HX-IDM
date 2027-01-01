// HX-IDM extension background (Firefox event page, Chrome / Edge service worker): download takeover, context menus,
// magnet: clicks, media sniffing, delivery to the app. Decisions live in core.js.
// Delivery: native messaging host "org.hx.idm" (the app itself, which starts HX-IDM in the background when it is not
// running), then the REST API (/api/v1/tasks) with the token from options. Nothing reachable: the browser keeps it.
if (typeof importScripts === "function" && !globalThis.HXIDM) importScripts("core.js");

globalThis.HXIDM.start = function start(api, env = {}) {
  const H = globalThis.HXIDM;
  const HOST = "org.hx.idm";
  const BYPASS_MS = 15000;
  const MEDIA_LIMIT = 50;
  const MEDIA_TYPES = [
    { kind: "hls", ext: /\.m3u8(\?|#|$)/i, mime: /mpegurl/i },
    { kind: "dash", ext: /\.mpd(\?|#|$)/i, mime: /dash\+xml/i },
    { kind: "mp4", ext: /\.mp4(\?|#|$)/i, mime: /^video\/mp4/i },
  ];
  const now = env.now || (() => Date.now());
  const userAgent = env.userAgent ?? (typeof navigator !== "undefined" ? navigator.userAgent : "");
  const doFetch = env.fetch || ((...a) => fetch(...a));
  const isFirefox = typeof api.runtime.getBrowserInfo === "function";

  const bypass = new Map(); // url -> expiry: Alt+Click, and downloads handed back to the browser
  const handled = new Set(); // download ids already decided

  async function settings() {
    return { ...H.DEFAULTS, ...(await api.storage.local.get(Object.keys(H.DEFAULTS))) };
  }

  function bypassed(url) {
    const until = bypass.get(url);
    if (until && until > now()) return true;
    bypass.delete(url);
    return false;
  }

  // Unpartitioned cookies of the url's own store (container tab / private window); never logged.
  async function cookiesFor(url, storeId) {
    const query = { url };
    if (storeId) query.storeId = storeId;
    try {
      return H.cookieHeader(await api.cookies.getAll(query));
    } catch {
      if (!isFirefox) return "";
      try {
        return H.cookieHeader(await api.cookies.getAll({ ...query, firstPartyDomain: null })); // first-party isolation
      } catch {
        return "";
      }
    }
  }

  // -> "ok" | "stopped" (host answered, app not reachable) | "missing" (no host registered)
  async function native(message) {
    try {
      const reply = await api.runtime.sendNativeMessage(HOST, message);
      return { state: reply && reply.ok ? "ok" : "stopped", reply };
    } catch (e) {
      return { state: "missing", error: String(e && e.message ? e.message : e) };
    }
  }

  async function rest(cfg, body) {
    if (!cfg.token) return null;
    try {
      const res = await doFetch(`${cfg.apiUrl.replace(/\/$/, "")}/api/v1/tasks`, {
        method: "POST",
        headers: { "Content-Type": "application/json", Authorization: `Bearer ${cfg.token}` },
        body: JSON.stringify(body),
      });
      return res.ok ? await res.json() : null;
    } catch {
      return null;
    }
  }

  // message: { type:"add", url|urls, referer, cookie, userAgent, fileName, size }. -> true when HX-IDM took it.
  async function deliver(message) {
    const cfg = await settings();
    const { type, ...body } = message;
    if (cfg.preferNative && (await native(message)).state === "ok") return true;
    if (await rest(cfg, body)) return true;
    return !cfg.preferNative && (await native(message)).state === "ok";
  }

  async function sendUrl(url, referer, storeId) {
    const message = { type: "add", url, referer: referer || "", userAgent };
    if (!url.startsWith("magnet:")) {
      const cookie = await cookiesFor(url, storeId);
      if (cookie) message.cookie = cookie;
    }
    return deliver(message);
  }

  async function giveBack(item, paused) {
    const url = item.finalUrl || item.url;
    if (paused) {
      try {
        await api.downloads.resume(item.id);
        return;
      } catch {
        await api.downloads.cancel(item.id).catch(() => {});
        await api.downloads.erase({ id: item.id }).catch(() => {});
      }
    }
    bypass.set(url, now() + BYPASS_MS);
    const again = { url };
    if (isFirefox && item.cookieStoreId) again.cookieStoreId = item.cookieStoreId;
    if (isFirefox && item.incognito) again.incognito = true;
    await api.downloads.download(again).catch(() => {});
  }

  async function finished(id) {
    const [found] = await api.downloads.search({ id }).catch(() => []);
    return Boolean(found && found.state === "complete");
  }

  // Firefox: pause, hand over, then cancel + erase (or resume when HX-IDM cannot take it). Chrome: cancelled before a
  // byte is written, re-downloaded when HX-IDM cannot take it.
  async function takeOver(item, { pauseFirst }) {
    handled.add(item.id);
    let paused = false;
    if (pauseFirst) {
      paused = await api.downloads.pause(item.id).then(() => true, () => false);
      if (!paused && (await finished(item.id))) return false; // small file already saved: the browser keeps it
    }
    if (!paused) {
      await api.downloads.cancel(item.id).catch(() => {});
      await api.downloads.erase({ id: item.id }).catch(() => {});
    }
    const url = item.finalUrl || item.url;
    const message = H.addMessage(item, await cookiesFor(url, item.cookieStoreId), userAgent);
    if (await deliver(message)) {
      if (paused) {
        await api.downloads.cancel(item.id).catch(() => {});
        await api.downloads.erase({ id: item.id }).catch(() => {});
      }
      return true;
    }
    await giveBack(item, paused);
    return false;
  }

  async function consider(item) {
    if (handled.has(item.id)) return { take: false, reason: "handled" };
    const verdict = H.decide(item, await settings(), { selfId: api.runtime.id, bypassed });
    if (!verdict.take) handled.add(item.id);
    return verdict;
  }

  const ready = [];
  if (api.downloads.onDeterminingFilename) {
    api.downloads.onDeterminingFilename.addListener((item, suggest) => {
      ready.push(
        consider(item).then((v) => {
          const taking = v.take ? takeOver(item, { pauseFirst: false }) : false; // cancel is issued before suggest()
          suggest();
          return taking;
        })
      );
      return true;
    });
  } else {
    api.downloads.onCreated.addListener((item) => {
      ready.push(consider(item).then((v) => (v.take ? takeOver(item, { pauseFirst: true }) : false)));
    });
  }

  // Context menus.
  function createMenus() {
    const t = (key, fallback) => (api.i18n && api.i18n.getMessage(key)) || fallback;
    api.contextMenus.removeAll(() => {
      api.contextMenus.create({ id: "hxidm-link", title: t("menuSend", "用 HX-IDM 下载"), contexts: ["link"] });
      api.contextMenus.create({ id: "hxidm-media", title: t("menuSend", "用 HX-IDM 下载"), contexts: ["video", "audio", "image"] });
      api.contextMenus.create({ id: "hxidm-all", title: t("menuAll", "用 HX-IDM 下载全部链接"), contexts: ["page", "selection"] });
    });
  }
  api.runtime.onInstalled.addListener(createMenus);
  api.runtime.onStartup.addListener(createMenus);

  async function sendAllLinks(tab, pageUrl) {
    let urls = [];
    try {
      const results = await api.scripting.executeScript({ target: { tabId: tab.id }, func: H.collectPageLinks });
      urls = (results || []).flatMap((r) => r.result || []);
    } catch {
      return 0;
    }
    let sent = 0;
    for (const group of H.groupLinks(urls)) {
      const message = { type: "add", urls: group.urls, referer: pageUrl || "", userAgent };
      if (group.host) {
        const cookie = await cookiesFor(group.urls[0], tab.cookieStoreId);
        if (cookie) message.cookie = cookie;
      }
      if (await deliver(message)) sent += group.urls.length;
    }
    return sent;
  }

  api.contextMenus.onClicked.addListener((info, tab) => {
    const store = tab && tab.cookieStoreId;
    if (info.menuItemId === "hxidm-all" && tab) ready.push(sendAllLinks(tab, info.pageUrl));
    else if (info.menuItemId === "hxidm-link" && info.linkUrl) ready.push(sendUrl(info.linkUrl, info.pageUrl, store));
    else if (info.menuItemId === "hxidm-media" && info.srcUrl) ready.push(sendUrl(info.srcUrl, info.pageUrl, store));
  });

  // Media sniffing: m3u8 / mpd / mp4 responses per tab (storage.session survives worker / event page restarts).
  function mediaKind(url, headers) {
    const type = (headers || []).find((h) => h.name.toLowerCase() === "content-type")?.value || "";
    return MEDIA_TYPES.find((m) => m.ext.test(url) || m.mime.test(type))?.kind || null;
  }
  async function mediaFor(tabId) {
    const key = `media:${tabId}`;
    return (await api.storage.session.get(key))[key] || [];
  }
  async function recordMedia(tabId, entry) {
    const key = `media:${tabId}`;
    const list = (await mediaFor(tabId)).filter((m) => m.url !== entry.url);
    list.unshift(entry);
    await api.storage.session.set({ [key]: list.slice(0, MEDIA_LIMIT) });
    api.action.setBadgeText({ tabId, text: String(Math.min(list.length, MEDIA_LIMIT)) });
  }
  if (api.webRequest) {
    api.webRequest.onHeadersReceived.addListener(
      (details) => {
        if (details.tabId < 0) return;
        if (details.type === "main_frame") {
          api.storage.session.remove(`media:${details.tabId}`);
          api.action.setBadgeText({ tabId: details.tabId, text: "" });
          return;
        }
        const kind = mediaKind(details.url, details.responseHeaders);
        if (!kind) return;
        const length = (details.responseHeaders || []).find((h) => h.name.toLowerCase() === "content-length")?.value;
        recordMedia(details.tabId, {
          url: details.url,
          kind,
          size: length ? Number(length) : -1,
          referer: details.documentUrl || details.originUrl || details.initiator || "",
          seenAt: now(),
        });
      },
      { urls: ["<all_urls>"], types: ["main_frame", "xmlhttprequest", "media", "other"] },
      ["responseHeaders"]
    );
    api.tabs.onRemoved.addListener((tabId) => api.storage.session.remove(`media:${tabId}`));
  }

  async function diagnose() {
    const cfg = await settings();
    const host = await native({ type: "ping" });
    let restState = { ok: false, error: cfg.token ? "" : "no token" };
    if (cfg.token) {
      try {
        const res = await doFetch(`${cfg.apiUrl.replace(/\/$/, "")}/api/v1/info`, { headers: { Authorization: `Bearer ${cfg.token}` } });
        restState = res.ok ? { ok: true, info: await res.json() } : { ok: false, error: `HTTP ${res.status}` };
      } catch (e) {
        restState = { ok: false, error: String(e) };
      }
    }
    const hostPermission = api.permissions ? await api.permissions.contains({ origins: ["<all_urls>"] }).catch(() => false) : true;
    return { native: host.state, nativeError: host.error || "", rest: restState, hostPermission };
  }

  async function magnet(msg, sender) {
    if (!(await settings()).captureMagnet) return false;
    return deliver({ type: "add", url: msg.url, referer: msg.referer || (sender.tab && sender.tab.url) || "", userAgent });
  }

  api.runtime.onMessage.addListener((msg, sender, reply) => {
    if (msg.type === "bypass") {
      bypass.set(msg.url, now() + BYPASS_MS);
      return false;
    }
    const work = {
      media: () => mediaFor(msg.tabId),
      send: () => sendUrl(msg.url, msg.referer, sender.tab && sender.tab.cookieStoreId),
      magnet: () => magnet(msg, sender),
      diagnose,
    }[msg.type];
    if (!work) return false;
    work().then(reply, () => reply(false));
    return true;
  });

  return { settle: () => Promise.all(ready.splice(0)), bypass };
};

if (!globalThis.HXIDM_NO_AUTOSTART) globalThis.HXIDM.start(globalThis.browser || globalThis.chrome);
