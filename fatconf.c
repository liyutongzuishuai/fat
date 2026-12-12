/* See LICENSE file for license and copyright details. */

/*
 * fatconf - edit fat's settings and export a binary that carries them.
 *
 * Without arguments this is a small terminal interface: pick a font from
 * Fontconfig, pick a theme, import a whole kitty or foot configuration, and
 * save. The same operations are available as subcommands, so a script or a
 * test can drive them without a terminal.
 *
 * fatconf links Fontconfig but never X11, so it runs without a display.
 */
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

#include "fatconf.h"
#include "theme.h"

#define FONTSMAX 4096
#define KEYWAIT 40           /* ms to wait for the rest of an escape sequence */
#define OPACITYSTEP 0.1
#define OPACITYMIN 0.5
#define MIN(a, b)	((a) < (b) ? (a) : (b))
#define MAX(a, b)	((a) > (b) ? (a) : (b))

/* The settings the interface shows, in display order. */
static const struct {
	const char *key;
	const char *name;
} fields[] = {
	{"font", "font"},
	{"foreground", "foreground"},
	{"background", "background"},
	{"cursor", "cursor"},
	{"cursor_text_color", "cursor text"},
	{"background_opacity", "opacity"},
	{"cursor_shape", "cursor shape"},
	{"cursortrailms", "trail ms"},
	{"cursortrailcells", "trail cells"},
};

static FatConf conf;
static char theme[PATH_MAX];         /* the theme file in effect, or "" */
static char imported[PATH_MAX];      /* the configuration last imported */
static char status[512];
static int zh;                  /* the interface speaks Chinese */

/* ---- operations -------------------------------------------------------- */

static void
saveconf(void)
{
	if (fatconfsave(&conf) < 0)
		snprintf(status, sizeof status, "%s: %s", zh ? "保存失败" : "could not save",
		         strerror(errno));
	else
		snprintf(status, sizeof status, "%s %s", zh ? "已保存" : "saved", conf.path);
}

static int
loadtheme(const char *path, const char *name)
{
	char err[512];

	if (theme_import(path, &conf, err, sizeof err) < 0) {
		snprintf(status, sizeof status, "%s", err);
		return -1;
	}
	snprintf(theme, sizeof theme, "%s", path);
	fatconfsave(&conf);
	snprintf(status, sizeof status, "%s %s", zh ? "已应用主题" : "theme", name ? name : path);
	return 0;
}

static int
resettheme(void)
{
	theme_reset(&conf);
	theme[0] = '\0';
	fatconfsave(&conf);
	snprintf(status, sizeof status, "%s", zh ? "已恢复内置 st 主题" : "reset to the st theme");
	return 0;
}

static void
configpath(int kitty, char *path, size_t len)
{
	path[0] = '\0';
	if (kitty)
		theme_dirs(path, len, NULL, 0);
	else
		theme_dirs(NULL, 0, path, len);
}

static int
importconfig(int kitty)
{
	char path[PATH_MAX], err[512];

	configpath(kitty, path, sizeof path);
	if (!*path || theme_import(path, &conf, err, sizeof err) < 0) {
		snprintf(status, sizeof status, "%s",
		         *path ? err : "no configuration file found");
		return -1;
	}
	theme[0] = '\0';
	snprintf(imported, sizeof imported, "%s", path);
	fatconfsave(&conf);
	snprintf(status, sizeof status, "%s %s", zh ? "已导入" : "imported", path);
	return 0;
}

static void
setfont(const char *family, double size)
{
	char pattern[512];

	font_pattern(pattern, sizeof pattern, family, size);
	fatconfset(&conf, "font", pattern);
	theme[0] = '\0';
	saveconf();
	snprintf(status, sizeof status, "font %s, %s", pattern, conf.path);
}

static double
fontsize(void)
{
	char font[512], family[256];
	double size = 12.;

	if (fatconfget(&conf, "font", font, sizeof font))
		font_split(font, family, sizeof family, &size);
	return size;
}

static double
opacity(void)
{
	char value[64];

	if (fatconfget(&conf, "background_opacity", value, sizeof value) ||
	    fatconfget(&conf, "alpha", value, sizeof value))
		return strtod(value, NULL);
	return 1.;
}

