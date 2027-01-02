# 更新日志 / Changelog

版本号写在 `CMakeLists.txt` 的 `project(VERSION)`; 推 `v<版本>` 标签由 `appimage.yml` 发 Release (附 AppImage, `update.sh`, `SHA256SUMS`). main 上每次合并另发 `v<版本>-r<n>` 滚动版.

## [0.3.0] - 2027-01-02

### 界面

- 迁到 HX-UI-Qt modern UI (v0.26.0): PageHost 切页, 标题栏 crumbs, Ctrl+K 命令面板, 侧栏玻璃与圆角应用图标, 设置改用 HxUi SettingsPage, 界面风格与主题编辑, CI 离屏出明暗截图 (#36)

### 功能

- 浏览器登录态, 终音社, HX-Erabu 解压与网盘插件 (UC / 夸克 / 蓝奏 / 天翼 / 百度) (#37)

### 修复

- 升级安全: SIGTERM 落盘, 任务库比本版新就拒绝运行且不改动, 安装留上一版并可回滚 (#33)
- 解析插件按优先级排 (闪传不再 404), 限速不囤数据块, 详情面板不重建委托 (#29)

### 性能

- CA 证书全进程只解析一次, 多文件连接不超预算 (#31)
- curlxx 封装 libcurl, pwrite / TLS 复用, 任务列表模型只更新变化的行 (#27)
- 每分段独立 TCP, 多文件连接预算, 平滑速度 (#25)

## [0.2.0] - 2027-01-01

- 第一版: 对标 FluxDown 的 Qt6 / QML 插件化分片下载器, Firefox 接管下载与 native host, 网盘与闪传解析插件, 托盘 (#2 - #23)
