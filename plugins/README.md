# HX-IDM 插件

站点嗅探, 网盘解析, 镜像加速, 任务事件处理都不写死在程序里, 全部是插件. 插件有两种:

| 类型 | 形式 | 适合 |
|---|---|---|
| 脚本插件 | 一个目录: `manifest.json` + `main.js`, 跑在 QJSEngine 里 | 站点解析, 网盘直链, 镜像规则, 大部分扩展 |
| C++ 插件 | Qt 插件动态库 (`.so` / `.dll` / `.dylib`), 实现 `hxidm::Plugin` | 新协议引擎, 要用原生库或高性能的场景 |

搜索目录 (按顺序): `<AppDataLocation>/plugins`, `<程序目录>/plugins`. 每个子目录含 `manifest.json` 即脚本插件, 每个动态库且 IID 为 `org.hx.idm.Plugin/1.3` 即 C++ 插件. 插件 id 必须唯一, 重复的会被标记错误并忽略.

插件可在运行时启用 / 禁用 / 重新加载 / 修改设置 (设置页由 `settings` schema 自动生成, 持久化在数据库里). 插件出错 (语法错误, 抛异常, 超时, 死循环) 只会让这次调用失败, 不会拖垮程序.

## 本目录的示例

| 目录 | 类型 | 说明 |
|---|---|---|
| `generic-media-sniffer` | JS resolver | 抓网页, 找 `<video>` / `<source>` / `og:video` / 页面里的 `.m3u8` `.mp4` `.mpd` 等链接 |
| `mirror-list` | JS accelerator | 按 `{from 正则, to 模板}` 规则生成镜像地址, 追加到下载源 |
| `netdisk-template` | JS resolver | 网盘 "分享链接 -> 直链" 的骨架: 登录 Cookie, 提取码, needsLogin, 多文件 |
| `qq-flash-transfer` | JS resolver | QQ 闪传分享链接 `qfile.qq.com/q/<code>` -> 直链: 免登录, 递归子文件夹, 按 sha1 去重 |
| `lanzou` | JS resolver + accelerator | 蓝奏云分享 -> 直链: 免登录, 提取码, 文件夹 (每个文件下载开始时再取直链), 自动过阿里云 WAF. 见 [docs/plugins/lanzou.md](../docs/plugins/lanzou.md) |
| `tianyi` | JS resolver | 天翼云盘分享 -> 直链: 登录 Cookie 换 accessToken, md5 签名取链, 访问码, 文件夹. 见 [docs/plugins/tianyi.md](../docs/plugins/tianyi.md) |
| `mikuclub` | JS resolver | 终音社文章页 `mikuclub.*/<id>` → 每个下载点一项: 网盘分享 (访问码补成 `?pwd=`, 交给网盘插件) / 直链 / 磁力, `extra` 带 `group.name` (文章标题) `share.code` `unpack.password`; 要浏览器登录 Cookie, 没有或失效 → needsLogin. 最新发布 / 分区列表页 → 当页文章供勾选 |
| `unpack` | C++ hook | 下载完自动解压: 按内容认包 (伪装 mp4/txt, 分卷, 嵌套 3 层), 用 HX-Erabu 解到 `<文章名或包名>/`, 状态写进任务日志. 见 [docs/plugins/unpack.md](../docs/plugins/unpack.md) |
| `hello-hook` | C++ hook | 最小 C++ 插件, 记录每个任务事件 (可选写入 `logFile`) |
| `browser-session` | C++ cookie source | 本机 Firefox 正在用的配置: 打开的标签页给「浏览器」页, 登录 Cookie 给解析和下载 (只读副本, 可按站点关掉). 见 [docs/plugins/browser-session.md](../docs/plugins/browser-session.md) |
| `quark` | C++ engine + hook (两个插件 `hx.quark`, `hx.uc`) | 夸克网盘 / UC网盘分享: 先不转存直接取直链, 被拒时转存 → 取直链 → 交给 http 引擎分片下载 → 只删本次转存; 任务操作 输入提取码 / 清理网盘残留 / 命名并解压. 见 [docs/plugins/quark.md](../docs/plugins/quark.md) |
| `baidu` | C++ engine + hook (`hx.baidu`) | 百度网盘分享: 火狐登录 (BDUSS) 验证提取码, 列子目录; 先试不转存 (`sharedownload`), 被拒时转存到临时目录 → dlink (UA `pan.baidu.com`) → http 引擎分片下载 → 删临时目录; 任务操作 输入提取码 / 清理网盘残留. 见 [docs/plugins/baidu.md](../docs/plugins/baidu.md) |

