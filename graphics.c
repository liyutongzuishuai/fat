/* See LICENSE for license details. */
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/Xutil.h>
#include <png.h>
#include <zlib.h>

#define FAT_GRAPHICS_X11
#include "graphics.h"

#define MIN(a, b) ((a) < (b) ? (a) : (b))
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIB (1024u * 1024u)
#define MAX_DATA (64u * MIB)
#define MAX_DIM 8192u
#define MAX_EXTENT INT16_MAX
#define MAX_IMAGES 256u
#define MAX_PLACES 512u
#define BAD "EINVAL:Invalid graphics command"

typedef struct {
	uint32_t val[128];
	int32_t z;
	unsigned continuation;
} Command;
#define KEY(c, k) ((c)->val[(unsigned char)(k)])

typedef struct Image Image;
typedef struct Place Place;
typedef struct {
	Image *images;
	Place *places;
} ScreenData;

struct Image {
	Image *next;
	ScreenData *screen;
	uint64_t serial;
	uint32_t id, number;
	unsigned w, h, refs;
	Picture picture;
	XTransform transform;
};

struct Place {
	Place *next;
	Image *image;
	uint32_t id, cols, rows, dx, dy;
	unsigned sx, sy, sw, sh;
	int col, row, top, bottom;
	int32_t z;
};

typedef struct {
	int64_t x, y;
	int w, h;
} Rect;

static ScreenData screens[2], *screen = &screens[0];
static struct {
	Command command;
	unsigned char *data;
	size_t len, cap;
	int pending;
} upload;
static Display *dpy;
static Window window;
static XRenderPictFormat *argb;
static size_t quota, used;
static uint64_t serial;
static uint32_t nextid;
static unsigned nimages, nplaces;
static XErrorHandler formerhandler;
static unsigned long uploadserial;
static int uploaderror;

void
gfxinit(Display *display, Window win, size_t bytes)
{
	int major, minor;

	if (bytes && XRenderQueryVersion(display, &major, &minor) && (major > 0 || minor >= 6) &&
	    XRenderFindVisualFormat(display, DefaultVisual(display, DefaultScreen(display))))
		argb = XRenderFindStandardFormat(display, PictStandardARGB32);
	dpy = display;
	window = win;
	quota = MIN(bytes, MAX_DATA);
}

void
gfxcancel(void)
{
	free(upload.data);
	memset(&upload, 0, sizeof(upload));
}

static void
unplace(Place **link)
{
	Place *p = *link;

	*link = p->next;
	p->image->refs--;
	nplaces--;
	free(p);
}

static void
unimage(Image *image)
{
	Image **ilink = &image->screen->images;
	Place **plink = &image->screen->places;

	while (*plink) {
		if ((*plink)->image == image)
			unplace(plink);
		else
			plink = &(*plink)->next;
	}
	while (*ilink != image)
		ilink = &(*ilink)->next;
	*ilink = image->next;
	XRenderFreePicture(dpy, image->picture);
	used -= (size_t)image->w * image->h * 4;
	nimages--;
	free(image);
}

void
gfxscreen(int alternate)
{
	screen = &screens[!!alternate];
}

void
gfxclear(void)
{
	gfxcancel();
	while (screen->images)
		unimage(screen->images);
}

void
gfxreset(void)
{
	gfxscreen(1);
	gfxclear();
	gfxscreen(0);
	gfxclear();
}

static void
sweep(ScreenData *s)
{
	Image *i, *next;

	for (i = s->images; i; i = next) {
		next = i->next;
		if (!i->refs && !i->id)
			unimage(i);
	}
}

static Image *
lookup(ScreenData *s, uint32_t id, uint32_t number)
{
	Image *i;

	for (i = s->images; i; i = i->next)
		if (id ? i->id == id : number && i->number == number)
			return i;
	return NULL;
}

