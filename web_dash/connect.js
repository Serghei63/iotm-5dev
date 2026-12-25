/* Вкладка "Подключение", резервная копия платы, сохранение с подтверждением и проверки перед ним.
   Исходник. web_dash/pack.py добавляет его в build/scenario.js.gz. Связь со страницей (bundle.js) - через window.IOTM_APP:
   page, cfg, scn, set, wid, err - текущие данные, put - заменить их, tx - отправить сообщение плате, on - есть ли связь,
   layout - собрать layout.json, ip, name, boot, sleep, load. */
(function () {
"use strict";
var app = function () { return window.IOTM_APP };
function el(tag, cls, text, at) {
  var e = document.createElement(tag), k; if (cls) e.className = cls; if (text != null) e.textContent = text;
  for (k in at || {}) if (k in e && k !== "list") e[k] = at[k]; else e.setAttribute(k, at[k]);
  return e
}
var CSS = "#iotm-note{position:fixed;left:50%;bottom:1rem;transform:translateX(-50%);z-index:60;max-width:min(46rem,94vw);display:flex;gap:.75rem;align-items:flex-start;padding:.6rem .9rem;border-radius:.4rem;border:1px solid #d1d5db;border-left-width:5px;background:#fff;color:#374151;font-size:.9rem;line-height:1.35;box-shadow:0 4px 18px rgba(0,0,0,.2);white-space:pre-line}" +
  "#iotm-note.ok{border-left-color:#16a34a}#iotm-note.err{border-left-color:#dc2626}#iotm-note.wait{border-left-color:#2563eb}" +
  "#iotm-note button{border:1px solid #d1d5db;border-radius:.25rem;padding:0 .6rem;background:#f9fafb;white-space:nowrap}#iotm-note button:hover{background:#dbeafe}" +
  ".cn-g{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(19rem,100%),1fr));gap:1.25rem 2rem;text-align:left}" +
  ".cn-g h2{font-weight:700;color:#374151;border-bottom:1px solid #e5e7eb;padding-bottom:.2rem;margin-bottom:.6rem}" +
  ".cn-r{display:grid;grid-template-columns:minmax(0,2fr) minmax(0,3fr);gap:.5rem;align-items:center;margin-bottom:.5rem;font-size:.9rem}.cn-r>span{color:#6b7280;font-weight:700}" +
  ".cn-i{width:100%;height:2rem;border:2px solid #e5e7eb;border-radius:.25rem;background:#f9fafb;color:#374151;padding:0 .5rem;font-size:.9rem}.cn-i:focus{outline:none;background:#fff;border-color:#6366f1}.cn-i.bad{border-color:#dc2626}" +
  ".cn-p{display:flex;gap:.25rem}.cn-h{-webkit-text-security:disc}.cn-b{flex:none;border:1px solid #d1d5db;border-radius:.25rem;background:#f9fafb;color:#374151;padding:0 .6rem;height:2rem;font-size:.85rem}.cn-b:hover{background:#dbeafe}" +
  ".cn-t{font-size:.8rem;line-height:1.35;color:#6b7280;margin-bottom:.5rem}.cn-t.err{color:#dc2626;font-weight:700}.cn-c{display:flex;gap:.5rem;align-items:flex-start;font-size:.9rem;color:#374151;margin-bottom:.35rem;cursor:pointer}.cn-c input{margin-top:.2rem;flex:none}" +
  ".cn-w{display:flex;flex-wrap:wrap;gap:.3rem;margin-bottom:.5rem}.cn-s{display:inline-block;border-radius:.25rem;padding:.2rem .6rem;font-weight:700}" +
  ".cn-f{border:1px solid #c7d2fe;background:#eef2ff;border-radius:.4rem;padding:.6rem .75rem;margin-top:.5rem}.cn-save{margin:1.25rem 0 .75rem}";
function css() { if (!document.getElementById("cn-css")) { var s = el("style", "", CSS); s.id = "cn-css"; document.head.appendChild(s) } }

/* ---------- сообщение внизу страницы ---------- */
var noteTimer = 0;
function note(text, kind, ms, button) {
  css(); clearTimeout(noteTimer);
  var n = document.getElementById("iotm-note"); if (n) n.remove(); if (!text) return;
  n = el("div", kind || "", null, { id: "iotm-note", role: kind === "err" ? "alert" : "status" }); n.appendChild(el("span", "", text));
  if (button) { var b = el("button", "", button.text, { type: "button" }); b.onclick = function () { note(); button.go() }; n.appendChild(b) }
  if (kind !== "wait") { var x = el("button", "", "×", { type: "button", title: "Закрыть" }); x.onclick = function () { note() }; n.appendChild(x) }
  document.body.appendChild(n); if (ms) noteTimer = setTimeout(note, ms)
}

/* ---------- несохранённые изменения ---------- */
var base = null, touched = false, leaving = 0, waking = 0, LEAVE = "Изменения не сохранены. Уйти со страницы и потерять их?";
var PAGES = { "/config|": ["cfg", "scn"], "/connection|": ["set"], "/system|": ["set"] };
function snap() {
  var a = app(), o = {}; (PAGES[a.page()] || []).forEach(function (k) {
    o[k] = k === "scn" ? String(a.scn()) : JSON.stringify(a[k](), function (p, v) { return p === "show" || p === "customModifiers" && !(v && v.length) ? void 0 : v })
  }); return o
}
/* страница получила данные с платы (1) или уходит с них (0) */
window.IOTM_BASE = function (on) {
  if (on && dirty()) return;
  base = on && PAGES[app().page()] ? { page: app().page(), was: snap(), set: JSON.parse(JSON.stringify(app().set() || {})), hash: location.hash } : null;
  touched = false;
  if (base) { var b = base; setTimeout(function () { if (base === b && !touched) b.was = snap() }, 400) }  // поля страницы сами приводят значения к своему виду
};
["input", "change", "click", "keydown"].forEach(function (e) { document.addEventListener(e, function () { touched = true }, true) });
function dirty() {
  if (!base || !app() || base.page !== app().page()) return false;
  var now = snap(); return Object.keys(now).some(function (k) { return now[k] !== base.was[k] })
}
window.IOTM_DIRTY = dirty;
window.IOTM_HOLD = function () { return !!job || dirty() || !!window.IOTM_SLEEP || Date.now() < waking };  // связи нет, но страницу убирать нельзя
/* связь с платой восстановилась. true - данные с неё не запрашивать: они затёрли бы то, что ещё не сохранено */
window.IOTM_KEEP = function () {
  if (job) return true;
  if (!dirty()) { base = null; return false }  // данные придут заново, прежние с ними сравнивать нельзя
  note("Связь восстановлена. Изменения на странице ещё не сохранены.", "ok", 6000); return true
};
if (app() && app().ready()) app().load();  // данные пришли раньше, чем загрузился этот файл
window.addEventListener("beforeunload", function (e) { if (Date.now() - leaving > 3000 && (job || dirty())) { e.preventDefault(); e.returnValue = "" } });
document.addEventListener("click", function (e) {
  var a = e.target && e.target.closest && e.target.closest("a[href]"); if (!a || a.hasAttribute("download") || a.target === "_blank" || e.button || a.hash && a.hash === location.hash) return;
  if (!dirty()) return;
  if (confirm(LEAVE)) { leaving = Date.now(); base = null; return }
  e.preventDefault(); e.stopImmediatePropagation()
}, true);
/* другая плата в списке наверху страницы */
document.addEventListener("change", function (e) {
  var s = e.target; if (!s || s.tagName !== "SELECT" || !s.closest("header") || !job && !dirty()) return;
  if (confirm(job ? "Сохранение ещё не закончилось. Прервать его и перейти к другой плате?" : "Изменения не сохранены. Перейти к другой плате и потерять их?")) { base = null; return }
  Array.from(s.options).forEach(function (o) { if (String(o.value) === String(app().ws())) o.selected = true }); e.stopImmediatePropagation()
}, true);
/* кнопка браузера "Назад". true - остаёмся на прежней странице */
var held = false;
window.IOTM_BACK = function (page) {
  if (held && page === app().page()) { held = false; return true }
  if (page === app().page() || !dirty()) return false;
  if (confirm(LEAVE)) { base = null; return false }
  held = true; location.hash = base.hash; return true
};

/* ---------- сохранение по шагам ---------- */
/* Плата отвечает issave на каждую запись. Следом шлём /tst|: старая прошивка issave не знает, но на /tst| ответит */
var job = null, TITLES = { layout: "виджеты", config: "элементы", scenario: "сценарий", settings: "настройки", dash: "панель" };
var full = 0;
/* Сообщение WebSocket плата держит в памяти целиком и больше 15 КБ не примет. Поэтому крупное уходит обычной загрузкой файла:
   она идёт частями. Старая прошивка не знает /apply|, без которого загруженное не начнёт действовать, для неё предел больше */
function wsLimit() { return window.IOTM_FW && sameHost() ? 4000 : 14000 }
var FILES = { layout: ["/tuoyal|", "/layout.json"], config: ["/gifnoc|", "/config.json"], scenario: ["/oiranecs|", "/scenario.txt"], settings: ["/sgnittes|", "/settings.json"] };
function sameHost() { return app().self() }  // первая в списке - плата, с которой открыта эта страница. Её адрес в списке может быть другим
function upload(name, text) {
  var f = new FormData(); f.append("data", new Blob([text]), name);
  return fetch("/edit", { method: "POST", body: f, credentials: "same-origin" }).then(function (r) { if (!r.ok) throw Error(r.status) })
}
function step(what, text) { return { what: what, text: text } }
var KEPT = "Изменения остались на странице, сохраните их ещё раз.";
/* fail - что сделать при неудаче, hint - что посоветовать */
function save(steps, done, fail, hint) {
  if (job) return note("Предыдущее сохранение ещё не закончилось", "wait", 3000);
  job = { steps: steps, i: 0, done: done, fail: fail, hint: hint || KEPT, ws: app().ws(), page: app().page(), base: base, sent: base ? snap() : {}, set: JSON.stringify(app().set()) }; job.watch = setInterval(function () {
    if (app().ws() !== job.ws) lost(OTHER); else if (!app().on()) lost("Связь с платой прервалась"); else if (Date.now() > job.until) lost("Плата не ответила")
  }, 500); go()
}
function stop() { clearInterval(job.watch); var j = job; job = null; return j }
var OTHER = "Выбрана другая плата", ackFrom = {}, KEY = { config: "cfg", scenario: "scn", settings: "set" };
function failed(j) { if (j.fail && app().ws() === j.ws && app().page() === j.page) j.fail() }
function lost(why) { var j = stop(); note(why + ", сохранилось не всё. " + (why === OTHER ? "" : j.hint), "err"); failed(j) }
/* дальше не идём: сценарий под новые элементы вместе со старой конфигурацией работать не будет */
function refused(why) { var j = stop(); note("Плата не смогла записать: " + TITLES[j.steps[j.i].what] + ". " + (why || "Возможно, не хватает места или памяти.") + " " + j.hint, "err"); failed(j) }
function go() {
  var s = job.steps[job.i], j = job;
  if (app().ws() !== job.ws) return lost(OTHER);
  if (!s) {
    stop();
    // сохранённым считаем отправленное: пока шла запись, на странице могли напечатать ещё
    if (base && base === j.base) j.steps.forEach(function (x) { var k = KEY[x.what]; if (k in base.was) base.was[k] = j.sent[k]; if (k === "set") base.set = JSON.parse(j.set) });
    note("Сохранено", "ok", 4000); if (j.done) j.done(); return
  }
  note("Сохраняю: " + TITLES[s.what] + "…", "wait"); job.ack = null; job.auth = job.apply = false; job.until = Date.now() + 45000;
  var size = new Blob([s.text]).size, big = s.what === "dash" || s.what !== "settings" && size > wsLimit();
  if (s.what === "settings" && size > 4000) return refused("Они длиннее 4 КБ, после перезагрузки плата не сможет их прочитать.");
  if (big && FILES[s.what] && !sameHost()) return refused("Объём слишком большой. Откройте страницу самой этой платы.");
  if (big) {
    job.until = Date.now() + 120000;
    return void upload(s.what === "dash" ? "/dash.json" : FILES[s.what][1], s.text).then(function () {
      if (job !== j) return; if (s.what !== "scenario") return next();
      job.apply = true; if (!app().tx("/apply|") || !app().tx("/tst|")) lost("Связь с платой прервалась")  // сценарий уже на плате, осталось применить его
    }, function (e) { if (job === j) /^40[13]$/.test(e.message) ? lost("Вход не выполнен") : e instanceof TypeError ? lost("Связь с платой прервалась") : refused() })
  }
  if (!app().tx(FILES[s.what][0] + s.text) || !app().tx("/tst|")) lost("Связь с платой прервалась")
}
function next() { job.i++; go() }
window.IOTM_SAVED = function (text) {
  var a; try { a = JSON.parse(text) } catch (e) { return } ackFrom[app().ws()] = 1;
  if (job && job.steps[job.i] && a.what === job.steps[job.i].what) { job.ack = !!a.ok; if (job.tst === job.i) answered() }
  else if (!a.ok) note("Плата не смогла записать: " + (TITLES[a.what] || a.what), "err")
};
/* текстовые ответы платы */
window.IOTM_TXT = function (t) {
  if (t === "/full|") { full = 1; return note("Плата не принимает больше страниц: открыто уже три. Закройте лишние вкладки, и эта подключится сама.", "err") }
  if (!job) return;
  if (t === "/authreq|") { job.auth = true; job.until = Date.now() + 180000; note("Чтобы сохранить, нужны логин и пароль веб-интерфейса", "wait", 0, { text: "Отмена", go: function () { window.IOTM_NOAUTH() } }) }
  if (t === "/authfail|") return window.IOTM_NOAUTH();
  if (t === "/authok|" && job.auth) go();
  if (t === "/tstr|" && !job.auth) {
    if (job.ack !== null) return answered(); if (job.apply) return next();
    // issave браузер читает дольше, чем короткий текст, поэтому он может оказаться позади
    var j = job, i = job.tst = job.i; if (ackFrom[job.ws] || window.IOTM_FW && sameHost()) return;
    // если его нет совсем, прошивка старая
    setTimeout(function () { if (job === j && job.i === i) answered() }, 700)
  }
};
window.IOTM_NOAUTH = function () { if (job && job.auth) lost("Вход не выполнен") };
function answered() { if (job.ack === false) refused(); else next() }

/* ---------- проверки перед сохранением ---------- */
var GPIO = ["ButtonIn", "ButtonOut", "Pwm8266", "Pwm32", "Dht1122t", "Dht1122h", "Ds18b20", "Impulse", "Multitouch", "Buzzer", "IoTServo", "IoTWiegand", "BurstFireSSR", "Dimmer8266", "Sonar", "Encoder", "Ws2812b", "FreqMeterF", "Mhz19pwm", "DS2401", "IRremote", "RCswitch"];
var ONEPIN = ["Ds18b20", "Dht1122t", "Dht1122h", "Ds2423a", "Ds2423b"];  // на одном пине у них обычно несколько элементов
function gpio(i) {
  if (GPIO.indexOf(i.subtype) < 0) return [];
  var r = {}; Object.keys(i).forEach(function (k) {
    if (!/^(pin|pins|gatePin|zcPin|zc|triac|pinTrig|pinEcho|pinTx|pinRx|pinD0|pinD1)$/.test(k)) return;
    String(i[k]).split(",").forEach(function (v) { v = v.trim(); if (/^\d+$/.test(v)) r[Number(v)] = /^zc/.test(k) })  // датчик нуля у диммеров бывает общим
  }); return r
}
function problems(cfg) {
  var bad = [], warn = [], seen = {}, pins = {}, board = String((app().err() || {}).bn || ""), e8 = /^esp82/.test(board), e32 = /^esp32(_|cam)/.test(board);
  cfg.forEach(function (i, n) {
    var id = String(i.id == null ? "" : i.id), who = "«" + (id || i.descr || "строка " + (n + 1)) + "»";
    if (!id) bad.push("у элемента " + who + " (" + i.subtype + ") не заполнен ID");
    else if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(id)) warn.push("ID " + who + ": нужны латинские буквы, цифры и _, первой должна быть буква. В сценарии такой элемент не найти");
    if (id && seen[id]) bad.push("ID " + who + " у нескольких элементов: сценарий и панель увидят только первый"); seen[id] = 1;
    Object.keys(i).forEach(function (k) { if (typeof i[k] === "string" && i[k].indexOf("}") >= 0) bad.push(who + ": знак } в поле " + k + " обрывает описание элемента") });
    var own = gpio(i); Object.keys(own).map(Number).forEach(function (p) {
      if ((e8 || e32) && p >= 6 && p <= 11 && (e32 || p !== 9 && p !== 10)) bad.push(who + ": пин " + p + " занят памятью платы, плата с ним зависнет");
      if (e8 && p > 16 && p < 100) bad.push(who + ": пина " + p + " у ESP8266 нет");
      if (e8 && (p === 1 || p === 3)) warn.push(who + ": пин " + p + " занят Serial портом");
      if (e8 && [0, 2, 15].indexOf(p) >= 0) warn.push(who + ": пин " + p + " участвует в запуске платы, внешняя схема может помешать ей включиться");
      if (!own[p]) (pins[p] = pins[p] || []).push(i)
    })
  });
  Object.keys(pins).forEach(function (p) {
    var l = pins[p]; if (l.length < 2 || l.every(function (i) { return ONEPIN.indexOf(i.subtype) >= 0 && i.subtype.slice(0, 5) === l[0].subtype.slice(0, 5) })) return;
    warn.push("пин " + p + " у нескольких элементов: " + l.map(function (i) { return i.id }).join(", "))
  });
  return { bad: bad, warn: warn }
}
/* ошибка сценария: плата выполняет только то, что выше неё */
function scenarioError(text, cfg) {
  var S = window.IOTM_SCN; if (!S || !String(text).trim()) return "";
  try {
    var e = S.check(S.lex(text), cfg).filter(function (x) { return x.level === "err" })[0];
    return e ? "строка " + (text.slice(0, e.s).split("\n").length) + ": " + e.m : ""
  } catch (x) { return "" }
}
function list(a) { return a.slice(0, 8).map(function (x) { return "• " + x }).join("\n") + (a.length > 8 ? "\n• и ещё " + (a.length - 8) : "") }
/* о том, что было на плате и раньше, не напоминаем, иначе предупреждение появлялось бы при каждом сохранении */
function agree(cfg, scn) {
  var p = problems(cfg), s = scenarioError(scn, cfg), t = "", was = base && base.was.cfg ? problems(JSON.parse(base.was.cfg)) : null;
  if (was) ["bad", "warn"].forEach(function (k) { p[k] = p[k].filter(function (w) { return was[k].indexOf(w) < 0 }) });
  if (s) p.bad.push("ошибка в сценарии, " + s + ". Всё, что ниже неё, работать не будет");
  if (p.bad.length) t = "Найдены ошибки:\n" + list(p.bad);
  if (p.warn.length) t += (t ? "\n\n" : "") + "Обратите внимание:\n" + list(p.warn);
  return !t || confirm(t + "\n\nСохранить всё равно?")
}

/* ---------- кнопки "Сохранить" всех страниц ---------- */
function layoutText() { return JSON.stringify(app().layout()) }
function cfgSteps() {
  var cfg = app().cfg(); cfg.forEach(window.WM); var l = layoutText();
  return [step("layout", l), step("config", JSON.stringify(cfg, function (k, v) { return k === "show" ? void 0 : v })), step("scenario", app().scn())]
}
function setReady() { var ok = Object.keys(app().set() || {}).length > 5; if (!ok) alert("Настройки с платы ещё не получены. Обновите страницу."); return ok }
window.IOTM_SAVE = function (kind, done) {
  if (kind === "config") { var cfg = app().cfg(); cfg.forEach(window.WM); if (agree(cfg, app().scn())) save(cfgSteps(), done); return }
  if (!setReady()) return;
  app().name(app().set().name);
  var steps = [step("settings", JSON.stringify(app().set()))];
  if (kind === "mqtt") steps.unshift(step("layout", layoutText()));  // префикс MQTT входит в адреса виджетов
  save(steps, function () { if (kind === "mqtt") app().tx("/mqtt|"); if (done) done() })
};
/* новому элементу - первый свободный номер */
window.IOTM_ID = function (id, cfg) { var n = 1, has = {}; cfg.forEach(function (i) { has[i.id] = 1 }); while (has[id + n]) n++; return id + n };

/* ---------- скрытая вкладка освобождает место другим ---------- */
var hideTimer = 0;
function hideCheck() { if (!document.hidden || app().page() === "/edit|") return; if (job || dirty()) { hideTimer = setTimeout(hideCheck, 30000); return } window.IOTM_SLEEP = true; app().sleep(true) }
document.addEventListener("visibilitychange", function () {
  clearTimeout(hideTimer); if (!app()) return;
  if (document.hidden) hideTimer = setTimeout(hideCheck, 30000);
  else if (window.IOTM_SLEEP) { window.IOTM_SLEEP = false; waking = Date.now() + 20000; app().sleep(false) }
});

/* ---------- плата сообщает о своих бедах ---------- */
var told = {};
setInterval(function () {
  if (!app() || job) return; if (full && app().on() && ++full > 2) { full = 0; note() }  // место освободилось
  var e = app().err() || {}, safe = e.bver ? Number(e.safe) : Number(window.IOTM_SAFE);
  if (!safe) told.safe = 0; else if (!told.safe) {
    told.safe = 1; note("Плата несколько раз подряд не смогла запуститься и работает в безопасном режиме: элементы и сценарий не загружены, сами файлы целы. Исправьте конфигурацию или сценарий и сохраните: плата применит их сразу.", "err")
  }
  if (e.bver && !e.scn) told.scn = ""; else if (e.scn && e.scn !== told.scn) { told.scn = e.scn; note("Ошибка в сценарии " + e.scn, "err") }
}, 2000);

/* ---------- резервная копия ---------- */
var GROUPS = [
  { k: "cfg", t: "Элементы, сценарий и панель" },
  { k: "net", t: "Сеть Wi-Fi и точка доступа", r: /^(routerssid|routerpass|apssid|appass|wifirep_.*)$/ },
  { k: "mqtt", t: "MQTT", r: /^mqtt(Server|Port|Prefix|User|Pass)$/ },
  { k: "etc", t: "Название, время, вход и прочее" }];
var OWN = /^(id|ip|root)$/;  // это у каждой платы своё
function groupOf(key) { if (OWN.test(key)) return ""; for (var i = 1; i < 3; i++) if (GROUPS[i].r.test(key)) return GROUPS[i].k; return "etc" }
function pick(set, sel) { var o = {}; Object.keys(set || {}).forEach(function (k) { if (sel[groupOf(k)]) o[k] = set[k] }); return o }
function getText(name) { return fetch(name, { cache: "no-store", credentials: "same-origin" }).then(function (r) { return r.ok ? r.text() : null }, function () { return null }) }
/* старая прошивка не присылает сценарий на эту страницу, тогда берём файлом. null - получить не удалось */
function boardScenario() { return window.IOTM_SCNOK ? Promise.resolve(app().scn()) : sameHost() ? getText("/scenario.txt") : Promise.resolve(null) }

function backup(sel) {
  var a = app(), s = a.set() || {}, d = new Date(), two = function (n) { return (n < 10 ? "0" : "") + n };
  var b = { mark: "iotm-backup", ver: 1, name: s.name || "", date: d.getFullYear() + "-" + two(d.getMonth() + 1) + "-" + two(d.getDate()) + " " + two(d.getHours()) + ":" + two(d.getMinutes()), board: (a.err() || {}).bn || "", fw: (a.err() || {}).bver || "" };
  var set = pick(s, sel); if (Object.keys(set).length) b.settings = set;
  var ready = Promise.resolve([null, null]), miss = "";
  if (sel.cfg) {
    b.config = JSON.parse(JSON.stringify(a.cfg(), function (k, v) { return k === "show" ? void 0 : v }));
    ready = Promise.all([boardScenario(), sameHost() ? getText("/dash.json") : null])
  }
  return ready.then(function (t) {
    if (t[0] !== null) b.scenario = t[0]; else if (sel.cfg) miss = "Плата не отдала сценарий, в копии его нет. Сохраните его на странице «Конфигуратор» кнопкой «Экспорт конфигурации».";
    if (sel.cfg && !sameHost()) miss += (miss ? " " : "") + "Панели в копии нет: её можно сохранить, только открыв страницу самой этой платы.";
    try { if (t[1]) b.dash = JSON.parse(t[1]) } catch (e) { }
    return { miss: miss, name: ("iotm-" + (b.name || "плата") + "-" + b.date.slice(0, 10)).replace(/[\\\/:*?"<>|\s]+/g, "_") + ".json", text: JSON.stringify(b, null, 1), b: b }
  })
}
function download(f) { var a = el("a", "", "", { download: f.name }); a.href = URL.createObjectURL(new Blob([f.text], { type: "application/json" })); document.body.appendChild(a); a.click(); setTimeout(function () { URL.revokeObjectURL(a.href); a.remove() }, 1000) }

/* понимает копию платы, файл кнопки "Экспорт конфигурации" и отдельные config.json и settings.json */
function parse(text) {
  text = String(text).replace(/^﻿/, ""); var i = text.indexOf("scenario=>"), b, r = {};
  try { b = JSON.parse(i >= 0 ? text.slice(0, i) : text) } catch (e) { throw Error("Файл повреждён или это не копия платы") }
  if (i >= 0 && b.mark === "iotm") {
    var j = text.slice(0, i);  // раньше экспорт портил знаки & < >: если ни одного из них нет в чистом виде, а замены есть, возвращаем
    if (/&(amp|lt|gt);/.test(j) && !/[<>]|&(?!(amp|lt|gt);)/.test(j)) b = JSON.parse(j.replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&amp;/g, "&"));
    r.config = b.config; r.scenario = text.slice(i + 10)
  }
  else if (b && b.mark === "iotm-backup") r = b;
  else if (Array.isArray(b) && b.length && b.every(function (x) { return x && x.subtype })) r.config = b;
  else if (b && typeof b === "object" && "mqttServer" in b && "routerssid" in b) r.settings = b;
  else throw Error("Это не копия платы");
  if (r.config && (!Array.isArray(r.config) || !r.config.every(function (x) { return x && typeof x === "object" && x.subtype }))) throw Error("Список элементов в файле повреждён");
  if (r.settings && (typeof r.settings !== "object" || Array.isArray(r.settings))) throw Error("Настройки в файле повреждены");
  if (r.dash && !(typeof r.dash === "object")) delete r.dash;
  if (!r.config && !r.settings) throw Error("В файле нет ни элементов, ни настроек");
  return r
}
/* импорт на странице "Конфигуратор": из любого файла берутся только элементы и сценарий */
window.IOTM_IMPORT = function (text) {
  var b; try { b = parse(text); if (!b.config) throw Error("В файле нет элементов. Настройки восстанавливаются на странице «Подключение».") } catch (e) { note(e.message, "err"); return null }
  return confirm("Заменить элементы и сценарий на странице? На плату они попадут после кнопки «Сохранить».") ? { config: b.config, scenario: b.scenario == null ? app().scn() : b.scenario } : null
};
/* что из групп есть в файле */
function inside(b) { var o = { cfg: !!b.config }; Object.keys(b.settings || {}).forEach(function (k) { var g = groupOf(k); if (g) o[g] = true }); return o }
function nets(v) { return (Array.isArray(v) ? v : [v]).filter(function (x) { return x }).join(", ") }

/* ошибки в настройках подключения: f - поле, m - что не так */
function setProblems(s) {
  var r = [], list = function (v) { return (Array.isArray(v) ? v : [v]).map(function (x) { return x == null ? "" : String(x) }) }, p = list(s.routerpass);
  if (s.appass && String(s.appass).length < 8) r.push({ f: "appass", m: "Пароль точки доступа короче 8 знаков, с таким она включится без пароля. Сделайте его длиннее или оставьте поле пустым." });
  if (!String(s.apssid || "").trim()) r.push({ f: "apssid", m: "У точки доступа нет названия." });
  list(s.routerssid).forEach(function (n, i) { if (n && p[i] && p[i].length < 8) r.push({ m: "Пароль сети «" + n + "» короче 8 знаков, с таким подключиться нельзя." }) });
  if (s.mqttServer && !(Number(s.mqttPort) > 0 && Number(s.mqttPort) < 65536)) r.push({ f: "mqttPort", m: "Порт MQTT: нужно число от 1 до 65535, обычно 1883." });
  String(s.safePins || "").split(/[,; ]+/).forEach(function (x) {
    if (!x) return; var m = /^(\d+)=([01])$/.exec(x);
    if (!m || +m[1] > 39 || (+m[1] >= 6 && +m[1] <= 11)) r.push({ f: "safePins", m: "Выходы при сбое: «" + x + "» - нужно номер вывода=0 или 1, например 12=1. Выводы 6-11 заняты flash." })
  });
  return r
}
function restore(b, sel, done) {
  if (sel.cfg && b.scenario == null) return boardScenario().then(function (t) {
    if (t === null) return note("В файле нет сценария, а с платы его получить не удалось. Чтобы не потерять его, откройте «Конфигуратор», импортируйте файл там и сохраните.", "err");
    restore(Object.assign({}, b, { scenario: t }), sel, done)
  });
  var a = app(), old = [a.cfg(), a.scn(), a.set()], set = Object.assign({}, a.set(), pick(b.settings, sel)), steps = [], odd = [], nodash = "";
  if (sel.net) {
    if (!("routerpass" in b.settings) && JSON.stringify(set.routerssid) !== JSON.stringify(a.set().routerssid)) { set.routerpass = ""; odd.push("В копии нет пароля сети «" + nets(set.routerssid) + "».") }
    if (!nets(set.routerssid)) odd.push("В копии не указана сеть Wi-Fi. Плата не подключится к роутеру и включит свою точку доступа.")
  }
  if (sel.net || sel.mqtt) setProblems(set).forEach(function (x) { odd.push(x.m) });
  if (odd.length && !confirm("Проверьте настройки из копии:\n" + list(odd) + "\n\nВосстановить всё равно?")) return;
  if (sel.cfg) {
    if (!(a.wid() || []).length) return note("Список виджетов с платы ещё не получен. Подождите несколько секунд и повторите.", "err");
    b.config.forEach(window.WM);
    var scn = b.scenario; if (!agree(b.config, scn)) return;
    a.put(JSON.parse(JSON.stringify(b.config)), scn, set); steps = cfgSteps();
    if (b.dash) if (sameHost()) steps.push(step("dash", JSON.stringify(b.dash))); else nodash = " Панель не восстановлена: для этого откройте страницу самой этой платы."
  } else a.put(null, null, set);
  if (sel.mqtt && !sel.cfg) steps.unshift(step("layout", layoutText()));
  if (sel.net || sel.mqtt || sel.etc) steps.push(step("settings", JSON.stringify(set)));  // последними: плата без сети начнёт подключаться сразу
  save(steps, function () {
    a.name(set.name); done();
    if (sel.net || sel.etc) reboot("Восстановлено. Настройки сети и часть остальных начнут действовать после перезагрузки." + (!sel.net ? "" : nets(set.routerssid) ? " Плата подключится к сети «" + nets(set.routerssid) + "», её адрес может измениться." : " Плата включит точку доступа «" + (set.apssid || "") + "».") + nodash);
    else { if (sel.mqtt) a.tx("/mqtt|"); if (nodash) note("Восстановлено." + nodash, "ok") }
  }, function () { a.put(old[0], old[1], old[2]); if (a.on()) a.load() }, "Восстановите копию ещё раз.")
}
function reboot(text) { note(text, "ok", 0, { text: "Перезагрузить", go: function () { leaving = Date.now(); app().boot() } }) }

/* ---------- вкладка "Подключение" ---------- */
window.IOTM_NET = function (ctx) {
  css(); var t = ctx, root = el("div", "my-4 crd"), grid = el("div", "cn-g"), fields = [], rows = [], last = null, shown = null;
  function section(title, hint) { var s = el("section"); s.appendChild(el("h2", "", title)); if (hint) s.appendChild(el("p", "cn-t", hint)); grid.appendChild(s); return s }
  function row(to, label, node) { var r = el("label", "cn-r"); r.appendChild(el("span", "", label)); r.appendChild(node); to.appendChild(r); return r }
  function text(at) { return el("input", "cn-i", null, Object.assign({ type: "text", autocomplete: "off", spellcheck: false, autocapitalize: "off" }, at)) }
  /* пароль - обычное поле со скрытыми знаками: в настоящее поле пароля браузер подставил бы свой */
  function secret(inp) {
    var w = el("div", "cn-p"), b = el("button", "cn-b", "👁", { type: "button", title: "Показать или скрыть" }); inp.classList.add("cn-h");
    b.onclick = function (e) { e.preventDefault(); inp.classList.toggle("cn-h") }; w.appendChild(inp); w.appendChild(b); return w
  }
  function bind(to, label, key, at, hide) {
    var i = text(at); i.oninput = function () { t[0][key] = i.value; mark() }; fields.push([i, key]); row(to, label, hide ? secret(i) : i); return i
  }
  root.appendChild(el("h1", "crd-hdr", "Подключение")); root.appendChild(grid);

  var dev = section("Устройство"); bind(dev, "Название", "name", { maxLength: 60 }); bind(dev, "Сервер обновления", "serverip", { placeholder: "http://адрес" });
  var own = el("p", "cn-t"); dev.appendChild(own);

  var wifi = section("Сеть Wi-Fi"), wrong = el("p", "cn-t err", "Пароль сети не подошёл"), nl = el("div"), found = el("div", "cn-w"), tools = el("div", "cn-w"), dl = el("datalist", "", null, { id: "cn-ssid" });
  wifi.appendChild(wrong); wifi.appendChild(nl); wifi.appendChild(dl);
  var scan = el("button", "cn-b", "Найти сети", { type: "button" }), more = el("button", "cn-b", "+ Запасная сеть", { type: "button", title: "Плата подключится к той сети, которая доступна" });
  tools.appendChild(scan); tools.appendChild(more); wifi.appendChild(tools); wifi.appendChild(found);
  var scanning = 0;
  scan.onclick = function () { scanning = Date.now(); scan.textContent = "Ищу…"; scan.disabled = true; t[4](); setTimeout(function () { scan.textContent = "Найти сети"; scan.disabled = false }, 8000); showFound() };
  more.onclick = function () { rows.push(["", ""]); write(); drawNets(); last = rows.length - 1 };
  function read() {
    var s = t[0] || {}, a = Array.isArray(s.routerssid) ? s.routerssid : [s.routerssid], p = Array.isArray(s.routerpass) ? s.routerpass : [s.routerpass];
    return a.map(function (n, i) { return [n == null ? "" : String(n), p[i] == null ? "" : String(p[i])] })
  }
  function write() {
    var one = rows.length < 2; t[0].routerssid = one ? rows[0][0] : rows.map(function (r) { return r[0] }); t[0].routerpass = one ? rows[0][1] : rows.map(function (r) { return r[1] }); mark()
  }
  function drawNets() {
    nl.textContent = ""; shown = JSON.stringify(rows);
    rows.forEach(function (r, n) {
      var a = text({ maxLength: 32 }), p = text({ maxLength: 64 }); a.setAttribute("list", "cn-ssid"); a.value = r[0]; p.value = r[1];
      a.onfocus = p.onfocus = function () { last = n }; a.oninput = function () { r[0] = a.value; keep() }; p.oninput = function () { r[1] = p.value; keep() };
      var w = a; if (rows.length > 1) { w = el("div", "cn-p"); var x = el("button", "cn-b", "×", { type: "button", title: "Убрать сеть" }); x.onclick = function (e) { e.preventDefault(); rows.splice(n, 1); write(); drawNets() }; w.appendChild(a); w.appendChild(x) }
      row(nl, rows.length > 1 ? "Сеть " + (n + 1) : "Название сети", w); row(nl, "Пароль", secret(p))
    });
    function keep() { shown = JSON.stringify(rows); write() }
  }
  function showFound() {
    var names = Object.keys(t[2] || {}).map(function (k) { return t[2][k] }).filter(function (n) { return n && !/^Scan?ning/.test(n) });
    dl.textContent = ""; names.forEach(function (n) { dl.appendChild(el("option", "", null, { value: n })) });
    found.textContent = ""; if (!scanning) return;
    names.forEach(function (n) {
      var b = el("button", "cn-b", n, { type: "button" }); b.onclick = function () {
        var i = last != null && rows[last] ? last : Math.max(0, rows.findIndex(function (r) { return !r[0] })); if (rows[i][0] !== n) rows[i] = [n, ""]; write(); drawNets(); nl.querySelectorAll("input")[i * 2 + 1].focus()
      }; found.appendChild(b)
    });
    if (!names.length) found.appendChild(el("span", "cn-t", "Пока ничего не найдено"))
  }

  var ap = section("Точка доступа платы", "Плата включает её сама, когда не может подключиться к сети. Адрес платы тогда 192.168.4.1");
  bind(ap, "Название", "apssid", { maxLength: 32 }); bind(ap, "Пароль", "appass", { maxLength: 63, placeholder: "без пароля" }, true);

  var mq = section("MQTT"), st = el("span", "cn-s"); row(mq, "Состояние", st);
  bind(mq, "Сервер", "mqttServer", { placeholder: "не используется" }); bind(mq, "Порт", "mqttPort", { inputMode: "numeric", maxLength: 5 }); bind(mq, "Префикс", "mqttPrefix"); bind(mq, "Пользователь", "mqttUser"); bind(mq, "Пароль", "mqttPass", {}, true);

  var sf = section("Выходы при сбое", "Если плата пять раз подряд перезагрузилась из-за сбоя, она запускается без конфигурации и сценария, и выходами никто не управляет. Эти выводы она тогда выставит сама. Например, 12=1 - на GPIO12 высокий уровень. Для фазового диммера вентилятора это держит симистор открытым, то есть полная скорость.");
  bind(sf, "Выводы", "safePins", { placeholder: "12=1, 13=0" });

  var btn = el("button", "btn-lg cn-save", "Сохранить", { type: "button" }); root.appendChild(btn);
  function mark() { btn.classList.toggle("animate-pulse", dirty()) }
  function wrongFields() {
    var r = setProblems(t[0]); fields.forEach(function (f) { f[0].classList.toggle("bad", r.some(function (x) { return x.f === f[1] })) });
    return r.map(function (x) { return x.m })
  }
  btn.onclick = function () {
    if (!setReady()) return; var bad = wrongFields(); if (bad.length) return alert(bad.join("\n"));
    var s = t[0], was = base && base.set || {}, diff = function (g) { return Object.keys(s).some(function (k) { return groupOf(k) === g && JSON.stringify(s[k]) !== JSON.stringify(was[k]) }) };
    if (/^\d+$/.test(s.mqttPort)) s.mqttPort = Number(s.mqttPort);
    rows = rows.filter(function (r, i) { return r[0] || !i }); write(); drawNets();
    var net = diff("net"); window.IOTM_SAVE(diff("mqtt") ? "mqtt" : "settings", function () { mark(); if (net) reboot("Сохранено. Новые настройки Wi-Fi начнут действовать после перезагрузки.") })
  };

  /* резервная копия */
  var cp = section("Резервная копия", "Вся плата в одном файле: для запаса или чтобы перенести настройки на другую плату. В файле есть пароли, не передавайте его посторонним."), sel = {}, boxes = el("div"), act = el("div", "cn-w"), box = el("div");
  function checks(to, has, on) {
    var r = {}; GROUPS.forEach(function (g) {
      if (has && !has[g.k]) return; var l = el("label", "cn-c"), c = el("input", "", null, { type: "checkbox" }); c.checked = r[g.k] = !on || on[g.k] !== false;
      c.onchange = function () { r[g.k] = c.checked }; l.appendChild(c); l.appendChild(el("span", "", g.t)); to.appendChild(l)
    }); return r
  }
  sel = checks(boxes); cp.appendChild(boxes); cp.appendChild(act); cp.appendChild(box);
  var out = el("button", "cn-b", "Скачать копию", { type: "button" }), inp = el("input", "", null, { type: "file", accept: ".json,.txt,application/json", hidden: true }), inb = el("button", "cn-b", "Восстановить из файла", { type: "button" });
  act.appendChild(out); act.appendChild(inb); act.appendChild(inp);
  out.onclick = function () {
    if (!setReady()) return; if (!sel.cfg && !sel.net && !sel.mqtt && !sel.etc) return note("Отметьте, что сохранить в копию", "err", 4000);
    if (dirty() && !confirm("На странице есть несохранённые изменения, они попадут в копию. Продолжить?")) return;
    backup(sel).then(function (f) { download(f); note("Копия скачана: " + f.name + (f.miss ? "\n" + f.miss : ""), f.miss ? "err" : "ok", f.miss ? 0 : 6000) })
  };
  inb.onclick = function () { inp.value = ""; inp.click() };
  inp.onchange = function () {
    var f = inp.files[0]; box.textContent = ""; if (!f) return;
    var r = new FileReader(); r.onload = function () { var b; try { b = parse(r.result) } catch (e) { return note(e.message, "err") } ask(b, f.name) }; r.onerror = function () { note("Файл не читается", "err") }; r.readAsText(f)
  };
  function ask(b, file) {
    box.textContent = ""; var f = el("div", "cn-f"), s = b.settings || {}, has = inside(b), info = [];
    f.appendChild(el("p", "cn-t", (b.name ? "Плата «" + b.name + "», " : "") + (b.board ? b.board + ", " : "") + (b.date || file)));
    var here = (app().err() || {}).bn || "", warn = el("p", "cn-t err");
    if (b.board && here && b.board !== here) warn.textContent = "Копия сделана с платы " + b.board + ", а это " + here + ". Элементы, выводы и модули могут не подойти.";
    if (warn.textContent) f.appendChild(warn);
    if (b.config) info.push("элементов: " + b.config.length + (b.scenario && b.scenario.trim() ? ", есть сценарий" : "") + (b.dash ? ", есть панель" : "")); if (has.net) info.push("сеть: " + (nets(s.routerssid) || "не указана")); if (has.mqtt) info.push("MQTT: " + (s.mqttServer || "не используется"));
    if (info.length) f.appendChild(el("p", "cn-t", info.join("; ")));
    var what = checks(f, has), miss = el("p", "cn-t err"); f.appendChild(miss);
    if (b.config && sameHost()) getText("/items.json").then(function (x) {
      try { var have = {}; JSON.parse(x).forEach(function (i) { have[i.subtype] = 1 }); var no = {}; b.config.forEach(function (i) { if (!have[i.subtype]) no[i.subtype] = 1 }); if (Object.keys(no).length) miss.textContent = "В прошивке этой платы нет модулей: " + Object.keys(no).join(", ") + ". Такие элементы работать не будут." } catch (e) { }
    });
    var w = el("div", "cn-w"), y = el("button", "cn-b", "Восстановить", { type: "button" }), n = el("button", "cn-b", "Отмена", { type: "button" }); w.appendChild(y); w.appendChild(n); f.appendChild(w); box.appendChild(f);
    n.onclick = function () { box.textContent = "" };
    y.onclick = function () {
      if (!setReady()) return; if (!Object.keys(what).some(function (k) { return what[k] })) return note("Отметьте, что восстановить", "err", 4000);
      var cur = app().set() || {}, pass = what.etc && ("weblogin" in s || "webpass" in s) && (String(s.weblogin || "") !== String(cur.weblogin || "") || String(s.webpass || "") !== String(cur.webpass || ""));
      if (!confirm("Заменить на плате: " + GROUPS.filter(function (g) { return what[g.k] }).map(function (g) { return g.t.toLowerCase().replace("wi-fi", "Wi-Fi").replace("mqtt", "MQTT") }).join("; ") + "?" +
        (pass ? "\n\nВместе с этим сменятся имя и пароль входа на плату: будут как на плате, с которой сделана копия." : ""))) return;
      restore(b, what, function () { box.textContent = ""; sync() })
    };
    f.scrollIntoView({ block: "nearest" })
  }

  var rb = el("button", "btn-lg", "Перезагрузить устройство", { type: "button" }); root.appendChild(rb); rb.onclick = function () { t[7]() };

  var STATE = { e5: ["Подключено", "#f0fdf4", "#16a34a"], e13: ["Подключение…", "#fefce8", "#a16207"], none: ["Ожидание", "#eff6ff", "#2563eb"], bad: ["Ошибка", "#fef2f2", "#dc2626"] };
  function sync() {
    var s = t[0] || {}, e = t[1] || {}, k = e.mqtt === void 0 ? "none" : STATE[e.mqtt] ? e.mqtt : "bad", c = STATE[k];
    fields.forEach(function (f) { var v = s[f[1]] == null ? "" : String(s[f[1]]); if (document.activeElement !== f[0] && f[0].value !== v) f[0].value = v });
    st.textContent = c[0]; st.style.background = c[1]; st.style.color = c[2]; wrong.style.display = Number(e.passer) === 1 ? "" : "none";
    own.textContent = [s.id ? "ID платы " + s.id : "", s.ip ? "адрес " + s.ip : ""].filter(Boolean).join(", ");
    var now = read(); if (JSON.stringify(now) !== shown) { rows = now; drawNets() } showFound(); mark()
  }
  return {
    c: function () { }, m: function (to, a) { to.insertBefore(root, a || null); sync() }, p: function (c) { t = c; sync() }, i: function () { }, o: function () { },
    d: function (x) { if (x && root.parentNode) root.parentNode.removeChild(root) }
  }
};
/* для проверок */
window.IOTM_CN = { parse: parse, problems: problems, backup: backup, restore: restore, dirty: dirty, busy: function () { return !!job }, forget: function () { ackFrom = {}; window.IOTM_FW = 0 } }
})();
