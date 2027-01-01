# HX-IDM 上灵动岛 (HX-Island)

HX-IDM 作为 HX-Island 的 provider 在会话总线上注册, 灵动岛按名字前缀自动发现, 无需调用 `Register`。仅 Linux;
其他平台模块编译为空操作。代码: `src/island`, 测试: `tests/island` (ctest 名 `island`, 自己起私有 dbus-daemon, 不需要 dbus-run-session)。

## 总线接口
- 服务名 `org.hx.Island1.Provider.hxidm`, 对象 `/org/hx/Island1/Provider`, 接口 `org.hx.Island1.Provider`
- `Cards() -> s`: 卡片 JSON 数组; 空闲时返回 `[]`, 灵动岛隐藏 HX-IDM
- `Activate(s cardId, s actionId)`; 信号 `Changed()`
- 灵动岛里卡片显示为 `dbus:org.hx.Island1.Provider.hxidm/<id>`; HX-IDM 退出时卡片随之消失

## 卡片
| id | 何时出现 | 内容 | 动作 |
|---|---|---|---|
| `select` | 有任务真的需要用户决定下载内容 (核心默认全部直接下载, 正常不会出现), 且已在 Selecting 停留 2 秒 | 需要你确认下载内容 / N 个任务需要你确认下载内容, 任务名, urgency 2 | `open` 打开 |
| `failed` | 有失败任务, 直到重试或删除 | 下载失败 (N 个) / 任务名: 错误, urgency 2 | `retry` 重试全部失败任务, `open` 打开 |
| `active` | 有任务在下载/解析/校验 | 下载中 N 个 · 42% / 最快的任务 (+ 另外 N 个) · 剩余 3 分钟, `↓ 总速度` (有上传时加 `↑ 总速度`), 总进度, urgency 1 | `pause_all` 全部暂停, `open` 打开 |

活动卡参照 FluxDown 传输面板的汇总行 (总速度, 任务数, 剩余时间): 所有数字都来自真实字节和速度。只要有一个任务大小未知,
就不显示百分比, 剩余时间和进度条 (`progress` 为 -1), 副标题改为真实的「已下载 X」; 百分比向下取整, 不会提前到 100%。

选择卡的宽限: 应用在一个事件循环内就会替预览过的任务作答, 所以任务进入 Selecting 后先等 2 秒 (`kSelectGraceMs`),
还在等才出卡, 这期间不发 Changed。新建对话框里已选过文件的任务 (`spec.options.wantedFiles` 非空, 与核心的 `presetWanted` 同一读法) 等 15 秒
(`kPreselectedGraceMs`), 只作为应用没作答时的兜底。HX-IDM 启动时已在等待的任务立即出卡。

`open` 让应用显示主窗口 (`showRequested`); 每张卡 `openApp` 为 `hxidm --show`。只在做种不算活动。

完成提醒: 任务完成时调用灵动岛的 `org.hx.Island1.Push`, 卡片 "下载完成 / 文件名", 8 秒后消失, 动作
`open_folder` 打开文件夹, `open_file` 打开文件 (经 `Activated` 信号处理)。灵动岛不在总线上时静默跳过。

## 何时发 Changed
- 任务增删、状态变化: 立刻 (卡片内容确实变了才发)
- 只有速度/进度变化: 最多每秒一次 (单次定时器, 只在传输时启动)
- 选择宽限到期: 单次定时器, 只在有任务处于宽限期时启动
- 空闲时没有任何定时器, 什么都不变就不发

## 设置
- `island/enabled` (默认 true): 关闭后释放服务名, 灵动岛移除卡片
- `island/notifyOnComplete` (默认 true): 完成时是否 Push 提醒

## 在桌面上验证
```sh
busctl --user list | grep Island1                    # 看到 org.hx.Island1.Provider.hxidm
busctl --user call org.hx.Island1.Provider.hxidm /org/hx/Island1/Provider org.hx.Island1.Provider Cards
busctl --user call org.hx.Island1.Provider.hxidm /org/hx/Island1/Provider org.hx.Island1.Provider Activate ss active pause_all
dbus-monitor --session "interface='org.hx.Island1.Provider'"   # 下载时约每秒一个 Changed, 空闲时安静
```
