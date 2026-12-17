# Собирает «Панель» для платы: dash.html.gz и приборы build/steel.js.gz. Запускать после правки dash.html:
#   python web_dash/pack.py
# Остальной интерфейс собирает web/pack.py. Прежние scenario.js, config.js и connect.js были дополнениями к старому
# интерфейсу на Svelte и больше не собираются: их заменили страницы web/p_config.js и web/p_connect.js
import gzip, io, os, re, zlib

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
