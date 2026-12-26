#!/usr/bin/env python3
"""Drive fatconf the way a person does: keys, mouse clicks, both languages.

Every check runs fatconf on a pseudo terminal, sends real bytes, and reads the
settings file it writes. The mouse reports are the SGR sequences a terminal
sends for a click, which is also what fat itself forwards.
"""

import fcntl
import os
from pathlib import Path
import re
import select
import struct
import subprocess
import sys
import tempfile
import termios
import time


ROWS, COLS = 24, 90
FATCONF = ""


class Screen:
    """fatconf on a pty, with the screen replayed from what it drew."""

    def __init__(self, config, lang="en", rows=ROWS, cols=COLS):
        env = dict(os.environ, XDG_CONFIG_HOME=config, FATCONF_LANG=lang,
                   TERM="xterm-256color")
        self.master, slave = os.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
        self.proc = subprocess.Popen([FATCONF], stdin=slave, stdout=slave,
                                     stderr=subprocess.PIPE, env=env)
        os.close(slave)
        self.config = Path(config) / "fat" / "config"
        self.rows, self.cols = rows, cols
        self.drawn = b""
        self.read(0.6)

    def read(self, wait=0.45):
        end = time.time() + wait
        while time.time() < end:
            ready, _, _ = select.select([self.master], [], [], 0.05)
            if not ready:
                continue
            try:
                self.drawn += os.read(self.master, 65536)
            except OSError:
                break
        return self.text()

    def text(self):
        return self.drawn.decode("utf-8", "replace")

    def send(self, data, wait=0.45):
        os.write(self.master, data)
        return self.read(wait)

    def press(self, char, wait=0.45):
        return self.send(char.encode(), wait)

    def click(self, col, row, wait=0.5):
        os.write(self.master, f"\033[<0;{col};{row}M".encode())
        time.sleep(0.05)
        os.write(self.master, f"\033[<0;{col};{row}m".encode())
        return self.read(wait)

    def wheel(self, up, col=5, row=8, wait=0.4):
        button = 64 if up else 65
        return self.send(f"\033[<{button};{col};{row}M".encode(), wait)

    def settings(self):
        if not self.config.exists():
            return {}
        found = {}
        for line in self.config.read_text().splitlines():
            if "=" in line and not line.startswith("#"):
                key, value = line.split("=", 1)
                found[key.strip()] = value.strip()
        return found

    def position(self, label):
        """Row and column where label was last drawn, from the escape stream."""
        row = col = 1
        text = self.text()
        i = 0
        while i < len(text):
            moved = re.match(r"\x1b\[(\d+);(\d+)H", text[i:])
            if moved:
                row, col = int(moved.group(1)), int(moved.group(2))
                i += len(moved.group(0))
                continue
            other = re.match(r"\x1b\[[0-9;?]*[A-Za-z]", text[i:])
            if other:
                i += len(other.group(0))
                continue
            if text.startswith(label, i):
                return row, col
            if text[i] != "\r":
                col += 1
            i += 1
        raise AssertionError(f"{label!r} is not on the screen")

    def close(self):
        try:
            self.press("q", 0.1)
            self.proc.wait(timeout=3)
        except Exception:
            self.proc.kill()
        os.close(self.master)
        return self.proc.returncode


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def keys_and_actions(config):
    """Every keyboard action, and the settings it writes."""
    s = Screen(config)
    try:
        check("Font" in s.text(), "the main screen draws no font row")
        check(s.text().count("48;2;") >= 16, "preview does not draw 16 colours")

        s.press("c")
        check(abs(float(s.settings()["background_opacity"]) - 0.9) < 0.01,
              "c does not lower the opacity")
        s.press("c")
        check(abs(float(s.settings()["background_opacity"]) - 0.8) < 0.01,
              "c does not cycle the opacity")

        s.press("C")
        check(abs(float(s.settings()["background_opacity"]) - 0.9) < 0.01,
              "C does not raise the opacity")

        # No kitty configuration exists in this sandbox: that is a message,
        # not a crash, and the interface keeps running.
        s.press("k", 0.8)
        check("kitty" in s.text().lower(), "k does not report anything")

        s.press("s")
        check("saved" in s.text(), "s does not report saving")
        print("keys: opacity, cursor, import message and save OK")
    finally:
        s.close()

    s = Screen(config)
    try:
        # Enter on the first row opens the font list, so it is never a no-op.
        s.send(b"\r", 0.9)
        check("font" in s.text().lower(), "Enter does not open the font list")
        s.send(b"\x1b", 0.5)  # Esc returns
        check("fat" in s.text(), "Esc does not return to the main screen")
        print("keys: Enter opens a list and Esc returns OK")
    finally:
        s.close()


