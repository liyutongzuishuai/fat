# Troubleshooting

## Why is the terminal background opaque?

Only the default cell background is translucent. Text and explicit background colors, even explicit colors that match the default, stay opaque. The X server must provide a 32-bit ARGB visual and the desktop must run a compositor. Use `fat -A 1` if you prefer an opaque background.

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

`make` copies [the defaults](../config.def.h) to `config.h` if it doesn't exist. Edit that generated file, then rebuild. fat does not parse Foot's configuration. Its scrollback does not implement interactive search or line reflow on resize.
