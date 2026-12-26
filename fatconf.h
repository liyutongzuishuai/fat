/* See LICENSE file for copyright and license details. */

/*
 * The settings store shared by fat and fatconf.
 *
 * Settings live in $XDG_CONFIG_HOME/fat/config (or ~/.config/fat/config) as
 * key=value lines with kitty and foot's spelling, so a theme written for
 * either terminal can be imported without translation. A key that the file
 * does not set keeps the value compiled into config.h.
 *
 * fatconf can also append the store to a copy of the fat binary. fat reads
 * that trailer, so an exported binary carries its settings; a settings file
 * found at run time still wins over the embedded copy.
 */
#ifndef FATCONF_H
#define FATCONF_H

#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FATCONFMAX 512          /* key=value lines kept from one file */
#define FATEMBEDMAGIC "FATCONFv1\0\0\0\0\0\0"
#define FATEMBEDMAGICLEN 16
#define FATEMBEDLENLEN 10       /* payload length, decimal, zero padded */
#define FATEMBEDMAX (1024 * 1024)

#if defined(__GNUC__) || defined(__clang__)
#define FATCONFUNUSED __attribute__((unused))
#else
#define FATCONFUNUSED
#endif

typedef struct {
	size_t koff, klen;          /* key */
	size_t voff, vlen;          /* value */
} FatConfLine;

typedef struct {
	char path[PATH_MAX];        /* $XDG_CONFIG_HOME/fat/config */
	char dir[PATH_MAX];         /* $XDG_CONFIG_HOME/fat */
	char *buf;                  /* the file's text, NUL terminated */
	size_t len, cap;
	FatConfLine line[FATCONFMAX];
	int nline;
} FatConf;

/* Path of the running executable, so fat reads its own embedded settings. */
static int FATCONFUNUSED
fatconfself(char *path, size_t len)
{
	ssize_t n;

	n = readlink("/proc/self/exe", path, len - 1);
	if (n <= 0 || (size_t)n >= len - 1)
		return 0;
	path[n] = '\0';
	return 1;
}

static void *
fatconfgrow(FatConf *c, size_t extra)
{
	char *p;

	if (c->len + extra + 1 <= c->cap)
		return c->buf;
	c->cap = 2 * (c->len + extra + 64);
	if (!(p = realloc(c->buf, c->cap)))
		abort();
	c->buf = p;
	return c->buf;
}

/* Rebuild the line index; the buffer must already be NUL terminated. */
static void
fatconfindex(FatConf *c)
{
	char *p = c->buf, *end = c->buf + c->len, *nl, *eq, *v;

	c->nline = 0;
	while (p < end && c->nline < FATCONFMAX) {
		nl = memchr(p, '\n', (size_t)(end - p));
		if (!nl)
			nl = end;
		if (*p == '#' || !(eq = memchr(p, '=', (size_t)(nl - p))))
			goto next;
		for (v = eq + 1; v < nl && (*v == ' ' || *v == '\t'); v++)
			;
		c->line[c->nline++] = (FatConfLine){
			(size_t)(p - c->buf), (size_t)(eq - p),
			(size_t)(v - c->buf), (size_t)(nl - v)};
next:
		p = nl + 1;
	}
}

static int FATCONFUNUSED
fatconfload(FatConf *c)
{
	const char *xdg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	FILE *fp = NULL;
	ssize_t n;
	int ret = -1;

	memset(c, 0, sizeof *c);
	if (xdg && *xdg)
		n = snprintf(c->dir, sizeof c->dir, "%s/fat", xdg);
	else if (home && *home)
		n = snprintf(c->dir, sizeof c->dir, "%s/.config/fat", home);
	else
		return -1;
	if (n < 0 || (size_t)n >= sizeof c->dir ||
	    (size_t)n + sizeof "/config" > sizeof c->path)
		return -1;
	memcpy(c->path, c->dir, (size_t)n);
	memcpy(c->path + n, "/config", sizeof "/config");

	if (!(fp = fopen(c->path, "r")))
		goto done;
	for (;;) {
		fatconfgrow(c, 512);
		if (!fgets(c->buf + c->len, (int)(c->cap - c->len), fp))
			break;
		c->len += strlen(c->buf + c->len);
		ret = 0;
	}
done:
	if (fp)
		fclose(fp);
	fatconfgrow(c, 0);
	c->buf[c->len] = '\0';
	fatconfindex(c);
	return ret;
}

