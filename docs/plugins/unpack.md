# 下载完自动解压 (plugins/unpack)

C++ Hook 插件 `hx.unpack`. 下载完成后, 在下载到的文件里按**内容**找压缩包, 解到旁边的文件夹. 插件页可以关掉.

## 什么时候解

- 一个任务 (含多文件任务) 收到 `Completed` 就解它的文件.
- 同一 `group.name` 的多个任务 (一篇文章拆成几个任务): 本次运行里见过 `Added` 的同组任务都 `Completed` (或被删除) 才一起解.
  文章页任务自己的 `group.name` 解析后才有 (晚于 `Added`), 它在 `Started` 时入组; 从文章拆出去的网盘任务加入时就带组名.
  组里有任务失败就一直等, 用户重试成功后再解.
- 分卷: 只交第一卷 (`.7z.001` / `.zip.001` / `.001` / `.part1.rar` / `X.zip`+`.z01` / `X.rar`+`.r00`), 后面的卷跳过.
  某一卷还在下 (旁边有 `<卷名>.hxidm`), 编号有缺口, 或解压工具报缺卷 → `等待分卷`; 同一目录再有任务完成时重试.

## 怎么认压缩包 (`archivesniff.h`)

不看扩展名: 文件头 (7z / zip / rar / xz / zst / gz / bz2 / tar); 否则尾部有对得上的 zip 结束目录 (zip 接在视频/图片后面,
"图种"); 否则视频/图片/音频容器 (mp4 ftyp, jpeg, png, gif, RIFF, mkv, flv, mp3, ogg, flac, wmv) 前后 4 MiB 里有 7z / rar 签名或
像样的 zip 本地头 (终音社 / 夸克分享常见的 `.mp4` 里藏 7z). 所以 `.mp4` / `.txt` / 没扩展名的都能认出来.
不解: `.docx` `.xlsx` `.epub` `.apk` `.jar` `.deb` `.AppImage` 等文档/安装包, 以及首个条目是 `mimetype` / `[Content_Types].xml` /
`AndroidManifest.xml` / `META-INF/` 的 zip.

## 用什么解

只用 **HX-Erabu** (用户的文件管理器, 机器上总装着; 自带 7zz, 认伪装/分卷/编码, 有密码库), 没有别的解压器兜底.
设置 `erabuPath` 填了就用它, 留空依次找 `~/Apps/HX-Erabu.AppImage`, PATH 上的 `hx-erabu`; 都没有 → 每个包报
`解压失败：<包>：没找到 HX-Erabu (…)`. 调用:

```
HX-Erabu.AppImage extract <包> -o <临时目录> [--password-file -]
```

- 密码从 stdin 给 (一行), 不进 argv; 子进程 setsid, 没有控制终端, 所以 Erabu 不会在 tty 上问密码, 直接退出 4.
- 退出码 = Erabu `archive::Status`: 0 成功, 2 不是压缩包 (跳过), 3 缺分卷 (等待分卷), 4 要密码 / 5 密码错 (换下一个密码),
  6 损坏, 7 不支持, 8 路径越界, 9 空间不足, 10 超安全上限, 11 取消, 12 IO; 其它 (1 用法错, 127 AppImage 起不来, 崩溃) →
  `解压失败：<包>：HX-Erabu 无法运行 (路径): <最后一行输出>`.
- Erabu 自己还会先试它密码库里的密码和包旁 `密码*.txt`, 成功的密码记进它的密码库.
- 嵌套不交给 Erabu 的 `--recursive`: 每层由插件自己找包、带上该层的密码提示再调一次 Erabu (最多 3 层).

先解到包旁的隐藏临时目录 `.hxidm-unpack-xxxx`, 成功后再改名到位, 失败就删掉 (不留半截文件).

## 解到哪

- `<包所在目录>/<名字>/`: 名字是 `group.name` (同组只有一个压缩包, 且包不在同名目录里时), 否则是包名去掉分卷和扩展名
  (`Pack.part1.rar` → `Pack`, `第01集.mp4` → `第01集`). 已存在就 `名字 (2)`.
- 包里只有一个文件夹: 这个文件夹就是输出 (不出现 `名字/名字/`).
- 嵌套: 输出里再找压缩包, 最多 3 层; 内层包解完就删掉. 内层包所在目录里除了它 (和它的分卷、.txt) 没别的, 就直接解在原地.
- `deleteArchives` (默认关): 解压成功后删掉下载的压缩包 (所有分卷).

## 密码顺序

任务元数据 `options["unpack.password"]` (多个用 `\n`) → 插件设置 `passwords` (默认密码, secret, 多个用空格) → 包旁 `.txt` 里的
「解压密码: X」「解压码 X」「密码: X」「password=X」(UTF-8 或 GB18030). 嵌套层: 该层目录里的 .txt 提示 → 上一层用上的密码 → 上面这些.

## 状态 (任务日志)

插件的 `taskNote(quint64 taskId, QString line)` 信号由 PluginHost 转发 (`PluginHost::taskNote` → `AppRuntime::taskNote` →
任务详情「日志」). 一行一个状态:

| 行 | 含义 |
|---|---|
| `等待同组 N 个任务下载完再解压` | 同组还有任务没完成 |
| `解压中：<包>` | 开始解这个包 |
| `已解压：<包> → <目录>` | 成功 |
| `需要密码：<包> (…)` | 加密, 一个密码都没有 |
| `密码错误：<包> (试过 N 个密码)` | 都不对 |
| `等待分卷：<包>` | 缺卷或还在下 |
| `跳过：<包> (不是能解开的压缩包)` | 看着像, 工具打不开 |
| `解压失败：<包>：<原因>` | 损坏 / 空间不足 / 超安全上限 / … |

## 设置

| 键 | 默认 | 说明 |
|---|---|---|
| `passwords` | 空 | 默认解压密码 (secret), 空格分开 |
| `deleteArchives` | 关 | 解压成功后删除压缩包 |
| `erabuPath` | 空 | HX-Erabu 路径; 空 = `~/Apps/HX-Erabu.AppImage` 或 PATH 上的 `hx-erabu` |

## 和夸克插件的关系

`archivesniff` (按内容认包, 分卷名, 「解压密码」提示, 「删除」后缀) 由两个插件共用: 夸克插件的「命名并解压」仍然跑
`quark-unpack.py` (它会从 MP4 里按 zip 本地头切出存储的 7z 并校验 CRC), 但认包、跳过后面分卷和读提示都用这份代码.

## 测试

`tests/plugin/tst_unpack.cpp`, 归档用 7-Zip 现做. 容器里 AppImage 跑不起来, 所以用两个假的 `hx-erabu` (只在测试里):
一个是包在 7z 外面、按 Erabu 退出码回答的脚本, 另一个只记录 argv 和 stdin. 覆盖: 按字节认包 (伪装 .mp4 / .txt / 无扩展名,
文档不解), 分卷与提示解析, 密码顺序, 需要密码 / 密码错误, 分卷与 .hxidm 半截卷, mp4 后接 zip, 三层嵌套, 成功后删除,
密码只走 stdin, 没找到 HX-Erabu / HX-Erabu 无法运行 (127), Hook 的同组等待与缺卷重试, TaskManager + http 引擎真实下载后解压,
从插件目录加载 .so 并经 PluginHost 转发 taskNote.

```
ctest --test-dir build -R plugin.unpack --output-on-failure
```
