const ext = globalThis.browser || globalThis.chrome;
const list = document.getElementById("media");
const empty = document.getElementById("empty");
const enabled = document.getElementById("enabled");

function sizeText(bytes) {
  if (!(bytes > 0)) return "";
  const units = ["B", "KiB", "MiB", "GiB"];
  let i = 0;
  while (bytes >= 1024 && i < units.length - 1) (bytes /= 1024), i++;
  return `${bytes.toFixed(i ? 1 : 0)} ${units[i]}`;
}

function row(item) {
  const li = document.createElement("li");
  const label = document.createElement("span");
  label.className = "url";
  label.title = item.url;
  label.textContent = `[${item.kind}] ${decodeURIComponent(new URL(item.url).pathname.split("/").pop() || item.url)} ${sizeText(item.size)}`;
  const button = document.createElement("button");
  button.textContent = "下载";
  button.addEventListener("click", async () => {
    button.disabled = true;
    const ok = await ext.runtime.sendMessage({ type: "send", url: item.url, referer: item.referer });
    button.textContent = ok ? "已发送" : "失败";
  });
  li.append(label, button);
  return li;
}

async function load() {
  const { enabled: on = true } = await ext.storage.local.get("enabled");
  enabled.checked = on;
  const [tab] = await ext.tabs.query({ active: true, currentWindow: true });
  const media = tab ? await ext.runtime.sendMessage({ type: "media", tabId: tab.id }) : [];
  list.replaceChildren(...media.map(row));
  empty.hidden = media.length > 0;
}

enabled.addEventListener("change", () => ext.storage.local.set({ enabled: enabled.checked }));
document.getElementById("options").addEventListener("click", (e) => {
  e.preventDefault();
  ext.runtime.openOptionsPage();
});
load();
