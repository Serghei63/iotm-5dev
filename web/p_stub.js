/* Разделы, которые ещё переносятся в новый интерфейс */
"use strict";
(function () {
const { h } = IOT;
function stub(n, id, title, icon, group, text) {
  IOT.page({ n, id, title, icon, group, show(m) {
    m.append(h("div.head", null, h("h1", { text: title })), h("div.card", null, h("p.empty", { text: text || "Раздел переносится в новый интерфейс." })));
  } });
}
stub(10, "control", "Управление", "pow", "Работа");
IOT.page({ n: 11, id: "panel", title: "Панель", icon: "dash", group: "Работа", href: "/dash.html" });
stub(20, "config", "Конфигуратор", "cfg", "Настройка");
stub(22, "system", "Системные", "gear", "Настройка");
stub(30, "devices", "Устройства", "devs", "Сервис");
stub(31, "files", "Файлы", "dir", "Сервис");
})();
