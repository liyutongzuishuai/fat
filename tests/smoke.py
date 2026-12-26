"""Run fat on Xvfb and verify its PTY replies and rendered pixels."""

import base64
from contextlib import contextmanager
import ctypes as C
import fcntl
import json
import os
from pathlib import Path
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import termios
import time
import tty
import zlib


X = C.CDLL("libX11.so.6")
P, U, I = C.c_void_p, C.c_ulong, C.c_int
for name, result, args in (
    ("OpenDisplay", P, [C.c_char_p]), ("CloseDisplay", I, [P]),
    ("GetImage", P, [P, U, I, I, C.c_uint, C.c_uint, U, I]),
    ("GetPixel", U, [P, I, I]), ("DestroyImage", I, [P]),
    ("ResizeWindow", I, [P, U, C.c_uint, C.c_uint]),
    ("SetInputFocus", I, [P, U, I, U]), ("Sync", I, [P, I]),
    ("StringToKeysym", U, [C.c_char_p]), ("KeysymToKeycode", C.c_ubyte, [P, U]),
    ("WarpPointer", I, [P, U, U, I, I, I, I, I, I]),
):
    fn = getattr(X, "X" + name)
    fn.restype, fn.argtypes = result, args

ESC, ST = b"\x1b", b"\x1b\\"
BACKGROUND, RED, GREEN, BLUE = 0x242424, 0xFF0000, 0x00FF00, 0x0000FF
WHITE, TRANSLUCENT = 0xFFFFFF, 0x99151515
STBG, STCURSOR, STBG_TRANSLUCENT = 0x000000, 0xCCCCCC, 0x99000000
BORDER = 1

# The appearance tests read the compiled-in st defaults, so they run without a
# settings file. Everything else uses this baseline so that the palette stays
# known while the built-in theme can change: it is written into the temporary
# settings directory that terminal() gives each run.
BASELINE = """\
foreground=#ffffff
background=#242424
cursor=#ffffff
cursor_text_color=#242424
color0=#242424
color8=#242424
"""

# Written in kitty's spelling, as a theme import would, and read back below.
SETTINGS_RED, SETTINGS_CURSOR = 0xCC0000, 0x8899AA
SETTINGS = BASELINE + """\
color1=#cc0000
background=#101010
cursor=#8899aa
decorations=0
"""

# Upper bound for the cursor trail to settle. The duration is cursortrailms
# (400 ms by default), so this stays generous if the default is lengthened.
TRAIL_SETTLE = 1.5

try:
    XTST = C.CDLL("libXtst.so.6")
except OSError:
    XTST = None
else:
    for fn in (XTST.XTestFakeKeyEvent, XTST.XTestFakeButtonEvent):
        fn.argtypes = [P, C.c_uint, I, U]
        fn.restype = I


def apc(keys, data=None):
    return ESC + b"_G" + keys.encode() + (b";" + base64.b64encode(data) if data is not None else b"") + ST


def cup(row, col):
    return f"\x1b[{row};{col}H".encode()


def chunked(keys, data):
    coded = base64.b64encode(data)
    slices = [coded[i:i+4096] for i in range(0, len(coded), 4096)]
    return [ESC + b"_G" + (keys.encode() + b"," if not i else b"") +
            (b"m=0;" if i == len(slices) - 1 else b"m=1;") + part + ST
            for i, part in enumerate(slices)]


