# 天翼云盘插件 (`plugins/tianyi`)

JS 解析器, 需要用户在火狐登录 `cloud.189.cn`. 链接 `https://cloud.189.cn/t/<分享码>` 或 `…/web/share?code=<分享码>`;
访问码用 `?pwd=` (分享文案「访问码：xxxx」会被自动补上).

| 步骤 | 接口 | 说明 |
|---|---|---|
| 登录 | `resolve()` 的 `headers["Cookie"]` (核心按 URL 从浏览器会话注入), 没有就用插件设置里的 `cookie` | 都没有 → `needsLogin`, 一个请求都不发 |
| 分享信息 | `GET cloud.189.cn/api/open/share/getShareInfoByCodeV2.action?shareCode=` | `needAccessCode=1` 时 `checkAccessCode.action?shareCode&accessCode` 拿 `shareId` |
| 列目录 | `GET /api/open/share/listShareDir.action?fileId&shareDirFileId&isFolder=true&shareId&shareMode&accessCode&pageNum&pageSize=100` | 递归子目录, 最多 3000 个文件; 条目 `<分享名>/<子目录>/<文件>` |
| accessToken | `GET api.cloud.189.cn/open/oauth2/ssoH5.action` 手动跟跳 (最多 8 跳), 在 `Location` 里找 `accessToken=` | 登录 Cookie 只发给 `*.189.cn`; token 按 Cookie 缓存 30 分钟 |
| 直链 | `GET api.cloud.189.cn/open/file/getFileDownloadUrl.action?fileId&dt=1&shareId`, 头 `AccessToken`, `Timestamp` (毫秒), `Sign-Type: 1`, `Signature = md5("AccessToken=…&Timestamp=…&dt=1&fileId=…&shareId=…")` | token 失效重取一次; 拿不到 token 时改用 `cloud.189.cn/api/open/file/getFileDownloadUrl.action` + Cookie + `Sign-Type: 1`; 6 个并发 |

- 直链本身不带 Cookie (登录态不离开天翼的域名). `&amp;` 会还原成 `&`.
- 条目 `extra`: `md5`, `share.code`, `group.name` (分享名, 仅文件夹).
- 错误码映射: `ShareInfoNotFound` / `FileNotFound` / `ShareExpiredError` / `ShareAuditWaiting` / `ShareAccessCodeError`;
  `ShareNotFoundFlatDir` (要先转存) 暂不支持.
- 协议按公开报告 (work/nd/REPORT.md §2.4) 和接口行为重写, 没有拷贝 LinkSwift / OpenList 的代码 (AGPL).

**未用真账号验证**: ssoH5 跳转链在真实账号下是否只凭 `cloud.189.cn` 的 Cookie 就能给出 `accessToken` (还是要 `e.189.cn` 的
SSO cookie), 以及 cookie 兜底接口的返回, 都需要登录账号实测. 测试: `tests/plugin/tst_netdisk.cpp` + `testtianyi.h` (假服务器).