/* Step through 1.0, 0.9 ... 0.5 and around again, never sticking at an end. */
static void
cycleopacity(int up)
{
	char value[32];
	double a = opacity() + (up ? OPACITYSTEP : -OPACITYSTEP);

	if (a > 1.0001)
		a = OPACITYMIN;
	else if (a < OPACITYMIN - 0.0001)
		a = 1.0;
	a = (double)((int)(a * 10. + 0.5)) / 10.;
	snprintf(value, sizeof value, "%.1f", a);
	fatconfset(&conf, "background_opacity", value);
	fatconfsave(&conf);
	snprintf(status, sizeof status, "%s %.1f", zh ? "透明度" : "opacity", a);
}

static const char *
fatbin(void)
{
	const char *env = getenv("FAT_BIN");

	if (env && *env)
		return env;
	if (access("./fat", X_OK) == 0)
		return "./fat";
	return "fat";
}

static int
exportbinary(const char *out)
{
	char err[512];

	if (fatconfembedwrite(fatbin(), out, &conf, err, sizeof err) < 0) {
		snprintf(status, sizeof status, "%s", err);
		return -1;
	}
	snprintf(status, sizeof status, "wrote %s", out);
	return 0;
}

/* ---- subcommands ------------------------------------------------------- */

static int
usage(FILE *fp)
{
	fputs("usage: fatconf\n"
	      "       fatconf show\n"
	      "       fatconf theme list\n"
	      "       fatconf theme set NAME|st\n"
	      "       fatconf theme save NAME\n"
	      "       fatconf import kitty [PATH]\n"
	      "       fatconf import foot [PATH]\n"
	      "       fatconf font list [FILTER]\n"
	      "       fatconf font set FAMILY [SIZE]\n"
	      "       fatconf export [FATBIN] OUT\n"
	      "       fatconf -h | --help\n"
	      "       fatconf -v | --version\n", fp);
	fflush(fp);
	return fp == stdout ? 0 : 1;
}

static int
subcmd(int argc, char *argv[])
{
	static ThemeEntry list[THEMEMAX];
	char path[PATH_MAX], err[512], **families;
	const char *filter;
	int i, n, ret = 1;

	if (!strcmp(argv[0], "show")) {
		if (!conf.len)
			printf("# %s is empty; the compiled-in st defaults apply\n",
			       conf.path);
		fwrite(conf.buf, 1, conf.len, stdout);
		return 0;
	}

	if (!strcmp(argv[0], "theme") && argc >= 2) {
		if (!strcmp(argv[1], "list")) {
			for (i = 0, n = theme_list(list, THEMEMAX); i < n; i++)
				printf("%s\t%s\n", list[i].name, list[i].path);
			return 0;
		}
		if (!strcmp(argv[1], "set") && argc >= 3) {
			if (!strcmp(argv[2], "st")) {
				resettheme();
				ret = 0;
			} else {
				for (i = 0, n = theme_list(list, THEMEMAX); i < n; i++)
					if (!strcmp(list[i].name, argv[2])) {
						ret = loadtheme(list[i].path, list[i].name) ? 1 : 0;
						break;
					}
				if (i == n) {
					snprintf(status, sizeof status, "no theme named %s",
					         argv[2]);
					ret = 1;
				}
			}
			puts(status);
			return ret;
		}
		if (!strcmp(argv[1], "save") && argc >= 3) {
			if ((size_t)snprintf(path, sizeof path, "%s/themes/%s.conf",
			                     conf.dir, argv[2]) >= sizeof path) {
				fputs("fatconf: theme name is too long\n", stderr);
				return 1;
			}
			if (theme_save(&conf, path, err, sizeof err) < 0) {
				fprintf(stderr, "fatconf: %s\n", err);
				return 1;
			}
			printf("saved %s\n", path);
			return 0;
		}
	}

	if (!strcmp(argv[0], "import") && argc >= 2 &&
	    (!strcmp(argv[1], "kitty") || !strcmp(argv[1], "foot"))) {
		if (argc >= 3) {
			if (theme_import(argv[2], &conf, err, sizeof err) < 0) {
				fprintf(stderr, "fatconf: %s\n", err);
				return 1;
			}
			saveconf();
			printf("imported %s, %s\n", argv[2], conf.path);
			return 0;
		}
		ret = importconfig(!strcmp(argv[1], "kitty"));
		if (ret)
			fprintf(stderr, "fatconf: %s\n", status);
		else
			puts(status);
		return ret ? 1 : 0;
	}

	if (!strcmp(argv[0], "font") && argc >= 2) {
		if (!strcmp(argv[1], "list")) {
			filter = argc >= 3 ? argv[2] : "";
			if (!(families = calloc(FONTSMAX, sizeof *families)))
				return 1;
			for (i = 0, n = font_list(families, FONTSMAX); i < n; i++) {
				if (strcasestr(families[i], filter))
					puts(families[i]);
				free(families[i]);
			}
			free(families);
			return 0;
		}
		if (!strcmp(argv[1], "set") && argc >= 3) {
			setfont(argv[2], argc >= 4 ? strtod(argv[3], NULL) : fontsize());
			puts(status);
			return 0;
		}
	}

	if (!strcmp(argv[0], "export")) {
		if ((size_t)snprintf(path, sizeof path, "%s",
		                     argc >= 3 ? argv[2] : "./fat-configured") >= sizeof path)
			return 1;
		ret = exportbinary(path);
		if (ret)
			fprintf(stderr, "fatconf: %s\n", status);
		else
			puts(status);
		return ret ? 1 : 0;
	}

	fprintf(stderr, "fatconf: unknown command %s\n", argv[0]);
	return 1;
}

