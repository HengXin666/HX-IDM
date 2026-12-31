// HX-IDM extension background: interception, context menu, media sniffing, delivery to the app.
// Delivery order: native messaging host "org.hx.idm", then the REST API (/api/v1/tasks) with the token from options.

const HOST = "org.hx.idm";
const DEFAULTS = { enabled: true, preferNative: true, apiUrl: "http://127.0.0.1:17800", token: "", minSizeKb: 0 };
const BYPASS_MS = 15000;
const MEDIA_LIMIT = 50;
const MEDIA_TYPES = [
  { kind: "hls", ext: /\.m3u8(\?|#|$)/i, mime: /mpegurl/i },
  { kind: "dash", ext: /\.mpd(\?|#|$)/i, mime: /dash\+xml/i },
  { kind: "mp4", ext: /\.mp4(\?|#|$)/i, mime: /^video\/mp4/i },
];

const bypass = new Map(); // url -> expiry, Alt+Click and our own fallback re-downloads
const handled = new Set(); // download ids already decided

async function settings() {
  return { ...DEFAULTS, ...(await chrome.storage.local.get(Object.keys(DEFAULTS))) };
}

function isBypassed(url) {
  const until = bypass.get(url);
  if (until && until > Date.now()) return true;
  bypass.delete(url);
  return false;
}

async function cookieHeader(url) {
  try {
    const cookies = await chrome.cookies.getAll({ url });
    return cookies.map((c) => `${c.name}=${c.value}`).join("; ");
  } catch {
    return "";
  }
}

async function viaNative(message) {
  try {
    const reply = await chrome.runtime.sendNativeMessage(HOST, message);
    return reply && reply.ok ? reply : null;
  } catch {
    return null;
  }
}

async function viaRest(cfg, body) {
  try {
    const res = await fetch(`${cfg.apiUrl.replace(/\/$/, "")}/api/v1/tasks`, {
      method: "POST",
      headers: { "Content-Type": "application/json", Authorization: `Bearer ${cfg.token}` },
      body: JSON.stringify(body),
    });
    return res.ok ? await res.json() : null;
  } catch {
    return null;
  }
}

// item: { url, referer?, fileName? }. Returns true when HX-IDM accepted it.
async function sendToApp(item) {
  const cfg = await settings();
  const body = { url: item.url, referer: item.referer || "", fileName: item.fileName || "" };
  const cookie = await cookieHeader(item.url);
  if (cookie) body.cookie = cookie;
  body.userAgent = navigator.userAgent;
  const native = cfg.preferNative ? await viaNative({ type: "add", ...body }) : null;
  return Boolean(native || (await viaRest(cfg, body)) || (!cfg.preferNative && (await viaNative({ type: "add", ...body }))));
}

async function shouldIntercept(item) {
  const cfg = await settings();
  if (!cfg.enabled || handled.has(item.id)) return false;
  const url = item.finalUrl || item.url;
  if (!/^(https?|ftp):/i.test(url) || isBypassed(url) || isBypassed(item.url)) return false;
  const size = item.fileSize > 0 ? item.fileSize : item.totalBytes;
  return !(size > 0 && size < cfg.minSizeKb * 1024);
}

async function takeOver(item) {
  handled.add(item.id);
  const url = item.finalUrl || item.url;
  await chrome.downloads.cancel(item.id).catch(() => {});
  await chrome.downloads.erase({ id: item.id }).catch(() => {});
  const fileName = (item.filename || "").split(/[\\/]/).pop();
  if (await sendToApp({ url, referer: item.referrer, fileName })) return;
  bypass.set(url, Date.now() + BYPASS_MS); // app unreachable: give the download back to the browser
  chrome.downloads.download({ url });
}

if (chrome.downloads.onDeterminingFilename) {
  // Chrome / Edge: the download waits for suggest(), so it is cancelled before any byte lands on disk.
  chrome.downloads.onDeterminingFilename.addListener((item, suggest) => {
    shouldIntercept(item).then((take) => {
      if (take) takeOver(item);
      else handled.add(item.id);
      suggest();
    });
    return true;
  });
} else {
  // Firefox: no onDeterminingFilename; cancel as soon as the download is created.
  chrome.downloads.onCreated.addListener(async (item) => {
    if (await shouldIntercept(item)) takeOver(item);
  });
}

// Context menu.
function createMenus() {
  chrome.contextMenus.removeAll(() => {
    const title = chrome.i18n.getMessage("menuSend") || "用 HX-IDM 下载";
    chrome.contextMenus.create({ id: "hxidm-link", title, contexts: ["link"] });
    chrome.contextMenus.create({ id: "hxidm-media", title, contexts: ["video", "audio", "image"] });
  });
}
chrome.runtime.onInstalled.addListener(createMenus);
chrome.runtime.onStartup.addListener(createMenus);
chrome.contextMenus.onClicked.addListener((info) => {
  const url = info.menuItemId === "hxidm-link" ? info.linkUrl : info.srcUrl;
  if (url) sendToApp({ url, referer: info.pageUrl });
});

// Media sniffing: remember m3u8 / mpd / mp4 responses per tab (storage.session survives worker restarts).
function mediaKind(url, headers) {
  const type = (headers || []).find((h) => h.name.toLowerCase() === "content-type")?.value || "";
  return MEDIA_TYPES.find((m) => m.ext.test(url) || m.mime.test(type))?.kind || null;
}

async function mediaFor(tabId) {
  const key = `media:${tabId}`;
  return (await chrome.storage.session.get(key))[key] || [];
}

async function recordMedia(tabId, entry) {
  const key = `media:${tabId}`;
  const list = (await mediaFor(tabId)).filter((m) => m.url !== entry.url);
  list.unshift(entry);
  await chrome.storage.session.set({ [key]: list.slice(0, MEDIA_LIMIT) });
  chrome.action.setBadgeText({ tabId, text: String(Math.min(list.length, MEDIA_LIMIT)) });
}

chrome.webRequest.onHeadersReceived.addListener(
  (details) => {
    if (details.tabId < 0) return;
    if (details.type === "main_frame") {
      chrome.storage.session.remove(`media:${details.tabId}`);
      chrome.action.setBadgeText({ tabId: details.tabId, text: "" });
      return;
    }
    const kind = mediaKind(details.url, details.responseHeaders);
    if (!kind) return;
    const length = (details.responseHeaders || []).find((h) => h.name.toLowerCase() === "content-length")?.value;
    recordMedia(details.tabId, {
      url: details.url,
      kind,
      size: length ? Number(length) : -1,
      referer: details.initiator || details.documentUrl || "",
      seenAt: Date.now(),
    });
  },
  { urls: ["<all_urls>"], types: ["main_frame", "xmlhttprequest", "media", "other"] },
  ["responseHeaders"]
);

chrome.tabs.onRemoved.addListener((tabId) => chrome.storage.session.remove(`media:${tabId}`));

async function diagnose() {
  const cfg = await settings();
  const native = await viaNative({ type: "ping" });
  let rest = { ok: false, error: "" };
  try {
    const res = await fetch(`${cfg.apiUrl.replace(/\/$/, "")}/api/v1/info`, {
      headers: { Authorization: `Bearer ${cfg.token}` },
    });
    rest = res.ok ? { ok: true, info: await res.json() } : { ok: false, error: `HTTP ${res.status}` };
  } catch (e) {
    rest = { ok: false, error: String(e) };
  }
  return { native: Boolean(native), rest };
}

chrome.runtime.onMessage.addListener((msg, sender, reply) => {
  if (msg.type === "bypass") {
    bypass.set(msg.url, Date.now() + BYPASS_MS);
    return false;
  }
  const work = {
    media: () => mediaFor(msg.tabId),
    send: () => sendToApp({ url: msg.url, referer: msg.referer }),
    diagnose,
  }[msg.type];
  if (!work) return false;
  work().then(reply);
  return true;
});
