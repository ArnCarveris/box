"use strict";

window.BoxLayout = {};

BoxLayout.appPicker = (app, key) => {
  const sel = document.getElementById("app-select");
  const hostInput = document.getElementById("app-host");
  sel.addEventListener("change", () => { if (sel.value) app.connect(sel.value); });
  hostInput.addEventListener("keydown", (e) => {
    e.stopPropagation();
    if (e.key === "Enter" && hostInput.value.trim()) {
      app.connect(flecs.normalizeHost(hostInput.value));
      hostInput.value = "";
      hostInput.blur();
      if (app.discovery) app.discovery.scan();
    }
  });
  return (hosts) => {
    const cur = app.host;
    const list = hosts.slice();
    if (cur && !list.some((h) => h.host === cur)) {
      list.push({ host: cur, name: undefined, port: cur.split(":")[1], gone: true });
    }
    const option = (value, text) => {
      const o = document.createElement("option");
      o.value = value;
      o.textContent = text;
      return o;
    };
    sel.textContent = "";
    if (!list.length) sel.appendChild(option("", "no apps found"));
    for (const h of list) {
      sel.appendChild(option(h.host, `${h.name || "flecs app"} :${h.port}${h.gone ? " (gone)" : ""}`));
    }
    sel.value = cur || "";
    if (!cur && hosts.length) {
      const saved = localStorage.getItem(key + ".host");
      const pick = hosts.find((h) => h.host === saved) || hosts[0];
      app.connect(pick.host);
      sel.value = pick.host;
    }
  };
};

BoxLayout.updateDot = (app, ready, missing) => {
  const dot = document.getElementById("conn-dot");
  dot.className = "dot " + (!app.conn ? "" : !app.connected ? "wait" : ready ? "ok" : "bad");
  dot.title = !app.conn ? "not connected" : !app.connected ? "connecting" : ready ? "connected" : missing;
};

BoxLayout.sideGrip = (key, onDone) => {
  const grip = document.getElementById("side-grip");
  const sideW = localStorage.getItem(key + ".side.w");
  if (sideW) document.body.style.setProperty("--side-w", sideW + "px");
  grip.addEventListener("pointerdown", (e) => {
    e.preventDefault();
    grip.setPointerCapture(e.pointerId);
    grip.classList.add("active");
    const startX = e.clientX, startW = document.getElementById("detail").offsetWidth;
    const move = (ev) => {
      const w = Math.max(280, Math.min(window.innerWidth * 0.7, startW + startX - ev.clientX));
      document.body.style.setProperty("--side-w", w + "px");
      localStorage.setItem(key + ".side.w", Math.round(w));
    };
    const up = () => {
      grip.classList.remove("active");
      grip.removeEventListener("pointermove", move);
      grip.removeEventListener("pointerup", up);
      if (onDone) onDone();
    };
    grip.addEventListener("pointermove", move);
    grip.addEventListener("pointerup", up);
  });
};
