#!/usr/bin/env python3
"""Check that fat finds a registered XIM server by itself.

Wayland sessions do not always export XMODIFIERS to X11 clients. fat looks for
a registered XIM server and exports the matching @im= name itself. These checks
stand in a placeholder server, so they need no real input method engine.
"""

import ctypes as C
import os
import shutil
import subprocess as sp
import sys
import tempfile
import time
from pathlib import Path

FAT = ""


def load_xlib():
    X = C.CDLL("libX11.so.6")
    P, U, I = C.c_void_p, C.c_ulong, C.c_int
    X.XOpenDisplay.restype, X.XOpenDisplay.argtypes = P, [C.c_char_p]
    X.XCloseDisplay.argtypes = [P]
    X.XDefaultRootWindow.restype, X.XDefaultRootWindow.argtypes = U, [P]
    X.XCreateSimpleWindow.restype, X.XCreateSimpleWindow.argtypes = [
        U, [P, U, I, I, C.c_uint, C.c_uint, C.c_uint, U, U]]
    X.XInternAtom.restype, X.XInternAtom.argtypes = U, [P, C.c_char_p, I]
    X.XSetSelectionOwner.argtypes = [P, U, U, U]
    X.XGetSelectionOwner.restype, X.XGetSelectionOwner.argtypes = U, [P, U]
    X.XSync.argtypes = [P, I]
    return X


class Display:
    def __init__(self, root):
        self.root = root
        self.proc = None
        self.dpy = None
        self.X = load_xlib()

    def start(self):
        for number in range(111, 130):
            name = f":{number}"
            proc = sp.Popen(["Xvfb", name, "-screen", "0", "640x480x24",
                             "-nolisten", "tcp", "-ac"],
                            stdout=sp.DEVNULL, stderr=sp.DEVNULL)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                dpy = self.X.XOpenDisplay(name.encode())
                if dpy:
                    self.proc, self.dpy, self.name = proc, dpy, name
                    return
                time.sleep(0.05)
            proc.terminate()
            proc.wait(timeout=5)
        raise RuntimeError("no free X display")

    def claim(self, atom_name):
        """Register (or release, when atom_name is None) an XIM server."""
        if self.owner is None:
            self.owner = self.X.XCreateSimpleWindow(
                self.dpy, self.X.XDefaultRootWindow(self.dpy), 0, 0, 1, 1, 0, 0, 0)
        if atom_name is None:
            self.X.XSetSelectionOwner(self.dpy, self.atom, 0, 0)
        else:
            self.atom = self.X.XInternAtom(self.dpy, atom_name.encode(), False)
            self.X.XSetSelectionOwner(self.dpy, self.atom, self.owner, 0)
        self.X.XSync(self.dpy, 0)

    def stop(self):
        if self.dpy:
            self.X.XCloseDisplay(self.dpy)
            self.dpy = None
        if self.proc:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except sp.TimeoutExpired:
                self.proc.kill()


def fat_env(display, extra, out):
    """Run fat and report the XMODIFIERS its child inherits."""
    env = {**os.environ, "DISPLAY": display.name, **extra}
    for name in ("XMODIFIERS", "GTK_IM_MODULE", "QT_IM_MODULE"):
        if name not in extra:
            env.pop(name, None)
    out.unlink(missing_ok=True)
    child = f"printf '%s' \"$XMODIFIERS\" > '{out}'; exec sleep 5"
    proc = sp.Popen([FAT, "-e", "/bin/sh", "-c", child], env=env,
                    stdout=sp.DEVNULL, stderr=sp.DEVNULL)
    try:
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            if out.exists():
                return out.read_text()
            time.sleep(0.05)
        raise RuntimeError("fat never started its child")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except sp.TimeoutExpired:
            proc.kill()


def main():
    global FAT
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} PATH-TO-fat", file=sys.stderr)
        return 2
    FAT = str(Path(sys.argv[1]).resolve())
    if not shutil.which("Xvfb"):
        print("Skipping XIM test: Xvfb is not installed")
        return 0

    with tempfile.TemporaryDirectory(prefix="fat-xim-") as tmp:
        root = Path(tmp)
        out = root / "xmodifiers"
        display = Display(root)
        display.owner = None
        try:
            display.start()

            display.claim("@server=fcitx")
            got = fat_env(display, {}, out)
            print(f"fcitx registered, session silent -> {got!r}", flush=True)
            assert got == "@im=fcitx", got

            display.claim(None)
            display.claim("@server=ibus")
            got = fat_env(display, {}, out)
            print(f"ibus registered, session silent -> {got!r}", flush=True)
            assert got == "@im=ibus", got

            display.claim(None)
            got = fat_env(display, {}, out)
            print(f"no server registered -> {got!r}", flush=True)
            assert got == "", got

            display.claim("@server=fcitx")
            got = fat_env(display, {"XMODIFIERS": "@im=session"}, out)
            print(f"explicit session value -> {got!r}", flush=True)
            assert got == "@im=session", got
            print("XIM server discovery and session precedence are correct.")
        finally:
            display.stop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
