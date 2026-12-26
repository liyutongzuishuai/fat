/* See LICENSE file for copyright and license details. */

/*
 * Theme import for fatconf.
 *
 * kitty and foot describe the same terminal in two dialects:
 *
 *   kitty: "foreground #ffffff", one pair per line, "include PATH"
 *   foot:  "[colors] foreground=#ffffff", sections, and "include=PATH"
 *
 * Both are read into the settings store under the keys fat reads, so a theme
 * written for either terminal applies without being translated by hand.
 */
#include "theme.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#include <fontconfig/fontconfig.h>

#define LEN(a)		(sizeof(a) / sizeof(a)[0])
#define BETWEEN(x, a, b)	((a) <= (x) && (x) <= (b))
#define MIN(a, b)		((a) < (b) ? (a) : (b))

#define THEMEDEPTH 8
#define THEMEDIRMAX 10
#define THEMEMAXSIZE (1024 * 1024)

static void
themedir(const char **dirs, char (*paths)[PATH_MAX], int *n, const char *fmt,
         const char *base)
{
	if (!base || *n >= THEMEDIRMAX)
		return;
	snprintf(paths[*n], PATH_MAX, fmt, base);
	dirs[*n] = paths[*n];
	(*n)++;
}

/*
 * Every directory themes are looked for in, most specific first. The caller
 * owns the buffers, because the paths are built per call.
 */
static int
themedirs(const char **dirs, char (*paths)[PATH_MAX], int max)
{
	const char *home = getenv("HOME"), *config, *data;
	int n = 0;

	config = getenv("XDG_CONFIG_HOME");
	data = getenv("XDG_DATA_HOME");
	if (config && !*config)
		config = NULL;
	if (data && !*data)
		data = NULL;

	if (config)
		themedir(dirs, paths, &n, "%s/kitty/themes", config);
	else
		themedir(dirs, paths, &n, "%s/.config/kitty/themes", home);
	if (config)
		themedir(dirs, paths, &n, "%s/foot/themes", config);
	else
		themedir(dirs, paths, &n, "%s/.config/foot/themes", home);
	themedir(dirs, paths, &n, "%s/kitty/themes", data);
	themedir(dirs, paths, &n, "%s/foot/themes", data);
	if (!data)
		themedir(dirs, paths, &n, "%s/.local/share/kitty/themes", home);
	if (!data)
		themedir(dirs, paths, &n, "%s/.local/share/foot/themes", home);
	themedir(dirs, paths, &n, "%s", "./themes");
	if (config)
		themedir(dirs, paths, &n, "%s/fat/themes", config);
	else
		themedir(dirs, paths, &n, "%s/.config/fat/themes", home);
	return MIN(n, max);
}

static int
themeisfile(const char *name)
{
	size_t n = strlen(name);

	return (n > 5 && !strcmp(name + n - 5, ".conf")) ||
	       (n > 4 && !strcmp(name + n - 4, ".ini"));
}

static int
themecmp(const void *a, const void *b)
{
	return strcmp(((const ThemeEntry *)a)->path, ((const ThemeEntry *)b)->path);
}