static struct termios saved;

static void
restore(void)
{
	fputs("\033[0m\033[?25h\033[?1000l\033[?1006l\033[?1049l", stdout);
	fflush(stdout);
	tcsetattr(0, TCSAFLUSH, &saved);
}

/* ---- the interface ----------------------------------------------------- */

/*
 * The frame is redrawn from scratch on every event: each row is cleared while
 * it is written, so an old value cannot survive a change, and each line is cut
 * to the window width, so a narrow window cannot wrap and break the layout.
 *
 * Mouse clicks arrive as SGR sequences (the terminal is asked for them while
 * the interface runs). While a frame is drawn, each clickable element records
 * the row and column range it took, and a click looks itself up in that list,
 * so a click always means what the screen showed when it was made. The keys
 * drive the same elements.
 */

enum {
	A_NONE,
	A_FONT,
	A_THEME,
	A_KITTY,
	A_FOOT,
	A_OPACITY,
	A_CURSOR,
	A_TRAILMS,
	A_TRAILCELLS,
	A_SAVE,
	A_EXPORT,
	A_RESET,
	A_QUIT,
	A_BACK,
	A_ITEM,
	A_COLORS,
	A_DECORATIONS,
};

static const char *const label[][2] = {
	[A_FONT] = {"Font", "字体"},
	[A_THEME] = {"Theme", "主题"},
	[A_KITTY] = {"Import kitty", "导入 kitty"},
	[A_FOOT] = {"Import foot", "导入 foot"},
	[A_OPACITY] = {"Opacity", "透明度"},
	[A_CURSOR] = {"Cursor", "光标形状"},
	[A_TRAILMS] = {"Trail duration", "拖尾时长"},
	[A_TRAILCELLS] = {"Trail reach", "拖尾长度"},
	[A_SAVE] = {"Save", "保存"},
	[A_EXPORT] = {"Export binary", "导出二进制"},
	[A_RESET] = {"Reset to st", "恢复 st"},
	[A_QUIT] = {"Quit", "退出"},
	[A_BACK] = {"Back", "返回"},
	[A_COLORS] = {"Colours", "配色"},
	[A_DECORATIONS] = {"Title bar", "标题栏"},
};

typedef struct {
	int row, col, width;
	int action, arg;
} Hit;

#define LEN(a)		(sizeof(a) / sizeof(a)[0])
#define HITSMAX 640
#define KEYSMAX 64
#define WHEELUP 64
#define WHEELDOWN 65

static struct {
	Hit hit[HITSMAX];
	int nhit;
	int rows, cols;
} scr;

static int zh;

static void
langinit(void)
{
	const char *env = getenv("FATCONF_LANG"), *loc;

	if (env && *env) {
		zh = !strncmp(env, "zh", 2);
		return;
	}
	loc = setlocale(LC_CTYPE, "");
	if (!loc || !*loc)
		loc = getenv("LC_ALL") ? getenv("LC_ALL") :
		      getenv("LC_CTYPE") ? getenv("LC_CTYPE") : getenv("LANG");
	zh = loc && !strncmp(loc, "zh", 2);
}

