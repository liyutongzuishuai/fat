# Troubleshooting

## Why is the terminal background opaque?

The default is the original st theme, which uses an opaque background. To make it translucent, set `background_opacity` (or foot's `alpha`) in the settings file, or pass `fat -A 0.9` for one window. Only the default cell background is translucent. Text and explicit background colors, even explicit colors that match the default, stay opaque. The X server must provide a 32-bit ARGB visual and the desktop must run a compositor.

## How do I get background blur in Niri?

Blur is a compositor effect. With XWayland on Niri, add a window rule that matches fat's app ID:

```kdl
window-rule {
    match app-id="fat"
    background-effect {
        blur true
    }
}
```

If you already have a rule matching `foot`, you can run `fat -c foot` to reuse it without editing that rule. This changes the X11 window class, not `TERM`.

## What if a remote host does not recognize `fat-256color`?

Once the terminfo entry is installed locally, copy it to the host:

```sh
infocmp -x fat-256color | ssh host 'tic -x -o "$HOME/.terminfo" -'
```

If the host already has `st-256color`, `FAT_TERM=st-256color fat` is an alternative. It changes the advertised terminal entry, not the renderer.

## Why does my image client not display anything?

Select Kitty direct streaming in the client. For `kitten icat`, use `--transfer-mode=stream`. fat rejects file and shared-memory transfers and does not support Sixel or the full Kitty graphics protocol. Scrollback shows the text history; return to the live screen to see inline images.

## Why does my input method not work?

fat speaks XIM. Under a Wayland session, applications that only target native
Wayland clients often leave `XMODIFIERS` unset, which makes XIM clients fall
back to plain keyboard input. fat compensates by looking for a registered XIM
server and exporting the matching `@im=` name itself; it never overrides a
value the session already set.

If composed input still fails, verify that the input method actually runs its
X11/XIM frontend:

```sh
fcitx5-remote --check -x; echo $?    # 0 means an X11-capable fcitx5 is running
```

Restarting `fcitx5` from the session normally restores it. For ibus, make sure
`ibus-daemon` runs with `--xim` and that the engine is installed and selected
(`ibus list-engine`, `ibus engine`).

## Where is the configuration?

Compiled defaults live in [the defaults](../config.def.h): `make` copies them to `config.h` if it doesn't exist, and editing that generated file and rebuilding changes the built-in look for good.

Runtime settings live in `$XDG_CONFIG_HOME/fat/config` (or `~/.config/fat/config`). The file holds `key=value` lines spelled the way kitty and foot spell them: `font`, `foreground`, `background`, `cursor`, `cursor_text_color`, `color0`..`color15` (or foot's `regular0`..`regular7` and `bright0`..`bright7`), `background_opacity` (or `alpha`), `cursor_shape`, `cursortrailms`, and `cursortrailcells`. A key that is absent keeps the value compiled into `config.h`. Run `fatconf` to edit the file: it picks a font from Fontconfig, picks a theme from the built-in st theme, the kitty and foot theme directories, or `./themes`, and imports a whole `~/.config/kitty/kitty.conf` with <kbd>k</kbd> or a whole `~/.config/foot/foot.ini` with <kbd>o</kbd>. `fatconf` also saves the file. fat reads it when it starts, so open a new window after saving; a running window does not reload it, and the trail shortcuts are the only change that applies live.

`fatconf export [FATBIN] OUT` copies the fat binary and appends the settings to it. fat uses that embedded copy when no settings file exists, but a settings file on the machine still wins. Its scrollback does not implement interactive search or line reflow on resize.
