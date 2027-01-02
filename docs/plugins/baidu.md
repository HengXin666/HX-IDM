# 百度网盘分享插件 (`plugins/baidu`, `hx.baidu`)

粘贴 `https://pan.baidu.com/s/1<id>?pwd=<提取码>` (也认 `/share/init?surl=<id>`、`yun.baidu.com`), HX-IDM 用**火狐里的百度
登录**验证提取码、列出分享里的文件 (含子目录), 先试**不转存**直接向分享要直链; 分享不给时把还缺的部分转存到自己网盘的一个
**临时目录**, 取直链, 用 http 引擎分片下载到 `保存目录/<分享名>/`, 下完只删这个临时目录.

引擎 `plugin.baidu` (C++, 与夸克插件同一套骨架: 账本、任务操作、子任务交给 http 引擎). 协议事实来自公开资料 (调研报告
`nd/REPORT.md` 2.2 节、百度网盘开放平台文档); LinkSwift / 网盘直链下载助手 / OpenList 是 AGPL, 这里没拷任何代码, 只按接口
路径和字段名重写.

## 怎么用

- **新建下载**: 粘贴链接. 没带 `?pwd=` 又要提取码时, 预览里出现「这个分享需要提取码」; 解析插件给的元数据 `share.code`
  (BRIEF-32 约定) 也会被当作提取码.
- 任务行副标题: 解析 → (转存 →) 取直链 i/n → 下载 i/n (非超级会员时带「· 非超级会员限速」) → (清理 →) 完成.
- 任务操作: **输入提取码** (提取码缺失或错误失败后), **清理网盘残留** (账本里还有没删的临时转存目录时).
- 剪贴板监视、命令行 `hxidm add '<链接>' --passcode <提取码>`、浏览器扩展右键同其他链接.

## 流程

都在 `https://pan.baidu.com`, 每个接口请求带网页端参数 `channel=chunlei&web=1&app_id=250528&clienttype=0`、登录 Cookie、
桌面火狐 UA、`Referer: https://pan.baidu.com/…`.

| 步骤 | 接口 | 说明 |
|---|---|---|
| 账号 | `GET /api/gettemplatevariable?fields=["bdstoken",…,"is_svip"]` | 拿 `bdstoken` (转存 / 建目录 / 删除要用) 和是否超级会员; errno -6 = 未登录 |
| 验证提取码 | `POST /share/verify?surl=<id 去掉开头的 1>` `pwd=…` | 得 `randsk`; 之后每个请求 Cookie 带 `BDCLND=<randsk>`, 转存 / 直接下载的 `sekey` = randsk 解码 |
| 列文件 | `GET /share/list?shorturl=<surl>&root=1` 分页 100; 子目录 `GET /share/list?shareid&uk&dir=<分享者路径>` | 顶层响应给 `share_id`、`uk`、`title`; 最深 16 层, 最多 `maxFiles` 个文件 |

### 不转存 (默认, `directLink`)

| 步骤 | 接口 | 说明 |
|---|---|---|
| 签名 | `GET /s/1<surl>` (分享页, 找 `jsToken`, 找不到就空) + `GET /share/tplconfig?surl=1<surl>&fields=sign,timestamp` | 每次运行取一次; 直链下载失败重试时重新取 |
| 取直链 | `POST /api/sharedownload?sign&timestamp&bdstoken&jsToken` `encrypt=0&product=share&uk&primaryid=<share_id>&fid_list=[fs_id]&extra={"sekey":…}` | `list[0].dlink`; `list` 是字符串或 errno -20 = 要验证码 / 文件太大 |
| 下载 | http 引擎, `User-Agent: pan.baidu.com` + 登录 Cookie | 多连接 Range |

**回退**: 取直链被拒, 原因不是未登录 / 分享失效 / 提取码 / 网络 (典型是 -20) 时: 已下完的文件记进账本 `directDone`, 还有
文件没下完的顶层条目记进 `saveTops`, 只转存这些, 走下面的转存流程.

### 转存