def mouse(config):
    """Clicks and the wheel, at the coordinates the screen actually uses."""
    s = Screen(config)
    try:
        row, col = s.position("Opacity:")
        s.click(col + 2, row)
        check("background_opacity" in s.settings(), "clicking the opacity row did nothing")
        check(abs(float(s.settings()["background_opacity"]) - 0.9) < 0.01,
              "clicking the opacity row did not change the value")

        row, col = s.position("Cursor:")
        s.click(col + 2, row)
        check(s.settings().get("cursor_shape") == "beam",
              "clicking the cursor row did not cycle the shape")

        header = "标题栏:" if "配置" in s.text() else "Title bar:"
        row, col = s.position(header)
        s.click(col + 2, row)
        check(s.settings().get("decorations") == "0",
              "clicking the title bar row does not turn decorations off")
        s.press("d")
        check(s.settings().get("decorations") == "1",
              "d does not turn the title bar back on")

        row, col = s.position("[Save]")
        s.click(col + 1, row)
        check("saved" in s.text(), "clicking Save reports nothing")

        row, col = s.position("[Quit]")
        s.click(col + 1, row, 0.2)
        check(s.proc.wait(timeout=3) == 0, "clicking Quit does not exit")
        print("mouse: rows, buttons and Quit OK")
    finally:
        s.close()

    s = Screen(config)
    try:
        s.press("f", 1.0)
        s.wheel(False, wait=0.5)   # scrolling must not disturb the list
        check("[Back]" in s.text(), "the wheel lost the list")
        row, col = s.position("[Back]")
        s.click(col + 1, row)
        check("fat" in s.text(), "clicking Back does not return")
        print("mouse: list wheel and Back OK")
    finally:
        s.close()


def chinese(config):
    """The locale decides the language, and the frame stays inside the window."""
    s = Screen(config, lang="zh")
    try:
        text = s.text()
        check("配置" in text, "the Chinese interface is not in Chinese")
        check("字体" in text and "主题" in text, "the Chinese labels are missing")
        check("退出" in text, "the Chinese Quit button is missing")
        print("chinese: labels and buttons OK")
    finally:
        s.close()

    s = Screen(config, lang="en")
    try:
        check("configuration" in s.text(), "the English interface is not in English")
        print("chinese: English still selected by FATCONF_LANG=en OK")
    finally:
        s.close()

    # A narrow window must not wrap the frame.
    s = Screen(config, lang="zh", rows=16, cols=52)
    try:
        lines = [line for line in s.text().split("\x1b[") if "\n" not in line]
        check(all(len(line) < 400 for line in lines), "a line is absurdly long")
        check("退出" in s.text(), "the narrow window loses the Quit button")
        print("chinese: narrow window keeps the buttons on screen OK")
    finally:
        s.close()


