# HX-IDM browser extension (Manifest V3: Chrome, Edge, Firefox 115+)

- Intercepts browser downloads (Chrome/Edge: `downloads.onDeterminingFilename`, cancelled before any byte is saved;
  Firefox: `downloads.onCreated`) and sends them, with referer, cookies and user agent, to HX-IDM.
  If HX-IDM is unreachable the download is handed back to the browser.
- Alt+Click a link to bypass interception. Downloads below the size threshold in options are left alone.
- Context menu "用 HX-IDM 下载" on links, video, audio and images.
- Media sniffing: m3u8 / mpd / mp4 responses per tab (URL or Content-Type), listed in the popup with a send button.
- Delivery: native messaging host `org.hx.idm` first (`{type:"add", url, referer, cookie, userAgent, fileName}`),
  then `POST /api/v1/tasks` with the API URL and token from the options page. Options has a connection test.

## Native host

The host is the HX-IDM app itself: `hxidm::api::isNativeMessagingLaunch(argv)` recognises `--native-messaging`, the
Chromium origin argument and Firefox's manifest/extension-id pair, so the manifest `path` points straight at the app.

- Linux / macOS: `native/install-host.sh /path/to/hxidm <extension-id>`
- Windows: `native\install-host.ps1 -Exe C:\...\hxidm.exe -ExtensionId <extension-id>`

Templates: `native/org.hx.idm.chromium.json.in`, `native/org.hx.idm.firefox.json.in` (Firefox id `hxidm@hx.org`).
Load unpacked from this folder (`chrome://extensions`, or `about:debugging` in Firefox).
