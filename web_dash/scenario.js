/* Редактор сценариев: подсветка, проверка, подсказки и форматирование поверх обычного поля ввода.
   Исходник. На плату идёт build/scenario.js.gz, его собирает web_dash/pack.py (он же подставляет функции модулей).
   Разбор повторяет src/classes/IoTScenario.cpp: если меняется язык в прошивке, меняйте и здесь. */
(function () {
"use strict";
var MODS = {}/*MODS*/;

/* ---------- язык ---------- */
var SYS = {
  reboot: ["", "перезагрузить устройство"],
  digitalRead: ["пин", "прочитать цифровой вход, 0 или 1"],
  analogRead: ["пин", "прочитать аналоговый вход"],
  digitalWrite: ["пин, значение", "установить выход в 0 или 1"],
  digitalInvert: ["пин", "переключить выход"],
  deepSleep: ["секунды", "уснуть на указанное время"],
  getHours: ["", "текущий час"], getMinutes: ["", "текущая минута"], getSeconds: ["", "текущая секунда"],
  getMonth: ["", "текущий месяц"], getMonthText: ["", "название текущего месяца текстом"], getDay: ["", "число месяца"],
  getWeekday: ["", "порядковый номер дня недели"], getWeekdayText: ["", "название текущего дня недели текстом"],
  gethhmm: ["", "время строкой, например \"07:30\". Можно сравнивать: gethhmm() >= \"07:30\""], gethhmmss: ["", "время строкой с секундами, например \"07:30:00\". Можно сравнивать"], getTime: ["", "дата и время строкой"],
  getUnixTime: ["", "текущее время в секундах (относительно эпохи 1700000000)"],
  dateToUnix: ["дата", "перевести строку \"ДД.ММ.ГГГГ ЧЧ:ММ:СС\" или \"ДД.ММ.ГГГГ\" в секунды"],
  unixToDate: ["секунды, формат", "преобразовать секунды в строку (1 — только дата ДД.ММ.ГГГГ)"],
  gethhmm: ["", "время строкой, например \"07:30\". Можно сравнивать: gethhmm() >= \"07:30\""], gethhmmss: ["", "время строкой с секундами, например \"07:30:00\". Можно сравнивать"], getTime: ["", "дата и время строкой"],
  getRSSI: ["", "уровень сигнала Wi-Fi, dBm"], getIP: ["", "IP адрес устройства"],
  mqttPub: ["топик, значение", "отправить сообщение в MQTT"],
  getUptime: ["", "время работы с включения"],
  mqttIsConnect: ["", "1, если есть связь с MQTT"], wifiIsConnect: ["", "1, если есть сеть"],
  exit: ["причина", "прекратить выполнение сценария для этого события, причина попадёт в лог"],
  addPortMap: ["адрес, порт, адрес, порт", "проброс порта"]
};
SYS.addPortMap[0] = "протокол, адрес, порт, адрес, порт";
var ANY = {  // есть у каждого элемента
  age: ["", "сколько секунд назад пришло последнее значение: if t1.age() > 60 then …"],
  setInterval: ["секунды", "изменить интервал элемента"], doByInterval: ["", "выполнить работу элемента сейчас, не дожидаясь интервала"],
  getIntFromNet: ["", "сколько секунд ещё доверять значению из сети, -1 если время вышло"], exit: ["", "прекратить выполнение сценария для этого события"]
};
var OPS = "= := += -= *= /= | & == != <= >= < > + - * /".split(" ");
var TWO = ["==", ":=", "!=", "<=", ">=", "++", "+=", "--", "-=", "*=", "/="];
var isOp = function (t) { return t.t === "op" && OPS.indexOf(t.v) >= 0 };

function lex(s) {
  var r = [], i = 0, n = s.length, m, b;
  function add(t) { r.push({ t: t, v: s.slice(b, i), s: b, e: i }) }
  while (i < n) {
    b = i; var c = s[i];
    if (/\s/.test(c)) { i++; continue }
    if (c === ";") { i++; add("sep"); continue }
    if (/[A-Za-z_]/.test(c)) { while (i < n && /[A-Za-z0-9_]/.test(s[i])) i++; m = s.slice(b, i); add(m === "if" || m === "then" || m === "else" ? "kw" : "id"); continue }
    if (/[0-9]/.test(c)) { while (i < n && /[0-9.]/.test(s[i])) i++; add("num"); continue }
    if (c === "#") { while (i < n && s[i] !== "\n" && s[i] !== "\r") i++; add("com"); continue }
    if (c === "\"") {
      i++; while (i < n && s[i] !== "\"") i += s[i] === "\\" ? 2 : 1;
      var ok = i < n; i = Math.min(n, i + 1); add("str"); r[r.length - 1].open = !ok; continue
    }
    if (TWO.indexOf(s.substr(i, 2)) >= 0) { i += 2; add("op"); continue }
    i++; if (/[^\x00-\x7f]/.test(c)) { while (i < n && /[^\x00-\x7f]/.test(s[i])) i++; add("bad") } else add("op")
  }
  return r
}

/* ---------- проверка ---------- */
function moduleOf(it) { for (var k in MODS) if (MODS[k].s.indexOf(it.subtype) >= 0) return MODS[k]; return null }
function check(tokens, items) {
  var T = tokens.filter(function (t) { return t.t !== "com" && t.t !== "sep" }), p = 0, out = [], ids = null, EOF = { t: "eof", v: "", s: -1, e: -1 };
  var cur = function () { return T[p] || EOF }, is = function (v) { return cur().t === "op" && cur().v === v };
  function note(t, level, m) { if (t === EOF) t = T[T.length - 1]; out.push({ s: t.s, e: t.e, level: level, m: m }) }
  function fail(t, m) { note(t, "err", m); throw out }
  function expr(cond) {
    primary(cond);
    while (isOp(cur())) {
      var o = cur(); p++;
      if (cond && o.v === "=") note(o, "warn", "Одиночное = присваивает значение. Для сравнения нужно ==");
      primary(cond)
    }
  }
  function primary(cond) {
    var t = cur();
    if (t.t === "id") return ident(cond);
    if (t.t === "num") { p++; return }
    if (t.t === "str") { if (t.open) fail(t, "Не закрыта кавычка"); p++; return }
    if (t.v === "if" && t.t === "kw") return iff();
    if (is("-") || is("!")) { p++; return primary(cond) }
    if (is("(")) { p++; expr(cond); if (!is(")")) fail(cur() === EOF ? t : cur(), cur() === EOF ? "Не закрыта скобка (" : "Здесь ожидается )"); p++; return }
    if (is("{")) {
      p++; while (!is("}")) { if (cur() === EOF) fail(t, "Не закрыта скобка {"); expr(cond) }
      p++; return
    }
    if (t === EOF) fail(t, "Выражение не закончено");
    if (t.t === "bad") fail(t, "Русские буквы можно писать только в кавычках и после #");
    if (t.t === "kw") fail(t, t.v === "else" ? "Лишнее else: перед ним нет команды или блока if" : "Лишнее then");
    if (t.v === "++" || t.v === "--") fail(t, t.v + " ставится после переменной: a" + t.v);
    fail(t, "Здесь не ожидается " + t.v)
  }
  function ident(cond) {
    var t = cur(), cmd = null, it = items[t.v]; p++;
    if (is(".")) { p++; cmd = cur(); if (cmd.t !== "id") fail(cmd === EOF ? t : cmd, "После точки нужно имя функции"); p++ }
    if (!is("(")) {
      if (cmd) note(cmd, "warn", "После имени функции нужны скобки: " + t.v + "." + cmd.v + "()");
      t.k = it ? "var" : "unk"; if (cond) ids.push(t.v);
      if (!it) unknown(t);
      if (is("++") || is("--")) p++;
      return
    }
    if (cmd) {
      t.k = it ? "var" : "unk"; cmd.k = "fn"; if (cond) ids.push(t.v);
      if (!it) unknown(t);
      else if (!ANY[cmd.v]) { var m = moduleOf(it); if (m && Object.keys(m.f).length && !m.f[cmd.v]) note(cmd, "warn", "У элемента " + t.v + " нет функции " + cmd.v) }
    } else {
      t.k = "sys";
      if (!SYS[t.v]) note(t, "warn", "Нет такой системной функции: " + t.v)
    }
    var open = cur(); p++;
    if (!is(")")) for (; ;) { expr(cond); if (is(")")) break; if (!is(",")) fail(cur() === EOF ? open : cur(), cur() === EOF ? "Не закрыта скобка (" : "Между параметрами нужна запятая, после последнего скобка )"); p++ }
    p++
  }
  function unknown(t) { if (!/^on(Start|Init|Wifi)$|_onError$/.test(t.v)) note(t, "info", "Переменной " + t.v + " нет на этом устройстве. Проверьте имя, либо она приходит из сети") ; else t.k = "var" }
  function iff() {
    var t = cur(); p++; expr(true);
    if (!(cur().t === "kw" && cur().v === "then")) fail(cur() === EOF ? t : cur(), "После условия нужно then");
    p++; expr(false);
    if (cur().t === "kw" && cur().v === "else") { p++; expr(false) }
  }
  try {
    while (p < T.length) {
      var t = cur();
      if (t.t === "kw" && t.v === "if") {
        ids = []; iff();
        if (!ids.length) note(t, "warn", "В условии нет ни одной переменной, поэтому блок никогда не запустится")
      } else {
        var a = p; while (p < T.length && !(cur().t === "kw" && cur().v === "if")) p++;
        out.push({ s: t.s, e: T[p - 1].e, level: "warn", m: p - a === 1 && t.v === "}" ? "Лишняя скобка }" : "Это вне блока if и не выполняется" })
      }
    }
  } catch (e) { if (e !== out) throw e }
  var w = { err: 0, warn: 1, info: 2 };
  return out.sort(function (x, y) { return w[x.level] - w[y.level] || x.s - y.s })
}

/* ---------- форматирование: меняются только пробелы и отступы ---------- */
function format(s) {
  var T = lex(s), r = "", st = [], cont = 0, level = 0, closed = 0, ifLevel = 0, prev = null, un = false;
  if (!T.length || T.some(function (t) { return t.open })) return s;
  var same = T.map(function (t) { return t.t === "com" ? t.v.replace(/\s+$/, "") : t.v });
  T.forEach(function (t, i) {
    var q = T[i - 1], nl = q ? s.slice(q.e, t.s).split("\n").length - 1 : 1;
    var value = prev && (prev.t === "num" || prev.t === "id" || prev.t === "str" || prev.v === ")" || prev.v === "++" || prev.v === "--" || prev.v === "}");
    if (nl) {
      var base = st.length ? st[st.length - 1] + 1 : 0;
      if (prev && prev.t === "kw" && prev.v !== "if" && t.v !== "{") cont++;
      else if (prev && (isOp(prev) || prev.v === "if" && prev.t === "kw")) cont = Math.max(cont, 1);
      else if (t.t === "kw" && t.v === "else" && prev && prev.v !== "}") cont = Math.max(0, cont - 1);
      else if (t.t !== "com") cont = 0;
      level = base + cont;
      if (t.v === "}" || t.v === ")") level = st.length ? st[st.length - 1] : 0;
      else if (t.v === "else" && prev && prev.v === "}") level = closed;
      else if (t.v === "{" && prev && prev.t === "kw") level = Math.max(base, level);
      r += (q ? "\n" + (nl > 1 ? "\n" : "") : "") + "  ".repeat(level)
    } else {
      var g = " ";
      if (t.t === "sep" || t.v === "," || t.v === ")" || t.v === "." || q.v === "." || q.v === "(" || q.v === "!" && q.t === "op") g = "";
      else if (t.v === "(" && q.t === "id") g = "";
      else if ((t.v === "++" || t.v === "--") && q.t === "id") g = "";
      else if (un && t.v !== "-" && t.v !== "--" && t.v !== "-=") g = "";
      if (t.t === "com") g = " ";
      r += g
    }
    un = t.v === "-" && t.t === "op" && !value;
    if (t.t === "op" && (t.v === "{" || t.v === "(")) { st.push(t.v === "{" && prev && prev.v === "then" ? ifLevel : level); cont = 0 }
    if (t.t === "kw" && t.v === "if") ifLevel = level;
    if (t.t === "op" && (t.v === "}" || t.v === ")")) { if (st.length) closed = st.pop() }
    r += same[i];
    if (t.t !== "com" && t.t !== "sep") prev = t
  });
  r += "\n";
  /* страховка: если набор лексем изменился, текст не трогаем */
  var b = lex(r).map(function (t) { return t.v });
  return b.length === same.length && b.every(function (v, i) { return v === same[i] }) ? r : s
}

/* ---------- редактор ---------- */
var CSS = ".scn{position:relative;text-align:left}" +
  ".scn-bar{display:flex;gap:.5rem;align-items:center;flex-wrap:wrap;margin-bottom:.35rem;font-size:13px;color:#4b5563}" +
  ".scn-bar button,.scn-list button{border:1px solid #d1d5db;background:#fff;border-radius:6px;padding:.2rem .6rem;cursor:pointer}.scn-bar button:hover,.scn-list button:hover{border-color:#6366f1}" +
  ".scn-box{display:flex;border:2px solid #e5e7eb;border-radius:6px;background:#f9fafb;overflow:hidden}.scn-box:focus-within{border-color:#6366f1;background:#fff}" +
  ".scn-num{flex:none;overflow:hidden;background:#f3f4f6;color:#9ca3af;text-align:right;user-select:none;-webkit-user-select:none}.scn-num div{padding:0 .5em}" +
  ".scn-num .err{background:#dc2626;color:#fff}.scn-num .warn{background:#f59e0b;color:#fff}" +
  ".scn-ed{position:relative;flex:1;min-width:0;overflow:hidden}" +
  ".scn-hl,.scn textarea.scn-ta{margin:0!important;border:0!important;padding:6px 8px!important;white-space:pre!important;tab-size:4;letter-spacing:0;font-variant-ligatures:none}" +
  ".scn,.scn-hl,.scn-num,.scn textarea.scn-ta{font-family:ui-monospace,Consolas,Menlo,monospace!important;font-size:14px!important;line-height:20px!important}" +
  ".scn-bar,.scn-list,.scn-info{font-family:system-ui,\"Segoe UI\",Roboto,sans-serif!important}" +
  ".scn-hl{position:absolute;left:0;top:0;min-width:100%;pointer-events:none;color:#374151}" +
  ".scn textarea.scn-ta{position:relative;display:block;width:100%!important;resize:vertical;overflow:auto;outline:0!important;box-shadow:none!important;background:none!important;color:transparent!important;caret-color:#111827;border-radius:0!important}" +
  ".scn-ta::selection{background:rgba(99,102,241,.25);color:transparent}" +
  ".s-kw{color:#7c3aed;font-weight:700}.s-var{color:#1d4ed8}.s-unk{color:#6b7280}.s-sys,.s-fn{color:#0f766e}.s-sys{font-weight:700}.s-num{color:#b45309}.s-str{color:#15803d}.s-com{color:#9ca3af;font-style:italic}" +
  ".d-err{text-decoration:underline wavy #dc2626;text-underline-offset:3px;background:#fee2e2}.d-warn{text-decoration:underline wavy #d97706;text-underline-offset:3px}.d-info{text-decoration:underline dotted 2px #d97706;text-underline-offset:3px}" +
  ".s-br{background:#c7d2fe;border-radius:2px}" +
  ".scn-info{min-height:1.5em;margin-top:.3rem;font-size:13px;color:#4b5563;overflow-wrap:anywhere}.scn-info b{color:#111827}" +
  ".scn-list{display:flex;flex-direction:column;gap:.25rem;margin-top:.35rem;font-size:13px}.scn-list button{text-align:left;border-left:4px solid #9ca3af}.scn-list .err{border-left-color:#dc2626}.scn-list .warn{border-left-color:#f59e0b}" +
  ".scn-unk{margin-top:.35rem;padding:.45rem .6rem;border:1px solid #fcd34d;border-radius:6px;background:#fffbeb;color:#92400e;font:13px/1.4 system-ui,\"Segoe UI\",sans-serif}.scn-unk[hidden]{display:none}" +
  ".scn-unk div{display:flex;flex-wrap:wrap;gap:.3rem;margin-top:.3rem}.scn-unk button{border:1px solid #fcd34d;border-radius:6px;background:#fff;color:#92400e;padding:.1rem .5rem;cursor:pointer}.scn-unk button:hover{border-color:#d97706}.scn-unk button b{color:#111827;font-family:ui-monospace,Consolas,Menlo,monospace}" +
  ".scn-pop{position:fixed;z-index:1000;max-height:220px;overflow:auto;min-width:200px;max-width:min(460px,95vw);background:#fff;border:1px solid #d1d5db;border-radius:6px;box-shadow:0 6px 18px rgba(0,0,0,.18);font:13px/1.35 system-ui,\"Segoe UI\",sans-serif}" +
  ".scn-pop div{padding:.3rem .6rem;cursor:pointer;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}.scn-pop div.on{background:#e0e7ff}.scn-pop small{color:#6b7280;margin-left:.6em}" +
  "@media(pointer:coarse){.scn,.scn-hl,.scn-num,.scn textarea.scn-ta{font-size:16px!important;line-height:24px!important}}";

function el(t, c, x) { var e = document.createElement(t); if (c) e.className = c; if (x != null) e.textContent = x; return e }
var native = Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, "value");

function attach(ta) {
  ta.dataset.scn = "1";
  if (!document.getElementById("scn-css")) { var css = el("style", "", CSS); css.id = "scn-css"; document.head.appendChild(css) }
  var wrap = el("div", "scn"), bar = el("div", "scn-bar"), box = el("div", "scn-box"), num = el("div", "scn-num"), numIn = el("div"), ed = el("div", "scn-ed"), hl = el("pre", "scn-hl"), info = el("div", "scn-info"), list = el("div", "scn-list"), unk = el("div", "scn-unk"), unkKey = "";
  var fmt = el("button", "", "Форматировать"), stat = el("span"), pop = null, pick = 0, opts = [], tok = [], diag = [], items = {}, key = "", sized = false, lines = 0;
  fmt.type = "button"; fmt.title = "Расставить отступы и пробелы. Отменить: Ctrl+Z"; bar.appendChild(fmt); bar.appendChild(stat);
  numIn.style.cssText = "padding:6px 0"; num.appendChild(numIn);
  ta.parentNode.insertBefore(wrap, ta);
  ta.classList.add("scn-ta"); ta.wrap = "off"; ta.spellcheck = false;
  ["autocapitalize", "autocomplete", "autocorrect"].forEach(function (a) { ta.setAttribute(a, "off") });
  if (!ta.getAttribute("aria-label")) ta.setAttribute("aria-label", "Сценарий");
  ed.appendChild(hl); ed.appendChild(ta); box.appendChild(num); box.appendChild(ed);
  unk.hidden = true; [bar, box, info, list, unk].forEach(function (e) { wrap.appendChild(e) });

  /* интерфейс записывает текст в поле напрямую, без события: перехватываем, чтобы обновить подсветку */
  Object.defineProperty(ta, "value", {
    configurable: true, get: function () { return native.get.call(ta) },
    set: function (v) { if (native.get.call(ta) !== String(v)) { native.set.call(ta, v); draw() } }
  });

  function load() {
    var c = window.IOTM && window.IOTM.cfg(); items = {};
    (Array.isArray(c) ? c : []).forEach(function (i) { if (i && i.id) items[i.id] = i });
    return Object.keys(items).map(function (k) { return k + ":" + items[k].subtype }).join()
  }
  function draw() {
    var s = ta.value; tok = lex(s); diag = check(tok, items);
    var marks = diag.slice().reverse(), f = document.createDocumentFragment(), at = 0, br = brackets();
    tok.forEach(function (t) {
      if (t.s > at) gap(at, t.s);
      var c = t.t === "id" ? "s-" + (t.k || "id") : t.t === "kw" || t.t === "num" || t.t === "str" || t.t === "com" ? "s-" + t.t : "";
      marks.forEach(function (d) { if (t.s >= d.s && t.e <= d.e && t.t !== "com") c += " d-" + d.level });
      if (br.indexOf(t) >= 0) c += " s-br";
      f.appendChild(c ? el("span", c, t.v) : document.createTextNode(t.v)); at = t.e
    });
    function gap(a, b) { f.appendChild(document.createTextNode(s.slice(a, b))) }
    gap(at, s.length); f.appendChild(document.createTextNode("\n "));
    hl.textContent = ""; hl.appendChild(f);
    /* номера строк */
    var n = s.split("\n").length, by = {};
    diag.forEach(function (d) { if (d.level !== "info") { var l = line(d.s); if (by[l] !== "err") by[l] = d.level } });
    numIn.textContent = ""; for (var i = 1; i <= n; i++) { var e = el("div", by[i] || "", i); numIn.appendChild(e) }
    if (n !== lines && !sized) { lines = n; var lh = parseFloat(getComputedStyle(ta).lineHeight) || 20; ta.style.height = Math.min(Math.max(n + 1, 8) * lh + 30, Math.max(240, innerHeight * .7)) + "px" }
    var bad = diag.filter(function (d) { return d.level === "err" }), w = diag.filter(function (d) { return d.level === "warn" });
    stat.textContent = bad.length ? "Ошибка: прошивка остановит разбор на этом месте" : w.length ? "Замечаний: " + w.length : tok.length ? "Ошибок нет" : "";
    stat.style.color = bad.length ? "#b91c1c" : w.length ? "#92400e" : "#15803d";
    list.textContent = "";
    bad.concat(w).slice(0, 8).forEach(function (d) {
      var b = el("button", d.level, "Строка " + line(d.s) + ": " + d.m); b.type = "button";
      b.onclick = function () { ta.focus(); ta.setSelectionRange(d.s, d.e); scrollTo(d.s) }; list.appendChild(b)
    });
    foreign(); sync()
  }
  /* имена, которых нет в конфигурации. Слово, которое сейчас набирают, не показываем, пока курсор не уйдёт с него */
  function foreign() {
    var by = {}, p = document.activeElement === ta && ta.selectionStart === ta.selectionEnd ? ta.selectionStart : -1;
    diag.forEach(function (d) { if (d.level === "info" && d.e !== p) { var n = ta.value.slice(d.s, d.e); (by["$" + n] = by["$" + n] || []).push(d) } });
    var names = Object.keys(by), k = names.map(function (n) { return n + by[n].map(function (d) { return "," + d.s + ":" + line(d.s) }).join("") }).join(" ");
    if (k === unkKey) return; unkKey = k;
    unk.textContent = ""; unk.hidden = !names.length; if (!names.length) return;
    unk.appendChild(document.createTextNode("Нет на этом устройстве (" + names.length + "). Проверьте имя, либо оно приходит из сети:"));
    var row = el("div"); unk.appendChild(row);
    names.slice(0, 20).forEach(function (n) {
      var at = by[n], i = 0, b = el("button"), l = at.map(function (d) { return line(d.s) }).filter(function (x, j, a) { return a.indexOf(x) === j });
      b.type = "button"; b.appendChild(el("b", "", n.slice(1))); b.appendChild(document.createTextNode(" стр. " + l.slice(0, 6).join(", ") + (l.length > 6 ? "…" : "")));
      b.title = at.length > 1 ? "Перейти, следующее нажатие – к следующему месту" : "Перейти";
      b.onclick = function () { var d = at[i++ % at.length]; ta.focus(); ta.setSelectionRange(d.s, d.e); scrollTo(d.s) }; row.appendChild(b)
    });
    if (names.length > 20) row.appendChild(el("span", "", "и ещё " + (names.length - 20)))
  }
  function line(p) { return ta.value.slice(0, p).split("\n").length }
  function scrollTo(p) { var lh = parseFloat(getComputedStyle(ta).lineHeight) || 20; ta.scrollTop = Math.max(0, (line(p) - 4) * lh); sync() }
  function sync() { hl.style.transform = "translate(" + -ta.scrollLeft + "px," + -ta.scrollTop + "px)"; numIn.style.transform = "translateY(" + -ta.scrollTop + "px)"; num.style.height = ta.offsetHeight + "px" }
  /* пара скобок у курсора */
  function brackets() {
    if (document.activeElement !== ta || ta.selectionStart !== ta.selectionEnd) return [];
    var p = ta.selectionStart, pair = { "{": "}", "(": ")", "}": "{", ")": "(" }, i = tok.findIndex(function (t) { return t.t === "op" && pair[t.v] && (t.e === p || t.s === p) });
    if (i < 0) return [];
    var a = tok[i].v, b = pair[a], d = a === "{" || a === "(" ? 1 : -1, n = 0;
    for (var k = i; k >= 0 && k < tok.length; k += d) if (tok[k].t === "op") { if (tok[k].v === a) n++; if (tok[k].v === b && !--n) return [tok[i], tok[k]] }
    return []
  }
  /* замена текста так, чтобы работала отмена Ctrl+Z и интерфейс узнал об изменении */
  function replace(a, b, txt, caret) {
    ta.focus(); ta.setSelectionRange(a, b);
    var ok = false; try { ok = document.execCommand(txt ? "insertText" : "delete", false, txt) } catch (e) { }
    if (!ok || ta.value.substr(a, txt.length) !== txt) { if (!ok) ta.setRangeText(txt, a, b, "end"); ta.dispatchEvent(new Event("input", { bubbles: true })) }
    if (caret != null) ta.setSelectionRange(caret, caret)
  }
  fmt.onclick = function () {
    var s = ta.value, r = format(s), top = ta.scrollTop;
    if (tok.some(function (t) { return t.open })) { stat.textContent = "Сначала закройте кавычку"; return }
    if (r !== s) { var before = lex(s.slice(0, ta.selectionStart)).length; replace(0, s.length, r); var t = lex(r)[Math.max(0, before - 1)]; ta.setSelectionRange(t ? t.e : 0, t ? t.e : 0); ta.scrollTop = top; caret() }
    stat.textContent = r === s ? "Уже отформатировано" : "Отформатировано, не забудьте сохранить"
  };

  /* строка справки о слове под курсором */
  function docFn(it, name) { var m = it && moduleOf(it); return ANY[name] || m && m.f[name] || null }
  function caret() {
    var p = ta.selectionStart, i = tok.findIndex(function (t) { return t.s <= p && t.e >= p && t.t === "id" }), t = tok[i]; info.textContent = "";
    if (!t) return;
    var obj = tok[i - 1] && tok[i - 1].v === "." ? tok[i - 2] : null, d;
    function say(h, x) { info.appendChild(el("b", "", h)); info.appendChild(document.createTextNode(x ? " – " + x : "")) }
    if (obj) { d = docFn(items[obj.v], t.v); if (d) say(obj.v + "." + t.v + "(" + (ANY[t.v] ? d[0] : "") + ")", [d[1], ANY[t.v] ? "" : d[0]].filter(Boolean).join(". ")) }
    else if (t.k === "sys" && SYS[t.v]) say(t.v + "(" + SYS[t.v][0] + ")", SYS[t.v][1]);
    else if (items[t.v]) { d = items[t.v]; say(t.v, [d.descr, d.page, d.subtype].filter(Boolean).join(", ")) }
    var q = diag.find(function (g) { return g.level === "info" && g.s === t.s }); if (q) info.textContent = q.m
  }

  /* ---------- подсказки ---------- */
  function hide() { if (pop) { pop.remove(); pop = null } }
  function suggest(force) {
    var p = ta.selectionStart, s = ta.value; hide();
    if (p !== ta.selectionEnd || tok.some(function (t) { return (t.t === "str" && t.s < p && (t.e > p || t.open)) || (t.t === "com" && t.s < p && t.e >= p) })) return;
    var w = /[A-Za-z_][A-Za-z0-9_]*$/.exec(s.slice(0, p)); w = w ? w[0] : "";
    if (/[0-9]$/.test(s.slice(0, p - w.length)) || /^[A-Za-z0-9_]/.test(s.slice(p))) return;
    var dot = /([A-Za-z_][A-Za-z0-9_]*)\s*\.\s*$/.exec(s.slice(0, p - w.length)), all = [];
    if (!dot && !force && !w) return;
    function fn(n, d, par) { all.push({ n: n, d: d, ins: n + "()", back: par ? 1 : 0 }) }
    if (dot) {
      var it = items[dot[1]], m = it && moduleOf(it);
      if (m) Object.keys(m.f).forEach(function (k) { fn(k, m.f[k][1], m.f[k][0]) });
      Object.keys(ANY).forEach(function (k) { if (it && (!m || !m.f[k])) fn(k, ANY[k][1], ANY[k][0]) })
    } else {
      Object.keys(items).forEach(function (k) { all.push({ n: k, d: items[k].descr || items[k].subtype || "", ins: k, back: 0 }) });
      ["if", "then", "else"].forEach(function (k) { all.push({ n: k, d: "", ins: k, back: 0 }) });
      Object.keys(SYS).forEach(function (k) { fn(k, SYS[k][1], SYS[k][0]) })
    }
    var l = w.toLowerCase(), rank = function (o) { return o.n.toLowerCase().indexOf(l) };
    /* после законченного условия первым предлагаем then */
    var pre = tok.filter(function (t) { return t.e <= p - w.length && t.t !== "com" }), kw = pre.filter(function (t) { return t.t === "kw" }).pop(), z = pre[pre.length - 1];
    if (!dot && kw && kw.v === "if" && z !== kw && (z.t !== "op" || z.v === ")")) all.unshift({ n: "then", d: "", ins: "then", back: 0 }), all.splice(all.findIndex(function (o, i) { return i && o.n === "then" }), 1);
    /* по одной букве ищем только начало имени, иначе список слишком длинный */
    opts = all.filter(function (o) { return w.length === 1 && !force ? rank(o) === 0 : rank(o) >= 0 }).sort(function (a, b) { return (rank(a) > 0) - (rank(b) > 0) }).slice(0, 40);
    if (!opts.length || !force && opts.some(function (o) { return o.n === w })) return;
    pick = 0; pop = el("div", "scn-pop");
    opts.forEach(function (o, i) {
      var e = el("div", "", o.ins); e.appendChild(el("small", "", o.d));
      e.addEventListener("pointerdown", function (ev) { ev.preventDefault() }); e.addEventListener("click", function () { pick = i; accept() }); pop.appendChild(e)
    });
    pop.word = w.length; document.body.appendChild(pop); mark();
    var r = at(p - w.length), h = pop.offsetHeight;
    pop.style.left = Math.max(4, Math.min(r.left, innerWidth - pop.offsetWidth - 8)) + "px";
    pop.style.top = (r.bottom + h + 6 > innerHeight && r.top > h ? r.top - h - 4 : r.bottom + 4) + "px"
  }
  function at(p) {
    var w = document.createTreeWalker(hl, NodeFilter.SHOW_TEXT), n, r = document.createRange();
    while ((n = w.nextNode())) { if (p <= n.length) { r.setStart(n, p); r.setEnd(n, p); var q = r.getBoundingClientRect(); if (q.bottom) return q; return hl.getBoundingClientRect() } p -= n.length }
    return hl.getBoundingClientRect()
  }
  function mark() { Array.from(pop.children).forEach(function (e, i) { e.classList.toggle("on", i === pick); if (i === pick) e.scrollIntoView({ block: "nearest" }) }) }
  function accept() {
    var o = opts[pick], p = ta.selectionStart, a = p - pop.word, ins = o.ins; hide();
    if (ins.slice(-2) === "()" && ta.value[p] === "(") ins = o.n;
    replace(a, p, ins); if (o.back && ins !== o.n) ta.setSelectionRange(a + ins.length - 1, a + ins.length - 1); hide(); caret()
  }

  ta.addEventListener("input", function (e) { draw(); caret(); if (e.inputType === "insertText" || e.inputType === "insertCompositionText" || e.inputType === "deleteContentBackward" && pop) suggest(false); else hide() });
  ta.addEventListener("scroll", function () { sync(); hide() });
  ta.addEventListener("blur", function () { hide(); setTimeout(foreign, 150) });  // не сразу: сдвиг страницы сорвал бы нажатие кнопки
  ta.addEventListener("keydown", function (e) {
    if (e.isComposing) return;
    if (pop) {
      if (e.key === "ArrowDown" || e.key === "ArrowUp") { e.preventDefault(); pick = (pick + (e.key === "ArrowDown" ? 1 : opts.length - 1)) % opts.length; mark(); return }
      if (e.key === "Enter" || e.key === "Tab") { e.preventDefault(); accept(); return }
      if (e.key === "Escape") { e.preventDefault(); hide(); return }
    }
    if (e.code === "Space" && e.ctrlKey) { e.preventDefault(); suggest(true); return }
    if (e.key === "Enter" && !e.ctrlKey && !e.altKey) {
      /* новая строка с тем же отступом, после { на шаг глубже */
      var a = ta.selectionStart, b = ta.selectionEnd, s = ta.value, l = s.slice(s.lastIndexOf("\n", a - 1) + 1, a), ind = /^[ \t]*/.exec(l)[0], deep = /[{(]\s*$/.test(l), close = deep && /^\s*[})]/.test(s.slice(b));
      e.preventDefault(); replace(a, b, "\n" + ind + (deep ? "  " : "") + (close ? "\n" + ind : "")); var c = a + 1 + ind.length + (deep ? 2 : 0); ta.setSelectionRange(c, c); hide()
    }
  });
  var last = "";
  function moved() {
    if (!wrap.contains(ta) || !document.contains(wrap)) return;
    var k = ta.selectionStart + ":" + ta.selectionEnd + (document.activeElement === ta); if (k === last) return; last = k;
    if (document.activeElement === ta) { caret(); foreign() } Array.from(hl.querySelectorAll(".s-br")).length || brackets().length ? draw() : 0
  }
  document.addEventListener("selectionchange", moved); ta.addEventListener("keyup", moved); ta.addEventListener("click", function () { hide(); moved() });
  var ro = new ResizeObserver(function () { if (lines && Math.abs(ta.offsetHeight - parseFloat(ta.style.height)) < 1 && ta.dataset.drag) sized = true; sync() }); ro.observe(ta);
  ta.addEventListener("pointerdown", function () { ta.dataset.drag = "1" }); window.addEventListener("pointerup", up);
  function up() { delete ta.dataset.drag }

  key = load(); draw();
  var timer = setInterval(function () {
    if (!wrap.contains(ta) || !document.contains(wrap)) {  // интерфейс убрал поле: убираем за собой
      clearInterval(timer); ro.disconnect(); hide(); wrap.remove(); document.removeEventListener("selectionchange", moved); window.removeEventListener("pointerup", up); return
    }
    var k = load(); if (k !== key) { key = k; draw() }
  }, 700)
}

/* поле сценария в интерфейсе одно, ждём его появления */
function look() { var t = document.querySelector("textarea:not([data-scn])"); if (t) try { attach(t) } catch (e) { console.error(e) } }
new MutationObserver(look).observe(document.documentElement, { childList: true, subtree: true }); look();
window.IOTM_SCN = { lex: lex, check: check, format: format, mods: MODS }
})();
