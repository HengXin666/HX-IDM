// 天翼云盘 (cloud.189.cn) share resolver: share code (+ 访问码) -> share info -> folder tree -> signed direct links.
// Share info and listing are the web page's own open endpoints; the download url needs the user's login:
// the login Cookie (resolve() headers, filled by core from the browser session, or the settings) is traded for an
// accessToken at ssoH5.action (read from the redirect chain), and getFileDownloadUrl is signed with
// md5("AccessToken=…&Timestamp=…&dt=1&fileId=…&shareId=…"). If no accessToken comes back, the same call is tried on
// the web host with the Cookie itself.

const UA = 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36';
const PAGE = 100;
const MAX_FILES = 3000;
const PARALLEL = 6;
const TOKEN_TTL_MS = 30 * 60 * 1000;
const LOGIN_CODES = /InvalidSessionKey|InvalidAccessToken|UserInvalidOpenToken|NotLogin|InvalidToken|AccessTokenExpired|InvalidSignature|UserNotLogin/i;

// ---- md5 (RFC 1321) over UTF-8 ---------------------------------------------------------------------------------------

function utf8(s) {
  const bin = unescape(encodeURIComponent(s));
  const out = new Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

const MD5_S = [7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
  5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
  6, 10, 15, 21];
const MD5_K = (function () {
  const k = [];
  for (let i = 0; i < 64; i++) k.push((Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296)) | 0);
  return k;
})();

function md5Hex(str) {
  const msg = utf8(str);
  const bitLen = msg.length * 8;
  msg.push(0x80);
  while (msg.length % 64 !== 56) msg.push(0);
  for (let i = 0; i < 8; i++) msg.push(i < 4 ? (bitLen >>> (i * 8)) & 0xff : 0);
  let a0 = 0x67452301, b0 = 0xefcdab89 | 0, c0 = 0x98badcfe | 0, d0 = 0x10325476;
  const w = new Array(16);
  for (let off = 0; off < msg.length; off += 64) {
    for (let i = 0; i < 16; i++)
      w[i] = msg[off + i * 4] | (msg[off + i * 4 + 1] << 8) | (msg[off + i * 4 + 2] << 16) | (msg[off + i * 4 + 3] << 24);
    let a = a0, b = b0, c = c0, d = d0;
    for (let i = 0; i < 64; i++) {
      let f, g;
      if (i < 16) { f = (b & c) | (~b & d); g = i; }
      else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) % 16; }
      else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) % 16; }
      else { f = c ^ (b | ~d); g = (7 * i) % 16; }
      const t = d;
      d = c;
      c = b;
      const x = (a + f + MD5_K[i] + w[g]) | 0;
      b = (b + ((x << MD5_S[i]) | (x >>> (32 - MD5_S[i])))) | 0;
      a = t;
    }
    a0 = (a0 + a) | 0; b0 = (b0 + b) | 0; c0 = (c0 + c) | 0; d0 = (d0 + d) | 0;
  }
  let hex = '';
  [a0, b0, c0, d0].forEach(function (h) {
    for (let i = 0; i < 4; i++) {
      const byte = (h >>> (i * 8)) & 0xff;
      hex += (byte < 16 ? '0' : '') + byte.toString(16);
    }
  });
  return hex;
}

// ---- helpers -------------------------------------------------------------------------------------------------------

