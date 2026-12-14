/* Порядок элементов в конфигураторе: перетаскивание строк и сортировка по заголовкам таблицы.
   Исходник. web_dash/pack.py добавляет его в build/scenario.js.gz вместе с редактором сценариев.
   Порядок строк - это порядок в config.json, по нему прошивка создаёт элементы. Расширители портов
   должны стоять раньше элементов, которые занимают их пины (100 и выше). */
window.IOTM_PROPS = {}/*PROPS*/;  // названия полей и списки значений из modinfo.json, подставляет pack.py. Показывает их bundle.js
(function () {
"use strict";
var DRV = []/*DRV*/;  // подтипы расширителей портов, подставляет pack.py
var FIELDS = ["subtype", "id", "widget", "page", "descr"];
var HINT = "Перетащите строку за ⠿ или нажмите на заголовок столбца, чтобы отсортировать";
var CSS = ".ord caption{caption-side:top;text-align:left;font-size:13px;line-height:1.4;color:#6b7280;padding:.4rem .25rem}" +
  ".ord caption button{border:1px solid #d1d5db;background:#fff;border-radius:6px;padding:.1rem .6rem;margin-left:.5rem;cursor:pointer;color:#374151}.ord caption button:hover{border-color:#6366f1}" +
  ".ord caption .w{display:block;color:#92400e}" +
  ".ord th.ord-h{cursor:pointer}.ord th.ord-h:hover{color:#4f46e5;text-decoration:underline}" +
  ".ord td.ord-g{cursor:grab;touch-action:none}.ord td.ord-g:before{content:\"⠿ \";color:#9ca3af}.ord td.ord-g:hover:before{color:#4f46e5}" +
  ".ord tr.ord-d td{background:#e0e7ff}.ord-on,.ord-on *{cursor:grabbing!important}" +
  ".ord-line{position:fixed;height:3px;border-radius:2px;background:#4f46e5;z-index:1000;pointer-events:none}";

function el(t, c, x) { var e = document.createElement(t); if (c) e.className = c; if (x != null) e.textContent = x; return e }
var cfg = function () { var c = window.IOTM.cfg(); return Array.isArray(c) ? c : [] };
var cmp = function (a, b) { a = String(a == null ? "" : a).trim(); b = String(b == null ? "" : b).trim(); return (a === "") - (b === "") || a.localeCompare(b, "ru", { numeric: true, sensitivity: "base" }) };
var isDrv = function (i) { return DRV.indexOf(i.subtype) >= 0 };

function attach(table) {
  var body = table.tBodies[0], heads = Array.from(table.tHead.querySelectorAll("th")).slice(0, 5), cap = el("caption"), past = [], arr = null, drag = null;
  table.dataset.ord = "1"; table.classList.add("ord"); table.insertBefore(cap, table.firstChild);
  if (!document.getElementById("ord-css")) { var css = el("style", "", CSS); css.id = "ord-css"; document.head.appendChild(css) }

  /* строка элемента; под ней могут быть строки его настроек */
  function rows() { return Array.from(body.children).filter(function (r) { return r.classList.contains("align-middle") }) }
  function same(a, b) { return a.length === b.length && a.every(function (x, i) { return x === b[i] }) }

  /* расширитель портов ниже элемента, который занимает его пин */
  function wrong() {
    var seen = false, bad = null;
    cfg().forEach(function (i) {
      if (isDrv(i) && seen && !bad) bad = i;
      if (Object.keys(i).some(function (k) { return /pin/i.test(k) && Number(i[k]) >= 100 })) seen = true
    });
    return bad
  }
  function caption() {
    cap.textContent = past.length ? "Порядок изменён, не забудьте сохранить." : HINT; cap.hidden = !cfg().length;
    if (past.length) { var b = el("button", "", "Отменить"); b.type = "button"; b.onclick = undo; cap.appendChild(b) }
    var w = wrong(); if (w) cap.appendChild(el("span", "w", "Расширитель портов " + w.id + " стоит ниже элементов с пинами от 100. Поднимите его выше, иначе эти пины не настроятся."))
  }
  function put(next) { var c = cfg(); c.splice.apply(c, [0, c.length].concat(next)); window.IOTM.set(c); arr = c; caption() }
  function change(next) { var c = cfg(); if (same(c, next)) return false; past.push(c.slice()); put(next); return true }
  function undo() {
    var old = past.pop(), c = cfg(); if (!old) return;
    put(old.filter(function (i) { return c.indexOf(i) >= 0 }).concat(c.filter(function (i) { return old.indexOf(i) < 0 })))
  }
  function move(from, to) {  // to - место вставки до удаления строки
    var n = cfg().slice(), it = n[from]; if (!it || to === from || to === from + 1) return -1;
    n.splice(from, 1); if (to > from) to--; n.splice(to, 0, it); return change(n) ? to : -1
  }
  function flash(i) { setTimeout(function () { var r = rows()[i]; if (!r) return; r.classList.add("ord-d"); setTimeout(function () { r.classList.remove("ord-d") }, 700) }, 30) }

  function sort(f) {
    var c = cfg(), r = rows(), label = new Map();
    if (f === "widget") c.forEach(function (i, n) { var s = r[n] && r[n].querySelector("select"), o = s && s.selectedOptions[0]; label.set(i, o ? o.textContent : i.widget) });
    function val(i) { return f === "widget" ? label.get(i) : i[f] }
    function by(sign) {
      return c.slice().sort(function (a, b) {
        return isDrv(b) - isDrv(a) || sign * cmp(val(a), val(b)) || (Number(a.order) || 0) - (Number(b.order) || 0) || cmp(a.descr, b.descr) || cmp(a.id, b.id)
      })
    }
    if (!change(by(1))) change(by(-1))  // уже по возрастанию: сортируем наоборот
  }
  heads.forEach(function (h, n) {
    h.classList.add("ord-h"); h.tabIndex = 0; h.setAttribute("role", "button"); h.title = "Сортировать. Повторное нажатие – в обратном порядке";
    h.onclick = function () { sort(FIELDS[n]) };
    h.onkeydown = function (e) { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); sort(FIELDS[n]) } }
  });

  function decorate() {
    if (arr && arr !== cfg()) { past = []; arr = null }
    rows().forEach(function (r) { var c = r.cells[0]; if (!c.classList.contains("ord-g")) { c.classList.add("ord-g"); c.tabIndex = 0; c.title = "Перетащите, чтобы изменить порядок. С клавиатуры: стрелки вверх и вниз" } });
    if (!drag) caption()
  }
  new MutationObserver(decorate).observe(body, { childList: true }); decorate();

  /* перетаскивание мышью и пальцем */
  function scroller() { for (var e = table.parentElement; e && e !== document.body; e = e.parentElement) if (/auto|scroll/.test(getComputedStyle(e).overflowY) && e.scrollHeight > e.clientHeight) return e; return document.scrollingElement }
  function aim() {
    var r = rows(), y = drag.y, to = r.length, last = body.lastElementChild.getBoundingClientRect().bottom, t = table.getBoundingClientRect();
    for (var i = 0; i < r.length; i++) { var top = r[i].getBoundingClientRect().top, end = r[i + 1] ? r[i + 1].getBoundingClientRect().top : last; if (y < (top + end) / 2) { to = i; break } }
    drag.to = to; drag.line.style.left = t.left + "px"; drag.line.style.width = t.width + "px"; drag.line.style.top = (to < r.length ? r[to].getBoundingClientRect().top : last) - 2 + "px"
  }
  function step() {
    if (!drag || !drag.line) return;
    if (!document.contains(table)) { stop(false); return }
    var s = drag.sc, box = s === document.scrollingElement ? { top: 0, bottom: innerHeight } : s.getBoundingClientRect(), d = drag.y < box.top + 60 ? -10 : drag.y > box.bottom - 60 ? 10 : 0;
    if (d) s.scrollTop += d; aim(); drag.raf = requestAnimationFrame(step)
  }
  function stop(ok) {
    var d = drag; if (!d) return; drag = null;
    removeEventListener("keydown", esc, true); document.documentElement.classList.remove("ord-on");
    if (d.line) { cancelAnimationFrame(d.raf); d.line.remove(); d.row.classList.remove("ord-d") }
    if (ok && d.line && d.cfg === cfg() && d.n === d.cfg.length) { var i = move(d.from, d.to); if (i >= 0) flash(i) } else caption()
  }
  function esc(e) { if (e.key === "Escape") { e.preventDefault(); stop(false) } }
  body.addEventListener("pointerdown", function (e) {
    var c = e.target.closest && e.target.closest("td.ord-g"); if (!c || e.button || drag) return;
    var from = rows().indexOf(c.parentNode); if (from < 0 || rows().length !== cfg().length) return;
    drag = { id: e.pointerId, from: from, to: from, row: c.parentNode, y: e.clientY, y0: e.clientY, cfg: cfg(), n: cfg().length };
    try { c.setPointerCapture(e.pointerId) } catch (x) { }
    addEventListener("keydown", esc, true)
  });
  body.addEventListener("pointermove", function (e) {
    if (!drag || e.pointerId !== drag.id) return; drag.y = e.clientY;
    if (!drag.line) {
      if (Math.abs(drag.y - drag.y0) < 5) return;
      drag.line = el("div", "ord-line"); document.body.appendChild(drag.line); drag.row.classList.add("ord-d"); document.documentElement.classList.add("ord-on"); drag.sc = scroller(); step()
    } else aim()
  });
  body.addEventListener("pointerup", function (e) { if (drag && e.pointerId === drag.id) stop(true) });
  body.addEventListener("pointercancel", function (e) { if (drag && e.pointerId === drag.id) stop(false) });
  body.addEventListener("keydown", function (e) {
    if (!e.target.classList.contains("ord-g") || e.key !== "ArrowUp" && e.key !== "ArrowDown") return;
    e.preventDefault(); var i = rows().indexOf(e.target.parentNode), to = move(i, e.key === "ArrowUp" ? i - 1 : i + 2);
    if (to >= 0) setTimeout(function () { var r = rows()[to]; if (r) r.cells[0].focus() }, 0)
  })
}

/* таблица конфигуратора появляется вместе со страницей; IOTM.set есть только в новом bundle.js */
function look() {
  if (!window.IOTM || !window.IOTM.set) return;
  document.querySelectorAll("table.tbl:not([data-ord])").forEach(function (t) { if (t.tHead && t.tBodies[0] && /Вкладка/.test(t.tHead.textContent)) try { attach(t) } catch (e) { console.error(e) } })
}
new MutationObserver(look).observe(document.documentElement, { childList: true, subtree: true }); look()
})();
