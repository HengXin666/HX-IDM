# HX-IDM architecture

Goal: a Qt 6 / QML, C++20 download manager at feature parity with FluxDown (https://github.com/zerx-lab/FluxDown),
built on HX-UI-Qt, where every protocol, site parser and accelerator is a plugin of one contract.

## 1. Layers

```
 QML UI (qml/, HxUi components)      CLI (cli/)     Browser ext (browser/)   AI agents
        │ TaskListModel / AppController          │            │ native messaging   │
        └──────────────┬──────────────────────────┴── REST /api/v1 · aria2 /jsonrpc · MCP /mcp (src/api)
                       ▼
            core::TaskManager  ── the only writer of task state; queues, scheduler, retries
              │      │      │
        Registry  Bandwidth  Store (SQLite WAL: tasks, segments/resume blobs, queues, settings, rss)
              │
  ┌───────────┼────────────┬───────────────┬────────────────┐
 Engines    Resolvers   Accelerators     Hooks          (built-in or plugin, same interfaces)
 http(s)/ftp  site sniff  netdisk/mirror   webhook, notify, post-process
 bt/magnet    share links CDN choice
 hls/dash
```

Headers in `include/hxidm/` are the contract. A module depends on headers, never on another module's `.cpp`.

## 2. Data shapes (`include/hxidm/types.h`)

- `TaskId` branded integer. `TaskSnapshot` is the read model; only `TaskManager` builds it.
- `TaskState` is one state machine for every protocol:
  `Queued → Resolving → (Selecting →) Downloading ⇄ Paused → Verifying → Completed | Seeding`, any → `Failed`,
  `Failed → Queued` on retry (also after `relink`, which swaps a single-file task's stale link and keeps its bytes),
  `Completed → Queued` when a file of a finished multi-file task is ticked again (`setFileWanted`; the job restarts
  from its saved state, done files stay). Transitions are a table in `src/core/TaskStateMachine.cpp`, not scattered
  ifs.
- `Segment` is the HTTP unit of work; `ProgressMap` is the protocol-neutral cell bar the UI draws
  (HTTP segments, BT pieces, HLS fragments all reduce to it).
- `Job::saveState()` is an opaque resume blob; core persists it every 2 s while the job runs and on pause/exit.
  Nothing ticks while idle: see `docs/perf-resident.md`.
- Seeding order (bt): the job emits `finished()` when the wanted payload is done (core: → `Completed`, event
  Completed), then `stateChanged(Seeding)` (`Completed → Seeding`, no second event), and `stateChanged(Completed)`
  when the ratio / time limit is reached (`Seeding → Completed`, job dropped).
- Selection: default is no prompt. `add()` downloads every file and the best variant at once; the user drops files
  later in the files list (`TaskManager::setFileWanted`, also while downloading). `Selecting` only when the caller
  sets `options.autoSelect = false` or the engine has no default. Task options:
  - `autoSelect` (default true): false = stop in `Selecting` and wait for `resolveSelection` (API/MCP `download_selection_*`).
  - `wantedFiles` ([int]): file indices picked up front (new-download preview); absent = all. Core applies it
    to a multi-item resolve and to `selectionRequired`, so no prompt follows.
  - `autoSelectAll` (bt) and `variant` (`best` | `worst` | index, HLS/DASH): set by `add()` when auto-selecting.
- `resolveSelection` calls `Job::setFileWanted(i, false)` for unpicked entries, `setFileWanted(i, true)` for picked
  ones in the user's order, then `start()`. bt reads it as file priorities; HLS/DASH take the first wanted index
  as the variant and continue on their own.

## 3. Engines (`include/hxidm/engine.h`)

| id | dir | owner | notes |
|---|---|---|---|
| `http` | src/engines/http | W1 | libcurl multi on a worker thread, one HTTP/1.1 TCP connection per running segment (no h2 multiplexing: CDNs limit per connection). Dynamic segmentation: start with N ranges, split the largest remaining range when a worker frees up, steal from slow segments (speed < 30% of median for 5 s), mirrors as extra sources, resume via saved segments, If-Range/ETag check, sha256/md5 verify, sparse preallocated file. FTP via the same libcurl path (`ftp://`). libcurl only through `curlxx/` (RAII Easy/Multi/Share, typed setters, `std::expected` errors, `SegmentPolicy` = HTTP/1.1 + no multiplexing; ctest `http_curl_confined`); one process-wide share for DNS + TLS sessions; `pwrite` at the offset, 256 KiB buffers. |
| `bt` | src/engines/bt | W2 | libtorrent-rasterbar 2.x. magnet + .torrent, DHT/PEX/LSD/UPnP/NAT-PMP, file selection (`selectionRequired`), seeding with ratio/time limits, BEP 19 web seeds via `mirrors`, piece map → `ProgressMap`, resume data → `saveState`. |
| `hls` / `dash` | src/engines/media | W8 | m3u8 master/variant, AES-128 decrypt, fragment parallelism over the http engine's fetcher, variant selection, mux via ffmpeg if found (hook), DASH MPD basic. |
| `multi` | src/core (`MultiJob`) | W3 | not registered: core's own job for a resolve with several items (a share). One task, one engine job per wanted file (`parallelFiles`, default 3, at once; the next file starts while one is in its last 4 MiB), files laid out back to back in one progress/map; `setFileWanted` adds or drops a file live. Connection budget `maxConnections × parallelFiles` (or `taskConnections`) split evenly over the moving files, up to 32 each; task speed over a 3 s window. |

`Registry::engineFor` picks `spec.engine` if set, else the highest `score()`. A plugin can outrank `http` for one site.

`Job::addMirror(url)` adds a source to a live job (`TaskManager::addMirror` forwards it; the spec keeps it for later
jobs): http probes it and uses it as another segment source, bt calls `add_url_seed`.
`Bandwidth::globalLimit()` / `taskLimit(id)` read back the limits; bt sets libtorrent's session and handle limits
from them exactly and still charges moved bytes to the buckets so http and bt share the global budget.

## 4. Plugins (`include/hxidm/plugin.h`, src/plugin, owner W4)

- C++: Qt plugin implementing `hxidm::Plugin` (`HxIdmPlugin_iid`), loaded by `PluginHost` from `<AppData>/plugins` and `<app>/plugins`.
- Script: folder `manifest.json` + `main.js` (QJSEngine, sandboxed `fetch`, `cookies`, `log`, `settings`) exposing
  `resolve(url, headers)` and/or `accelerate(spec)`. Wrapped as `Resolver` / `Accelerator`.
- Pipeline on `TaskManager::add`: resolvers matching the url, by `Resolver::priority()` (higher first, ties in
  registration order; the first that returns items wins, so a catch-all sniffer sits at -100) → one item: it becomes the task's source (its title is
  the file name) → accelerators by priority → engine; several items: one task, engine `multi` (`MultiJob`), all
  items or `options.wantedFiles`, no prompt unless `autoSelect = false`. A resolver puts a folder in `title`
  (`share/a.mp4`) only for several items.
- Item metadata (#32): `ResolvedItem.extra` keys `unpack.password` (`\n` separated), `share.code` and `group.name`
  become top-level `TaskSpec.options` keys (the task's own value wins; passwords merge). One item: on the task. Several:
  `group.name` when every item agrees, every password; each file's own spec gets its item's keys.
- Hand-off (#32): an item that is a page or share of its own becomes a task of its own (same save dir, queue and
  options, the item's url, headers and metadata, `options.resolveHops` + 1, at most 3) that resolves again: a
  `magnet:` / `ed2k://` / `thunder://` link, a url another resolver (priority ≥ 0) takes, one its own resolver takes
  with no accelerator for it (an article on a list page), or one a `plugin.*` share engine takes. The rest stay; the
  task keeps their indices in `wantedFiles`. With nothing left, the task itself goes on as the first handed-off item.
  Both add paths (new download, 浏览器 page's one task per page) go through this.
- Per-plugin settings persisted in Store, rendered from `settingsSchema` on the settings page. Enable/disable at runtime.
- Examples in `plugins/`: `example-resolver` (JS, generic page media sniffer), `example-accelerator` (JS, mirror list), `example-cpp` (C++ hook).
- Site engines (netdisk shares that need several authed calls, side effects and cleanup) are C++ plugins providing an
  `Engine`. Contract pieces for them (all optional, defaults keep other engines unchanged):
  - `JobContext::registry`: a composite job hands each payload file to another engine (`spec.engine = "http"`) as a child
    `Job` it owns, so the bytes still go through the segmented http engine, the task's bandwidth and resume.
  - `TaskProgress::stage`: the step running now ("转存", "下载 2/5"), shown on the task row and in details.
  - `Engine::inspect(spec) -> SourceInfo`: side-effect-free preview (title, size, file count, `needsPasscode`, `needsLogin`)
    for the new-download dialog when no resolver matches.
  - `Engine::actions(snapshot)` / `runAction(snapshot, id, args)`: commands on one task (`TaskAction` with text `fields`;
    `suggested` lets the UI open it unasked; `TaskActionResult::restart` makes the caller `TaskManager::start` the task).
    The app lists them in the details pane (`AppController::taskActions`) and opens a suggested one when a task fails.
  - A plugin module carries its own copy of the contract moc (`hxidm_contract_moc` is built PIC for that).
  - Example: `plugins/quark` (夸克网盘分享: save → link → download → clean only the saved fids), docs/plugins/quark.md.

### 4.1 Direct-link upstreams (h1)

A resolver / accelerator that needs someone's server to get a direct link declares it: `Plugin::upstreams()` (C++)
or `"upstreams"` in manifest.json (script), each `{id, name, url, kind, note, probe}` with kind `official-api`
(the site's own API), `needs-login` (its own API with the user's cookie) or `third-party-parse` (someone else's
parse server: opt-in, labelled, never probed in the background). Health is `UpstreamHealth`
可用 Ok / 不可用 Down / 需登录 NeedsLogin / 限流 RateLimited / 未知 Unknown.

- Check: the plugin's own `probeUpstream(id)` (script: exported `probe(id)` returning `"ok"` or
  `{health, error}`), else the host runs the declared HTTP `probe` with the plugin's cookie and classifies it
  (network error / 5xx → Down, 429 or `rateLimitPattern` → RateLimited, 401 / 403 or `loginPattern` → NeedsLogin,
  `okPattern` missing → Down, else Ok). `PluginHost::probeUpstream`, `upstreams()`, `upstreamPluginFor(url)`.
- Schedule: `plugin::UpstreamMonitor` checks on demand (全部检查, per plugin, the new-task dialog on a matching
  link that was never checked) and in the background only while the window is shown (`UiHost::shownChanged`):
  one single-shot timer to the next due upstream, every 30 min each. Window gone = no timer
  (docs/perf-resident.md).
- UI: `app.upstreams` (UpstreamListModel) → 插件 page / 设置 › 插件 card 解析插件 · 直链上游; the new-task dialog
  shows a status dot for the plugin that takes the pasted link.
- Plugin IID is `org.hx.idm.Plugin/1.3` since the vtable grew (1.2: `Resolver::priority()`, #28; 1.3:
  `Plugin::cookieSources()`, #32).

### 4.2 Browser login state: `CookieSource` (#32)

A plugin can give core the user's own login for a url from a browser on this machine: `Plugin::cookieSources()`,
each a `CookieSource { id, name, priority, cookieHeaderFor(url) -> "a=1; b=2", openPages() }`. `Registry::
addCookieSource` / `cookieSources()` (by priority, ties in add order); the host registers a gated proxy per source,
so a switched-off plugin answers nothing. Helpers in services.h: `cookieHeaderFor(registry, url)` (first non-empty,
http(s) only) and `withCookieFor(registry, url, headers)` (adds `Cookie` unless the headers have one, any case).

- Where core asks: before `Resolver::resolve(url, headers)` (the page's cookie) and when a job is created
  (`startJob` for one file, `MultiJob::setSpecFilter` for each file of a share), always for the spec's own url and
  only when the spec carries no Cookie. The looked-up value goes into that call / `JobContext` only: it is never
  written to the task, so a restart asks again and a re-login in the browser takes effect. A Cookie the user or a
  resolver set wins. The new-download preview (`AppController::preview`) does the same, off the UI thread.
- Per-site opt-out is the source's own setting (browser-session: 不使用登录态的网站); core has no list of its own.
- Sources are thread-safe and cache; values never go to logs.
- `openPages()` (`BrowserPage {url, title, window, index, active}`) feeds the app's 浏览器 page (src/app
  `BrowserModel`, `PageDiscovery`): it fetches a tab with the cookie (redirects followed by hand, the cookie looked
  up again per host), scans it off the UI thread for file links, media, netdisk shares (+ 提取码), magnets, asks the
  site resolvers that match the tab (priority >= 0; the catch-all sniffer is not asked), HEADs files for size, and
  marks de-dup (a task with the url, the same name + size in the download folder, another tab). Items are only
  listed; 下载所选 adds tasks (a site's items as one task of the page with `wantedFiles`).
- Why the contract grew instead of a plugin-private channel: the resolvers written in parallel (mikuclub) and every
  http download need the login without knowing where it comes from, and the app must list tabs without linking
  plugin code. Implementers updated: RegistryImpl, DemoRegistry, the test registries (tests/plugin, tests/api,
  tests/island).
- Plugin: `plugins/browser-session` (docs/plugins/browser-session.md).

## 5. Core (src/core, owner W3)

TaskManager impl, TaskStateMachine, Store (QtSql SQLite WAL, schema migrations), named queues with `maxActive`,
cron-like schedule start/stop, token-bucket `Bandwidth` (global + per task + per queue), retry with backoff,
event bus → hooks, SourceParser (url / magnet / .torrent / ed2k / batch text with `out=`), series-title grouping
(`Show.S01E100`, `剧名第05话`, ` - 05`), TXT export (name, URL, size; tab separated, escaped), settings.

## 6. API surfaces (src/api + cli + browser, owner W7)

REST `/api/v1/*` + `/api/v1/openapi.json`, aria2-compatible JSON-RPC `/jsonrpc` (HTTP + WebSocket), MCP `/mcp`
(stateless streamable HTTP, the same 15 tool names as FluxDown), bearer token; default `127.0.0.1:17800`, off until enabled.
`hxidm` CLI (ping/add/list/pause/resume/remove, `--json`, `--local`; `browser-tabs` reads the local Firefox profile with the browser-session reader, no server). Browser: MV3 extension + native messaging host
(`hxidm --native-messaging`, which hands downloads to the running app over its SingleInstance socket and starts it
hidden when none runs; REST only as a fallback), download interception (Firefox: pause, hand over, erase), media
sniffing, magnet: clicks, Alt+Click bypass, context-menu send / download all links. Firefox install: browser/README.md.

## 7. UI (qml/, owner W5; new components in HX-UI-Qt, owner W6)

Sidebar (All / Downloading / Completed / Queues / Categories / 浏览器 / RSS / Plugins / Settings), task list with progress,
speed, ETA, series grouping, multi-select + TXT export; new-download dialog (multi-line batch, resolver preview,
file tree for torrents); details pane: segment/piece map, per-segment speed, peers, files, trackers, log;
global speed graph; settings; tray; light/dark via HxUi Theme; floating drop target; notifications via HxUi notice.
UI reads `TaskListModel` (QAbstractListModel over snapshots) and calls `AppController` (Q_INVOKABLE → TaskManager).

New HX-UI-Qt components (PR to HX-UI-Qt, then pin the tag): `SegmentMap` (cell bar for segments/pieces),
`SpeedGraph` (rolling up/down graph), `TransferRow` (task row: icon, name, progress, speed, ETA, actions),
`FileTreeSelector` (checkable tree with sizes), `DropZone`. Each with gallery page + test, dark and light.

## 8. Build

CMake ≥ 3.24, Qt ≥ 6.8 (Core Quick Qml Network Sql Concurrent WebSockets HttpServer if found), libcurl, libtorrent-rasterbar,
HX-UI-Qt via FetchContent pinned tag. Targets: one static lib per module (`hxidm_core`, `hxidm_http`, `hxidm_bt`, `hxidm_media`, `hxidm_plugin`, `hxidm_api`, `hxidm_rss`, `hxidm_hooks`), all linking `hxidm::contract`, `hxidm` (app),
`hxidm-cli`, `tests/` (Qt Test, ctest). Each module adds its sources in its own `CMakeLists.txt`.

## 9. Ownership (disjoint files; shared headers change only through the lead)

| W | scope | files |
|---|---|---|
| W1 | HTTP/FTP segmented engine | src/engines/http, tests/http |
| W2 | BitTorrent / magnet | src/engines/bt, tests/bt |
| W3 | core: TaskManager, Store, queues, Bandwidth, parser, grouping, export | src/core, tests/core |
| W4 | plugin host, JS runtime, example plugins | src/plugin, plugins/, tests/plugin |
| W5 | QML app, models, controller, tray | src/app, qml/, assets |
| W6 | HX-UI-Qt components + PR | HX-UI-Qt repo only |
| W7 | REST, aria2 RPC, MCP, CLI, browser extension + native host | src/api, cli/, browser/, tests/api |
| W7 | HX-Island provider (D-Bus cards, `docs/island.md`) | src/island, tests/island |
| W8 | HLS/DASH engine, RSS, webhooks hook, post-processing hooks | src/engines/media, src/rss, src/hooks, tests/media |

## 10. Deferred contract proposals

Accepted and applied: q1 site-engine pieces (`JobContext::registry`, `TaskProgress::stage`, `Engine::inspect` /
`actions` / `runAction`, §4), `Job::addMirror` (W2 #3, W3 #2), `Bandwidth::globalLimit/taskLimit` (W2 #1, W7 #2),
finished → Seeding order (W2 #2), selection via `setFileWanted` (W8 #1), `stateName` (W3 #1, W7 #4, W8 #2).
Deferred, as written in `docs/proposals/`:
- W3 #3: `Bandwidth::acquireUpload` on the interface (upload stays libtorrent-shaped).
- W5 #1: peers / trackers / task log on `TaskSnapshot` (app builds a log from events).
- W5 #2, W7 #1: a `PluginHost` interface in the contract (app wires `PluginHost` directly in `src/app/wiring.cpp`).
- W5 #3: `TaskManager::preview(TaskSpec)`.
- W5 #4: done as `options.wantedFiles`, honoured by core at add time (see §2 Selection).
- W5 #5: an RSS interface in services.h (app talks to `hxidm::rss::RssService` directly).
- W7 #3: `PendingSelection { requestId, kind, options }` on `TaskSnapshot`.