| 步骤 | 接口 | 说明 |
|---|---|---|
| 临时目录 | `POST /api/create?a=commit&bdstoken` `path=<saveFolder>/<分享名>-<任务 id>-<随机>&isdir=1&rtype=0` | 建成**立刻写进账本**; 它是本任务唯一会删的东西. 重启时目录已在且不空 = 上次转存已落地, 不再转存 |
| 转存 | `POST /share/transfer?shareid&from=<uk>&sekey&ondup=newcopy&async=1&bdstoken` `fsidlist=[…]&path=<临时目录>`; 有 `task_id` 就轮询 `GET /share/taskquery?taskid` 到 `success` | |
| 展开 | `GET /api/list?dir=<临时目录>` 递归, 分页 1000 | 路径逐段清理 (同夸克) |
| 取直链 | `GET /rest/2.0/xpan/multimedia?method=filemetas&fsids=[fs_id]&dlink=1` (设置了 access_token 就带上); 不成功再 `GET /api/filemetas?target=["<路径>"]&dlink=1` | dlink 约 **8 小时**有效 (官方文档), 每个文件下载前才取; 下载失败先换新 dlink 重试一次 |
| 下载 | http 引擎, `User-Agent: pan.baidu.com` (别的 UA 大文件 403 / errno 31326) + 登录 Cookie; dlink 会 302 到 PCS 节点 | Range 多连接, 断点续传; 进度只算真实写盘的字节 |
| 清理 | `POST /api/filemanager?opera=delete&async=0&bdstoken` `filelist=["<临时目录>"]` | 所有文件下完才删; 有文件失败就整个临时目录留在网盘 |

## 报错 (任务行原样显示)

| 显示 | 依据 |
|---|---|
| 未登录百度网盘 (…): 在火狐里登录百度网盘后重试 | 没有 BDUSS Cookie; errno -6 / -4 / 9019 / 111 / 31045; HTTP 401 |
| 需要提取码 / 提取码错误 | verify 或 list 的 -9 / -12; -62 = 错太多次要验证码 (提示在浏览器输一次) |
| 分享失效 | -21 / -70 / 105 / 115 / 117 / 140 / 145, 或消息含 失效 / 过期 / 取消 / 不存在; 列表为空 |
| 网盘容量不足 | -10 / -32 / 31112, 或消息含 空间不足 / 容量 |
| 百度限制了这个账号获取直链 (errno 9013) | 账号被临时限制, 别频繁重试 |
| 转存失败: 超过非会员单次转存文件数上限 (-33) / 文件数超过上限或已有同名文件 (12) | |
| N 个文件下载失败; 临时转存目录保留在网盘 | 重试只下失败的文件 (不再转存), 或点「清理网盘残留」 |

**限速**: 百度官方「超级会员不限速, 非超级会员按主端速度限速」; 公开实测普号约 100–200 KB/s. 插件不绕限速, 多连接对普号帮助
有限. 非超级会员时任务行显示「· 非超级会员限速」, 插件页「直链上游」的说明里也写着.

## 登录态

