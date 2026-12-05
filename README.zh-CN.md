# fat

<img align="right" width="96" height="96" src="icons/fat-128.png" alt="fat 图标">

**带 Kitty 图片和光标拖尾的轻量终端。**

[English](README.md) · [常见问题](docs/faq.md) · [更新记录](CHANGELOG.md)

fat（*fuck al termial*）基于 [suckless st](https://st.suckless.org/)，运行于 Linux 的 X11 或 XWayland，不依赖 OpenGL、GUI 工具包或 Foot。默认采用 Foot 风格：深色 Starlight 配色、无标题栏、60% 不透明的默认背景，以及 20 pt 的 BitstromWera Nerd Font Mono；字体缺失时会回退到等宽字体。光标立即到位，拖尾默认 400 ms、向后延伸 18 列；<kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>[</kbd>/<kbd>]</kbd> 以 100 ms 为步长调整时长，<kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>,</kbd>/<kbd>.</kbd> 以 2 列为步长调整长度，两者都写入 `$XDG_CONFIG_HOME/fat/config` 永久保存。静止时不为动画刷新。

![fat 在壁纸上的半透明无边框窗口，正在运行 fastfetch](docs/screenshot.jpg)

## 安装与运行

按 [英文文档](README.md#build-and-run)安装构建依赖，再执行：

```sh
git clone https://github.com/liyutongzuishuai/fat.git
cd fat
make
tic -x -o "$HOME/.terminfo" fat.info
./fat
```

缺少开发包时，`make` 会直接列出缺哪些包以及对应的安装命令，而不是抛出一堆编译器报错。

如需装到用户目录，可用 `make PREFIX="$HOME/.local" TERMINFO="$HOME/.terminfo" install`。确保 `$HOME/.local/bin` 在 `PATH` 中。`make install` 还会把 `fat.desktop` 和 hicolor 图标装到 `share/applications`、`share/icons`，启动器和任务栏因此会显示 fat 自己的图标。

## 日常操作

| 快捷键 | 用途 |
| --- | --- |
| `Ctrl` + `+` / `=`，`Ctrl` + `-` | 放大、缩小字号；每次 0.5 pt |
| `Ctrl` + `0` | 恢复默认字号 |
| 滚轮，`Shift` + `Page Up` / `Page Down` | 回看主屏历史，最多保留 1,000 行 |
| 选中后把鼠标拖到窗口上/下边缘之外 | 边选边滚动历史，可复制超过一屏的内容 |
| `Ctrl` + `Shift` + `C` / `V` | 复制、粘贴 |
| `Shift` + `Insert` 或鼠标中键 | 粘贴主选区 |
| `Ctrl` + `Shift` + `N` | 在当前目录开新终端（Linux） |
| `Ctrl` + `Shift` + `]` / `[` | 拖尾时长加长、缩短 100 ms（永久保存） |
| `Ctrl` + `Shift` + `.` / `,` | 拖尾长度加长、缩短 2 列（永久保存） |

**输入法**：fat 通过 XIM 连接输入法。Wayland 会话常常只导出 `GTK_IM_MODULE`、`QT_IM_MODULE`，却没有导出 X11 客户端需要的 `XMODIFIERS`，因此 fat 会自己查找已注册的 XIM 服务，在会话未设置时补上 `XMODIFIERS=@im=fcitx` 或 `@im=ibus`；会话已设置的值不会被覆盖。若仍不能输入中文，请确认输入法以 X11/XIM 前端运行（fcitx5 可用 `fcitx5-remote --check -x` 检查，未通过时重新启动 `fcitx5` 通常即可）。候选窗口由输入法自己绘制。

![yazi 通过 Kitty 图形协议在 fat 内预览图片](docs/image-preview.jpg)

在 fat 内可以用 `kitten icat --transfer-mode=stream ./image.png` 查看图片。支持 PNG、RGB、RGBA 的静态直传；不支持本地文件/共享内存传输模式、图片动画或 Unicode 占位符。fat 不需要安装 `kitten` 才能运行。

用 `fat -N` 临时关闭拖尾、`fat -A 1` 关闭透明，或 `fat -f 'monospace:size=14'` 覆盖字体。构建后可修改生成的 `config.h` 并重新编译。`config.h` 中的 `cursortrailms` 和 `cursortrailcells` 只是初始值：启动时若存在 `$XDG_CONFIG_HOME/fat/config`（或 `~/.config/fat/config`），其中的同名项优先，快捷键的调整也会写回该文件。删除该行即可回到编译时的默认值；`fat -N` 只影响当前窗口，不会改动已保存的值，在该窗口按一次拖尾快捷键即可重新启用拖尾。Niri 模糊由合成器处理，见 [Niri 配置示例](docs/faq.md#how-do-i-get-background-blur-in-niri)。

`make check-x11` 运行 X11 回归测试。许可证见 [LICENSE](LICENSE)。