static int
makeroom(size_t size)
{
	int j, changed = 0;
	Image *i, *victim;

	while (used + size > quota || nimages >= MAX_IMAGES) {
		victim = NULL;
		for (j = 0; j < 2; j++)
			for (i = screens[j].images; i; i = i->next)
				if (!victim || (!i->refs && victim->refs) ||
				    (!!i->refs == !!victim->refs && i->serial < victim->serial))
					victim = i;
		if (!victim)
			break;
		changed |= victim->screen == screen && victim->refs > 0;
		unimage(victim);
	}
	return changed;
}

static void
reply(GfxResult *r, const Command *c, const char *status)
{
	uint32_t id = KEY(c, 'i'), number = KEY(c, 'I'), placement = KEY(c, 'p');
	char ids[64] = "";
	int n = 0;

	if ((!id && !number) || KEY(c, 'q') >= 2 || (KEY(c, 'q') == 1 && !strcmp(status, "OK")))
		return;
	if (id)
		n += snprintf(ids + n, sizeof(ids) - (size_t)n, "i=%" PRIu32, id);
	if (number)
		n += snprintf(ids + n, sizeof(ids) - (size_t)n, "%sI=%" PRIu32, n ? "," : "", number);
	if (placement)
		snprintf(ids + n, sizeof(ids) - (size_t)n, ",p=%" PRIu32, placement);
	snprintf(r->reply, sizeof(r->reply), "\033_G%s;%s\033\\", ids, status);
}

static int
control(Command *c, const char *s, size_t len)
{
	const char *end = s + len;
	unsigned char key;
	uint32_t value, digit;
	int negative;

	if (len > GFX_HEADER_SIZE)
		return 0;
	while (s < end) {
		if (end - s < 3 || s[1] != '=')
			return 0;
		key = (unsigned char)*s;
		s += 2;
		if (!((key >= 'a' && key <= 'z') || (key >= 'A' && key <= 'Z')))
			return 0;
		c->continuation += key != 'm' && key != 'q';
		switch (key) {
		case 'a': case 'd': case 't': case 'o': case 'e':
			value = (unsigned char)*s++;
			if (value < 0x21 || value > 0x7e || value == ',')
				return 0;
			break;
		default:
			negative = key == 'z' ? *s == '-' : (key == 'H' || key == 'V') && *s == '-';
			s += negative;
			if (s == end || *s < '0' || *s > '9')
				return 0;
			for (value = 0; s < end && *s >= '0' && *s <= '9'; s++) {
				digit = (unsigned)(*s - '0');
				if (value > (UINT32_MAX - digit) / 10)
					return 0;
				value = value * 10 + digit;
			}
			if (key == 'z') {
				if (value > (uint32_t)INT32_MAX + negative)
					return 0;
				c->z = negative ? (int32_t)-(int64_t)value : (int32_t)value;
			}
			break;
		}
		KEY(c, key) = value;
		if (s < end && (*s++ != ',' || s == end))
			return 0;
	}
	return KEY(c, 'm') <= 1 && KEY(c, 'q') <= 2 && !(KEY(c, 'i') && KEY(c, 'I'));
}

static int
base64(unsigned char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return 26 + c - 'a';
	if (c >= '0' && c <= '9') return 52 + c - '0';
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

static const char *
append(const char *s, size_t n, int more)
{
	unsigned char decoded[GFX_CHUNK_SIZE * 3 / 4], *p;
	size_t i, size = 0, raw = n, cap;
	unsigned bits = 0, accum = 0;
	int val;

	if (n > GFX_CHUNK_SIZE)
		return "E2BIG:Graphics chunk exceeds 4096 bytes";
	if (!more)
		while (raw && s[raw - 1] == '=')
			raw--;
	if ((more && n % 4) || raw % 4 == 1 ||
	    (raw != n && (n - raw > 2 || n % 4 || raw % 4 < 2)))
		return "EINVAL:Invalid base64 payload";
	for (i = 0; i < raw; i++) {
		if ((val = base64((unsigned char)s[i])) < 0)
			return "EINVAL:Invalid base64 payload";
		accum = (accum << 6) | (unsigned)val;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			decoded[size++] = accum >> bits;
		}
	}
	if (bits && (accum & ((1u << bits) - 1)))
		return "EINVAL:Invalid base64 payload";
	if (size > quota - upload.len)
		return "E2BIG:Graphics transfer exceeds image quota";
	if (!size)
		return NULL;
	if (upload.len + size > upload.cap) {
		cap = MAX(upload.len + size, MIN(quota, upload.cap * 2));
		p = realloc(upload.data, cap);
		if (!p)
			return "ENOMEM:Cannot allocate graphics data";
		upload.data = p;
		upload.cap = cap;
	}
	memcpy(upload.data + upload.len, decoded, size);
	upload.len += size;
	return NULL;
}

