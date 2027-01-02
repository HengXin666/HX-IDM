// 蓝奏云 (lanzou*.com) share resolver, no login.
// File share: page -> (iframe /fn? page) -> POST the page's own ajax (sign fields read from its script) -> dom/file/?x
// -> that link answers 302 (the file) or a "verify" page whose ajax.php gives the file url.
// Folder share: POST the page's folder ajax (password, page n) -> one item per file, each a file share url that
// accelerate() turns into a direct link when the download starts (links expire; a big folder would not fit one call).
// Every host may answer with an Aliyun WAF page (acw_sc__v2 challenge): the cookie is computed here and the request
// sent again. Cookies are kept per resolve, per host; the plugin's shared cookie jar is not used.

const UA = 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36';
const WAF_KEY = '3000176000856006061501533003690027800375';   // used when the challenge page's own key is not found
const MAX_PAGES = 40;                                          // folder pages of 50
const DEAD = /文件取消分享了|文件不存在|来晚啦|分享已过期|已被删除/;

// ---- small helpers -------------------------------------------------------------------------------------------------

function hostOf(url) {
  const m = /^https?:\/\/([^\/?#]+)/i.exec(url);
  return m ? m[1].toLowerCase() : '';
}

function query(url, key) {
  const m = new RegExp('[?&]' + key + '=([^&#]*)').exec(url);
  if (!m) return '';
  try { return decodeURIComponent(m[1].replace(/\+/g, ' ')); } catch (e) { return m[1]; }
}

function withoutQuery(url, key) {
  return url.replace(new RegExp('([?&])' + key + '=[^&#]*&?'), '$1').replace(/[?&]$/, '');
}

function form(fields) {
  return Object.keys(fields).map(function (k) {
    return encodeURIComponent(k) + '=' + encodeURIComponent(String(fields[k])).replace(/%20/g, '+');
  }).join('&');
}

function b64decode(s) {
  const abc = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
  let bits = 0, n = 0, out = '';
  for (let i = 0; i < s.length; i++) {
    const v = abc.indexOf(s[i]);
    if (v < 0) continue;
    bits = (bits << 6) | v;
    n += 6;
    if (n >= 8) { n -= 8; out += String.fromCharCode((bits >> n) & 0xff); }
  }
  return out;
}

function folderName(name) {
  const s = String(name || '').replace(/[\u0000-\u001f\u007f\/\\:*?"<>|]/g, '_')
    .replace(/\s+/g, ' ').replace(/^[\s.]+|[\s.]+$/g, '');
  if (/^(con|prn|aux|nul|com\d|lpt\d)$/i.test(s)) return '_' + s;
  return Array.from(s).slice(0, 120).join('').replace(/[\s.]+$/, '');
}

function htmlText(s) {
  return String(s || '').replace(/<[^>]*>/g, '').replace(/&nbsp;/g, ' ').replace(/&amp;/g, '&')
    .replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&#39;/g, "'").trim();
}

function fail(message) {
  const e = new Error(message);
  e.lanzou = true;
  return e;
}

// ---- Aliyun WAF (acw_sc__v2) ---------------------------------------------------------------------------------------

function isChallenge(text) {
  return /var\s+arg1\s*=\s*'[0-9A-F]+'/.test(text) && text.length < 20000;
}

// The page hides its XOR key in its string table, base64 with the letter case swapped; take it from there
function challengeKey(text) {
  const re = /'([A-Za-z0-9+\/=]{40,80})'/g;
  let m;
  while ((m = re.exec(text))) {
    const swapped = m[1].replace(/[A-Za-z]/g, function (c) {
      return c === c.toUpperCase() ? c.toLowerCase() : c.toUpperCase();
    });
    const plain = b64decode(swapped);
    if (/^[0-9a-f]{40}$/.test(plain)) return plain;
  }
  return WAF_KEY;
}

function acwCookie(text) {
  const arg1 = /var\s+arg1\s*=\s*'([0-9A-F]+)'/.exec(text)[1];
  const mm = /var\s+m\s*=\s*\[([^\]]+)\]/.exec(text);
  if (!mm) throw fail('蓝奏云防火墙页面格式变了 (acw_sc__v2)');
  const order = mm[1].split(',').map(function (x) { return parseInt(x, x.trim().indexOf('0x') === 0 ? 16 : 10); });
  const q = [];
  for (let x = 0; x < arg1.length; x++)
    for (let z = 0; z < order.length; z++)
      if (order[z] === x + 1) q[z] = arg1[x];
  const u = q.join('');
  const key = challengeKey(text);
  let v = '';
  for (let i = 0; i < u.length && i < key.length; i += 2) {
    const b = (parseInt(u.substr(i, 2), 16) ^ parseInt(key.substr(i, 2), 16)).toString(16);
    v += b.length === 1 ? '0' + b : b;
  }
  return v;
}

// ---- http with a per-resolve cookie jar ----------------------------------------------------------------------------

function Session() { this.jar = {}; }

Session.prototype.cookieFor = function (url) {
  const c = this.jar[hostOf(url)] || {};
  return Object.keys(c).map(function (k) { return k + '=' + c[k]; }).join('; ');
};

Session.prototype.keep = function (url, cookies) {
  const h = hostOf(url);
  this.jar[h] = this.jar[h] || {};
  for (const k in cookies || {}) this.jar[h][k] = cookies[k];
};

// GET or POST; answers the WAF challenge (at most twice) and keeps Set-Cookie
Session.prototype.request = function* (url, opts) {
  opts = opts || {};
  for (let attempt = 0; ; attempt++) {
    const headers = { 'User-Agent': UA, 'Accept-Language': 'zh-CN,zh;q=0.9' };
    if (opts.referer) headers.Referer = opts.referer;
    if (opts.body !== undefined) {
      headers['Content-Type'] = 'application/x-www-form-urlencoded; charset=UTF-8';
      headers['X-Requested-With'] = 'XMLHttpRequest';
      headers.Accept = 'application/json, text/javascript, */*';
    }
    const cookie = this.cookieFor(url);
    if (cookie) headers.Cookie = cookie;
    const res = yield hx.fetch(url, {
      method: opts.body !== undefined ? 'POST' : 'GET',
      body: opts.body,
      headers: headers,
      redirect: opts.manual ? 'manual' : 'follow',
      credentials: 'omit'
    });
    this.keep(url, res.cookies);
    if (isChallenge(res.text || '') && attempt < 2) {
      this.keep(url, { acw_sc__v2: acwCookie(res.text) });
      continue;
    }
    if (isChallenge(res.text || '')) throw fail('蓝奏云防火墙一直拦截 (acw_sc__v2), 请稍后再试');
    return res;
  }
};

function* json(session, url, fields, referer) {
  const res = yield* session.request(url, { body: form(fields), referer: referer });
  if (res.status !== 200) throw fail('HTTP ' + res.status + ' ' + url);
  try { return JSON.parse(res.text); } catch (e) { throw fail('蓝奏云返回的不是 JSON: ' + url); }
}

// ---- reading the page's own script ---------------------------------------------------------------------------------

// Inline scripts only, comments removed (the pages carry commented-out decoy ajax calls)
function script(html) {
  let src = '';
  const re = /<script(?![^>]*\bsrc=)[^>]*>([\s\S]*?)<\/script>/gi;
  let m;
  while ((m = re.exec(html))) src += m[1] + '\n';
  let out = '', i = 0, quote = '';
  while (i < src.length) {
    const c = src[i];
    if (quote) {
      out += c;
      if (c === '\\') { out += src[i + 1] || ''; i += 2; continue; }
      if (c === quote || c === '\n') quote = '';
      i++;
    } else if (c === '/' && src[i + 1] === '/') {
      while (i < src.length && src[i] !== '\n') i++;
    } else if (c === '/' && src[i + 1] === '*') {
      const end = src.indexOf('*/', i + 2);
      i = end < 0 ? src.length : end + 2;
    } else {
      if (c === "'" || c === '"') quote = c;
      out += c;
      i++;
    }
  }
  return out;
}

function literal(v) {
  if (/^'/.test(v)) return v.slice(1, -1);
  if (/^"/.test(v)) return v.slice(1, -1);
  return v;
}

// Last plain assignment of each variable wins, as when the script runs top to bottom
function variables(js) {
  const vars = {};
  const re = /(?:^|[;{}\s])(?:var\s+|let\s+|const\s+)?([A-Za-z_$][\w$]*)\s*=\s*('[^'\n]*'|"[^"\n]*"|-?\d+(?:\.\d+)?)\s*;/g;
  let m;
  while ((m = re.exec(js))) vars[m[1]] = literal(m[2]);
  return vars;
}

// The first $.ajax-style { url: '...', data: {...} } in the script, data values resolved
function ajaxCall(html, overrides) {
  const js = script(html);
  const m = /url\s*:\s*'([^']+)'[\s\S]*?data\s*:\s*\{([^}]*)\}/.exec(js);
  if (!m) return null;
  const vars = variables(js);
  const data = {};
  const re = /['"]?([\w$]+)['"]?\s*:\s*('[^']*'|"[^"]*"|-?\d+(?:\.\d+)?|[A-Za-z_$][\w$]*)/g;
  let f;
  while ((f = re.exec(m[2]))) {
    const key = f[1], raw = f[2];
    let value;
    if (/^['"\d-]/.test(raw)) value = literal(raw);
    else if (overrides && Object.prototype.hasOwnProperty.call(overrides, raw)) value = overrides[raw];
    else if (Object.prototype.hasOwnProperty.call(vars, raw)) value = vars[raw];
    else value = '';
    data[key] = value;
  }
  return { url: m[1], data: data, vars: vars };
}

function pageTitle(html) {
  const m = /<title>([^<]*)<\/title>/i.exec(html);
  return m ? htmlText(m[1]).replace(/\s*-\s*蓝奏云\s*$/, '') : '';
}

function sizeText(html) {
  const m = /(?:文件大小|大小)\s*[:：]\s*(?:<\/span>)?\s*([\d.]+\s*[KMGT]?B?)/i.exec(html);
  return m ? m[1].trim() : '';
}

// ---- resolving -----------------------------------------------------------------------------------------------------

function sharePassword(url) {
  return query(url, 'pwd') || query(url, 'passcode') || '';
}

// dom/file/?x -> the real file url
function* finalUrl(session, link, referer) {
  const down = { 'down_ip': '1' };
  session.keep(link, down);
  const res = yield* session.request(link, { manual: true, referer: referer });
  if (res.status >= 300 && res.status < 400 && res.headers.location)
    return hx.resolveUrl(link, res.headers.location);
  if (res.status !== 200) throw fail('取直链失败: HTTP ' + res.status);
  const type = res.headers['content-type'] || '';
  if (!/text\/html/i.test(type)) return link;   // served the file itself
  // "网络异常, 需要验证" page: its visible button (class "submit", not "goto") posts ajax.php
  const button = /class="submit"\s*>\s*<div[^>]*onclick="down_r\((\d+)\)/.exec(res.text);
  const call = ajaxCall(res.text, { el: button ? button[1] : '2' });
  if (!call) throw fail('蓝奏云下载页格式变了');
  const r = yield* json(session, hx.resolveUrl(link, call.url), call.data, link);
  if (String(r.zt) !== '1' || !r.url) throw fail('蓝奏云验证失败: ' + (r.inf || r.info || r.zt));
  return hx.resolveUrl(link, r.url);
}

function linkFrom(r) {
  if (String(r.zt) !== '1' || !r.url || r.url === 0) return '';
  return String(r.dom || '') + '/file/' + r.url;
}

// One file share page -> {title, url, sizeText}
function* resolveFile(session, shareUrl, password, html) {
  if (html === undefined) {
    const page = yield* session.request(shareUrl, {});
    if (page.status !== 200) throw fail('HTTP ' + page.status + ' ' + shareUrl);
    html = page.text;
  }
  if (DEAD.test(html)) throw fail('分享不存在或已取消');
  let title = pageTitle(html);
  const size = sizeText(html);
  let r;
  const frame = /<iframe[^>]*\bsrc="(\/?fn\?[^"]+)"/i.exec(html);
  if (frame) {
    const fnUrl = hx.resolveUrl(shareUrl, frame[1]);
    const fn = yield* session.request(fnUrl, { referer: shareUrl });
    const call = ajaxCall(fn.text, {});
    if (!call) throw fail('蓝奏云页面格式变了 (fn)');
    r = yield* json(session, hx.resolveUrl(fnUrl, call.url), call.data, fnUrl);
  } else {
    const call = ajaxCall(html, { pwd: password });
    if (!call || !/downprocess/.test(JSON.stringify(call.data))) throw fail('蓝奏云页面格式变了');
    if (!password) throw fail('这个分享需要提取码: 在链接后加 ?pwd=提取码, 或在新建下载里填提取码');
    r = yield* json(session, hx.resolveUrl(shareUrl, call.url), call.data, shareUrl);
    if (r.inf && r.inf !== 0 && String(r.zt) === '1') title = htmlText(r.inf);
  }
  const link = linkFrom(r);
  if (!link) {
    const why = htmlText(r.inf || r.info || '');
    if (/密码/.test(why)) throw fail('提取码不对: ' + why);
    throw fail('蓝奏云没有给出下载地址' + (why ? ': ' + why : ''));
  }
  const url = yield* finalUrl(session, link, shareUrl);
  if (!title || title === '文件') title = query(url, 'fn') || title;
  return { title: title, url: url, sizeText: size };
}

function* resolveFolder(session, shareUrl, password, html) {
  const name = folderName(pageTitle(html));
  const items = [];
  for (let pg = 1; pg <= MAX_PAGES; pg++) {
    const call = ajaxCall(html, { pwd: password, pgs: pg });
    if (!call) throw fail('蓝奏云文件夹页面格式变了');
    if ('pg' in call.data) call.data.pg = pg;
    const r = yield* json(session, hx.resolveUrl(shareUrl, call.url), call.data, shareUrl);
    const zt = String(r.zt);
    if (zt === '2') break;   // empty folder
    if (zt !== '1') {
      const why = htmlText(r.info || r.inf || '');
      if (zt === '3' || /密码/.test(why))
        throw fail(password ? '提取码不对: ' + why : '这个文件夹需要提取码: 在链接后加 ?pwd=提取码, 或在新建下载里填提取码');
      throw fail('蓝奏云文件夹: ' + (why || 'zt ' + zt));
    }
    const list = r.text || [];
    for (const f of list) {
      if (String(f.t) === '1' || String(f.id) === '-1') continue;   // ads
      const file = hx.resolveUrl(shareUrl, '/' + f.id);
      items.push({
        title: (name ? name + '/' : '') + htmlText(f.name_all),
        url: file,
        headers: { 'User-Agent': UA, Referer: shareUrl },
        extra: { sizeText: String(f.size || ''), 'group.name': name, 'share.code': password }
      });
    }
    if (list.length < 50) break;
  }
  return items;
}

function isFolderPage(html) {
  const call = ajaxCall(html, {});
  return !!call && (/folder|filemore/i.test(call.url) || ('fid' in call.data && 'pg' in call.data));
}

function* resolve(url) {
  try {
    const password = sharePassword(url);
    const shareUrl = withoutQuery(withoutQuery(url, 'pwd'), 'passcode');
    const session = new Session();
    const page = yield* session.request(shareUrl, {});
    if (page.status !== 200) return { items: [], error: 'HTTP ' + page.status };
    if (DEAD.test(page.text)) return { items: [], error: '分享不存在或已取消' };
    if (isFolderPage(page.text)) {
      const items = yield* resolveFolder(session, shareUrl, password, page.text);
      if (!items.length) return { items: [], error: '文件夹是空的' };
      return { items: items };
    }
    const f = yield* resolveFile(session, shareUrl, password, page.text);
    return {
      items: [{
        title: f.title,
        url: f.url,
        headers: { 'User-Agent': UA, Referer: shareUrl },
        extra: { sizeText: f.sizeText, 'share.code': password }
      }]
    };
  } catch (e) {
    return { items: [], error: e.message };
  }
}

// A file of a folder share, when its download starts: share page url -> direct link
function* accelerate(spec) {
  const password = sharePassword(spec.source);
  const shareUrl = withoutQuery(withoutQuery(spec.source, 'pwd'), 'passcode');
  const f = yield* resolveFile(new Session(), shareUrl, password);
  spec.source = f.url;
  spec.headers = spec.headers || {};
  spec.headers['User-Agent'] = UA;
  spec.headers.Referer = shareUrl;
  return spec;
}

module.exports = { resolve: resolve, accelerate: accelerate };
