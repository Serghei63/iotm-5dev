# -*- coding: utf-8 -*-
"""Предпросмотр нового интерфейса без платы.

Собирает интерфейс из web/ в web/preview/site, запускает имитатор платы (fakeboard.py) и открывает браузер.
Плата не нужна и не затрагивается: всё работает только на этом компьютере (127.0.0.1).
Файлы имитатора (настройки, элементы, графики) лежат в web/preview/board. «Сбросить плату» создаёт их заново.
Запуск: двойной щелчок по web/Предпросмотр.bat
"""
import os
import sys
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))
ERRLOG = os.path.join(HERE, "preview_error.txt")


def fail(text):
    """Без консоли ошибка не видна: записать её в файл и показать окном Windows"""
    try:
        with open(ERRLOG, "w", encoding="utf-8") as f:
            f.write(text)
    except OSError:
        pass
    try:
        import ctypes
        ctypes.windll.user32.MessageBoxW(None, text[-1500:] + "\n\nТекст ошибки сохранён в " + ERRLOG,
                                         "Предпросмотр интерфейса: ошибка", 0x10)
    except Exception:
        pass


try:
    import shutil
    import subprocess
    import tkinter as tk
    import webbrowser
    from tkinter import messagebox
except Exception:
    fail("Не удалось загрузить нужные части Python (нужен Python 3 с tkinter, с сайта python.org):\n\n"
         + traceback.format_exc())
    sys.exit(1)

WEB = os.path.dirname(HERE)
SITE = os.path.join(HERE, "site")
BOARD = os.path.join(HERE, "board")
LOG = os.path.join(HERE, "board.log")
HTTP, WS = 8090, 8091
URL = "http://127.0.0.1:%d/?ws=%d" % (HTTP, WS)
NOWIN = getattr(subprocess, "CREATE_NO_WINDOW", 0)

proc = None


def py(*args, **kw):
    return subprocess.run([sys.executable, "-B", "-X", "utf8"] + list(args), capture_output=True, text=True,
                          encoding="utf-8", errors="replace", creationflags=NOWIN, **kw)


def pack():
    r = py(os.path.join(WEB, "pack.py"), SITE)
    if r.returncode:
        raise RuntimeError((r.stderr or r.stdout).strip()[-800:])
    return r.stdout.strip().splitlines()


def start_board():
    global proc
    stop_board()
    log = open(LOG, "w", encoding="utf-8")
    proc = subprocess.Popen([sys.executable, "-B", "-X", "utf8", os.path.join(HERE, "fakeboard.py"),
                             "--http", str(HTTP), "--ws", str(WS), "--root", SITE, "--data", BOARD, "--fast"],
                            stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, creationflags=NOWIN)
    log.close()


def stop_board():
    global proc
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(5)
        except subprocess.TimeoutExpired:
            proc.kill()
    proc = None


def tail():
    try:
        with open(LOG, encoding="utf-8", errors="replace") as f:
            return f.read()[-1500:]
    except OSError:
        return ""


class App:
    def __init__(self, root):
        self.root = root
        root.title("Предпросмотр интерфейса IoTManager")
        root.geometry("560x300")
        root.minsize(480, 260)
        f = tk.Frame(root, padx=14, pady=12)
        f.pack(fill="both", expand=True)
        tk.Label(f, text="Новый интерфейс на имитаторе платы", font=("Segoe UI", 12, "bold")).pack(anchor="w")
        tk.Label(f, text="Настоящая плата не нужна и не затрагивается. Пароль входа: admin / admin.",
                 font=("Segoe UI", 9), fg="#555").pack(anchor="w", pady=(2, 8))
        self.st = tk.Label(f, text="", font=("Segoe UI", 10), justify="left", anchor="w")
        self.st.pack(fill="x")
        link = tk.Label(f, text=URL, fg="#1a56db", cursor="hand2", font=("Segoe UI", 10, "underline"))
        link.pack(anchor="w", pady=(4, 10))
        link.bind("<Button-1>", lambda e: webbrowser.open(URL))
        b = tk.Frame(f)
        b.pack(fill="x")
        for text, cmd in (("Открыть в браузере", lambda: webbrowser.open(URL)),
                          ("Собрать заново", self.rebuild),
                          ("Сбросить плату", self.reset)):
            tk.Button(b, text=text, command=cmd, padx=10, pady=4).pack(side="left", padx=(0, 8))
        tk.Label(f, text="«Собрать заново» — после правок в папке web, потом обновите страницу в браузере.\n"
                         "«Сбросить плату» — вернуть имитатору исходные настройки, элементы и графики.",
                 font=("Segoe UI", 9), fg="#555", justify="left").pack(anchor="w", pady=(10, 0))
        root.protocol("WM_DELETE_WINDOW", self.quit)
        root.after(100, self.first)
        root.report_callback_exception = lambda *e: self.say("Ошибка: " + "".join(traceback.format_exception(*e))[-300:], "#b91c1c")
        root.lift()  # окно из командного файла иногда открывается позади других
        root.attributes("-topmost", True)
        root.after(800, lambda: root.attributes("-topmost", False))
        root.focus_force()
        root.after(2000, self.watch)

    def say(self, t, color="#111"):
        self.st.config(text=t, fg=color)
        self.root.update_idletasks()

    def first(self):
        if self.run(open_browser=True):
            self.say("Имитатор работает. Закройте это окно, чтобы его остановить.", "#0a7a3a")

    def run(self, open_browser=False):
        try:
            self.say("Собираю интерфейс…")
            pack()
            self.say("Запускаю имитатор платы…")
            start_board()
        except Exception as e:
            self.say("Не получилось: " + str(e), "#b91c1c")
            return False
        if open_browser:
            self.root.after(1500, lambda: webbrowser.open(URL))
        return True

    def rebuild(self):
        try:
            pack()
            self.say("Собрано. Обновите страницу в браузере (F5).", "#0a7a3a")
        except Exception as e:
            self.say("Сборка не удалась: " + str(e), "#b91c1c")

    def reset(self):
        if not messagebox.askyesno("Сбросить плату", "Вернуть имитатору исходные настройки, элементы и графики?\n"
                                   "Настоящей платы это не касается."):
            return
        stop_board()
        shutil.rmtree(BOARD, ignore_errors=True)
        if self.run():
            self.say("Имитатор запущен заново с исходными данными. Обновите страницу в браузере.", "#0a7a3a")

    def watch(self):
        if proc is not None and proc.poll() is not None:
            t = tail()
            busy = "10048" in t or "Address already in use" in t or "занят" in t
            self.say(("Порт %d или %d занят другой программой. " % (HTTP, WS) if busy else "Имитатор остановился. ")
                     + "Подробности в web/preview/board.log", "#b91c1c")
        self.root.after(2000, self.watch)

    def quit(self):
        stop_board()
        self.root.destroy()


if __name__ == "__main__":
    try:
        if os.path.exists(ERRLOG):
            os.remove(ERRLOG)
        root = tk.Tk()
        App(root)
        root.mainloop()
    except Exception:
        fail(traceback.format_exc())
    finally:
        stop_board()
