/* Страница «Управление»: элементы из layout.json по вкладкам, значения, команды, графики.
   Только открытые команды платы (/|, /params|, /charts|, /control|): вход не нужен */
"use strict";
(function () {
const { $, h, ico, note, req, pj, S } = IOT;
const NS = "http://www.w3.org/2000/svg";
function sv(t, a, txt) { const e = document.createElementNS(NS, t); for (const k in a || {}) e.setAttribute(k, a[k]); if (txt != null) e.textContent = txt; return e; }
const num = (v, d) => { if (v == null || String(v).trim() === "") return d; const n = Number(v); return isFinite(n) ? n : d; };
const r2 = n => Math.round(n * 100) / 100;
const last = t => String(t || "").slice(String(t || "").lastIndexOf("/") + 1);
const isNan = v => /^\s*[-+]?(nan|inf)/i.test(String(v));
const none = v => v == null || String(v).trim() === "";
const two = n => (n < 10 ? "0" : "") + n;
const DAYHINT = "День меняется на самой плате: этот график покажет выбранный день везде, где он открыт (и на «Панели»)";

let el, lay = null, layRaw = "", tiles = [], byId = {}, loading = 0, ro = null, chLoad = false, chT = 0, err = "";
const CH = {};  // данные графиков: id -> {m: Map(x -> [y1, y2, y3]), date, want}

/* ---------- отправка команд: по одной на элемент, последнее значение не теряется ---------- */
const busy = {}, next = {};
function queue(id, v) {
  if (busy[id]) {
    if (next[id]) { next[id].v = v; return next[id].p; }
    const n = next[id] = { v };
    n.p = new Promise((a, b) => { n.a = a; n.b = b; });
    return n.p;
  }
  busy[id] = 1;
  const done = () => { busy[id] = 0; const n = next[id]; if (n) { next[id] = null; queue(id, n.v).then(n.a, n.b); } };
  return req("/control|" + id + "/" + v).then(r => { done(); return r; }, e => { done(); throw e; });
}
/* Команда: элемент ждёт ответа платы (status), через 5 с без ответа - предупреждение */
function send(o, v, id) {
  id = id || o.id;
  if (!IOT.isOpen()) { note("Нет связи с платой, команда не отправлена", "er", 4000); return false; }
  const seq = o.seq = (o.seq || 0) + 1;
  o.pid = id; o.pend = 1; clearTimeout(o.pt);
  o.e.classList.remove("unk"); o.e.classList.add("pend"); o.why.hidden = true;
  queue(id, String(v)).then(() => {
    if (o.seq === seq && o.pend) o.pt = setTimeout(() => { if (o.seq === seq && o.pend) fail(o, "Плата не подтвердила команду"); }, 5000);
  }, e => { if (o.seq === seq && o.pend) fail(o, e.message); });
  return true;
}
function fail(o, t) {
  o.pend = 0;
  o.e.classList.remove("pend"); o.e.classList.add("unk");
  o.why.textContent = t; o.why.hidden = false;
  o.u(S.val[o.pid], o.pid, 1);  // показать то, что плата сообщила последним
}
function confirm(o) { o.pend = 0; clearTimeout(o.pt); o.e.classList.remove("pend", "unk"); o.why.hidden = true; }

/* ---------- виды элементов ---------- */
function kind(w) {
  switch (w.widget) {
    case "toggle": case "range": case "select": case "chart": case "btn": case "input": case "fillgauge": return w.widget;
    case "progress-line": return "line";
    case "progress-round": return "round";
    default: return w.view == "led" ? (w.mode == "gradient" ? "grad" : "led") : "value";
  }
}
function part(w, v) { const a = num(w.min, 0), z = num(w.max, 100); v = num(v, null); return v == null || z == a ? 0 : Math.max(0, Math.min(1, (v - a) / (z - a))); }
function mix(a, z, k) {
  const f = c => { const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(c || ""); return m ? m.slice(1).map(x => parseInt(x, 16)) : null; };
  const p = f(a), q = f(z);
  return p && q ? "rgb(" + p.map((x, i) => Math.round(x + (q[i] - x) * k)).join(",") + ")" : k < .5 ? a : z;
}
/* Значение с единицей; nan и пусто - прочерк с пояснением */
function val(e, x, unit, o) {
  e.textContent = "";
  const bad = isNan(x), no = none(x);
  e.append(bad || no ? "—" : String(x));
  if (!bad && !no && unit) e.append(h("small", { text: unit }));
  if (o) {
    o.na.hidden = !(bad || no);
    o.na.textContent = bad ? "нет данных от датчика" : "значения пока нет";
    o.e.title = bad ? "Плата прислала nan: датчик не отвечает или значение не определено" : "";
    if (o.prev !== undefined && o.prev !== x) { o.e.classList.remove("fl"); void o.e.offsetWidth; o.e.classList.add("fl"); }
    o.prev = x;
  }
}
/* Цвет по уровням (как в шаблонах anydataTmp/anydataWt) или просто цвет: полоса слева */
function lvl(o, w, x) {
  let c = typeof w.color == "string" ? w.color : "";
  if (Array.isArray(w.color)) {
    const n = num(x, null);
    if (n != null) w.color.forEach(l => { if (l && n >= num(l.level, Infinity)) c = l.value || ""; });
  }
  o.e.classList.toggle("lc", !!c);
  o.e.style.setProperty("--lc", c || "transparent");
}
function valTile(o, w) { o.v = h("div.tv"); o.na = h("span.na", { hidden: true }); o.e.append(o.v, o.na); }

const MAKE = {
  value(o, w) { valTile(o, w); o.u = x => { val(o.v, x, w.after, o); lvl(o, w, x); }; },
  led(o, w) {
    const d = h("span.led"), t = h("span");
    o.e.append(h("div.tr", null, d, t));
    o.u = x => {
      const n = num(x, null), c = n == null ? "" : n ? (w.colorOn || "var(--ok)") : (w.colorOff || "");
      d.style.background = c; d.style.setProperty("--lg", c || "transparent"); d.classList.toggle("on", !!n);
      t.textContent = n == null ? (isNan(x) ? "нет данных" : "—") : n ? "включено" : "выключено";
    };
  },
  grad(o, w) {
    valTile(o, w);
    const d = h("span.led.on");
    const r = h("div.tr", null, d);
    o.v.before(r);
    r.append(o.v);
    o.u = x => { val(o.v, x, w.after, o); const c = num(x, null) == null ? "" : mix(w.colorMin || "#3366ff", w.colorMax || "#ff0000", part(w, x)); d.style.background = c; d.style.setProperty("--lg", c || "transparent"); };
  },
  line(o, w) {
    valTile(o, w);
    const b = h("i");
    if (typeof w.color == "string") b.style.background = w.color;
    o.e.append(h("div.pb", null, b));
    o.u = x => { val(o.v, x, w.after, o); b.style.width = part(w, x) * 100 + "%"; };
  },
  round(o, w) {
    const semi = String(w.semicircle) == "1" || w.semicircle === true;
    const a = { fill: "none", "stroke-width": 9, pathLength: 100, "stroke-linecap": "round",
      d: semi ? "M8 52A42 42 0 0 1 92 52" : "M50 8A42 42 0 1 1 49.99 8" };
    const s = sv("svg", { viewBox: semi ? "0 0 100 58" : "0 0 100 100", class: "gs" }), g = sv("path", a), f = sv("path", a),
      t = sv("text", { x: 50, y: semi ? 50 : 57, "text-anchor": "middle", "font-size": semi ? 15 : 17, "font-weight": 700 });
    g.style.stroke = "var(--ln)"; f.style.stroke = typeof w.color == "string" ? w.color : "var(--ac)"; t.style.fill = "var(--tx)";
    s.append(g, f, t);
    o.na = h("span.na", { hidden: true });
    o.e.append(s, o.na);
    o.u = x => { const p = part(w, x) * 100; f.setAttribute("stroke-dasharray", p + " 200"); f.style.visibility = p ? "" : "hidden"; t.textContent = isNan(x) || none(x) ? "—" : x + (w.after ? " " + w.after : ""); val(h("i"), x, "", o); };
  },
  fillgauge(o, w) {
    const id = "fg" + Math.random().toString(36).slice(2, 8), c = w.waveColor || w.circleColor || "var(--ac)";
    const s = sv("svg", { viewBox: "0 0 100 100", class: "gs" }), cp = sv("clipPath", { id }), r = sv("rect", { x: 0, y: 0, width: 100, height: 100 }), g = sv("g", { "clip-path": "url(#" + id + ")" }),
      b = sv("circle", { cx: 50, cy: 50, r: 45, fill: "none", "stroke-width": 3 }), t = sv("text", { x: 50, y: 57, "text-anchor": "middle", "font-size": 17, "font-weight": 700 });
    cp.append(sv("circle", { cx: 50, cy: 50, r: 40 }));
    r.style.fill = c; r.style.opacity = .45; r.style.transition = "transform .4s"; b.style.stroke = w.circleColor || c; t.style.fill = "var(--tx)";
    g.append(r);
    s.append(cp, g, b, t);
    o.na = h("span.na", { hidden: true });
    o.e.append(s, o.na);
    o.u = x => { r.style.transform = "translateY(" + (10 + (1 - part(w, x)) * 80) + "px)"; t.textContent = isNan(x) || none(x) ? "—" : x + (w.after ? " " + w.after : ""); val(h("i"), x, "", o); };
  },
  toggle(o, w) {
    const b = h("button.sw", { type: "button", role: "switch", "aria-label": w.descr || o.id }), t = h("span");
    let on = false;
    const set = v => { on = v; b.setAttribute("aria-checked", v); t.textContent = v ? "Включено" : "Выключено"; };
    b.onclick = () => { if (send(o, on ? "0" : "1")) set(!on); };
    o.e.append(h("div.tr", null, b, t));
    o.ctl = [b];
    o.u = (x, id, force) => { if (!o.pend || force) set(num(x, 0) != 0); };
  },
  btn(o, w) {
    const on = String(none(w.send) ? "1" : w.send), off = String(w.release == null ? "" : w.release), hold = off !== "";
    const b = h("button.btn.wb", { type: "button", text: w.descr || o.id, title: hold ? "Действует, пока кнопка нажата" : "" });
    o.lb.hidden = true;
    o.e.append(b);
    o.ctl = [b];
    let down = false, cur = "";
    const lit = () => b.classList.toggle("on", down || cur === on);
    o.u = x => { cur = String(x); lit(); };
    if (!hold) { b.onclick = () => send(o, on); return; }
    const press = () => { if (!down && send(o, on)) { down = true; lit(); } };
    const free = () => { if (down) { down = false; cur = ""; send(o, off); lit(); } };
    const hid = () => { if (document.hidden) free(); };
    b.onpointerdown = e => { if (e.button) return; try { b.setPointerCapture(e.pointerId); } catch (x) {} press(); };
    ["pointerup", "pointercancel", "lostpointercapture", "blur", "keyup"].forEach(n => b.addEventListener(n, free));
    b.oncontextmenu = e => e.preventDefault();
    b.onkeydown = e => { if (e.key == " " || e.key == "Enter") { e.preventDefault(); press(); } };
    window.addEventListener("blur", free);
    document.addEventListener("visibilitychange", hid);
    o.r = () => { free(); window.removeEventListener("blur", free); document.removeEventListener("visibilitychange", hid); };
  },
  select(o, w) {
    let op = w.options || [];
    if (typeof op == "string") op = op.split(",").map(s => s.trim());
    const f = h("select.in", { "aria-label": w.descr || o.id }, op.map((t, i) => h("option", { value: i, text: String(t) })));
    f.onchange = () => send(o, f.value);
    o.e.append(f);
    o.ctl = [f];
    o.u = (x, id, force) => {
      if (o.pend && !force) return;
      let i = num(x, -1);
      if (i < 0 || i >= op.length || i % 1) i = op.map(String).indexOf(String(x));
      f.selectedIndex = i;
    };
  },
  range(o, w) {
    const k = num(w.k, 1) || 1, a = num(w.min, 0), z = num(w.max, 100), v = h("span.rv");
    const f = h("input.rg", { type: "range", "aria-label": w.descr || o.id, min: a / k, max: z / k,
      step: num(w.step, 0) ? num(w.step, 0) / k : (z - a) / k > 20 ? 1 : "any" });
    let drag = false, t = 0, sent = null;
    const show = x => { v.textContent = none(x) || isNan(x) ? "—" : (k == 1 ? r2(num(x, 0)) : Math.round(num(x, 0) * k)) + (w.after ? " " + w.after : ""); };
    const go = () => { if (f.value !== sent) { sent = f.value; send(o, f.value); } };
    f.oninput = () => { drag = true; show(f.value); clearTimeout(t); t = setTimeout(go, num(w.debounce, 500)); };
    f.onchange = () => { clearTimeout(t); drag = false; go(); };
    o.th.append(v);
    o.e.append(f);
    o.ctl = [f];
    o.r = () => clearTimeout(t);
    o.u = (x, id, force) => { if (force || (!drag && !o.pend)) { sent = null; if (!none(x) && !isNan(x)) f.value = num(x, a / k); show(x); } };
  },
  input(o, w) {
    const ty = ["number", "text", "date", "time"].includes(w.type) ? w.type : "text";
    const f = h("input.in", { type: ty, "aria-label": w.descr || o.id, step: ty == "number" ? w.step || "any" : null, enterkeyhint: "send" });
    const to = x => { x = String(x == null ? "" : x); if (ty == "date") { const m = /^(\d{1,2})\.(\d{1,2})\.(\d{4})$/.exec(x); return m ? m[3] + "-" + two(+m[2]) + "-" + two(+m[1]) : ""; }
      if (ty == "time") { const m = /^(\d{1,2}):(\d\d)/.exec(x); return m ? two(+m[1]) + ":" + m[2] : ""; } return isNan(x) ? "" : x; };
    f.onchange = () => {
      let v = f.value;
      if (v === "") { o.u(S.val[o.id], o.id, 1); if (ty != "number") note("Пустое значение не отправлено: плата записала бы 0", "", 4000); return; }
      if (ty == "date") v = v.split("-").reverse().join(".");
      send(o, v);
    };
    f.onkeydown = e => { if (e.key == "Enter") f.blur(); if (e.key == "Escape") { o.u(S.val[o.id], o.id, 1); f.blur(); } };
    o.e.append(f);
    o.ctl = [f];
    o.u = (x, id, force) => { if (force || document.activeElement !== f) f.value = to(x); };
  },
  chart(o, w) {
    o.e.classList.add("wide");
    const did = o.id + "-date", c = cd(o.id);
    o.cv = h("span.rv");
    o.di = h("input.in.dt", { type: "date", "aria-label": "День графика", title: DAYHINT });
    o.td = h("button.btn.lnk", { type: "button", text: "Сегодня", hidden: true, title: DAYHINT, onclick: () => pick(o, today()) });
    o.di.onchange = () => { if (o.di.value) pick(o, o.di.value.split("-").reverse().join(".")); };
    o.th.append(o.cv, o.di, o.td);
    o.svg = sv("svg", { role: "img", "aria-label": "График: " + (w.descr || o.id) });
    o.tip = h("div.ctip", { hidden: true });
    o.ce = h("div.ce");
    o.cb = h("div.cb", null, o.svg, o.ce, o.tip);
    o.hg = Array.isArray(w.series) && w.series.length > 1 ? Math.min(3, w.series.length) * 120 + 20 + "px" : "";
    o.hi = h("p.hint", { hidden: true });
    o.e.append(o.cb, o.hi);
    o.ctl = [o.di, o.td];
    o.svg.onpointermove = e => hover(o, e);
    o.svg.onpointerleave = () => { o.tip.hidden = true; if (o.cross) o.cross.style.display = "none"; };
    if (ro) ro.observe(o.cb);
    o.u = (x, id, force) => {
      if (id !== did) return;
      if (force && c.want) { c.want = ""; chartsSoon(); }  // день не сменился: вернуть прежний график
      if (c.want && x === c.want) c.want = "";
      c.date = x;
      dayShow(o);
    };
    o.ids = [did];
  }
};

/* ---------- графики ---------- */
function cd(id) { return CH[id] || (CH[id] = { m: new Map() }); }
function today() {
  const m = /^(\d\d)\.(\d\d)\.(\d\d)\b/.exec(S.err.timenow || "");  // дата платы, если известна
  if (m) return m[1] + "." + m[2] + ".20" + m[3];
  const d = new Date();
  return two(d.getDate()) + "." + two(d.getMonth() + 1) + "." + d.getFullYear();
}
const iso = d => { const m = /^(\d\d)\.(\d\d)\.(\d{4})$/.exec(d || ""); return m ? m[3] + "-" + m[2] + "-" + m[1] : ""; };
function dayShow(o) {
  const c = cd(o.id), d = c.want || c.date || "", t = today();
  o.di.value = iso(d);
  o.di.max = iso(t);
  o.di.disabled = !IOT.isOpen();
  o.di.hidden = !d;
  o.di.title = d ? DAYHINT : "Время на плате ещё не получено: график начнётся после этого";
  o.td.hidden = !d || d == t;
  o.hi.hidden = !d || d == t;
  o.hi.textContent = "Показан " + d + ". Новые точки приходят, только когда выбран сегодняшний день. " + DAYHINT + ".";
}
/* Выбор дня: /control|<id>-date/дд.мм.гггг. Плата пришлёт историю этого дня (charta) всем */
function pick(o, d) {
  const c = cd(o.id);
  if (!send(o, d, o.id + "-date")) return;
  c.want = d;
  c.m.clear();
  dayShow(o);
  redraw(o.id);
}
/* Точки {"x":..,"y1":..} разбираются без JSON.parse: в chartb значения бывают без кавычек (07.5, nan) */
function pts(s) {
  const r = [], re = /\{([^{}]*)\}/g;
  let m;
  while ((m = re.exec(s))) {
    const p = {};
    m[1].replace(/"(\w+)"\s*:\s*("?)([^,"}]*)\2/g, (_, k, q, v) => { p[k] = v; });
    const x = num(p.x, 0);
    if (!x) continue;
    const y = [];
    for (let i = 1; i <= 3 && ("y" + i) in p; i++) y.push(num(p["y" + i], NaN));
    if (y.some(isFinite)) r.push([x, y]);
  }
  return r;
}
function addPts(id, a) {
  if (!a.length) return;
  const c = cd(id);
  a.forEach(p => c.m.set(p[0], p[1]));  // повтор точки с тем же x (ручная точка приходит дважды) заменяет прежнюю
  if (c.m.size > 20000) [...c.m.keys()].sort((x, y) => x - y).slice(0, c.m.size - 20000).forEach(k => c.m.delete(k));
  redraw(id);
}
function onCharta(m) { const t = (pj(m.meta) || {}).topic; if (t) addPts(last(t), pts(m.body)); }
function onChartb(m) {
  const t = /"topic"\s*:\s*"([^"]*)"/.exec(m.body);
  if (!t) return;
  const id = last(t[1]);
  if (/"status"\s*:\s*\[\s*\]/.test(m.body)) { cd(id).m.clear(); redraw(id); }  // за выбранный день данных нет
  else addPts(id, pts(m.body));
}
function redraw(id) {
  (byId[id] || []).forEach(o => {
    if (o.k != "chart" || o.rq) return;
    o.rq = requestAnimationFrame(() => { o.rq = 0; if (o.cb.isConnected) draw(o); });
  });
}
function nice(a, z, n) {
  let s = (z - a) / n || 1;
  const p = Math.pow(10, Math.floor(Math.log10(s))), q = s / p;
  s = (q <= 1 ? 1 : q <= 2 ? 2 : q <= 5 ? 5 : 10) * p;
  const r = [];
  for (let v = Math.ceil(a / s - 1e-9) * s; v <= z + s * 1e-9; v += s) r.push(Number(v.toPrecision(10)));
  return r;
}
const hm = d => two(d.getHours()) + ":" + two(d.getMinutes()), dm = d => two(d.getDate()) + "." + two(d.getMonth() + 1);
const STEPS = [60, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400, 172800, 604800];