static const char *
t(int key)
{
	return zh ? label[key][1] : label[key][0];
}

/* Cells a UTF-8 string takes, so a wide character still fits the frame. */
static int
cells(const char *s, int max)
{
	mbstate_t st = {0};
	wchar_t wc;
	size_t n;
	int w = 0, cw;

	while (*s && w < max) {
		n = mbrtowc(&wc, s, strlen(s), &st);
		if (n == (size_t)-1 || n == (size_t)-2 || !n) {
			st = (mbstate_t){0};
			s++;
			w++;
			continue;
		}
		cw = wcwidth(wc);
		if (cw < 0)
			cw = 1;
		if (w + cw > max)
			break;
		w += cw;
		s += n;
	}
	return w;
}

static void
cut(char *dst, size_t dlen, const char *s, int max)
{
	mbstate_t st = {0};
	wchar_t wc;
	size_t n, used = 0;
	int w = 0, cw;

	while (*s && w < max) {
		n = mbrtowc(&wc, s, strlen(s), &st);
		if (n == (size_t)-1 || n == (size_t)-2 || !n) {
			st = (mbstate_t){0};
			n = 1;
			cw = 1;
		} else {
			cw = wcwidth(wc);
			if (cw < 0)
				cw = 1;
		}
		if (w + cw > max || used + n >= dlen)
			break;
		memcpy(dst + used, s, n);
		used += n;
		w += cw;
		s += n;
	}
	dst[used] = '\0';
}

static void
put(int row, int col, const char *fmt, ...)
{
	char line[4096], clipped[4096];
	va_list ap;

	if (row < 1 || row > scr.rows || col < 1 || col > scr.cols)
		return;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	cut(clipped, sizeof clipped, line, scr.cols - col + 1);
	if (col == 1)
		printf("\033[%d;1H\033[K%s", row, clipped);
	else
		printf("\033[%d;%dH%s", row, col, clipped);
}

static void
hit(int row, int col, int width, int action, int arg)
{
	if (scr.nhit < HITSMAX)
		scr.hit[scr.nhit++] = (Hit){row, col, width, action, arg};
}

static int
buttonwidth(int key)
{
	char text[192];

	snprintf(text, sizeof text, "[%s]", t(key));
	return cells(text, scr.cols);
}

static int
barwidth(const int *keys, int n)
{
	int i, width = 0;

	for (i = 0; i < n; i++)
		width += buttonwidth(keys[i]) + 1;
	return width;
}

/*
 * One row of buttons. The caller chooses the row, so that a bar too wide for
 * the window can be split into halves that read top to bottom instead of one
 * button being pushed onto a line of its own.
 */
static void
buttonbar(int row, const int *keys, int n)
{
	char text[192];
	int i, w, col = 2;

	for (i = 0; i < n; i++) {
		snprintf(text, sizeof text, "[%s]", t(keys[i]));
		w = cells(text, scr.cols);
		if (col + w > scr.cols) {
			row++;
			col = 2;
		}
		put(row, col, "%s", text);
		hit(row, col, w, keys[i], 0);
		col += w + 1;
	}
}

/* A settings row; the whole label acts when clicked. */
static void
actionrow(int row, int key, const char *value, int action)
{
	char line[1024];
	int w;

	snprintf(line, sizeof line, "  %s:  %s", t(key), value);
	w = cells(line, scr.cols);
	put(row, 1, "%s", line);
	hit(row, 1, MAX(w, 12), action, 0);
}

static const char *
valueof(const char *key, char *out, size_t len, const char *fallback)
{
	return fatconfget(&conf, key, out, len) ? out : fallback;
}

static double
opacityval(void)
{
	char value[64];

	return fatconfget(&conf, "background_opacity", value, sizeof value)
	       ? strtod(value, NULL) : 1.0;
}

