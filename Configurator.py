#!/usr/bin/env python3
"""Configurator.py - выбор платы и модулей и сборка прошивки. Открывать VS Code для этого не нужно.

Запустите двойным щелчком Configurator.bat. В Linux и macOS: python3 Configurator.py

Выберите плату, отметьте модули и нажмите «Собрать прошивку». Готовый файл появится в папке firmware/<плата>,
оттуда его берёт UpdateDevices.py - программа обновления устройств по Wi-Fi.

Модули ищутся сами по файлам src/modules/*/*/modinfo.json. Файлы проекта создаёт PrepareProject.py, прошивку собирает
PlatformIO, он ставится вместе с расширением PlatformIO IDE для VS Code.
"""
import collections
import ctypes
import json
import os
import queue
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
import tkinter as tk
import tkinter.font
import traceback
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

BASE = Path(__file__).resolve().parent
PROFILE = BASE / "myProfile.json"
MODULES = BASE / "src" / "modules"
GENERATOR = BASE / "PrepareProject.py"
UPDATER = BASE / "UpdateDevices.py"
WEB = BASE / "data_svelte"
READY = BASE / "firmware"  # готовые прошивки: firmware/<плата>/firmware.bin, прежние лежат рядом в папке old
LOG = READY / "log.txt"    # всё, что напечатал PlatformIO при последней сборке
# Рабочая папка сборки, своя у каждой платы. Общую папку .pio/build PlatformIO очищает при каждой смене платы,
# и в неё же пишет VS Code, когда замечает, что проект изменился
WORK = BASE / ".pio" / "configurator"

TITLE = "Сборка прошивки IoT Manager"
TITLES = {"virtual_elments": "Виртуальные", "sensors": "Датчики",
          "executive_devices": "Исполнители", "screens": "Экраны"}
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)  # иначе каждая запущенная программа открывала бы чёрное окно
KEYS = {65: "<<SelectAll>>", 67: "<<Copy>>", 86: "<<Paste>>", 88: "<<Cut>>"}  # клавиши A, C, V, X

TOO_BIG = "Прошивка не помещается в память этой платы. Снимите отметки с модулей, которыми не пользуетесь."
OFFLINE = "Не удалось скачать библиотеки. Проверьте интернет и повторите сборку."
REASONS = (("greater than maximum allowed", TOO_BIG), ("overflowed by", TOO_BIG), ("will not fit in region", TOO_BIG),
           ("InternetConnectionError", OFFLINE), ("HTTPClientError", OFFLINE), ("ConnectionError", OFFLINE),
           ("No space left on device", "На диске компьютера кончилось место."))


class Trouble(Exception):
    """Прошивка не собрана, текст для пользователя"""


def scan_modules(profile):
    """Обновить список модулей, сохранив галочки. Вернуть (новые, пропавшие, ошибки)."""
    if not MODULES.is_dir():
        return [], [], [f"нет папки {MODULES}, список модулей не менялся"]

    old = {m["path"]: (section, m["active"])
           for section, items in profile.get("modules", {}).items() for m in items}
    found = {section: [] for section in profile.get("modules", {})}
    seen, new, errors = set(), [], []

    for info in sorted(MODULES.rglob("modinfo.json"), key=lambda p: str(p).lower()):
        path = info.parent.relative_to(BASE).as_posix()
        seen.add(path)
        try:
            data = json.loads(info.read_text(encoding="utf-8-sig"))
            section, default = data["menuSection"], data["defActive"]
        except (OSError, ValueError, KeyError) as e:
            errors.append(f"{path}/modinfo.json: {e!r}")
            if path not in old:
                continue
            section, default = old[path]
        if path not in old:
            new.append(path)
        active = old[path][1] if path in old else default
        found.setdefault(section, []).append({"path": path, "active": active})

    profile["modules"] = {s: items for s, items in found.items() if items}
    return new, sorted(set(old) - seen), errors