function draw(o) {
  const c = cd(o.id), w = o.w, s = o.svg, W = o.cb.clientWidth, H = o.cb.clientHeight;
  s.textContent = ""; o.pts = null; o.cross = null; o.tip.hidden = true;
  s.setAttribute("viewBox", "0 0 " + W + " " + H);
  const p = [...c.m].sort((a, b) => a[0] - b[0]);
  const unit = w.after || "", names = Array.isArray(w.series) ? w.series : [];
  o.cv.textContent = "";
  o.cb.style.height = p.length ? o.hg : "110px";
  if (!p.length) {
    o.ce.hidden = false;
    o.ce.textContent = chLoad ? "Загрузка…" : !c.date && !c.want ? "Время на плате ещё не получено" : "Нет данных за этот день";
    return;
  }
  o.ce.hidden = true;
  if (o.cb.clientHeight != H) return redraw(o.id);  // высота поменялась: рисовать по новой
  if (W < 60 || H < 40) return;
  let n = 1;
  p.slice(-50).forEach(q => { n = Math.max(n, q[1].length); });
  const bar = w.type == "bar", L = 44, R = 8, B = 20, T = 4, x0 = p[0][0], x1 = p[p.length - 1][0];
  const bw = bar ? Math.max(2, Math.min(26, (W - L - R) / p.length * .7)) : 0, pad = bar ? bw / 2 + 2 : 2;
  const X = x => p.length < 2 ? (L + W - R) / 2 : L + pad + (x - x0) / (x1 - x0) * (W - L - R - 2 * pad);
  const ph = (H - B - T) / n;
  if (n == 1) o.cv.textContent = isFinite(p[p.length - 1][1][0]) ? r2(p[p.length - 1][1][0]) + (unit ? " " + unit : "") : "";
  /* разрыв линии там, где точек долго не было */
  const ds = [];
  for (let i = Math.max(1, p.length - 300); i < p.length; i++) ds.push(p[i][0] - p[i - 1][0]);
  ds.sort((a, b) => a - b);
  const gap = Math.max(900, (ds[ds.length >> 1] || 0) * 6);
  o.Y = [];
  for (let k = 0; k < n; k++) {
    const ys = p.map(q => q[1][k]).filter(isFinite), col = "var(--c" + (k + 1) + ")";
    const top = T + ph * k + (n > 1 ? 18 : 6), bot = T + ph * (k + 1) - 6;
    if (!ys.length) { o.Y.push(null); continue; }
    let lo = Math.min(...ys), hi = Math.max(...ys);
    if (bar) { lo = Math.min(0, lo); hi = Math.max(0, hi); }
    if (lo == hi) { lo -= 1; hi += 1; } else if (!bar) { const g = (hi - lo) * .08; lo -= g; hi += g; }
    const Y = y => bot - (y - lo) / (hi - lo) * (bot - top);
    o.Y.push(Y);
    nice(lo, hi, Math.max(2, Math.floor((bot - top) / 38))).forEach(t => {
      const y = Y(t);
      if (y < top - 1 || y > bot + 1) return;
      s.append(sv("line", { x1: L, x2: W - R, y1: y, y2: y, class: "gl" }), sv("text", { x: L - 6, y: y + 4, "text-anchor": "end" }, String(t)));
    });
    if (n > 1) {
      const lv = ys[ys.length - 1];
      s.append(sv("rect", { x: L + 2, y: top - 16, width: 10, height: 3, rx: 1.5, style: "fill:" + col }),
        sv("text", { x: L + 17, y: top - 11, class: "lg" }, (names[k] || "Ряд " + (k + 1)) + ": " + r2(lv)));
    }
    if (bar) {
      const z = Y(0);
      p.forEach(q => { const y = q[1][k]; if (isFinite(y)) s.append(sv("rect", { x: X(q[0]) - bw / 2, y: Math.min(Y(y), z), width: bw, height: Math.max(1, Math.abs(z - Y(y))), rx: Math.min(3, bw / 3), style: "fill:" + col })); });
      continue;
    }
    /* не больше двух точек (min и max) на пиксель */
    let d = "", px = null, prev = null, bk = null, mn, mx;
    const put = (q, y) => { d += (prev == null || q - prev > gap ? "M" : "L") + X(q).toFixed(1) + " " + Y(y).toFixed(1); prev = q; };
    const flush = () => { if (!bk) return; mn[0] <= mx[0] ? (put(mn[0], mn[1]), mn !== mx && put(mx[0], mx[1])) : (put(mx[0], mx[1]), put(mn[0], mn[1])); bk = null; };
    p.forEach(q => {
      const y = q[1][k];
      if (!isFinite(y)) return;
      const c2 = Math.round(X(q[0]));
      if (bk && c2 !== px) flush();
      if (!bk) { bk = 1; px = c2; mn = mx = [q[0], y]; return; }
      if (y < mn[1]) mn = [q[0], y];
      if (y > mx[1]) mx = [q[0], y];
    });
    flush();
    s.append(sv("path", { d, fill: "none", "stroke-width": 2, "stroke-linejoin": "round", "stroke-linecap": "round", style: "stroke:" + col }));
    if (p.length == 1 || ys.length == 1) { const q = p.find(r => isFinite(r[1][k])); s.append(sv("circle", { cx: X(q[0]), cy: Y(q[1][k]), r: 3.5, style: "fill:" + col })); }
  }
  /* шкала времени по местному времени, подписи не теснее 80 пикселей */
  const span = Math.max(1, x1 - x0), per = (W - L - R) / span;
  const st = STEPS.find(v => v * per >= 80) || 604800;
  const off = new Date(x0 * 1000).getTimezoneOffset() * 60;
  for (let t = Math.ceil((x0 - off) / st) * st + off; t <= x1; t += st) {
    const dt = new Date(t * 1000), mid = dt.getHours() == 0 && dt.getMinutes() == 0, x = X(t);
    if (x < L + 14 || x > W - R - 14) continue;
    s.append(sv("line", { x1: x, x2: x, y1: H - B, y2: H - B + 4, class: "gl" }),
      sv("text", { x, y: H - 5, "text-anchor": "middle", class: mid || st >= 86400 ? "lg" : "" }, mid || st >= 86400 ? dm(dt) : hm(dt)));
  }
  if (p.length < 2 || x1 - x0 < 60) s.append(sv("text", { x: (L + W - R) / 2, y: H - 5, "text-anchor": "middle" }, dm(new Date(x0 * 1000)) + " " + hm(new Date(x0 * 1000))));
  o.cross = sv("g", { style: "display:none" });
  o.cross.append(sv("line", { y1: T, y2: H - B, class: "cx" }));
  for (let k = 0; k < n; k++) o.cross.append(sv("circle", { r: 4, style: "fill:var(--c" + (k + 1) + ");stroke:var(--card);stroke-width:2" }));
  s.append(o.cross);
  o.pts = p; o.X = X; o.n = n;
}
function hover(o, e) {
  const p = o.pts;
  if (!p) return;
  const r = o.svg.getBoundingClientRect(), x = e.clientX - r.left;
  let a = 0, z = p.length - 1;
  while (z - a > 1) { const m = a + z >> 1; if (o.X(p[m][0]) < x) a = m; else z = m; }
  const q = Math.abs(o.X(p[a][0]) - x) < Math.abs(o.X(p[z][0]) - x) ? p[a] : p[z], px = o.X(q[0]);
  const ln = o.cross.firstChild;
  ln.setAttribute("x1", px); ln.setAttribute("x2", px);
  [...o.cross.children].slice(1).forEach((c, k) => {
    const y = q[1][k], Y = o.Y[k];
    c.style.display = isFinite(y) && Y ? "" : "none";
    if (isFinite(y) && Y) { c.setAttribute("cx", px); c.setAttribute("cy", Y(y)); }
  });
  o.cross.style.display = "";
  const d = new Date(q[0] * 1000), names = Array.isArray(o.w.series) ? o.w.series : [], t = o.tip;
  t.textContent = "";
  q[1].forEach((y, k) => t.append(h("div", null, o.n > 1 ? h("i", { style: "background:var(--c" + (k + 1) + ")" }) : null,
    o.n > 1 ? (names[k] || "Ряд " + (k + 1)) + ": " : "", h("b", { text: isFinite(y) ? r2(y) + (o.n == 1 && o.w.after ? " " + o.w.after : "") : "—" }))));
  t.append(h("small", { text: dm(d) + " " + hm(d) }));
  t.hidden = false;
  const tw = t.offsetWidth;
  t.style.left = (px + 14 + tw > r.width ? Math.max(0, px - tw - 14) : px + 14) + "px";
}

