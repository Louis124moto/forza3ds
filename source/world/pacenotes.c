#include "pacenotes.h"
#include <stdio.h>

#define STEP 4.0f          /* m between resampled points */
#define MAX_POINTS 512     /* horizon / STEP, with margin */
#define BEND_CURVATURE (1.0f / 260.0f)
#define MERGE_GAP 3        /* steps of straight that do not split a bend */

int pace_grade(float radius)
{
	if (radius < 20.0f) return 1;
	if (radius < 34.0f) return 2;
	if (radius < 55.0f) return 3;
	if (radius < 90.0f) return 4;
	if (radius < 150.0f) return 5;
	return 6;
}

float pace_speed(float radius)
{
	/* Lateral acceleration rises with the radius: tyres and nerve. */
	const float lat = 6.5f + 4.0f * fminf(radius / 150.0f, 1.0f);
	return clampf(sqrtf(lat * fmaxf(radius, 6.0f)), 5.0f, 60.0f);
}

/* Position of the route at distance d from its start. */
static void route_xz(const F3DSRoutePoint *p, int count, float d, int *hint, float *x, float *z)
{
	int i = *hint;
	while (i + 2 < count && p[i + 1].dist < d)
		++i;
	*hint = i;
	const float a = p[i].dist, b = p[i + 1].dist;
	const float t = b > a ? clampf((d - a) / (b - a), 0.0f, 1.0f) : 0.0f;
	*x = p[i].x + (p[i + 1].x - p[i].x) * t;
	*z = p[i].z + (p[i + 1].z - p[i].z) * t;
}

int pacenotes_scan(const F3DSRoutePoint *pts, int count, float progress, float horizon,
	F3DSPaceNote *out, int max)
{
	if (!pts || count < 3 || max <= 0)
		return 0;
	const float end = fminf(progress + horizon, pts[count - 1].dist);
	int n = (int)((end - progress) / STEP);
	if (n < 4)
		return 0;
	if (n > MAX_POINTS)
		n = MAX_POINTS;
	static float xs[MAX_POINTS + 1], zs[MAX_POINTS + 1], head[MAX_POINTS + 1];
	int hint = 0;
	/* The search starts near the car: skip what is behind. */
	while (hint + 2 < count && pts[hint + 1].dist < progress)
		++hint;
	for (int i = 0; i <= n; ++i)
		route_xz(pts, count, progress + (float)i * STEP, &hint, &xs[i], &zs[i]);
	for (int i = 0; i < n; ++i)
		head[i] = atan2f(xs[i + 1] - xs[i], zs[i + 1] - zs[i]);
	/* Signed curvature over a short window. The heading grows towards +X, which is
	 * on the left of a car heading north: positive turns left. */
	static float kappa[MAX_POINTS + 1];
	for (int i = 0; i < n; ++i) {
		const int a = i > 1 ? i - 2 : 0, b = i + 2 < n ? i + 2 : n - 1;
		kappa[i] = b > a ? wrap_angle(head[b] - head[a]) / ((float)(b - a) * STEP) : 0.0f;
	}
	int found = 0;
	int i = 0;
	float lastEnd = -1000.0f;
	int lastDir = -1;
	while (i < n && found < max) {
		if (fabsf(kappa[i]) < BEND_CURVATURE) {
			++i;
			continue;
		}
		const int dir = kappa[i] > 0.0f ? PACE_LEFT : PACE_RIGHT;
		int j = i, gap = 0, last = i;
		while (j < n && gap <= MERGE_GAP) {
			const bool same = fabsf(kappa[j]) >= BEND_CURVATURE && (kappa[j] > 0.0f) == (dir == PACE_LEFT);
			if (same) {
				last = j;
				gap = 0;
			} else
				++gap;
			++j;
		}
		const int first = i;
		float angle = 0.0f, tight = 0.0f;
		for (int k = first; k <= last; ++k) {
			angle += fabsf(kappa[k]) * STEP;
			tight = fmaxf(tight, fabsf(kappa[k]));
		}
		/* Radius of the tightest part, with a floor against noise. */
		const float radius = 1.0f / fmaxf(tight, 1.0f / 600.0f);
		const float length = (float)(last - first + 1) * STEP;
		const int third = (last - first + 1) / 3;
		float early = 0.0f, late = 0.0f;
		for (int k = first; k < first + third + 1 && k <= last; ++k)
			early = fmaxf(early, fabsf(kappa[k]));
		for (int k = last - third; k <= last; ++k)
			late = fmaxf(late, fabsf(kappa[k < first ? first : k]));
		if (angle > 0.20f || radius < 150.0f) {
			F3DSPaceNote *note = &out[found];
			note->dir = (uint8_t)dir;
			note->grade = (uint8_t)pace_grade(radius);
			note->flags = 0;
			if (length > 80.0f)
				note->flags |= PACE_LONG;
			if (third >= 1 && late > early * 1.35f)
				note->flags |= PACE_TIGHTENS;
			else if (third >= 1 && early > late * 1.35f)
				note->flags |= PACE_OPENS;
			note->dist = (float)first * STEP;
			note->length = length;
			note->radius = radius;
			note->angle = angle * 57.2958f;
			if (found > 0 && lastDir != dir && note->dist - lastEnd < 40.0f) {
				out[found - 1].flags |= PACE_CHICANE;
			}
			lastEnd = note->dist + length;
			lastDir = dir;
			++found;
		}
		i = last + 1;
	}
	return found;
}

void pace_text(const F3DSPaceNote *n, char *out, int size)
{
	const char *side = n->dir == PACE_LEFT ? "Gauche" : "Droite";
	char grade[16];
	if (n->grade == 1)
		snprintf(grade, sizeof(grade), "épingle");
	else if (n->grade == 6)
		snprintf(grade, sizeof(grade), "ouvert");
	else
		snprintf(grade, sizeof(grade), "%d", n->grade);
	const char *tail = (n->flags & PACE_TIGHTENS) ? " se ferme" : (n->flags & PACE_OPENS) ? " s'ouvre" : "";
	snprintf(out, (size_t)size, "%s %s%s%s", side, grade, tail, (n->flags & PACE_CHICANE) ? " chicane" : "");
}