def convert(text, original):
    """Вернуть значению из поля ввода тот тип, который был в профиле."""
    if isinstance(original, bool):
        value = text.strip().lower()
        if value not in ("true", "false", "1", "0"):
            raise ValueError("нужно true или false")
        return value in ("true", "1")
    if isinstance(original, int):
        return int(text.strip())
    if isinstance(original, float):
        return float(text.strip().replace(",", "."))
    return text


def left_out(profile, board):
    """Отмеченные модули, которые не умеют работать на этой плате. Правило то же, что в PrepareProject.py."""
    kind = "esp32*" if "esp32" in board else "bk72*" if "bk72" in board else "esp82*"
    names = []
    for module in (m for modules in profile["modules"].values() for m in modules if m["active"]):
        libs = json.loads((BASE / module["path"] / "modinfo.json").read_text(encoding="utf-8-sig"))["usedLibs"]
        if ("exclude" in libs[board]) if board in libs else kind not in libs:
            names.append(module["path"].split("/")[-1])
    return names


def find_pio():
    """PlatformIO, который поставило расширение VS Code. Если в имени пользователя есть русские буквы, он лежит в корне диска."""
    homes = [os.environ.get("PLATFORMIO_CORE_DIR"), Path.home() / ".platformio", Path(Path.home().anchor) / ".platformio"]
    for home in filter(None, homes):
        for path in (Path(home) / "penv" / "Scripts" / "pio.exe", Path(home) / "penv" / "bin" / "pio"):
            if path.is_file():
                return str(path)
    return shutil.which("pio")


def replace(temp, target):
    """Заменить файл готовым. Прежний в эту секунду может читать программа обновления."""
    for attempt in range(30):
        try:
            return os.replace(temp, target)
        except PermissionError:
            if attempt == 29:
                raise
            time.sleep(0.1)


def open_path(path):
    if os.name == "nt":
        os.startfile(path)
    else:
        subprocess.Popen(["open" if sys.platform == "darwin" else "xdg-open", str(path)])


def changed(path):
    """Когда последний раз менялся файл или что-нибудь в папке"""
    if not path.is_dir():
        return path.stat().st_mtime
    return max((changed(entry) for entry in os.scandir(path)), default=0)


def date(seconds, form="%d.%m.%Y %H:%M"):
    return time.strftime(form, time.localtime(seconds))


