# fat

<img align="right" width="96" height="96" src="icons/fat-128.png" alt="fat 图标">

**带 Kitty 图片和光标拖尾的轻量终端。**

[English](README.md) · [常见问题](docs/faq.md) · [更新记录](CHANGELOG.md)

fat（*fuck al termial*）基于 [suckless st](https://st.suckless.org/)，运行于 Linux 的 X11 或 XWayland，不依赖 OpenGL、GUI 工具包或 Foot。默认是 st 的原始外观：上游 st 配色（黑色背景、gray90 前景）、12 像素的 Liberation Mono、1 像素边框、窗口装饰和不透明背景；字体缺失时会回退到等宽字体。光标立即到位，拖尾默认 400 ms、向后延伸 18 列；<kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>[</kbd>/<kbd>]</kbd> 以 100 ms 为步长调整时长，<kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>,</kbd>/<kbd>.</kbd> 以 2 列为步长调整长度，两者都写入 `$XDG_CONFIG_HOME/fat/config` 永久保存。静止时不为动画刷新。

![fat 运行 fastfetch、用 kitten icat 显示图片并展示光标拖尾](docs/demo.gif)

![fat 在壁纸上的窗口，正在运行 fastfetch](docs/screenshot.jpg)

## 安装与运行

按 [英文文档](README.md#build-and-run)安装构建依赖，再执行：

```sh
git clone https://github.com/liyutongzuishuai/fat.git
cd fat
make
tic -x -o "$HOME/.terminfo" fat.info
./fat
```

缺少开发包时，`make` 会直接列出缺哪些包以及对应的安装命令，而不是抛出一堆编译器报错。`make` 同时生成 `fat` 和 `fatconf`；`fatconf` 只需要 Fontconfig，X11 相关依赖只供 fat 使用。

如需装到用户目录，可用 `make PREFIX="$HOME/.local" TERMINFO="$HOME/.terminfo" install`。确保 `$HOME/.local/bin` 在 `PATH` 中。`make install` 还会把 `fatconf` 装进同一个 bin 目录，并安装手册页、`fat.desktop` 和 hicolor 图标到 `share/man`、`share/applications`、`share/icons`，启动器和任务栏因此会显示 fat 自己的图标。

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

## 定制

临时覆盖当前窗口的设置：

```sh
fat -f 'monospace:size=14'   # 覆盖字体
fat -A 1                    # 不透明背景
fat -N                      # 当前窗口关闭拖尾
```

长期设置用 `fatconf`：

```sh
fatconf
```

`fatconf` 编辑 `$XDG_CONFIG_HOME/fat/config`（或 `~/.config/fat/config`），文件是 `key=value` 列表，键名沿用 kitty 和 foot 的写法：

| 键 | 值 |
| --- | --- |
| `font` | Fontconfig 模式，如 `Liberation Mono:pixelsize=12` |
| `foreground`、`background` | 默认文字色、单元格背景色 |
| `cursor`、`cursor_text_color` | 光标颜色 |
| `color0`..`color15` | 16 个 ANSI 颜色；也接受 foot 的 `regular0`..`regular7`、`bright0`..`bright7` |
| `background_opacity`（或 `alpha`） | `0.0` 到 `1.0` |
| `cursor_shape` | `block`、`beam`、`underline` 或 `0`..`7` |
| `decorations` | `1`/`on` 显示窗口标题栏，`0`/`off` 隐藏；也识别 kitty 的 `hide_window_decorations` |
| `cursortrailms`、`cursortrailcells` | 拖尾时长和长度 |

未出现在文件里的键沿用 `config.h` 中编译进去的值。fat 在启动时读取该文件，保存后需要新开窗口；拖尾快捷键会立即改写对应两项。`fat -f` 和 `-A` 只覆盖当前窗口。

`fatconf` 的每一行都可以直接点击，也可以用键盘：点字体行（或按 <kbd>f</kbd>）从 Fontconfig 选字体，点标题栏行（或按 <kbd>d</kbd>）开关窗口标题栏，点主题行（或按 <kbd>t</kbd>）挑内置 st 主题或 kitty/foot 主题目录、`./themes` 里的主题，点按钮执行对应动作，滚轮可以翻列表。按 <kbd>k</kbd> 导入整份 kitty 配置（`~/.config/kitty/kitty.conf`），按 <kbd>o</kbd> 导入整份 foot 配置（`~/.config/foot/foot.ini`），按 <kbd>c</kbd> 逐级降低透明度（1.0 到 0.5），按 <kbd>C</kbd> 逐级升高，按 <kbd>s</kbd> 保存。界面会跟随语言环境显示中文或英文，也可以用 `FATCONF_LANG=zh` 或 `en` 强制选择。要把设置带到没有设置文件的机器上，可以导出二进制：

```sh
fatconf export [FATBIN] OUT
```

fat 会读取追加在 `OUT` 末尾的设置；本机存在设置文件时仍以设置文件为准。

编译默认值在 [config.def.h](config.def.h)：首次 `make` 会复制为 `config.h`，修改后重新编译即可改掉内置外观。拖尾由 `cursortrailms`（时长）、`cursortrailcells`（长度，单位列）和 `cursortrailopacity` 控制；图片缓存默认上限 32 MiB。`fat -N` 只影响当前窗口，不会改动已保存的值，在该窗口按一次拖尾快捷键即可重新启用拖尾。Niri 模糊由合成器处理，见 [Niri 配置示例](docs/faq.md#how-do-i-get-background-blur-in-niri)。

`make check-x11` 运行 X11 回归测试。许可证见 [LICENSE](LICENSE)。