def png(width, height, rgba):
    def block(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))
    raw = (b"\0" + bytes(rgba) * width) * height
    return (b"\x89PNG\r\n\x1a\n" +
            block(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            block(b"IDAT", zlib.compress(raw)) + block(b"IEND", b""))


def winsize():
    return struct.unpack("HHHH", fcntl.ioctl(0, termios.TIOCGWINSZ, bytes(8)))


def child(fd):
    sock = socket.socket(fileno=fd)

    def respond(**fields):
        sock.sendall(json.dumps(fields).encode() + b"\n")

    tty.setraw(0)
    rows, cols, w, h = winsize()
    assert rows and cols and w and h, (rows, cols, w, h)
    respond(win=int(os.environ["WINDOWID"]), rows=rows, cols=cols,
            cw=w // cols, ch=h // rows, term=os.environ["TERM"])

    for line in sock.makefile("rb"):
        cmd = json.loads(line)
        if "resize" in cmd:
            for _ in range(100):
                if winsize()[:2] == tuple(cmd["resize"]):
                    break
                time.sleep(0.01)
            respond(size=winsize()[:2])
            continue
        if "icat" in cmd:
            result = subprocess.run(cmd["icat"], check=False, timeout=5, stderr=subprocess.PIPE)
            respond(returncode=result.returncode, stderr=result.stderr.decode(errors="replace"))
            continue
        data = bytes.fromhex(cmd["send"])
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
        needed = bytes.fromhex(cmd.get("expect", ""))
        answer = bytearray()
        if needed or cmd.get("quiet"):
            timeout = time.monotonic() + (0.10 if cmd.get("quiet") else 1.0)
            while time.monotonic() < timeout:
                if not select.select([0], [], [], max(0, timeout - time.monotonic()))[0]:
                    break
                answer.extend(os.read(0, 16384))
                if needed and needed in answer:
                    break
        respond(answer=answer.hex())


class Terminal:
    def __init__(self, sock, display, channel):
        self.sock, self.display = sock, display
        self.channel = channel
        ready = self.receive()
        for key, value in ready.items():
            setattr(self, key, value)
        assert self.term == "fat-256color", self.term

    def receive(self):
        return json.loads(self.channel.readline())

    def command(self, **data):
        self.sock.sendall(json.dumps(data).encode() + b"\n")
        return self.receive()

    def send(self, data, expect=b"", quiet=False):
        got = bytes.fromhex(self.command(send=data.hex(), expect=expect.hex(), quiet=quiet)["answer"])
        if expect:
            assert expect in got, (data[:100], expect, got)
        if quiet:
            assert not got, (data[:100], got)
        return got

    def focus(self):
        X.XSetInputFocus(self.display, self.win, 2, 0)
        X.XSync(self.display, 0)

    def resize(self, rows, cols):
        X.XResizeWindow(self.display, self.win, cols * self.cw + 2 * BORDER, rows * self.ch + 2 * BORDER)
        X.XSync(self.display, 0)
        assert self.command(resize=[rows, cols])["size"] == [rows, cols]
        self.rows, self.cols = rows, cols

    def point(self, row, col):
        return (BORDER + (col - 1) * self.cw + self.cw // 2,
                BORDER + (row - 1) * self.ch + self.ch // 2)

    def key(self, name, *modifiers):
        self.focus()
        codes = [X.XKeysymToKeycode(self.display, X.XStringToKeysym(k.encode()))
                 for k in (*modifiers, name)]
        assert all(codes), (name, modifiers)
        for code in codes:
            assert XTST.XTestFakeKeyEvent(self.display, code, 1, 0)
        for code in reversed(codes):
            assert XTST.XTestFakeKeyEvent(self.display, code, 0, 0)
        X.XSync(self.display, 0)

    def pointer(self, row, col):
        x, y = self.point(row, col)
        X.XWarpPointer(self.display, 0, self.win, 0, 0, 0, 0, x, y)

    def button(self, button, press):
        assert XTST.XTestFakeButtonEvent(self.display, button, press, 0)
        X.XSync(self.display, 0)

    def pixel(self, row, col, argb=False):
        x, y = self.point(row, col)
        picture = X.XGetImage(self.display, self.win, x, y, 1, 1, ~0, 2)
        assert picture
        try:
            return X.XGetPixel(picture, 0, 0) & (0xFFFFFFFF if argb else 0xFFFFFF)
        finally:
            X.XDestroyImage(picture)

    def expect_pixel(self, row, col, expected, argb=False, timeout=0.7):
        limit = time.monotonic() + timeout
        while True:
            got = self.pixel(row, col, argb)
            if got == expected:
                return
            if time.monotonic() >= limit:
                raise AssertionError(f"cell ({row},{col}): expected #{expected:06x}, got #{got:06x}")
            time.sleep(0.005)

    def expect_background(self, row, before, what="trail"):
        """Wait for the pixels left of the cursor to return to the background.

        The trail lasts cursortrailms (400 ms by default), and it stops drawing a
        little earlier once the lagging tip is inside the cursor cell, so poll
        for the settled state rather than sleeping for one fixed interval.
        """
        limit = time.monotonic() + TRAIL_SETTLE
        while True:
            if all(px == BACKGROUND for px in self.capture_row(row)[:before]):
                return
            if time.monotonic() >= limit:
                raise AssertionError(f"{what} did not clear within {TRAIL_SETTLE:.2f}s")
            time.sleep(0.005)

    def capture_row(self, row):
        x, y = self.point(row, 1)
        picture = X.XGetImage(self.display, self.win, BORDER, y, self.cols * self.cw, 1, ~0, 2)
        assert picture
        try:
            return [X.XGetPixel(picture, i, 0) & 0xFFFFFF for i in range(self.cols * self.cw)]
        finally:
            X.XDestroyImage(picture)


def write_settings(config, text):
    """Write a settings file; terminal() leaves a directory it did not create."""
    (Path(config) / "fat").mkdir(exist_ok=True)
    (Path(config) / "fat" / "config").write_text(text)
    return config


@contextmanager
def terminal(fat, *opts, config=None, geometry="40x12"):
    parent, peer = socket.socketpair()
    peer.set_inheritable(True)
    parent.settimeout(8)
    env = os.environ.copy()
    env.pop("FAT_TERM", None)
    # fat reads cursortrailms from $XDG_CONFIG_HOME/fat/config and rewrites it
    # from its shortcuts, so give each run an empty config directory. Otherwise
    # a duration saved on the developer's machine would change the timings
    # these assertions depend on. Pass config to share one across terminals.
    owned = config is None
    if owned:
        config = tempfile.mkdtemp(prefix="fat-config-")
        write_settings(config, BASELINE)
    env["XDG_CONFIG_HOME"] = config
    proc = subprocess.Popen([fat, *opts, "-g", geometry, "-e", sys.executable,
                             __file__, "--child", str(peer.fileno())],
                            pass_fds=(peer.fileno(),), stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, env=env)
    peer.close()
    display = X.XOpenDisplay(None)
    assert display, "Run the smoke test under xvfb-run"
    try:
        with parent.makefile("rb") as channel:
            t = Terminal(parent, display, channel)
            t.config = config
            t.fat = fat
            t.opts = opts
            yield t
    finally:
        X.XCloseDisplay(display)
        parent.close()
        try:
            _, err = proc.communicate(timeout=1)
        except subprocess.TimeoutExpired:
            proc.terminate()
            _, err = proc.communicate(timeout=3)
        if owned:
            shutil.rmtree(config, ignore_errors=True)
        if err:
            print(err.decode(errors="replace"), file=sys.stderr, end="")
        assert proc.returncode in (0, -15), proc.returncode


def reply(id, message=b"OK"):
    return apc("i=" + str(id))[:-2] + b";" + message + ST


def graphics(t):
    t.send(ESC + b"[?25l")
    t.send(apc("a=q,i=31,s=1,v=1,f=24", bytes(3)) + ESC + b"[c",
           reply(31) + ESC + b"[?62;22c")
    t.send(ESC + b"[16t", f"\x1b[6;{t.ch};{t.cw}t".encode())
    t.send(ESC + b"[14t", f"\x1b[4;{t.rows*t.ch};{t.cols*t.cw}t".encode())
    t.send(apc("a=q,i=31,t=f,f=100", b"/tmp/fat-nonexistent-graphics-file"), b"i=31;EBADF:")
    t.send(apc("a=q,i=31,t=s,f=100", b"/fat-nonexistent-shm"), b"i=31;EBADF:")
    t.send(apc("a=q,i=31,q=1,s=1,v=1,f=24", bytes(3)), quiet=True)
    t.send(apc("a=p,i=999,q=2"), quiet=True)
    t.send(apc("a=p,i=999"), b"i=999;ENOENT:")
    t.send(apc("a=T,f=100,i=32", b"not png"), b"i=32;EINVAL:")
    t.send(apc("a=q,i=32,s=1,v=1,f=24,m=1", b"RGB") + ESC + b"_Gm=0;=x==" + ST,
           b"i=32;EINVAL:")
    t.send(ESC + b"_G" + b"X" * 5000 + ST + ESC + b"[c", ESC + b"[?62;22c")
    t.send(apc("a=q,i=33,s=1,v=1,f=24,m=1", b"RGB") + ESC + b"_Gm=x;" + ST,
           b"i=33;EINVAL:")
    t.send(ESC + b"_Ga=q,i=34,s=1,v=1,f=24;" + b"A" * 5000 + ST,
           b"i=34;E2BIG:")

    red_rgb = bytes.fromhex("ff0000")
    t.send(cup(2, 2) + apc("a=t,i=1,f=24,s=1,v=1", red_rgb), reply(1))
    t.expect_pixel(2, 2, BACKGROUND)
    t.send(apc("a=p,i=1,p=7,c=3,r=2,C=1"), b"i=1,p=7;OK")
    t.expect_pixel(2, 2, RED)
    t.send(ESC + b"[6n", ESC + b"[2;2R")
    t.send(cup(3, 10) + apc("a=p,i=1,p=7,c=2,r=2,C=1"), b"i=1,p=7;OK")
    t.expect_pixel(2, 2, BACKGROUND)
    t.expect_pixel(3, 10, RED)
    t.send(apc("a=d,d=i,i=1,p=7,q=2"))
    t.expect_pixel(3, 10, BACKGROUND)
    t.send(cup(3, 14) + apc("a=p,i=1,p=8,c=2,r=2"), b"i=1,p=8;OK")
    t.send(ESC + b"[6n", ESC + b"[4;16R")
    t.expect_pixel(3, 14, RED)
    t.send(apc("a=T,f=24,i=1,s=1,v=1,x=1,C=1", red_rgb), b"i=1;EINVAL:")
    t.expect_pixel(3, 14, RED)
    t.send(apc("a=t,i=2,f=24,s=1,v=1", red_rgb) + apc("a=d,d=A"), reply(2))
    t.expect_pixel(3, 14, BACKGROUND)
    t.send(apc("a=p,i=2,C=1"), reply(2))
    t.send(apc("a=d,d=I,i=1,q=2") + apc("a=p,i=1"), b"i=1;ENOENT:")

    raw = bytes.fromhex("00ff00") * (40 * 32)
    first, last = chunked("a=T,i=7,f=24,s=40,v=32,C=1", raw)
    t.send(cup(5, 2) + first, quiet=True)
    t.expect_pixel(5, 2, BACKGROUND)
    t.send(cup(6, 2) + last, reply(7))
    t.expect_pixel(5, 2, BACKGROUND)
    t.expect_pixel(6, 2, GREEN)
    t.send(cup(6, 2) + ESC + b"[2K")
    t.expect_pixel(6, 2, GREEN)

    rgba = bytes.fromhex("0000ff80") * (14 * 28)
    t.send(cup(6, 2) + apc("a=T,f=32,i=8,o=z,s=14,v=28,C=1", zlib.compress(rgba)), reply(8))
    t.expect_pixel(6, 2, 0x007F80)
    t.send(apc("a=d,d=z,z=0,q=2"))
    t.expect_pixel(6, 2, BACKGROUND)

    image = png(21, 26, (0, 0, 255, 255))
    t.send(cup(7, 4) + apc(f"a=T,i=600,f=100,o=z,S={len(image)},C=1", zlib.compress(image)), reply(600))
    t.expect_pixel(7, 4, BLUE)
    t.send(ESC + b"[1S")
    t.expect_pixel(6, 4, BLUE)
    t.expect_pixel(8, 4, BACKGROUND)
    t.send(ESC + b"[?1049h")
    t.expect_pixel(6, 4, BACKGROUND)
    t.send(apc("a=p,i=600"), b"i=600;ENOENT:")
    t.send(cup(6, 4) + apc("a=T,f=24,i=600,s=1,v=1,c=2,C=1", red_rgb), reply(600))
    t.expect_pixel(6, 4, RED)
    t.send(ESC + b"[?1049l")
    t.expect_pixel(6, 4, BLUE)
    t.send(ESC + b"[?1049h")
    t.expect_pixel(6, 4, BACKGROUND)
    t.send(ESC + b"[?1049l" + ESC + b"[2J")
    t.expect_pixel(6, 4, BACKGROUND)

    t.send(cup(2, 4) + apc("a=T,f=24,i=51,s=2,v=1,x=1,w=1,c=2,C=1", red_rgb + bytes.fromhex("00ff00")), reply(51))
    t.expect_pixel(2, 4, GREEN)
    t.send(cup(2, 4) + apc("a=T,f=24,i=52,s=1,v=1,c=2,C=1,z=-2147483648", red_rgb), reply(52))
    t.expect_pixel(2, 4, GREEN)
    t.send(apc("a=d,d=i,i=51,q=2"))
    t.expect_pixel(2, 4, RED)
    t.send(cup(2, 4) + ESC + b"[48;2;0;0;255m " + ESC + b"[0m")
    t.expect_pixel(2, 4, BLUE)
    t.send(cup(2, 4) + apc("a=T,f=24,i=53,s=1,v=1,c=2,C=1,z=-1", bytes.fromhex("00ff00")), reply(53))
    t.expect_pixel(2, 4, GREEN)
    t.send(cup(11, 2) + apc("a=T,f=24,s=1,v=1,i=54,c=1,r=1,C=1", red_rgb), reply(54))
    t.expect_pixel(11, 2, RED)
    t.send(cup(1, 1))
    t.resize(9, 31)
    t.expect_pixel(2, 4, GREEN)
    t.resize(12, 40)
    t.expect_pixel(11, 2, BACKGROUND)
    t.resize(9, 31)
    t.send(ESC + b"c" + ESC + b"[?25l")
    t.expect_pixel(2, 4, BACKGROUND)

    assert re.search(rb"\x1b_Gi=[0-9]+,I=98;OK", t.send(apc("a=t,I=98,f=24,s=1,v=1", red_rgb), b",I=98;OK"))
    t.send(cup(9, 3) + apc("a=p,I=98,c=2,r=1"), b",I=98;OK")
    t.expect_pixel(9, 3, RED)
    t.send(cup(9, t.cols - 1) + apc("a=p,I=98,c=2,r=1"), b",I=98;OK")
    t.send(ESC + b"[6n", ESC + b"[9;1R")
    t.expect_pixel(8, t.cols, RED)
    print("Kitty PTY replies, clipping, crop/scale, alpha, z-order, scroll, resize and alternate screen OK")


def icat(t, directory):
    kitten = shutil.which("kitten")
    if not kitten:
        return
    image = str(Path(directory) / "green.png")
    Path(image).write_bytes(png(21, 26, (0, 255, 0, 255)))
    t.send(ESC + b"[2J" + ESC + b"[?25l")
    args = [kitten, "icat", "--stdin=no", "--detection-timeout=1", "--detect-support"]
    result = t.command(icat=args)
    assert not result["returncode"], result
    args = [kitten, "icat", "--stdin=no", "--detection-timeout=1", "--place=6x3@1x1", "--align=left", image]
    result = t.command(icat=args)
    assert not result["returncode"], result
    t.expect_pixel(2, 2, GREEN)
    t.send(ESC + b"[2J" + cup(1, 1))
    args = [kitten, "icat", "--stdin=no", "--transfer-mode=stream", "--align=left", image]
    result = t.command(icat=args)
    assert not result["returncode"], result
    t.expect_pixel(1, 1, GREEN)
    rows = (26 + t.ch - 1) // t.ch
    cols = (21 + t.cw - 1) // t.cw
    t.send(ESC + b"[6n", f"\x1b[{rows + 1};{cols + 1}R".encode())
    print("kitten icat auto-detection, placement and streaming OK")


def cursors(t, active):
    t.focus()
    t.send(ESC + b"[0m" + ESC + b"[?25h" + cup(4, 3))
    t.expect_pixel(4, 3, WHITE)
    t.send(cup(4, 16))
    limit = time.monotonic() + 0.5
    before_head = (16 - 1) * t.cw
    seen = False
    while time.monotonic() < limit:
        row = t.capture_row(4)
        if row[before_head + t.cw // 2] == WHITE:
            seen |= any(BACKGROUND < v < WHITE for v in row[:before_head])
            if seen or not active:
                break
        time.sleep(0.004)
    assert seen == active, (seen, active)
    if active:
        t.expect_background(4, before_head)
    print("cursor trail " + ("rendered and settled" if active else "disabled by -N") + " OK")


def trail_setting(t, key):
    """Read one saved setting, or None when no file has been written yet."""
    path = Path(t.config) / "fat" / "config"
    if not path.exists():
        return None
    for line in path.read_text().splitlines():
        line = line.strip()
        if line.startswith(key):
            return int(line.split("=", 1)[1])
    return None


def expect_setting(t, key, expected, timeout=1.5):
    limit = time.monotonic() + timeout
    while trail_setting(t, key) != expected:
        assert time.monotonic() < limit, (key, trail_setting(t, key), expected)
        time.sleep(0.01)


def trail_pixels(t):
    """Largest count of blended trail pixels left of the cursor while it moves."""
    best = 0
    t.send(ESC + b"[0m" + ESC + b"[?25h" + cup(4, 3))
    t.expect_pixel(4, 3, WHITE)
    for target in (8, 12, 16):
        t.send(cup(4, target))
        limit = time.monotonic() + 0.2
        before = (target - 1) * t.cw
        while time.monotonic() < limit:
            row = t.capture_row(4)
            best = max(best, sum(1 for v in row[:before] if BACKGROUND < v < WHITE))
            time.sleep(0.004)
    return best


def trail_shortcut(t, config):
    """The shortcuts adjust the duration and the reach, and save both."""
    if XTST is None:
        return
    t.focus()
    assert trail_setting(t, "cursortrailms") is None
    assert trail_setting(t, "cursortrailcells") is None

    # Duration: Ctrl+Shift+] lengthens, Ctrl+Shift+[ shortens, in 100 ms steps.
    t.key("braceright", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailms", 500)
    t.key("braceleft", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailms", 400)

    # Reach: Ctrl+Shift+. lengthens, Ctrl+Shift+, shortens, in 2 cell steps.
    t.key("greater", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailcells", 20)
    t.key("comma", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailcells", 18)

    # Saturate upwards: repeats must stop at the caps, not wrap around.
    for _ in range(60):
        t.key("braceright", "Control_L", "Shift_L")
    for _ in range(80):
        t.key("greater", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailms", 5000, timeout=3.0)
    expect_setting(t, "cursortrailcells", 128, timeout=3.0)
    print("Ctrl+Shift+bracket/dot/comma adjust duration and reach, and save them OK")

    # A window started afterwards must load both saved settings.
    with terminal(t.fat, *t.opts, config=config) as later:
        assert trail_setting(later, "cursortrailms") == 5000
        assert trail_setting(later, "cursortrailcells") == 128
    print("A new window inherits the saved duration and reach OK")


def trail_revive(t, config):
    """A -N window draws no trail until a shortcut turns it back on."""
    if XTST is None:
        return
    t.focus()
    assert trail_setting(t, "cursortrailms") is None
    assert trail_pixels(t) == 0, "trail was drawn despite -N"
    t.key("braceright", "Control_L", "Shift_L")
    expect_setting(t, "cursortrailms", 500)
    # The mask picture is built on demand, so the trail must render now.
    assert trail_pixels(t) > 0, "shortcut did not revive the trail"
    print("A shortcut revives the trail in a -N window OK")


def autoscroll(t):
    """Dragging past the top edge scrolls the history, so copies span screens."""
    if XTST is None:
        print("Scrollback autoscroll check skipped: libXtst not installed")
        return
    t.send(ESC + b"[?25l" + ESC + b"[2J" + cup(1, 1))
    count = t.rows + 80
    t.send(b"\r\n".join(f"\x1b[48;2;{i + 12};0;0m \x1b[0mLINE-{i:03d}".encode()
                        for i in range(count)))
    # Each line carries its index in the background colour, so the top row
    # names the oldest visible line without reading glyphs back.
    time.sleep(0.3)
    top = (t.pixel(1, 1) >> 16) - 12
    assert top > 0, top
    t.key("Prior", "Shift_L")
    time.sleep(0.15)
    top = (t.pixel(1, 1) >> 16) - 12

    # Drag from the top row upwards, past the window edge, and hold there.
    t.pointer(1, 2)
    t.button(1, 1)
    time.sleep(0.1)
    X.XWarpPointer(t.display, 0, t.win, 0, 0, 0, 0, 20, -40)
    X.XSync(t.display, 0)
    time.sleep(1.2)
    t.pointer(1, 5)
    t.button(1, 0)
    time.sleep(0.2)

    t.key("Insert", "Shift_L")
    pasted = t.send(b"", b"LINE-").decode(errors="replace")
    nums = sorted(int(n) for n in re.findall(r"LINE-(\d+)", pasted))
    assert nums, pasted
    # A selection can only reach above the pre-drag top row if the view scrolled.
    assert nums[0] < top, (nums[0], top, pasted[:80])
    # And it must span more than the rows that were on screen.
    assert len(set(nums)) > t.rows, (len(set(nums)), t.rows)
    assert nums == list(range(nums[0], nums[0] + len(nums))), nums
    print("Dragging past the top edge autoscrolls, copying more than one screen OK")


def appearance(t):
    """The compiled-in st defaults, with -A 0.6 to exercise translucency."""
    t.focus()
    t.send(ESC + b"[?25l")
    t.expect_pixel(2, 2, STBG_TRANSLUCENT, argb=True)
    t.send(ESC + b"]11;?\a", ESC + b"]11;rgb:0000/0000/0000\a")
    t.send(cup(2, 2) + ESC + b"[40m " + ESC + b"[0m " +
           ESC + b"[48;2;0;0;0m " + ESC + b"[0m")
    t.expect_pixel(2, 2, 0xFF000000, argb=True)
    t.expect_pixel(2, 3, STBG_TRANSLUCENT, argb=True)
    t.expect_pixel(2, 4, 0xFF000000, argb=True)
    t.send(cup(3, 2) + apc("a=T,f=32,i=7,s=1,v=1,c=1,r=1,C=1", bytes([0, 0, 255, 128])), reply(7))
    t.expect_pixel(3, 2, 0xCC000080, argb=True)
    t.send(apc("a=d,d=I,i=7,q=2"))
    t.expect_pixel(3, 2, STBG_TRANSLUCENT, argb=True)
    t.send(cup(4, 2) + ESC + b"[?25h")
    t.expect_pixel(4, 2, 0xFF000000 | STCURSOR, argb=True)
    t.send(cup(4, 9))
    t.expect_pixel(4, 9, 0xFF000000 | STCURSOR, argb=True)
    t.expect_pixel(4, 2, STBG_TRANSLUCENT, argb=True, timeout=TRAIL_SETTLE)
    if xprop := shutil.which("xprop"):
        # The st defaults ask for decorations, so no undecorated hint is set.
        hints = subprocess.run([xprop, "-id", str(t.win), "_MOTIF_WM_HINTS"],
                               check=False, stdout=subprocess.PIPE, text=True).stdout
        assert not re.search(r"0x2, 0x0, 0x0, 0x0, 0x0", hints), hints
        # xprop renders a set _NET_WM_ICON back as the sizes it contains.
        icon = subprocess.check_output([xprop, "-id", str(t.win), "_NET_WM_ICON"], text=True)
        assert "Icon (32 x 32)" in icon, icon[:200]
    print("st background alpha, opaque cursor and SGR colors, decorations, window icon and Kitty alpha OK")


def settings(t):
    """A file written by fatconf, or by a theme import, decides the palette."""
    t.focus()
    t.send(ESC + b"]11;?\a", ESC + b"]11;rgb:1010/1010/1010\a")
    t.send(cup(2, 2) + ESC + b"[41m " + ESC + b"[0m ")
    t.expect_pixel(2, 2, SETTINGS_RED)
    t.expect_pixel(2, 3, 0x101010)
    t.send(cup(2, 4) + ESC + b"[?25h")
    t.expect_pixel(2, 4, SETTINGS_CURSOR)
    if xprop := shutil.which("xprop"):
        # The file asks for no title bar, unlike the compiled-in default.
        hints = subprocess.run([xprop, "-id", str(t.win), "_MOTIF_WM_HINTS"],
                               check=False, stdout=subprocess.PIPE, text=True).stdout
        assert re.search(r"0x2, 0x0, 0x0, 0x0, 0x0", hints), hints
    print("settings file background, red, cursor colours and hidden title bar are applied")


def cursor_shape(t):
    """cursor_shape=beam draws a two-pixel bar at the left of the cell."""
    t.focus()
    t.send(ESC + b"[0m" + ESC + b"[?25h" + cup(3, 4))
    limit = time.monotonic() + 0.7
    while True:
        cell = t.capture_row(3)[3 * t.cw:4 * t.cw]
        if cell[0] == 0x8899aa and cell[1] == 0x8899aa:
            break
        assert time.monotonic() < limit, cell
        time.sleep(0.005)
    assert all(v == 0x101010 for v in cell[2:]), cell
    print("settings file cursor_shape=beam draws a beam OK")


def history(t):
    if XTST is None:
        print("Scrollback keyboard and wheel checks skipped: libXtst not installed")
        return
    t.send(ESC + b"[?25l" + ESC + b"[2J" + cup(1, 1))
    t.send(b"\r\n".join(f"\x1b[48;2;{i + 12};0;0m \x1b[0mLINE-{i:03}".encode()
                        for i in range(t.rows + 5)))
    t.expect_pixel(1, 1, 17 << 16)
    t.send(cup(1, 15) + apc("a=T,i=9,f=24,s=1,v=1,c=1,r=1,C=1", bytes([255, 0, 0])), reply(9))
    t.expect_pixel(1, 15, RED)
    t.key("Prior", "Shift_L")
    t.expect_pixel(1, 1, 12 << 16)
    t.expect_pixel(1, 15, BACKGROUND)
    t.pointer(1, 2)
    t.button(1, 1)
    t.pointer(1, 9)
    t.button(1, 0)
    t.key("Insert", "Shift_L")
    t.send(b"", b"LINE-000")
    t.expect_pixel(1, 1, 17 << 16)
    t.expect_pixel(1, 15, RED)
    t.button(4, 1)
    t.button(4, 0)
    t.expect_pixel(1, 1, 14 << 16)
    t.key("Next", "Shift_L")
    t.expect_pixel(1, 1, 17 << 16)
    t.send(ESC + b"[?1049h")
    t.button(4, 1)
    t.button(4, 0)
    t.send(b"", ESC + b"[A" + ESC + b"[A" + ESC + b"[A")
    t.send(ESC + b"[?1049l" + ESC + b"[3J" + ESC + b"[6n", b"R")
    t.key("Prior", "Shift_L")
    t.expect_pixel(1, 1, 17 << 16)
    print("Foot-style scrollback paging, wheel, selection, alternate scroll and Kitty layer restoration OK")


def font_zoom(t):
    if XTST is None:
        return

    def cells():
        reply = t.send(ESC + b"[16t", b"t")
        height, width = re.search(rb"\x1b\[6;(\d+);(\d+)t", reply).groups()
        return int(height), int(width)

    def check(key, modifiers, condition, count=4):
        for _ in range(count):
            t.key(key, "Control_L", *modifiers)
        deadline = time.monotonic() + 0.7
        while True:
            size = cells()
            if condition(size):
                return size
            assert time.monotonic() < deadline, (key, size)
            time.sleep(0.01)

    original = cells()
    t.key("Caps_Lock")
    try:
        smaller = check("minus", (), lambda size: size < original)
        larger = check("plus", ("Shift_L",), lambda size: size > smaller)
        check("equal", (), lambda size: size > larger)
        check("0", (), lambda size: size == original, count=1)
    finally:
        t.key("Caps_Lock")
    print("Ctrl+Minus, Ctrl+Plus, Ctrl+Equal and Ctrl+0 work with Caps Lock enabled")


if __name__ == "__main__":
    if sys.argv[1] == "--child":
        child(int(sys.argv[2]))
    else:
        fat = str(Path(sys.argv[1]).resolve())
        baseline = ("-A", "1", "-f", "Liberation Mono:pixelsize=12:antialias=true:autohint=true")
        with terminal(fat, *baseline) as t, tempfile.TemporaryDirectory(prefix="fat-test-") as temp:
            graphics(t)
            icat(t, temp)
            t.send(ESC + b"[2J")
            cursors(t, True)
        with terminal(fat, "-N", *baseline) as t:
            cursors(t, False)
            history(t)
        with terminal(fat, *baseline, geometry="40x12+60+90") as t:
            autoscroll(t)
        with tempfile.TemporaryDirectory(prefix="fat-defaults-") as config:
            with terminal(fat, "-A", "0.6", config=config) as t:
                appearance(t)
        with terminal(fat) as t:
            font_zoom(t)
        with tempfile.TemporaryDirectory(prefix="fat-settings-") as config:
            write_settings(config, SETTINGS)
            with terminal(fat, config=config) as t:
                settings(t)
        with tempfile.TemporaryDirectory(prefix="fat-cursor-") as config:
            write_settings(config, "cursor_shape=beam\nbackground=#101010\n"
                                    "cursor=#8899aa\n")
            with terminal(fat, "-A", "1", "-N", config=config) as t:
                cursor_shape(t)
        # The trail checks poll for a white cursor against a dark background,
        # so they use the baseline instead of the compiled-in theme.
        with tempfile.TemporaryDirectory(prefix="fat-trail-") as config:
            write_settings(config, BASELINE)
            with terminal(fat, *baseline, config=config) as t:
                trail_shortcut(t, config)
        with tempfile.TemporaryDirectory(prefix="fat-trail-") as config:
            write_settings(config, BASELINE)
            with terminal(fat, "-N", *baseline, config=config) as t:
                trail_revive(t, config)