static int
fits(unsigned w, unsigned h)
{
	return w && h && w <= MAX_DIM && h <= MAX_DIM && (size_t)w * h <= quota / 4;
}

static const char *
decode(const Command *c, unsigned *w, unsigned *h, unsigned *bpp,
       unsigned char **pixels)
{
	unsigned fmt = KEY(c, 'f');
	unsigned char *data = upload.data, *buf = NULL;
	size_t len = upload.len, need;
	uLongf inflated;
	png_image png = {.version = PNG_IMAGE_VERSION};
	const char *err = NULL;

	*w = KEY(c, 's');
	*h = KEY(c, 'v');
	*bpp = fmt == 24 ? 3 : 4;
	if (!len)
		return "ENODATA:Missing image data";
	if (fmt == 100) {
		need = KEY(c, 'S');
	} else {
		if (!fits(*w, *h))
			return "E2BIG:Invalid or excessive image dimensions";
		need = (size_t)*w * *h * *bpp;
	}
	if (KEY(c, 'o') == 'z') {
		if (!need || need > quota)
			return "E2BIG:Invalid decompressed data size";
		buf = malloc(need);
		if (!buf)
			return "ENOMEM:Cannot allocate image data";
		inflated = need;
		if (uncompress(buf, &inflated, data, len) != Z_OK || inflated != need) {
			free(buf);
			return "EINVAL:Invalid compressed data";
		}
		data = buf;
		len = inflated;
	}
	if (fmt == 100) {
		if (!png_image_begin_read_from_memory(&png, data, len)) {
			err = "EINVAL:Invalid PNG image";
		} else if (!fits(png.width, png.height)) {
			err = "E2BIG:PNG exceeds image quota";
		} else {
			png.format = PNG_FORMAT_RGBA;
			*pixels = malloc(PNG_IMAGE_SIZE(png));
			*w = png.width;
			*h = png.height;
			if (!*pixels) {
				err = "ENOMEM:Cannot allocate PNG pixels";
			} else if (!png_image_finish_read(&png, NULL, *pixels, 0, NULL)) {
				free(*pixels);
				err = "EINVAL:Invalid PNG pixels";
			}
		}
		png_image_free(&png);
		free(buf);
		return err;
	}
	if (len != need) {
		free(buf);
		return "EINVAL:Raw image size does not match dimensions";
	}
	*pixels = data;
	return NULL;
}

static int
pixmaperror(Display *display, XErrorEvent *event)
{
	if (display != dpy || event->serial < uploadserial)
		return formerhandler ? formerhandler(display, event) : 0;
	uploaderror = 1;
	return 0;
}

