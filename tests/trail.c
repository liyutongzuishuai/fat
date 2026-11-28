/* See LICENSE for license details. */
#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "trail.h"

int
main(void)
{
	Trail trail = {0};
	TrailRect left = {2, 2, 9, 15}, right = {92, 2, 9, 15};
	TrailRect down = {92, 152, 9, 15}, bar = {92, 152, 2, 15};
	TrailPoly poly[TRAIL_BANDS];
	TrailPoint base;
	double tip;
	int band, vertex;

	assert(!trailupdate(&trail, left, 10., 150, 60.));
	assert(trailupdate(&trail, right, 11., 150, 60.));
	assert(fabs(trail.tip.x - (right.x + right.w * 0.5 - 60.)) < 0.001);
	assert(trailpolygons(&trail, poly) == TRAIL_BANDS);
	for (band = 0; band < TRAIL_BANDS; band++)
		for (vertex = 0; vertex < 3; vertex++)
			assert(poly[band].point[vertex].x <= right.x);
	tip = trail.tip.x;
	assert(trailupdate(&trail, right, 61., 150, 60.));
	assert(trail.tip.x > tip);
	assert(!trailupdate(&trail, right, 161., 150, 60.));
	assert(!trailpolygons(&trail, poly));
	assert(trailupdate(&trail, down, 180., 150, 60.));
	assert(trailpolygons(&trail, poly) == TRAIL_BANDS);
	for (band = 0; band < TRAIL_BANDS; band++)
		for (vertex = 0; vertex < 3; vertex++)
			assert(poly[band].point[vertex].y <= down.y);
	assert(!trailupdate(&trail, bar, 196., 150, 60.));
	assert(!trailupdate(&trail, left, 212., 0, 60.));
	trailreset(&trail);
	assert(!trailupdate(&trail, right, 230., 150, 60.));
	assert(trailupdate(&trail, left, 240., 150, 60.));
	assert(trailupdate(&trail, right, 255., 150, 60.));
	assert(trail.tip.x < right.x);
	trailreset(&trail);
	assert(!trailupdate(&trail, (TrailRect){83, 137, 9, 15}, 300., 150, 60.));
	assert(trailupdate(&trail, down, 310., 150, 60.));
	assert(trailpolygons(&trail, poly) == TRAIL_BANDS);
	base = poly[0].point[0];
	assert(trailupdate(&trail, down, 326., 150, 60.));
	assert(trailpolygons(&trail, poly) == TRAIL_BANDS);
	assert(poly[0].point[0].x == base.x && poly[0].point[0].y == base.y);
	puts("cursor trail geometry OK");
	return 0;
}
