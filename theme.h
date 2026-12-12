/* See LICENSE file for copyright and license details. */

/*
 * Theme import for fatconf.
 *
 * kitty and foot describe the same terminal in two dialects:
 *
 *   kitty: "foreground #ffffff", one key and value per line, "include PATH"
 *   foot:  "[colors] foreground=#ffffff", sections, and "include=PATH"
 *
 * Both are read into the FatConf store using the keys fat reads, so a theme
 * written for either terminal applies without being translated by hand.
 */
#ifndef THEME_H
#define THEME_H

#include <limits.h>
#include <stddef.h>

#include "fatconf.h"

#define THEMEMAX 128

typedef struct {
	char name[64];          /* file name without extension, or "st" */
	char path[PATH_MAX];    /* empty for the built-in theme */
	int builtin;
} ThemeEntry;

/* Number of themes written into list, at most max. */
int theme_list(ThemeEntry *list, int max);

/*
 * Read one theme file. The dialect is detected from the contents, and
 * "include" lines are followed relative to the including file.
 * Returns 0, or -1 with a message in err.
 */
int theme_import(const char *path, FatConf *conf, char *err, size_t errlen);

/*
 * Read a whole terminal configuration: kitty.conf or foot.ini. This is what
 * the import keys in the interface call. Returns 0, or -1 with a message.
 */
int theme_import_config(const char *path, FatConf *conf, char *err, size_t errlen);

/* Restore the settings compiled into fat: the original st theme. */
void theme_reset(FatConf *conf);

/* One-line description of the theme in effect, for the interface. */
void theme_describe(FatConf *conf, char *out, size_t outlen);

/*
 * Write the settings as a theme file, parents created. A ".conf" name suits
 * kitty and a ".ini" name suits foot, but the contents are the same either
 * way. Returns 0, or -1 with a message in err.
 */
int theme_save(FatConf *conf, const char *path, char *err, size_t errlen);

/* The kitty configuration and the foot configuration fatconf imports. */
void theme_dirs(char *kitty, size_t kittylen, char *foot, size_t footlen);

/*
 * Resolve a colour name the way fat does, through Xft; without a display it
 * falls back to a small table of the names the st and foot themes use.
 * Returns 0 and fills rgb with 8-bit components.
 */
int theme_color(const char *name, unsigned char *rgb);

/*
 * Font families known to fontconfig, sorted and without duplicates. The
 * caller frees each family and the array. Returns the number stored.
 */
int font_list(char **families, int max);

/* Write a fontconfig pattern ("Family:size=12") for the store. */
void font_pattern(char *out, size_t outlen, const char *family, double size);

/* Read the family and size back out of a pattern; defaults on failure. */
void font_split(const char *pattern, char *family, size_t familylen, double *size);
#endif /* THEME_H */
