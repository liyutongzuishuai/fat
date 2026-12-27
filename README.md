# fat

<img align="right" width="96" height="96" src="icons/fat-128.png" alt="fat icon">

**A small X11 terminal with Kitty images and a cursor trail.**

[简体中文](README.zh-CN.md) · [Troubleshooting](docs/faq.md) · [Changelog](CHANGELOG.md)

fat (*fuck al termial*) is a terminal emulator built on [suckless st](https://st.suckless.org/) for Linux desktops running X11 or XWayland. It pairs the original st look with inline graphics and a fading cursor trail. It uses C, Xft, and XRender, not OpenGL or a GUI toolkit.

![fat showing fastfetch, an image drawn with kitten icat, and the cursor trail](docs/demo.gif)

![fat running fastfetch over a wallpaper](docs/screenshot.jpg)

## What it includes

- **Kitty static graphics:** inline PNG, RGB, and RGBA images with transparency, scaling, cropping, layering, and scrolling.
- **Cursor trail:** the cursor moves immediately, and the trail tapers and fades over 400 ms by default while reaching 18 cells behind it. <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>[</kbd>/<kbd>]</kbd> changes the duration in 100 ms steps and <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>,</kbd>/<kbd>.</kbd> the reach in 2 cell steps; both are written to `$XDG_CONFIG_HOME/fat/config` and persist across restarts. It schedules no animation frames at rest.
- **st defaults:** the original st theme: Liberation Mono at 12 pixels, the upstream st palette with gray90 text on black, a 1-pixel border, decorated windows, and an opaque background. An ordinary monospace font works as a fallback.
- **Runtime settings:** `$XDG_CONFIG_HOME/fat/config` (or `~/.config/fat/config`) changes the font, colors, background opacity, cursor, and trail without a rebuild. `fatconf` edits the file and imports kitty or foot themes; a key that is absent keeps the compiled-in value.
- **Scrollback:** the main screen retains up to 1,000 lines. Use the wheel or <kbd>Shift</kbd> + <kbd>Page Up</kbd>/<kbd>Page Down</kbd>; typing or pasting returns to live output. Drag a selection past the top or bottom edge of the window and it keeps scrolling while the button is held, so <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>C</kbd> can copy more than one screen of history.
- **Input methods:** composed input works with fcitx5 or ibus over XIM, even when the session only exported the input method to Wayland clients.

## Build and run

Install a C compiler, `make`, `pkg-config`, `tic`, and development packages for X11, Xft, XRender, Fontconfig, FreeType, libpng, and zlib. `make` builds both `fat` and `fatconf`; `fatconf` needs Fontconfig only, while the X11 packages are for fat itself.

**Fedora**

```sh
sudo dnf install gcc make pkgconf-pkg-config ncurses \
  libX11-devel libXft-devel libXrender-devel fontconfig-devel \
  freetype-devel libpng-devel zlib-devel
```

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config ncurses-bin \
  libx11-dev libxft-dev libxrender-dev libfontconfig-dev \
  libfreetype-dev libpng-dev zlib1g-dev
```

```sh
git clone https://github.com/liyutongzuishuai/fat.git
cd fat
make
tic -x -o "$HOME/.terminfo" fat.info
./fat
```

If a development package is missing, `make` prints which ones and the install
command for your distribution instead of failing inside the compiler.

To install without root (add `$HOME/.local/bin` to your `PATH`):

```sh
make PREFIX="$HOME/.local" TERMINFO="$HOME/.terminfo" install
```

`make install` also installs `fatconf` to the same bin directory, the man pages, `fat.desktop`, and hicolor icons under `share/applications` and `share/icons`, so launchers and taskbars show fat's icon instead of a generic terminal.

fat sets `TERM=fat-256color`. For SSH hosts that don't recognize it, see [the terminfo instructions](docs/faq.md#what-if-a-remote-host-does-not-recognize-fat-256color).

## Show an image

![yazi previewing an image inside fat with the Kitty graphics protocol](docs/image-preview.jpg)

Run inside fat with the `kitten` utility installed:

```sh
kitten icat --transfer-mode=stream ./image.png
```

fat supports the direct-stream subset of the [Kitty graphics protocol](https://sw.kovidgoyal.net/kitty/graphics-protocol/), including detection, chunking, zlib compression, reusable placements, and deletion. `kitten` is only an example client. Disk and shared-memory transfer modes are not supported; graphics escape sequences never open local image files. Animation, Unicode placeholders, relative placements, and indexed-color images are not supported either. The Kitty keyboard protocol and Sixel are separate protocols and are not implemented.

## Input methods

fat talks to a running input method over XIM. Wayland sessions often export
`GTK_IM_MODULE` and `QT_IM_MODULE` but not `XMODIFIERS`, which is all an X11
client needs, so fat looks for a registered XIM server itself and sets
`XMODIFIERS=@im=fcitx` or `@im=ibus` when the session left it unset. A value
the session already provides is used unchanged.

If composition still does not work, check that the input method runs with its
X11/XIM frontend. For fcitx5, `fcitx5-remote --check -x` exits non-zero when it
is not; restarting `fcitx5` from the session usually fixes it. The candidate
window is drawn by the input method, so it follows its own theme; fat reports
the caret position on every move so the candidates appear next to it.

## Shortcuts

| Shortcut | Action |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>+</kbd> or <kbd>=</kbd> | Enlarge the font |
| <kbd>Ctrl</kbd> + <kbd>-</kbd> | Shrink the font |
| <kbd>Ctrl</kbd> + <kbd>0</kbd> | Reset the font size |
| <kbd>Ctrl</kbd> + wheel | Adjust the font size in 0.5 pt steps |
| <kbd>Shift</kbd> + <kbd>Page Up</kbd>/<kbd>Page Down</kbd> | Page through scrollback |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>C</kbd>/<kbd>V</kbd> | Copy/paste via the clipboard |
| <kbd>Shift</kbd> + <kbd>Insert</kbd>, or middle click | Paste the primary selection |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>N</kbd> | Open a terminal in the current directory on Linux |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>]</kbd>/<kbd>[</kbd> | Lengthen/shorten the cursor trail by 100 ms (saved for later windows) |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>.</kbd>/<kbd>,</kbd> | Lengthen/shorten how far the trail reaches, by 2 cells (saved) |

## Customize

Override a setting for one window:

```sh
fat -f 'monospace:size=14'   # Override the font
fat -A 1                    # Use an opaque background
fat -N                      # Disable the cursor trail for this window
```

For lasting changes, run `fatconf`:

```sh
fatconf
```

`fatconf` edits `$XDG_CONFIG_HOME/fat/config` (or `~/.config/fat/config`), a list of `key=value` lines:

| Key | Value |
| --- | --- |
| `font` | A Fontconfig pattern, such as `Liberation Mono:pixelsize=12` |
| `foreground`, `background` | Default text and cell colors |
| `cursor`, `cursor_text_color` | Cursor colors |
| `color0`..`color15` | The 16 ANSI colors; foot's `regular0`..`regular7` and `bright0`..`bright7` are accepted too |
| `background_opacity` (or `alpha`) | `0.0` to `1.0` |
| `cursor_shape` | `block`, `beam`, `underline`, or `0`..`7` |
| `decorations` | `1`/`on` for a window title bar, `0`/`off` to hide it; kitty's `hide_window_decorations` is read too |
| `cursortrailms`, `cursortrailcells` | Trail duration and reach |

A key that is absent keeps the value compiled into `config.h`. Colours may be written as `#rrggbb` or, as foot writes them, as bare `rrggbb`. fat reads the file when it starts, so open a new window after saving; the trail shortcuts rewrite their two keys immediately. `fat -f` and `-A` override the file for one window.

In `fatconf`, every line is also a click target: click the font line to pick a font from Fontconfig, click the title bar line to hide or show the window title bar, click the theme line to choose the built-in st theme or a theme file found in the kitty and foot theme directories or `./themes`, and click a button to run it. The wheel scrolls a list. <kbd>k</kbd> imports a whole kitty config (`~/.config/kitty/kitty.conf`) and <kbd>o</kbd> a whole foot config (`~/.config/foot/foot.ini`). <kbd>c</kbd> steps the opacity down through 1.0 to 0.5, <kbd>C</kbd> steps it back up, <kbd>d</kbd> hides or shows the title bar, and <kbd>s</kbd> saves the file. To carry the settings to a machine where no settings file exists, export a binary:

```sh
fatconf export [FATBIN] OUT
```

fat reads the settings appended to `OUT`; a settings file on the machine still wins.

The compiled defaults are in [config.def.h](config.def.h). On the first build, `make` copies them to `config.h`; edit that generated file and rebuild to customize. The trail is controlled by `cursortrailms` (duration), `cursortrailcells` (reach in cells), and `cursortrailopacity`; graphics use a bounded 32 MiB image cache by default. See `man fat`, `man fatconf`, and the [FAQ](docs/faq.md#how-do-i-get-background-blur-in-niri) for background blur in Niri.

`cursortrailms` and `cursortrailcells` in `config.h` only seed values: at startup fat reads them from `$XDG_CONFIG_HOME/fat/config` (or `~/.config/fat/config`) when that file exists, and the trail shortcuts rewrite both. Delete the line to return to the compiled default. `fat -N` disables the trail for one window without touching the saved value, and a trail shortcut pressed in that window turns the trail back on.

## Tests and license

`make check` tests cursor-trail geometry. `make check-x11` uses Xvfb, `xauth`, and Python 3 to check terminal replies and rendered pixels; libXtst enables keyboard and mouse tests, and `kitten` enables the `icat` compatibility check. `make dist` creates a source archive.

fat is based on suckless st, which is based on Aurélien APTEL's bt. See the [MIT/X Consortium license](LICENSE).
