# Данные модулей для страницы «Конфигуратор»: web/p_config_data.js из src/modules/**/modinfo.json и кода модулей.
#   py web/gen_config.py
# Запускать после добавления модуля или правки modinfo.json, потом собрать интерфейс (web/pack.py).
# Что внутри (window.IOT_CFG):
#   MODS  {модуль: {s: [подтипы], f: {функция: [параметры, описание]}}}  функции для сценария (подсказки и проверка)
#   PROPS {подтип: {поле: {name, values: [[значение, подпись], ...]}}}    названия полей и списки (propNames, propValues)
#   INFO  {подтип: {d: описание модуля, p: {поле: подсказка}}}             подсказки к полям (propInfo), сокращённые
#   DRV   [подтипы]  расширители портов (getGpioDriver): в списке элементов должны стоять раньше тех, кто занимает их пины
# Функции и подсказки берутся только для модулей текущей сборки (подтипы из data_svelte/items.json): так файл в 4 раза меньше.
# Элемент модуля, которого нет в сборке, прошивка всё равно не создаст. Все модули: py web/gen_config.py --all
import glob, json, os, re, sys

W = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(W)
SKIP = {"global", "name", "type", "subtype", "id", "widget", "page", "descr", "num", "moduleName"}


def read(path):
    with open(path, "rb") as f:
        return f.read()


def short(text, n):
    text = re.sub(r"\s+", " ", str(text)).strip(" .,")
    return text if len(text) <= n else text[:n].rsplit(" ", 1)[0] + "…"


def modinfos():
    for path in sorted(glob.glob(os.path.join(ROOT, "src", "modules", "*", "*", "modinfo.json"))):
        try:
            info = json.loads(read(path).decode("utf-8-sig"))
        except ValueError as e:
            print("пропущен", path, e)
            continue
        code = "".join(read(f).decode("utf-8", "replace") for f in glob.glob(os.path.join(os.path.dirname(path), "*.cpp")))
        yield path, info, code


built = None
try:
    if "--all" not in sys.argv:
        built = {x["subtype"] for x in json.loads(read(os.path.join(ROOT, "data_svelte", "items.json")).decode("utf-8-sig")) if x.get("subtype")}
except (OSError, ValueError):
    print("нет data_svelte/items.json: беру все модули")

mods, props, info_, drv = {}, {}, {}, set()
for path, info, code in modinfos():
    about = info.get("about", {}) or {}
    items = [c for c in info.get("configItem", []) if isinstance(c, dict) and c.get("subtype")]
    subs = sorted({c["subtype"] for c in items})
    if "getGpioDriver" in code:
        drv |= set(subs)
    if built is not None and not built & set(subs):
        continue
    # функции сценария: описание из funcInfo, недостающие имена из кода модуля
    funcs = {}
    for fn in about.get("funcInfo") or []:
        params = fn.get("params") or []
        params = ", ".join(map(str, params)) if isinstance(params, list) else str(params)
        for name in re.findall(r"[A-Za-z_]\w*", fn.get("name", "")):
            funcs.setdefault(name, [short(params, 120), short(fn.get("descr", ""), 170)])
    for name in re.findall(r'\b(?:command|cmd)\s*==\s*(?:F\()?\s*"([A-Za-z_]\w*)"', code, re.I):
        funcs.setdefault(name, ["", ""])
    if subs and funcs:
        mods[about.get("moduleName") or os.path.basename(os.path.dirname(path))] = {"s": subs, "f": funcs}
    # названия полей и списки значений
    names, values = (about.get(k) or {} for k in ("propNames", "propValues"))
    for item in items:
        f = {}
        for key in item:
            if key in names:
                f.setdefault(key, {})["name"] = names[key]
            if values.get(key):
                f.setdefault(key, {})["values"] = [[k, v] for k, v in values[key].items()]
        if f:
            props[item["subtype"]] = f
    # подсказки
    pinfo = about.get("propInfo") or {}
    for item in items:
        p = {k: short(pinfo[k], 150) for k in item if k in pinfo and k not in SKIP and str(pinfo[k]).strip()}
        d = short(about.get("moduleDesc") or about.get("title") or "", 160)
        if p or d:
            info_.setdefault(item["subtype"], {"d": d, "p": {}})["p"].update(p)

data = {"MODS": mods, "PROPS": props, "INFO": info_, "DRV": sorted(drv)}
js = ("/* Сделано web/gen_config.py из modinfo.json модулей. Не править руками */\n"
      "window.IOT_CFG = " + json.dumps(data, ensure_ascii=False, separators=(",", ":")) + ";\n")
with open(os.path.join(W, "p_config_data.js"), "w", encoding="utf-8", newline="\n") as f:
    f.write(js)
print("модулей с функциями:", len(mods), "функций:", sum(len(m["f"]) for m in mods.values()))
print("поля с названиями:", ", ".join(s + "." + k for s in props for k in props[s]))
print("подтипов с подсказками:", len(info_))
print("расширители портов:", ", ".join(sorted(drv)))
print("p_config_data.js:", len(js.encode("utf-8")), "байт")
