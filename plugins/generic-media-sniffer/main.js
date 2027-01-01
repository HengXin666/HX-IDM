// 通用媒体嗅探: 抓取页面 html, 收集视频地址. 只做静态 html 分析, 不执行页面脚本.

const MIME = { m3u8: 'application/vnd.apple.mpegurl', mpd: 'application/dash+xml', mp4: 'video/mp4',
               webm: 'video/webm', flv: 'video/x-flv', mkv: 'video/x-matroska', mov: 'video/quicktime', m4v: 'video/mp4' };

function decodeEntities(s) {
  return s.replace(/&amp;/g, '&').replace(/&quot;/g, '"').replace(/&#39;/g, "'").replace(/\\\//g, '/');
}

function extOf(url) {
  const m = /\.([a-z0-9]{2,5})(?:[?#]|$)/i.exec(url);
  return m ? m[1].toLowerCase() : '';
}

function fileName(url) {
  const path = url.split(/[?#]/)[0];
  return decodeURIComponent(path.substring(path.lastIndexOf('/') + 1)) || url;
}

function collect(html, extensions) {
  const found = [];
  const push = (raw, mime) => found.push({ raw: decodeEntities(raw.trim()), mime: mime || '' });
  let m;
  const tagSrc = /<(video|source)\b[^>]*>/gi;
  while ((m = tagSrc.exec(html))) {
    const src = /\ssrc\s*=\s*["']([^"']+)["']/i.exec(m[0]);
    const type = /\stype\s*=\s*["']([^"']+)["']/i.exec(m[0]);
    if (src) push(src[1], type ? type[1] : '');
  }
  const meta = /<meta\b[^>]*>/gi;
  while ((m = meta.exec(html))) {
    if (!/(property|name)\s*=\s*["'](og:video(:url|:secure_url)?|twitter:player:stream)["']/i.test(m[0])) continue;
    const content = /\scontent\s*=\s*["']([^"']+)["']/i.exec(m[0]);
    if (content) push(content[1]);
  }
  // A quoted string is a link only with a scheme or a path: a bare "clip.mp4" is a file name (a title, a label),
  // and resolving it against the page gives a url that does not exist (#28)
  const quoted = new RegExp('["\'(]((?:https?:)?[^"\'()\\s<>]*\\.(?:' + extensions + ')(?:\\?[^"\'()\\s<>]*)?)["\')]', 'gi');
  while ((m = quoted.exec(html))) {
    if (/^(https?:)?\/\/|\//i.test(m[1])) push(m[1]);
  }
  const bare = new RegExp('https?://[^\\s"\'<>()]+\\.(?:' + extensions + ')(?:\\?[^\\s"\'<>()]*)?', 'gi');
  while ((m = bare.exec(html))) push(m[0]);
  return found;
}

function* resolve(url, headers) {
  const res = yield hx.fetch(url, { headers: Object.assign({ 'User-Agent': hx.settings.userAgent }, headers) });
  if (!res.ok) return { items: [], error: 'HTTP ' + res.status };
  const type = res.headers['content-type'] || '';
  if (type && !/html|xml|text/i.test(type)) return { items: [] };

  const titleMatch = /<title[^>]*>([^<]*)<\/title>/i.exec(res.text);
  const pageTitle = titleMatch ? decodeEntities(titleMatch[1].trim()) : '';
  const seen = {};
  const items = [];
  for (const f of collect(res.text, hx.settings.extensions)) {
    const abs = hx.resolveUrl(res.url || url, f.raw);
    if (!/^https?:/i.test(abs) || seen[abs]) continue;
    seen[abs] = true;
    const ext = extOf(abs);
    items.push({
      title: pageTitle ? pageTitle + ' - ' + fileName(abs) : fileName(abs),
      url: abs,
      mime: f.mime || MIME[ext] || '',
      headers: { Referer: url },
      extra: { source: 'page', ext: ext }
    });
  }
  hx.log('found', items.length, 'media links on', url);
  return { items: items };
}
