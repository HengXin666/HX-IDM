# 夸克网盘 / UC网盘分享插件 (`plugins/quark`)

粘贴一个 `https://pan.quark.cn/s/…` (夸克) 或 `https://drive.uc.cn/s/…` (UC网盘) 链接, HX-IDM **先不转存**, 直接向分享
要每个文件的直链, 用分片引擎下载到 `保存目录/<分享名>/`; 分享不给直链 (游客超出大小限制、要登录、其他拒绝) 时才把还缺的
部分转存到自己网盘的「来自：分享」, 取直链下载, 下载完只删**本次转存**出来的条目. 转存流程照主人本机的 QuarkFlow
(tools/quarkflow/app.py) 和 quark-dl 工具做, 搬进 HX-IDM 的插件框架.

夸克和 UC网盘是同一套接口 (`/1/clouddrive`), 只差主机、`pr` 参数、客户端 UA、Referer 和 Cookie 域 (见 [UC网盘](#uc网盘)).
代码是一份 (`hxidm_quark_core`), 按「提供方配置」(`Profile`: `quark` / `uc`) 分成两个插件: `hx.quark` (引擎
`plugin.quark`) 和 `hx.uc` (引擎 `plugin.uc`), 各有自己的设置和账本目录.

![流程](quark-flow.svg)

## 怎么用

- **新建下载**: 粘贴链接 (或整段分享文案「链接：… 提取码：…」, 会自动变成 `…?pwd=提取码`). 预览会读分享标题和条目数;
  分享要提取码而链接里没有时, 预览下面出现「这个分享需要提取码」输入框, 填好点验证.
- **剪贴板监视** (设置 → 常规): 复制分享链接或分享文案, 右下角提示「剪贴板里有链接」, 点下载.
- **命令行**: `hxidm add 'https://pan.quark.cn/s/<分享id>' --passcode <提取码>` (`--passcode` 补 `?pwd=`); UC 同理.
- **浏览器扩展**: 右键链接「用 HX-IDM 下载」, 和其他链接一样交给程序.

任务行的副标题显示当前步骤: 解析 → (转存 →) 取直链 i/n → 下载 i/n → (清理 →) 完成. 详情的概览页有「当前步骤」和任务操作按钮.

## 不转存直接下载 (默认, `directLink`)

| 步骤 | 接口 | 说明 |
|---|---|---|
| 解析 | 同下表的 token + detail; 分享里的目录用 `GET /share/sharepage/detail?pdir_fid=<目录 fid>` 逐层列出 (最深 16 层, 最多 `maxFiles` 个文件) | 列完才一次写进账本 (`mode: direct`, 每个文件记 `share_fid_token`); 暂停时下次从头列 |
| 取直链 | `POST /file/download {fids:[fid], fids_token:[share_fid_token], pwd_id, stoken}` | 分享自己的下载接口, 不转存、不占容量、不用清理. 每个文件下载前才取 |
| 下载 | 同转存流程: `http` 引擎, `Cookie` + UA + Referer | 直链是 OSS 签名地址, 回调会校验取链时的 Cookie / Referer, 所以下载带同一个 Cookie (游客就是服务器给的 `__pugs`) |

**回退**: 某个文件取直链时被拒, 原因是转存能绕过的 (23018 超出游客大小限制, 未登录, 其他非「分享失效」「网络」的拒绝):
已下完的文件记进账本 `directDone` 不再下载; 还有文件没下完的**顶层条目**记进 `saveTops`, 只转存这些; 然后走下面的转存
流程 (同一个本地目录), 展开时 `directDone` 里的路径直接算完成, 清理照常只删本次转存. 分享失效 / 网络错误不回退, 直接报错.

**游客**: 没有登录 Cookie 时仍可以走不转存 (服务器给游客 `__pugs` 会话, 插件只在本任务内存里保留, 不落盘); 超出游客大小
限制 (23018) 时没法转存, 任务失败并提示「未登录夸克 / UC网盘: 超出游客可直接下载的大小」. 关掉 `directLink` 时和以前一样,
没有 Cookie 直接报未登录.

登录用户走这条路有没有大小限制、限速是否和转存后取链一样, 需要真账号实测 (见下面「真账号检查」).

## 转存流程

| 步骤 | 接口 (`https://drive.quark.cn/1/clouddrive`, 都带 `pr=ucpro&fr=pc`) | 说明 |
|---|---|---|
| 解析 | `POST /share/sharepage/token` `{pwd_id, passcode, support_visit_limit_private_share}` → `stoken`, 标题; `GET /share/sharepage/detail?pwd_id&stoken&pdir_fid=0&_page…` | 分页 200; 列表为空按分享失效处理 |
| 转存 | `GET /file/sort?pdir_fid=0` 找「来自：分享」, 没有就 `POST /file` 建; `POST /share/sharepage/save` `{fid_list, fid_token_list, to_pdir_fid, pwd_id, stoken, pdir_fid, scene:"link"}` | 顶层条目按 `pdir_fid` 分组转存; 响应里的 `save_as_top_fids` (异步时轮询 `GET /task?task_id&retry_index` 到 `status=2`) **先写进账本再往下走**; 没返回 fid 就停, 宁可不删也不误删 |
| 展开 | `GET /file/info?fid` (新转存的文件可能晚几秒出现, 轮询 20 秒); 目录用 `/file/sort` 递归 (最深 16 层, 最多 `maxFiles` 个文件) | 本地目录 = `保存目录/<分享名>`, 重名加 ` (1)`; 路径逐段清理 (`/` `\` 换成 `_`, 去掉开头的点) |
| 取直链 | `POST /file/download {fids:[fid]}` → `download_url` | 每个文件下载前才取, 免得排队久了过期 |
| 下载 | 交给 `http` 引擎 (同一个任务的子 Job): `Cookie` + `User-Agent` + `Referer: https://pan.quark.cn/`, Range 分片, 断点续传 | 探测用 `GET Range: 0-0` (OSS 签名链接 HEAD 会 403); 失败先换新直链再试一次 |
| 清理 | `POST /file/delete {action_type:2, filelist, exclude_fids:[]}`, 每批 50 | 只删账本里「下面的文件全部下完」的转存根; 「来自：分享」里原有的东西和网盘其他文件一概不碰 |

### 失败时

- 某个文件下载失败: 其他文件照常下, 下完的转存根照常清理, **失败文件所在的转存根留在网盘**, 任务标为失败:
  「N 个文件下载失败; 已下载完的转存已删除, 失败的部分保留在网盘」. 点重试: 账本里已有转存, 不再转存, 只下失败的文件, 下完再清理.
- 任务操作「清理网盘残留」: 删账本里还没删的转存根.
- 删除任务: 设置里「下载后删除本次转存」开着时, 账本里剩下的转存根一并删掉; 关着时账本保留 (不会忘记转存过什么).
- 报错分类 (任务行原样显示):

| 显示 | 依据 |
|---|---|
| 未登录夸克 / 未登录UC网盘 | 没找到 Cookie; code 31001 / 31004 / 20002; HTTP 401; 取直链时 23018 (游客限制; 不转存路径上先回退到转存) |
| 需要提取码 / 提取码错误 | token 接口 41008 / 41007, 41009, 24000; 自动弹出「输入提取码」, 填好后任务从头再来 |
| 分享失效 | 41004 / 41006 / 41010 / 41011 / 41012 / 41031 / 24001; detail 列表为空 |
| 网盘容量不足 | 转存时 32003 / 23017 / 23018, 或消息含 capacity |

夸克常把业务码包在 HTTP 4xx 里, 所以先看 JSON 的 `code`, 再看 HTTP 状态. 未知的码原样显示「<步骤>失败: <消息>」.

## 登录态

`cookieSource = firefox` (默认): 找 Firefox 默认配置 (`~/.config/mozilla/firefox` 和 `~/.mozilla/firefox` 的
`profiles.ini`, Install 段优先, 否则 cookies.sqlite 最新的那个), 把 `cookies.sqlite` 和 `-wal` / `-shm` **复制到临时目录**
再查配置的 Cookie 域 (夸克 `quark.cn`, UC `uc.cn`; 主机等于该域或是它的子域, `notuc.cn` 这种不算) 的未过期 cookie
(同名时登录页主机 `pan.quark.cn` / `drive.uc.cn` > 裸域 > 其他子域), 不改 Firefox 的文件.
读不到再用 config.env 的 `<前缀>_COOKIE` (夸克 `~/.config/quark-dl/config.env` 的 `QUARK_COOKIE`; UC 默认没有 config.env,
设了就读 `UC_COOKIE`), 最后用设置里的手动 Cookie. `cookieSource = manual` 反过来: 手动 Cookie, 再 config.env.
UA: 设置 → `<前缀>_UA` → 该网盘 PC 客户端 UA. 每个任务开始时读一次; Cookie 不写日志, 不进账本.

(核心的 `CookieSource` 接口 (#32) 合并后, 这里可以改成向它要 `Cookie:`; 现在插件自己读, 不依赖它.)

## 账本

`<AppData>/<quark|uc>-tasks/<任务 id>-<链接 sha1 前 12 位>.json`, 权限 600, 每次变化整文件原子重写:
`source, passcode, title, folder, saved, mode (direct|save), directDone[], saveTops[], lastError, roots[{fid, name, dir, expanded, deleted}],
files[{fid, root, path, size, status, error, token}]`. 不转存路径上 `files` 是分享里的文件 (fid 是分享 fid, root 是它所在的顶层分享条目).
它是清理唯一的依据; 暂停 / 重试 / 程序重启都从账本接着做. 任务的 resume blob 只存当前文件和 http 子任务的续传状态.

## 命名并解压

完成的任务有「命名并解压」: 填项目名 (默认分享名) 和解压密码 (留空用设置里的默认密码). 先把分享目录改名, 再对每个下载的
归档 (7z / zip / MP4 头, 跳过 `.7z.002` 以后的分卷) 运行 `python3 quark-unpack.py <文件> <名>_out [--password …]`:

- 脚本: 设置「解压脚本」指向的文件存在就用它 (主人的 `tools/quark-dl/quark-unpack.py`), 否则用插件自带的
  `plugins/quark/quark-unpack.py` (同算法: 找内嵌 `.7z` 的 ZIP 本地头, 拷出存储型 deflate 载荷并校验 CRC32, 合并 `.7z.NNN`
  分卷, 最多 6 层, 每个文件 CRC32 校验; 有 py7zr 用 py7zr, 没有就用 `7z` 命令).
- 输出里还有伪装归档时再解一层 (最多 3 层), 同目录 txt 里「解压密码: X」作为下一层的密码, 文件名末尾的「删除」/「删」先去掉.
- 认包 (文件头 / 尾部 zip 目录 / MP4 载体), 跳过后面的分卷, 读「解压密码」和去「删除」后缀用 `plugins/unpack/archivesniff` (与自动解压插件共用).
- 「密码不对或压缩包损坏」「这个压缩包需要解压密码」按脚本输出归类. 默认密码只在设置里 (secret 字段), 仓库里没有.

## 设置 (插件页 → 夸克网盘分享 / UC网盘分享, 两个插件各一份)

| 键 | 默认 | 说明 |
|---|---|---|
| `cookieSource` | `firefox` | `firefox` / `manual` |
| `firefoxProfile` | 空 | 指定 Firefox 配置目录; 空 = 自动 |
| `cookie` | 空 | 手动 Cookie (secret) |
| `configEnv` | 夸克 `~/.config/quark-dl/config.env`, UC 空 | `<前缀>_COOKIE` / `<前缀>_UA` 回退 |
| `userAgent` | 空 | 空 = `<前缀>_UA` 或该网盘 PC UA |
| `directLink` | 开 | 先不转存直接取链; 被拒时回退转存 |
| `saveFolder` | `来自：分享` | 转存目录 (网盘根下) |
| `autoClean` | 开 | 下载后删除本次转存; 删除任务时清残留 |
| `unpackScript` | 空 | quark-unpack.py 路径; 不存在就用自带的 |
| `unpackPassword` | 空 | 默认解压密码 (secret) |
| `maxFiles` | 500 | 单个分享最多文件数 |
| `apiBase` / `stateDir` / `pollMs` | — | 不在设置页: 测试用 (假服务器, 账本目录, 轮询间隔) |

## UC网盘

`hx.uc` / `plugin.uc`, 和夸克同一套流程和错误码 (已实测 `share/sharepage/token` 假 id 返回与夸克相同的 41006).

| 项 | 夸克 (`quark`) | UC网盘 (`uc`) |
|---|---|---|
| 分享链接 | `pan.quark.cn/s/<id>` (也认 `/share/<id>`) | `drive.uc.cn/s/<id>`, `fast.uc.cn/s/<id>` (文件传输助手打开同一个分享; 也认 `/share/<id>`) |
| 接口根 | `https://drive.quark.cn/1/clouddrive` | `https://pc-api.uc.cn/1/clouddrive` |
| 每个请求 | `pr=ucpro&fr=pc` | `pr=UCBrowser&fr=pc` |
| UA | 夸克 PC 客户端 (`quark-cloud-drive/…`) | UC网盘 PC 客户端 (`uc-cloud-drive/…`) |
| Referer / Origin | `https://pan.quark.cn/` / `https://pan.quark.cn` | `https://drive.uc.cn/` / `https://drive.uc.cn` |
| Cookie 域 / 登录页 | `quark.cn` / `pan.quark.cn` | `uc.cn` / `drive.uc.cn` |
| config.env | `~/.config/quark-dl/config.env`, `QUARK_*` | 默认无, `UC_*` |
| 账本 | `<AppData>/quark-tasks` | `<AppData>/uc-tasks` |

协议事实来自公开资料 (网盘直链调研报告 `nd/REPORT.md` 2.1 节); 参考实现 (LinkSwift, OpenList) 是 AGPL, 这里只按协议重写, 没拷代码.
未实测: UC 的直链是否支持多连接 Range (夸克已验证)、非会员限速、登录用户不转存取链的大小上限.

## 插件 API 用到的扩展

见 [ARCHITECTURE §4](../ARCHITECTURE.md#4-plugins-includehxidmpluginh-srcplugin-owner-w4): `JobContext::registry` (子任务交给
http 引擎), `TaskProgress::stage` (任务行的步骤), `Engine::inspect` (预览), `Engine::actions` / `runAction` (任务操作).
插件同时是一个 `Hook`, 收到 Removed 事件时清理残留.

## 测试

`tests/plugin/tst_quark.cpp` + `fakequark.h` (假夸克 / UC: token / 任意目录的 detail / file sort / mkdir / save + task /
info / download / 分享直接取链 / delete, `/dl/<fid>` 和 `/dl/share/<pwd_id>/<fid>` 支持 Range, HEAD 回 403, 校验 `pr`、
Cookie / UA / Referer, 可开游客会话 `__pugs` 和大小限制 23018): 完整流程 (只删 savedTop, 「来自：分享」里原有文件和根目录
文件还在), 提取码往返, 失败保留网盘副本 + 重试不再转存, 清理网盘残留 + 删除任务清残留, 四种报错, 命名并解压, 从插件目录
加载两个 .so, 链接解析与报错分类, Firefox cookie 库读取 (两个域), 以及不转存: 多层目录直接下载 (不转存不建目录),
大小限制回退 (已下的不重下, 只转存还缺文件的顶层条目, 只删它们), 游客 (小文件成功且下载带 `__pugs`, 超限失败不转存),
UC 配置 (drive.uc.cn 直链, fast.uc.cn 转存, 报错写 UC网盘, 夸克配置被 UC 服务器拒).

上面的转存流程测试把 `directLink` 关掉跑 (`configure()`), 不转存的测试用 `direct()`.

## 真账号检查

假服务器测不到的 (需要在主人机器上用 Firefox 登录态跑一次, 不提交任何结果里的 Cookie / 链接):

1. Firefox 分别登录 `pan.quark.cn` 和 `drive.uc.cn`, 启动 HX-IDM, 插件页两个插件的「直链上游」显示 可用.
2. 各拿一个自己分享出去的小文件 (< 10 MB) 链接下载: 任务应不经过「转存」直接「取直链 → 下载 → 完成」, 网盘「来自：分享」里没有新东西.
3. 各拿一个大文件 (> 1 GB) 的分享: 看是直接下完, 还是取直链时回退到转存 (任务行出现「转存」, 完成后网盘里没有残留). 记下是哪种, 以及速度.
4. UC 下载时看任务详情的连接数 > 1 (Range 可用), 速度和夸克对比.
5. Firefox 退出登录 (或插件设置 Cookie 来源改 manual 且留空), 再下第 2 步的小文件: 应以游客成功; 大文件应提示「未登录…超出游客可直接下载的大小」.


```
ctest --test-dir build -R plugin.quark --output-on-failure
```
