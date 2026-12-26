/* See LICENSE for license details. */
#include <errno.h>
#include <math.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <libgen.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/XF86keysym.h>
#include <X11/Xft/Xft.h>
#include <X11/XKBlib.h>

char *argv0;
#include "arg.h"
#include "st.h"
#include "win.h"
#define FAT_GRAPHICS_X11
#include "graphics.h"
#include "trail.h"
#include "icon.h"

/* types used in config.h */
typedef struct {
	uint mod;
	KeySym keysym;
	void (*func)(const Arg *);
	const Arg arg;
} Shortcut;

typedef struct {
	uint mod;
	uint button;
	void (*func)(const Arg *);
	const Arg arg;
	uint  release;
} MouseShortcut;

typedef struct {
	KeySym k;
	uint mask;
	char *s;
	/* three-valued logic variables: 0 indifferent, 1 on, -1 off */
	signed char appkey;    /* application keypad */
	signed char appcursor; /* application cursor */
} Key;

/* X modifiers */
#define XK_ANY_MOD    UINT_MAX
#define XK_NO_MOD     0
#define XK_SWITCH_MOD (1<<13|1<<14)

/* function definitions used in config.h */
static void clipcopy(const Arg *);
static void clippaste(const Arg *);
static void numlock(const Arg *);
static void selpaste(const Arg *);
static void zoom(const Arg *);
static void zoomabs(const Arg *);
static void zoomreset(const Arg *);
static void scrollpage(const Arg *);
static void scrollwheel(const Arg *);
static void newterminal(const Arg *);
static void trailadjust(const Arg *);
static void trailreach(const Arg *);

/* config.h for applying patches and the configuration. */
#include "config.h"
#include "fatconf.h"

/* XEMBED messages */
#define XEMBED_FOCUS_IN  4
#define XEMBED_FOCUS_OUT 5

/* macros */
#define IS_SET(flag)		((win.mode & (flag)) != 0)
#define TRUERED(x)		(((x) & 0xff0000) >> 8)
#define TRUEGREEN(x)		(((x) & 0xff00))
#define TRUEBLUE(x)		(((x) & 0xff) << 8)

typedef XftDraw *Draw;
typedef XftColor Color;
typedef XftGlyphFontSpec GlyphFontSpec;

enum draw_pass {
	PASS_BG = 1, PASS_TEXT = 2, PASS_DEFAULT = 4,
	PASS_ALL = PASS_BG | PASS_TEXT | PASS_DEFAULT,
};

/* Purely graphic info */
typedef struct {
	int tw, th; /* tty width and height */
	int w, h; /* window width and height */
	int ch; /* char height */
	int cw; /* char width  */
	int mode; /* window state/mode flags */
	int cursor; /* cursor style */
} TermWindow;

typedef struct {
	Display *dpy;
	Colormap cmap;
	Window win;
	Drawable buf;
	GlyphFontSpec *specbuf; /* font spec buffer used for rendering */
	Atom xembed, wmdeletewin, netwmname, netwmiconname, netwmpid;
	struct {
		XIM xim;
		XIC xic;
		XPoint spot;
		XVaNestedList spotlist;
	} ime;
	Draw draw;
	Visual *vis;
	XRenderPictFormat *format;
	XSetWindowAttributes attrs;
	int scr, depth, xwayland;
	int isfixed; /* is fixed geometry? */
	int l, t; /* left and top offset */
	int gm; /* geometry mask */
} XWindow;

typedef struct {
	Atom xtarget;
	char *primary, *clipboard;
	struct timespec tclick1;
	struct timespec tclick2;
} XSelection;

/* Font structure */
#define Font Font_
typedef struct {
	int height;
	int width;
	int ascent;
	int descent;
	int badslant;
	int badweight;
	short lbearing;
	short rbearing;
	XftFont *match;
	FcFontSet *set;
	FcPattern *pattern;
} Font;

/* Drawing Context */
typedef struct {
	Color *col;
	size_t collen;
	unsigned long background;
	Font font, bfont, ifont, ibfont;
	GC gc;
} DC;

static inline ushort sixd_to_16bit(int);
static int xmakeglyphfontspecs(XftGlyphFontSpec *, const Glyph *, int, int, int);
static void xdrawglyphfontspecs(const XftGlyphFontSpec *, Glyph, int, int, int, int, XRenderColor *);
static void xdrawruns(Line, int, int, int, int, int);
static void xtrailpaint(int);
static void xtrailframe(double);
static void xtrailmaskinit(void);
static void trailcommit(void);
static void xtrailconfigsave(void);
static double xclock(void);
static void xdrawglyph(Glyph, int, int, XRenderColor *);
static void xclear(int, int, int, int);
static int xgeommasktogravity(int);
static int ximopen(Display *);
static void ximdetect(void);
static void xicfilterevents(void);
static void ximinstantiate(Display *, XPointer, XPointer);
static void ximdestroy(XIM, XPointer, XPointer);
static int xicdestroy(XIC, XPointer, XPointer);
static void xinit(void);
static void xvisual(void);
static void xundecorate(void);
static unsigned long xbgpixel(const Color *);
static void xupdatebg(void);
static void xbgrect(const Color *, int, int, int, int, int);
static void xgrayscale(FcPattern *);
static void cresize(int, int);
static void xresize(int, int);
static void xhints(void);
static void xseticon(void);
static int xloadcolor(int, const char *, Color *);
static int xloadfont(Font *, FcPattern *);
static void xloadfonts(const char *, double);
static void xunloadfont(Font *);
static void xunloadfonts(void);
static void xsetenv(void);
static void xseturgency(int);
static int evcol(XEvent *);
static int evrow(XEvent *);

static void expose(XEvent *);
static void visibility(XEvent *);
static void unmap(XEvent *);
static void kpress(XEvent *);
static void cmessage(XEvent *);
static void resize(XEvent *);
static void focus(XEvent *);
static uint buttonmask(uint);
static int mouseaction(XEvent *, uint);
static void brelease(XEvent *);
static void bpress(XEvent *);
static void bmotion(XEvent *);
static void propnotify(XEvent *);
static void selnotify(XEvent *);
static void selclear_(XEvent *);
static void selrequest(XEvent *);
static void setsel(char *, Time);
static void mousesel(XEvent *, int);
static int mouseseltype(uint);
static void autoscrolltick(double);
static void mousereport(XEvent *);
static char *kmap(KeySym, uint);
static int match(uint, uint);

static void run(void);
static void usage(void);

static void (*handler[LASTEvent])(XEvent *) = {
	[KeyPress] = kpress,
	[ClientMessage] = cmessage,
	[ConfigureNotify] = resize,
	[VisibilityNotify] = visibility,
	[UnmapNotify] = unmap,
	[Expose] = expose,
	[FocusIn] = focus,
	[FocusOut] = focus,
	[MotionNotify] = bmotion,
	[ButtonPress] = bpress,
	[ButtonRelease] = brelease,
/*
 * Uncomment if you want the selection to disappear when you select something
 * different in another window.
 */
/*	[SelectionClear] = selclear_, */
	[SelectionNotify] = selnotify,
/*
 * PropertyNotify is only turned on when there is some INCR transfer happening
 * for the selection retrieval.
 */
	[PropertyNotify] = propnotify,
	[SelectionRequest] = selrequest,
};

/* Globals */
static DC dc;
static XWindow xw;
static XSelection xsel;
static TermWindow win;
static Trail trail;
static double trailnext = -1.;
static Pixmap trailbackup;
static int backupw, backuph;
static XRenderPictFormat *trailmask;
static XRenderColor trailcolor;
static int cursorcx, cursorcy;
static XRectangle traildamage;
static uint traildisable; /* -N turned the trail off for this window only */
/* Upper bound on the trail's reach in pixels, so a large cursortrailcells
 * cannot turn one frame into a full-window repaint. */
#define TRAIL_MAX_PIXELS 4096.

/* Font Ring Cache */
enum {
	FRC_NORMAL,
	FRC_ITALIC,
	FRC_BOLD,
	FRC_ITALICBOLD
};

typedef struct {
	XftFont *font;
	int flags;
	Rune unicodep;
} Fontcache;

/* Fontcache is an array now. A new font will be appended to the array. */
static Fontcache *frc = NULL;
static int frclen = 0;
static int frccap = 0;
static char *usedfont = NULL;
static double usedfontsize = 0;
static double fontdpi = 96;
static double defaultfontsize = 0;

static char *opt_class = NULL;
static char **opt_cmd  = NULL;
static char *opt_embed = NULL;
static char *opt_font  = NULL;
static char *opt_io    = NULL;
static char *opt_line  = NULL;
static char *opt_name  = NULL;
static char *opt_title = NULL;
static int opt_alpha = 0;       /* -A was given, so it outranks the store */
static FatConf settings;        /* $XDG_CONFIG_HOME/fat/config */
static FatConf embedded;        /* settings appended to this executable */
static char *confcolor[LEN(colorname)]; /* colour names in effect */

static uint buttons; /* bit field of pressed buttons */
/* Selecting beyond the window's top or bottom edge scrolls the history while
 * the button stays down, so a copy can span more than one screen. */
#define AUTOSCROLL_MS 40.
static int autoscroll;          /* -1 up, +1 down, 0 idle */
static int autoscrollcol;       /* column the selection is dragged at */
static int autoscrolltype;      /* SEL_REGULAR, SEL_RECTANGULAR, ... */
static double autoscrollat = -1.;

void
clipcopy(const Arg *dummy)
{
	Atom clipboard;

	free(xsel.clipboard);
	xsel.clipboard = NULL;

	if (xsel.primary != NULL) {
		xsel.clipboard = xstrdup(xsel.primary);
		clipboard = XInternAtom(xw.dpy, "CLIPBOARD", 0);
		XSetSelectionOwner(xw.dpy, clipboard, xw.win, CurrentTime);
	}
}

void
clippaste(const Arg *dummy)
{
	Atom clipboard;

	clipboard = XInternAtom(xw.dpy, "CLIPBOARD", 0);
	XConvertSelection(xw.dpy, clipboard, xsel.xtarget, clipboard,
			xw.win, CurrentTime);
}

void
selpaste(const Arg *dummy)
{
	XConvertSelection(xw.dpy, XA_PRIMARY, xsel.xtarget, XA_PRIMARY,
			xw.win, CurrentTime);
}

void
numlock(const Arg *dummy)
{
	win.mode ^= MODE_NUMLOCK;
}

void
zoom(const Arg *arg)
{
	Arg larg;

	larg.f = usedfontsize + arg->f * fontstep * fontdpi / 72.0;
	zoomabs(&larg);
}

void
zoomabs(const Arg *arg)
{
	if (!BETWEEN(arg->f, 2, 512))
		return;
	xunloadfonts();
	xloadfonts(usedfont, arg->f);
	cresize(0, 0);
	redraw();
	xhints();
}

void
zoomreset(const Arg *arg)
{
	Arg larg;

	if (defaultfontsize > 0) {
		larg.f = defaultfontsize;
		zoomabs(&larg);
	}
}

static void
scrollpage(const Arg *arg)
{
	tscrollback(arg->i * tviewheight());
}

static void
scrollwheel(const Arg *arg)
{
	char seq[] = "\033[A";
	int i;

	if (!wheelscroll)
		return;
	if (!tisalt()) {
		tscrollback(arg->i * wheelscroll);
		return;
	}
	if (!IS_SET(MODE_ALTSCROLL))
		return;
	seq[1] = IS_SET(MODE_APPCURSOR) ? 'O' : '[';
	seq[2] = arg->i > 0 ? 'A' : 'B';
	for (i = 0; i < wheelscroll; i++)
		ttywrite(seq, sizeof(seq) - 1, 0);
}

