# Changelog

## Unreleased

- Give the window an application icon (`_NET_WM_ICON`) and install
  `fat.desktop` with hicolor icons, so launchers and taskbars show fat
  instead of a generic terminal.
- Replace the README illustration with screenshots taken from a real
  session, including an image preview from yazi and the new icon.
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