`cookieSource = firefox` (默认): 找火狐默认配置 (主人机器是 `~/.config/mozilla/firefox/1rgkraz6.default-release`), 把
`cookies.sqlite` (+ `-wal` / `-shm`) **复制到临时目录**只读查询 `baidu.com` 及子域的未过期 cookie (同名时 `pan.baidu.com`
的优先, 所以 STOKEN 用网盘的而不是 passport 的), 只留 `BDUSS`、`BDUSS_BFESS`、`STOKEN`、`BAIDUID`、`BAIDUID_BFESS`、`PANPSC`.
读不到再用设置里的手动 Cookie. 每个任务开始时读一次; Cookie 值不写日志、不进账本.
(核心的 `CookieSource` 接口 (#32) 合并后可以改成向它要; 现在插件自己读, 不依赖它.)

## 账本

`<AppData>/baidu-tasks/<任务 id>-<链接 sha1 前 12 位>.json`, 权限 600, 原子重写. 格式与夸克相同 (`plugins/quark/ledger.h`):
`roots` 只有一项 = 临时目录的网盘路径; `files[].fid` = fs_id, 转存路径上 `files[].token` = 网盘路径. 删任务时 (设置「下载后
删除本次转存」开着) 账本里没删的临时目录一并删掉.

## 设置

| 键 | 默认 | 说明 |
|---|---|---|
| `cookieSource` | `firefox` | `firefox` / `manual` |
| `firefoxProfile` | 空 | 指定火狐配置目录; 空 = 自动 |
| `cookie` | 空 | 手动 Cookie (secret), `BDUSS=…; STOKEN=…` |
| `userAgent` | 空 | 接口用的 UA; 下载固定 `pan.baidu.com` |
| `accessToken` | 空 | 可选, 开放平台 access_token (secret), 取 dlink 和下载时附带 |
| `directLink` | 开 | 先不转存 |
| `saveFolder` | `/HX-IDM 临时` | 临时目录建在它下面 |
| `autoClean` | 开 | 下载后删除临时目录 |
| `maxFiles` | 500 | |
| `apiBase` / `stateDir` / `pollMs` | — | 不在设置页: 测试用 |

## 测试

`tests/plugin/tst_baidu.cpp` + `fakebaidu.h` (假 pan.baidu.com: 以上全部接口, 校验 app_id / channel / Referer / BDUSS /
BDCLND / sekey / sign / jsToken, 下载校验 UA `pan.baidu.com`, HEAD 回 403, Range): 不转存多层目录 + 提取码, 4 连接 Range
分片且进度只增不超, 非会员提示, -20 回退只转存缺的顶层条目, 转存流程只删自己建的临时目录, xpan 不认 Cookie 时改用
`/api/filemetas`, 失败保留临时目录 + 重试不再转存, 清理网盘残留 + 删除任务清残留, 提取码往返 (含 `share.code`), 四种报错,
火狐 cookie 库 (过滤名字, pan.baidu.com 的 STOKEN 优先), 上游探测, 从插件目录加载 .so.

```
ctest --test-dir build -R plugin.baidu --output-on-failure
```

## 真账号检查 (请主人在自己机器上跑一次)

假服务器只证明插件按我们理解的协议工作; 下面这些只有真账号能确认. 不要把结果里的 Cookie、分享链接、网盘路径贴进 issue.

1. **登录**: 火狐打开 `pan.baidu.com` 确认已登录, 启动 HX-IDM → 插件页「百度网盘分享」→「直链上游」应显示 可用.
   火狐退出百度登录后再查一次, 应显示 需登录, 提示「在火狐里登录百度网盘后重试」.
2. **提取码**: 自己分享一个带提取码的小文件. 粘贴不带 `?pwd=` 的链接, 预览应提示需要提取码; 填错应报「提取码错误」; 带正确
   `?pwd=` 应显示分享名和条目数.
3. **不转存**: 下一个小文件 (< 10 MB) 的分享. 记下任务行是否**没有**「转存」步骤就完成, 网盘里「/HX-IDM 临时」下没有新目录.
   如果失败, 记下错误文本 (特别是 errno -20 / 2 / 118 / 签名相关), 这决定 `jsToken` 的取法要不要改.
4. **大文件回退**: 分享一个 > 300 MB 的文件 (或含子目录的文件夹). 看是否出现「转存」→ 下载 → 「清理」, 完成后网盘
   「/HX-IDM 临时」下**没有**残留, 其他文件没被动过.
5. **取直链接口**: 第 4 步若在「取直链」失败, 记下错误 (xpan filemetas 是否接受 Cookie; `/api/filemetas` 是否给 dlink). 可试
   在设置里填开放平台 access_token 再跑.
6. **多连接与限速**: 第 4 步下载时看详情里的连接数 (> 1 说明 Range 可用) 和速度; 普号应看到「· 非超级会员限速」, 速度大约
   100–200 KB/s 属正常. 超级会员账号速度应明显更高.
7. **中断与清理**: 第 4 步下载中暂停、退出程序、再启动继续: 不应再转存一次; 删除任务 (勾选删除文件) 后网盘临时目录应消失.
8. **失效链接**: 取消一个自己的分享再下载, 应报「分享失效」.
9. 若 errno 9013 出现, 停用几小时再试, 并告诉我们触发前下了多少.