## 脚本插件

### manifest.json

```json
{
  "id": "hx.example-site",
  "name": "示例站点解析",
  "version": "1.0.0",
  "description": "一句话说明",
  "kind": ["resolver"],
  "matches": ["^https?://(www\\.)?example\\.com/video/"],
  "priority": 0,
  "main": "main.js",
  "settings": {
    "type": "object",
    "properties": {
      "cookie":  { "type": "string", "title": "登录 Cookie", "secret": true, "default": "" },
      "quality": { "type": "string", "title": "清晰度", "enum": ["1080p", "720p"], "default": "1080p" }
    }
  }
}
```

| 字段 | 必填 | 说明 |
|---|---|---|
| `id` | 是 | 全局唯一, 建议 `作者.名字` |
| `name` `version` `description` | 否 | 显示在插件页 |
| `kind` | 是 | 字符串或数组: `resolver` / `accelerator` / `hook`. 声明了就必须导出对应函数 |
| `matches` | 否 | url 正则数组 (QRegularExpression / PCRE 语法). resolver 用它判断是否接管一个 url, accelerator 用它判断是否处理 `spec.source`. 空 = 全部匹配. 只看 url, 不发请求, 要写得精确 |
| `priority` | 否 | 大的先执行. resolver: 多个匹配时按它排队, 第一个给出结果的生效 (同值按加载顺序); 兜底的通用嗅探是 -100, 站点插件留 0 或更高. accelerator: 执行顺序 |
| `main` | 否 | 入口脚本, 默认 `main.js`, 必须在插件目录内 |
| `settings` | 否 | JSON-schema 风格, `properties.*.default` 会作为默认值合并进 `hx.settings`; `secret: true` 的字段设置页按密码显示 |

### main.js

脚本按 CommonJS 方式包起来执行, 有 `module` / `exports` / `hx` / `console` 四个变量. 导出方式任选:

```js
function resolve(url, headers) { ... }          // 顶层同名函数自动导出
module.exports = { resolve, accelerate };        // 或显式导出
```

**注意: QJSEngine 不支持 `async` / `await`.** 需要等待时把导出函数写成生成器 `function*`, 用 `yield 某个Promise` 等待结果,
宿主会把它当协程驱动; 子流程也写成 `function*`, 用 `yield*` 调用. 直接返回 Promise (`.then` 链) 也可以.

```js
function* resolve(url, headers) {
  const res = yield hx.fetch(url, { headers: headers });
  if (!res.ok) return { items: [], error: 'HTTP ' + res.status };
  const m = /"playUrl":"([^"]+)"/.exec(res.text);
  return { items: m ? [{ title: '视频', url: m[1], headers: { Referer: url } }] : [] };
}
```

可导出的函数:

| 函数 | kind | 参数 | 返回 |
|---|---|---|---|
| `resolve(url, headers)` | resolver | 页面 / 分享链接, 浏览器带来的请求头 (`{Cookie, Referer, ...}`) | `{items: [...], error?, needsLogin?}` 或直接 `[...]` |
| `accelerate(spec)` | accelerator | 任务描述 `{source, saveDir, fileName, queue, engine, headers, mirrors, options}` | 修改后的 spec (只改需要改的字段; 出错时原 spec 不变) |
| `probe(upstreamId)` | 任意 | `upstreams` 里的 id | `"ok"` / `"needs-login"` ... 或 `{health, error}`, 见下文 |
| `onEvent(event)` | hook | `{kind: added/started/paused/completed/failed/removed, task: {id, name, state, engine, spec, total, done, error}}` | 忽略 |

