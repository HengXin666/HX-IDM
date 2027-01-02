# 蓝奏云插件 (`plugins/lanzou`)

JS 解析器 + 加速器, 不需要账号. 粘贴 `https://<前缀>.lanzou?.com/<id>` (也认 `lanzn` / `lanzb` / `lanpv` / `lanzoo`);
分享文案「链接… 密码:abcd」会被新建下载对话框自动变成 `…?pwd=abcd`.

| 分享 | 做法 |
|---|---|
| 公开文件 `/i…` | 分享页 → iframe `/fn?…` 页 → 照页面脚本自己的 `$.ajax({url, data})` POST (字段和变量从内联脚本读, 注释掉的诱饵调用先剥掉, 同名变量取最后一次赋值) → `{zt:1, dom, url}` |
| 带密码文件 | 分享页自己的 ajax, `p` = 提取码; 没给提取码直接报「需要提取码」, 不猜 |
| 文件夹 `/b…` | 页面的 ajax (`pwd`, `pg` 翻页, 每页 50, 最多 40 页); 广告项 (`t=1`) 跳过; 每个文件是一个条目 `<文件夹名>/<文件名>`, url 是该文件的分享页 (保留 `?webpage=` 令牌), **下载开始时由 `accelerate()` 换成直链** (直链会过期, 大文件夹也塞不进一次 15 秒的调用) |
| 直链 | `dom + /file/ + url` 带 `down_ip=1` 手动跟跳: 302 → `Location` 就是文件; 遇到「网络异常, 需要验证」页就按页面上**可见**的那个按钮 (`class="submit"`, 不是 `goto`) POST `ajax.php` 拿 `url` |

- 阿里云 WAF: 任何一步都可能先回 `acw_sc__v2` 挑战页. 插件从页面取 `arg1` 和打乱顺序表 `m`, 异或密钥从页面字符串表里解
  (base64, 大小写互换), 解不到才用内置值; 算出的 cookie 带上重发, 同一请求最多两次.
- Cookie 每次解析各自一份, 按主机分开; 用 `hx.fetch` 的 `credentials: 'omit'` + `redirect: 'manual'`, 不碰插件共享的 cookie jar.
- 条目 `extra`: `sizeText` (页面上的大小文字, 不当精确字节数用), `share.code`, `group.name` (文件夹名).
- 已知限制: 文件夹里的子文件夹不展开; `/u/<用户>` 主页不支持; 海外 IP 常走验证页 (已处理); 加速器失败时任务会下到 HTML 页 (日志里有原因).

测试: `tests/plugin/tst_netdisk.cpp` + `testlanzou.h` (合成页面, 结构照真实页). 真链接冒烟:
`HXIDM_LIVE_LANZOU='https://…/i…' ctest -R plugin.netdisk -V` (或直接跑 `tst_netdisk lanzouLive`).