static void
newterminal(const Arg *arg)
{
	char cwd[PATH_MAX], path[PATH_MAX], alpha[32];
	char *prog = argv0, *args[12];
	pid_t child;
	int n = 0;

	(void)arg;
#ifdef __linux__
	if (access("/proc/self/exe", X_OK) == 0)
		prog = "/proc/self/exe";
	else
#endif
	if (strchr(argv0, '/') && realpath(argv0, path))
		prog = path;
	if (ttycwd(cwd, sizeof(cwd)) < 0)
		cwd[0] = 0;
	snprintf(alpha, sizeof(alpha), "%.6g", backgroundopacity);
	args[n++] = argv0;
	args[n++] = "-A";
	args[n++] = alpha;
	if (opt_font) {
		args[n++] = "-f";
		args[n++] = opt_font;
	}
	if (opt_class) {
		args[n++] = "-c";
		args[n++] = opt_class;
	}
	if (opt_name) {
		args[n++] = "-n";
		args[n++] = opt_name;
	}
	if (!cursortrailms || !cursortrailcells || traildisable)
		args[n++] = "-N";
	args[n] = NULL;

	/* Detach the new terminal from this window's PTY and child lifetime. */
	child = fork();
	if (child < 0) {
		perror("fat: fork");
	} else if (child == 0) {
		if (fork() != 0)
			_exit(0);
		close(ConnectionNumber(xw.dpy));
		setsid();
		if (*cwd && chdir(cwd) < 0)
			perror("fat: chdir");
		execvp(prog, args);
		perror("fat: exec");
		_exit(127);
	} else {
		while (waitpid(child, NULL, 0) < 0 && errno == EINTR)
			;
	}
}

int
evcol(XEvent *e)
{
	int x = e->xbutton.x - borderpx;
	LIMIT(x, 0, win.tw - 1);
	return x / win.cw;
}

int
evrow(XEvent *e)
{
	int y = e->xbutton.y - borderpx;
	LIMIT(y, 0, win.th - 1);
	return y / win.ch;
}

static int
mouseseltype(uint state)
{
	int type, seltype = SEL_REGULAR;

	state &= ~(Button1Mask | forcemousemod);
	for (type = 1; type < LEN(selmasks); ++type) {
		if (match(selmasks[type], state)) {
			seltype = type;
			break;
		}
	}
	return seltype;
}

void
mousesel(XEvent *e, int done)
{
	int seltype = mouseseltype(e->xbutton.state);

	selextend(evcol(e), evrow(e), seltype, done);
	if (done)
		setsel(getsel(), e->xbutton.time);
}

void
mousereport(XEvent *e)
{
	int len, btn, code;
	int x = evcol(e), y = evrow(e);
	int state = e->xbutton.state;
	char buf[40];
	static int ox, oy;

	if (e->type == MotionNotify) {
		if (x == ox && y == oy)
			return;
		if (!IS_SET(MODE_MOUSEMOTION) && !IS_SET(MODE_MOUSEMANY))
			return;
		/* MODE_MOUSEMOTION: no reporting if no button is pressed */
		if (IS_SET(MODE_MOUSEMOTION) && buttons == 0)
			return;
		/* Set btn to lowest-numbered pressed button, or 12 if no
		 * buttons are pressed. */
		for (btn = 1; btn <= 11 && !(buttons & (1<<(btn-1))); btn++)
			;
		code = 32;
	} else {
		btn = e->xbutton.button;
		/* Only buttons 1 through 11 can be encoded */
		if (btn < 1 || btn > 11)
			return;
		if (e->type == ButtonRelease) {
			/* MODE_MOUSEX10: no button release reporting */
			if (IS_SET(MODE_MOUSEX10))
				return;
			/* Don't send release events for the scroll wheel */
			if (btn == 4 || btn == 5)
				return;
		}
		code = 0;
	}

	ox = x;
	oy = y;

	/* Encode btn into code. If no button is pressed for a motion event in
	 * MODE_MOUSEMANY, then encode it as a release. */
	if ((!IS_SET(MODE_MOUSESGR) && e->type == ButtonRelease) || btn == 12)
		code += 3;
	else if (btn >= 8)
		code += 128 + btn - 8;
	else if (btn >= 4)
		code += 64 + btn - 4;
	else
		code += btn - 1;

	if (!IS_SET(MODE_MOUSEX10)) {
		code += ((state & ShiftMask  ) ?  4 : 0)
		      + ((state & Mod1Mask   ) ?  8 : 0) /* meta key: alt */
		      + ((state & ControlMask) ? 16 : 0);
	}

	if (IS_SET(MODE_MOUSESGR)) {
		len = snprintf(buf, sizeof(buf), "\033[<%d;%d;%d%c",
				code, x+1, y+1,
				e->type == ButtonRelease ? 'm' : 'M');
	} else if (x < 223 && y < 223) {
		len = snprintf(buf, sizeof(buf), "\033[M%c%c%c",
				32+code, 32+x+1, 32+y+1);
	} else {
		return;
	}

	ttywrite(buf, len, 0);
}

uint
buttonmask(uint button)
{
	return button == Button1 ? Button1Mask
	     : button == Button2 ? Button2Mask
	     : button == Button3 ? Button3Mask
	     : button == Button4 ? Button4Mask
	     : button == Button5 ? Button5Mask
	     : 0;
}

int
mouseaction(XEvent *e, uint release)
{
	MouseShortcut *ms;

	/* ignore Button<N>mask for Button<N> - it's set on release */
	uint state = e->xbutton.state & ~buttonmask(e->xbutton.button);

	for (ms = mshortcuts; ms < mshortcuts + LEN(mshortcuts); ms++) {
		if (ms->release == release &&
		    ms->button == e->xbutton.button &&
		    (match(ms->mod, state) ||  /* exact or forced */
		     match(ms->mod, state & ~forcemousemod))) {
			ms->func(&(ms->arg));
			return 1;
		}
	}

	return 0;
}

