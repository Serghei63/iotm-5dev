/* Ядро интерфейса: связь с платой, меню, общие элементы. Страницы - в файлах p_*.js, подключаются через IOT.page() */
"use strict";
(function () {
const $ = (s, r) => (r || document).querySelector(s), $$ = (s, r) => [...(r || document).querySelectorAll(s)];
const PROPS = ["value", "checked", "disabled", "hidden", "selected", "open", "type"];

/* h("div.card", {атрибуты, onclick, text}, дети...) */
function h(t, p, ...k) {
  const m = t.split(/(?=[.#])/), e = document.createElement(m[0] || "div");
  m.slice(1).forEach(s => s[0] == "." ? e.classList.add(s.slice(1)) : e.id = s.slice(1));
  for (const n in p || {}) {
    const v = p[n];
    if (v == null || v === false) continue;
    if (n == "text") e.textContent = v;
    else if (n == "html") e.innerHTML = v;
    else if (n.slice(0, 2) == "on") e[n] = v;
    else if (PROPS.includes(n)) e[n] = v;
    else e.setAttribute(n, v === true ? "" : v);
  }
  add(e, k);
  return e;
}
function add(e, k) {
  k.forEach(c => c == null || c === false ? 0 : Array.isArray(c) ? add(e, c) : e.append(c.nodeType ? c : String(c)));
  return e;
}
const tpl = document.createElement("template");
function ico(n) { tpl.innerHTML = '<svg><use href="#i-' + n + '"/></svg>'; return tpl.content.firstChild; }
const word = (n, a, b, c) => n % 10 == 1 && n % 100 != 11 ? a : n % 10 >= 2 && n % 10 <= 4 && (n % 100 < 10 || n % 100 >= 20) ? b : c;
const pj = s => { try { return JSON.parse(s); } catch (e) { return null; } };
const b64 = s => btoa(unescape(encodeURIComponent(s)));

/* Сообщение внизу. b = [текст кнопки, действие] */
let noteT = 0;
function note(t, k, ms, b) {
  clearTimeout(noteT);
  const old = $("#note");
  if (old) old.remove();
  if (!t) return;
  const n = h("div#note", { class: k || "", role: k == "er" ? "alert" : "status" }, h("span", { text: t }));
  if (b) n.append(h("button.btn", { type: "button", text: b[0], onclick: () => { note(); b[1](); } }));
  n.append(h("button.ib", { type: "button", "aria-label": "Закрыть", onclick: () => note() }, ico("x")));
  document.body.append(n);
  if (ms) noteT = setTimeout(note, ms);
}

/* Подтверждение. Возвращает Promise<bool> */
function ask(text, o) {
  o = o || {};
  return new Promise(res => {
    const d = h("dialog", null, h("form", { method: "dialog" },
      o.title ? h("h2", { text: o.title }) : null,
      add(h("div.dd"), [].concat(text).map(s => s.nodeType ? s : h("p", { text: s }))),
      h("div.row", null, h("span.sp"),
        o.cancel === false ? null : h("button.btn", { type: "button", text: o.cancel || "Отмена", onclick: () => d.close("no") }),
        h("button.btn" + (o.danger ? ".dng" : ".pri"), { value: "ok", text: o.ok || "Да" }))));
    d.onclose = () => { d.remove(); res(d.returnValue == "ok"); };
    document.body.append(d);
    d.showModal();
  });
}

/* ---------------- Связь с платой ---------------- */
const qs = new URLSearchParams(location.search);
const HOST = location.hostname || "192.168.4.1", WSP = qs.get("ws") || 81;
const OPEN = ["/pi|", "/tst|", "/|", "/params|", "/charts|", "/control|", "/devlist|", "/auth|", "/page|"];
const S = { set: {}, err: {}, val: {}, ssid: {}, dev: [], log: [] };  // что известно о плате
const B = { st: "off", ws: null, cur: null, q: [], retry: 0, seen: 0, tick: 0, cred: null, authed: false, allowed: false };
const ev = {};
function on(n, f) { (ev[n] = ev[n] || []).push(f); return () => { ev[n] = ev[n].filter(x => x !== f); }; }
function emit(n, ...a) { (ev[n] || []).slice().forEach(f => { try { f(...a); } catch (e) { console.error(e); } }); }

try { B.cred = pj(sessionStorage.getItem("iotm_cred") || localStorage.getItem("iotm_cred")); } catch (e) {}

const isOpen = () => B.ws && B.ws.readyState == 1;
function raw(s) { if (isOpen()) B.ws.send(s); }

function connect() {
  clearTimeout(B.rt);
  if (B.ws || B.st == "away") return;
  if (B.st != "boot" && B.st != "full") setSt("con");
  let ws;
  try { ws = new WebSocket("ws://" + HOST + ":" + WSP + "/"); } catch (e) { return later(); }
  B.ws = ws;
  ws.binaryType = "arraybuffer";
  const ot = setTimeout(() => { try { ws.close(); } catch (e) {} }, 8000);
  ws.onopen = () => {
    clearTimeout(ot);
    B.retry = 0; B.seen = B.tick = Date.now(); B.authed = B.allowed = false;
    raw("/page|");  // страница у платы одна: прежняя вкладка получит /away|
    if (B.cred) raw("/auth|" + B.cred.u + ":" + B.cred.p);
    setSt("on");
    emit("open");
    req("/devlist|").catch(() => {});
    pump();
  };
  ws.onmessage = e => { B.seen = Date.now(); typeof e.data == "string" ? onText(e.data) : onBin(e.data); };
  ws.onclose = () => {
    clearTimeout(ot);
    if (B.ws !== ws) return;
    B.ws = null; B.authed = B.allowed = false;
    const c = B.cur;
    if (c) { B.cur = null; clearTimeout(c.t); if (!c.dead) c.closed(); }
    B.q.splice(0).forEach(r => r.rej(new Error("Нет связи с платой")));
    if (B.st == "away") return;
    if (B.st == "on" || B.st == "con") setSt("off");
    emit("close");
    later();
  };
}
function later() {
  const d = B.st == "full" ? 15000 : B.st == "boot" ? 4000 : Math.min(10000, 1000 * 2 ** B.retry++);
  B.rt = setTimeout(connect, d);
}
/* Живость: на /pi| плата отвечает /po|. Таймеры фоновой вкладки браузер тормозит, поэтому после долгой паузы
   связь не рвём, а сначала спрашиваем */
setInterval(() => {
  if (!isOpen()) return;
  const now = Date.now(), gap = now - B.tick;
  B.tick = now;
  if (gap > 12000) { B.seen = Math.max(B.seen, now - 5000); raw("/pi|"); return; }
  if (now - B.seen > 16000) { try { B.ws.close(); } catch (e) {} }
  else if (now - B.seen > 6000) raw("/pi|");
}, 3000);

const dec = new TextDecoder();
function onBin(buf) {
  const u = new Uint8Array(buf);
  if (u.length < 12) return;
  const a = (x, y) => String.fromCharCode.apply(null, u.subarray(x, y));
  const m = { h: a(0, 6), n: +a(7, 11) || 12 };
  m.meta = m.n > 12 ? dec.decode(u.subarray(12, m.n)) : "";
  m.body = dec.decode(u.subarray(m.n));
  if (B.cur) B.cur.got.push(m);
  const j = /^(status|params|errors|settin|ssidli|issave)$/.test(m.h) ? pj(m.body) : null;
  if (m.h == "status" && j && j.topic) {
    const id = j.topic.slice(j.topic.lastIndexOf("/") + 1);
    S.val[id] = j.status;
    emit("val", id, j.status);
  } else if (m.h == "params" && j) { Object.assign(S.val, j); emit("vals"); }
  else if (m.h == "errors" && j) { S.err = j; emit("err"); }
  else if (m.h == "settin" && j) { S.set = j; emit("set"); }
  else if (m.h == "ssidli" && j) { S.ssid = j; emit("ssid"); }
  else if (m.h == "devlis") { S.dev = pj(m.body) || []; emit("dev"); }
  else if (m.h == "corelg") { S.log.push(m.body); if (S.log.length > 500) S.log.shift(); emit("log", m.body); }
  emit("bin:" + m.h, m);
}
function onText(t) {
  const c = B.cur;
  if (t == "/away|") { away(); return; }
  if (t == "/full|") { setSt("full"); return; }
  if (t == "/authok|" || t == "/authfail|") {
    B.authed = t == "/authok|";
    if (B.authWait) { const w = B.authWait; B.authWait = null; w(B.authed); }
    else if (!B.authed) forget();  // запомненный пароль больше не подходит
    return;
  }
  if (!c) { emit(t); return; }
  if (t == "/authreq|") { c.needAuth = true; return; }
  if (t == "/tstr|") { finish(c); return; }
  c.txt.push(t);
  emit(t);
}

/* Запросы идут строго по одному: команда, затем /tst|. Ответ /tstr| плата ставит в ту же очередь после всех
   данных, поэтому он означает "всё по этой команде пришло". Плата с переполненной очередью тормозит всё */
function req(cmd, o) {
  return new Promise((res, rej) => { B.q.push({ cmd, o: o || {}, res, rej }); pump(); });
}
function pump() {
  if (B.cur || !B.q.length || !isOpen()) return;
  const r = B.cur = B.q.shift();
  r.closed = () => { clearTimeout(r.t); r.o.closeOk ? r.res(reply(r)) : r.rej(new Error("Связь с платой прервалась")); };
  send(r);
}
function send(r) {
  r.got = []; r.txt = []; r.needAuth = false;
  raw(r.cmd);
  raw("/tst|");
  clearTimeout(r.t);
  r.t = setTimeout(() => {
    if (B.cur !== r) return;
    /* Ответ может ещё прийти. Его /tstr| закончил бы следующий запрос раньше времени, поэтому место в очереди
       остаётся занятым до этого /tstr|, а если его нет 10 с, связь переоткрывается */
    r.dead = true;
    r.rej(new Error("Плата не ответила"));
    r.t = setTimeout(() => { if (B.cur === r && B.ws) try { B.ws.close(); } catch (e) {} }, 10000);
  }, r.o.t || 20000);
}
function finish(r) {
  clearTimeout(r.t);
  if (r.dead) { B.cur = null; pump(); return; }
  if (r.needAuth) {  // команда требует входа: спросить пароль и повторить
    login().then(() => { if (B.cur === r && isOpen()) send(r); },
      e => {
        if (B.cur !== r) return;
        B.cur = null;
        r.rej(e);
        /* Вход отменён: остальные команды, которым нужен пароль, не спрашивают его снова по одной */
        B.q = B.q.filter(x => OPEN.includes(x.cmd.slice(0, x.cmd.indexOf("|") + 1)) || (x.rej(e), false));
        pump();
      });
    return;
  }
  if (!OPEN.includes(r.cmd.slice(0, r.cmd.indexOf("|") + 1))) B.allowed = true;
  B.cur = null;
  r.res(reply(r));
  pump();
}
function reply(r) {
  const all = h => r.got.filter(m => m.h == h).map(m => m.body);
  return { msgs: r.got, txt: r.txt, all, get: h => all(h).pop(), json: h => pj(all(h).pop()) };
}
/* Перед HTTP-запросами с паролем: войти, если плата этого требует (иначе браузер покажет своё окно входа) */
async function allowed() { if (!B.allowed) await req("/rorre|{}"); }

async function http(url, o) {
  o = Object.assign({ cache: "no-store" }, o || {});
  const hd = new Headers(o.headers || {});
  if (B.cred) hd.set("Authorization", "Basic " + b64(B.cred.u + ":" + B.cred.p));
  o.headers = hd;
  const r = await fetch(url, o);
  if (r.status == 401 && !o.again) { forget(); await login(); o.again = 1; return http(url, o); }
  return r;
}
/* Запись файла на плату через /edit: имя части формы = путь файла. Плата пишет во временный файл и подменяет */
async function upload(path, data) {
  await allowed();
  const f = new FormData();
  f.append("data", data instanceof Blob ? data : new Blob([data]), path);
  const r = await http("/edit", { method: "POST", body: f });
  if (!r.ok) throw new Error("Плата не записала " + path + ": " + ((await r.text()).trim() || r.status));
}

/* ---------------- Вход ---------------- */
function forget() {
  B.cred = null;
  try { sessionStorage.removeItem("iotm_cred"); localStorage.removeItem("iotm_cred"); } catch (e) {}
  whoUpd();
}
function tryAuth(u, p) {
  if (!isOpen()) return fetch("/login", { cache: "no-store", headers: { Authorization: "Basic " + b64(u + ":" + p) } }).then(r => r.ok, () => false);
  return new Promise(res => {
    B.authWait = res;
    raw("/auth|" + u + ":" + p);
    setTimeout(() => { if (B.authWait === res) { B.authWait = null; res(false); } }, 8000);
  });
}
let loginP = null;
function login() {
  if (loginP) return loginP;
  loginP = new Promise((res, rej) => {
    const u = h("input.in#lu", { autocomplete: "username", value: (B.cred && B.cred.u) || "admin" });
    const p = h("input.in#lp", { type: "password", autocomplete: "current-password" });
    const keep = h("input", { type: "checkbox" }), msg = h("p.err", { hidden: true });
    const ok = h("button.btn.pri", { type: "submit", text: "Войти" });
    const f = h("form", null, h("h2", { text: "Вход" }),
      h("p.hint", { text: "Для настроек платы нужен логин и пароль (по умолчанию admin / admin)." }),
      h("div.f", null, h("label", { for: "lu", text: "Логин" }), u),
      h("div.f", null, h("label", { for: "lp", text: "Пароль" }), p),
      h("label.chk", null, keep, "Запомнить на этом компьютере"), msg,
      h("div.row", null, h("span.sp"), h("button.btn", { type: "button", text: "Отмена", onclick: () => d.close() }), ok));
    const d = h("dialog", null, f);
    let done = false;
    f.onsubmit = async e => {
      e.preventDefault();
      ok.disabled = true; msg.hidden = true;
      const good = await tryAuth(u.value, p.value);
      ok.disabled = false;
      if (!good) { msg.textContent = "Логин или пароль не подошли."; msg.hidden = false; p.select(); return; }
      B.cred = { u: u.value, p: p.value };
      try { (keep.checked ? localStorage : sessionStorage).setItem("iotm_cred", JSON.stringify(B.cred)); } catch (x) {}
      done = true; d.close(); whoUpd(); res(); emit("login");
    };
    d.onclose = () => { d.remove(); if (!done) { rej(new Error("Вход отменён")); locked(); } };
    document.body.append(d);
    d.showModal();
    (u.value ? p : u).focus();
  }).finally(() => { loginP = null; });
  return loginP;
}
/* Вход отменён на странице, которую без пароля плата не отдаёт: вернуться на «Управление» */
function locked() {
  if (B.allowed || !cur || cur.group == GROUPS[0] || (cur.dirty && cur.dirty())) return;
  const p = pages.find(x => x.id == "control") || pages.find(x => x.group == GROUPS[0] && !x.href);
  if (p) setTimeout(() => location.replace("#" + p.id), 0);
}
/* Новый логин и пароль после их смены на плате: в том же хранилище, где лежали прежние */
function setCred(u, p) {
  let local = false;
  try { local = !!localStorage.getItem("iotm_cred"); sessionStorage.removeItem("iotm_cred"); localStorage.removeItem("iotm_cred"); } catch (e) {}
  B.cred = u && p ? { u, p } : null;
  try { if (B.cred) (local ? localStorage : sessionStorage).setItem("iotm_cred", JSON.stringify(B.cred)); } catch (e) {}
  whoUpd();
}
function whoUpd() {
  const w = $("#who");
  w.lastChild.textContent = B.cred ? B.cred.u : "Вход";
  w.title = B.cred ? "Выйти" : "Войти";
  if (hideMenu && $("#side").firstChild) { menu(); mark(); }
}

/* ---------------- Состояние связи ---------------- */
const ST = { con: ["", "Подключение…"], on: ["ok", "На связи"], off: ["er", "Нет связи"], full: ["wa", "Плата занята"],
  away: ["mu", "Открыто в другом окне"], boot: ["wa", "Перезагрузка…"] };
function setSt(s) {
  B.st = s;
  const l = $("#link");
  l.className = "pill " + ST[s][0];
  l.textContent = ST[s][1];
  l.title = s == "full" ? "К плате подключено слишком много программ. Подключусь, как только место освободится" : "";
  emit("st", s);
}
function away() {
  setSt("away");
  note();
  const ws = B.ws;
  B.ws = null;
  if (ws) try { ws.close(); } catch (e) {}
  const c = B.cur;
  if (c) { B.cur = null; clearTimeout(c.t); if (!c.dead) c.closed(); }
  B.q.splice(0).forEach(r => r.rej(new Error("Открыто в другом окне")));
  $$("dialog[open]").forEach(d => d.close());
  cover("Интерфейс открыт в другом окне",
    "К плате подключается только одна вкладка. Её открыли в другом окне или на другом устройстве, поэтому здесь связь закрыта.",
    [["Открыть здесь", () => { cover(); setSt("off"); connect(); }]]);
}
function cover(t, p, btns) {
  const c = $("#cover");
  c.hidden = !t;
  if (!t) return;
  $("#coverT").textContent = t;
  $("#coverP").textContent = p;
  const b = $("#coverB");
  b.textContent = "";
  b.append(h("span.sp"));
  (btns || []).forEach(x => b.append(h("button.btn.pri", { type: "button", text: x[0], onclick: x[1] })));
}
/* Перезагрузка: плата перед ней пишет значения и молчит ~1 с, потом связь пропадает */
async function reboot() {
  /* Настоящая плата связь не закрывает, а просто пропадает: молчание тоже значит, что она перезагружается */
  try { await req("/reboot|", { closeOk: true, t: 5000 }); }
  catch (e) { if (B.st == "away" || !/не ответила/.test(e.message)) throw e; }
  setSt("boot");
  const ws = B.ws;
  if (ws) setTimeout(() => { if (B.ws === ws) try { ws.close(); } catch (e) {} }, 1500);
  note("Плата перезагружается, страница подключится сама", "", 6000);
}

/* ---------------- Разделы ---------------- */
const pages = [], GROUPS = ["Работа", "Настройка", "Сервис"];
let cur = null, subs = [], hideMenu = false;  // hidemenu из «Системных»: без входа в меню только «Работа»
function page(p) {  // страница с тем же id заменяет прежнюю (заглушку)
  const i = pages.findIndex(x => x.id == p.id);
  i < 0 ? pages.push(p) : pages.splice(i, 1, p);
}
function menu() {
  const s = $("#side");
  s.textContent = "";
  GROUPS.forEach(g => {
    const ps = pages.filter(p => p.group == g && (g == GROUPS[0] || !hideMenu || B.cred)).sort((a, b) => (a.n || 0) - (b.n || 0));
    if (!ps.length) return;
    s.append(h("h6", { text: g }));
    ps.forEach(p => s.append(h("a", { href: p.href || "#" + p.id, "data-id": p.id }, ico(p.icon), p.title)));
  });
  s.append(h("small#binfo"));
  info();
}
function mark() { $$("#side a").forEach(a => a.toggleAttribute("aria-current", !!cur && a.dataset.id == cur.id)); }
function info() {
  const e = S.err, i = $("#binfo");
  if (!i) return;
  i.textContent = "";
  add(i, [[e.bn, e.bver && "прошивка " + e.bver].filter(Boolean).join(" · "), h("br"), e.upt ? "работает " + e.upt : ""]);
}
async function go() {
  const id = location.hash.slice(1) || "control";
  const p = pages.find(x => x.id == id && !x.href) || pages.find(x => x.id == "control") || pages.find(x => !x.href);
  if (cur === p) return;
  if (cur && cur.dirty && cur.dirty()) {
    history.replaceState(null, "", "#" + cur.id);
    if (!(await ask("Изменения на странице не сохранены. Уйти и потерять их?", { ok: "Уйти", danger: true }))) return;
    history.replaceState(null, "", "#" + p.id);
  }
  subs.splice(0).forEach(f => f());
  if (cur && cur.leave) cur.leave();
  cur = p;
  document.body.classList.remove("nav");
  const m = $("#main");
  m.textContent = "";
  document.title = p.title + " — IoTManager";
  mark();
  p.show(m, { on: (n, f) => subs.push(on(n, f)) });
}
on("open", () => { if (cur && cur.reload && !(cur.dirty && cur.dirty())) cur.reload(); });
/* Вход из другого места (скачивание копии, ответ 401): страница, которую не загрузили без пароля, загружается */
on("login", () => { if (cur && cur.reload && cur.loaded && !cur.loaded() && !(cur.dirty && cur.dirty())) cur.reload(); });
on("err", info);

/* Платы в сети: переход открывает интерфейс той платы */
function boards() {
  const s = $("#brd"), me = S.dev.find(d => d.ip == HOST);
  s.textContent = "";
  s.append(h("option", { value: "", text: ((me && me.name) || S.set.name || "Плата") + " · " + HOST }));
  S.dev.filter(d => d.ip && d.ip != HOST).forEach(d => s.append(h("option", { value: d.ip, text: (d.name || d.id) + " · " + d.ip })));
}
on("dev", boards);
on("set", boards);

function buildLayout(cfg, wid, set) {  // как в прежнем интерфейсе: виджеты из widgets.json + адрес элемента
  const t = [], root = (set.mqttPrefix || "") + "/" + set.id + "/";
  cfg.forEach(n => {
    const w0 = wid.find(w => w.name === n.widget);
    if (!w0) return;
    const l = Object.assign({}, w0);
    l.page = n.page; l.descr = n.descr; l.w = Number(n.order) || 0;
    Object.keys(n).forEach(k => {
      if (k.slice(0, 2) != "w_" || n[k] === "" || n[k] == null) return;
      const p = k.slice(2), v = n[k];
      if (p && !["name", "widget", "topic", "page", "ws", "w", "order", "status"].includes(p))
        l[p] = p == "options" && typeof v == "string" ? v.split(",").map(s => s.trim()) : v;
    });
    l.topic = root + n.id;
    if (n.widget !== "nil") t.push(l);
    if (l.widget == "chart" && l.type != "bar") {
      if (l.name == "chart5") l.series = [n.series1, n.series2];
      if (l.name == "chart6") l.series = [n.series1, n.series2, n.series3];
      t.push({ name: "inputDate", widget: "input", size: "small", color: "orange", type: "date", page: n.page, topic: root + n.id + "-date", descr: n.descr, w: l.w });
    }
  });
  t.sort((a, b) => (a.w || 0) - (b.w || 0) || (a.descr < b.descr ? -1 : a.descr > b.descr ? 1 : 0));
  t.forEach((x, i) => { x.order = i; if (!x.w) delete x.w; });
  return t;
}

/* ---------------- Запуск ---------------- */
function start() {
  $("#burger").onclick = () => document.body.classList.toggle("nav");
  $("#theme").onclick = () => {
    const t = document.documentElement.dataset.theme == "dark" ? "light" : "dark";
    document.documentElement.dataset.theme = t;
    try { localStorage.setItem("theme", t); } catch (e) {}
  };
  $("#who").onclick = async () => {
    if (!B.cred) { login().then(() => { if (cur && cur.reload && !(cur.loaded && !cur.loaded())) cur.reload(); }, () => {}); return; }
    if (!(await ask("Выйти? Для настроек снова понадобится пароль.", { ok: "Выйти" }))) return;
    forget();
    if (B.ws) B.ws.close();
  };
  $("#brd").onchange = async e => {
    const ip = e.target.value;
    if (!ip) return;
    if (cur && cur.dirty && cur.dirty() && !(await ask("Изменения не сохранены. Перейти к другой плате и потерять их?", { ok: "Перейти", danger: true }))) {
      e.target.value = "";
      return;
    }
    location.href = "http://" + ip + "/";
  };
  window.addEventListener("beforeunload", e => { if (cur && cur.dirty && cur.dirty()) e.preventDefault(); });
  window.addEventListener("hashchange", go);
  document.addEventListener("click", e => {  // показать или скрыть пароль
    const b = e.target.closest(".eye");
    if (!b) return;
    const i = b.previousElementSibling, hid = i.classList.toggle("hid");
    b.setAttribute("aria-pressed", !hid);
    b.setAttribute("aria-label", hid ? "Показать пароль" : "Скрыть пароль");
  });
  menu();
  whoUpd();
  boards();
  go();
  connect();
  fetch("/ui", { cache: "no-store" }).then(r => r.json()).then(j => {
    hideMenu = !!j.hide;
    if (hideMenu) { menu(); mark(); }
  }).catch(() => {});
}

window.IOT = { $, $$, h, add, ico, note, ask, word, pj, req, http, upload, allowed, on, emit, S, B, page, login, reboot, buildLayout,
  isOpen, setSt, setCred, b64, start, host: HOST };
})();
