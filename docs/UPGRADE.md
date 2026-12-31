# Upgrading HX-IDM

What an upgrade keeps, what it may interrupt, and how to go back. Tested by `tests/packaging/install-rollback.sh`,
`tests/core/tst_store.cpp` and `tests/core/tst_shutdown.cpp` (CI job `upgrade-tests`), plus the AppImage smoke test.

## Artifact and install

- The AppImage comes from CI (`.github/workflows/appimage.yml`); nothing is built on the user's machine
- `packaging/update.sh` downloads a release, checks `SHA256SUMS`, then runs `packaging/install-appimage.sh`
- The installer runs the new AppImage's `--version` first; a build that does not start replaces nothing
- `~/Apps/HX-IDM.AppImage` is replaced by rename; the one it replaced stays as `~/Apps/HX-IDM.AppImage.old`

## State

| file | version | newer than the build |
|---|---|---|
| `~/.local/share/HX/HX-IDM/hxidm.sqlite` (tasks, resume data, queues, settings, RSS) | `schema_version` table, ordered migrations in `src/core/Store.cpp`, one transaction each | the app writes nothing, prints why (dialog unless `--start-hidden`) and exits 78; `hx-idm.service` does not restart on 78 |
| `~/.config/HX/HX-IDM.conf` (UI settings, QSettings) | none; unknown keys are kept | read as is |

Migrations add, never drop or rename, within one release; a removal waits for the release after (expand / contract).

## Shutdown

SIGTERM, SIGINT and SIGHUP pause every download, save its resume data and exit 0. While a download runs its resume
data is also saved every 2 s, so even a SIGKILL loses at most that much. `hx-idm.service` uses `KillMode=mixed`:
under FUSE hxidm is the main process and gets the SIGTERM alone, while the AppImage's FUSE helper (which unmounts on
SIGTERM) stays until hxidm has exited.

## Restart and rollback

- `install-appimage.sh --start` stops the unit (downloads pause and save), copies the database to
  `~/.local/share/HX/HX-IDM/backups/pre-install-*/` (newest 3 kept) and starts the new build
- Health gate: the unit must stay active under one PID for `HXIDM_HEALTH_SECS` (10). If not, the previous AppImage and
  the database copy go back, the database the failed build left is kept in `<copy>/failed/`, and the script exits 1
- `install-appimage.sh --rollback` swaps `HX-IDM.AppImage` and `.old` and restarts a running unit; run it again to
  return. It does not touch the database: an older build facing a newer database exits 78 and says so; restore a
  copy from `backups/` or upgrade again

## Interrupted

A restart stops active downloads for its duration; they resume from their saved data when the new build starts.