int
theme_list(ThemeEntry *list, int max)
{
	const char *dirs[10];
	char path[PATH_MAX], dirpaths[10][PATH_MAX], *dot;
	struct stat st;
	struct dirent *de;
	DIR *d;
	int i, j, n, count = 0, len;

	if (max < 1)
		return 0;
	snprintf(list[count].name, sizeof list[count].name, "st");
	list[count].path[0] = '\0';
	list[count].builtin = 1;
	count++;
	n = themedirs(dirs, dirpaths, (int)LEN(dirs));
	for (i = 0; i < n && count < max; i++) {
		/* A data directory may repeat the config one, or ./themes itself. */
		for (j = 0; j < i && strcmp(dirs[j], dirs[i]); j++)
			;
		if (j < i || !(d = opendir(dirs[i])))
			continue;
		while (count < max && (de = readdir(d))) {
			if (*de->d_name == '.' || !themeisfile(de->d_name))
				continue;
			snprintf(path, sizeof path, "%s/%s", dirs[i], de->d_name);
			if (stat(path, &st) || !S_ISREG(st.st_mode) ||
			    st.st_size > THEMEMAXSIZE)
				continue;
			len = (int)((dot = strrchr(de->d_name, '.')) - de->d_name);
			snprintf(list[count].name, sizeof list[count].name, "%.*s",
			         len, de->d_name);
			snprintf(list[count].path, sizeof list[count].path, "%s", path);
			list[count].builtin = 0;
			count++;
		}
		closedir(d);
	}
	qsort(list + 1, (size_t)(count - 1), sizeof list[0], themecmp);
	return count;
}

/* Drop quotes, surrounding space and an inline comment such as " # note". */
static void
themevalue(char *v)
{
	char *e;

	e = v + strlen(v);
	while (e > v && isspace((unsigned char)e[-1]))
		*--e = '\0';
	if ((*v == '"' || *v == '\'') && e - v >= 2 && e[-1] == *v) {
		e[-1] = '\0';
		v++;
	}
	for (e = v; *e; e++)
		if ((*e == '#' || *e == ';') && e > v &&
		    isspace((unsigned char)e[-1])) {
			*e = '\0';
			while (e > v && isspace((unsigned char)e[-1]))
				*--e = '\0';
			break;
		}
}

/*
 * foot writes colours as bare hexadecimal ("4c4f69"), while kitty and Xlib
 * want the leading marker. Accept both spellings.
 */
static void
themecolour(char *out, size_t len, const char *in)
{
	size_t n = strlen(in), i;

	if (n == 3 || n == 6 || n == 8) {
		for (i = 0; i < n; i++)
			if (!(in[i] >= '0' && in[i] <= '9') &&
			    !strchr("abcdefABCDEF", in[i]))
				break;
		if (i == n) {
			snprintf(out, len, "#%s", in);
			return;
		}
	}
	snprintf(out, len, "%s", in);
}

static int
themeisdigit(char c)
{
	return c >= '0' && c <= '9';
}

/* The font size a pattern such as "Family:size=12" carries. */
static double
themeunits(const char *value)
{
	const char *p;
	char *end;
	double d;

	d = 12.;
	for (p = strchr(value, ':'); p; p = strchr(p + 1, ':')) {
		p++;
		if (strncmp(p, "size=", 5) && strncmp(p, "pixelsize=", 10))
			continue;
		d = strtod(strchr(p, '=') + 1, &end);
		break;
	}
	return BETWEEN(d, 1., 512.) ? d : 12.;
}

/*
 * Map one key of either dialect onto the settings fat reads. Keys fat does not
 * use are ignored rather than rejected, because a whole terminal
 * configuration is imported, not only its colours.
 */
