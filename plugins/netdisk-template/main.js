// 网盘解析模板. 典型流程:
//   1. 从分享链接取出 share id (以及 ?pwd= 提取码)
//   2. 带登录 cookie 请求 "分享信息" 接口, 拿到文件列表
//   3. 对每个文件请求 "下载地址" 接口, 拿到直链 (常有时效, 需要 cookie / referer / UA)
//   4. 返回 items; 每个 item 的 headers 会被下载引擎原样带上
// 没有 cookie 时返回 needsLogin: true, 设置页会提示用户填写.
// QJSEngine 不支持 async/await: 用 function* + yield 等待 Promise, 子流程用 yield* 调用.
// 下面的接口路径 (/api/share/list, /api/share/download) 是示意, 换成目标网盘的真实接口.

function parseShare(url) {
  const id = /\/s\/([A-Za-z0-9_-]+)/.exec(url)[1];
  const pwd = /[?&]pwd=([^&#]+)/.exec(url);
  return { id: id, pwd: pwd ? decodeURIComponent(pwd[1]) : hx.settings.sharePassword };
}

function* api(path, cookie, referer) {
  const res = yield hx.fetch(hx.settings.apiBase + path, { headers: { Cookie: cookie, Referer: referer } });
  if (res.status === 401 || res.status === 403) throw Object.assign(new Error('cookie 失效'), { login: true });
  if (!res.ok) throw new Error('HTTP ' + res.status + ' ' + path);
  return res.json();
}

function* resolve(url, headers) {
  const cookie = hx.cookies('pan.example.com') || hx.settings.cookie;
  if (!cookie) return { items: [], needsLogin: true, error: '需要在插件设置里填写登录 Cookie' };

  const share = parseShare(url);
  try {
    const list = yield* api('/api/share/list?id=' + share.id + '&pwd=' + encodeURIComponent(share.pwd), cookie, url);
    const items = [];
    for (const file of list.files || []) {
      const link = yield* api('/api/share/download?id=' + share.id + '&fid=' + file.fid, cookie, url);
      items.push({
        title: file.name,
        url: link.url,
        size: file.size,
        mirrors: link.backups || [],
        headers: { Cookie: cookie, Referer: url },
        extra: { expires: link.expires }
      });
    }
    return { items: items };
  } catch (e) {
    return { items: [], needsLogin: !!e.login, error: e.message };
  }
}

// 上游健康检查 (插件页的状态点). 没有 cookie 时不发请求, 直接报需登录; 检查要便宜: 一个账号信息接口就够.
function* probe(upstreamId) {
  const cookie = hx.cookies('pan.example.com') || hx.settings.cookie;
  if (!cookie) return { health: 'needs-login', error: '没有登录 Cookie' };
  const res = yield hx.fetch(hx.settings.apiBase + '/api/user', { headers: { Cookie: cookie } });
  if (res.status === 401 || res.status === 403) return { health: 'needs-login', error: 'cookie 失效' };
  if (res.status === 429) return 'rate-limited';
  return res.ok ? 'ok' : { health: 'down', error: 'HTTP ' + res.status };
}