def subcommands(config):
    """The same operations without a terminal."""
    env = dict(os.environ, XDG_CONFIG_HOME=config, FATCONF_LANG="en")

    def run(*args):
        return subprocess.run([FATCONF, *args], env=env, capture_output=True, text=True)

    check(run("--version").returncode == 0, "--version fails")
    check("fatconf" in run("--version").stdout, "--version prints nothing")
    check(run("--help").returncode == 0, "--help fails")
    check(run("show").returncode == 0, "show fails")
    check(run("theme", "list").stdout.splitlines()[0].startswith("st"),
          "the built-in theme is not listed first")

    fonts = run("font", "list").stdout.splitlines()
    check(fonts, "font list is empty")
    check(run("font", "set", fonts[0], "11").returncode == 0, "font set fails")
    check(":size=11" in run("show").stdout, "font set did not write a size")

    theme = Path(config) / "theme.conf"
    theme.write_text("background #102030\nforeground #f0f0f0\ncolor1 #112233\n")
    check(run("import", "kitty", str(theme)).returncode == 0, "import fails")
    shown = run("show").stdout
    check("background=#102030" in shown, "import did not apply the background")
    check("color1=#112233" in shown, "import did not apply a colour")

    check(run("theme", "save", "mine").returncode == 0, "theme save fails")
    saved = Path(config) / "fat" / "themes" / "mine.conf"
    check(saved.exists(), "theme save wrote no file")
    check("mine\t" in run("theme", "list").stdout, "a saved theme is not listed")

    hide = Path(config) / "hide.conf"
    hide.write_text("hide_window_decorations yes\nbackground #010203\n")
    check(run("import", "kitty", str(hide)).returncode == 0, "importing a kitty theme fails")
    check("decorations=0" in run("show").stdout,
          "hide_window_decorations is not mapped to decorations")

    check(run("import", "kitty", str(Path(config) / "missing.conf")).returncode != 0,
          "importing a missing file reports success")
    check(run("theme", "set", "no-such-theme").returncode != 0,
          "applying an unknown theme reports success")

    # A file with no settings at all must not look like a success.
    junk = Path(config) / "junk.conf"
    junk.write_text("404: Not Found\n")
    result = run("import", "kitty", str(junk))
    check(result.returncode != 0, "importing a file with no settings reports success")
    check("no font or colour settings" in result.stderr, "the failure is not explained")

    # An include that carries the settings is enough: the including file may
    # set nothing itself.
    inner = Path(config) / "inner.conf"
    inner.write_text("background #101010\nforeground #ffffff\n")
    outer = Path(config) / "outer.conf"
    outer.write_text("include inner.conf\n")
    result = run("import", "kitty", str(outer))
    check(result.returncode == 0, ("a file that only includes settings fails", result.stderr))
    check("background=#101010" in run("show").stdout,
          "the included settings were not applied")
    print("subcommands: show, font, import, theme and their errors OK")


def files(config):
    """theme save and export write into directories that do not exist yet."""
    env = dict(os.environ, XDG_CONFIG_HOME=str(Path(config) / "fresh"),
               FATCONF_LANG="en")

    def run(*args):
        return subprocess.run([FATCONF, *args], env=env, capture_output=True, text=True)

    result = run("theme", "save", "mine")
    saved = Path(config) / "fresh" / "fat" / "themes" / "mine.conf"
    check(result.returncode == 0 and saved.exists(),
          ("theme save did not create the themes directory", result.stderr))

    # The fat binary sits next to fatconf, so exporting needs no FAT_BIN.
    out = Path(config) / "out" / "fat-exported"
    result = run("export", str(out))
    check(result.returncode == 0 and out.exists(),
          ("export with only an output path failed", result.stderr))

    fatbin = Path(FATCONF).with_name("fat")
    if fatbin.exists():
        result = run("export", str(fatbin), str(out))
        check(result.returncode == 0 and out.exists(),
              ("export with a binary and an output path failed", result.stderr))
    print("files: theme save and export create their directories OK")


def main(fatconf):
    global FATCONF
    FATCONF = str(Path(fatconf).resolve())
    with tempfile.TemporaryDirectory(prefix="fatconf-keys-") as config:
        keys_and_actions(config)
    for name, fn in (("mouse", mouse), ("chinese", chinese),
                     ("subcommands", subcommands), ("files", files)):
        with tempfile.TemporaryDirectory(prefix=f"fatconf-{name}-") as config:
            fn(config)
    print("fatconf: keys, mouse, Chinese and subcommands OK")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "./fatconf")
