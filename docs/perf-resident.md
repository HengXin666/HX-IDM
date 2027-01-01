# Resident cost (tray / background mode)

Rule (from HX-Island): no periodic timer while idle. Wake on events, or on a one-shot timer at the next due time.

## Method

`scripts/measure-idle.sh <hxidm> <scenario> 60` starts hxidm on its own Xvfb display (software Quick backend),
with a scratch HOME / XDG dirs, waits 8 s for startup, sets up the scenario, then over 60 s reads:

- **CPU ms**: schedstat run time summed over the threads alive at both ends. Process utime+stime ticks
  (dead threads included) agree to the 10 ms tick in every row.
- **ctx**: voluntary + involuntary context switches over the same threads.
- **wakeups**: blocking syscalls (`futex, poll, ppoll, epoll_wait/pwait, nanosleep, clock_nanosleep, select`)
  counted by `strace -f -c` over a separate 20 s window, scaled to 60 s (ptrace inflates the other counters, so
  it never overlaps them).
- **RSS** (VmRSS) and **threads** at the end.

Scenarios: `shown` (window open, no task), `closed` (window open 8 s, then sent to the background:
`hxidm --hide` now, the old close button's hide simulated with `xdotool windowunmap` before), `hidden`
(`--start-hidden`, no QML ever built; the old build has no such mode), `paused` (one http task added and paused
over the REST API, then closed as in `closed`), `active` (one http download from a local ranged server at
~0.5 MB/s per connection, window shown). Machine: the 2-core shared container, so ±50 ms run-to-run noise on the
old figures. Before = `1c2c39c`, after = this branch.

## Results (per 60 s)

| scenario | CPU ms before → after | ctx (vol+invol) | wakeups | RSS KiB | threads |
|---|---|---|---|---|---|
| shown idle | 309 → **0** | 1687 → 5 | 1449 → 0 | 112396 → 106832 | 12 → 10 |
| closed idle | 208 → **2** | 1471 → 5 | 1506 → 0 | 112172 → **77880** | 12 → 9 |
| started hidden | n/a → **0** | n/a → 3 | n/a → 0 | n/a → **35576** | n/a → 9 |
| paused task, closed | 231 → **2** | 1464 → 4 | 1512 → 0 | 119340 → 83436 | 12 → 9 |
| active download | 3936 → 3649 | 25434 → 21813 | 74103 → 58869 | 118488 → 115648 | 13 → 11 |

A first baseline run of `shown` read 1018 ms (same build, busier machine); the table uses the run taken next to the
others. Targets: window-closed idle < 5 ms CPU / 60 s (2 ms), RSS clearly below the shown figure (−27 %; −67 %
when started hidden).

## What changed

- **core** (`TaskManagerImpl`): the 4 Hz progress poll and the 2 s resume save run only while a job transfers
  (a dirty task arms one poll to flush `taskChanged`); the 1 s scheduler tick became a one-shot `PreciseTimer` to
  the next retry or queue cron fire (`CronExpr::nextFire`, `QueueWindow::nextFire`), none when there is neither,
  capped at 1 h so a suspend never delays a fire for long.
- **bt**: alerts are pumped from `lt::session::set_alert_notify` (queued to the main thread) instead of a 100 ms
  timer; `post_torrent_updates` runs at 5 Hz only while a torrent resolves / downloads / seeds. The libtorrent
  session itself exists only while a bt job does (its network thread ticks ~5×/s with no torrent: 112 switches /
  20 s measured); its shutdown finishes on a reaper thread so dropping the last torrent never blocks the UI.
- **rss**: the 1-minute check became a one-shot to the next due feed.
- **http**: nothing to change for idle: the curl worker thread exists only while a job runs (its 50 ms poll is
  the transfer loop's tick and stays).
- **app**: the 1 Hz speed sampler runs only while a task moves data and someone shows speed (the window, or the
  tray: its tooltip speed and progress ring; the icon itself is re-set only when its state or progress eighth changes). Closing the window (关闭窗口时最小化到托盘 on, and a tray or `--start-hidden`) destroys the
  `QQmlApplicationEngine` and every QML object (then `malloc_trim`), so QML animations and bindings are gone, not
  paused; AppRuntime, AppController and the tray stay. `UiHost::showOrCreateWindow()` rebuilds it: tray 显示,
  `hxidm` / `hxidm --show` from a second launch (QLocalServer per user + data dir; urls are added, `--hide`
  backgrounds), and the island's 打开. While the window is gone, completions are posted as tray messages.
- `hxidm --recreate-check 4` (ctest `app_ui_recreate`): build/tear down the UI 4 times; after warm-up RSS grows
  164 KiB over 4 cycles (limit 6 MiB), no window left.

## What still wakes

- **Idle (any window state): nothing measurable**: strace saw no blocking syscall in 20 s; 3–5 voluntary
  context switches / 60 s remain, source not traced further.
- A queue with a cron schedule: one wakeup at each fire (at most hourly re-check). A failed task with a retry:
  one wakeup at its retry time. An enabled RSS feed: one wakeup per interval.
- A paused **bt** task keeps its job, hence the libtorrent session and its network thread (~5 wakeups/s:
  session tick, DHT). Not tuned: `tick_interval` sets bandwidth granularity and the docs cap it at 1 s.
- Active transfer: core 4 Hz poll, 2 s resume save, 1 Hz speed sample (tray or window), the curl loop's 50 ms poll,
  libtorrent's own threads, and QML repaints while the window is shown.
- The closed RSS (78 MB) stays above started-hidden (36 MB): fonts, the Quick/RHI and HxUi type registries and
  glyph caches Qt keeps once loaded, plus heap that `malloc_trim` cannot return.

## While downloading (#26)

`scripts/measure-download.sh <hxidm> [files] [MiB] [rate] [perf]`: the real app offscreen (window shown, scratch
HOME / XDG) downloads a share from a local HTTPS nginx (`limit_rate` per connection, 640k = ~30 MiB/s over the 48
connections of 3 files x 16) through a scratch script resolver, so core runs one MultiJob. Prints CPU % over the
steady part, s/GiB and RSS samples; `perf` adds a call-graph profile. Results in work/curlwrap-REPORT.md.
Rules it led to: a list role is built once per change and handed out shared (QML reads the whole role on every
element access); dataChanged names the roles that moved; a row converts its list roles once (`Fmt.plainList`) and
groups segments by file in one pass. Budgets: ctest `core.tst_cpu_budget` (core without UI), `app_models`,
`app_qml_fmt`.
