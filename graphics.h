/* See LICENSE for license details. */
#ifndef FAT_GRAPHICS_H
#define FAT_GRAPHICS_H

#include <stddef.h>

#define GFX_CHUNK_SIZE 4096
#define GFX_HEADER_SIZE 512
#define GFX_APC_SIZE (1 + GFX_HEADER_SIZE + 1 + GFX_CHUNK_SIZE)

typedef struct { int cols, rows, cw, ch; } GfxGrid;
typedef struct {
	int cols, rows, changed;
	char reply[192];
} GfxResult;

enum { GFX_BACK = 1, GFX_MID = 2, GFX_FRONT = 4 };

void gfxcancel(void);
void gfxscreen(int);
void gfxclear(void);
void gfxreset(void);
void gfxscroll(GfxGrid, int, int, int);
void gfxresize(GfxGrid, int);
GfxResult gfxcommand(const char *, size_t, int, GfxGrid, int, int);

/* X11 declarations are only needed by the renderer. */
#ifdef FAT_GRAPHICS_X11
#include <X11/Xlib.h>
#include <X11/extensions/Xrender.h>
void gfxinit(Display *, Window, size_t);
unsigned gfxlayers(GfxGrid, int);
void gfxdraw(Picture, GfxGrid, int, int, unsigned);
#endif

#endif