static int
themeset(FatConf *c, const char *key, const char *value)
{
	char name[32], font[512], colour[64];
	double size;
	int i;

	if (!strcmp(key, "foreground") || !strcmp(key, "default_foreground")) {
		themecolour(colour, sizeof colour, value);
		fatconfset(c, "foreground", colour);
	} else if (!strcmp(key, "background") || !strcmp(key, "default_background")) {
		themecolour(colour, sizeof colour, value);
		fatconfset(c, "background", colour);
	} else if (!strcmp(key, "cursor")) {
		/* foot writes the cursor colour and its text colour on one line. */
		char second[64];
		const char *space = strchr(value, ' ');
		if (space) {
			snprintf(second, sizeof second, "%s", space + 1);
			themecolour(colour, sizeof colour, second);
			fatconfset(c, "cursor_text_color", colour);
			snprintf(font, sizeof font, "%.*s", (int)(space - value), value);
			themecolour(colour, sizeof colour, font);
		} else {
			themecolour(colour, sizeof colour, value);
		}
		fatconfset(c, "cursor", colour);
	} else if (!strcmp(key, "cursor_text_color") || !strcmp(key, "cursor-text")) {
		/* A keyword such as "background" is resolved once the file is read. */
		if (!strcmp(value, "background") || !strcmp(value, "foreground") ||
		    !strcmp(value, "none"))
			fatconfset(c, "cursor_text_color", value);
		else {
			themecolour(colour, sizeof colour, value);
			fatconfset(c, "cursor_text_color", colour);
		}
	} else if (!strncmp(key, "color", 5) && themeisdigit(key[5])) {
		snprintf(name, sizeof name, "color%d", atoi(key + 5));
		themecolour(colour, sizeof colour, value);
		fatconfset(c, name, colour);
	} else if ((!strncmp(key, "regular", 7) || !strncmp(key, "bright", 6))) {
		/* foot ranks the 16 ANSI colours as regular0..7 and bright0..7. */
		i = atoi(key + (key[0] == 'r' ? 7 : 6));
		if (i < 0 || i > 7)
			return 0;
		snprintf(name, sizeof name, "color%d", (key[0] == 'r' ? 0 : 8) + i);
		themecolour(colour, sizeof colour, value);
		fatconfset(c, name, colour);
	} else if (!strcmp(key, "background_opacity") || !strcmp(key, "alpha")) {
		size = strtod(value, NULL);
		if (size < 0. || size > 1.)
			return 0;
		fatconfset(c, "background_opacity", value);
	} else if (!strcmp(key, "cursor_shape") || !strcmp(key, "cursorshape") ||
	           !strcmp(key, "style")) {
		if (!strcmp(value, "bar"))
			fatconfset(c, "cursor_shape", "beam");
		else if (!strcmp(value, "block") || !strcmp(value, "beam") ||
		         !strcmp(value, "underline"))
			fatconfset(c, "cursor_shape", value);
		else if (themeisdigit(value[0]) && atoi(value) <= 7)
			fatconfset(c, "cursor_shape", value);
		else
			return 0;
	} else if (!strcmp(key, "hide_window_decorations")) {
		/* kitty asks for the opposite of what fat stores. */
		if (!strcmp(value, "yes") || !strcmp(value, "true"))
			fatconfset(c, "decorations", "0");
		else if (!strcmp(value, "no") || !strcmp(value, "false"))
			fatconfset(c, "decorations", "1");
		else
			return 0;
	} else if (!strcmp(key, "preferred") && !strcmp(value, "none")) {
		/* foot hides the title bar with csd preferred=none. */
		fatconfset(c, "decorations", "0");
	} else if (!strcmp(key, "font_family")) {
		font_pattern(font, sizeof font, value, 0.);
		fatconfset(c, "font", font);
	} else if (!strcmp(key, "font_size") || !strcmp(key, "size")) {
		fatconfset(c, "font_size", value);
	} else if (!strcmp(key, "font")) {
		fatconfset(c, "font", value);
	} else {
		return 0;
	}
	return 1;
}

/* Replace "~" and resolve a relative path against the including file's dir. */
static void
themeexpand(const char *dir, const char *value, char *out, size_t len)
{
	const char *home = getenv("HOME");

	if (*value == '~' && home && *home)
		snprintf(out, len, "%s%s", home, value + 1);
	else if (*value == '/')
		snprintf(out, len, "%s", value);
	else
		snprintf(out, len, "%s/%s", dir, value);
}

/*
 * Read one file into the store and follow its "include" lines. Returns 0 when
 * at least one setting was read, -1 otherwise with a message in err.
 */