static void
preview(int row)
{
	static const char *kitty[16] = {
		"color0", "color1", "color2", "color3", "color4", "color5",
		"color6", "color7", "color8", "color9", "color10", "color11",
		"color12", "color13", "color14", "color15",
	};
	static const char *foot[16] = {
		"regular0", "regular1", "regular2", "regular3", "regular4",
		"regular5", "regular6", "regular7", "bright0", "bright1",
		"bright2", "bright3", "bright4", "bright5", "bright6", "bright7",
	};
	static const char *st[16] = {
		"black", "red3", "green3", "yellow3", "blue2", "magenta3", "cyan3",
		"gray90", "gray50", "red", "green", "yellow", "#5c5cff", "magenta",
		"cyan", "white",
	};
	unsigned char rgb[3];
	char value[64];
	const char *name;
	int i;

	put(row, 1, "  %s: ", t(A_COLORS));
	for (i = 0; i < 16; i++) {
		name = fatconfget(&conf, kitty[i], value, sizeof value) ? value :
		       fatconfget(&conf, foot[i], value, sizeof value) ? value : st[i];
		if (theme_color(name, rgb) == 0)
			printf("\033[48;2;%d;%d;%dm  ", rgb[0], rgb[1], rgb[2]);
	}
	printf("\033[0m");
}

static void
screensize(int *rows, int *cols)
{
	struct winsize ws;

	*rows = 24;
	*cols = 80;
	if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row && ws.ws_col) {
		*rows = ws.ws_row;
		*cols = ws.ws_col;
	}
}

static void
frame(void)
{
	screensize(&scr.rows, &scr.cols);
	scr.nhit = 0;
	printf("\033[2J");
}

static int
clickat(int row, int col)
{
	int i;

	for (i = scr.nhit - 1; i >= 0; i--)
		if (scr.hit[i].row == row && col >= scr.hit[i].col &&
		    col < scr.hit[i].col + scr.hit[i].width)
			return i;
	return -1;
}

static int
keymove(const char *keys, int *page)
{
	*page = 0;
	if (!strcmp(keys, "\033[A") || !strcmp(keys, "\033OA") || !strcmp(keys, "k"))
		return -1;
	if (!strcmp(keys, "\033[B") || !strcmp(keys, "\033OB") || !strcmp(keys, "j"))
		return 1;
	if (!strcmp(keys, "\033[5~"))
		*page = -1;
	else if (!strcmp(keys, "\033[6~"))
		*page = 1;
	return 0;
}

static const char *
keyname(char *out, size_t len, int key)
{
	snprintf(out, len, "%s", t(key));
	return out;
}

/* Read one key or one escape sequence; a lone Escape is not waited on long. */
static int
readkey(char *buf, size_t len)
{
	struct timespec ts = {0, 40 * 1000 * 1000};
	fd_set fds;
	size_t n;

	if (read(0, buf, 1) != 1)
		return -1;
	buf[1] = '\0';
	for (n = 1; buf[0] == '\033' && n + 1 < len; n++) {
		FD_ZERO(&fds);
		FD_SET(0, &fds);
		if (pselect(1, &fds, NULL, NULL, &ts, NULL) <= 0)
			break;
		if (read(0, buf + n, 1) != 1)
			break;
		buf[n + 1] = '\0';
		/* The final byte of a key or an SGR mouse report is a letter. */
		if (isalpha((unsigned char)buf[n]) || buf[n] == '~')
			break;
	}
	return (int)n;
}

/*
 * Decode "\033[<b;x;yM" or the release form ending in "m". kind is 0 for a
 * left click, 1 for the wheel up and 2 for the wheel down; anything else
 * leaves kind at -1. Returns 1 when the sequence was a mouse report.
 */
static int
mouseread(const char *seq, int *row, int *col, int *kind)
{
	int button, x, y;
	char final;

	*kind = -1;
	if (sscanf(seq, "\033[<%d;%d;%d%c", &button, &x, &y, &final) != 4)
		return 0;
	*row = y;
	*col = x;
	if (final == 'm')
		return 1; /* a release; the press already did the work */
	if (button & 64) {
		*kind = (button & ~64) == 0 ? 1 : 2;
		return 1;
	}
	if ((button & 3) == 0)
		*kind = 0;
	else
		*kind = -1;
	return 1;
}