/* ---------- раскладка ---------- */
function tile(w) {
  const id = last(w.topic), k = kind(w);
  const o = { id, w, k, ids: [], e: h("div.tl"), lb: h("span.lb", { text: w.descr || id, title: w.descr || id }), why: h("p.why", { hidden: true }) };
  o.th = h("div.th", null, o.lb);
  o.e.append(o.th);
  MAKE[k](o, w);
  o.e.append(o.why);
  [id].concat(o.ids).forEach(i => (byId[i] = byId[i] || []).push(o));
  tiles.push(o);
  return o.e;
}
function drop() {
  tiles.forEach(o => { if (o.r) o.r(); clearTimeout(o.pt); if (o.rq) cancelAnimationFrame(o.rq); });
  tiles = []; byId = {};
  if (ro) ro.disconnect();
}
function render() {
  drop();
  const wr = $("#ctw");
  if (!wr) return;
  wr.textContent = "";
  if (!lay) {
    wr.append(h("div.card.sec.wide", null, h("p.empty", { text: IOT.isOpen() ? "Загрузка…" : "Подключение к плате…" })));
    return;
  }
  if (!lay.length) {
    wr.append(h("div.card.sec.wide", null, h("div.empty", null,
      h("p", { text: "Здесь пока пусто. Добавьте элементы в «Конфигураторе», и они появятся на этой странице." }),
      h("p", { style: "margin-top:14px" }, h("a.btn.pri", { href: "#config" }, ico("cfg"), "Открыть Конфигуратор")))));
    return;
  }
  const dates = new Set(lay.filter(w => kind(w) == "chart").map(w => last(w.topic) + "-date"));
  const pages = new Map();
  lay.forEach(w => {
    if (w.widget == "input" && dates.has(last(w.topic))) return;  // выбор дня - в заголовке графика
    const g = String(w.page == null ? "" : w.page);
    if (!pages.has(g)) pages.set(g, []);
    pages.get(g).push(w);
  });
  pages.forEach((ws, g) => {
    const body = h("div.tg"), cnt = ws.filter(w => kind(w) != "chart").length;
    const sec = h("section.card.sec", null, h("header", null, h("h2", { text: g || "Без вкладки" })), body);
    if (cnt < ws.length) sec.classList.add("wide");
    sec.style.setProperty("--n", Math.max(1, Math.min(4, cnt <= 3 ? cnt : Math.ceil(cnt / 2))));
    ws.forEach(w => body.append(tile(w)));
    wr.append(sec);
  });
  updAll();
  online();
}
function updAll() {
  tiles.forEach(o => { [o.id].concat(o.ids).forEach(i => { if (o.k != "chart" || i != o.id) o.u(S.val[i], i); }); if (o.k == "chart") { dayShow(o); redraw(o.id); } });
}
function onVal(id, v) {
  (byId[id] || []).forEach(o => {
    if (o.k == "chart" && id == o.id + "-date") {
      const c = cd(o.id);
      if (!c.want && c.date !== undefined && c.date !== v) { c.m.clear(); chartsSoon(); }  // день сменили не здесь
    }
    if (o.pend && o.pid === id) confirm(o);
    o.u(v, id);
  });
}
function online() {
  const on = IOT.isOpen(), wr = $("#ctw");
  if (!wr) return;
  wr.classList.toggle("off", !on);
  tiles.forEach(o => (o.ctl || []).forEach(c => { c.disabled = !on; }));
  tiles.forEach(o => { if (o.k == "chart") dayShow(o); });
  const m = $("#ctm");
  m.hidden = on && !err;
  m.textContent = err || (IOT.B.st == "away" ? "Открыто в другом окне: значения не обновляются" : "Нет связи с платой: показаны последние известные значения, управление недоступно");
}