static Picture
pixmap(unsigned w, unsigned h, unsigned bpp, const unsigned char *rgba)
{
	XImage *x;
	Pixmap pix;
	Picture pic;
	GC gc;
	unsigned row, col, a, r, g, b;
	unsigned char *out;
	int little;

	x = XCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)), 32, ZPixmap,
	                 0, NULL, w, h, 32, 0);
	if (!x)
		return None;
	if (x->bits_per_pixel != 32 || !(x->data = malloc((size_t)x->bytes_per_line * h))) {
		XDestroyImage(x);
		return None;
	}
	little = x->byte_order == LSBFirst;
	for (row = 0; row < h; row++) {
		out = (unsigned char *)x->data + (size_t)x->bytes_per_line * row;
		for (col = 0; col < w; col++, out += 4, rgba += bpp) {
			a = bpp == 4 ? rgba[3] : 255;
			r = (rgba[0] * a + 127) / 255;
			g = (rgba[1] * a + 127) / 255;
			b = (rgba[2] * a + 127) / 255;
			out[0] = little ? b : a;
			out[1] = little ? g : r;
			out[2] = little ? r : g;
			out[3] = little ? a : b;
		}
	}
	/* X resource IDs are returned before the server validates the requests. */
	uploaderror = 0;
	uploadserial = NextRequest(dpy);
	formerhandler = XSetErrorHandler(pixmaperror);
	pix = XCreatePixmap(dpy, window, w, h, 32);
	gc = XCreateGC(dpy, pix, 0, NULL);
	pic = None;
	if (gc) {
		XPutImage(dpy, pix, gc, x, 0, 0, 0, 0, w, h);
		XFreeGC(dpy, gc);
		pic = XRenderCreatePicture(dpy, pix, argb, 0, NULL);
	}
	XDestroyImage(x);
	XFreePixmap(dpy, pix);
	XSync(dpy, False);
	if (uploaderror && pic) {
		XRenderFreePicture(dpy, pic);
		XSync(dpy, False);
		pic = None;
	}
	XSetErrorHandler(formerhandler);
	return pic;
}

static Rect
rect(const Place *p, GfxGrid g)
{
	int dx = MIN(p->dx, (unsigned)g.cw - 1), dy = MIN(p->dy, (unsigned)g.ch - 1);
	int64_t w = p->cols ? (int64_t)p->cols * g.cw - dx : p->sw;
	int64_t h = p->rows ? (int64_t)p->rows * g.ch - dy : p->sh;

	w = MIN(w, MAX_EXTENT);
	h = MIN(h, MAX_EXTENT);
	if (p->cols && !p->rows)
		h = MAX(1, w * p->sh / p->sw);
	if (p->rows && !p->cols)
		w = MAX(1, h * p->sw / p->sh);
	return (Rect){(int64_t)p->col * g.cw + dx, (int64_t)p->row * g.ch + dy,
	              MIN(w, MAX_EXTENT), MIN(h, MAX_EXTENT)};
}

static const char *
prepareplace(Place *p, const Command *c, Image *i, int x, int y)
{
	*p = (Place){.image = i, .id = i->id || i->number ? KEY(c, 'p') : 0,
	             .z = c->z, .col = x, .row = y, .top = INT_MIN, .bottom = INT_MAX,
	             .cols = KEY(c, 'c'), .rows = KEY(c, 'r'),
	             .dx = KEY(c, 'X'), .dy = KEY(c, 'Y'),
	             .sx = KEY(c, 'x'), .sy = KEY(c, 'y'), .sw = KEY(c, 'w'), .sh = KEY(c, 'h')};
	if (p->sx >= i->w || p->sy >= i->h)
		return "EINVAL:Invalid source rectangle";
	p->sw = p->sw ? MIN(p->sw, i->w - p->sx) : i->w - p->sx;
	p->sh = p->sh ? MIN(p->sh, i->h - p->sy) : i->h - p->sy;
	return NULL;
}

static void
installplace(GfxResult *r, const Command *c, Place *p, GfxGrid g)
{
	Image *i = p->image;
	Place **link;
	Rect box;

	for (link = &screen->places; *link; link = &(*link)->next)
		if ((*link)->z > p->z || ((*link)->z == p->z && (*link)->image->id > i->id))
			break;
	p->next = *link;
	*link = p;
	i->refs++;
	nplaces++;
	r->changed = 1;
	if (!KEY(c, 'C')) {
		box = rect(p, g);
		r->cols = p->cols ? MIN(p->cols, (unsigned)g.cols) :
		    (box.w + box.x % g.cw + g.cw - 1) / g.cw;
		r->rows = p->rows ? MIN(p->rows, (unsigned)g.rows) :
		    (box.h + box.y % g.ch + g.ch - 1) / g.ch;
	}
}