/* Ask for a path on the status line; 0 when accepted, -1 when cancelled. */
static int
prompt(const char *what, char *out, size_t len)
{
	char keys[KEYSMAX], line[1024];
	size_t n = strlen(out), rows = scr.rows;

	for (;;) {
		screensize(&scr.rows, &scr.cols);
		snprintf(line, sizeof line, "  %s: %s_", what, out);
		put(scr.rows - 1, 1, "%s", line);
		put(scr.rows, 1, "  %s", zh ? "回车确认，Esc 取消" : "Enter accepts, Esc cancels");
		fflush(stdout);
		(void)rows;
		if (readkey(keys, sizeof keys) < 0)
			return -1;
		if (keys[0] == '\033' && keys[1] == '\0')
			return -1;
		if (!strcmp(keys, "\r"))
			return out[0] ? 0 : -1;
		if (keys[0] == 127 || keys[0] == 8) {
			if (n)
				out[--n] = '\0';
		} else if (keys[0] >= 32 && keys[0] < 127 && n + 1 < len) {
			out[n++] = keys[0];
			out[n] = '\0';
		}
	}
}

static const char *
onoff(int on)
{
	return on ? (zh ? "开启" : "on") : (zh ? "关闭" : "off");
}

/* A click here means the other state, without needing the compiled default. */
static void
toggledecorations(void)
{
	char value[64];
	int on = 1;

	if (fatconfget(&conf, "decorations", value, sizeof value))
		on = value[0] != '0';
	on = !on;
	fatconfset(&conf, "decorations", on ? "1" : "0");
	fatconfsave(&conf);
	snprintf(status, sizeof status, "%s: %s", t(A_DECORATIONS), onoff(on));
}

/* The settings rows, top to bottom; each one opens or steps its value. */
static void
settingsrows(int first, int last)
{
	char value[512], number[64];
	int row = first;

	actionrow(row++, A_FONT,
	          valueof("font", value, sizeof value, zh ? "st 默认字体" : "st default"), A_FONT);
	actionrow(row++, A_THEME, theme[0] ? theme : (zh ? "st（内置）" : "st (built-in)"),
	          A_THEME);
	snprintf(number, sizeof number, "%.1f", opacityval());
	actionrow(row++, A_OPACITY, number, A_OPACITY);
	actionrow(row++, A_CURSOR, valueof("cursor_shape", value, sizeof value, "block"),
	          A_CURSOR);
	actionrow(row++, A_DECORATIONS,
	          onoff(valueof("decorations", value, sizeof value, "1")[0] != '0'),
	          A_DECORATIONS);
	actionrow(row++, A_TRAILMS, valueof("cursortrailms", value, sizeof value, "400"),
	          A_TRAILMS);
	if (row + 1 <= last)
		actionrow(row++, A_TRAILCELLS,
		          valueof("cursortrailcells", value, sizeof value, "18"), A_TRAILCELLS);
}

static void
drawmain(void)
{
	char line[1024];
	int rows, settings = 7;

	frame();
	rows = scr.rows;

	put(1, 1, "\033[1m fatconf " VERSION "\033[0m  —  %s", zh ? "fat 配置" : "fat configuration");
	if (status[0])
		put(2, 1, "  %s", status);
	else
		put(2, 1, "  %s", zh ? "点击任意一行即可修改，也可以用方向键和回车。"
		                     : "Click any line, or use the arrow keys and Enter.");

	settingsrows(4, rows - 6);

	/* The colour preview only appears when it does not crowd the buttons. */
	if (4 + settings + 1 < rows - 5)
		preview(4 + settings + 1);

	{
		static const int bar[] = {
			A_FONT, A_THEME, A_KITTY, A_FOOT,
			A_SAVE, A_EXPORT, A_RESET, A_QUIT,
		};
		int half = (int)LEN(bar) / 2;

		if (barwidth(bar, (int)LEN(bar)) <= scr.cols - 2) {
			buttonbar(rows - 4, bar, (int)LEN(bar));
		} else {
			buttonbar(rows - 5, bar, half);
			buttonbar(rows - 4, bar + half, (int)LEN(bar) - half);
		}
	}

	snprintf(line, sizeof line, "  %s",
	         zh ? "k 导入kitty  o 导入foot  f 字体  t 主题  c 透明度  d 标题栏  s 保存  e 导出  r 恢复st  q 退出"
	            : "k kitty  o foot  f font  t theme  c opacity  d title bar  s save  e export  r st  q quit");
	put(rows - 3, 1, "%s", line);
	put(rows - 2, 1, "  %s", conf.path);
	put(rows - 1, 1, "  %s", imported[0] ? imported : "");
	put(rows, 1, "");
	fflush(stdout);
}