`items` 每一项:

| 字段 | 说明 |
|---|---|
| `url` | 必填. 直链, magnet, 或另一个可再解析的 url; 没有 url 的项被丢弃 |
| `title` | 显示名 |
| `size` | 字节数, 未知不填 |
| `headers` | 下载这个直链需要的请求头 (Cookie / Referer / User-Agent) |
| `mirrors` | 同一份内容的其他地址, 下载引擎会多源并行 |
| `mime` | 如 `video/mp4`, `application/vnd.apple.mpegurl` (HLS 引擎据此接手) |
| `extra` | 任意附加信息: 清晰度, 时长, 过期时间 ... |

`needsLogin: true` 表示需要用户在设置里填凭据, 界面会引导到该插件的设置页.

### 直链上游与健康检查 (`upstreams`, `probe`)

插件取直链要靠的服务器在 manifest 里声明, 插件页 "解析插件 · 直链上游" 和新建任务对话框会显示它们的状态
(可用 / 不可用 / 需登录 / 限流 / 未知, 上次检查时间和原因). 窗口打开时后台每 30 分钟查一次, 关窗后完全不查.

```json
"upstreams": [
  { "id": "drive", "name": "夸克网盘官方 API", "url": "https://drive.quark.cn", "kind": "needs-login",
    "note": "转存和取直链都走官方接口",
    "probe": { "url": "/1/clouddrive/file/sort?pr=ucpro&fr=pc&pdir_fid=0&_page=1&_size=1",
               "cookieDomain": "quark.cn", "loginPattern": "31001|require login" } }
]
```

| 字段 | 说明 |
|---|---|
| `kind` | `official-api` 网站自己的接口; `needs-login` 网站自己的接口 + 用户登录 cookie; `third-party-parse` 第三方解析服务器: 只能做成用户手动开启的选项并写清楚 (链接会发给第三方), 后台从不检查它 |
| `probe.url` | 相对 `url` 解析. 要便宜: 一个账号信息或列一项的接口 |
| `probe.cookieDomain` | 带上插件设置里 `cookies[域名]` (没有则 `cookie`) |
| `probe.loginPattern` / `rateLimitPattern` / `okPattern` | 对响应体的正则 |

判定: 网络错误 / 5xx → 不可用, 429 或 `rateLimitPattern` → 限流, 401 / 403 或 `loginPattern` → 需登录,
设了 `okPattern` 却没匹配 → 不可用, 其余 2xx/3xx → 可用. 需要更复杂的判断 (比如用 `hx.cookies` 读到的 cookie)
就在 main.js 导出 `probe(upstreamId)`, 返回 `"ok" | "down" | "needs-login" | "rate-limited" | "unknown"` 或
`{health, error}`; 导出了 `probe` 就不再用声明式 `probe`. 没有 cookie 时直接返回 needs-login, 不要发请求.
C++ 插件实现 `Plugin::upstreams()` / `probeUpstream()`; 例: `quark/` 声明 `drive` (drive.quark.cn/1/clouddrive,
needs-login), 用读到的登录 cookie 列一次网盘根目录判断 可用 / 需登录 / 不可用, 没 cookie 时直接 需登录 不发请求.

### hx API