class App:
    """Окно. Собирает прошивку отдельный поток, иначе окно на это время зависало бы. Менять окно он не может,
    поэтому оставляет задания в очереди."""

    def __init__(self, root):
        self.root = root
        root.title(TITLE)
        root.protocol("WM_DELETE_WINDOW", self.close)
        if os.name == "nt":
            root.bind_all("<Control-KeyPress>", self.hotkey)
        root.report_callback_exception = lambda *error: self.log("Ошибка в программе:\n" + "".join(traceback.format_exception(*error)))
        try:
            root.iconbitmap(default=str(WEB / "favicon.ico"))
        except tk.TclError:
            pass

        self.profile = json.loads(PROFILE.read_text(encoding="utf-8-sig"))
        self.new, removed, errors = scan_modules(self.profile)
        self.setting_vars, self.module_vars = {}, {}
        self.tasks = queue.Queue()
        self.process = None   # запущенная программа: PrepareProject.py или PlatformIO
        self.busy = False     # рабочий поток занят
        self.stopped = False  # сборку остановили кнопкой
        self.stage, self.started, self.result = "", 0, ""  # что происходит сейчас, с какого времени и чем кончилось

        font = tkinter.font.nametofont("TkDefaultFont")
        em = font.measure("0")  # размеры считаем в буквах, они растут вместе с масштабом экрана
        bold = font.copy()
        bold.configure(weight="bold")
        ttk.Style().configure("Main.TButton", font=bold)
        root.bold = bold  # без ссылки шрифт пропадёт

        top = ttk.Frame(root, padding=em)
        top.pack(fill="x")
        ttk.Label(top, text="Плата:").pack(side="left")
        platformio = self.profile["projectProp"]["platformio"]
        self.board = tk.StringVar(value=platformio["default_envs"])
        self.boards = ttk.Combobox(top, textvariable=self.board, state="readonly", width=18,
                                   values=[e["name"] for e in platformio.get("envs", [])])
        self.boards.pack(side="left", padx=em)
        self.boards.bind("<<ComboboxSelected>>", lambda event: self.refresh())
        self.boards.bind("<MouseWheel>", lambda event: "break")  # плату не должно менять случайное движение колёсика
        self.more = ttk.Menubutton(top, text="Дополнительно")
        self.more.pack(side="right")
        self.ready = ttk.Label(top)  # размещаем после кнопки: если места мало, обрежется эта подпись
        self.ready.pack(side="left", padx=em)

        menu = tk.Menu(self.more, tearoff=False)
        menu.add_command(label="Добавить модуль из папки…", command=self.add_module)
        menu.add_command(label="Обновить список модулей", command=self.rescan)
        menu.add_separator()
        menu.add_command(label="Только сохранить", command=self.save)
        menu.add_command(label="Сохранить и подготовить проект для VS Code", command=self.prepare)
        menu.add_separator()
        menu.add_command(label="Открыть папку с прошивками", command=self.open_ready)
        menu.add_command(label="Открыть журнал сборки", command=self.open_log)
        self.more["menu"] = menu

        # нижние панели размещаем раньше вкладок: если окно уменьшить, сожмутся они, а не кнопки
        frame = ttk.Frame(root, padding=(em, 0, em, em))
        frame.pack(side="bottom", fill="x")
        self.log_box = tk.Text(frame, height=10, wrap="word", state="disabled", font=font, relief="solid",
                               borderwidth=1, padx=em, pady=em // 2)
        bar = ttk.Scrollbar(frame, command=self.log_box.yview)
        bar.pack(side="right", fill="y")
        self.log_box.configure(yscrollcommand=bar.set)
        self.log_box.pack(side="left", fill="both", expand=True)

        bottom = ttk.Frame(root, padding=em)
        bottom.pack(side="bottom", fill="x")
        self.build_button = ttk.Button(bottom, text="Собрать прошивку", style="Main.TButton", width=22, command=self.build)
        self.build_button.pack(side="left")
        self.update_button = ttk.Button(bottom, text="Обновить устройства по Wi-Fi…", command=self.open_updater)
        self.update_button.pack(side="left", padx=em)
        self.progress = ttk.Progressbar(bottom, mode="indeterminate", length=16 * em)
        self.status = ttk.Label(bottom)
        self.status.pack(side="left", padx=em)

        self.notebook = ttk.Notebook(root)
        self.notebook.pack(fill="both", expand=True, padx=em)
        self.build_tabs()
        self.notebook.select(1 if self.module_vars else 0)  # сначала модули: настройки нужны только новой плате

        root.geometry("%dx%d" % (110 * em, 108 * em))
        root.minsize(92 * em, 72 * em)
        self.log("Выберите плату, отметьте модули и нажмите «Собрать прошивку».")
        self.report(self.new, removed, errors)
        self.refresh()
        self.poll()

    # --- окно --------------------------------------------------------------
    def post(self, task, *values):
        self.tasks.put((task, values))

    def poll(self):
        try:
            for _ in range(self.tasks.qsize()):
                task, values = self.tasks.get()
                task(*values)
            if self.busy:
                self.status.configure(text="%s… %d:%02d" % (self.stage, *divmod(int(time.monotonic() - self.started), 60)))
        finally:
            self.root.after(100, self.poll)

    def log(self, text):
        self.log_box.configure(state="normal")
        self.log_box.insert("end", text.rstrip() + "\n")
        self.log_box.configure(state="disabled")
        self.log_box.see("end")

    def say(self, text):
        """То же, что log, но из рабочего потока"""
        self.post(self.log, text)

    def report(self, new, removed, errors):
        for path in new:
            self.log("Новый модуль: " + path)
        for path in removed:
            self.log("Модуля больше нет в проекте: " + path)
        for text in errors:
            self.log("ОШИБКА: " + text)

    def hotkey(self, event):
        """В русской раскладке Tk сам не узнаёт Ctrl+C и Ctrl+V: ему приходит русская буква"""
        if event.keycode in KEYS and event.keysym.lower() not in ("a", "c", "v", "x"):
            event.widget.event_generate(KEYS[event.keycode])

    def refresh(self):
        """Привести кнопки и подписи в соответствие с тем, что сейчас можно делать"""
        for widget in (self.more, self.update_button):
            widget.configure(state="disabled" if self.busy else "normal")
        self.boards.configure(state="disabled" if self.busy else "readonly")
        self.build_button.configure(text="Остановить сборку" if self.busy else "Собрать прошивку")
        self.ready.configure(text=self.describe())

    def describe(self):
        """Есть ли готовая прошивка для выбранной платы и не устарела ли она"""
        folder = READY / self.board.get()
        try:
            built = (folder / "firmware.bin").stat().st_mtime
        except OSError:
            return "Готовой прошивки для неё ещё нет"
        text, ticked = "Прошивка от " + date(built), {path for path, var in self.module_vars.items() if var.get()}
        try:
            modules = json.loads((folder / "flashProfile.json").read_text(encoding="utf-8-sig"))["modules"]
            if ticked != {m["path"] for items in modules.values() for m in items if m["active"]}:
                return text + ", модули в ней другие"
        except (OSError, ValueError, KeyError):
            pass
        code = [BASE / "include", BASE / "lib", *(p for p in (BASE / "src").iterdir() if p != MODULES), *(BASE / path for path in ticked)]
        return text + (", код с тех пор изменился" if any(changed(path) > built for path in code if path.exists()) else "")

    def add_tab(self, title):
        outer = ttk.Frame(self.notebook)
        self.notebook.add(outer, text=title)
        canvas = tk.Canvas(outer, highlightthickness=0)
        bar = ttk.Scrollbar(outer, orient="vertical", command=canvas.yview)
        inner = ttk.Frame(canvas, padding=8)
        window = canvas.create_window((0, 0), window=inner, anchor="nw")
        inner.bind("<Configure>", lambda e: canvas.configure(scrollregion=canvas.bbox("all")))
        canvas.bind("<Configure>", lambda e: canvas.itemconfigure(window, width=e.width))
        canvas.configure(yscrollcommand=bar.set)
        canvas.pack(side="left", fill="both", expand=True)
        bar.pack(side="right", fill="y")

        def wheel(event):
            if inner.winfo_reqheight() > canvas.winfo_height():
                canvas.yview_scroll(-1 if event.delta > 0 else 1, "units")

        outer.bind("<Enter>", lambda e: canvas.bind_all("<MouseWheel>", wheel))
        return inner

    def build_tabs(self):
        for tab in self.notebook.tabs():
            self.root.nametowidget(tab).destroy()
        self.setting_vars, self.module_vars = {}, {}

        frame = self.add_tab("Настройки")
        frame.columnconfigure(1, weight=1)
        ttk.Label(frame, text="Эти настройки попадут только на новую плату, когда файлы загружают в неё по проводу.\n"
                              "У работающих устройств настройки останутся прежними.").grid(row=0, column=0, columnspan=2, sticky="w", pady=(0, 8))
        for row, (key, value) in enumerate(self.profile["iotmSettings"].items(), 1):
            text = str(value).lower() if isinstance(value, bool) else str(value)
            var = tk.StringVar(value=text)
            self.setting_vars[key] = var
            ttk.Label(frame, text=key).grid(row=row, column=0, sticky="w", padx=(0, 12))
            ttk.Entry(frame, textvariable=var).grid(row=row, column=1, sticky="ew", pady=1)

        for section, modules in self.profile["modules"].items():
            frame = self.add_tab(TITLES.get(section, section))
            for i, module in enumerate(modules):
                path = module["path"]
                var = tk.BooleanVar(value=module["active"])
                self.module_vars[path] = var
                mark = "   (новый)" if path in self.new else ""
                ttk.Checkbutton(frame, text=path.split("/")[-1] + mark, variable=var, command=self.refresh).grid(
                    row=i // 3, column=i % 3, sticky="w", padx=8, pady=2)

    # --- профиль и список модулей --------------------------------------------
    def collect(self):
        """Перенести значения из окна в профиль."""
        settings = self.profile["iotmSettings"]
        values = {}
        for key, var in self.setting_vars.items():
            try:
                values[key] = convert(var.get(), settings[key])
            except ValueError:
                raise ValueError(f"Неверное значение в поле {key}: {var.get()!r}")
        settings.update(values)
        for modules in self.profile["modules"].values():
            for module in modules:
                module["active"] = self.module_vars[module["path"]].get()
        self.profile["projectProp"]["platformio"]["default_envs"] = self.board.get()

    def save(self):
        try:
            self.collect()
            text = json.dumps(self.profile, ensure_ascii=False, indent=4)
            if text != PROFILE.read_text(encoding="utf-8-sig"):  # иначе в .bak попал бы тот же самый профиль
                shutil.copy(PROFILE, str(PROFILE) + ".bak")
                PROFILE.write_text(text, encoding="utf-8")
        except (OSError, ValueError) as e:
            messagebox.showerror("Не сохранено", str(e))
            return False
        self.log("Плата и модули сохранены")
        return True

    def rescan(self):
        try:
            self.collect()
        except ValueError as e:
            messagebox.showerror("Ошибка", str(e))
            return
        new, removed, errors = scan_modules(self.profile)
        self.new = self.new + new
        self.build_tabs()
        self.report(new, removed, errors)
        if not (new or removed or errors):
            self.log("Новых модулей нет")
        self.refresh()

    def add_module(self):
        chosen = filedialog.askdirectory(title="Папка модуля (внутри должен быть modinfo.json)")
        if not chosen:
            return
        source = Path(chosen).resolve()
        if not (source / "modinfo.json").is_file():
            messagebox.showerror("Это не модуль", "В папке нет файла modinfo.json")
            return
        if MODULES not in source.parents:
            try:
                info = json.loads((source / "modinfo.json").read_text(encoding="utf-8-sig"))
                folder = {"virtual_elments": "virtual", "sensors": "sensors",
                          "executive_devices": "exec", "screens": "display"}[info["menuSection"]]
                target = MODULES / folder / source.name
                if target.exists():
                    messagebox.showerror("Уже есть", f"Папка уже существует:\n{target}")
                    return
                shutil.copytree(source, target)
                self.log(f"Модуль скопирован в {target.relative_to(BASE).as_posix()}")
            except (OSError, ValueError, KeyError) as e:
                messagebox.showerror("Не удалось добавить", repr(e))
                return
        self.rescan()

    # --- сборка ------------------------------------------------------------
    def work(self, job, *values):
        """Выполнить job в рабочем потоке"""
        def run():
            try:
                with open(LOG, "w", encoding="utf-8") as self.file:
                    self.result = job(*values)
            except Trouble as e:
                self.result = "Остановлено" if self.stopped else "Не получилось"
                if not self.stopped:
                    self.say("ОШИБКА. " + str(e).split("\n\n")[0])
                    self.post(self.warn, str(e))
            except Exception as e:
                self.result = "Ошибка в программе"
                self.say("Ошибка в программе:\n" + traceback.format_exc())
                self.post(self.warn, f"Ошибка в программе: {e!r}")
            self.post(self.rest)

        READY.mkdir(exist_ok=True)
        self.busy, self.stopped, self.stage, self.started = True, False, "Готовлю проект", time.monotonic()
        self.progress.pack(side="right")
        self.progress.start(15)
        self.refresh()
        threading.Thread(target=run, daemon=True).start()

    def rest(self):
        self.busy = False
        self.progress.stop()
        self.progress.pack_forget()
        self.status.configure(text=self.result)
        self.refresh()
        self.root.bell()

    def warn(self, text):
        messagebox.showerror(TITLE, text, parent=self.root)

    def run(self, command, watch=lambda line: None, **env):
        """Запустить программу и прочитать всё, что она печатает. Вернуть код завершения."""
        if self.stopped:
            raise Trouble("Сборка остановлена")
        more = {"creationflags": NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
        self.process = subprocess.Popen(command, cwd=BASE, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                        encoding="utf-8", errors="replace",
                                        env={**os.environ, "PYTHONIOENCODING": "utf-8", "PYTHONUNBUFFERED": "1", **env}, **more)
        if self.stopped:  # кнопку нажали, пока программа запускалась
            self.kill()
        for line in self.process.stdout:
            line = re.sub(r"\x1b\[[0-9;]*m", "", line.rstrip())
            self.file.write(line + "\n")
            watch(line)
        code = self.process.wait()
        if self.stopped:
            raise Trouble("Сборка остановлена")
        return code

    def generate(self, board):
        """Подготовить файлы проекта для выбранной платы"""
        lines = []
        if self.run([sys.executable, str(GENERATOR), "-p", PROFILE.name], lines.append):
            raise Trouble("Не удалось подготовить проект:\n" + "\n".join(lines[-3:]))
        lost = left_out(self.profile, board)
        if lost:
            self.say("На этой плате не работают и в прошивку не войдут: " + ", ".join(lost))

    def prepare(self):
        """Для тех, кто собирает в VS Code"""
        if self.save():
            self.work(self.prepare_job, self.board.get())

    def prepare_job(self, board):
        self.generate(board)
        self.say(f"Проект подготовлен для {board}. Теперь его можно собирать и прошивать в VS Code.")
        return "Проект подготовлен"

    def build(self):
        if self.busy:
            self.stop()
        elif self.save():
            self.log(f"\n--- Сборка для {self.board.get()} ---")
            self.work(self.build_job, self.board.get())

    def build_job(self, board):
        pio = find_pio()
        if not pio:
            raise Trouble("Не найден PlatformIO. Установите VS Code и в нём расширение PlatformIO IDE, "
                          "откройте в нём папку проекта и дождитесь конца установки.")
        self.generate(board)
        # список элементов и профиль подходят именно к этой прошивке, поэтому хранятся вместе с ней
        lists = {name: (WEB / name).read_bytes() for name in ("items.json", "flashProfile.json")}
        (WORK / board / board / "src" / "Main.cpp.o").unlink(missing_ok=True)  # в нём дата сборки, она должна быть новой

        steps, sizes = [0], {}
        errors, reasons, last = [], [], collections.deque(maxlen=4)  # строки с ошибками, известные причины и последние строки

        def watch(line):
            word = line.split(" ", 1)[0]
            if word in ("Compiling", "Archiving", "Indexing", "Linking", "Building"):
                steps[0] += 1
                self.stage = f"Собираю, шаг {steps[0]}"
            elif "Manager: Installing " in line:
                self.stage = "Скачиваю библиотеки"
                self.say("Скачиваю " + line.split("Installing ", 1)[1])
            elif word in ("RAM:", "Flash:"):
                sizes[word] = re.search(r"([\d.]+)%", line).group(1)
            elif line and not line.startswith("***") and "Main.cpp.o" not in line:  # эти строки сами ничего не объясняют
                reasons.extend(text for key, text in REASONS if key in line)
                wrong = re.search(r"\berror\b|\w+Error:|\w+Exception:|undefined reference|overflowed by", line, re.I)
                (errors if wrong else last).append(line.strip())

        self.stage = "Запускаю PlatformIO"
        if self.run([pio, "run", "-e", board], watch, PLATFORMIO_BUILD_DIR=str(WORK / board)):
            if not str(BASE).isascii():  # инструменты сборки часто не понимают такие пути и пишут непонятную ошибку
                reasons.insert(0, "В пути к папке проекта есть русские буквы или другие не латинские знаки:\n%s\n"
                                  "PlatformIO с такими путями часто не собирает. Перенесите папку, например, в C:\\iotmanager и соберите снова." % BASE)
            if not reasons:
                self.say("\n".join(errors[:8] or last))
                reasons.append("Прошивка не собрана.\n\n" + "\n".join(errors[:1] or last))
            raise Trouble(reasons[0] + "\n\nВсё, что напечатал PlatformIO: «Дополнительно» → «Открыть журнал сборки».")

        target = self.store(board, WORK / board / board / "firmware.bin", lists)
        self.say("Прошивка занимает %s%% отведённого ей места, переменные – %s%% оперативной памяти" % (sizes.get("Flash:", "?"), sizes.get("RAM:", "?")))
        self.say(f"ГОТОВО. {target.relative_to(BASE)}, {target.stat().st_size // 1024} КБ")
        return "Готово за %d:%02d" % divmod(int(time.monotonic() - self.started), 60)

    def store(self, board, built, lists):
        """Положить прошивку в папку firmware. Прежняя остаётся в old: к ней можно вернуться."""
        if not built.is_file():
            raise Trouble("PlatformIO не сообщил об ошибках, но файла firmware.bin нет. Такую плату эта программа собирать не умеет.")
        folder = READY / board
        target = folder / "firmware.bin"
        (folder / "old").mkdir(parents=True, exist_ok=True)
        if target.is_file():
            shutil.copy2(target, folder / "old" / date(target.stat().st_mtime, "%Y-%m-%d_%H-%M-%S.bin"))
        temp = folder / "new.tmp"
        for name, data in lists.items():
            temp.write_bytes(data)
            replace(temp, folder / name)
        shutil.copy2(built, temp)
        replace(temp, target)
        return target

    def stop(self):
        self.stopped = True
        self.stage = "Останавливаю"
        self.log("Останавливаю сборку. Прежняя готовая прошивка остаётся на месте.")
        self.kill()

    def kill(self):
        """Остановить запущенную программу вместе с компиляторами, которые она запустила"""
        process = self.process
        if not process or process.poll() is not None:
            return
        if os.name == "nt":
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(process.pid)], capture_output=True, creationflags=NO_WINDOW)
        else:
            os.killpg(process.pid, signal.SIGKILL)

    # --- остальное -----------------------------------------------------------
    def open_updater(self):
        """Программа обновления по Wi-Fi. Если она уже открыта, появится её окно"""
        python = Path(sys.executable)
        windowed = python.with_name("pythonw.exe")  # без чёрного окна
        subprocess.Popen([str(windowed if windowed.is_file() else python), str(UPDATER)], cwd=BASE)

    def open_ready(self):
        READY.mkdir(exist_ok=True)
        open_path(READY)

    def open_log(self):
        if LOG.is_file():
            open_path(LOG)
        else:
            self.log("Журнала ещё нет: он появится после первой сборки")

    def close(self):
        if self.busy:
            if not messagebox.askyesno(TITLE, "Идёт сборка. Остановить её и закрыть окно?", icon="warning", default="no", parent=self.root):
                return
            self.stopped = True
            self.kill()
        self.root.destroy()


def main():
    if os.name == "nt":
        opened = ctypes.windll.user32.FindWindowW(None, TITLE)
        if opened:  # программу запустили второй раз
            ctypes.windll.user32.ShowWindow(opened, 9)
            ctypes.windll.user32.SetForegroundWindow(opened)
            return 0
        ctypes.windll.user32.SetProcessDPIAware()  # иначе при масштабе экрана больше 100 % буквы размыты
    root = tk.Tk()
    try:
        App(root)
    except Exception as e:  # терминала может не быть, и другого места увидеть причину нет
        messagebox.showerror("Не удалось открыть проект", f"{PROFILE}\n\n{e!r}")
        return 1
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