static int
listview(int titlekey, char **names, char **paths, int n, int current, int *scroll)
{
	char keys[KEYSMAX], line[1024];
	int sel = current, top = *scroll, step, page, rows, i, w;
	int index, row, r, c, kind;

	if (n <= 0) {
		snprintf(status, sizeof status, "%s", zh ? "没有可选项" : "nothing to choose from");
		return -1;
	}
	for (;;) {
		frame();
		rows = scr.rows;
		put(1, 1, "\033[1m %s\033[0m — %s", t(titlekey),
		    zh ? "回车或点击应用，Esc 返回" : "Enter or click applies, Esc returns");
		if (top > sel)
			top = sel;
		if (sel - top > rows - 6)
			top = sel - (rows - 6);
		if (top < 0)
			top = 0;
		for (i = top; i < n && i - top < rows - 6; i++) {
			row = 3 + (i - top);
			snprintf(line, sizeof line, "%s %s%s%s", i == sel ? ">" : " ",
			         names[i], paths && paths[i] && *paths[i] ? "  " : "",
			         paths && paths[i] ? paths[i] : "");
			w = cells(line, scr.cols);
			put(row, 1, "%s", line);
			hit(row, 1, MAX(w, 10), A_ITEM, i);
		}
		put(rows - 2, 1, "  %d/%d", sel + 1, n);
		{
			static const int back[] = {A_BACK};
			buttonbar(rows - 1, back, 1);
		}
		put(rows, 1, "");
		fflush(stdout);

		if (readkey(keys, sizeof keys) < 0)
			return -1;
		if (mouseread(keys, &r, &c, &kind)) {
			if (kind == 1) {
				sel = MAX(0, sel - 3);
				continue;
			}
			if (kind == 2) {
				sel = MIN(n - 1, sel + 3);
				continue;
			}
			if (kind != 0)
				continue;
			index = clickat(r, c);
			if (index < 0)
				continue;
			if (scr.hit[index].action == A_BACK)
				return -1;
			if (scr.hit[index].action == A_ITEM)
				return scr.hit[index].arg;
			continue;
		}
		if (keys[0] == '\033' && keys[1] == '\0')
			return -1;
		if (!strcmp(keys, "\r"))
			return sel;
		step = keymove(keys, &page);
		if (page)
			step = page * (rows - 6);
		sel = MAX(0, MIN(n - 1, sel + step));
		*scroll = top;
	}
}
static int
cycletrail(int cells_key)
{
	const char *key = cells_key ? "cursortrailcells" : "cursortrailms";
	char value[32];
	int v;

	v = atoi(valueof(key, value, sizeof value, cells_key ? "18" : "400"));
	if (cells_key)
		v = v >= 128 ? 2 : v + 2;
	else
		v = v >= 5000 ? 100 : v + 100;
	snprintf(value, sizeof value, "%d", v);
	fatconfset(&conf, key, value);
	saveconf();
	snprintf(status, sizeof status, "%s: %d", t(cells_key ? A_TRAILCELLS : A_TRAILMS), v);
	return 0;
}

static void
cyclecursor(void)
{
	static const char *shapes[] = {"block", "beam", "underline"};
	char value[64], next[16];
	int i;

	snprintf(value, sizeof value, "%s",
	         valueof("cursor_shape", value, sizeof value, "block"));
	if (!strcmp(value, "bar"))
		snprintf(value, sizeof value, "beam");
	for (i = 0; i < 3 && strcmp(value, shapes[i]); i++)
		;
	snprintf(next, sizeof next, "%s", shapes[(i + 1) % 3]);
	fatconfset(&conf, "cursor_shape", next);
	saveconf();
	snprintf(status, sizeof status, "%s: %s", t(A_CURSOR), next);
}

static void
pickfont(void)
{
	char **families;
	int i, n, sel, scroll = 0;

	if (!(families = calloc(FONTSMAX, sizeof *families)))
		return;
	n = font_list(families, FONTSMAX);
	sel = listview(A_FONT, families, NULL, n, 0, &scroll);
	if (sel >= 0)
		setfont(families[sel], fontsize());
	for (i = 0; i < n; i++)
		free(families[i]);
	free(families);
}