static const char *
place(GfxResult *r, const Command *c, Image *i, GfxGrid g, int x, int y)
{
	Place p, *node, **link;
	const char *err = prepareplace(&p, c, i, x, y);

	if (err)
		return err;
	for (link = &screen->places; *link; link = &(*link)->next)
		if ((*link)->image == i && p.id && (*link)->id == p.id)
			break;
	if (nplaces >= MAX_PLACES && !*link)
		return "ENOSPC:Too many image placements";
	if (!(node = malloc(sizeof(*node))))
		return "ENOMEM:Cannot allocate image placement";
	if (*link)
		unplace(link);
	*node = p;
	installplace(r, c, node, g);
	return NULL;
}

static int
intersects(const Place *p, GfxGrid g, int64_t x, int64_t y)
{
	Rect b = rect(p, g);
	int64_t x1 = 0, x2 = (int64_t)g.cols * g.cw;
	int64_t y1 = MAX(p->top, 0), y2 = MIN(p->bottom, g.rows);

	if (x >= 0) {
		x1 = x * g.cw;
		x2 = MIN(x2, x1 + g.cw);
	}
	if (y >= 0) {
		y1 = MAX(y1, y);
		y2 = MIN(y2, y + 1);
	}
	return x1 < x2 && y1 < y2 && b.x < x2 && b.x + b.w > x1 &&
	       b.y < y2 * g.ch && b.y + b.h > y1 * g.ch;
}

static const char *
erase(GfxResult *r, const Command *c, GfxGrid g, int cx, int cy)
{
	unsigned mode = KEY(c, 'd');
	int hard = mode >= 'A' && mode <= 'Z', match, removed;
	int64_t x = KEY(c, 'x'), y = KEY(c, 'y');
	Image *i, *next, *named;
	Place *p, **link;

	if (hard)
		mode += 'a' - 'A';
	if (mode && !strchr("aincpqrxyz", (int)mode))
		return "ENOTSUP:Unsupported graphics delete selector";
	named = lookup(screen, KEY(c, 'i'), KEY(c, 'I'));
	for (i = screen->images; i; i = next) {
		next = i->next;
		removed = 0;
		for (link = &screen->places; (p = *link);) {
			if (p->image != i) {
				link = &p->next;
				continue;
			}
			switch (mode) {
			case 'i': case 'n':
				match = i == named && (!KEY(c, 'p') || p->id == KEY(c, 'p'));
				break;
			case 'r': match = i->id && x <= i->id && i->id <= y; break;
			case 'c': match = intersects(p, g, cx, cy); break;
			case 'p': case 'q':
				match = x && y && intersects(p, g, x - 1, y - 1) && (mode != 'q' || p->z == c->z);
				break;
			case 'x': match = x && intersects(p, g, x - 1, -1); break;
			case 'y': match = y && intersects(p, g, -1, y - 1); break;
			case 'z': match = p->z == c->z; break;
			default: match = intersects(p, g, -1, -1); break;
			}
			if (match) {
				unplace(link);
				removed = r->changed = 1;
			} else {
				link = &p->next;
			}
		}
		if (!i->refs && (!i->id || (hard && (removed ||
		    ((mode == 'i' || mode == 'n') && !KEY(c, 'p') && i == named) ||
		    (mode == 'r' && i->id && x <= i->id && i->id <= y)))))
			unimage(i);
	}
	return NULL;
}

