#!/usr/bin/env python3
"""Import kitty and foot themes and check that fat renders them.

The theme files are copied in rather than downloaded so the test stays offline
and reproducible; they are the published catppuccin, dracula and tokyonight
colours, one of them in foot's sectioned format with its bare hexadecimal
values and its two-value cursor line.
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile

import smoke

HERE = Path(__file__).resolve().parent
THEMES = HERE / "themes"


def read_settings(config):
    path = Path(config) / "fat" / "config"
    found = {}
    if path.exists():
        for line in path.read_text().splitlines():
            if "=" in line and not line.startswith("#"):
                key, value = line.split("=", 1)
                found[key.strip()] = value.strip()
    return found


def import_theme(fatconf, config, path):
    kind = "foot" if path.suffix == ".ini" else "kitty"
    env = dict(os.environ, XDG_CONFIG_HOME=str(config))
    return subprocess.run([fatconf, "import", kind, str(path)], env=env,
                          capture_output=True, text=True)


def main(fat, fatconf):
    themes = sorted(p for p in THEMES.iterdir() if p.suffix in (".conf", ".ini"))
    if not themes:
        raise SystemExit(f"no theme files in {THEMES}")

    for path in themes:
        with tempfile.TemporaryDirectory(prefix="fat-theme-") as config:
            result = import_theme(fatconf, config, path)
            assert result.returncode == 0, (path.name, result.stderr)
            settings = read_settings(config)
            colours = sorted(k for k in settings if k.startswith("color"))
            assert len(colours) >= 16, (path.name, colours)
            assert "foreground" in settings and "background" in settings, (path.name, settings)
            for key in ("foreground", "background", "color0", "color15"):
                assert settings[key].startswith("#"), (path.name, key, settings[key])

            # fat must draw the background and the first ANSI colour.
            want_bg = int(settings["background"].lstrip("#"), 16)
            want_red = int(settings["color1"].lstrip("#"), 16)
            with smoke.terminal(str(fat), "-A", "1", config=config) as t:
                t.focus()
                t.send(b"\x1b[?25l\x1b[2J\x1b[H\x1b[41m \x1b[0m\x1b[2;1H")
                t.expect_pixel(1, 3, want_bg)
                t.expect_pixel(1, 1, want_red)
            print(f"{path.name:28s} {len(colours)} colours, background and red rendered OK")

    # A file that carries no settings must not look like a success.
    with tempfile.TemporaryDirectory(prefix="fat-theme-") as config:
        junk = Path(config) / "junk.conf"
        junk.write_text("404: Not Found\n")
        result = import_theme(fatconf, config, junk)
        assert result.returncode != 0, "a file with no settings reported success"
        assert "no font or colour settings" in result.stderr, result.stderr
    print("a file with no settings is reported as a failure OK")


if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "./fat",
         sys.argv[2] if len(sys.argv) > 2 else "./fatconf")
