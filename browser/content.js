// Alt+Click on a link: let the browser download it natively; tell the background not to intercept it.
document.addEventListener(
  "click",
  (event) => {
    if (!event.altKey) return;
    const link = event.target instanceof Element ? event.target.closest("a[href]") : null;
    if (link) chrome.runtime.sendMessage({ type: "bypass", url: link.href });
  },
  true
);
