// HX-IDM content script.
// Alt+Click on a link: the browser downloads it itself; the background is told not to take it over.
// A click on a magnet: link goes to HX-IDM (when enabled in options); if HX-IDM cannot take it, the link opens as usual.
const ext = globalThis.browser || globalThis.chrome;
let reopening = null;

document.addEventListener(
  "click",
  (event) => {
    const link = event.target instanceof Element ? event.target.closest("a[href]") : null;
    if (!link || event.button !== 0) return;
    if (event.altKey) {
      ext.runtime.sendMessage({ type: "bypass", url: link.href });
      return;
    }
    if (!link.href.startsWith("magnet:") || link.href === reopening) return;
    event.preventDefault();
    event.stopPropagation();
    const url = link.href;
    ext.runtime.sendMessage({ type: "magnet", url, referer: location.href }).then(
      (taken) => {
        if (taken) return;
        reopening = url;
        link.click(); // dispatched synchronously; this listener lets it through to the system handler
        reopening = null;
      },
      () => {}
    );
  },
  true
);
