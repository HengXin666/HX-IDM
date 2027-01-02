# 终音社 (mikuclub) 插件

`plugins/mikuclub` (JS resolver, id `hx.mikuclub`). 把终音社文章页变成可勾选的下载项, 列表页变成文章列表.

## 网址

- 文章页 `https://(www.)mikuclub.<任意后缀>/<数字id>` (站点有 .uk / .win / .cc / .work 等多个域名, 同一套页面).
- 列表页 `/recent`, 分区 `/<分区>` 和 `/<分区>/<子分区>` (如 `/photo/acg-image`). 不接管 `wp-*`, `forums`, `feed`, `author`, `user`, `tag/`.

## 登录

文章页只对登录用户显示, 匿名请求一律得到 404 页面 (`__CONFIG_USER__.user_id = 0`). 插件只用 `resolve(url, headers)` 里的
`Cookie` (核心从浏览器会话 CookieSource 注入), 自己不存凭据:

- 没有 Cookie → 不发请求, `needsLogin`, "没有终音社登录 Cookie, 在火狐里登录终音社后重试".
- 页面 `user_id = 0` (Cookie 失效) → `needsLogin`, "终音社未登录或登录已过期, 在火狐里登录终音社后重试".
- 已登录但文章 404 → "文章不存在, 已删除或正在审核".

Cookie 只回给站点自己的主机: 网盘链接不带头, 其他主机的直链只带 `Referer` 和 `User-Agent`.

## 页面结构 (主题 miku, 2026-12)

下载信息不靠 AJAX, 服务端内联在 `<head>`:

```
window.__CONFIG_USER__ = {"user_id": 123, ...};
window.__CONFIG_POST__ = {"post_id": 1234567, "post_has_download_link": true,
  "post_array_download": [{"url": "...", "access_password": "访问码", "password_1": "解压码1", "password_2": "", "password_3": "",
                           "info": "", "count": 13, "status": "is_valid | is_not_valid | undetermined | not_checked | ..."}]};
```

`.download-part .download_container` 里的按钮和输入框是同一份数据的渲染. 标题在 `h5.article-title`. 正文 `.content-part`
里偶尔另写网盘或磁力链接, 也会收进来 (访问码取链接后 40 字内的 "提取码/访问码/密码").

列表页的文章由页面脚本请求 `wp-json/utils/v2/post_list?<参数>` 取得, 参数就在 `.post-list-container[data-parameters]`
(数组按 jQuery 方式 `key[]=v`). 插件取当页 (`paged`, 默认 1), 去掉广告 (id 0 / 外站链接) 和重复, 别的终音社域名改回当前域名.

## 输出

每个下载点一项, 顺序同页面 (`下载点N`), 正文链接在后 (`正文链接N`):

| 类型 | `url` | `title` | `headers` |
|---|---|---|---|
| 网盘 (百度 / 夸克 / 阿里 / 123 / 蓝奏 / 迅雷 / 天翼 / 115 / 移动 / UC / MEGA / OneDrive / Google Drive) | 分享链接, 没带码时补 `?pwd=访问码` | `下载点1 · 百度网盘` | 无 |
| 直链 (http) | 原样 | `<文章标题>/<文件名>` | `Referer`, `User-Agent`, 同主机时 `Cookie` |
| 磁力 / ed2k / thunder | 原样 | `下载点N` | 无 |

`extra`: `group.name` (文章标题, 已清理成文件夹名), `share.code` (访问码), `unpack.password` (解压码, 多个用 `\n`),
`kind` (`netdisk` / `direct` / `link`, 列表项为 `article`), `netdisk`, `status`, `info`, `point`, `postId`, `source`.