/* Copy one setting out; 0 when absent or when out cannot hold the value. */
static int FATCONFUNUSED
fatconfget(FatConf *c, const char *key, char *out, size_t outlen)
{
	size_t klen = strlen(key);
	int i;

	/* The last line wins, like the later sections of a foot configuration. */
	for (i = c->nline - 1; i >= 0; i--) {
		if (c->line[i].klen != klen ||
		    memcmp(c->buf + c->line[i].koff, key, klen))
			continue;
		if (c->line[i].vlen >= outlen)
			return 0;
		memcpy(out, c->buf + c->line[i].voff, c->line[i].vlen);
		out[c->line[i].vlen] = '\0';
		return 1;
	}
	return 0;
}

/* Replace a value in place, appending the line when the key is new. */
static void FATCONFUNUSED
fatconfset(FatConf *c, const char *key, const char *value)
{
	size_t klen = strlen(key), vlen = strlen(value), at;
	FatConfLine *l = NULL;
	int i;

	for (i = c->nline - 1; i >= 0; i--)
		if (c->line[i].klen == klen &&
		    !memcmp(c->buf + c->line[i].koff, key, klen)) {
			l = &c->line[i];
			break;
		}

	if (!l) {
		if (c->nline == FATCONFMAX)
			return;
		fatconfgrow(c, klen + vlen + 3);
		if (c->len && c->buf[c->len - 1] != '\n')
			c->buf[c->len++] = '\n';
		at = c->len;
		memcpy(c->buf + at, key, klen);
		c->buf[at + klen] = '=';
		memcpy(c->buf + at + klen + 1, value, vlen);
		c->buf[at + klen + 1 + vlen] = '\n';
		c->len = at + klen + 1 + vlen + 1;
		c->buf[c->len] = '\0';
		fatconfindex(c);
		return;
	}

	if (vlen > l->vlen)
		fatconfgrow(c, vlen - l->vlen);
	memmove(c->buf + l->voff + vlen, c->buf + l->voff + l->vlen,
	        c->len - l->voff - l->vlen + 1);
	c->len = (size_t)((ssize_t)c->len + (ssize_t)vlen - (ssize_t)l->vlen);
	memcpy(c->buf + l->voff, value, vlen);
	fatconfindex(c);
}

/* Drop a setting, so that the value compiled into config.h applies again. */
static void FATCONFUNUSED
fatconfunset(FatConf *c, const char *key)
{
	size_t klen = strlen(key), end;
	int i, removed;

	do {
		removed = 0;
		for (i = 0; i < c->nline; i++) {
			if (c->line[i].klen != klen ||
			    memcmp(c->buf + c->line[i].koff, key, klen))
				continue;
			end = c->line[i].voff + c->line[i].vlen;
			if (end < c->len && c->buf[end] == '\n')
				end++;
			memmove(c->buf + c->line[i].koff, c->buf + end, c->len - end + 1);
			c->len -= end - c->line[i].koff;
			c->buf[c->len] = '\0';
			fatconfindex(c);
			removed = 1;
			break;
		}
	} while (removed);
}

/* Copy every setting of src over dst, leaving dst's other settings alone. */
static void FATCONFUNUSED
fatconcoverlay(FatConf *dst, FatConf *src)
{
	char key[256];
	int i;

	for (i = 0; i < src->nline; i++) {
		if (src->line[i].klen >= sizeof key)
			continue;
		memcpy(key, src->buf + src->line[i].koff, src->line[i].klen);
		key[src->line[i].klen] = '\0';
		if (src->line[i].vlen < sizeof key)
			fatconfset(dst, key, src->buf + src->line[i].voff);
	}
}

/* mkdir -p, so a settings file can be written into a directory that is new. */
static int
fatconfmkdirs(const char *path)
{
	char tmp[PATH_MAX], *p;

	snprintf(tmp, sizeof tmp, "%s", path);
	for (p = tmp + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = '\0';
		if (mkdir(tmp, 0700) < 0 && errno != EEXIST)
			return -1;
		*p = '/';
	}
	if (mkdir(tmp, 0700) < 0 && errno != EEXIST)
		return -1;
	return 0;
}