static int
themeread(const char *path, FatConf *conf, char *err, size_t errlen, int depth,
          int *changed)
{
	char line[1024], dir[PATH_MAX], inc[PATH_MAX], value[512], *v, *slash;
	size_t klen;
	struct stat st;
	FILE *fp;
	int ok = 0;

	err[0] = '\0';
	if (depth == THEMEDEPTH) {
		snprintf(err, errlen, "%s: includes nest too deeply", path);
		return -1;
	}
	if (stat(path, &st) || !S_ISREG(st.st_mode)) {
		snprintf(err, errlen, "%s: %s", path, strerror(errno ? errno : ENOENT));
		return -1;
	}
	if (st.st_size > THEMEMAXSIZE) {
		snprintf(err, errlen, "%s: file is too large", path);
		return -1;
	}
	if (!(fp = fopen(path, "r"))) {
		snprintf(err, errlen, "%s: %s", path, strerror(errno));
		return -1;
	}
	snprintf(dir, sizeof dir, "%s", path);
	slash = strrchr(dir, '/');
	if (slash)
		*slash = '\0';
	else
		snprintf(dir, sizeof dir, ".");

	while (fgets(line, sizeof line, fp)) {
		for (v = line; isspace((unsigned char)*v); v++)
			;
		if (*v == '#' || *v == ';' || *v == '[' || !*v)
			continue;
		for (klen = 0; v[klen] && !isspace((unsigned char)v[klen]) &&
		     v[klen] != '='; klen++)
			;
		if (!klen || klen >= sizeof value)
			continue;
		memcpy(value, v, klen);
		value[klen] = '\0';
		v += klen;
		while (*v == ' ' || *v == '\t')
			v++;
		if (*v == '=')
			v++;
		themevalue(v);
		if (!strcmp(value, "include") || !strcmp(value, "include=")) {
			if (!*v)
				continue;
			themeexpand(dir, v, inc, sizeof inc);
			if (themeread(inc, conf, err, errlen, depth + 1, changed) == 0)
				ok = 1;
			continue;
		}
		if (themeset(conf, value, v))
			ok = 1;
	}
	if (ferror(fp)) {
		snprintf(err, errlen, "%s: %s", path, strerror(errno));
		ok = 0;
	}
	fclose(fp);
	if (!ok && !*err)
		snprintf(err, errlen, "%s: no font or colour settings", path);
	return ok ? 0 : -1;
}

/*
 * kitty writes the family and the size as two keys. Fold a size read in this
 * file into the font pattern, so that importing again does not lose it.
 */
static void
themefontsize(FatConf *c)
{
	char font[512], family[256], size[64];
	double points;

	if (!fatconfget(c, "font_size", size, sizeof size))
		return;
	points = strtod(size, NULL);
	if (points < 1. || points > 512.)
		return;
	if (!fatconfget(c, "font", font, sizeof font))
		strcpy(font, "monospace");
	font_split(font, family, sizeof family, &points);
	if (strtod(size, NULL) >= 1.)
		points = strtod(size, NULL);
	font_pattern(font, sizeof font, family, points);
	fatconfset(c, "font", font);
	fatconfunset(c, "font_size");
}

/*
 * kitty lets a colour name another setting ("cursor_text_color background").
 * The referenced colour is only known once the file has been read, so the
 * keywords are resolved at the end; "none" drops the setting.
 */
static void
themeresolve(FatConf *c)
{
	static const char *keys[] = {"cursor", "cursor_text_color", "selection"};
	char fg[64], bg[64], value[64], key[32];
	int i, okfg, okbg;

	okfg = fatconfget(c, "foreground", fg, sizeof fg);
	okbg = fatconfget(c, "background", bg, sizeof bg);
	for (i = 0; i < (int)LEN(keys) - 1; i++) {
		snprintf(key, sizeof key, "%s", keys[i]);
		if (!fatconfget(c, key, value, sizeof value))
			continue;
		if (!strcmp(value, "none"))
			fatconfunset(c, key);
		else if (!strcmp(value, "background") && okbg)
			fatconfset(c, key, bg);
		else if (!strcmp(value, "foreground") && okfg)
			fatconfset(c, key, fg);
	}
}

