const ext = globalThis.browser || globalThis.chrome;
const FIELDS = globalThis.HXIDM.DEFAULTS;
const ALL_SITES = { origins: ["<all_urls>"] };
const status = document.getElementById("status");
const permission = document.getElementById("permission");

function read() {
  const out = {};
  for (const [key, def] of Object.entries(FIELDS)) {
    const el = document.getElementById(key);
    out[key] = typeof def === "boolean" ? el.checked : typeof def === "number" ? Math.max(0, Number(el.value) || 0) : el.value.trim();
  }
  return out;
}

async function load() {
  const saved = { ...FIELDS, ...(await ext.storage.local.get(Object.keys(FIELDS))) };
  for (const [key, value] of Object.entries(saved)) {
    const el = document.getElementById(key);
    if (typeof value === "boolean") el.checked = value;
    else el.value = value;
  }
  permission.hidden = await ext.permissions.contains(ALL_SITES).catch(() => true);
}

const NATIVE_TEXT = {
  ok: "可用, HX-IDM 正在运行",
  stopped: "已安装, HX-IDM 没在运行 (下次下载时会自动在后台启动)",
  missing: "未注册 (重新运行 packaging/install-appimage.sh)",
};

document.getElementById("grant").addEventListener("click", async () => {
  permission.hidden = await ext.permissions.request(ALL_SITES).catch(() => false);
});

document.getElementById("save").addEventListener("click", async () => {
  await ext.storage.local.set(read());
  status.textContent = "已保存";
});

document.getElementById("test").addEventListener("click", async () => {
  await ext.storage.local.set(read());
  status.textContent = "测试中…";
  const r = await ext.runtime.sendMessage({ type: "diagnose" });
  status.textContent = [
    `本地消息 (org.hx.idm): ${NATIVE_TEXT[r.native] || r.native}${r.native === "missing" && r.nativeError ? `\n  ${r.nativeError}` : ""}`,
    `REST API: ${r.rest.ok ? `可用 (${r.rest.info.name} ${r.rest.info.version})` : `不可用 ${r.rest.error}`}`,
    `访问所有网站: ${r.hostPermission ? "已授予" : "未授予"}`,
  ].join("\n");
});

load();