static int FATCONFUNUSED
fatconfsave(FatConf *c)
{
	char tmp[PATH_MAX];
	struct stat st;
	FILE *fp;
	int ok;

	if (fatconfmkdirs(c->dir) < 0)
		return -1;
	if ((size_t)snprintf(tmp, sizeof tmp, "%s.tmp", c->path) >= sizeof tmp ||
	    !(fp = fopen(tmp, "w")))
		return -1;
	ok = fwrite(c->buf, 1, c->len, fp) == c->len;
	ok = fclose(fp) == 0 && ok;
	if (ok && !stat(c->path, &st) && S_ISREG(st.st_mode))
		chmod(tmp, st.st_mode & 07777);
	if (!ok || rename(tmp, c->path) < 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

/*
 * An exported fat binary ends with the payload, then the magic, then the
 * payload length as FATEMBEDLENLEN decimal digits, so the reader can find the
 * payload from the end of the file alone. The loader ignores the trailer, so
 * the file stays a working executable.
 */
static int FATCONFUNUSED
fatconfembedread(const char *exe, FatConf *c)
{
	char tail[FATEMBEDMAGICLEN + FATEMBEDLENLEN];
	size_t len, plen = 0, i;
	char *buf = NULL;
	FILE *fp;
	int ok = -1;

	memset(c, 0, sizeof *c);
	if (!(fp = fopen(exe, "rb")))
		return -1;
	if (fseek(fp, 0, SEEK_END) || (len = (size_t)ftell(fp)) < sizeof tail)
		goto done;
	if (fseek(fp, (long)(len - sizeof tail), SEEK_SET) ||
	    fread(tail, 1, sizeof tail, fp) != sizeof tail)
		goto done;
	if (memcmp(tail, FATEMBEDMAGIC, FATEMBEDMAGICLEN))
		goto done;
	for (i = 0; i < FATEMBEDLENLEN; i++)
		if (tail[FATEMBEDMAGICLEN + i] < '0' || tail[FATEMBEDMAGICLEN + i] > '9')
			goto done;
	plen = (size_t)strtoul(tail + FATEMBEDMAGICLEN, NULL, 10);
	if (!plen || plen > FATEMBEDMAX || plen + sizeof tail > len)
		goto done;
	if (fseek(fp, (long)(len - sizeof tail - plen), SEEK_SET))
		goto done;
	if (!(buf = malloc(plen + 1)))
		goto done;
	if (fread(buf, 1, plen, fp) != plen)
		goto done;
	buf[plen] = '\0';
	c->buf = buf;
	c->len = c->cap = plen;
	buf = NULL;
	memcpy(c->path, "<embedded>", sizeof "<embedded>");
	fatconfindex(c);
	ok = 0;
done:
	free(buf);
	fclose(fp);
	return ok;
}

/* Copy src to dst, then append the settings in c to dst. */
static int FATCONFUNUSED
fatconfembedwrite(const char *src, const char *dst, FatConf *c,
                  char *err, size_t errlen)
{
	char buf[FATEMBEDLENLEN + 1], block[64 * 1024];
	FILE *in = NULL, *out = NULL;
	size_t n;
	int ok = 0;

	if (c->len > FATEMBEDMAX) {
		snprintf(err, errlen, "settings are too large to embed");
		return -1;
	}
	if (!(in = fopen(src, "rb"))) {
		snprintf(err, errlen, "%s: %s", src, strerror(errno));
		return -1;
	}
	if (!(out = fopen(dst, "wb"))) {
		snprintf(err, errlen, "%s: %s", dst, strerror(errno));
		goto done;
	}
	while ((n = fread(block, 1, sizeof block, in)) > 0)
		if (fwrite(block, 1, n, out) != n) {
			snprintf(err, errlen, "%s", strerror(errno));
			goto done;
		}
	snprintf(buf, sizeof buf, "%0*d", FATEMBEDLENLEN, (int)c->len);
	if ((c->len && fwrite(c->buf, 1, c->len, out) != c->len) ||
	    fwrite(FATEMBEDMAGIC, 1, FATEMBEDMAGICLEN, out) != FATEMBEDMAGICLEN ||
	    fwrite(buf, 1, FATEMBEDLENLEN, out) != FATEMBEDLENLEN) {
		snprintf(err, errlen, "%s", strerror(errno));
		goto done;
	}
	ok = 1;
done:
	if (fclose(in) < 0)
		ok = 0;
	if (out && fclose(out) < 0)
		ok = 0;
	if (ok) {
		chmod(dst, 0755);
		return 0;
	}
	snprintf(err, errlen, "could not write %s", dst);
	unlink(dst);
	return -1;
}
#endif /* FATCONF_H */
