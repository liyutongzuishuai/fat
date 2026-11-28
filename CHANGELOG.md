# Changelog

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
