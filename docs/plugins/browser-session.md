# 浏览器会话 (Firefox) · `hx.browser-session`

C++ 插件 (`plugins/browser-session`), 实现 `hxidm::CookieSource` (ARCHITECTURE §4.2)。读本机 Firefox 正在用的配置:

- **打开的标签页** → 「浏览器」页 (`openPages()`): 窗口顺序、标签顺序、每个标签当前的历史条目; `about:` 等内部页和隐私窗口不列。
- **登录 Cookie** → 核心在解析 (`Resolver::resolve`) 和下载 (http 任务建 job 时) 前, 请求头里没有 Cookie 就向它要 (`cookieHeaderFor(url)`)。

只读: 从不打开 Firefox 的文件本身写入。

## 读什么

| 内容 | 文件 | 做法 |
|---|---|---|
| 用哪个配置 | `profiles.ini` | `[Install…] Default=` 优先 (几个根目录都有时取会话文件最新的); 没有则取 `sessionstore-backups/recovery.jsonlz4` 最新的配置; 再没有取 `[Profile…] Default=1`。根目录: `~/.config/mozilla/firefox` (147+), `~/.mozilla/firefox`, flatpak `~/.var/app/org.mozilla.firefox/{config/mozilla,.mozilla}/firefox`, snap `~/snap/firefox/common/.mozilla/firefox`。设置里可直接指定目录 |
| 标签页 + 会话 Cookie | `sessionstore-backups/recovery.jsonlz4` (运行中), 否则 `recovery.baklz4` / `sessionstore.jsonlz4` | mozLz4: 8 字节 `mozLz40\0` + 4 字节小端原长 + 一个 lz4 block (liblz4 `LZ4_decompress_safe`)。顶层和旧版窗口里的 `cookies` 是只存在内存里的会话 Cookie (如没勾「记住我」的登录), 同名时它们优先 |
| 持久 Cookie | `cookies.sqlite` + `-wal` | Firefox 运行时锁库: 复制 db 和 -wal 到临时目录, 用 QtSql SQLite 读副本, 读完删掉。`expiry` 秒或毫秒 (133+) 都认 |

只用默认容器的 Cookie: `originAttributes` 非空 (容器标签、隐私窗口、第三方分区) 的都不用。过期的丢掉。

匹配和浏览器一样: `.example.com` 含子域名, `example.com` 只本主机; 路径前缀按 `/` 分段 (`/a` 不匹配 `/ab`); `Secure` 只给 https; 长路径在前, 同长按创建时间。

缓存: 每次查询最多每 1.5 s 看一次文件的修改时间和大小, 变了才重读 (会话文件被 Firefox 以改名方式替换, 读到一半的坏文件保留上次的结果)。线程安全。

## 设置

| 键 | 说明 |
|---|---|
| `profile` | Firefox 配置目录, 留空自动找 |
| `excludedSites` | 不使用登录态的网站, 每行或逗号分隔一个域名, 含子域名 (如 `bank.example`) |

停用插件 = 不给任何 Cookie, 也不列标签页。

## 隐私

Cookie 值不写日志, 不进任务的持久化数据 (核心每次现查, 只放进这一次调用的请求头); 「浏览器」页和 `hxidm-cli browser-tabs` 只显示 Cookie 名字和个数。重定向由 App 自己跟, 每一跳按新网址重新查 Cookie, 不会把一个网站的 Cookie 带到另一个网站。

## 在真机上核对

```sh
hxidm-cli browser-tabs                                  # 自动找配置: 路径, 会话文件, Cookie 数, 读取耗时, 标签页
hxidm-cli browser-tabs --profile ~/.config/mozilla/firefox/xxxx.default-release
hxidm-cli browser-tabs --cookies-for https://www.mikuclub.uk/3925146 --json   # 只列 Cookie 名
```

不需要 HX-IDM 在运行, 只读副本。

## Chromium

不支持: Chromium 系的 Cookie 在 Linux 上用钥匙环里的密钥加密, 不是「顺手就能读」的。
