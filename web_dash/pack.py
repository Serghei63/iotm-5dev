# Собирает файлы веб-интерфейса для платы. Запускать после правки dash.html, scenario.js, config.js, connect.js или modinfo.json модулей:
#   python web_dash/pack.py
import glob, gzip, io, json, os, re, zlib

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIRS = ("data_svelte", "data_full")  # data_full копируется в data_svelte при смене профиля


def read(path):
    with open(path, "rb") as f:
        return f.read()


def save_gz(name, data):
    buf = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buf, compresslevel=9, mtime=0) as g:
        g.write(data)
    for d in DIRS:
        with open(os.path.join(root, d, name), "wb") as f:
            f.write(buf.getvalue())
    print(name + ":", len(buf.getvalue()), "bytes")


def short(text, n=170):
    text = re.sub(r"\s+", " ", str(text)).strip(" .,")
    return text if len(text) <= n else text[:n].rsplit(" ", 1)[0] + "…"


def module_functions():
    """функции модулей: описание из modinfo.json, недостающие имена из самого кода модуля"""
    mods = {}
    for path in sorted(glob.glob(os.path.join(root, "src/modules/*/*/modinfo.json"))):
        info = json.loads(read(path).decode("utf-8-sig"))
        about = info.get("about", {})
        subs = sorted({c.get("subtype") for c in info.get("configItem", []) if c.get("subtype")})
        funcs = {}
        for fn in about.get("funcInfo") or []:
            params = fn.get("params") or []
            params = ", ".join(map(str, params)) if isinstance(params, list) else str(params)
            for name in re.findall(r"[A-Za-z_]\w*", fn.get("name", "")):
                funcs.setdefault(name, [short(params), short(fn.get("descr", ""))])
        for src in glob.glob(os.path.join(os.path.dirname(path), "*.cpp")):
            code = read(src).decode("utf-8", "replace")
            for name in re.findall(r'\b(?:command|cmd)\s*==\s*(?:F\()?\s*"([A-Za-z_]\w*)"', code, re.I):
                funcs.setdefault(name, ["", ""])
        if subs and funcs:
            mods[about.get("moduleName") or os.path.basename(os.path.dirname(path))] = {"s": subs, "f": funcs}
    return mods


def module_props():
    """названия полей и списки их значений для конфигуратора: propNames и propValues в modinfo.json"""
    props = {}
    for path in sorted(glob.glob(os.path.join(root, "src/modules/*/*/modinfo.json"))):
        info = json.loads(read(path).decode("utf-8-sig"))
        names, values = (info.get("about", {}).get(k) or {} for k in ("propNames", "propValues"))
        for item in info.get("configItem", []):
            fields = {}
            for key in item:
                if key in names:
                    fields.setdefault(key, {})["name"] = names[key]
                if values.get(key):
                    fields.setdefault(key, {})["values"] = list(values[key].items())
            if fields and item.get("subtype"):
                props[item["subtype"]] = fields
    return props


def port_expanders():
    """подтипы модулей, которые дают прошивке дополнительные пины: в конфигурации они должны идти первыми"""
    subs = set()
    for path in glob.glob(os.path.join(root, "src/modules/*/*/modinfo.json")):
        code = b"".join(read(f) for f in glob.glob(os.path.join(os.path.dirname(path), "*.cpp")))
        if b"getGpioDriver" in code:
            info = json.loads(read(path).decode("utf-8-sig"))
            subs |= {c["subtype"] for c in info.get("configItem", []) if c.get("subtype")}
    return sorted(subs)


def steelseries():
    """приборы SteelSeries для панели. Лишние вынимаются, чтобы не занимать место на плате"""
    js = read(os.path.join(root, "web_dash", "vendor", "steelseries-min.js")).decode("utf-8").replace("\r\n", "\n")
    unused = "RadialVertical DisplayMulti Level WindDirection Horizon StopWatch Altimeter TrafficLight Clock Odometer Led"
    names = dict(re.findall(r"(\w+):(\w+)", js[js.rindex("return{Radial:"):]))
    for item in unused.split():
        found = [m.start() for m in re.finditer(r"var %s=function\(" % re.escape(names[item]), js)]
        assert len(found) == 1, item
        end, depth = js.index("{", found[0]), 0
        while True:
            depth += {"{": 1, "}": -1}.get(js[end], 0)
            end += 1
            if depth == 0:
                break
        assert js[end] == ";", item
        js = js[:found[0]] + js[end + 1:]
        assert js.count("%s:%s," % (item, names[item])) == 1, item
        js = js.replace("%s:%s," % (item, names[item]), "")
    return js.encode("utf-8")


steel = steelseries()
save_gz("build/steel.js.gz", steel)
dash = read(os.path.join(root, "web_dash", "dash.html"))
assert dash.count(b'STEEL="/build/steel.js"') == 1
save_gz("dash.html.gz", dash.replace(b'STEEL="/build/steel.js"', b'STEEL="/build/steel.js?%08x"' % zlib.crc32(steel)))

mods = module_functions()
js = read(os.path.join(root, "web_dash", "scenario.js")).decode("utf-8")
assert js.count("{}/*MODS*/") == 1
js = js.replace("{}/*MODS*/", json.dumps(mods, ensure_ascii=False, separators=(",", ":")))
order = read(os.path.join(root, "web_dash", "config.js")).decode("utf-8")
assert order.count("[]/*DRV*/") == 1 and order.count("{}/*PROPS*/") == 1
drv, props = port_expanders(), module_props()
order = order.replace("[]/*DRV*/", json.dumps(drv)).replace("{}/*PROPS*/", json.dumps(props, ensure_ascii=False, separators=(",", ":")))
js = (js + "\n" + order + "\n" + read(os.path.join(root, "web_dash", "connect.js")).decode("utf-8")).encode("utf-8")
save_gz("build/scenario.js.gz", js)
print("расширители портов:", ", ".join(drv))
print("поля с названиями и списками:", ", ".join(s + "." + k for s in props for k in props[s]))
print("модулей с функциями:", len(mods), "функций:", sum(len(m["f"]) for m in mods.values()))

# папка /build кэшируется браузером на год, поэтому в адрес добавляем контрольную сумму
tag = '<script defer src="/build/scenario.js?%08x"></script>' % zlib.crc32(js)
for d in DIRS:
    path = os.path.join(root, d, "index.html")
    html = read(path).decode("utf-8")
    html, n = re.subn(r'<script defer src="/build/scenario\.js\?[0-9a-f]+"></script>', tag, html)
    if not n:
        html, n = re.subn(r'([ \t]*)(<script defer src="/build/bundle\.js[^>]*></script>)', lambda m: m.group(0) + "\n" + m.group(1) + tag, html)
    assert n == 1, path
    # Метки у bundle.js и bundle.css раньше меняли вручную. Если забыть, браузер год работал бы со старой версией
    for name, ext in (("bundle.js", "js"), ("bundle.css", "css")):
        gz = os.path.join(root, d, "build", name + ".gz")
        if os.path.isfile(gz):
            html = re.sub(r'(/build/bundle\.%s)\?[0-9a-zA-Z]+' % ext, lambda m: "%s?%08x" % (m.group(1), zlib.crc32(read(gz))), html)
    with open(path, "wb") as f:
        f.write(html.encode("utf-8"))
