#include "guideline.h"
#include "pacenotes.h"
#include <math.h>

#define BRAKE 7.0f          /* m/s2 a driver can count on to slow down */
#define WINDOW 2            /* points on each side to measure a bend */
#define MAX_RADIUS 1000.0f

static void route_xyz(const F3DSRoutePoint *p, int count, float d, int *hint, float *x, float *z, float *y)
{
	int i = *hint;
	while (i + 2 < count && p[i + 1].dist < d)
		++i;
	*hint = i;
	const float a = p[i].dist, b = p[i + 1].dist;
	const float t = b > a ? clampf((d - a) / (b - a), 0.0f, 1.0f) : 0.0f;
	*x = p[i].x + (p[i + 1].x - p[i].x) * t;
	*z = p[i].z + (p[i + 1].z - p[i].z) * t;
	*y = p[i].y + (p[i + 1].y - p[i].y) * t;
}

static float angle_diff(float a, float b)
{
	float d = b - a;
	while (d > F3DS_PI) d -= 2.0f * F3DS_PI;
	while (d < -F3DS_PI) d += 2.0f * F3DS_PI;
	return d;
}

int guideline_build(const F3DSRoutePoint *pts, int count, float progress, float horizon,
	bool hasY, F3DSGuidePoint *out, int max)
{
	if (!pts || !out || count < 3 || max < 2)
		return 0;
	const float end = fminf(progress + horizon, pts[count - 1].dist);
	int n = (int)((end - progress) / GUIDE_STEP) + 1;
	if (n < 3)
		return 0;
	if (n > max)
		n = max;
	int hint = 0;
	while (hint + 2 < count && pts[hint + 1].dist < progress)
		++hint;
	for (int i = 0; i < n; ++i) {
		out[i].dist = (float)i * GUIDE_STEP;
		out[i].hasY = hasY;
		route_xyz(pts, count, progress + out[i].dist, &hint, &out[i].x, &out[i].z, &out[i].y);
	}
	/* Radius at each point from the heading change over a short window. */
	float head[GUIDE_MAX];
	for (int i = 0; i < n - 1; ++i)
		head[i] = atan2f(out[i + 1].x - out[i].x, out[i + 1].z - out[i].z);
	head[n - 1] = head[n - 2];
	for (int i = 0; i < n; ++i) {
		const int a = i - WINDOW < 0 ? 0 : i - WINDOW, b = i + WINDOW > n - 1 ? n - 1 : i + WINDOW;
		const float arc = (float)(b - a) * GUIDE_STEP;
		const float turn = fabsf(angle_diff(head[a], head[b]));
		const float kappa = arc > 0.0f ? turn / arc : 0.0f;
		const float radius = kappa > 1.0f / MAX_RADIUS ? 1.0f / kappa : MAX_RADIUS;
		out[i].speed = pace_speed(radius);
	}
	/* Slow down in time for what follows. */
	for (int i = n - 2; i >= 0; --i) {
		const float limit = sqrtf(out[i + 1].speed * out[i + 1].speed + 2.0f * BRAKE * GUIDE_STEP);
		if (out[i].speed > limit)
			out[i].speed = limit;
	}
	return n;
}

int guideline_class(float carSpeed, float speed)
{
	const float ratio = carSpeed / fmaxf(speed, 1.0f);
	return ratio <= 1.05f ? GUIDE_GREEN : ratio <= 1.30f ? GUIDE_YELLOW : GUIDE_RED;
}
