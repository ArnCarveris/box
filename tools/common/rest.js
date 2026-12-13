"use strict";

window.BoxRest = (app, hooks) => {
  app.on = (fn) => app.listeners.push(fn);
  app.emit = (what, arg) => { for (const fn of app.listeners) fn(what, arg); };

  app.toast = (msg, err) => {
    const el = document.getElementById("toast");
    el.textContent = msg;
    el.className = "show" + (err ? " err" : "");
    clearTimeout(app.toastTimer);
    app.toastTimer = setTimeout(() => { el.className = ""; }, err ? 5000 : 2200);
  };

  app.clone = (v) => v === undefined ? v : JSON.parse(JSON.stringify(v));

  app.request = (method, path, params) => new Promise((resolve, reject) => {
    const conn = app.conn;
    if (!conn) { reject("no connection"); return; }
    conn._.request(conn, method, path, params || {},
      (msg) => resolve(msg),
      (msg) => {
        let text = msg;
        try { text = JSON.parse(msg).error || msg; } catch (e) { }
        reject(text);
      });
  });

  app.entityPath = (path) => app.conn._.escapePath(path);

  app.getComponent = (comp) => {
    if (!app.conn) return Promise.resolve(undefined);
    return app.request("GET", "component/" + app.entityPath(comp), { component: comp })
      .then((msg) => { try { return JSON.parse(msg); } catch (e) { return undefined; } },
        () => undefined);
  };

  const flush = (w) => {
    if (w.inflight || !Object.keys(w.value).length) return;
    const v = w.value;
    w.value = {};
    w.inflight = true;
    const epoch = app.epoch;
    app.request("PUT", "component/" + app.entityPath(w.path), {
      component: w.comp,
      value: encodeURIComponent(JSON.stringify(v))
    }).then(() => {
      w.inflight = false;
      w.t = performance.now();
      if (epoch === app.epoch) flush(w);
    }, (err) => {
      w.inflight = false;
      app.toast(`set ${hooks.short(w.comp)} on ${w.path} failed:\n${err}`, true);
      if (epoch === app.epoch) flush(w);
    });
  };

  app.write = (path, comp, partial) => {
    if (!app.conn || !path) return;
    const key = path + "|" + comp;
    let w = app.pending[key];
    if (!w) w = app.pending[key] = { path, comp, value: {}, recent: {}, inflight: false, t: 0 };
    Object.assign(w.value, app.clone(partial));
    Object.assign(w.recent, app.clone(partial));
    w.t = performance.now();
    hooks.apply(path, comp, partial);
    flush(w);
  };

  app.overlayPending = () => {
    const now = performance.now();
    for (const key in app.pending) {
      const w = app.pending[key];
      if (!w.inflight && now - w.t > 700 && !Object.keys(w.value).length) {
        delete app.pending[key];
        continue;
      }
      hooks.apply(w.path, w.comp, w.recent);
    }
  };

  app.isPending = (path, comp) => {
    const w = app.pending[path + "|" + comp];
    return !!w && (w.inflight || performance.now() - w.t < 700);
  };

  app.add = (path, comp, value) => app.request("PUT", "component/" + app.entityPath(path),
    value === undefined ? { component: comp }
      : { component: comp, value: encodeURIComponent(JSON.stringify(value)) });
  app.removeComp = (path, comp) =>
    app.request("DELETE", "component/" + app.entityPath(path), { component: comp });
  app.create = (path) => app.request("PUT", "entity/" + app.entityPath(path), {});
  app.del = (path) => app.request("DELETE", "entity/" + app.entityPath(path), {});

  return app;
};