GfxResult
gfxcommand(const char *s, size_t len, int truncated, GfxGrid g, int cx, int cy)
{
	GfxResult result = {0};
	Command cmd = {0};
	const char *sep = memchr(s, ';', len), *err = NULL;
	unsigned act, fmt, w, h, bpp;
	unsigned char *pixels;
	Image *i, *old;
	Place placement, *node = NULL;
	Picture picture = None;
	int quiet, more;

	if (!control(&cmd, s, sep ? (size_t)(sep - s) : len)) {
		if (upload.pending && !KEY(&cmd, 'i') && !KEY(&cmd, 'I'))
			cmd = upload.command;
		err = BAD;
		goto done;
	}
	more = KEY(&cmd, 'm');
	if (upload.pending && !cmd.continuation) {
		quiet = KEY(&cmd, 'q');
		cmd = upload.command;
		if (quiet)
			KEY(&cmd, 'q') = quiet;
	} else {
		gfxcancel();
	}
	if (truncated) {
		err = "E2BIG:Invalid or oversized graphics APC";
		goto done;
	}
	act = KEY(&cmd, 'a') ? KEY(&cmd, 'a') : 't';
	fmt = KEY(&cmd, 'f') ? KEY(&cmd, 'f') : 32;
	KEY(&cmd, 'f') = fmt;
	if (!argb || !g.cw || !g.ch) {
		err = "ENOTSUP:Graphics not available on this display";
		goto done;
	}
	if (KEY(&cmd, 'e') || KEY(&cmd, 'U') || KEY(&cmd, 'P') || KEY(&cmd, 'Q') ||
	    KEY(&cmd, 'H') || KEY(&cmd, 'V')) {
		err = "ENOTSUP:Unsupported graphics extension";
		goto done;
	}
	switch (act) {
	case 'd':
		err = erase(&result, &cmd, g, cx, cy);
		if (err)
			goto done;
		return result;
	case 'p':
		i = lookup(screen, KEY(&cmd, 'i'), KEY(&cmd, 'I'));
		if (i) {
			if (KEY(&cmd, 'I'))
				KEY(&cmd, 'i') = i->id;
			err = place(&result, &cmd, i, g, cx, cy);
		} else {
			err = "ENOENT:Image not found";
		}
		goto done;
	case 't': case 'T': case 'q':
		break;
	default:
		err = "ENOTSUP:Unsupported graphics action";
		goto done;
	}
	if (KEY(&cmd, 't') && KEY(&cmd, 't') != 'd') {
		err = "EBADF:Only direct graphics transfers are supported";
		goto done;
	}
	if ((fmt != 24 && fmt != 32 && fmt != 100) || (KEY(&cmd, 'o') && KEY(&cmd, 'o') != 'z')) {
		err = "ENOTSUP:Unsupported graphics format";
		goto done;
	}
	if (fmt != 100 && !fits(KEY(&cmd, 's'), KEY(&cmd, 'v'))) {
		err = "E2BIG:Invalid or excessive image dimensions";
		goto done;
	}
	if (sep)
		err = append(sep + 1, len - (size_t)(sep + 1 - s), more);
	if (err)
		goto done;
	if (more) {
		upload.pending = 1;
		upload.command = cmd;
		return result;
	}
	err = decode(&cmd, &w, &h, &bpp, &pixels);
	if (err)
		goto done;
	if (act == 'q' || (act == 't' && !KEY(&cmd, 'i') && !KEY(&cmd, 'I'))) {
		if (pixels != upload.data)
			free(pixels);
		goto done;
	}
	i = calloc(1, sizeof(*i));
	old = lookup(screen, KEY(&cmd, 'i'), 0);
	if (!i) {
		err = "ENOMEM:Cannot allocate image";
	} else {
		i->id = KEY(&cmd, 'i');
		i->number = KEY(&cmd, 'I');
		i->w = w;
		i->h = h;
		if (act == 'T') {
			err = prepareplace(&placement, &cmd, i, cx, cy);
			if (!err && nplaces >= MAX_PLACES && (!old || !old->refs))
				err = "ENOSPC:Too many image placements";
			if (!err && !(node = malloc(sizeof(*node))))
				err = "ENOMEM:Cannot allocate image placement";
		}
		if (!err && !(picture = pixmap(w, h, bpp, pixels)))
			err = "ENOMEM:Cannot allocate image pixmap";
	}
	if (pixels != upload.data)
		free(pixels);
	if (err) {
		free(node);
		free(i);
		goto done;
	}
	if (old) {
		result.changed = old->refs > 0;
		unimage(old);
	}
	result.changed |= makeroom((size_t)w * h * 4);
	if (i->number) {
		do {
			if (!++nextid)
				++nextid;
		} while (lookup(screen, nextid, 0));
		KEY(&cmd, 'i') = i->id = nextid;
	}
	i->next = screen->images;
	i->screen = screen;
	i->serial = ++serial;
	i->picture = picture;
	i->transform = (XTransform){{{65536, 0, 0}, {0, 65536, 0}, {0, 0, 65536}}};
	screen->images = i;
	nimages++;
	used += (size_t)w * h * 4;
	if (node) {
		*node = placement;
		installplace(&result, &cmd, node, g);
	}
done:
	gfxcancel();
	reply(&result, &cmd, err ? err : "OK");
	return result;
}