| API | 说明 |
|---|---|
| `hx.fetch(url, {method, headers, body, redirect, credentials})` | 返回 Promise `{status, ok, url (重定向后的), headers (小写键), cookies (本次响应 Set-Cookie 的 名→值), text, json()}`. `redirect: 'manual'` 不跟跳, 直接返回 3xx (读 `headers.location`); `credentials: 'omit'` 不用插件共享的 cookie jar (只发 `headers.Cookie`, 也不存响应的 cookie), 自己管 cookie 的插件用它. 只允许 http / https; 网络错误时 reject; 单次超时同调用超时; 响应最多读 16 MiB |
| `hx.settings` | 只读对象: schema 默认值 + 用户设置. 用户改设置后立即生效 |
| `hx.cookies(domain)` | 取 cookie: 先查 `settings.cookies[domain]`, 再用本次 `resolve` 传入的 `Cookie` 头, 最后 `settings.cookie`. (占位实现, 以后接浏览器扩展的 cookie) |
| `hx.log(...args)` / `console.log` | 写到程序日志 (`hxidm.plugin`) 和插件页 |
| `hx.sleep(ms)` | 返回 Promise, ms 后 resolve |
| `hx.resolveUrl(base, rel)` | 相对地址转绝对地址 |
| `hx.async(function* () {...})` | 把生成器包成返回 Promise 的普通函数, 方便写内部工具函数 |

### 运行模型与限制

- 每个脚本插件一个 QJSEngine, 跑在自己的线程里; 调用全部异步, 不阻塞界面.
- 每次调用 (以及加载 `main.js`) 有超时, 默认 15 秒. 超时 / 抛异常 / 死循环都变成 `ResolveResult.error`; 死循环会被中断, 插件之后仍可继续用. 超时会同时打断该插件此刻正在执行脚本的其他调用.
- 没有 `require`, 没有文件系统, 没有 `XMLHttpRequest`; 网络只能走 `hx.fetch`.
- 同一插件的多次调用共享全局变量, 可以做缓存, 但不要依赖调用顺序.

## C++ 插件

实现 `include/hxidm/plugin.h` 里的 `hxidm::Plugin`, 按需返回 `engines()` / `resolvers()` / `accelerators()` / `hooks()` (对象归插件所有, 生命周期跟插件一致):

```cpp
class MyPlugin : public QObject, public hxidm::Plugin, public hxidm::Hook {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID HxIdmPlugin_iid FILE "myplugin.json")
    Q_INTERFACES(hxidm::Plugin)
public:
    hxidm::PluginInfo info() const override { return {"me.my-plugin", "My plugin", "1.0.0", "...", {}}; }
    void configure(const QJsonObject &settings) override { /* 加载时和设置变化时, 在宿主线程调用 */ }
    QList<hxidm::Hook *> hooks() override { return {this}; }
    QString id() const override { return "my-hook"; }
    void onEvent(const hxidm::TaskEvent &e) override { /* ... */ }
};
```

CMake:

```cmake
qt_add_plugin(my_plugin CLASS_NAME MyPlugin myplugin.h myplugin.cpp)
target_include_directories(my_plugin PRIVATE <hx-idm>/include)   # 只用头文件, 不要链接宿主的静态库
target_link_libraries(my_plugin PRIVATE Qt6::Core)
```

把生成的库放进任一搜索目录即可. 参考 `hello-hook/`.

要多步带登录的请求、副作用和收尾 (网盘分享) 时写一个 `Engine`: `createJob` 返回自己的 `Job`, 需要下载字节时用
`JobContext::registry->engineFor(spec)` (spec.engine = "http") 建子 Job; 进度里填 `TaskProgress::stage`; 可选实现
`inspect` (新建对话框预览) 和 `actions` / `runAction` (任务操作按钮). 插件模块要链接 `hxidm::contract` (含 Job 的 moc)
和自己的源码, 不要链接宿主的模块库. 参考 `quark/` (CMake 在本目录 `CMakeLists.txt`).

注意:
- 必须用与程序相同的 Qt 版本和编译器构建.
- `matches()` / `applies()` / `score()` 会被频繁调用, 要便宜且线程安全.
- `resolve()` / `accelerate()` 返回 `QFuture`, 不要在里面阻塞.
- 禁用 C++ 插件后它的对象立即失效 (不再被调用), 但库保持加载直到重新加载或退出.