function hostOf(url) {
  const m = /^https?:\/\/([^\/?#]+)/i.exec(url);
  return m ? m[1].toLowerCase() : '';
}

function query(url, key) {
  const m = new RegExp('[?&#]' + key + '=([^&#]*)').exec(url);
  if (!m) return '';
  try { return decodeURIComponent(m[1].replace(/\+/g, ' ')); } catch (e) { return m[1]; }
}

function folderName(name) {
  const s = String(name || '').replace(/[\u0000-\u001f\u007f\/\\:*?"<>|]/g, '_')
    .replace(/\s+/g, ' ').replace(/^[\s.]+|[\s.]+$/g, '');
  if (/^(con|prn|aux|nul|com\d|lpt\d)$/i.test(s)) return '_' + s;
  return Array.from(s).slice(0, 120).join('').replace(/[\s.]+$/, '');
}

function params(o) {
  return Object.keys(o).map(function (k) { return k + '=' + encodeURIComponent(String(o[k])); }).join('&');
}

function ok(r) {
  return r && (r.res_code === 0 || r.res_code === '0');
}

function err(message, login) {
  const e = new Error(message);
  e.login = !!login;
  return e;
}

function why(r) {
  return String((r && (r.res_message || r.res_code || r.errorMsg || r.errorCode)) || 'unknown');
}

// Login trouble by code or message (the message is often a short English phrase like "expired")
function loginError(r) {
  return LOGIN_CODES.test(String((r && r.res_code) || '')) || LOGIN_CODES.test(String((r && r.errorCode) || ''));
}

function shareError(r) {
  const code = String((r && r.res_code) || '');
  const text = {
    ShareInfoNotFound: '分享不存在',
    ShareNotFound: '分享不存在',
    FileNotFound: '分享的文件已删除',
    ShareExpiredError: '分享已过期',
    ShareAuditWaiting: '分享还在审核',
    ShareAuditNotPass: '分享没有通过审核',
    ShareAccessCodeError: '访问码不对',
    ShareNotFoundFlatDir: '这个分享要先转存到自己的网盘才能下载 (暂不支持)'
  }[code];
  return text || why(r);
}

function webBase() { return String(hx.settings.webBase || 'https://cloud.189.cn').replace(/\/+$/, ''); }
function apiBase() { return String(hx.settings.apiBase || 'https://api.cloud.189.cn').replace(/\/+$/, ''); }

// The login cookie only ever goes to 天翼's own hosts (or the configured ones)
function cookieAllowed(url) {
  const h = hostOf(url).replace(/:\d+$/, '');
  return /(^|\.)189\.cn$/.test(h) || hostOf(url) === hostOf(webBase()) || hostOf(url) === hostOf(apiBase());
}

function* getJson(url, headers) {
  const h = { 'User-Agent': UA, Accept: 'application/json;charset=UTF-8', Referer: webBase() + '/' };
  for (const k in headers || {}) h[k] = headers[k];
  const res = yield hx.fetch(url, { headers: h, credentials: 'omit' });
  let body;
  try { body = JSON.parse(res.text); } catch (e) { body = null; }
  if (!body) {
    if (res.status === 401 || res.status === 403) throw err('天翼云盘拒绝访问 (HTTP ' + res.status + '), 可能需要重新登录', true);
    throw err('天翼云盘返回的不是 JSON (HTTP ' + res.status + ')');
  }
  return body;
}

// ---- share info and listing ----------------------------------------------------------------------------------------

function* shareInfo(code, accessCode, cookie) {
  const info = yield* getJson(webBase() + '/api/open/share/getShareInfoByCodeV2.action?' +
    params({ noCache: Math.random(), shareCode: code }), { Cookie: cookie });
  if (!ok(info)) throw err(shareError(info), loginError(info));
  const needs = Number(info.needAccessCode || 0) === 1 || (Number(info.shareMode) === 1 && !info.shareId);
  if (needs || (accessCode && !info.shareId)) {
    if (!accessCode) throw err('这个分享需要访问码: 在链接后加 ?pwd=访问码, 或在新建下载里填提取码');
    const chk = yield* getJson(webBase() + '/api/open/share/checkAccessCode.action?' +
      params({ noCache: Math.random(), shareCode: code, accessCode: accessCode }), { Cookie: cookie });
    if (!ok(chk) || !chk.shareId) throw err(chk && chk.res_code && chk.res_code !== 0 ? shareError(chk) : '访问码不对');
    info.shareId = chk.shareId;
  }
  if (!info.shareId) throw err('没有拿到 shareId');
  return info;
}

function* listDir(info, accessCode, cookie, dirId, prefix, out) {
  for (let page = 1; ; page++) {
    const r = yield* getJson(webBase() + '/api/open/share/listShareDir.action?' + params({
      noCache: Math.random(), pageNum: page, pageSize: PAGE, fileId: dirId, shareDirFileId: dirId, isFolder: true,
      shareId: info.shareId, shareMode: info.shareMode === undefined ? 3 : info.shareMode, iconOption: 5,
      orderBy: 'lastOpTime', descending: true, accessCode: accessCode || ''
    }), { Cookie: cookie });
    if (!ok(r)) throw err('列目录失败: ' + shareError(r), loginError(r));
    const ao = r.fileListAO || {};
    const files = ao.fileList || [];
    const folders = ao.folderList || [];
    for (const f of files) {
      if (out.length >= MAX_FILES) return;
      out.push({ id: String(f.id), path: prefix + f.name, size: Number(f.size), md5: f.md5 || '' });
    }
    for (const d of folders)
      yield* listDir(info, accessCode, cookie, String(d.id), prefix + folderName(d.name) + '/', out);
    const seen = files.length + folders.length;
    if (seen < PAGE || (ao.count !== undefined && page * PAGE >= Number(ao.count))) return;
  }
}

// ---- accessToken ---------------------------------------------------------------------------------------------------

const tokens = {};   // md5(cookie) -> {token, at}

function* accessToken(cookie, fresh) {
  const key = md5Hex(cookie);
  const hit = tokens[key];
  if (!fresh && hit && Date.now() - hit.at < TOKEN_TTL_MS) return hit.token;
  let url = apiBase() + '/open/oauth2/ssoH5.action';
  for (let hop = 0; hop < 8; hop++) {
    const headers = { 'User-Agent': UA, Accept: 'application/json;charset=UTF-8' };
    if (cookieAllowed(url)) headers.Cookie = cookie;
    const res = yield hx.fetch(url, { headers: headers, redirect: 'manual', credentials: 'omit' });
    const location = res.headers.location ? hx.resolveUrl(url, res.headers.location) : '';
    const token = query(location, 'accessToken') || query(res.url || '', 'accessToken');
    if (token) {
      tokens[key] = { token: token, at: Date.now() };
      return token;
    }
    if (!location) {
      let body = null;
      try { body = JSON.parse(res.text); } catch (e) { body = null; }
      if (body && body.accessToken) {
        tokens[key] = { token: String(body.accessToken), at: Date.now() };
        return tokens[key].token;
      }
      return '';
    }
    url = location;
  }
  return '';
}

// ---- download urls -------------------------------------------------------------------------------------------------

function cleanUrl(u) {
  return String(u || '').replace(/&amp;/g, '&');
}

function* signedUrl(token, fileId, shareId) {
  const ts = String(Date.now());
  const sign = md5Hex('AccessToken=' + token + '&Timestamp=' + ts + '&dt=1&fileId=' + fileId + '&shareId=' + shareId);
  return yield* getJson(apiBase() + '/open/file/getFileDownloadUrl.action?' +
    params({ fileId: fileId, dt: 1, shareId: shareId }), {
    AccessToken: token, Timestamp: ts, 'Sign-Type': '1', Signature: sign
  });
}

function* cookieUrl(cookie, fileId, shareId) {
  return yield* getJson(webBase() + '/api/open/file/getFileDownloadUrl.action?' +
    params({ noCache: Math.random(), fileId: fileId, dt: 1, shareId: shareId }), { Cookie: cookie, 'Sign-Type': '1' });
}

function* downloadUrl(state, cookie, fileId, shareId) {
  for (let attempt = 0; attempt < 2; attempt++) {
    if (state.token === undefined || attempt > 0) state.token = yield* accessToken(cookie, attempt > 0);
    const r = state.token ? yield* signedUrl(state.token, fileId, shareId) : yield* cookieUrl(cookie, fileId, shareId);
    if (ok(r) && r.fileDownloadUrl) return cleanUrl(r.fileDownloadUrl);
    if (!loginError(r)) throw err('取直链失败: ' + why(r));
    if (!state.token) break;
  }
  throw err('天翼云盘登录失效, 请在火狐重新登录 cloud.189.cn', true);
}

// ---- resolve -------------------------------------------------------------------------------------------------------

function shareCode(url) {
  const t = /\/t\/([A-Za-z0-9]+)/.exec(url);
  return t ? t[1] : query(url, 'code');
}

function* resolve(url, headers) {
  try {
    const cookie = String((headers && (headers.Cookie || headers.cookie)) || hx.settings.cookie || '').trim();
    if (!cookie)
      return { items: [], needsLogin: true, error: '需要登录天翼云盘: 在火狐登录 cloud.189.cn 后再试, 或在插件设置里填 Cookie' };
    const code = shareCode(url);
    if (!code) return { items: [], error: '链接里没有分享码' };
    const accessCode = query(url, 'pwd') || query(url, 'passcode') || query(url, 'accessCode');
    const info = yield* shareInfo(code, accessCode, cookie);
    const folder = info.isFolder === true || info.isFolder === 'true' || info.isFolder === 1;
    const name = folder ? folderName(info.fileName) : '';
    const files = [];
    if (folder) yield* listDir(info, accessCode, cookie, String(info.fileId), '', files);
    else files.push({ id: String(info.fileId), path: String(info.fileName), size: Number(info.fileSize), md5: info.md5 || '' });
    if (!files.length) return { items: [], error: '分享里没有文件' };

    const state = {};
    const urls = new Array(files.length);
    // First one alone (it fetches the accessToken), then a few at a time
    urls[0] = yield* downloadUrl(state, cookie, files[0].id, info.shareId);
    for (let i = 1; i < files.length; i += PARALLEL) {
      const batch = [];
      for (let j = i; j < Math.min(files.length, i + PARALLEL); j++)
        batch.push(hx.async(downloadUrl)(state, cookie, files[j].id, info.shareId));
      const got = yield Promise.all(batch);
      for (let j = 0; j < got.length; j++) urls[i + j] = got[j];
    }
    return {
      items: files.map(function (f, i) {
        return {
          title: (name ? name + '/' : '') + f.path,
          url: urls[i],
          size: isFinite(f.size) ? f.size : -1,
          headers: { 'User-Agent': UA },
          extra: { md5: f.md5, 'share.code': accessCode, 'group.name': name }
        };
      })
    };
  } catch (e) {
    return { items: [], needsLogin: !!e.login, error: e.message };
  }
}

module.exports = { resolve: resolve };
