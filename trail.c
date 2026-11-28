/* See LICENSE for license details. */
#include <math.h>

#include "trail.h"

void
trailreset(Trail *t)
{
	*t = (Trail){0};
}

int
trailupdate(Trail *t, TrailRect head, double now, unsigned duration, double limit)
{
	TrailPoint center = {head.x + head.w * 0.5, head.y + head.h * 0.5};
	TrailPoint tip = center;
	double dx, dy, len, ease;

	if (!duration || limit <= 0 || head.w <= 0 || head.h <= 0 ||
	    head.w != t->head.w || head.h != t->head.h) {
		*t = (Trail){.head = head, .tip = center};
		return 0;
	}
	if (t->active) {
		t->phase = fmin(1., fmax(0., (now - t->started) / duration));
		ease = 1. - t->phase;
		ease *= ease;
		tip.x = t->head.x + head.w * 0.5;
		tip.y = t->head.y + head.h * 0.5;
		tip.x += (t->start.x - tip.x) * ease;
		tip.y += (t->start.y - tip.y) * ease;
	}
	if (t->head.x != head.x || t->head.y != head.y) {
		if (!t->active)
			tip = (TrailPoint){t->head.x + head.w * 0.5, t->head.y + head.h * 0.5};
		dx = tip.x - center.x;
		dy = tip.y - center.y;
		len = hypot(dx, dy);
		if (len > limit) {
			tip.x = center.x + dx * limit / len;
			tip.y = center.y + dy * limit / len;
		}
		t->start = tip;
		t->started = now;
		t->phase = 0.;
		t->active = 1;
	}
	t->head = head;
	t->tip = tip;
	t->active = t->active && t->phase < 1. &&
	    (fabs(tip.x - center.x) > head.w * 0.5 + 0.5 ||
	     fabs(tip.y - center.y) > head.h * 0.5 + 0.5);
	return t->active;
}

int
trailpolygons(const Trail *t, TrailPoly poly[TRAIL_BANDS])
{
	TrailRect r = t->head;
	TrailPoint a, b, center = {r.x + r.w * 0.5, r.y + r.h * 0.5};
	double dx = t->tip.x - center.x, dy = t->tip.y - center.y;
	double xweight, yweight, extent, spread, tail, opacity;
	int horizontal;
	int i;

	if (!t->active)
		return 0;
	/* Choose the first cell edge crossed along the direction of the lag. */
	xweight = fabs(t->start.x - center.x) / r.w;
	yweight = fabs(t->start.y - center.y) / r.h;
	horizontal = xweight >= yweight;
	if (horizontal) {
		center.x += copysign(r.w * 0.5, dx);
		center.y += (t->start.y - center.y) * (0.27 / xweight);
		a = (TrailPoint){0., fmax(r.y - center.y, -r.h * 0.43)};
		b = (TrailPoint){0., fmin(r.y + r.h - center.y, r.h * 0.43)};
	} else {
		center.y += copysign(r.h * 0.5, dy);
		center.x += (t->start.x - center.x) * (0.27 / yweight);
		a = (TrailPoint){fmax(r.x - center.x, -r.w * 0.43), 0.};
		b = (TrailPoint){fmin(r.x + r.w - center.x, r.w * 0.43), 0.};
	}
	dx = t->tip.x - center.x;
	dy = t->tip.y - center.y;
	extent = horizontal ? fabs(dx) : fabs(dy);
	opacity = (1. - t->phase) * fmin(1., extent / 4.);
	for (i = 0; i < TRAIL_BANDS; i++) {
		spread = i ? 0.62 : 1.;
		tail = i ? 0.64 : 1.;
		poly[i] = (TrailPoly){
			.point = {{center.x + a.x * spread, center.y + a.y * spread},
			          {center.x + b.x * spread, center.y + b.y * spread},
			          {center.x + dx * tail, center.y + dy * tail}},
			.opacity = opacity * (i ? 0.85 : 0.48),
		};
	}
	return TRAIL_BANDS;
}