int
theme_import(const char *path, FatConf *conf, char *err, size_t errlen)
{
	int changed = 0, ret;

	if (err && errlen)
		err[0] = '\0';
	ret = themeread(path, conf, err, errlen, 0, &changed);
	if (!ret) {
		themefontsize(conf);
		themeresolve(conf);
	}
	return ret;
}

int
theme_save(FatConf *conf, const char *path, char *err, size_t errlen)
{
	char dir[PATH_MAX], tmp[PATH_MAX], *slash;
	FILE *fp;

	if (!path || !*path) {
		snprintf(err, errlen, "no file name");
		return -1;
	}
	snprintf(dir, sizeof dir, "%s", path);
	if ((slash = strrchr(dir, '/'))) {
		*slash = '\0';
		if (fatconfmkdirs(dir) < 0) {
			snprintf(err, errlen, "%s: %s", dir, strerror(errno));
			return -1;
		}
	}
	if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", path) >= sizeof tmp ||
	    !(fp = fopen(tmp, "w"))) {
		snprintf(err, errlen, "%s: %s", path, strerror(errno));
		return -1;
	}
	if (fprintf(fp, "# fat theme, written by fatconf\n") < 0 ||
	    (conf->len && fwrite(conf->buf, 1, conf->len, fp) != conf->len) ||
	    fclose(fp) < 0 || rename(tmp, path) < 0) {
		unlink(tmp);
		snprintf(err, errlen, "%s: %s", path, strerror(errno));
		return -1;
	}
	return 0;
}

void
theme_dirs(char *kitty, size_t kittylen, char *foot, size_t footlen)
{
	const char *home = getenv("HOME"), *config = getenv("XDG_CONFIG_HOME");

	if (config && *config) {
		snprintf(kitty, kittylen, "%s/kitty/kitty.conf", config);
		snprintf(foot, footlen, "%s/foot/foot.ini", config);
	} else if (home) {
		snprintf(kitty, kittylen, "%s/.config/kitty/kitty.conf", home);
		snprintf(foot, footlen, "%s/.config/foot/foot.ini", home);
	}
}

int
theme_import_config(const char *path, FatConf *conf, char *err, size_t errlen)
{
	return theme_import(path, conf, err, errlen);
}

void
theme_reset(FatConf *conf)
{
	static const char *keys[] = {
		"font", "font_size", "foreground", "background", "cursor",
		"cursor_text_color", "background_opacity", "cursor_shape",
		"decorations",
		"color0", "color1", "color2", "color3", "color4", "color5",
		"color6", "color7", "color8", "color9", "color10", "color11",
		"color12", "color13", "color14", "color15",
	};
	int i;

	for (i = 0; i < (int)LEN(keys); i++)
		fatconfunset(conf, keys[i]);
}

void
theme_describe(FatConf *conf, char *out, size_t outlen)
{
	char font[256], fg[64], bg[64];
	double size;
	size_t n;

	n = 0;
	out[0] = '\0';
	if (fatconfget(conf, "font", font, sizeof font)) {
		font_split(font, fg, sizeof fg, &size);
		snprintf(out, outlen, "%s %.1f", fg, size);
		n = strlen(out);
	}
	if (fatconfget(conf, "foreground", fg, sizeof fg))
		n += (size_t)snprintf(out + n, n < outlen ? outlen - n : 0, "%s%s",
		                      n ? ", fg " : "fg ", fg);
	if (fatconfget(conf, "background", bg, sizeof bg))
		n += (size_t)snprintf(out + n, n < outlen ? outlen - n : 0, "%s%s",
		                      n ? ", bg " : "bg ", bg);
	if (!n)
		snprintf(out, outlen, "st (built-in)");
}

