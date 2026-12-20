#include "test.h"
#include <math.h>
#include <string.h>
#include "guideline.h"

typedef struct { F3DSRoutePoint p[900]; int n; float x, z, h, d; } Builder;

static void add(Builder *b)
{
	F3DSRoutePoint *q = &b->p[b->n++];
	memset(q, 0, sizeof *q);
	q->x = b->x; q->z = b->z; q->dist = b->d; q->y = 2.0f;
}
static void straight(Builder *b, float len)
{
	for (float s = 0.0f; s < len; s += 2.0f) {
		b->x += sinf(b->h) * 2.0f; b->z += cosf(b->h) * 2.0f; b->d += 2.0f; add(b);
	}
}
static void arc(Builder *b, float r, float deg)
{
	const float len = fabsf(r) * deg * 0.0174533f;
	for (float s = 0.0f; s < len; s += 2.0f) {
		b->h -= 2.0f / r;
		b->x += sinf(b->h) * 2.0f; b->z += cosf(b->h) * 2.0f; b->d += 2.0f; add(b);
	}
}

void test_guideline(void)
{
	static Builder b;
	F3DSGuidePoint g[GUIDE_MAX];
	memset(&b, 0, sizeof b);
	add(&b);
	straight(&b, 300.0f);
	arc(&b, 20.0f, 90.0f);
	straight(&b, 300.0f);

	CHECK(guideline_build(NULL, 0, 0.0f, 100.0f, true, g, GUIDE_MAX) == 0);
	CHECK(guideline_build(b.p, b.n, 0.0f, 5.0f, true, g, GUIDE_MAX) == 0);

	/* On the straight the line allows full speed; the hairpin ahead asks for less. */
	int n = guideline_build(b.p, b.n, 0.0f, 150.0f, true, g, GUIDE_MAX);
	CHECK(n > 20 && n <= GUIDE_MAX);
	CHECK(g[0].dist == 0.0f && fabsf(g[n - 1].dist - (float)(n - 1) * GUIDE_STEP) < 0.01f);
	CHECK(g[0].hasY && g[0].y == 2.0f);
	CHECK(g[0].speed >= 55.0f);

	n = guideline_build(b.p, b.n, 200.0f, 180.0f, false, g, GUIDE_MAX);
	CHECK(n > 25 && !g[0].hasY);
	float lowest = 99.0f;
	int at = 0;
	for (int i = 0; i < n; ++i)
		if (g[i].speed < lowest) { lowest = g[i].speed; at = i; }
	CHECK(lowest < 17.0f && lowest > 5.0f);
	/* The bend starts 100 m ahead: braking is spread over the points before. */
	CHECK(g[at].dist > 90.0f && g[at].dist < 150.0f);
	for (int i = 0; i < at; ++i)
		CHECK(g[i].speed >= g[i + 1].speed - 0.001f);
	for (int i = 0; i + 1 < n; ++i) {
		const float a = g[i].speed, c = g[i + 1].speed;
		CHECK(c >= a - 0.001f - 0.0f || a - c <= 8.0f);
	}
	CHECK(g[0].speed > lowest + 5.0f);

	/* The colour compares the car with the advice. */
	CHECK(guideline_class(20.0f, 20.0f) == GUIDE_GREEN && guideline_class(10.0f, 20.0f) == GUIDE_GREEN);
	CHECK(guideline_class(24.0f, 20.0f) == GUIDE_YELLOW && guideline_class(30.0f, 20.0f) == GUIDE_RED);
	CHECK(guideline_class(5.0f, 0.0f) == GUIDE_RED);

	/* Near the end of the route the line stops there. */
	n = guideline_build(b.p, b.n, b.p[b.n - 1].dist - 30.0f, 200.0f, true, g, GUIDE_MAX);
	CHECK(n >= 3 && n <= 7);
}
