// 终音社 (mikuclub) resolver.
// Article page (/<id>): the theme inlines `window.__CONFIG_POST__ = {..., post_array_download: [{url, access_password,
// password_1..3, info, status}]}` for logged-in users only; anonymous requests get a 404 page with user_id 0.
// Each download point becomes one item: a netdisk share (with ?pwd=访问码, picked up by that netdisk's plugin) or a
// direct link. Extra keys: group.name (article title), share.code (访问码), unpack.password (解压码, \n separated).
// List page (/recent, /<category>[/<sub>]): `.post-list-container[data-parameters]` is the query the page's own
// script sends to wp-json/utils/v2/post_list; its first page comes back as article links to pick from.

const UA = 'Mozilla/5.0 (X11; Linux x86_64; rv:128.0) Gecko/20100101 Firefox/128.0';
const LOGIN_HINT = '在火狐里登录终音社后重试';

const NETDISKS = [
  [/(^|\.)pan\.baidu\.com$|(^|\.)yun\.baidu\.com$/, 'baidu', '百度网盘'],
  [/(^|\.)pan\.quark\.cn$/, 'quark', '夸克网盘'],
  [/(^|\.)(aliyundrive\.com|alipan\.com)$/, 'aliyun', '阿里云盘'],
  [/(^|\.)(123pan\.com|123pan\.cn|123684\.com|123865\.com|123912\.com|123592\.com)$/, '123pan', '123云盘'],
  [/(^|\.)(lanzou[a-z]?\.com|lanzn\.com|ilanzou\.com)$/, 'lanzou', '蓝奏云'],
  [/(^|\.)pan\.xunlei\.com$/, 'xunlei', '迅雷云盘'],
  [/(^|\.)cloud\.189\.cn$/, 'tianyi', '天翼云盘'],
  [/(^|\.)(115\.com|115cdn\.com|anxia\.com)$/, '115', '115网盘'],
  [/(^|\.)caiyun\.139\.com$|(^|\.)yun\.139\.com$/, 'caiyun', '移动云盘'],
  [/(^|\.)drive\.uc\.cn$/, 'uc', 'UC网盘'],
  [/(^|\.)mega\.(nz|co\.nz)$/, 'mega', 'MEGA'],
  [/(^|\.)(onedrive\.live\.com|1drv\.ms|sharepoint\.com)$/, 'onedrive', 'OneDrive'],
  [/(^|\.)drive\.google\.com$/, 'gdrive', 'Google Drive']
];