/* Split a fontconfig pattern into its family and its size. */
void
font_split(const char *pattern, char *family, size_t familylen, double *size)
{
	const char *colon = strchr(pattern, ':');
	size_t n = colon ? (size_t)(colon - pattern) : strlen(pattern);

	if (!n || n >= familylen)
		snprintf(family, familylen, "monospace");
	else {
		memcpy(family, pattern, n);
		family[n] = '\0';
	}
	*size = themeunits(pattern);
}

void
font_pattern(char *out, size_t outlen, const char *family, double size)
{
	if (size > 0.)
		snprintf(out, outlen, "%s:size=%.1f", family, size);
	else
		snprintf(out, outlen, "%s", family);
}

static int
fontcmp(const void *a, const void *b)
{
	return strcmp(*(char *const *)a, *(char *const *)b);
}

int
font_list(char **families, int max)
{
	FcObjectSet *os;
	FcPattern *pat;
	FcFontSet *set;
	FcChar8 *family;
	int i, j, n = 0;

	if (max <= 0 || !FcInit())
		return 0;
	if (!(pat = FcPatternCreate()))
		return 0;
	if (!(os = FcObjectSetBuild(FC_FAMILY, NULL))) {
		FcPatternDestroy(pat);
		return 0;
	}
	set = FcFontList(NULL, pat, os);
	FcObjectSetDestroy(os);
	FcPatternDestroy(pat);
	if (!set)
		return 0;

	for (i = 0; i < set->nfont; i++) {
		if (n == max)
			break;
		if (FcPatternGetString(set->fonts[i], FC_FAMILY, 0, &family) != FcResultMatch)
			continue;
		for (j = 0; j < n; j++)
			if (!strcmp(families[j], (char *)family))
				break;
		if (j == n)
			families[n++] = strdup((char *)family);
	}
	FcFontSetDestroy(set);
	qsort(families, (size_t)n, sizeof families[0], fontcmp);
	return n;
}

/*
 * The colour names the st and foot default themes use, plus Fontconfig's own
 * table, so the colour preview can draw a value the way fat will.
 */
static const struct {
	const char *name;
	unsigned char rgb[3];
} theme_names[] = {
	{"black", {0, 0, 0}}, {"white", {255, 255, 255}},
	{"red", {255, 0, 0}}, {"green", {0, 128, 0}},
	{"blue", {0, 0, 255}}, {"blue2", {0, 0, 238}},
	{"red3", {205, 0, 0}}, {"green3", {0, 205, 0}},
	{"yellow", {255, 255, 0}}, {"yellow3", {205, 205, 0}},
	{"gray50", {127, 127, 127}}, {"gray90", {229, 229, 229}},
	{"magenta", {255, 0, 255}}, {"magenta3", {205, 0, 205}},
	{"cyan", {0, 255, 255}}, {"cyan3", {0, 205, 205}},
};

static int
themehex(const char *name, unsigned char *rgb)
{
	unsigned int v;
	char *end;
	size_t n = strlen(name), i;

	if (name[0] != '#' || (n != 4 && n != 7 && n != 13))
		return -1;
	v = (unsigned int)strtoul(name + 1, &end, 16);
	if (*end)
		return -1;
	if (n == 4)
		for (i = 0; i < 3; i++)
			rgb[i] = (unsigned char)((((v >> (8 - 4 * i)) & 0xf)) * 17);
	else if (n == 7)
		for (i = 0; i < 3; i++)
			rgb[i] = (unsigned char)((v >> (16 - 8 * i)) & 0xff);
	else
		for (i = 0; i < 3; i++)
			rgb[i] = (unsigned char)((v >> (32 - 8 * i)) & 0xff);
	return 0;
}

int
theme_color(const char *name, unsigned char *rgb)
{
	int i;

	if (themehex(name, rgb) == 0)
		return 0;
	for (i = 0; i < (int)LEN(theme_names); i++)
		if (!strcmp(name, theme_names[i].name)) {
			memcpy(rgb, theme_names[i].rgb, 3);
			return 0;
		}
	return -1;
}
