"use strict";

window.BoxGraph = (G, opts) => {
  const W = opts.nodeW, PAD = opts.pad;
  G.zoom = parseFloat(localStorage.getItem(opts.zoomKey) || "1");

  G.loadPos = () => JSON.parse(localStorage.getItem(G.posKey()) || "{}");

  G.savePos = (pos) => {
    if (Object.keys(pos).length) localStorage.setItem(G.posKey(), JSON.stringify(pos));
    else localStorage.removeItem(G.posKey());
  };

  G.bounds = () => {
    let w = 0, h = 0;
    for (const n of G.cur.nodes.values()) {
      w = Math.max(w, n.x + W + PAD);
      h = Math.max(h, n.y + n.h + PAD);
    }
    return { w: Math.max(w, opts.minW || 0), h: Math.max(h, opts.minH || 0) };
  };

  G.resize = () => {
    G.size = G.bounds();
    const canvas = document.querySelector(".graph-canvas");
    const svg = document.querySelector(".gedges");
    if (!canvas || !svg) return;
    canvas.style.width = G.size.w + "px";
    canvas.style.height = G.size.h + "px";
    svg.setAttribute("width", G.size.w);
    svg.setAttribute("height", G.size.h);
    G.setZoom(G.zoom);
  };

  G.autoArrange = () => {
    G.savePos({});
    opts.render();
  };

  G.setZoom = (z, keep) => {
    const scroller = document.querySelector(".graph");
    const old = G.zoom;
    G.zoom = Math.max(opts.minZoom, Math.min(2, z));
    localStorage.setItem(opts.zoomKey, G.zoom);
    const sizer = document.querySelector(".graph-sizer");
    const canvas = document.querySelector(".graph-canvas");
    if (!sizer || !canvas) return;
    sizer.style.width = G.size.w * G.zoom + "px";
    sizer.style.height = G.size.h * G.zoom + "px";
    canvas.style.transform = `scale(${G.zoom})`;
    if (keep && scroller) {
      const k = G.zoom / old;
      scroller.scrollLeft = (scroller.scrollLeft + keep.x) * k - keep.x;
      scroller.scrollTop = (scroller.scrollTop + keep.y) * k - keep.y;
    }
    if (opts.onZoom) opts.onZoom();
  };

  G.fit = () => {
    const scroller = document.querySelector(".graph");
    if (!scroller || !G.size) return;
    const vis = opts.visible ? opts.visible() : null;
    const list = [...G.cur.nodes.values()].filter((n) => !vis || vis.has(n.id));
    if (!list.length) return;
    const x0 = Math.min(...list.map((n) => n.x)) - PAD, y0 = Math.min(...list.map((n) => n.y)) - PAD;
    const x1 = Math.max(...list.map((n) => n.x + W)) + PAD;
    const y1 = Math.max(...list.map((n) => n.y + n.h)) + PAD;
    G.setZoom(Math.min(1, (scroller.clientWidth - 10) / (x1 - x0),
      (scroller.clientHeight - 10) / (y1 - y0)));
    scroller.scrollLeft = x0 * G.zoom;
    scroller.scrollTop = y0 * G.zoom;
  };

  G.applyPicked = () => {
    for (const id of [...G.picked]) if (!G.cur.nodes.has(id)) G.picked.delete(id);
    document.querySelectorAll(opts.nodeSel).forEach((el) =>
      el.classList.toggle("picked", G.picked.has(el.dataset.id)));
  };

  const settle = () => {
    opts.app.dragging--;
    G.justDragged = true;
    setTimeout(() => { G.justDragged = false; }, 0);
  };

  G.drag = (n, el, ev) => {
    if (ev.button !== 0 || (opts.dragIgnore && ev.target.closest(opts.dragIgnore))) return;
    const sx = ev.clientX, sy = ev.clientY;
    const group = (G.picked.has(n.id) ? [...G.picked] : [n.id]).map((id) => G.cur.nodes.get(id))
      .map((g) => ({
        n: g, x: g.x, y: g.y,
        el: document.querySelector(`${opts.nodeSel}[data-id="${CSS.escape(g.id)}"]`)
      }))
      .filter((g) => g.el);
    const minDx = -Math.min(...group.map((g) => g.x)), minDy = -Math.min(...group.map((g) => g.y));
    let moving = false;
    const move = (e) => {
      const dx = (e.clientX - sx) / G.zoom, dy = (e.clientY - sy) / G.zoom;
      if (!moving) {
        if (Math.abs(dx) + Math.abs(dy) < 4) return;
        moving = true;
        opts.app.dragging++;
        el.setPointerCapture(e.pointerId);
        for (const g of group) g.el.classList.add("dragging");
      }
      const ox = Math.round(Math.max(minDx, dx)), oy = Math.round(Math.max(minDy, dy));
      for (const g of group) {
        g.n.x = g.x + ox;
        g.n.y = g.y + oy;
        g.el.style.left = g.n.x + "px";
        g.el.style.top = g.n.y + "px";
      }
      G.drawEdges();
      G.resize();
    };
    const up = () => {
      el.removeEventListener("pointermove", move);
      el.removeEventListener("pointerup", up);
      el.removeEventListener("pointercancel", up);
      if (!moving) return;
      for (const g of group) g.el.classList.remove("dragging");
      settle();
      const pos = G.loadPos();
      for (const g of group) pos[g.n.id] = [g.n.x, g.n.y];
      G.savePos(pos);
      if (opts.onDragged) opts.onDragged();
    };
    el.addEventListener("pointermove", move);
    el.addEventListener("pointerup", up);
    el.addEventListener("pointercancel", up);
  };

  G.marquee = (scroller, canvas, ev) => {
    if (ev.button !== 0 || ev.target.closest(opts.marqueeIgnore)) return;
    const sr = scroller.getBoundingClientRect();
    if (ev.clientX - sr.left >= scroller.clientWidth || ev.clientY - sr.top >= scroller.clientHeight) {
      return;
    }
    const toCanvas = (e) => {
      const r = canvas.getBoundingClientRect();
      return { x: (e.clientX - r.left) / G.zoom, y: (e.clientY - r.top) / G.zoom };
    };
    const a = toCanvas(ev);
    const base = ev.shiftKey || ev.metaKey || ev.ctrlKey ? new Set(G.picked) : new Set();
    let box = null;
    const move = (e) => {
      if (!box) {
        if (Math.abs(e.clientX - ev.clientX) + Math.abs(e.clientY - ev.clientY) < 4) return;
        box = document.createElement("div");
        box.className = "gmarquee";
        canvas.appendChild(box);
        scroller.setPointerCapture(e.pointerId);
        opts.app.dragging++;
      }
      const b = toCanvas(e);
      const x0 = Math.min(a.x, b.x), y0 = Math.min(a.y, b.y);
      const x1 = Math.max(a.x, b.x), y1 = Math.max(a.y, b.y);
      Object.assign(box.style,
        { left: x0 + "px", top: y0 + "px", width: x1 - x0 + "px", height: y1 - y0 + "px" });
      G.picked = new Set(base);
      const vis = opts.visible ? opts.visible() : null;
      for (const n of G.cur.nodes.values()) {
        if ((vis && !vis.has(n.id)) || (opts.pickable && !opts.pickable(n))) continue;
        if (n.x < x1 && n.x + W > x0 && n.y < y1 && n.y + n.h > y0) G.picked.add(n.id);
      }
      G.applyPicked();
    };
    const up = () => {
      scroller.removeEventListener("pointermove", move);
      scroller.removeEventListener("pointerup", up);
      scroller.removeEventListener("pointercancel", up);
      if (!box) return;
      box.remove();
      settle();
    };
    scroller.addEventListener("pointermove", move);
    scroller.addEventListener("pointerup", up);
    scroller.addEventListener("pointercancel", up);
  };

  return G;
};