function hostOf(url) {
  const m = /^[a-z][a-z0-9+.-]*:\/\/([^\/?#:@]+)/i.exec(url);
  return m ? m[1].toLowerCase() : '';
}

function netdiskOf(url) {
  const host = hostOf(url);
  for (const d of NETDISKS) {
    if (d[0].test(host)) return { id: d[1], name: d[2] };
  }
  return null;
}

function decodeEntities(s) {
  return String(s || '').replace(/&(#x[0-9a-f]+|#\d+|amp|lt|gt|quot|apos|nbsp|#039);/gi, function (all, e) {
    const k = e.toLowerCase();
    if (k[0] === '#') {
      const n = k[1] === 'x' ? parseInt(k.slice(2), 16) : parseInt(k.slice(1), 10);
      return isNaN(n) ? all : String.fromCodePoint(n);
    }
    return { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ' }[k];
  });
}

// `window.<name> = {...};` -> object; the object is cut by brace depth outside strings, then JSON-parsed
function inlineConfig(html, name) {
  const at = html.indexOf('window.' + name);
  if (at < 0) return null;
  const start = html.indexOf('{', at);
  if (start < 0) return null;
  let depth = 0, inStr = false, esc = false;
  for (let i = start; i < html.length; i++) {
    const c = html[i];
    if (inStr) {
      if (esc) esc = false;
      else if (c === '\\') esc = true;
      else if (c === '"') inStr = false;
    } else if (c === '"') inStr = true;
    else if (c === '{') depth++;
    else if (c === '}' && --depth === 0) {
      try { return JSON.parse(html.slice(start, i + 1)); } catch (e) { return null; }
    }
  }
  return null;
}

// Article title as a folder name: no path separators or reserved chars, no trailing dots or spaces
function folderName(name) {
  const s = String(name || '').replace(/[\u0000-\u001f\u007f\/\\:*?"<>|]/g, '_')
    .replace(/\s+/g, ' ').replace(/^[\s.]+|[\s.]+$/g, '');
  if (/^(con|prn|aux|nul|com\d|lpt\d)$/i.test(s)) return '_' + s;
  return Array.from(s).slice(0, 120).join('').replace(/[\s.]+$/, '');
}

function articleTitle(html) {
  let m = /<h\d[^>]*class="[^"]*\barticle-title\b[^"]*"[^>]*>([\s\S]*?)<\/h\d>/i.exec(html);
  let t = m ? m[1].replace(/<[^>]+>/g, '') : '';
  if (!t.trim()) {
    m = /<title>([\s\S]*?)<\/title>/i.exec(html);
    t = m ? m[1].replace(/\s*[|\-–]\s*终音社\s*$/, '') : '';
  }
  return decodeEntities(t).replace(/\s+/g, ' ').trim();
}

// Share link with its 访问码 as ?pwd= (what the netdisk plugins read), unless the link already carries one
function withPwd(url, code) {
  if (!code || /[?&](pwd|password|passcode)=/i.test(url)) return url;
  const hash = url.indexOf('#');
  const base = hash < 0 ? url : url.slice(0, hash);
  const frag = hash < 0 ? '' : url.slice(hash);
  return base + (base.indexOf('?') < 0 ? '?' : '&') + 'pwd=' + encodeURIComponent(code) + frag;
}

function fileNameOf(url) {
  const path = url.replace(/[?#].*$/, '');
  const last = path.slice(path.lastIndexOf('/') + 1);
  try { return decodeURIComponent(last); } catch (e) { return last; }
}

function passwordsOf(d) {
  const out = [];
  ['password_1', 'password_2', 'password_3'].forEach(function (k) {
    const p = String(d[k] || '').trim();
    if (p && out.indexOf(p) < 0) out.push(p);
  });
  return out;
}

function itemFor(d, label, ctx) {
  const url = String(d.url || '').trim();
  if (!/^(https?|magnet|ed2k|thunder):/i.test(url)) return null;
  const code = String(d.access_password || '').trim();
  const passwords = passwordsOf(d);
  const extra = { 'group.name': ctx.group, source: ctx.pageUrl, postId: ctx.postId, point: label };
  if (code) extra['share.code'] = code;
  if (passwords.length) extra['unpack.password'] = passwords.join('\n');
  if (d.info) extra.info = String(d.info);
  if (d.status) extra.status = String(d.status);
  const bad = d.status === 'is_not_valid' ? ' (已标记失效)' : '';
  const disk = netdiskOf(url);
  if (disk) {
    extra.kind = 'netdisk';
    extra.netdisk = disk.id;
    return { title: label + ' · ' + disk.name + bad, url: withPwd(url, code), extra: extra };
  }
  extra.kind = /^https?:/i.test(url) ? 'direct' : 'link';
  const item = { url: url, extra: extra };
  if (/^https?:/i.test(url)) {
    const name = fileNameOf(url);
    item.title = (ctx.group ? ctx.group + '/' : '') + (name || label);
    const headers = { Referer: ctx.pageUrl, 'User-Agent': UA };
    // The login cookie only goes back to the site itself, never to a third-party host
    if (ctx.cookie && hostOf(url) === ctx.host) headers.Cookie = ctx.cookie;
    item.headers = headers;
  } else {
    item.title = label + bad;
  }
  return item;
}

// Netdisk / magnet links written in the article body rather than in a download point; a code written after any
// copy of a link counts for it
function bodyLinks(html) {
  const at = html.indexOf('class="content-part');
  if (at < 0) return [];
  const end = html.indexOf('class="preview-images-part', at);
  const body = html.slice(at, end < 0 ? at + 200000 : end);
  const text = decodeEntities(body.replace(/<[^>]+?href="([^"]+)"[^>]*>/gi, ' $1 ').replace(/<[^>]+>/g, ' '));
  const out = [];
  const byUrl = {};
  const re = /(magnet:\?xt=urn:[a-z0-9]+:[a-z0-9]+[A-Za-z0-9\-._~:\/?#@!$&*+,;=%]*|https?:\/\/[A-Za-z0-9\-._~:\/?#@!$&*+,;=%]+)/gi;
  let m;
  while ((m = re.exec(text))) {
    const url = m[1].replace(/[.,;:!?]+$/, '');
    if (!/^magnet:/i.test(url) && !netdiskOf(url)) continue;
    const near = text.slice(m.index + url.length, m.index + url.length + 40);
    const code = /^[^\n]*?(?:提取码|访问码|密码|pwd)\s*[:：=]?\s*([A-Za-z0-9]{4,8})/i.exec(near);
    let d = byUrl[url];
    if (!d) {
      d = byUrl[url] = { url: url, access_password: '' };
      out.push(d);
    }
    if (code && !d.access_password) d.access_password = code[1];
  }
  return out;
}

function* fetchPage(url, cookie) {
  const headers = { 'User-Agent': UA, Accept: 'text/html,application/xhtml+xml' };
  if (cookie) headers.Cookie = cookie;
  return yield hx.fetch(url, { headers: headers });
}

function* resolveArticle(url, cookie) {
  if (!cookie) return { items: [], needsLogin: true, error: '没有终音社登录 Cookie, ' + LOGIN_HINT };
  const res = yield* fetchPage(url, cookie);
  const html = res.text || '';
  const user = inlineConfig(html, '__CONFIG_USER__');
  // No config at all: an error page, a challenge, or not this site's theme; a config with user 0: logged out
  if (!user) return { items: [], error: '不是终音社的文章页 (HTTP ' + res.status + ')' };
  if (!user.user_id) return { items: [], needsLogin: true, error: '终音社未登录或登录已过期, ' + LOGIN_HINT };
  const post = inlineConfig(html, '__CONFIG_POST__');
  if (!res.ok || !post || !post.post_id) return { items: [], error: '文章不存在, 已删除或正在审核 (HTTP ' + res.status + ')' };

  const ctx = {
    group: folderName(articleTitle(html)) || String(post.post_id),
    pageUrl: res.url || url,
    host: hostOf(res.url || url),
    postId: post.post_id,
    cookie: cookie
  };
  const items = [];
  const seen = {};
  (post.post_array_download || []).forEach(function (d, i) {
    const it = itemFor(d, '下载点' + (i + 1), ctx);
    if (it) { seen[String(d.url).trim()] = true; items.push(it); }
  });
  let n = 0;
  bodyLinks(html).forEach(function (d) {
    if (seen[d.url]) return;
    seen[d.url] = true;
    const it = itemFor(d, '正文链接' + (++n), ctx);
    if (it) items.push(it);
  });
  if (!items.length) return { items: [], error: '这篇文章没有下载点' };
  return { items: items };
}

// jQuery-style query string for the list API: arrays as key[]=v
function query(params) {
  const out = [];
  Object.keys(params).forEach(function (k) {
    const v = params[k];
    if (v === null || v === undefined) return;
    if (Array.isArray(v)) v.forEach(function (x) { out.push(encodeURIComponent(k + '[]') + '=' + encodeURIComponent(x)); });
    else out.push(encodeURIComponent(k) + '=' + encodeURIComponent(v));
  });
  return out.join('&');
}

function* resolveList(url, cookie) {
  const res = yield* fetchPage(url, cookie);
  const html = res.text || '';
  const m = /class="[^"]*\bpost-list-container\b[^"]*"[^>]*data-parameters='([^']*)'/.exec(html);
  if (!res.ok || !m) return { items: [] };   // not a list page: let other resolvers try
  let params;
  try { params = JSON.parse(decodeEntities(m[1])); } catch (e) { return { items: [], error: '列表参数解析失败' }; }
  const app = inlineConfig(html, '__CONFIG_APP__') || {};
  const apiRoot = app.api_root || hx.resolveUrl(res.url || url, '/wp-json/');
  const page = /[?&]paged=(\d+)/.exec(url) || /\/page\/(\d+)/.exec(url);
  params.paged = page ? Number(page[1]) : 1;
  const headers = { 'User-Agent': UA, Accept: 'application/json', Referer: res.url || url };
  if (cookie) headers.Cookie = cookie;
  if (app.nonce && cookie) headers['X-WP-Nonce'] = app.nonce;
  const listUrl = hx.resolveUrl(apiRoot, 'utils/v2/post_list') + '?' + query(params);
  let api = yield hx.fetch(listUrl, { headers: headers });
  if (api.status === 401 || api.status === 403) {   // stale nonce or session: the list is public, ask anonymously
    delete headers.Cookie;
    delete headers['X-WP-Nonce'];
    api = yield hx.fetch(listUrl, { headers: headers });
  }
  if (!api.ok) return { items: [], error: '文章列表 HTTP ' + api.status };
  let data;
  try { data = api.json(); } catch (e) { return { items: [], error: '文章列表不是 JSON' }; }
  // Articles come back on any of the site's domains; keep them on this one, where the browser's login cookie is
  const origin = /^https?:\/\/[^\/]+/.exec(res.url || url)[0];
  const items = [];
  const seen = {};
  (data.data || []).forEach(function (p) {
    let href = String(p.post_href || '');
    if (/^https?:\/\/(www\.)?mikuclub\.[a-z]{2,}\/\d+\/?$/i.test(href)) href = origin + href.replace(/^https?:\/\/[^\/]+/, '');
    // Ads share the list (id 0, foreign href): keep real articles only
    if (!p.id || !/^https?:\/\/[^\/]+\/\d+\/?$/.test(href) || seen[p.id]) return;
    seen[p.id] = true;
    items.push({
      title: decodeEntities(p.post_title || String(p.id)),
      url: href,
      extra: { kind: 'article', postId: p.id, image: p.post_image || '' }
    });
  });
  if (!items.length) return { items: [], error: '列表里没有文章' };
  return { items: items };
}

function* resolve(url, headers) {
  const h = headers || {};
  const cookie = String(h.Cookie || h.cookie || '').trim();
  try {
    if (/^https?:\/\/[^\/]+\/\d+\/?([?#].*)?$/.test(url)) return yield* resolveArticle(url, cookie);
    return yield* resolveList(url, cookie);
  } catch (e) {
    return { items: [], error: String(e && e.message || e) };
  }
}

module.exports = { resolve: resolve };
