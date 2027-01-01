// QQ 闪传 (qfile.qq.com/q/<code>) resolver: code -> file list (recursive) -> fileset name as folder (only for several
// files) -> signed download urls
// Protocol follows the qfile web client: noauth gotrpc calls signed with HMAC-SHA1 over body + nonce + timestamp

const SIGN_KEY = '9EB18BB9ED457684';
const UA = 'Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Safari/537.36';
const REFERER = 'https://qfile.qq.com/';
const CAPTCHA_CODE = 170019016;
const BATCH = 30;
const METHODS = {
  code: ['trpc.file.flashtransfer.FlashTransferService/GetFilesetIDByCode', '0x93eb', '2'],
  fileset: ['trpc.file.FileFlashTrans/GetFileset', '0x93d3', '1'],
  list: ['trpc.file.FileFlashTrans/GetFileList', '0x93d4', '1'],
  download: ['trpc.qqntv2.richmedia.InnerProxy/BatchDownload', '0x9248', '4']
};
const MIME = {
  mp4: 'video/mp4', mkv: 'video/x-matroska', mov: 'video/quicktime', webm: 'video/webm',
  jpg: 'image/jpeg', jpeg: 'image/jpeg', png: 'image/png', gif: 'image/gif', webp: 'image/webp',
  mp3: 'audio/mpeg', flac: 'audio/flac', pdf: 'application/pdf', zip: 'application/zip',
  apk: 'application/vnd.android.package-archive', txt: 'text/plain'
};

