# HX-IDM browser extension (Manifest V3: Firefox 140+, Chrome, Edge)

Firefox id `hx-idm@hengxin666`. One folder serves both families: Firefox runs `core.js` + `background.js` as an event
page (`background.scripts`), Chromium runs `background.js` as a service worker (it `importScripts("core.js")`).

## What it does

- **Takes over downloads.** Firefox: `downloads.onCreated` -> pause -> hand over -> cancel + erase the browser's copy
  (Firefox has no `onDeterminingFilename`). Chromium: `onDeterminingFilename`, cancelled before a byte is written.
  HX-IDM gets the final URL, referrer, the cookies of that URL from its own cookie store (container tab / private
  window), user agent, file name and size.
- **Never loses a download.** HX-IDM not reachable: the paused Firefox download resumes (or is downloaded again by
  the browser when the server cannot resume); Chromium downloads it again. Re-downloads are not taken over again.
- **Leaves alone**: switched off, smaller than the minimum size (known size only), excluded (`.ext`, `host`,
  `*.host`, URL prefix with `*`), private windows (unless allowed), `blob:` / `data:`, Alt+Click.
- **Context menu**: 用 HX-IDM 下载 (links, video, audio, images) and 用 HX-IDM 下载全部链接 (every link on the page,
  or only the selected ones; one hand-over per host, each with that host's cookies; magnet links included).
- **magnet: clicks** go to HX-IDM (switch in options); if HX-IDM cannot take one, the link opens as usual.
- Media sniffing (m3u8 / mpd / mp4) per tab, listed in the popup.

## Delivery

1. Native messaging host `org.hx.idm`: the HX-IDM AppImage in `--native-messaging` mode. It passes the download to the
   running HX-IDM over its single-instance socket (user-only, no token, works with the REST API off). When HX-IDM is
   not running it starts it hidden (`systemctl --user start hx-idm.service` when that unit is installed, else the
   AppImage with `--start-hidden`) and waits up to 10 s.
2. REST `POST /api/v1/tasks` with the URL and token from options (only when a token is set).
3. Neither: the browser keeps the download.

`packaging/install-appimage.sh` writes the launcher `~/.local/share/hx-idm/native-host` and the Firefox manifest
`~/.mozilla/native-messaging-hosts/org.hx.idm.json` (`allowed_extensions: ["hx-idm@hengxin666"]`); for a Firefox whose profile is in `~/.config/mozilla` (no `~/.mozilla`) it writes
`~/.config/mozilla/native-messaging-hosts/org.hx.idm.json` instead, which Firefox reads from 164 on. Before 164 that
Firefox finds the host only in `/usr/lib/mozilla/native-messaging-hosts`; the script prints the one `sudo install`
that copies it there (creating `~/.mozilla` would move Firefox back to the legacy profile root). Chromium manifests
are written when `HXIDM_CHROMIUM_EXTENSION_ID=<id>` is set, or with `native/install-host.sh <exe> <id>`.
Options -> 测试连接 tells "running", "installed, not running" and "host not registered" apart.

## Installing in Firefox

Firefox release and beta keep only add-ons signed by Mozilla. Two ways:

- **Signed, permanent (recommended).** Signing is free and needs an addons.mozilla.org account:
  1. Sign in at https://addons.mozilla.org/developers/ (a Firefox account), accept the distribution agreement.
  2. https://addons.mozilla.org/developers/addon/api/key/ -> "Generate new credentials": a JWT issuer
     (`user:12345:67`) and a JWT secret.
  3. GitHub -> HengXin666/HX-IDM -> Settings -> Secrets and variables -> Actions: add `AMO_JWT_ISSUER` and
     `AMO_JWT_SECRET`. Never commit them or paste them anywhere else.
  4. Actions -> browser-extension -> Run workflow with "sign" (or push to main): the `hx-idm-firefox-signed` artifact
     holds the signed `.xpi` (unlisted: not public on AMO, automatic review, usually minutes).
  5. Firefox -> `about:addons` -> gear -> Install Add-on From File -> the signed `.xpi`. Updates: install the newer one.
  Locally the same works with `npx web-ext@8 sign --channel unlisted --source-dir "$(browser/build.sh --stage)"
  --api-key ... --api-secret ...`.
- **Temporary, no account.** `about:debugging#/runtime/this-firefox` -> Load Temporary Add-on -> `manifest.json` of
  this folder (or the unsigned `.xpi` from CI). Removed when Firefox restarts.

After installing, check Options -> 测试连接; if it shows "访问所有网站: 未授予", press 授予权限 (cookies and "download
all links" need it).

## Build and test

- `node --test browser/test/*.test.js`: the background against a fake browser API (no npm packages).
- `browser/build.sh`: web-ext lint (warnings are errors) and `dist/browser/hx-idm-firefox-<ver>.xpi` +
  `hx-idm-chromium-<ver>.zip`. CI: `.github/workflows/browser-extension.yml`.
- The native host: `tst_nativebridge` (framed stdin/stdout -> a real single-instance socket) and the AppImage smoke
  test in `appimage.yml` (`packaging/native-host-smoke.py`: Firefox-style launch starts HX-IDM, the task lands in it).