/* ---------- загрузка: layout, затем значения, затем история графиков ---------- */
async function load() {
  const my = ++loading;
  try {
    const r = await req("/|");
    if (my !== loading) return;
    const raw = r.get("layout");
    let a = raw == null ? [] : pj(raw);  // нет layout.json - плата ничего не присылает
    if (!Array.isArray(a)) throw new Error("Файл layout.json на плате повреждён");
    a = a.filter(w => w && typeof w == "object" && last(w.topic)).sort((x, y) => num(x.order, 0) - num(y.order, 0));
    const js = JSON.stringify(a);
    err = "";
    if (js !== layRaw || !tiles.length) { layRaw = js; lay = a; render(); } else online();
    await req("/params|");
    if (my !== loading) return;
    updAll();
    if (tiles.some(o => o.k == "chart")) await charts(my);
  } catch (e) {
    if (my !== loading) return;
    err = e.message;
    online();
  }
}
async function charts(my) {
  clearTimeout(chT);
  tiles.forEach(o => { if (o.k == "chart") { const c = cd(o.id); c.m.clear(); c.want = ""; c.date = S.val[o.id + "-date"]; } });
  chLoad = true;
  updAll();
  try { await req("/charts|", { t: 30000 }); } finally {
    if (!my || my === loading) { chLoad = false; tiles.forEach(o => { if (o.k == "chart") redraw(o.id); }); }
  }
}
function chartsSoon() { clearTimeout(chT); chT = setTimeout(() => { if (IOT.isOpen()) charts(0).catch(() => {}); }, 600); }