// UTF-8 bytes of a JS string
function utf8(s) {
  const bin = unescape(encodeURIComponent(s));
  const out = new Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

function sha1(bytes) {
  const msg = bytes.slice();
  const bitLen = bytes.length * 8;
  msg.push(0x80);
  while (msg.length % 64 !== 56) msg.push(0);
  for (let i = 7; i >= 0; i--) msg.push(i >= 4 ? 0 : (bitLen >>> (i * 8)) & 0xff);
  let h0 = 0x67452301, h1 = 0xefcdab89, h2 = 0x98badcfe, h3 = 0x10325476, h4 = 0xc3d2e1f0;
  const w = new Array(80);
  for (let off = 0; off < msg.length; off += 64) {
    for (let i = 0; i < 16; i++)
      w[i] = (msg[off + i * 4] << 24) | (msg[off + i * 4 + 1] << 16) | (msg[off + i * 4 + 2] << 8) | msg[off + i * 4 + 3];
    for (let i = 16; i < 80; i++) {
      const x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
      w[i] = (x << 1) | (x >>> 31);
    }
    let a = h0, b = h1, c = h2, d = h3, e = h4;
    for (let i = 0; i < 80; i++) {
      let f, k;
      if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
      else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
      else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
      else { f = b ^ c ^ d; k = 0xca62c1d6; }
      const t = (((a << 5) | (a >>> 27)) + f + e + k + w[i]) | 0;
      e = d; d = c; c = (b << 30) | (b >>> 2); b = a; a = t;
    }
    h0 = (h0 + a) | 0; h1 = (h1 + b) | 0; h2 = (h2 + c) | 0; h3 = (h3 + d) | 0; h4 = (h4 + e) | 0;
  }
  const out = [];
  [h0, h1, h2, h3, h4].forEach(function (h) {
    for (let i = 3; i >= 0; i--) out.push((h >>> (i * 8)) & 0xff);
  });
  return out;
}

function hmacSha1Hex(key, msg) {
  let k = utf8(key);
  if (k.length > 64) k = sha1(k);
  while (k.length < 64) k.push(0);
  const inner = sha1(k.map(function (b) { return b ^ 0x36; }).concat(utf8(msg)));
  const mac = sha1(k.map(function (b) { return b ^ 0x5c; }).concat(inner));
  return mac.map(function (b) { return (b < 16 ? '0' : '') + b.toString(16); }).join('');
}

// One random device id per engine, like a fresh browser
let deviceId = '';
function device() {
  if (!deviceId) {
    const abc = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_';
    for (let i = 0; i < 48; i++) deviceId += abc[Math.floor(Math.random() * 64)];
  }
  return deviceId;
}

function* call(method, payload) {
  const m = METHODS[method];
  payload.scene_type = 103;
  const body = JSON.stringify(payload);
  const nonce = String(1 + Math.floor(Math.random() * 10000));
  const ts = String(Math.floor(Date.now() / 1000));
  const dev = device();
  const res = yield hx.fetch(hx.settings.apiBase + '/http2rpc/gotrpc/noauth/' + m[0], {
    method: 'POST',
    body: body,
    headers: {
      'Content-Type': 'application/json',
      'x-oidb': '{"uint32_command":"' + m[1] + '", "uint32_service_type":"' + m[2] + '"}',
      'Cookie': 'uin=9000002;p_uin=9000002;deviceId=' + dev + ';',
      'x-device-id': dev,
      'x-qq-ar-nonce': nonce,
      'x-qq-ar-timestamp': ts,
      'x-qq-ar-signature': hmacSha1Hex(SIGN_KEY, body + nonce + ts),
      'User-Agent': UA,
      'Referer': REFERER,
      'Origin': 'https://qfile.qq.com'
    }
  });
  if (!res.ok) throw new Error('HTTP ' + res.status + ' ' + method);
  const r = res.json();
  const err = r.error || {};
  if (err.code === CAPTCHA_CODE) throw new Error('QQ 闪传要求验证码 (captcha required), 请稍后重试或在浏览器打开');
  if (r.retcode !== 0 || (err.code || 0) !== 0)
    throw new Error(method + ': ' + (err.message || r.message || 'retcode ' + r.retcode + ' code ' + err.code));
  return r.data || {};
}

// All files under parent, folder names prefixed to name as a path
function* listFiles(filesetId, parentId, prefix) {
  const out = [];
  let page = '';
  for (;;) {
    const data = yield* call('list', {
      fileset_id: filesetId,
      req_infos: [{
        parent_id: parentId, req_depth: 1, count: 50, pagination_info: page,
        sort_conditions: [{ sort_field: 4, sort_order: 2 }, { sort_field: 0, sort_order: 1 }],
        filter_condition: { file_category: 0, exclude_deleted: true }
      }],
      support_folder_status: true
    });
    const list = (data.file_lists || [])[0] || {};
    const files = list.file_list || [];
    for (const f of files) {
      if (f.is_dir) out.push.apply(out, yield* listFiles(filesetId, f.cli_fileid, prefix + f.name + '/'));
      else out.push({ path: prefix + f.name, file: f });
    }
    page = list.pagination_info || '';
    if (list.is_end || !files.length || !page) return out;
  }
}

// Share name as a folder name: no path separators or reserved chars, no trailing dots or spaces
function folderName(name) {
  const s = String(name || '').replace(/[\u0000-\u001f\u007f\/\\:*?"<>|]/g, '_')
    .replace(/\s+/g, ' ').replace(/^[\s.]+|[\s.]+$/g, '');
  if (/^(con|prn|aux|nul|com\d|lpt\d)$/i.test(s)) return '_' + s;
  return Array.from(s).slice(0, 120).join('').replace(/[\s.]+$/, '');
}

// Fileset name, or '' when the share has none or the call fails
function* filesetName(filesetId) {
  try {
    const data = yield* call('fileset', { fileset_id: filesetId });
    return folderName((data.fileset || {}).name);
  } catch (e) {
    if (/captcha/.test(e.message)) throw e;
    return '';
  }
}

function mimeOf(name) {
  const m = /\.([A-Za-z0-9]+)$/.exec(name);
  return m ? MIME[m[1].toLowerCase()] || '' : '';
}

function* resolve(url) {
  const code = /\/q\/([A-Za-z0-9_-]+)/.exec(url)[1];
  try {
    const filesetId = (yield* call('code', { code: code })).fileset_id;
    if (!filesetId) return { items: [], error: '分享不存在或已过期' };

    const seen = {};
    const files = (yield* listFiles(filesetId, '', '')).filter(function (e) {
      const p = e.file.physical || {};
      if (!p.id) return false;
      const sha = e.file.file_sha1;
      if (sha && seen[sha]) return false;
      if (sha) seen[sha] = true;
      return true;
    });
    // A folder groups several files; one file keeps its own name (and saves the GetFileset call)
    const folder = files.length > 1 ? yield* filesetName(filesetId) : '';

    const items = [];
    for (let i = 0; i < files.length; i += BATCH) {
      const chunk = files.slice(i, i + BATCH);
      const data = yield* call('download', {
        req_head: { agent: 8 },
        download_info: chunk.map(function (e) {
          const id = e.file.physical.id;
          return {
            batch_id: id, scene: { business_type: 4, app_type: 22, scene_type: 5 },
            index_node: { file_uuid: id }, url_type: 2, download_scene: 0
          };
        })
      });
      const rsp = data.download_rsp || [];
      chunk.forEach(function (e, j) {
        const link = rsp[j] || {};
        if (!link.url) return;
        const f = e.file;
        items.push({
          title: folder ? folder + '/' + e.path : e.path,
          url: link.url,
          size: Number(f.file_size),
          mime: mimeOf(f.name),
          headers: { 'User-Agent': UA, Referer: REFERER },
          extra: { sha1: f.file_sha1 || '', filesetId: filesetId }
        });
      });
    }
    if (!items.length && files.length) return { items: [], error: '没有拿到下载地址' };
    return { items: items };
  } catch (e) {
    return { items: [], error: e.message };
  }
}

module.exports = { resolve: resolve };
