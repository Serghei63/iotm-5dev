#!/usr/bin/env python3
"""Окно подготовки проекта IoTManager.

Положить в корень проекта рядом с PrepareProject.py и запустить:
    python Configurator.py

Модули ищутся сами по файлам src/modules/*/*/modinfo.json.
Генерацию файлов проекта выполняет PrepareProject.py.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, scrolledtext, ttk

BASE = Path(__file__).resolve().parent
PROFILE = BASE / "myProfile.json"
MODULES = BASE / "src" / "modules"
GENERATOR = BASE / "PrepareProject.py"

TITLES = {"virtual_elments": "Виртуальные", "sensors": "Датчики",
          "executive_devices": "Исполнители", "screens": "Экраны"}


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
            data = json.loads(info.read_text(encoding="utf-8"))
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


class App:
    def __init__(self, root):
        self.root = root
        root.title("Подготовка проекта IoTManager")
        root.geometry("760x760")

        self.profile = json.loads(PROFILE.read_text(encoding="utf-8"))
        self.new, removed, errors = scan_modules(self.profile)
        self.setting_vars, self.module_vars = {}, {}

        top = ttk.Frame(root, padding=8)
        top.pack(fill="x")
        ttk.Label(top, text="Плата:").pack(side="left")
        platformio = self.profile["projectProp"]["platformio"]
        self.board = tk.StringVar(value=platformio["default_envs"])
        ttk.Combobox(top, textvariable=self.board, state="readonly", width=22,
                     values=[e["name"] for e in platformio.get("envs", [])]).pack(side="left", padx=6)
        ttk.Button(top, text="Добавить модуль из папки…", command=self.add_module).pack(side="right")
        ttk.Button(top, text="Обновить список", command=self.rescan).pack(side="right", padx=6)

        self.notebook = ttk.Notebook(root)
        self.notebook.pack(fill="both", expand=True, padx=8)

        bottom = ttk.Frame(root, padding=8)
        bottom.pack(fill="x")
        ttk.Button(bottom, text="Сохранить и подготовить проект",
                   command=self.prepare).pack(side="right")
        ttk.Button(bottom, text="Только сохранить", command=self.save).pack(side="right", padx=6)

        self.log_box = scrolledtext.ScrolledText(root, height=9)
        self.log_box.pack(fill="x", padx=8, pady=(0, 8))

        self.build_tabs()
        self.report(self.new, removed, errors)

    def log(self, text):
        self.log_box.insert("end", text.rstrip() + "\n")
        self.log_box.see("end")

    def report(self, new, removed, errors):
        for path in new:
            self.log("Новый модуль: " + path)
        for path in removed:
            self.log("Модуля больше нет в проекте: " + path)
        for text in errors:
            self.log("ОШИБКА: " + text)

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
        for row, (key, value) in enumerate(self.profile["iotmSettings"].items()):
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
                ttk.Checkbutton(frame, text=path.split("/")[-1] + mark, variable=var).grid(
                    row=i // 3, column=i % 3, sticky="w", padx=8, pady=2)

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
            shutil.copy(PROFILE, str(PROFILE) + ".bak")
            PROFILE.write_text(json.dumps(self.profile, ensure_ascii=False, indent=4),
                               encoding="utf-8")
        except (OSError, ValueError) as e:
            messagebox.showerror("Не сохранено", str(e))
            return False
        self.log("Профиль сохранён")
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
                info = json.loads((source / "modinfo.json").read_text(encoding="utf-8"))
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

    def prepare(self):
        if not self.save():
            return
        self.log("--- Подготовка проекта ---")
        self.root.update_idletasks()
        result = subprocess.run(
            [sys.executable, str(GENERATOR), "-p", PROFILE.name], cwd=BASE,
            env={**os.environ, "PYTHONIOENCODING": "utf-8"},
            capture_output=True, encoding="utf-8", errors="replace")
        self.log(re.sub(r"\x1b\[[0-9;]*m", "", result.stdout + result.stderr))
        if result.returncode == 0:
            self.log("ГОТОВО. Можно компилировать и прошивать.")
        else:
            self.log("ОШИБКА подготовки, смотри сообщения выше.")
            messagebox.showerror("Ошибка", "Проект не подготовлен, подробности в логе.")


if __name__ == "__main__":
    root = tk.Tk()
    try:
        App(root)
    except (OSError, ValueError, KeyError) as e:
        messagebox.showerror("Не удалось открыть проект", f"{PROFILE}\n\n{e!r}")
        sys.exit(1)
    root.mainloop()
