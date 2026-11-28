/* See LICENSE for license details. */
#ifndef FAT_TRAIL_H
#define FAT_TRAIL_H

enum { TRAIL_FRAME_MS = 16, TRAIL_BANDS = 2 };

typedef struct { int x, y, w, h; } TrailRect;
typedef struct { double x, y; } TrailPoint;
typedef struct {
	TrailPoint point[3];
	double opacity;
} TrailPoly;

typedef struct {
	TrailRect head;
	TrailPoint start, tip;
	double started, phase;
	int active;
} Trail;

void trailreset(Trail *);
int trailupdate(Trail *, TrailRect, double, unsigned, double);
int trailpolygons(const Trail *, TrailPoly [TRAIL_BANDS]);

#endif
