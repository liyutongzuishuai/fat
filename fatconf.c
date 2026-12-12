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
static char status[512];

/* ---- operations -------------------------------------------------------- */

static void
saveconf(void)
{
	if (fatconfsave(&conf) < 0)
		snprintf(status, sizeof status, "could not save: %s", strerror(errno));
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
	saveconf();
	snprintf(status, sizeof status, "theme %s, %s", name ? name : path, conf.path);
	return 0;
}

static int
resettheme(void)
{
	theme_reset(&conf);
	theme[0] = '\0';
	saveconf();
	snprintf(status, sizeof status, "theme st (built-in), %s", conf.path);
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
	saveconf();
	snprintf(status, sizeof status, "imported %s, %s", path, conf.path);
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

static void
cycleopacity(int delta)
{
	char value[32];
	double a = opacity() + delta * OPACITYSTEP;

	a = MAX(0.3, MIN(1.0, (a * 10. + (delta > 0 ? 0.5 : -0.5)) / 10.));
	snprintf(value, sizeof value, "%.1f", a);
	fatconfset(&conf, "background_opacity", value);
	saveconf();
	snprintf(status, sizeof status, "opacity %.1f, %s", a, conf.path);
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

/* ---- the interface ----------------------------------------------------- */

static struct termios saved;

static void
restore(void)
{
	fputs("\033[0m\033[?25h\033[?1049l", stdout);
	fflush(stdout);
	tcsetattr(0, TCSAFLUSH, &saved);
}

static void
rawmode(void)
{
	struct termios t;

	if (tcgetattr(0, &saved) < 0)
		return;
	atexit(restore);
	t = saved;
	t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	t.c_oflag &= ~OPOST;
	t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	t.c_cflag |= CS8;
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSAFLUSH, &t);
	fputs("\033[?1049h\033[?25l", stdout);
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

/* One key, or an escape sequence, without blocking past a bare Escape. */
static int
getkeys(char *keys, int max)
{
	struct timespec ts = {0, (long)KEYWAIT * 1000000};
	fd_set fds;
	int n;

	if (read(0, keys, 1) != 1)
		return -1;
	keys[1] = '\0';
	for (n = 1; keys[0] == '\033' && n < max - 1; n++) {
		FD_ZERO(&fds);
		FD_SET(0, &fds);
		if (pselect(1, &fds, NULL, NULL, &ts, NULL) <= 0)
			break;
		if (read(0, keys + n, 1) != 1)
			break;
		keys[n + 1] = '\0';
		if (isalpha((unsigned char)keys[n]) || keys[n] == '~')
			break;
	}
	return n;
}

static int
movekey(const char *keys, int *page)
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

static void
row(int line, const char *text)
{
	printf("\033[%d;1H\033[K%s", line, text);
}

static void
moderow(int line)
{
	printf("\033[H\033[1m fatconf " VERSION "\033[0m");
	row(line + 1, status);
}

/* A 16-colour preview; 8-bit values are enough to show a palette. */
static void
preview(int line)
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
	char value[64], line_text[256];
	const char *name;
	int i;

	snprintf(line_text, sizeof line_text, "\033[%d;1H\033[K  ", line);
	fputs(line_text, stdout);
	for (i = 0; i < 16; i++) {
		name = fatconfget(&conf, kitty[i], value, sizeof value) ? value :
		       fatconfget(&conf, foot[i], value, sizeof value) ? value : st[i];
		if (theme_color(name, rgb) == 0)
			printf("\033[48;2;%d;%d;%dm   ", rgb[0], rgb[1], rgb[2]);
	}
	fputs("\033[0m", stdout);
}

static void
drawwelcome(void)
{
	char desc[512], font[512], value[64];
	int i, rows, cols, line;

	screensize(&rows, &cols);
	moderow(2);
	if (fatconfget(&conf, "font", font, sizeof font))
		;
	else
		snprintf(font, sizeof font, "%s", "(st default)");
	snprintf(desc, sizeof desc, "  font      %s", font);
	row(4, desc);
	for (i = 0; i < (int)(sizeof fields / sizeof fields[0]); i++) {
		if (!strcmp(fields[i].key, "font") || 5 + i >= rows - 4)
			continue;
		snprintf(desc, sizeof desc, "  %-10s%s%s", fields[i].name,
		         fatconfget(&conf, fields[i].key, value, sizeof value) ? value
		                : fatconfget(&conf, "alpha", value, sizeof value) &&
		                          !strcmp(fields[i].key, "background_opacity") ? value : "-",
		         "");
		row(5 + i, desc);
	}
	preview(MIN(16, rows - 9));
	row(rows - 4, "  t theme  f font  k kitty  o foot  c opacity  r st  s save  e export  q quit");
	snprintf(desc, sizeof desc, "  %s", conf.path);
	row(rows - 2, desc);
	if (theme[0]) {
		snprintf(desc, sizeof desc, "  theme %s", theme);
		row(rows - 1, desc);
	}
	(void)line;
	(void)cols;
	(void)theme;
}

static int
runtheme(void)
{
	static ThemeEntry list[THEMEMAX];
	char keys[16], line[512];
	int rows, cols, sel = 0, n, top = 0, i, step, page;

	n = theme_list(list, THEMEMAX);
	for (i = 0; i < n; i++)
		if (!strcmp(list[i].path, theme))
			sel = i;
	for (;;) {
		screensize(&rows, &cols);
		moderow(1);
		row(3, " themes: Enter applies, Esc cancels");
		for (i = top; i < MIN(n, top + rows - 6); i++) {
			snprintf(line, sizeof line, "%s%-24.24s %s", i == sel ? ">" : " ",
			         list[i].name, list[i].path);
			row(5 + i - top, line);
		}
		fflush(stdout);
		if (getkeys(keys, sizeof keys) < 0)
			return -1;
		if (keys[0] == '\033' && keys[1] == '\0')
			return 0;
		if (!strcmp(keys, "\r")) {
			if (list[sel].builtin)
				resettheme();
			else
				loadtheme(list[sel].path, list[sel].name);
			return 0;
		}
		step = movekey(keys, &page);
		if (page)
			step = page * (rows - 6);
		sel = MAX(0, MIN(n - 1, sel + step));
		top = MAX(0, MIN(top, sel - (rows - 7)));
		top = MAX(top, sel - MIN(n, rows - 6) + 1), top = MAX(0, top);
	}
}

static int
runfont(void)
{
	char keys[16], line[512], filter[64] = "", **families;
	int rows, cols, sel = 0, n, top = 0, i, step, page, shown;
	double size;

	if (!(families = calloc(FONTSMAX, sizeof *families)))
		return -1;
	n = font_list(families, FONTSMAX);
	for (;;) {
		size = fontsize();
		screensize(&rows, &cols);
		moderow(1);
		snprintf(line, sizeof line,
		         " fonts: type to filter, +/- size %.1f, Enter applies, Esc cancels  [%s]",
		         size, filter);
		row(3, line);
		for (i = top, shown = 0; i < n && shown < rows - 6; i++) {
			if (!strcasestr(families[i], filter))
				continue;
			snprintf(line, sizeof line, "%s%s", i == sel ? ">" : " ", families[i]);
			row(5 + shown++, line);
		}
		fflush(stdout);
		if (getkeys(keys, sizeof keys) < 0)
			break;
		size = fontsize();
		if (keys[0] == '\033' && keys[1] == '\0')
			break;
		if (!strcmp(keys, "\r")) {
			setfont(families[sel], size);
			break;
		}
		if (!strcmp(keys, "+") || !strcmp(keys, "=")) {
			setfont(families[sel], MIN(96., size + 0.5));
			continue;
		}
		if (!strcmp(keys, "-")) {
			setfont(families[sel], MAX(4., size - 0.5));
			continue;
		}
		if (keys[0] == 127 || keys[0] == 8) {
			if (*filter)
				filter[strlen(filter) - 1] = '\0';
			sel = top = 0;
			continue;
		}
		if (keys[0] >= 32 && keys[0] < 127) {
			size_t len = strlen(filter);
			if (len + 1 < sizeof filter) {
				filter[len] = keys[0];
				filter[len + 1] = '\0';
			}
			sel = top = 0;
			continue;
		}
		step = movekey(keys, &page);
		if (page)
			step = page * (rows - 6);
		sel = MAX(0, MIN(n - 1, sel + step));
		top = MAX(0, MIN(top, sel - (rows - 7)));
	}
	for (i = 0; i < n; i++)
		free(families[i]);
	free(families);
	return 0;
}

/* Ask for a path on the status line; returns 0 when accepted. */
static int
prompt(const char *what, char *out, size_t len)
{
	char keys[16];
	size_t n = strlen(out);

	for (;;) {
		char line[512];
		snprintf(line, sizeof line, "%s: %s_", what, out);
		row(2, line);
		fflush(stdout);
		if (getkeys(keys, sizeof keys) < 0)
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

static int
interface(void)
{
	char keys[16], out[PATH_MAX] = "./fat-configured";

	rawmode();
	for (;;) {
		drawwelcome();
		fflush(stdout);
		if (getkeys(keys, sizeof keys) < 0)
			break;
		if (!strcmp(keys, "q") || keys[0] == 3)
			break;
		if (!strcmp(keys, "t"))
			runtheme();
		else if (!strcmp(keys, "f"))
			runfont();
		else if (!strcmp(keys, "k"))
			importconfig(1);
		else if (!strcmp(keys, "o"))
			importconfig(0);
		else if (!strcmp(keys, "c"))
			cycleopacity(1);
		else if (!strcmp(keys, "C"))
			cycleopacity(-1);
		else if (!strcmp(keys, "r"))
			resettheme();
		else if (!strcmp(keys, "s"))
			saveconf();
		else if (!strcmp(keys, "e")) {
			if (prompt("export to", out, sizeof out) == 0)
				exportbinary(out);
		}
	}
	return 0;
}

int
main(int argc, char *argv[])
{
	setlocale(LC_CTYPE, "");
	fatconfload(&conf);

	if (argc < 2) {
		if (!isatty(0) || !isatty(1)) {
			fputs("fatconf: the interface needs a terminal\n", stderr);
			return 1;
		}
		return interface() ? 1 : 0;
	}
	if (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))
		return usage(stdout) && 0;
	if (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version")) {
		puts("fatconf " VERSION);
		return 0;
	}
	return subcmd(argc - 1, argv + 1);
}