IOT.page({
  n: 10, id: "control", title: "Управление", icon: "pow", group: "Работа",
  show(m, ctx) {
    el = m; err = "";
    ro = window.ResizeObserver ? new ResizeObserver(es => es.forEach(e => { const o = tiles.find(t => t.cb === e.target); if (o) redraw(o.id); })) : null;
    el.append(h("div.head", null, h("h1", { text: "Управление" }), h("p", { text: "Датчики, выходы и графики" }), h("span.sp"),
      h("button.btn", { type: "button", title: "Загрузить элементы и значения заново", onclick: () => { if (IOT.isOpen()) load(); } }, ico("rbt"), h("span", { text: "Обновить" }))),
      h("p.warn#ctm", { hidden: true, style: "margin-bottom:12px" }),
      h("div.cw#ctw"));
    render();
    ctx.on("val", onVal);
    ctx.on("vals", updAll);
    ctx.on("st", online);
    ctx.on("err", () => tiles.forEach(o => { if (o.k == "chart") dayShow(o); }));
    ctx.on("bin:charta", onCharta);
    ctx.on("bin:chartb", onChartb);
    if (IOT.isOpen()) load();
  },
  reload: load,
  leave() { loading++; clearTimeout(chT); drop(); ro = null; el = null; }
});
})();
