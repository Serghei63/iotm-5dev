/* Страница «Устройства»: платы IoTManager в сети, переход к ним, список вручную (devlist.json) */
"use strict";
(function () {
const { $, h, ico, note, ask, word, pj, req, http, allowed, S } = IOT;

/* Значки, которых нет в index.html */
function icons() {
  const sp = $("body>svg");
  if (!sp || $("#i-dv-go", sp)) return;
  sp.insertAdjacentHTML("beforeend",
    '<symbol id="i-dv-go" viewBox="0 0 24 24"><path d="M14 4h6v6M20 4l-9 9M18 14v6H4V6h6"/></symbol>');
}

let el, list = [], base = "[]", mode = null, busy = false, net = {}, checking = 0;
/* Эта плата: по адресу страницы, а если её открыли по другому адресу (точка доступа 192.168.4.1) - по ID */
const me = d => d.ip == IOT.host || (!!S.set.id && d.id == S.set.id && !list.some(x => x.ip == IOT.host));
const clean = a => (Array.isArray(a) ? a : []).filter(d => d && typeof d == "object" && (d.ip || d.id));
const okIp = s => /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.test(s) && s.split(".").every(x => +x <= 255);
const manual = () => mode === "manual";
function dirty() { return manual() && JSON.stringify(list) != base; }

/* Короткое соединение с другой платой: /pi| (жива ли) или /devlist| (сведения о ней). Страницей не считается,
   /page| не шлём, поэтому открытый там интерфейс не выбивается */
function probe(ip, info) {
  return new Promise(res => {
    let ws, t0 = 0, done = false;
    const end = r => {
      if (done) return;
      done = true; clearTimeout(tm);
      try { ws.close(); } catch (e) {}
      res(r);
    };
    const tm = setTimeout(() => end({ ok: false }), 4000);
    try { ws = new WebSocket("ws://" + ip + ":81/"); } catch (e) { end({ ok: false }); return; }
    ws.binaryType = "arraybuffer";
    ws.onopen = () => { t0 = performance.now(); ws.send(info ? "/devlist|" : "/pi|"); if (info) ws.send("/tst|"); };
    ws.onmessage = e => {
      const ms = Math.round(performance.now() - t0);
      if (typeof e.data == "string") {
        if (e.data == "/full|") end({ ok: true, ms, full: true });
        else if (e.data == "/po|" || e.data == "/tstr|") end({ ok: true, ms, list: [] });
        return;
      }
      const u = new Uint8Array(e.data);
      if (u.length < 12 || String.fromCharCode.apply(null, u.subarray(0, 6)) != "devlis") return;
      const n = +String.fromCharCode.apply(null, u.subarray(7, 11)) || 12;
      end({ ok: true, ms, list: clean(pj(new TextDecoder().decode(u.subarray(n)))) });
    };
    ws.onerror = ws.onclose = () => end({ ok: false });
  });
}

/* ---------- разметка ---------- */
function build() {
  el.textContent = "";
  el.append(h("div.head", null, h("h1", { text: "Устройства" }), h("p", { text: "Платы IoTManager в вашей сети" }), h("span.sp"),
    h("button.btn#dvChk", { type: "button", onclick: () => { load(); } }, ico("rbt"), h("span", { text: "Обновить" }))));
  const tbl = h("section.card.dv-list", null,
    h("header", null, ico("devs"), h("h2", { text: "Платы" }), h("span.pill.mu#dvMode")),
    h("div.dv-row.dv-th", { "aria-hidden": "true" }, ["Название", "Адрес", "ID", "Прошивка", "Связь", ""].map(t => h("span", { text: t }))),
    h("div#dvRows", null, h("p.empty", { text: "Загрузка…" })));
  const side = h("div.dv-side", null,
    h("section.card#dvAdd", { hidden: true }, h("header", null, ico("plus"), h("h2", { text: "Добавить плату" })),
      h("form.bd", { onsubmit: e => { e.preventDefault(); add(); } },
        h("div.f", { "data-m": "" }, h("label", { for: "dvIp", text: "IP-адрес" }),
          h("input.in#dvIp", { inputmode: "decimal", autocomplete: "off", spellcheck: "false", placeholder: "192.168.1.60", maxlength: 15 }), h("p.msg")),
        h("div.f", null, h("label", { for: "dvName", text: "Название" }),
          h("input.in#dvName", { autocomplete: "off", maxlength: 60, placeholder: "узнаю у самой платы" })),
        h("p.hint", { text: "Название, ID и версию страница спросит у той платы. Если она не ответит, плата всё равно добавится." }),
        h("div.row", null, h("span.sp"), h("button.btn.pri#dvAddB", { type: "submit" }, ico("plus"), "Добавить")))),
    h("section.card", null, h("header", null, ico("find"), h("h2", { text: "Как составляется список" })),
      h("div.bd#dvHow", null, h("p.hint", { text: "Загрузка…" }))));
  el.append(h("div.dv", null, tbl, side),
    h("div.bar#dvBar", { hidden: true }, h("span.st#dvSt", { text: "" }), h("span.sp"),
      h("button.btn.lnk#dvUndo", { type: "button", hidden: true, onclick: undo }, ico("x"), h("span", { text: "Отменить" })),
      h("button.btn.pri#dvSave", { type: "button", disabled: true, onclick: save, text: "Сохранить" })));
}

function linkTo(d) {
  const url = "http://" + d.ip + "/";
  return h("a.dv-ip", { href: url, title: "Открыть интерфейс платы", onclick: e => { e.preventDefault(); open(d); } }, d.ip);
}
async function open(d) {
  if (me(d)) return note("Это та плата, интерфейс которой открыт сейчас", "", 4000);
  if (dirty() && !(await ask("Список изменён и не сохранён. Перейти к другой плате и потерять изменения?", { ok: "Перейти", danger: true }))) return;
  base = JSON.stringify(list);  // чтобы браузер не спрашивал второй раз
  location.href = "http://" + d.ip + "/";
}

function linkCell(d) {
  if (me(d)) return h("span.dv-n.ok", { text: "эта плата" });
  const n = net[d.ip];
  if (!n) return h("span.dv-n", { text: checking ? "проверяю…" : "—" });
  if (!n.ok) return h("span.dv-n.er", { text: "нет ответа" });
  return h("span.dv-n.ok", { text: "в сети, " + n.ms + " мс", title: n.full ? "Плата ответила, но у неё открыто слишком много страниц" : null });
}
function draw() {
  const w = $("#dvRows");
  if (!w) return;
  w.textContent = "";
  if (!list.length) { w.append(h("p.empty", { text: mode ? "Список пуст" : "Плата не прислала список" })); }
  const myFv = String(S.err.bver || "");
  list.forEach((d, i) => {
    const m = me(d), fv = d.fv == null || d.fv === "" ? "" : String(d.fv);
    w.append(h("div.dv-row" + (m ? ".dv-me" : ""), null,
      h("span.dv-name", null, h("b", { text: d.name || "без названия" })),
      h("span", null, linkTo(d)),
      h("span.dv-id", { text: d.id || "—", title: "ID платы" }),
      h("span", { class: fv && myFv && fv != myFv ? "dv-fv wa" : "dv-fv", title: fv && myFv && fv != myFv ? "Не как у этой платы (" + myFv + ")" : null, text: fv ? "версия " + fv : "—" }),
      linkCell(d),
      h("span.dv-act", null,
        m ? null : h("button.ib", { type: "button", title: "Открыть интерфейс платы", "aria-label": "Открыть " + (d.name || d.ip), onclick: () => open(d) }, ico("dv-go")),
        manual() && !m ? h("button.ib.x", { type: "button", title: "Убрать из списка", "aria-label": "Убрать " + (d.name || d.ip), disabled: busy, onclick: () => del(i) }, ico("x")) : null)));
  });
  upd();
}

function how() {
  const b = $("#dvHow");
  if (!b) return;
  b.textContent = "";
  const sys = h("a", { href: "#system", class: "btn lnk", style: "padding:0;height:auto" }, "«Системные»");
  const pill = $("#dvMode");
  if (mode == "auto") {
    pill.className = "pill ok"; pill.textContent = "автопоиск";
    b.append(h("p", { text: "Включён автопоиск. Каждая плата раз в минуту сообщает о себе в сеть, и эта плата собирает в список всех из своей группы" + (S.set.wg ? " «" + S.set.wg + "»" : "") + "." }),
      h("p.hint", { text: "Список живёт в памяти и сбрасывается при перезагрузке. Выключенная плата останется в нём до перезагрузки. Новая появится в течение минуты." }),
      h("p.hint", null, "Если платы не находятся (роутер не пропускает такие сообщения), выключите автопоиск в разделе ", sys, " и составьте список вручную."),
      h("div", null, h("button.btn", { type: "button", onclick: keep, disabled: busy, title: "Записать в devlist.json, чтобы пользоваться им без автопоиска" }, ico("dl"), "Сохранить как ручной список")));
  } else if (mode == "manual") {
    pill.className = "pill"; pill.textContent = "список вручную";
    b.append(h("p", { text: "Автопоиск выключен. Список хранится в файле devlist.json на этой плате: добавляйте и убирайте платы сами." }),
      h("p.hint", null, "Включить автопоиск можно в разделе ", sys, "."));
    if (S.set.id && JSON.stringify(fixMe(list)) != JSON.stringify(list))
      b.append(h("p.warn", null, list.some(me) ? "Сведения об этой плате в списке устарели (название, адрес или версия). " : "Этой платы нет в списке. ",
        h("button.btn.lnk", { type: "button", style: "height:auto;padding:0", onclick: () => { list = fixMe(list); draw(); how(); } }, "Исправить")));
  } else {
    pill.className = "pill mu"; pill.textContent = "";
    b.append(h("p.hint", { text: "Чтобы узнать, как составляется список, и править его, нужен вход." }),
      h("div", null, h("button.btn", { type: "button", onclick: () => IOT.login().then(load, () => {}) }, ico("user"), "Войти")));
  }
  $("#dvAdd").hidden = !manual();
}

function upd() {
  const bar = $("#dvBar");
  if (!bar) return;
  const d = dirty();
  bar.hidden = !manual();
  bar.classList.toggle("dirty", d);
  $("#dvSt").textContent = busy ? "Сохраняю…" : d ? "Есть несохранённые изменения" : list.length + " " + word(list.length, "плата", "платы", "плат") + " в списке";
  $("#dvSave").disabled = !d || busy;
  $("#dvUndo").hidden = !d || busy;
}

/* ---------- загрузка и проверка связи ---------- */
async function load() {
  if (busy || !$("#dvRows")) return;
  if (dirty()) { check(); return; }
  try {
    const r = await req("/devlist|");
    list = clean(pj(r.get("devlis")) || S.dev);
  } catch (e) { note(e.message, "er", 5000); }
  try {
    await req("/system|");  // настройки (режим автопоиска, ID и адрес этой платы) и версия прошивки
    mode = +S.set.udps ? "auto" : "manual";
  } catch (e) { if (!S.set.id) mode = null; }
  base = JSON.stringify(list);
  how();
  draw();
  check();
}
/* Своя запись в файле прошивка не обновляет: имя и адрес берём из настроек */
function fixMe(a) {
  const s = S.set;
  if (!s.id) return a;
  const mine = { wg: s.wg || "", ip: s.ip || IOT.host, id: s.id, name: s.name || "", status: false };
  if (+S.err.bver) mine.fv = +S.err.bver;
  const i = a.findIndex(me), out = a.slice();
  if (i < 0) out.unshift(mine); else out[i] = Object.assign({}, out[i], mine);
  return out;
}
async function check() {
  const gen = ++checking;
  net = {};
  draw();
  for (const d of list.slice()) {
    if (me(d) || !d.ip || gen != checking) continue;
    net[d.ip] = await probe(d.ip, false);
    if (gen == checking) draw();
  }
  if (gen == checking) { checking = 0; draw(); }
}

/* ---------- правка списка ---------- */
async function add() {
  const ipI = $("#dvIp"), nmI = $("#dvName"), msg = ipI.closest("[data-m]").querySelector(".msg");
  const ip = ipI.value.trim();
  msg.textContent = "";
  ipI.classList.remove("bad");
  const bad = t => { msg.textContent = t; ipI.classList.add("bad"); ipI.focus(); };
  if (!okIp(ip)) return bad("Нужен адрес вида 192.168.1.60");
  if (list.some(d => d.ip == ip)) return bad("Эта плата уже в списке");
  const btn = $("#dvAddB");
  btn.disabled = true;
  btn.lastChild.textContent = "Спрашиваю плату…";
  const r = await probe(ip, true);
  btn.disabled = false;
  btn.lastChild.textContent = "Добавить";
  const got = (r.list || []).find(x => x.ip == ip) || (r.list || [])[0] || {};
  if (got.id && list.some(d => d.id == got.id)) {
    if (!(await ask("Плата с ID " + got.id + " уже есть в списке (под другим адресом). Добавить ещё раз?", { ok: "Добавить" }))) return;
  }
  list.push({ wg: got.wg || S.set.wg || "", ip, id: got.id || "", name: nmI.value.trim() || got.name || ip, status: false, fv: got.fv || "" });
  net[ip] = r.ok ? { ok: true, ms: r.ms, full: r.full } : { ok: false };
  ipI.value = nmI.value = "";
  draw();
  if (!r.ok) note("Плата " + ip + " не ответила. Добавлена без ID и версии, проверьте адрес.", "", 6000);
  else if (!got.id) note("Плата ответила, но не прислала сведения о себе", "", 5000);
}
async function del(i) {
  const d = list[i];
  if (!(await ask("Убрать из списка плату «" + (d.name || d.ip) + "» (" + d.ip + ")? Сама плата не изменится.", { ok: "Убрать" }))) return;
  list.splice(i, 1);
  draw();
}
function undo() { list = JSON.parse(base); draw(); how(); }

/* Плата пишет присланный текст в devlist.json как есть и не отвечает: проверяем, прочитав файл обратно */
async function write(a) {
  const t = JSON.stringify(a.map(d => ({ wg: d.wg || "", ip: d.ip || "", id: d.id || "", name: d.name || "", status: false, fv: d.fv === "" || d.fv == null ? "" : +d.fv || d.fv })));
  if (new Blob([t]).size > 3500) throw new Error("Список слишком большой для платы. Уберите несколько плат.");
  await req("/tsil|" + t, { t: 30000 });
  await allowed();
  const r = await http("/devlist.json");
  const back = r.ok ? pj(await r.text()) : null;
  if (!back || JSON.stringify(back.map(d => d.ip)) != JSON.stringify(a.map(d => d.ip || ""))) throw new Error("Плата не записала список");
}
async function save() {
  if (busy || !dirty()) return;
  busy = true; draw();
  try {
    const a = fixMe(list);
    await write(a);
    list = a;
    base = JSON.stringify(list);
    await req("/devlist|").catch(() => {});  // свежий список и меню плат вверху
    note("Список сохранён", "ok", 4000);
  } catch (e) { note("Не сохранено: " + e.message, "er"); }
  busy = false; draw(); how();
}
async function keep() {
  if (!(await ask(["Записать найденные платы (" + list.length + ") в файл devlist.json?", "Этим списком плата будет пользоваться, если выключить автопоиск. Прежний ручной список заменится."], { ok: "Записать" }))) return;
  busy = true; how();
  try { await write(list); note("Список записан. Он заработает после выключения автопоиска.", "ok", 6000); }
  catch (e) { note("Не записано: " + e.message, "er"); }
  busy = false; how();
}

IOT.page({
  n: 30, id: "devices", title: "Устройства", icon: "devs", group: "Сервис",
  show(m, ctx) {
    el = m; busy = false; mode = null; net = {}; checking = 0;
    list = clean(S.dev); base = JSON.stringify(list);
    icons();
    build();
    how();
    draw();
    ctx.on("dev", () => { if (!dirty() && !busy && mode != "manual") { list = clean(S.dev); base = JSON.stringify(list); draw(); } });
    ctx.on("err", draw);
    if (IOT.isOpen()) load();
  },
  reload: load,
  dirty,
  leave() { checking = 0; }
});
})();