void
bpress(XEvent *e)
{
	int btn = e->xbutton.button;
	struct timespec now;
	int snap;

	if (1 <= btn && btn <= 11)
		buttons |= 1 << (btn-1);

	if (IS_SET(MODE_MOUSE) && !tviewoffset() && !(e->xbutton.state & forcemousemod)) {
		mousereport(e);
		return;
	}

	if (mouseaction(e, 0))
		return;

	if (btn == Button1) {
		/*
		 * If the user clicks below predefined timeouts specific
		 * snapping behaviour is exposed.
		 */
		clock_gettime(CLOCK_MONOTONIC, &now);
		if (TIMEDIFF(now, xsel.tclick2) <= tripleclicktimeout) {
			snap = SNAP_LINE;
		} else if (TIMEDIFF(now, xsel.tclick1) <= doubleclicktimeout) {
			snap = SNAP_WORD;
		} else {
			snap = 0;
		}
		xsel.tclick2 = xsel.tclick1;
		xsel.tclick1 = now;

		selstart(evcol(e), evrow(e), snap);
		/* Keep receiving motion once the pointer leaves the window, so a
		 * drag past the top or bottom edge can scroll the history. */
		XGrabPointer(xw.dpy, xw.win, False,
		             PointerMotionMask | ButtonReleaseMask,
		             GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
	}
}

void
propnotify(XEvent *e)
{
	XPropertyEvent *xpev;
	Atom clipboard = XInternAtom(xw.dpy, "CLIPBOARD", 0);

	xpev = &e->xproperty;
	if (xpev->state == PropertyNewValue &&
			(xpev->atom == XA_PRIMARY ||
			 xpev->atom == clipboard)) {
		selnotify(e);
	}
}

void
selnotify(XEvent *e)
{
	ulong nitems, ofs, rem;
	int format;
	uchar *data, *last, *repl;
	Atom type, incratom, property = None;

	incratom = XInternAtom(xw.dpy, "INCR", 0);

	ofs = 0;
	if (e->type == SelectionNotify)
		property = e->xselection.property;
	else if (e->type == PropertyNotify)
		property = e->xproperty.atom;

	if (property == None)
		return;

	do {
		if (XGetWindowProperty(xw.dpy, xw.win, property, ofs,
					BUFSIZ/4, False, AnyPropertyType,
					&type, &format, &nitems, &rem,
					&data)) {
			fprintf(stderr, "Clipboard allocation failed\n");
			return;
		}

		if (e->type == PropertyNotify && nitems == 0 && rem == 0) {
			/*
			 * If there is some PropertyNotify with no data, then
			 * this is the signal of the selection owner that all
			 * data has been transferred. We won't need to receive
			 * PropertyNotify events anymore.
			 */
			MODBIT(xw.attrs.event_mask, 0, PropertyChangeMask);
			XChangeWindowAttributes(xw.dpy, xw.win, CWEventMask,
					&xw.attrs);
		}

		if (type == incratom) {
			/*
			 * Activate the PropertyNotify events so we receive
			 * when the selection owner does send us the next
			 * chunk of data.
			 */
			MODBIT(xw.attrs.event_mask, 1, PropertyChangeMask);
			XChangeWindowAttributes(xw.dpy, xw.win, CWEventMask,
					&xw.attrs);

			/*
			 * Deleting the property is the transfer start signal.
			 */
			XDeleteProperty(xw.dpy, xw.win, (int)property);
			continue;
		}

		/*
		 * As seen in getsel:
		 * Line endings are inconsistent in the terminal and GUI world
		 * copy and pasting. When receiving some selection data,
		 * replace all '\n' with '\r'.
		 * FIXME: Fix the computer world.
		 */
		repl = data;
		last = data + nitems * format / 8;
		while ((repl = memchr(repl, '\n', last - repl))) {
			*repl++ = '\r';
		}

		if (tviewoffset())
			tscrollback(0);
		if (IS_SET(MODE_BRCKTPASTE) && ofs == 0)
			ttywrite("\033[200~", 6, 0);
		ttywrite((char *)data, nitems * format / 8, 1);
		if (IS_SET(MODE_BRCKTPASTE) && rem == 0)
			ttywrite("\033[201~", 6, 0);
		XFree(data);
		/* number of 32-bit chunks returned */
		ofs += nitems * format / 32;
	} while (rem > 0);

	/*
	 * Deleting the property again tells the selection owner to send the
	 * next data chunk in the property.
	 */
	XDeleteProperty(xw.dpy, xw.win, (int)property);
}

void
xclipcopy(void)
{
	clipcopy(NULL);
}

void
selclear_(XEvent *e)
{
	selclear();
}

void
selrequest(XEvent *e)
{
	XSelectionRequestEvent *xsre;
	XSelectionEvent xev;
	Atom xa_targets, string, clipboard;
	char *seltext;

	xsre = (XSelectionRequestEvent *) e;
	xev.type = SelectionNotify;
	xev.requestor = xsre->requestor;
	xev.selection = xsre->selection;
	xev.target = xsre->target;
	xev.time = xsre->time;
	if (xsre->property == None)
		xsre->property = xsre->target;

	/* reject */
	xev.property = None;

	xa_targets = XInternAtom(xw.dpy, "TARGETS", 0);
	if (xsre->target == xa_targets) {
		/* respond with the supported type */
		string = xsel.xtarget;
		XChangeProperty(xsre->display, xsre->requestor, xsre->property,
				XA_ATOM, 32, PropModeReplace,
				(uchar *) &string, 1);
		xev.property = xsre->property;
	} else if (xsre->target == xsel.xtarget || xsre->target == XA_STRING) {
		/*
		 * xith XA_STRING non ascii characters may be incorrect in the
		 * requestor. It is not our problem, use utf8.
		 */
		clipboard = XInternAtom(xw.dpy, "CLIPBOARD", 0);
		if (xsre->selection == XA_PRIMARY) {
			seltext = xsel.primary;
		} else if (xsre->selection == clipboard) {
			seltext = xsel.clipboard;
		} else {
			fprintf(stderr,
				"Unhandled clipboard selection 0x%lx\n",
				xsre->selection);
			return;
		}
		if (seltext != NULL) {
			XChangeProperty(xsre->display, xsre->requestor,
					xsre->property, xsre->target,
					8, PropModeReplace,
					(uchar *)seltext, strlen(seltext));
			xev.property = xsre->property;
		}
	}

	/* all done, send a notification to the listener */
	if (!XSendEvent(xsre->display, xsre->requestor, 1, 0, (XEvent *) &xev))
		fprintf(stderr, "Error sending SelectionNotify event\n");
}

void
setsel(char *str, Time t)
{
	if (!str)
		return;

	free(xsel.primary);
	xsel.primary = str;

	XSetSelectionOwner(xw.dpy, XA_PRIMARY, xw.win, t);
	if (XGetSelectionOwner(xw.dpy, XA_PRIMARY) != xw.win)
		selclear();
}

void
xsetsel(char *str)
{
	setsel(str, CurrentTime);
}

void
brelease(XEvent *e)
{
	int btn = e->xbutton.button;

	if (1 <= btn && btn <= 11)
		buttons &= ~(1 << (btn-1));

	if (IS_SET(MODE_MOUSE) && !tviewoffset() && !(e->xbutton.state & forcemousemod)) {
		mousereport(e);
		return;
	}

	if (mouseaction(e, 1))
		return;
	if (btn == Button1) {
		autoscroll = 0;
		autoscrollat = -1.;
		XUngrabPointer(xw.dpy, CurrentTime);
		mousesel(e, 1);
	}
}

void
bmotion(XEvent *e)
{
	int y;

	if (IS_SET(MODE_MOUSE) && !tviewoffset() && !(e->xbutton.state & forcemousemod)) {
		mousereport(e);
		return;
	}

	/*
	 * The button is grabbed during a selection, so y can be outside the
	 * window. Follow the pointer past an edge and let autoscrolltick() pull
	 * more history into view while the button is held there.
	 */
	y = e->xbutton.y - borderpx;
	/* xbutton.state is the server's view of the buttons, so a lost release
	 * cannot leave a stale "still dragging" flag behind. */
	if (e->xbutton.state & Button1Mask) {
		autoscroll = y < 0 ? -1 : y >= win.th ? +1 : 0;
		autoscrollcol = evcol(e);
		autoscrolltype = mouseseltype(e->xbutton.state);
		autoscrollat = autoscroll ? xclock() + AUTOSCROLL_MS : -1.;
	} else {
		autoscroll = 0;
		autoscrollat = -1.;
	}

	mousesel(e, 0);
}

/*
 * Run one autoscroll step: pull the view one line further and re-anchor the
 * selection at the edge row, which now holds a different history line. The
 * main loop calls this whenever autoscrollat comes due.
 */
static void
autoscrolltick(double now)
{
	/* A grab that broke without a release must not scroll forever. */
	if (!(buttons & (1 << (Button1 - 1)))) {
		autoscroll = 0;
		autoscrollat = -1.;
		return;
	}
	if (!autoscroll || autoscrollat < 0 || now < autoscrollat)
		return;
	tscrollback(autoscroll < 0 ? +1 : -1);
	/* Re-anchor on the edge row, which the scroll just moved to a different
	 * history line. selextend clamps the row, so passing one past the last
	 * row is safe, and the timer keeps running while the view is clamped at
	 * either end so the drag resumes as soon as more history is available. */
	selextend(autoscrollcol, autoscroll < 0 ? 0 : win.th / win.ch,
	          autoscrolltype, 0);
	autoscrollat = now + AUTOSCROLL_MS;
	draw();
}

void
cresize(int width, int height)
{
	int col, row;

	if (width != 0)
		win.w = width;
	if (height != 0)
		win.h = height;

	col = (win.w - 2 * borderpx) / win.cw;
	row = (win.h - 2 * borderpx) / win.ch;
	col = MAX(1, col);
	row = MAX(1, row);

	tresize(col, row);
	xresize(col, row);
	ttyresize(win.tw, win.th);
}

void
xcellsize(int *cw, int *ch)
{
	*cw = win.cw;
	*ch = win.ch;
}

void
xresize(int col, int row)
{
	win.tw = col * win.cw;
	win.th = row * win.ch;
	xtrailreset();
	traildamage = (XRectangle){0};

	XFreePixmap(xw.dpy, xw.buf);
	xw.buf = XCreatePixmap(xw.dpy, xw.win, win.w, win.h, xw.depth);
	XftDrawChange(xw.draw, xw.buf);
	xclear(0, 0, win.w, win.h);

	/* resize to new width */
	xw.specbuf = xrealloc(xw.specbuf, col * sizeof(GlyphFontSpec));
}

ushort
sixd_to_16bit(int x)
{
	return x == 0 ? 0 : 0x3737 + 0x2828 * x;
}

int
xloadcolor(int i, const char *name, Color *ncolor)
{
	XRenderColor color = { .alpha = 0xffff };

	if (!name) {
		if (BETWEEN(i, 16, 255)) { /* 256 color */
			if (i < 6*6*6+16) { /* same colors as xterm */
				color.red   = sixd_to_16bit( ((i-16)/36)%6 );
				color.green = sixd_to_16bit( ((i-16)/6) %6 );
				color.blue  = sixd_to_16bit( ((i-16)/1) %6 );
			} else { /* greyscale */
				color.red = 0x0808 + 0x0a0a * (i - (6*6*6+16));
				color.green = color.blue = color.red;
			}
			return XftColorAllocValue(xw.dpy, xw.vis,
			                          xw.cmap, &color, ncolor);
		} else
			name = confcolor[i];
	}

	return XftColorAllocName(xw.dpy, xw.vis, xw.cmap, name, ncolor);
}

void
xloadcols(void)
{
	int i;
	static int loaded;
	Color *cp;

	if (loaded) {
		for (cp = dc.col; cp < &dc.col[dc.collen]; ++cp)
			XftColorFree(xw.dpy, xw.vis, xw.cmap, cp);
	} else {
		dc.collen = MAX(LEN(colorname), 256);
		dc.col = xmalloc(dc.collen * sizeof(Color));
	}

	for (i = 0; i < dc.collen; i++)
		if (!xloadcolor(i, NULL, &dc.col[i])) {
			/* A colour from a theme must not leave the terminal unusable. */
			if (i < LEN(confcolor) && confcolor[i] != colorname[i]) {
				fprintf(stderr, "fat: ignoring color '%s'\n", confcolor[i]);
				confcolor[i] = (char *)colorname[i];
				if (xloadcolor(i, NULL, &dc.col[i]))
					continue;
			}
			if (confcolor[i])
				die("could not allocate color '%s'\n", confcolor[i]);
			else
				die("could not allocate color %d\n", i);
		}
	xupdatebg();
	loaded = 1;
}

int
xgetcolor(int x, unsigned char *r, unsigned char *g, unsigned char *b)
{
	if (!BETWEEN(x, 0, dc.collen - 1))
		return 1;

	*r = dc.col[x].color.red >> 8;
	*g = dc.col[x].color.green >> 8;
	*b = dc.col[x].color.blue >> 8;

	return 0;
}

int
xsetcolorname(int x, const char *name)
{
	Color ncolor;

	if (!BETWEEN(x, 0, dc.collen - 1))
		return 1;

	if (!xloadcolor(x, name, &ncolor))
		return 1;

	XftColorFree(xw.dpy, xw.vis, xw.cmap, &dc.col[x]);
	dc.col[x] = ncolor;
	if (x == defaultbg || x == defaultfg)
		xupdatebg();

	return 0;
}

static unsigned long
xbgpixel(const Color *bg)
{
	XRenderDirectFormat d;
	unsigned long a, r, g, b;
	double alpha = backgroundopacity;

	if (!xw.format || !xw.format->direct.alphaMask || alpha >= 1.)
		return bg->pixel;
	d = xw.format->direct;
	a = lround(alpha * d.alphaMask);
	r = alpha * (bg->color.red >> 8) * (d.redMask / 255.);
	g = alpha * (bg->color.green >> 8) * (d.greenMask / 255.);
	b = alpha * (bg->color.blue >> 8) * (d.blueMask / 255.);
	return a << d.alpha | r << d.red | g << d.green | b << d.blue;
}

static void
xupdatebg(void)
{
	dc.background = xbgpixel(&dc.col[IS_SET(MODE_REVERSE) ? defaultfg : defaultbg]);
	if (xw.win)
		XSetWindowBackground(xw.dpy, xw.win, dc.background);
}

static void
xbgrect(const Color *bg, int base, int x, int y, int w, int h)
{
	if (base && xw.format) {
		/* Store premultiplied pixels; clearing must replace the old alpha. */
		XSetForeground(xw.dpy, dc.gc, dc.background);
		XFillRectangle(xw.dpy, xw.buf, dc.gc, x, y, w, h);
	} else {
		XftDrawRect(xw.draw, bg, x, y, w, h);
	}
}

static void
xclear(int x1, int y1, int x2, int y2)
{
	if (x1 < x2 && y1 < y2)
		xbgrect(&dc.col[IS_SET(MODE_REVERSE) ? defaultfg : defaultbg],
		        1, x1, y1, x2 - x1, y2 - y1);
}

void
xhints(void)
{
	XClassHint class = {opt_name ? opt_name : "fat",
	                    opt_class ? opt_class : "fat"};
	XWMHints wm = {.flags = InputHint, .input = 1};
	XSizeHints *sizeh;

	sizeh = XAllocSizeHints();

	sizeh->flags = PSize | PResizeInc | PBaseSize | PMinSize;
	sizeh->height = win.h;
	sizeh->width = win.w;
	sizeh->height_inc = win.ch;
	sizeh->width_inc = win.cw;
	sizeh->base_height = 2 * borderpx;
	sizeh->base_width = 2 * borderpx;
	sizeh->min_height = win.ch + 2 * borderpx;
	sizeh->min_width = win.cw + 2 * borderpx;
	if (xw.isfixed) {
		sizeh->flags |= PMaxSize;
		sizeh->min_width = sizeh->max_width = win.w;
		sizeh->min_height = sizeh->max_height = win.h;
	}
	if (xw.gm & (XValue|YValue)) {
		sizeh->flags |= USPosition | PWinGravity;
		sizeh->x = xw.l;
		sizeh->y = xw.t;
		sizeh->win_gravity = xgeommasktogravity(xw.gm);
	}

	XSetWMProperties(xw.dpy, xw.win, NULL, NULL, NULL, 0, sizeh, &wm,
			&class);
	XFree(sizeh);
}

/*
 * Taskbars and docks read the launcher icon from _NET_WM_ICON rather than the
 * installed icon theme, so publish it with the window.
 */
static void
xseticon(void)
{
	Atom netwmicon = XInternAtom(xw.dpy, "_NET_WM_ICON", False);

	XChangeProperty(xw.dpy, xw.win, netwmicon, XA_CARDINAL, 32,
	                PropModeReplace, (const unsigned char *)faticon,
	                LEN(faticon));
}

int
xgeommasktogravity(int mask)
{
	switch (mask & (XNegative|YNegative)) {
	case 0:
		return NorthWestGravity;
	case XNegative:
		return NorthEastGravity;
	case YNegative:
		return SouthWestGravity;
	}

	return SouthEastGravity;
}

static void
xgrayscale(FcPattern *pattern)
{
	if (grayscaletext && pattern) {
		FcPatternDel(pattern, FC_RGBA);
		FcPatternAddInteger(pattern, FC_RGBA, FC_RGBA_NONE);
	}
}

int
xloadfont(Font *f, FcPattern *pattern)
{
	FcPattern *configured;
	FcPattern *match;
	FcResult result;
	XGlyphInfo extents;
	int wantattr, haveattr;

	/*
	 * Manually configure instead of calling XftMatchFont
	 * so that we can use the configured pattern for
	 * "missing glyph" lookups.
	 */
	configured = FcPatternDuplicate(pattern);
	if (!configured)
		return 1;

	FcConfigSubstitute(NULL, configured, FcMatchPattern);
	XftDefaultSubstitute(xw.dpy, xw.scr, configured);

	match = FcFontMatch(NULL, configured, &result);
	if (!match) {
		FcPatternDestroy(configured);
		return 1;
	}

	xgrayscale(match);
	if (!(f->match = XftFontOpenPattern(xw.dpy, match))) {
		FcPatternDestroy(configured);
		FcPatternDestroy(match);
		return 1;
	}

	if ((XftPatternGetInteger(pattern, "slant", 0, &wantattr) ==
	    XftResultMatch)) {
		/*
		 * Check if xft was unable to find a font with the appropriate
		 * slant but gave us one anyway. Try to mitigate.
		 */
		if ((XftPatternGetInteger(f->match->pattern, "slant", 0,
		    &haveattr) != XftResultMatch) || haveattr < wantattr) {
			f->badslant = 1;
			fputs("font slant does not match\n", stderr);
		}
	}

	if ((XftPatternGetInteger(pattern, "weight", 0, &wantattr) ==
	    XftResultMatch)) {
		if ((XftPatternGetInteger(f->match->pattern, "weight", 0,
		    &haveattr) != XftResultMatch) || haveattr != wantattr) {
			f->badweight = 1;
			fputs("font weight does not match\n", stderr);
		}
	}

	XftTextExtentsUtf8(xw.dpy, f->match,
		(const FcChar8 *) ascii_printable,
		strlen(ascii_printable), &extents);

	f->set = NULL;
	f->pattern = configured;

	f->ascent = f->match->ascent;
	f->descent = f->match->descent;
	f->lbearing = 0;
	f->rbearing = f->match->max_advance_width;

	f->height = f->ascent + f->descent;
	f->width = DIVCEIL(extents.xOff, strlen(ascii_printable));

	return 0;
}

void
xloadfonts(const char *fontstr, double fontsize)
{
	FcPattern *pattern;
	double fontval;

	if (fontstr[0] == '-')
		pattern = XftXlfdParse(fontstr, False, False);
	else
		pattern = FcNameParse((const FcChar8 *)fontstr);

	if (!pattern)
		die("can't open font %s\n", fontstr);

	if (fontsize > 1) {
		FcPatternDel(pattern, FC_PIXEL_SIZE);
		FcPatternDel(pattern, FC_SIZE);
		FcPatternAddDouble(pattern, FC_PIXEL_SIZE, (double)fontsize);
		usedfontsize = fontsize;
	} else {
		if (FcPatternGetDouble(pattern, FC_PIXEL_SIZE, 0, &fontval) ==
				FcResultMatch) {
			usedfontsize = fontval;
		} else if (FcPatternGetDouble(pattern, FC_SIZE, 0, &fontval) ==
				FcResultMatch) {
			usedfontsize = -1;
		} else {
			/*
			 * Default font size is 12, if none given. This is to
			 * have a known usedfontsize value.
			 */
			FcPatternAddDouble(pattern, FC_PIXEL_SIZE, 12);
			usedfontsize = 12;
		}
		defaultfontsize = usedfontsize;
	}

	if (xloadfont(&dc.font, pattern))
		die("can't open font %s\n", fontstr);

	if (FcPatternGetDouble(dc.font.match->pattern, FC_DPI, 0, &fontval) == FcResultMatch &&
	    BETWEEN(fontval, 48., 768.))
		fontdpi = fontval;
	if (usedfontsize < 0) {
		FcPatternGetDouble(dc.font.match->pattern,
		                   FC_PIXEL_SIZE, 0, &fontval);
		usedfontsize = fontval;
		if (fontsize == 0)
			defaultfontsize = fontval;
	}

	/* Setting character width and height. */
	win.cw = ceilf(dc.font.width * cwscale);
	win.ch = ceilf(dc.font.height * chscale);

	FcPatternDel(pattern, FC_SLANT);
	FcPatternAddInteger(pattern, FC_SLANT, FC_SLANT_ITALIC);
	if (xloadfont(&dc.ifont, pattern))
		die("can't open font %s\n", fontstr);

	FcPatternDel(pattern, FC_WEIGHT);
	FcPatternAddInteger(pattern, FC_WEIGHT, FC_WEIGHT_BOLD);
	if (xloadfont(&dc.ibfont, pattern))
		die("can't open font %s\n", fontstr);

	FcPatternDel(pattern, FC_SLANT);
	FcPatternAddInteger(pattern, FC_SLANT, FC_SLANT_ROMAN);
	if (xloadfont(&dc.bfont, pattern))
		die("can't open font %s\n", fontstr);

	FcPatternDestroy(pattern);
}

void
xunloadfont(Font *f)
{
	XftFontClose(xw.dpy, f->match);
	FcPatternDestroy(f->pattern);
	if (f->set)
		FcFontSetDestroy(f->set);
}

void
xunloadfonts(void)
{
	/* Free the loaded fonts in the font cache.  */
	while (frclen > 0)
		XftFontClose(xw.dpy, frc[--frclen].font);

	xunloadfont(&dc.font);
	xunloadfont(&dc.bfont);
	xunloadfont(&dc.ifont);
	xunloadfont(&dc.ibfont);
}

/*
 * Wayland sessions do not necessarily export XMODIFIERS to X11 clients, and
 * without it Xlib never reaches a running input method. Look for a registered
 * XIM server when the session did not name one.
 */
static void
ximdetect(void)
{
	static const struct {
		const char *server, *name;
	} ims[] = {
		{ "@server=fcitx", "fcitx" },
		{ "@server=ibus",  "ibus"  },
	};
	const char *modifiers = getenv("XMODIFIERS");
	char value[32];
	size_t i;

	if (modifiers && strstr(modifiers, "@im="))
		return;
	for (i = 0; i < LEN(ims); i++) {
		if (XGetSelectionOwner(xw.dpy,
		        XInternAtom(xw.dpy, ims[i].server, False)) == None)
			continue;
		snprintf(value, sizeof(value), "@im=%s", ims[i].name);
		if (!setenv("XMODIFIERS", value, 1))
			XSetLocaleModifiers("");
		return;
	}
}

/* Input methods that need extra events deliver them as XNFilterEvents. */
static void
xicfilterevents(void)
{
	long events = 0;

	if (!xw.ime.xic || XGetICValues(xw.ime.xic, XNFilterEvents, &events, NULL) ||
	    !events)
		return;
	xw.attrs.event_mask |= (unsigned long)events;
	XChangeWindowAttributes(xw.dpy, xw.win, CWEventMask, &xw.attrs);
}

int
ximopen(Display *dpy)
{
	XIMCallback imdestroy = { .client_data = NULL, .callback = ximdestroy };
	XICCallback icdestroy = { .client_data = NULL, .callback = xicdestroy };

	ximdetect();
	xw.ime.xim = XOpenIM(xw.dpy, NULL, NULL, NULL);
	if (xw.ime.xim == NULL)
		return 0;

	if (XSetIMValues(xw.ime.xim, XNDestroyCallback, &imdestroy, NULL))
		fprintf(stderr, "XSetIMValues: "
		                "Could not set XNDestroyCallback.\n");

	if (xw.ime.spotlist)
		XFree(xw.ime.spotlist);
	xw.ime.spotlist = XVaCreateNestedList(0, XNSpotLocation, &xw.ime.spot,
	                                      NULL);

	if (xw.ime.xic == NULL) {
		xw.ime.xic = XCreateIC(xw.ime.xim, XNInputStyle,
		                       XIMPreeditNothing | XIMStatusNothing,
		                       XNClientWindow, xw.win,
		                       XNFocusWindow, xw.win,
		                       XNDestroyCallback, &icdestroy,
		                       NULL);
	}
	if (xw.ime.xic == NULL) {
		fprintf(stderr, "XCreateIC: Could not create input context.\n");
	} else {
		xicfilterevents();
	}

	return 1;
}

void
ximinstantiate(Display *dpy, XPointer client, XPointer call)
{
	if (ximopen(dpy))
		XUnregisterIMInstantiateCallback(xw.dpy, NULL, NULL, NULL,
		                                 ximinstantiate, NULL);
}

void
ximdestroy(XIM xim, XPointer client, XPointer call)
{
	xw.ime.xim = NULL;
	XRegisterIMInstantiateCallback(xw.dpy, NULL, NULL, NULL,
	                               ximinstantiate, NULL);
	XFree(xw.ime.spotlist);
	xw.ime.spotlist = NULL;
}

int
xicdestroy(XIC xim, XPointer client, XPointer call)
{
	xw.ime.xic = NULL;
	return 1;
}

static void
xvisual(void)
{
	XVisualInfo query = {.screen = xw.scr, .class = TrueColor, .depth = 32};
	XVisualInfo *list;
	XRenderPictFormat *fmt;
	int count, i, event, error, opcode;

	xw.vis = DefaultVisual(xw.dpy, xw.scr);
	xw.depth = DefaultDepth(xw.dpy, xw.scr);
	xw.cmap = DefaultColormap(xw.dpy, xw.scr);
	xw.xwayland = XQueryExtension(xw.dpy, "XWAYLAND", &opcode, &event, &error);
	if (backgroundopacity >= 1. || opt_embed ||
	    !XRenderQueryExtension(xw.dpy, &event, &error))
		return;
	list = XGetVisualInfo(xw.dpy, VisualScreenMask | VisualClassMask | VisualDepthMask,
	                      &query, &count);
	if (!list)
		return;
	for (i = 0; i < count; i++) {
		fmt = XRenderFindVisualFormat(xw.dpy, list[i].visual);
		if (!fmt || fmt->type != PictTypeDirect || !fmt->direct.alphaMask)
			continue;
		xw.vis = list[i].visual;
		xw.depth = list[i].depth;
		xw.format = fmt;
		xw.cmap = XCreateColormap(xw.dpy, RootWindow(xw.dpy, xw.scr), xw.vis, AllocNone);
		break;
	}
	XFree(list);
}

static void
xundecorate(void)
{
	Atom motif = XInternAtom(xw.dpy, "_MOTIF_WM_HINTS", False);
	/* Motif flags: decorations field present, with no decorations. */
	unsigned long hints[5] = {2, 0, 0, 0, 0};

	XChangeProperty(xw.dpy, xw.win, motif, motif, 32, PropModeReplace,
	                (unsigned char *)hints, LEN(hints));
}

static void
xinit(void)
{
	XGCValues gcvalues;
	Cursor cursor;
	Window parent, root;
	unsigned long thispid = getpid();
	XColor xmousefg, xmousebg;
	double scale;

	if (!(xw.dpy = XOpenDisplay(NULL)))
		die("can't open display\n");
	xw.scr = DefaultScreen(xw.dpy);
	xvisual();

	/* font */
	if (!FcInit())
		die("could not init fontconfig.\n");

	usedfont = (opt_font == NULL)? font : opt_font;
	xloadfonts(usedfont, 0);

	xloadcols();

	/* Xwayland reports physical pixels and exposes the scale via Xft.dpi. */
	scale = xw.xwayland ? fontdpi / 96. : 1.;
	if (!(xw.gm & WidthValue) && initialwidth > 0)
		cols = MAX(1, (int)(initialwidth * scale - 2 * borderpx) / win.cw);
	if (!(xw.gm & HeightValue) && initialheight > 0)
		rows = MAX(1, (int)(initialheight * scale - 2 * borderpx) / win.ch);
	LIMIT(cols, 1u, (unsigned)MAX(1, (SHRT_MAX - 2 * borderpx) / win.cw));
	LIMIT(rows, 1u, (unsigned)MAX(1, (SHRT_MAX - 2 * borderpx) / win.ch));
	win.w = 2 * borderpx + cols * win.cw;
	win.h = 2 * borderpx + rows * win.ch;
	if (xw.gm & XNegative)
		xw.l += DisplayWidth(xw.dpy, xw.scr) - win.w - 2;
	if (xw.gm & YNegative)
		xw.t += DisplayHeight(xw.dpy, xw.scr) - win.h - 2;

	/* Events */
	xw.attrs.background_pixel = dc.background;
	xw.attrs.border_pixel = dc.background;
	xw.attrs.bit_gravity = NorthWestGravity;
	xw.attrs.event_mask = FocusChangeMask | KeyPressMask | KeyReleaseMask
		| ExposureMask | VisibilityChangeMask | StructureNotifyMask
		| ButtonMotionMask | ButtonPressMask | ButtonReleaseMask;
	xw.attrs.colormap = xw.cmap;

	root = XRootWindow(xw.dpy, xw.scr);
	if (!(opt_embed && (parent = strtol(opt_embed, NULL, 0))))
		parent = root;
	xw.win = XCreateWindow(xw.dpy, root, xw.l, xw.t,
			win.w, win.h, 0, xw.depth, InputOutput,
			xw.vis, CWBackPixel | CWBorderPixel | CWBitGravity
			| CWEventMask | CWColormap, &xw.attrs);
	if (parent != root)
		XReparentWindow(xw.dpy, xw.win, parent, xw.l, xw.t);

	memset(&gcvalues, 0, sizeof(gcvalues));
	gcvalues.graphics_exposures = False;
	dc.gc = XCreateGC(xw.dpy, xw.win, GCGraphicsExposures,
			&gcvalues);
	xw.buf = XCreatePixmap(xw.dpy, xw.win, win.w, win.h, xw.depth);
	XSetForeground(xw.dpy, dc.gc, dc.background);
	XFillRectangle(xw.dpy, xw.buf, dc.gc, 0, 0, win.w, win.h);

	/* font spec buffer */
	xw.specbuf = xmalloc(cols * sizeof(GlyphFontSpec));

	/* Xft rendering context */
	xw.draw = XftDrawCreate(xw.dpy, xw.buf, xw.vis, xw.cmap);
	gfxinit(xw.dpy, xw.win, MIN(graphicscache, 64u) * 1024u * 1024u);
	xtrailmaskinit();

	/* input methods */
	if (!ximopen(xw.dpy)) {
		XRegisterIMInstantiateCallback(xw.dpy, NULL, NULL, NULL,
	                                       ximinstantiate, NULL);
	}

	/* white cursor, black outline */
	cursor = XCreateFontCursor(xw.dpy, mouseshape);
	XDefineCursor(xw.dpy, xw.win, cursor);

	if (XParseColor(xw.dpy, xw.cmap, confcolor[mousefg], &xmousefg) == 0) {
		xmousefg.red   = 0xffff;
		xmousefg.green = 0xffff;
		xmousefg.blue  = 0xffff;
	}

	if (XParseColor(xw.dpy, xw.cmap, confcolor[mousebg], &xmousebg) == 0) {
		xmousebg.red   = 0x0000;
		xmousebg.green = 0x0000;
		xmousebg.blue  = 0x0000;
	}

	XRecolorCursor(xw.dpy, cursor, &xmousefg, &xmousebg);

	xw.xembed = XInternAtom(xw.dpy, "_XEMBED", False);
	xw.wmdeletewin = XInternAtom(xw.dpy, "WM_DELETE_WINDOW", False);
	xw.netwmname = XInternAtom(xw.dpy, "_NET_WM_NAME", False);
	xw.netwmiconname = XInternAtom(xw.dpy, "_NET_WM_ICON_NAME", False);
	XSetWMProtocols(xw.dpy, xw.win, &xw.wmdeletewin, 1);

	xw.netwmpid = XInternAtom(xw.dpy, "_NET_WM_PID", False);
	XChangeProperty(xw.dpy, xw.win, xw.netwmpid, XA_CARDINAL, 32,
			PropModeReplace, (uchar *)&thispid, 1);

	win.mode = MODE_NUMLOCK | MODE_ALTSCROLL;
	resettitle();
	xhints();
	xseticon();
	if (!decorations)
		xundecorate();
	XMapWindow(xw.dpy, xw.win);
	XSync(xw.dpy, False);

	clock_gettime(CLOCK_MONOTONIC, &xsel.tclick1);
	clock_gettime(CLOCK_MONOTONIC, &xsel.tclick2);
	xsel.primary = NULL;
	xsel.clipboard = NULL;
	xsel.xtarget = XInternAtom(xw.dpy, "UTF8_STRING", 0);
	if (xsel.xtarget == None)
		xsel.xtarget = XA_STRING;
}

int
xmakeglyphfontspecs(XftGlyphFontSpec *specs, const Glyph *glyphs, int len, int x, int y)
{
	float winx = borderpx + x * win.cw, winy = borderpx + y * win.ch, xp, yp;
	ushort mode, prevmode = USHRT_MAX;
	Font *font = &dc.font;
	int frcflags = FRC_NORMAL;
	float runewidth = win.cw;
	Rune rune;
	FT_UInt glyphidx;
	FcResult fcres;
	FcPattern *fcpattern, *fontpattern;
	FcFontSet *fcsets[] = { NULL };
	FcCharSet *fccharset;
	int i, f, numspecs = 0;

	for (i = 0, xp = winx, yp = winy + font->ascent; i < len; ++i) {
		/* Fetch rune and mode for current glyph. */
		rune = glyphs[i].u;
		mode = glyphs[i].mode;

		/* Skip dummy wide-character spacing. */
		if (mode == ATTR_WDUMMY)
			continue;

		/* Determine font for glyph if different from previous glyph. */
		if (prevmode != mode) {
			prevmode = mode;
			font = &dc.font;
			frcflags = FRC_NORMAL;
			runewidth = win.cw * ((mode & ATTR_WIDE) ? 2.0f : 1.0f);
			if ((mode & ATTR_ITALIC) && (mode & ATTR_BOLD)) {
				font = &dc.ibfont;
				frcflags = FRC_ITALICBOLD;
			} else if (mode & ATTR_ITALIC) {
				font = &dc.ifont;
				frcflags = FRC_ITALIC;
			} else if (mode & ATTR_BOLD) {
				font = &dc.bfont;
				frcflags = FRC_BOLD;
			}
			yp = winy + font->ascent;
		}

		/* Lookup character index with default font. */
		glyphidx = XftCharIndex(xw.dpy, font->match, rune);
		if (glyphidx) {
			specs[numspecs].font = font->match;
			specs[numspecs].glyph = glyphidx;
			specs[numspecs].x = (short)xp;
			specs[numspecs].y = (short)yp;
			xp += runewidth;
			numspecs++;
			continue;
		}

		/* Fallback on font cache, search the font cache for match. */
		for (f = 0; f < frclen; f++) {
			glyphidx = XftCharIndex(xw.dpy, frc[f].font, rune);
			/* Everything correct. */
			if (glyphidx && frc[f].flags == frcflags)
				break;
			/* We got a default font for a not found glyph. */
			if (!glyphidx && frc[f].flags == frcflags
					&& frc[f].unicodep == rune) {
				break;
			}
		}

		/* Nothing was found. Use fontconfig to find matching font. */
		if (f >= frclen) {
			if (!font->set)
				font->set = FcFontSort(0, font->pattern,
				                       1, 0, &fcres);
			fcsets[0] = font->set;

			/*
			 * Nothing was found in the cache. Now use
			 * some dozen of Fontconfig calls to get the
			 * font for one single character.
			 *
			 * Xft and fontconfig are design failures.
			 */
			fcpattern = FcPatternDuplicate(font->pattern);
			fccharset = FcCharSetCreate();

			FcCharSetAddChar(fccharset, rune);
			FcPatternAddCharSet(fcpattern, FC_CHARSET,
					fccharset);
			FcPatternAddBool(fcpattern, FC_SCALABLE, 1);

			FcConfigSubstitute(0, fcpattern,
					FcMatchPattern);
			FcDefaultSubstitute(fcpattern);

			fontpattern = FcFontSetMatch(0, fcsets, 1,
					fcpattern, &fcres);
			xgrayscale(fontpattern);

			/* Allocate memory for the new cache entry. */
			if (frclen >= frccap) {
				frccap += 16;
				frc = xrealloc(frc, frccap * sizeof(Fontcache));
			}

			frc[frclen].font = XftFontOpenPattern(xw.dpy,
					fontpattern);
			if (!frc[frclen].font)
				die("XftFontOpenPattern failed seeking fallback font: %s\n",
					strerror(errno));
			frc[frclen].flags = frcflags;
			frc[frclen].unicodep = rune;

			glyphidx = XftCharIndex(xw.dpy, frc[frclen].font, rune);

			f = frclen;
			frclen++;

			FcPatternDestroy(fcpattern);
			FcCharSetDestroy(fccharset);
		}

		specs[numspecs].font = frc[f].font;
		specs[numspecs].glyph = glyphidx;
		specs[numspecs].x = (short)xp;
		specs[numspecs].y = (short)yp;
		xp += runewidth;
		numspecs++;
	}

	return numspecs;
}

void
xdrawglyphfontspecs(const XftGlyphFontSpec *specs, Glyph base, int len, int x, int y,
                   int pass, XRenderColor *fill)
{
	int charlen = len * ((base.mode & ATTR_WIDE) ? 2 : 1);
	int winx = borderpx + x * win.cw, winy = borderpx + y * win.ch,
	    width = charlen * win.cw;
	Color *fg, *bg, *temp, revfg, revbg, truefg, truebg;
	XRenderColor colfg, colbg;
	XRectangle r;
	int defaultbgcell;

	/* Fallback on color display for attributes not supported by the font */
	if (base.mode & ATTR_ITALIC && base.mode & ATTR_BOLD) {
		if (dc.ibfont.badslant || dc.ibfont.badweight)
			base.fg = defaultattr;
	} else if ((base.mode & ATTR_ITALIC && dc.ifont.badslant) ||
	    (base.mode & ATTR_BOLD && dc.bfont.badweight)) {
		base.fg = defaultattr;
	}

	if (IS_TRUECOL(base.fg)) {
		colfg.alpha = 0xffff;
		colfg.red = TRUERED(base.fg);
		colfg.green = TRUEGREEN(base.fg);
		colfg.blue = TRUEBLUE(base.fg);
		XftColorAllocValue(xw.dpy, xw.vis, xw.cmap, &colfg, &truefg);
		fg = &truefg;
	} else {
		fg = &dc.col[base.fg];
	}

	if (IS_TRUECOL(base.bg)) {
		colbg.alpha = 0xffff;
		colbg.green = TRUEGREEN(base.bg);
		colbg.red = TRUERED(base.bg);
		colbg.blue = TRUEBLUE(base.bg);
		XftColorAllocValue(xw.dpy, xw.vis, xw.cmap, &colbg, &truebg);
		bg = &truebg;
	} else {
		bg = &dc.col[base.bg];
	}

	if (boldtextbright && (base.mode & ATTR_BOLD_FAINT) == ATTR_BOLD && base.fg < 8)
		fg = &dc.col[base.fg + 8];

	if (IS_SET(MODE_REVERSE)) {
		if (fg == &dc.col[defaultfg]) {
			fg = &dc.col[defaultbg];
		} else {
			colfg.red = ~fg->color.red;
			colfg.green = ~fg->color.green;
			colfg.blue = ~fg->color.blue;
			colfg.alpha = fg->color.alpha;
			XftColorAllocValue(xw.dpy, xw.vis, xw.cmap, &colfg,
					&revfg);
			fg = &revfg;
		}

		if (bg == &dc.col[defaultbg]) {
			bg = &dc.col[defaultfg];
		} else {
			colbg.red = ~bg->color.red;
			colbg.green = ~bg->color.green;
			colbg.blue = ~bg->color.blue;
			colbg.alpha = bg->color.alpha;
			XftColorAllocValue(xw.dpy, xw.vis, xw.cmap, &colbg,
					&revbg);
			bg = &revbg;
		}
	}

	if ((base.mode & ATTR_BOLD_FAINT) == ATTR_FAINT) {
		colfg.red = fg->color.red / 2;
		colfg.green = fg->color.green / 2;
		colfg.blue = fg->color.blue / 2;
		colfg.alpha = fg->color.alpha;
		XftColorAllocValue(xw.dpy, xw.vis, xw.cmap, &colfg, &revfg);
		fg = &revfg;
	}

	if (base.mode & ATTR_REVERSE) {
		temp = fg;
		fg = bg;
		bg = temp;
	}

	if (fill)
		*fill = bg->color;
	defaultbgcell = !(base.mode & ATTR_REVERSE) &&
	                bg == &dc.col[IS_SET(MODE_REVERSE) ? defaultfg : defaultbg];
	if ((pass & PASS_BG) && ((pass & PASS_DEFAULT) || !defaultbgcell))
		xbgrect(bg, defaultbgcell, winx, winy, width, win.ch);
	if (!(pass & PASS_TEXT) || (base.mode & ATTR_INVISIBLE) ||
	    (base.mode & ATTR_BLINK && IS_SET(MODE_BLINK)))
		return;

	/* Set the clip region because Xft is sometimes dirty. */
	r.x = 0;
	r.y = 0;
	r.height = win.ch;
	r.width = width;
	XftDrawSetClipRectangles(xw.draw, winx, winy, &r, 1);

	/* Render the glyphs. */
	XftDrawGlyphFontSpec(xw.draw, fg, specs, len);

	/* Render underline and strikethrough. */
	if (base.mode & ATTR_UNDERLINE) {
		XftDrawRect(xw.draw, fg, winx, winy + dc.font.ascent * chscale + 1,
				width, 1);
	}

	if (base.mode & ATTR_STRUCK) {
		XftDrawRect(xw.draw, fg, winx, winy + 2 * dc.font.ascent * chscale / 3,
				width, 1);
	}

	/* Reset clip to none. */
	XftDrawSetClip(xw.draw, 0);
}

static void
xdrawglyph(Glyph g, int x, int y, XRenderColor *fill)
{
	int numspecs;
	XftGlyphFontSpec spec;

	numspecs = xmakeglyphfontspecs(&spec, &g, 1, x, y);
	xdrawglyphfontspecs(&spec, g, numspecs, x, y, PASS_ALL, fill);
}

int
xrestorecursor(int x, int y, Glyph glyph)
{
	GfxGrid g = {win.tw / win.cw, win.th / win.ch, win.cw, win.ch};

	if (gfxlayers(g, y))
		return 0;
	if (selected(x, y))
		glyph.mode ^= ATTR_REVERSE;
	xdrawglyph(glyph, x, y, NULL);
	return 1;
}

int
xdrawcursor(int cx, int cy, Glyph g)
{
	Color drawcol;
	int x = borderpx + cx * win.cw, y = borderpx + cy * win.ch;

	cursorcx = cx;
	cursorcy = cy;
	int thick = MIN(cursorthickness, (unsigned)MIN(win.cw, win.ch));
	TrailRect head = {x, y, g.mode & ATTR_WIDE ? 2 * win.cw : win.cw, win.ch};
	double now;

	if (IS_SET(MODE_HIDE))
		return 0;

	/*
	 * Select the right color for the right mode.
	 */
	g.mode &= ATTR_BOLD|ATTR_ITALIC|ATTR_UNDERLINE|ATTR_STRUCK|ATTR_WIDE;

	if (IS_SET(MODE_REVERSE)) {
		g.mode |= ATTR_REVERSE;
		g.bg = defaultfg;
		if (selected(cx, cy)) {
			drawcol = dc.col[defaultcs];
			g.fg = defaultrcs;
		} else {
			drawcol = dc.col[defaultrcs];
			g.fg = defaultcs;
		}
	} else {
		if (selected(cx, cy)) {
			g.fg = defaultfg;
			g.bg = defaultrcs;
		} else {
			g.fg = defaultbg;
			g.bg = defaultcs;
		}
		drawcol = dc.col[g.bg];
	}

	/* draw the new one */
	if (IS_SET(MODE_FOCUSED)) {
		trailcolor = drawcol.color;
		switch (win.cursor) {
		case 7: /* st extension */
			g.u = 0x2603; /* snowman (U+2603) */
			/* FALLTHROUGH */
		case 0: /* Blinking Block */
		case 1: /* Blinking Block (Default) */
		case 2: /* Steady Block */
			xdrawglyph(g, cx, cy, trailmask ? &trailcolor : NULL);
			break;
		case 3: /* Blinking Underline */
		case 4: /* Steady Underline */
			head = (TrailRect){x, y + win.ch - thick, win.cw, thick};
			XftDrawRect(xw.draw, &drawcol, head.x, head.y, head.w, head.h);
			break;
		case 5: /* Blinking bar */
		case 6: /* Steady bar */
			head = (TrailRect){x, y, thick, win.ch};
			XftDrawRect(xw.draw, &drawcol, head.x, head.y, head.w, head.h);
			break;
		}
		if (trailmask) {
			now = xclock();
			trailnext = trailupdate(&trail, head, now, traildisable ? 0 : cursortrailms,
			                        MIN(TRAIL_MAX_PIXELS, cursortrailcells * (double)win.cw))
			            ? now + TRAIL_FRAME_MS : -1.;
		}
	} else {
		XftDrawRect(xw.draw, &drawcol,
				borderpx + cx * win.cw,
				borderpx + cy * win.ch,
				win.cw - 1, 1);
		XftDrawRect(xw.draw, &drawcol,
				borderpx + cx * win.cw,
				borderpx + cy * win.ch,
				1, win.ch - 1);
		XftDrawRect(xw.draw, &drawcol,
				borderpx + (cx + 1) * win.cw - 1,
				borderpx + cy * win.ch,
				1, win.ch - 1);
		XftDrawRect(xw.draw, &drawcol,
				borderpx + cx * win.cw,
				borderpx + (cy + 1) * win.ch - 1,
				win.cw, 1);
	}
	return 1;
}

void
xsetenv(void)
{
	char buf[sizeof(long) * 8 + 1];

	snprintf(buf, sizeof(buf), "%lu", xw.win);
	setenv("WINDOWID", buf, 1);
}

void
xseticontitle(char *p)
{
	XTextProperty prop;
	DEFAULT(p, opt_title);

	if (p[0] == '\0')
		p = opt_title;

	if (Xutf8TextListToTextProperty(xw.dpy, &p, 1, XUTF8StringStyle,
	                                &prop) != Success)
		return;
	XSetWMIconName(xw.dpy, xw.win, &prop);
	XSetTextProperty(xw.dpy, xw.win, &prop, xw.netwmiconname);
	XFree(prop.value);
}

void
xsettitle(char *p)
{
	XTextProperty prop;
	DEFAULT(p, opt_title);

	if (p[0] == '\0')
		p = opt_title;

	if (Xutf8TextListToTextProperty(xw.dpy, &p, 1, XUTF8StringStyle,
	                                &prop) != Success)
		return;
	XSetWMName(xw.dpy, xw.win, &prop);
	XSetTextProperty(xw.dpy, xw.win, &prop, xw.netwmname);
	XFree(prop.value);
}

int
xstartdraw(void)
{
	return IS_SET(MODE_VISIBLE);
}

static void
xdrawruns(Line line, int x1, int y1, int x2, int numspecs, int pass)
{
	int i, x, ox;
	Glyph base, new;
	XftGlyphFontSpec *specs = xw.specbuf;
	i = ox = 0;
	for (x = x1; x < x2 && i < numspecs; x++) {
		new = line[x];
		if (new.mode == ATTR_WDUMMY)
			continue;
		if (selected(x, y1))
			new.mode ^= ATTR_REVERSE;
		if (i > 0 && ATTRCMP(base, new)) {
			xdrawglyphfontspecs(specs, base, i, ox, y1, pass, NULL);
			specs += i;
			numspecs -= i;
			i = 0;
		}
		if (i == 0) {
			ox = x;
			base = new;
		}
		i++;
	}
	if (i > 0)
		xdrawglyphfontspecs(specs, base, i, ox, y1, pass, NULL);
}

void
xdrawline(Line line, int x1, int row, int x2)
{
	GfxGrid g = {win.tw / win.cw, win.th / win.ch, win.cw, win.ch};
	unsigned layers = tviewoffset() ? 0 : gfxlayers(g, row);
	Picture dst = layers ? XftDrawPicture(xw.draw) : None;
	int y = borderpx + row * win.ch, bottom = y + win.ch;
	int n = xmakeglyphfontspecs(xw.specbuf, &line[x1], x2 - x1, x1, row);
	int pass = PASS_ALL;

	xclear(0, y, borderpx, bottom);
	xclear(borderpx + win.tw, y, win.w, bottom);
	if (!row)
		xclear(0, 0, win.w, y);
	if (row == g.rows - 1)
		xclear(0, bottom, win.w, win.h);

	if (dst && (layers & GFX_BACK)) {
		xclear(borderpx, y, borderpx + win.tw, bottom);
		gfxdraw(dst, g, borderpx, row, GFX_BACK);
		pass &= ~PASS_DEFAULT;
	}
	if (dst && (layers & GFX_MID)) {
		xdrawruns(line, x1, row, x2, n, pass & ~PASS_TEXT);
		gfxdraw(dst, g, borderpx, row, GFX_MID);
		pass = PASS_TEXT;
	}
	xdrawruns(line, x1, row, x2, n, pass);
	if (dst && (layers & GFX_FRONT))
		gfxdraw(dst, g, borderpx, row, GFX_FRONT);
}

static double
xclock(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000. + ts.tv_nsec / 1E6;
}

void
xtrailreset(void)
{
	trailreset(&trail);
	trailnext = -1.;
}

/*
 * Settings come from three places: config.h, a settings file written by the
 * interface or the trail shortcuts, and a copy embedded in the executable by
 * fatconf export. The file wins over an embedded copy, so a binary exported
 * with one theme still follows the local settings when there are any.
 */
static const char *
confget(const char *key, char *value, size_t len)
{
	if (fatconfget(&settings, key, value, len))
		return value;
	if (fatconfget(&embedded, key, value, len))
		return value;
	return NULL;
}

static int
confgetnumber(const char *key, double *out)
{
	char value[64], *end;
	double d;

	if (!confget(key, value, sizeof value))
		return 0;
	d = strtod(value, &end);
	if (end == value || (*end && *end != ' '))
		return 0;
	*out = d;
	return 1;
}

/* Both kitty and foot name the 16 ANSI colours differently. */
static void
confcolors(void)
{
	static const char *kitty[16] = {
		"color0", "color1", "color2", "color3", "color4", "color5",
		"color6", "color7", "color8", "color9", "color10", "color11",
		"color12", "color13", "color14", "color15",
	};
	static const char *foot[16] = {
		"regular0", "regular1", "regular2", "regular3",
		"regular4", "regular5", "regular6", "regular7",
		"bright0", "bright1", "bright2", "bright3",
		"bright4", "bright5", "bright6", "bright7",
	};
	const char *name;
	char value[64];
	int i;

	for (i = 0; i < LEN(confcolor); i++)
		confcolor[i] = (char *)colorname[i];

	for (i = 0; i < 16; i++) {
		name = confget(kitty[i], value, sizeof value) ? value :
		       confget(foot[i], value, sizeof value) ? value : NULL;
		if (name)
			confcolor[i] = xstrdup(name);
	}
	if (confget("foreground", value, sizeof value) ||
	    confget("default_foreground", value, sizeof value))
		confcolor[defaultfg] = xstrdup(value);
	if (confget("background", value, sizeof value) ||
	    confget("default_background", value, sizeof value))
		confcolor[defaultbg] = xstrdup(value);
	if (confget("cursor", value, sizeof value))
		confcolor[defaultcs] = xstrdup(value);
	if (confget("cursor_text_color", value, sizeof value))
		confcolor[defaultrcs] = xstrdup(value);
}

/* "1", "on", "true", "yes" mean on; anything else that parses means off. */
static int
confbool(const char *value)
{
	if (!strcmp(value, "1") || !strcmp(value, "on") || !strcmp(value, "true") ||
	    !strcmp(value, "yes"))
		return 1;
	if (!strcmp(value, "0") || !strcmp(value, "off") || !strcmp(value, "false") ||
	    !strcmp(value, "no") || !strcmp(value, "none"))
		return 0;
	return -1;
}

/*
 * The window manager draws the title bar unless the window asks it not to.
 * "decorations" is fat's own spelling; kitty calls the opposite
 * "hide_window_decorations" and foot hides it with csd preferred=none, which
 * the importer stores as decorations=0, so both spellings are read here.
 */
static void
confdecorations(void)
{
	char value[64];
	int on;

	if (confget("decorations", value, sizeof value) && (on = confbool(value)) >= 0)
		decorations = on;
	else if (confget("hide_window_decorations", value, sizeof value) &&
	         (on = confbool(value)) >= 0)
		decorations = !on;
}

static void
confcursor(char *value)
{
	if (!strcmp(value, "block"))
		cursorshape = 2;
	else if (!strcmp(value, "beam") || !strcmp(value, "bar"))
		cursorshape = 6;
	else if (!strcmp(value, "underline"))
		cursorshape = 4;
	else if (value[0] >= '0' && value[0] <= '7' && !value[1])
		cursorshape = (unsigned int)(value[0] - '0');
}

static void
fatconfapply(void)
{
	char value[512], exe[PATH_MAX];
	double d;

	fatconfload(&settings);
	if (fatconfself(exe, sizeof exe))
		fatconfembedread(exe, &embedded);

	confcolors();

	if (!opt_font && (confget("font", value, sizeof value) ||
	                  confget("font_family", value, sizeof value)))
		font = xstrdup(value);

	if (!opt_alpha &&
	    ((confget("background_opacity", value, sizeof value) ||
	      confget("alpha", value, sizeof value)) &&
	     (d = strtod(value, NULL), d >= 0. && d <= 1.)))
		backgroundopacity = d;

	if (confget("cursor_shape", value, sizeof value) ||
	    confget("cursorshape", value, sizeof value))
		confcursor(value);

	confdecorations();

	if (confgetnumber("cursortrailms", &d))
		cursortrailms = (unsigned int)MIN(d, (double)CURSOR_TRAIL_MAX_MS);
	if (confgetnumber("cursortrailcells", &d))
		cursortrailcells = (unsigned int)MIN(d, (double)CURSOR_TRAIL_MAX_CELLS);
}

/* Reload before writing, so settings the interface changed in the meantime stay. */
static void
xtrailconfigsave(void)
{
	char value[32];
	FatConf c;

	fatconfload(&c);
	snprintf(value, sizeof value, "%u", cursortrailms);
	fatconfset(&c, "cursortrailms", value);
	snprintf(value, sizeof value, "%u", cursortrailcells);
	fatconfset(&c, "cursortrailcells", value);
	fatconfsave(&c);
	free(c.buf);
}

/*
 * Both shortcuts share the same tail: a value that reaches zero turns the
 * trail off, and the mask picture may still have to be built the first time.
 */
static void
trailcommit(void)
{
	xtrailmaskinit();
	xtrailconfigsave();
	xtrailreset();
	redraw();
}

void
trailadjust(const Arg *arg)
{
	int step = arg->i * (int)CURSOR_TRAIL_STEP_MS;

	traildisable = 0;
	if (step > 0) {
		cursortrailms = MIN(cursortrailms + (unsigned int)step,
		                    (unsigned int)CURSOR_TRAIL_MAX_MS);
	} else if (cursortrailms >= (unsigned int)-step) {
		cursortrailms -= (unsigned int)-step;
	} else {
		cursortrailms = 0;
	}
	trailcommit();
}

void
trailreach(const Arg *arg)
{
	int step = arg->i * (int)CURSOR_TRAIL_STEP_CELLS;

	traildisable = 0;
	if (step > 0) {
		cursortrailcells = MIN(cursortrailcells + (unsigned int)step,
		                       (unsigned int)CURSOR_TRAIL_MAX_CELLS);
	} else if (cursortrailcells >= (unsigned int)-step) {
		cursortrailcells -= (unsigned int)-step;
	} else {
		cursortrailcells = 0;
	}
	trailcommit();
}

/*
 * Resolve the A8 mask picture the trail is composited through. It is created
 * on demand because a window started with -N skips it, and a shortcut that
 * re-enables the trail has to be able to build it afterwards.
 */
static void
xtrailmaskinit(void)
{
	int major = 0, minor = 0;

	if (trailmask || traildisable || !cursortrailms || !cursortrailcells ||
	    cursortrailopacity <= 0)
		return;
	if (XRenderQueryVersion(xw.dpy, &major, &minor) && (major > 0 || minor >= 10) &&
	    XRenderFindVisualFormat(xw.dpy, xw.vis))
		trailmask = XRenderFindStandardFormat(xw.dpy, PictStandardA8);
}

static void
xtrailpaint(int full)
{
	TrailPoly band[TRAIL_BANDS];
	XPointDouble pt[TRAIL_BANDS][LEN(band[0].point)];
	XRenderColor color;
	Picture src, dst;
	XRectangle damage, paint = {0};
	int i, j, n, l = win.w, r = 0, t = win.h, b = 0;

	n = trailmask ? trailpolygons(&trail, band) : 0;
	for (i = 0; i < n; i++) {
		for (j = 0; j < LEN(pt[i]); j++) {
			pt[i][j] = (XPointDouble){band[i].point[j].x, band[i].point[j].y};
			l = MIN(l, (int)floor(pt[i][j].x));
			r = MAX(r, (int)ceil(pt[i][j].x));
			t = MIN(t, (int)floor(pt[i][j].y));
			b = MAX(b, (int)ceil(pt[i][j].y));
		}
	}
	l = MAX(borderpx, l); t = MAX(borderpx, t);
	r = MIN(MIN(win.w, borderpx + win.tw), r);
	b = MIN(MIN(win.h, borderpx + win.th), b);
	if (l < r && t < b && (dst = XftDrawPicture(xw.draw))) {
		paint = (XRectangle){l, t, r - l, b - t};
		if (paint.width > backupw || paint.height > backuph) {
			if (trailbackup)
				XFreePixmap(xw.dpy, trailbackup);
			backupw = MAX(backupw, paint.width);
			backuph = MAX(backuph, paint.height);
			trailbackup = XCreatePixmap(xw.dpy, xw.win, backupw, backuph, xw.depth);
		}
		/* Only the patch under the trail needs a clean copy. */
		XCopyArea(xw.dpy, xw.buf, trailbackup, dc.gc, l, t, paint.width, paint.height, 0, 0);
		XftDrawSetClipRectangles(xw.draw, 0, 0, &paint, 1);
		for (i = 0; i < n; i++) {
			color.alpha = MIN(1., cursortrailopacity) * band[i].opacity * 65535.;
			color.red = trailcolor.red * (color.alpha / 65535.);
			color.green = trailcolor.green * (color.alpha / 65535.);
			color.blue = trailcolor.blue * (color.alpha / 65535.);
			src = XRenderCreateSolidFill(xw.dpy, &color);
			if (src) {
				XRenderCompositeDoublePoly(xw.dpy, PictOpOver, src, dst,
				                           trailmask, 0, 0, 0, 0, pt[i], LEN(pt[i]), 0);
				XRenderFreePicture(xw.dpy, src);
			}
		}
		XftDrawSetClip(xw.draw, NULL);
	}

	damage = paint;
	if (full) {
		damage = (XRectangle){0, 0, win.w, win.h};
	} else if (traildamage.width) {
		if (!paint.width) {
			damage = traildamage;
		} else {
			l = MIN(paint.x, traildamage.x); t = MIN(paint.y, traildamage.y);
			r = MAX(paint.x + paint.width, traildamage.x + traildamage.width);
			b = MAX(paint.y + paint.height, traildamage.y + traildamage.height);
			damage = (XRectangle){l, t, r - l, b - t};
		}
	}
	if (damage.width)
		XCopyArea(xw.dpy, xw.buf, xw.win, dc.gc, damage.x, damage.y,
		          damage.width, damage.height, damage.x, damage.y);
	if (paint.width)
		XCopyArea(xw.dpy, trailbackup, xw.buf, dc.gc, 0, 0,
		          paint.width, paint.height, paint.x, paint.y);
	traildamage = paint;
}

static void
xtrailframe(double now)
{
	if (trailnext < 0 || now < trailnext)
		return;
	trailnext = trailupdate(&trail, trail.head, now, traildisable ? 0 : cursortrailms,
	                        MIN(TRAIL_MAX_PIXELS, cursortrailcells * (double)win.cw))
	            ? now + TRAIL_FRAME_MS : -1.;
	xtrailpaint(0);
	XFlush(xw.dpy);
}

void
xfinishdraw(void)
{
	xtrailpaint(1);
}

void
xximspot(int x, int y)
{
	if (xw.ime.xic == NULL)
		return;

	xw.ime.spot.x = borderpx + x * win.cw;
	xw.ime.spot.y = borderpx + (y + 1) * win.ch;

	/*
	 * XIM copies the point into the nested list, so moving the caret means
	 * rebuilding it; reusing the list would leave the candidate window at the
	 * position it had when the list was created.
	 */
	XFree(xw.ime.spotlist);
	xw.ime.spotlist = XVaCreateNestedList(0, XNSpotLocation, &xw.ime.spot,
	                                      NULL);
	XSetICValues(xw.ime.xic, XNPreeditAttributes, xw.ime.spotlist, NULL);
}

void
expose(XEvent *ev)
{
	redraw();
}

void
visibility(XEvent *ev)
{
	XVisibilityEvent *e = &ev->xvisibility;

	MODBIT(win.mode, e->state != VisibilityFullyObscured, MODE_VISIBLE);
	if (!IS_SET(MODE_VISIBLE))
		xtrailreset();
}

void
unmap(XEvent *ev)
{
	win.mode &= ~MODE_VISIBLE;
	xtrailreset();
}

void
xsetpointermotion(int set)
{
	MODBIT(xw.attrs.event_mask, set, PointerMotionMask);
	XChangeWindowAttributes(xw.dpy, xw.win, CWEventMask, &xw.attrs);
}

unsigned int
xgetmode(void)
{
	return win.mode;
}

void
xsetmode(int set, unsigned int flags)
{
	int mode = win.mode;
	MODBIT(win.mode, set, flags);
	if ((win.mode ^ mode) & (MODE_HIDE | MODE_FOCUSED))
		xtrailreset();
	if ((win.mode ^ mode) & MODE_REVERSE) {
		xupdatebg();
		redraw();
	}
}

int
xsetcursor(int cursor)
{
	if (!BETWEEN(cursor, 0, 7)) /* 7: st extension */
		return 1;
	if (win.cursor != cursor)
		xtrailreset();
	win.cursor = cursor;
	return 0;
}

void
xseturgency(int add)
{
	XWMHints *h;

	if (!(h = XGetWMHints(xw.dpy, xw.win)))
		return;

	MODBIT(h->flags, add, XUrgencyHint);
	XSetWMHints(xw.dpy, xw.win, h);
	XFree(h);
}

void
xbell(void)
{
	if (!(IS_SET(MODE_FOCUSED)))
		xseturgency(1);
	if (bellvolume)
		XkbBell(xw.dpy, xw.win, bellvolume, (Atom)NULL);
}

void
focus(XEvent *ev)
{
	XFocusChangeEvent *e = &ev->xfocus;

	if (e->mode == NotifyGrab)
		return;

	if (ev->type == FocusIn) {
		if (xw.ime.xic)
			XSetICFocus(xw.ime.xic);
		win.mode |= MODE_FOCUSED;
		xseturgency(0);
		/* Give the input method a sane caret position before the first key. */
		xximspot(cursorcx, cursorcy);
		if (IS_SET(MODE_FOCUS))
			ttywrite("\033[I", 3, 0);
	} else {
		if (xw.ime.xic)
			XUnsetICFocus(xw.ime.xic);
		xsetmode(0, MODE_FOCUSED);
		if (IS_SET(MODE_FOCUS))
			ttywrite("\033[O", 3, 0);
	}
}

int
match(uint mask, uint state)
{
	return mask == XK_ANY_MOD || mask == (state & ~ignoremod);
}

char*
kmap(KeySym k, uint state)
{
	Key *kp;
	int i;

	/* Check for mapped keys out of X11 function keys. */
	for (i = 0; i < LEN(mappedkeys); i++) {
		if (mappedkeys[i] == k)
			break;
	}
	if (i == LEN(mappedkeys)) {
		if ((k & 0xFFFF) < 0xFD00)
			return NULL;
	}

	for (kp = key; kp < key + LEN(key); kp++) {
		if (kp->k != k)
			continue;

		if (!match(kp->mask, state))
			continue;

		if (IS_SET(MODE_APPKEYPAD) ? kp->appkey < 0 : kp->appkey > 0)
			continue;
		if (IS_SET(MODE_NUMLOCK) && kp->appkey == 2)
			continue;

		if (IS_SET(MODE_APPCURSOR) ? kp->appcursor < 0 : kp->appcursor > 0)
			continue;

		return kp->s;
	}

	return NULL;
}

void
kpress(XEvent *ev)
{
	XKeyEvent *e = &ev->xkey;
	KeySym ksym = NoSymbol;
	char buf[64], *customkey;
	int len;
	Rune c;
	Status status;
	Shortcut *bp;

	if (IS_SET(MODE_KBDLOCK))
		return;

	if (xw.ime.xic) {
		len = XmbLookupString(xw.ime.xic, e, buf, sizeof buf, &ksym, &status);
		if (status == XBufferOverflow)
			return;
	} else {
		len = XLookupString(e, buf, sizeof buf, &ksym, NULL);
	}
	/* 1. shortcuts */
	for (bp = shortcuts; bp < shortcuts + LEN(shortcuts); bp++) {
		if (ksym == bp->keysym && match(bp->mod, e->state)) {
			bp->func(&(bp->arg));
			return;
		}
	}

	/* 2. custom keys from config.h */
	if ((customkey = kmap(ksym, e->state))) {
		if (tviewoffset())
			tscrollback(0);
		ttywrite(customkey, strlen(customkey), 1);
		return;
	}

	/* 3. composed string from input method */
	if (len == 0)
		return;
	if (len == 1 && e->state & Mod1Mask) {
		if (IS_SET(MODE_8BIT)) {
			if (*buf < 0177) {
				c = *buf | 0x80;
				len = utf8encode(c, buf);
			}
		} else {
			buf[1] = buf[0];
			buf[0] = '\033';
			len = 2;
		}
	}
	if (tviewoffset())
		tscrollback(0);
	ttywrite(buf, len, 1);
}

void
cmessage(XEvent *e)
{
	/*
	 * See xembed specs
	 *  http://standards.freedesktop.org/xembed-spec/xembed-spec-latest.html
	 */
	if (e->xclient.message_type == xw.xembed && e->xclient.format == 32) {
		if (e->xclient.data.l[1] == XEMBED_FOCUS_IN) {
			win.mode |= MODE_FOCUSED;
			xseturgency(0);
		} else if (e->xclient.data.l[1] == XEMBED_FOCUS_OUT) {
			xsetmode(0, MODE_FOCUSED);
		}
	} else if (e->xclient.data.l[0] == xw.wmdeletewin) {
		ttyhangup();
		exit(0);
	}
}

void
resize(XEvent *e)
{
	if (e->xconfigure.width == win.w && e->xconfigure.height == win.h)
		return;

	cresize(e->xconfigure.width, e->xconfigure.height);
}

void
run(void)
{
	XEvent ev;
	int w = win.w, h = win.h;
	fd_set rfd, wfd;
	int xfd = XConnectionNumber(xw.dpy), ttyfd, xev, input;
	struct timespec seltv, *tv;
	double now, timeout, deadline, trigger = 0., drawat = -1., blinkat = -1.;

	/* Waiting for window mapping */
	do {
		XNextEvent(xw.dpy, &ev);
		/*
		 * This XFilterEvent call is required because of XOpenIM. It
		 * does filter out the key event and some client message for
		 * the input method too.
		 */
		if (XFilterEvent(&ev, None))
			continue;
		if (ev.type == ConfigureNotify) {
			w = ev.xconfigure.width;
			h = ev.xconfigure.height;
		}
	} while (ev.type != MapNotify);

	cresize(w, h);
	ttyfd = ttynew(opt_line, shell, opt_io, opt_cmd, win.tw, win.th);

	for (;;) {
		FD_ZERO(&rfd);
		FD_ZERO(&wfd);
		if (ttyalive())
			FD_SET(ttyfd, &rfd);
		FD_SET(xfd, &rfd);
		if (ttypending())
			FD_SET(ttyfd, &wfd);

		deadline = drawat >= 0 ? drawat : blinkat;
		if (trailnext >= 0 && (deadline < 0 || trailnext < deadline))
			deadline = trailnext;
		if (autoscrollat >= 0 && (deadline < 0 || autoscrollat < deadline))
			deadline = autoscrollat;
		tv = NULL;
		if (XPending(xw.dpy)) {
			seltv = (struct timespec){0};
			tv = &seltv;
		} else if (deadline >= 0) {
			timeout = MAX(0., deadline - xclock());
			seltv.tv_sec = timeout / 1E3;
			seltv.tv_nsec = 1E6 * (timeout - 1E3 * seltv.tv_sec);
			tv = &seltv;
		}
		if (pselect(MAX(xfd, ttyfd) + 1, &rfd, &wfd, NULL, tv, NULL) < 0) {
			if (errno == EINTR)
				continue;
			die("select failed: %s\n", strerror(errno));
		}

		input = FD_ISSET(ttyfd, &rfd) && ttyread();
		if (ttypending() && (input || FD_ISSET(ttyfd, &wfd)))
			ttyflush();
		xev = 0;
		while (XPending(xw.dpy)) {
			xev = 1;
			XNextEvent(xw.dpy, &ev);
			if (XFilterEvent(&ev, None))
				continue;
			if (handler[ev.type])
				(handler[ev.type])(&ev);
		}
		now = xclock();
		autoscrolltick(now);
		/* Batch terminal updates until a short idle period or the latency limit. */
		if (input || xev) {
			if (drawat < 0)
				trigger = now;
			drawat = now + (maxlatency > 0.
			    ? MAX(0., (maxlatency - (now - trigger)) / maxlatency * minlatency) : 0.);
		}
		deadline = drawat >= 0 ? drawat : blinkat;
		if (deadline < 0 || now < deadline) {
			xtrailframe(now);
			continue;
		}
		if (blinktimeout && tattrset(ATTR_BLINK)) {
			if (blinkat < 0) {
				win.mode &= ~MODE_BLINK;
				blinkat = now + blinktimeout;
			} else if (now >= blinkat) {
				win.mode ^= MODE_BLINK;
				tsetdirtattr(ATTR_BLINK);
				blinkat = now + blinktimeout;
			}
		} else {
			blinkat = -1.;
			win.mode &= ~MODE_BLINK;
		}
		draw();
		XFlush(xw.dpy);
		drawat = -1.;
	}
}

void
usage(void)
{
	die("usage: %s [-aivN] [-c class] [-f font] [-g geometry]"
	    " [-A opacity] [-n name] [-o file]\n"
	    "          [-T title] [-t title] [-w windowid]"
	    " [[-e] command [args ...]]\n"
	    "       %s [-aivN] [-c class] [-f font] [-g geometry]"
	    " [-A opacity] [-n name] [-o file]\n"
	    "          [-T title] [-t title] [-w windowid] -l line"
	    " [stty_args ...]\n", argv0, argv0);
}

int
main(int argc, char *argv[])
{
	xw.l = xw.t = 0;
	xw.isfixed = False;

	ARGBEGIN {
	case 'A': {
		char *arg = EARGF(usage()), *end;
		double alpha = strtod(arg, &end);

		if (!*arg || *end || !BETWEEN(alpha, 0., 1.))
			usage();
		backgroundopacity = alpha;
		opt_alpha = 1;
		break;
	}
	case 'a':
		allowaltscreen = 0;
		break;
	case 'c':
		opt_class = EARGF(usage());
		break;
	case 'e':
		if (argc > 0)
			--argc, ++argv;
		goto run;
	case 'f':
		opt_font = EARGF(usage());
		break;
	case 'g':
		xw.gm = XParseGeometry(EARGF(usage()),
				&xw.l, &xw.t, &cols, &rows);
		break;
	case 'i':
		xw.isfixed = 1;
		break;
	case 'o':
		opt_io = EARGF(usage());
		break;
	case 'l':
		opt_line = EARGF(usage());
		break;
	case 'N':
		traildisable = 1;
		break;
	case 'n':
		opt_name = EARGF(usage());
		break;
	case 't':
	case 'T':
		opt_title = EARGF(usage());
		break;
	case 'w':
		opt_embed = EARGF(usage());
		break;
	case 'v':
		puts("fat " VERSION);
		return 0;
	default:
		usage();
	} ARGEND;

run:
	fatconfapply();
	/* cursor_shape is a setting, so apply it after the file has been read. */
	xsetcursor(cursorshape);

	if (argc > 0) /* eat all remaining arguments */
		opt_cmd = argv;

	if (!opt_title)
		opt_title = (opt_line || !opt_cmd) ? "fat" : opt_cmd[0];

	setlocale(LC_CTYPE, "");
	XSetLocaleModifiers("");
	xinit();
	thistory(scrollbacklines);
	tnew(cols, rows);
	xsetenv();
	selinit();
	run();

	return 0;
}
