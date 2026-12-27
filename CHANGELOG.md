# Changelog

## 0.3.0 - 2026-12-26

- Apply `cursor_shape` from the settings file: it was read after the window
  had already been given the compiled-in cursor, so `cursor_shape=beam` or
  `underline` in the file did not take effect. `fat` now sets the cursor after
  reading its settings, and a non-numeric value no longer parses as 0 (a
  block cursor).
- Let `fatconf export OUT` take a single output path, as the man page
  documents; previously a single argument was ignored and the export went to
  `./fat-configured`. `fatconf export FATBIN OUT` still works. Both `export`
  and `fatconf theme save NAME` create missing parent directories instead of
  failing.
- Treat a theme whose settings all come from an `include` file as a successful
  import instead of reporting "no font or colour settings".
- Show `alpha=` in the interface's opacity row, so a value written as `alpha`
  is not displayed as 1.0 while it is in effect.
- Rework the `fatconf` interface: the main screen shows one row per setting
  and a row of buttons, every row is a click target and clears before it is
  redrawn, so nothing is left behind and a narrow window no longer breaks the
  frame. It speaks Chinese when the locale is Chinese and English otherwise;
  `FATCONF_LANG` overrides the choice.
- Import the themes as they are actually published: foot's bare hexadecimal
  colours gain their `#`, a foot `cursor` line that carries two colours is
  split into the cursor and its text colour, kitty's `cursor_text_color
  background` keyword is resolved to the background colour, and a file with
  no settings at all is reported as a failure instead of a success.
- Make the window title bar a runtime setting: `decorations=0` hides it
  without a rebuild, kitty's `hide_window_decorations` and foot's
  `[csd] preferred=none` are mapped onto it when a theme is imported, and
  `fatconf` has a title bar row that a click or `d` toggles.
- Create the settings directory, including missing parents, when saving.
- Cover the interface with `tests/fatconf.py` (keys, mouse, both languages,
  narrow windows, every subcommand) and the published catppuccin, dracula and
  tokyonight themes with `tests/themes.py`, which also checks that fat draws
  the imported background and colours.
- Restore the original st look as the compiled-in default: Liberation Mono at
  12 pixels, the upstream st palette with gray90 text on black, a 1-pixel
  border, window decorations, and an opaque background. The Foot-inspired
  defaults are gone.
- Read runtime settings from `$XDG_CONFIG_HOME/fat/config` (or
  `~/.config/fat/config`): `key=value` lines spelled the way kitty and foot
  spell them. The file can set `font`, `foreground`, `background`, `cursor`,
  `cursor_text_color`, `color0`..`color15` (or foot's `regular0`..`regular7`
  and `bright0`..`bright7`), `background_opacity` (or `alpha`),
  `cursor_shape`, `cursortrailms`, and `cursortrailcells`. A key that is
  absent keeps the value compiled into `config.h`.
- Add `fatconf`, a terminal interface that picks a font from Fontconfig and a
  theme from the built-in st theme, the kitty and foot theme directories, or
  `./themes`, imports a whole `kitty.conf` or `foot.ini` with one key, and
  saves the settings file.
- Add `fatconf export [FATBIN] OUT`, which copies the fat binary and appends
  the settings to it. fat reads the embedded copy when no settings file is
  present; a settings file on the machine still wins.
- Kitty graphics, scrollback, the cursor trail, XIM input methods, and the
  terminfo entry are unchanged.
- Give the window an application icon (`_NET_WM_ICON`) and install
  `fat.desktop` with hicolor icons, so launchers and taskbars show fat
  instead of a generic terminal.
- Replace the README illustration with screenshots taken from a real
  session, including an image preview from yazi and the new icon.
- Add a demo GIF to the README showing fastfetch, an image drawn with
  `kitten icat --transfer-mode=stream`, and the fading cursor trail.
- Scroll the history while a selection is dragged past the top or bottom edge
  of the window, so a copy can span more than one screen. The pointer is
  grabbed for the duration of the drag, and the button state comes from the
  event, so a lost release cannot leave the view scrolling on its own.
- Lengthen the default cursor trail from 220 ms to 400 ms.
- Add `Ctrl` + `Shift` + `]`/`[` to lengthen or shorten the trail duration by
  100 ms and `Ctrl` + `Shift` + `.`/`,` to lengthen or shorten how far it
  reaches, by 2 cells. Both pairs save to `$XDG_CONFIG_HOME/fat/config`, so
  the choice survives restarts and applies to new windows. The shifted and
  unshifted keysyms of each key are bound, so the shortcuts keep working on
  keyboard layouts that differ.
- Raise the trail's reach cap from a fixed 1024 px to 4096 px, so a longer
  `cursortrailcells` is not silently clamped on wide fonts.
- Build the trail's mask picture on demand, so the shortcut turns the trail
  back on in a window started with `-N` instead of only saving the value.
- Cover the trail shortcuts, the saved duration and reach, and the
  `-N` revival in `make check-x11`.

## 0.2.1

- Report which development packages are missing, and how to install them,
  instead of failing with a compiler error about a missing header.
- Find a running fcitx5 or ibus XIM server and set `XMODIFIERS` when the
  session does not export it, so Chinese and other composed input works in
  X11 and XWayland sessions that only configure the input method for Wayland
  clients.
- Respect an `XMODIFIERS` value the session already set.
- Ask the input method for its extra event requirements (`XNFilterEvents`).
- Report the caret position on every cursor move, so the input method's
  candidate window follows the text cursor instead of staying wherever the
  caret was when the window opened.

## 0.2.0

- Foot-inspired dark palette, Fontconfig font selection, frameless windows, and per-pixel background transparency.
- Main-screen scrollback with a 1,000-line default, history selection, page and wheel scrolling, and live-view restoration after input.
- `Ctrl` + `+`/`=`/`-` zoom, `Ctrl` + `0` reset, and `Ctrl` + `Shift` + `N` to open another terminal. Zoom shortcuts work with Caps Lock enabled.
- Default cursor trail duration of 220 ms.

## 0.1.0

- Initial st-based X11 terminal with static Kitty graphics, XRender image caching, and a fading cursor trail.
