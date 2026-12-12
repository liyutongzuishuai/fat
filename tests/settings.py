#!/usr/bin/env python3
"""Check that an exported fat binary carries its settings.

fatconf writes the settings file and can append it to a copy of the fat
binary. These checks import a theme, export a binary, then run that binary
twice: once with no settings file, where the embedded copy must apply, and
once with a settings file, which must win over the embedded copy.
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

import smoke

ESC = b"\x1b"
BACKGROUND = "#101010"
OVERLAY = "#202020"


def writesettings(config, text):
    (Path(config) / "fat").mkdir(exist_ok=True)
    (Path(config) / "fat" / "config").write_text(text)


def ask(t, expected):
    """The terminal reports the background it is drawing with."""
    t.focus()
    t.send(ESC + b"]11;?\a", b"\x1b]11;rgb:" + expected + b"\a")


def reply(colour):
    """OSC 11 announces each 8-bit channel as the 16-bit value it repeats."""
    digits = colour.lstrip("#")
    return "/".join(digits[i:i + 2] * 2 for i in (0, 2, 4)).encode()



def export(fatconf, fat, config, out):
    env = dict(os.environ, XDG_CONFIG_HOME=str(config))
    result = subprocess.run([fatconf, "export", fat, str(out)], env=env,
                            check=True, stdout=subprocess.PIPE, text=True)
    assert out.exists() and os.access(out, os.X_OK), (result.stdout, out)
    assert out.stat().st_size > Path(fat).stat().st_size, out.stat().st_size
    return out


def main(fat, fatconf):
    fat = str(Path(fat).resolve())
    fatconf = str(Path(fatconf).resolve())
    if not hasattr(smoke, "terminal"):
        raise SystemExit("run this under xvfb-run, next to tests/smoke.py")

    with tempfile.TemporaryDirectory(prefix="fat-export-") as config:
        theme = Path(config) / "theme.conf"
        theme.write_text(f"background {BACKGROUND}\nforeground #dddddd\n"
                         f"cursor #8899aa\ncolor1 #cc0000\n")
        env = dict(os.environ, XDG_CONFIG_HOME=config)
        subprocess.run([fatconf, "import", "kitty", str(theme)], env=env,
                       check=True, stdout=subprocess.PIPE)
        listed = subprocess.run([fatconf, "show"], env=env, check=True,
                                stdout=subprocess.PIPE, text=True).stdout
        assert f"background={BACKGROUND}" in listed, listed
        exported = export(fatconf, fat, config, Path(config) / "fat-exported")

        # No settings file: the embedded copy decides the background.
        with tempfile.TemporaryDirectory(prefix="fat-embedded-") as empty:
            with smoke.terminal(str(exported), "-A", "1", config=empty) as t:
                ask(t, reply(BACKGROUND))

        # A settings file present on the machine wins over the embedded copy.
        with tempfile.TemporaryDirectory(prefix="fat-overlay-") as overlay:
            writesettings(overlay, f"background={OVERLAY}\n")
            with smoke.terminal(str(exported), "-A", "1", config=overlay) as t:
                ask(t, reply(OVERLAY))

        # The unmodified binary keeps the compiled-in st background.
        with tempfile.TemporaryDirectory(prefix="fat-plain-") as plain:
            with smoke.terminal(fat, "-A", "1", config=plain) as t:
                ask(t, reply("#000000"))

    print("Theme import, binary export and the embedded settings trailer OK")


if __name__ == "__main__":
    main(*sys.argv[1:3])
