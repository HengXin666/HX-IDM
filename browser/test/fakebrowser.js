// A fake WebExtension API for the background tests: records calls, scripted native host / cookies / storage.
"use strict";

function event() {
  const fns = [];
  return {
    fns,
    addListener: (fn) => fns.push(fn),
    fire: (...args) => fns.map((fn) => fn(...args)),
  };
}

// opts: { firefox, native: (msg) => reply | throws, cookies: {storeId|"default": {host: [cookie]}}, storage, pauseFails,
//         resumeFails, links: [url] }
function fakeBrowser(opts = {}) {
  const calls = [];
  const log = (name, ...args) => calls.push({ name, args });
  const local = { ...(opts.storage || {}) };
  const session = {};
  const menus = [];
  const api = {
    calls,
    menus,
    runtime: {
      id: "hx-idm@hengxin666",
      onInstalled: event(),
      onStartup: event(),
      onMessage: event(),
      async sendNativeMessage(host, msg) {
        log("native", host, msg);
        if (!opts.native) throw new Error("No such native application org.hx.idm");
        return opts.native(msg);
      },
    },
    storage: {
      local: {
        async get(keys) {
          return Object.fromEntries(keys.filter((k) => k in local).map((k) => [k, local[k]]));
        },
        async set(o) {
          Object.assign(local, o);
        },
      },
      session: {
        async get(key) {
          return key in session ? { [key]: session[key] } : {};
        },
        async set(o) {
          Object.assign(session, o);
        },
        async remove(key) {
          delete session[key];
        },
      },
    },
    cookies: {
      async getAll(query) {
        log("cookies", query);
        const store = (opts.cookies || {})[query.storeId || "default"] || {};
        return store[new URL(query.url).hostname] || [];
      },
    },
    downloads: {
      onCreated: event(),
      async pause(id) {
        log("pause", id);
        if (opts.pauseFails) throw new Error("cannot pause");
      },
      async resume(id) {
        log("resume", id);
        if (opts.resumeFails) throw new Error("cannot resume");
      },
      async cancel(id) {
        log("cancel", id);
      },
      async erase(q) {
        log("erase", q);
      },
      async search(q) {
        log("search", q);
        return [{ id: q.id, state: opts.state || "in_progress" }];
      },
      async download(o) {
        log("download", o);
        return 99;
      },
    },
    contextMenus: {
      onClicked: event(),
      removeAll(cb) {
        menus.length = 0;
        cb();
      },
      create(o) {
        menus.push(o);
      },
    },
    scripting: {
      async executeScript(o) {
        log("executeScript", o.target);
        return [{ result: opts.links || [] }];
      },
    },
    permissions: { contains: async () => true },
    action: { setBadgeText: () => {} },
    tabs: { onRemoved: event() },
    webRequest: { onHeadersReceived: event() },
    i18n: { getMessage: () => "" },
  };
  if (opts.firefox !== false) api.runtime.getBrowserInfo = async () => ({ name: "Firefox", version: "162.0.1" });
  else api.downloads.onDeterminingFilename = event();
  api.named = (name) => calls.filter((c) => c.name === name);
  api.message = (msg, sender = {}) =>
    new Promise((resolve) => {
      const async = api.runtime.onMessage.fns[0](msg, sender, resolve);
      if (!async) resolve(undefined);
    });
  return api;
}

module.exports = { fakeBrowser };