static void
shift(Place *p, int delta)
{
	p->row += delta;
	if (p->top != INT_MIN)
		p->top += delta;
	if (p->bottom != INT_MAX)
		p->bottom += delta;
}

void
gfxscroll(GfxGrid g, int top, int bottom, int delta)
{
	Place *p, **link = &screen->places;
	Rect b;

	if (!delta || !*link)
		return;
	for (; (p = *link);) {
		b = rect(p, g);
		if ((top == 0 && bottom == g.rows - 1) ||
		    (MAX(b.y, (int64_t)p->top * g.ch) >= (int64_t)top * g.ch &&
		     MIN(b.y + b.h, (int64_t)p->bottom * g.ch) <= (int64_t)(bottom + 1) * g.ch)) {
			shift(p, delta);
			if (delta < 0)
				p->top = MAX(p->top, top);
			else
				p->bottom = MIN(p->bottom, bottom + 1);
			b = rect(p, g);
			if (p->top >= p->bottom || b.y >= (int64_t)p->bottom * g.ch ||
			    b.y + b.h <= (int64_t)p->top * g.ch) {
				unplace(link);
				continue;
			}
		}
		link = &p->next;
	}
	sweep(screen);
}

void
gfxresize(GfxGrid g, int slide)
{
	Place *p, **link;
	Rect b;
	int j;

	if (!g.cw || !g.ch)
		return;
	for (j = 0; j < 2; j++) {
		for (link = &screens[j].places; (p = *link);) {
			shift(p, -slide);
			b = rect(p, g);
			if (b.y + b.h <= 0 || p->bottom <= 0 || b.y >= (int64_t)g.rows * g.ch) {
				unplace(link);
				continue;
			}
			if (slide && p->row < 0)
				p->top = MAX(p->top, 0);
			link = &p->next;
		}
		sweep(&screens[j]);
	}
}

static unsigned
layer(int32_t z)
{
	return z < INT32_MIN / 2 ? GFX_BACK : z < 0 ? GFX_MID : GFX_FRONT;
}

unsigned
gfxlayers(GfxGrid g, int row)
{
	Place *p;
	unsigned mask = 0;

	for (p = screen->places; p; p = p->next)
		if (intersects(p, g, -1, row))
			mask |= layer(p->z);
	return mask;
}

void
gfxdraw(Picture dst, GfxGrid g, int border, int row, unsigned wanted)
{
	Place *p;
	Rect b;
	int64_t x, y, x2, y2;
	XTransform matrix;
	int top = row * g.ch;

	for (p = screen->places; p; p = p->next) {
		if (layer(p->z) != wanted || row < p->top || row >= p->bottom)
			continue;
		b = rect(p, g);
		x = MAX(b.x, 0);
		y = MAX(b.y, top);
		x2 = MIN(b.x + b.w, (int64_t)g.cols * g.cw);
		y2 = MIN(b.y + b.h, (int64_t)top + g.ch);
		if (x >= x2 || y >= y2)
			continue;
		matrix = (XTransform){{
			{XDoubleToFixed((double)p->sw / b.w), 0, p->sx * 65536},
			{0, XDoubleToFixed((double)p->sh / b.h), p->sy * 65536},
			{0, 0, 65536},
		}};
		if (memcmp(&p->image->transform, &matrix, sizeof(matrix))) {
			XRenderSetPictureTransform(dpy, p->image->picture, &matrix);
			p->image->transform = matrix;
		}
		XRenderComposite(dpy, PictOpOver, p->image->picture, None, dst,
		                 x - b.x, y - b.y, 0, 0, border + x, border + y, x2 - x, y2 - y);
	}
}
