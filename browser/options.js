const FIELDS = { enabled: true, preferNative: true, apiUrl: "http://127.0.0.1:17800", token: "", minSizeKb: 0 };
const status = document.getElementById("status");

function read() {
  const out = {};
  for (const [key, def] of Object.entries(FIELDS)) {
    const el = document.getElementById(key);
    out[key] = typeof def === "boolean" ? el.checked : typeof def === "number" ? Number(el.value) || 0 : el.value.trim();
  }
  return out;
}

async function load() {
  const saved = { ...FIELDS, ...(await chrome.storage.local.get(Object.keys(FIELDS))) };
  for (const [key, value] of Object.entries(saved)) {
    const el = document.getElementById(key);
    if (typeof value === "boolean") el.checked = value;
    else el.value = value;
  }
}

document.getElementById("save").addEventListener("click", async () => {
  await chrome.storage.local.set(read());
  status.textContent = "已保存";
});

document.getElementById("test").addEventListener("click", async () => {
  await chrome.storage.local.set(read());
  status.textContent = "测试中…";
  const r = await chrome.runtime.sendMessage({ type: "diagnose" });
  status.textContent = [
    `本地消息 (org.hx.idm): ${r.native ? "可用" : "不可用"}`,
    `REST API: ${r.rest.ok ? `可用 (${r.rest.info.name} ${r.rest.info.version})` : `不可用 ${r.rest.error}`}`,
  ].join("\n");
});

load();