static void
picktheme(void)
{
	static ThemeEntry list[THEMEMAX];
	static char *names[THEMEMAX], *paths[THEMEMAX];
	int i, n, sel, scroll = 0;

	n = theme_list(list, THEMEMAX);
	for (i = 0; i < n; i++) {
		names[i] = list[i].name;
		paths[i] = list[i].path;
	}
	sel = 0;
	for (i = 0; i < n; i++)
		if (theme[0] && !strcmp(list[i].path, theme))
			sel = i;
	sel = listview(A_THEME, names, paths, n, sel, &scroll);
	if (sel < 0)
		return;
	if (list[sel].builtin)
		resettheme();
	else
		loadtheme(list[sel].path, list[sel].name);
}

/* Run one action; returns 1 when the interface should close. */
static int
runaction(int action)
{
	char out[PATH_MAX];

	switch (action) {
	case A_FONT:
		pickfont();
		return 0;
	case A_THEME:
		picktheme();
		return 0;
	case A_KITTY:
		importconfig(1);
		return 0;
	case A_FOOT:
		importconfig(0);
		return 0;
	case A_OPACITY:
		cycleopacity(0);
		return 0;
	case A_DECORATIONS:
		toggledecorations();
		return 0;
	case A_CURSOR:
		cyclecursor();
		return 0;
	case A_TRAILMS:
		return cycletrail(0);
	case A_TRAILCELLS:
		return cycletrail(1);
	case A_SAVE:
		saveconf();
		return 0;
	case A_RESET:
		resettheme();
		return 0;
	case A_EXPORT:
		snprintf(out, sizeof out, "./fat-configured");
		if (prompt(zh ? "导出到" : "export to", out, sizeof out) == 0)
			exportbinary(out);
		return 0;
	case A_QUIT:
		return 1;
	}
	return 0;
}

static void
rawmode(void)
{
	struct termios term;

	if (tcgetattr(0, &saved) < 0)
		return;
	atexit(restore);
	term = saved;
	term.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	term.c_oflag &= ~OPOST;
	term.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	term.c_cflag |= CS8;
	term.c_cc[VMIN] = 1;
	term.c_cc[VTIME] = 0;
	tcsetattr(0, TCSAFLUSH, &term);
	fputs("\033[?1049h\033[?25l\033[?1000h\033[?1006h", stdout);
	fflush(stdout);
}

static int
interface(void)
{
	char keys[KEYSMAX];
	int index, r, c, kind;

	rawmode();
	for (;;) {
		drawmain();
		if (readkey(keys, sizeof keys) < 0)
			break;
		if (!strcmp(keys, "q") || keys[0] == 3)
			break;
		if (mouseread(keys, &r, &c, &kind)) {
			if (kind != 0)
				continue;
			index = clickat(r, c);
			if (index < 0)
				continue;
			if (runaction(scr.hit[index].action))
				break;
			continue;
		}
		switch (keys[0]) {
		case 'k': index = A_KITTY; break;
		case 'o': index = A_FOOT; break;
		case 'f': index = A_FONT; break;
		case 't': index = A_THEME; break;
		case 'c': index = A_OPACITY; break;
		case 'C': cycleopacity(1); index = A_NONE; break;
		case 'd': index = A_DECORATIONS; break;
		case 's': index = A_SAVE; break;
		case 'e': index = A_EXPORT; break;
		case 'r': index = A_RESET; break;
		default:
			/* Enter opens the first settings row, so it is never a no-op. */
			index = !strcmp(keys, "\r") ? scr.hit[0].action : A_NONE;
			break;
		}
		if (index != A_NONE && runaction(index))
			break;
	}
	return 0;
}

int
main(int argc, char *argv[])
{
	setlocale(LC_CTYPE, "");
	langinit();
	fatconfload(&conf);

	if (argc < 2) {
		if (!isatty(0) || !isatty(1)) {
			fputs("fatconf: the interface needs a terminal\n", stderr);
			return 1;
		}
		interface();
		return 0;
	}
	if (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))
		return usage(stdout);
	if (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version")) {
		puts("fatconf " VERSION);
		return 0;
	}
	return subcmd(argc - 1, argv + 1);
}
