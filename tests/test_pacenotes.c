#include "test.h"
#include <math.h>
#include <string.h>
#include "pacenotes.h"

/* A route made of straights and circular arcs: a turn of "deg" degrees at
 * radius r (positive = right), starting at the current pose. */
typedef struct { F3DSRoutePoint p[900]; int n; float x, z, h, d; } Builder;

static void add(Builder *b)
{
	F3DSRoutePoint *q = &b->p[b->n++];
	memset(q, 0, sizeof *q);
	q->x = b->x; q->z = b->z; q->dist = b->d;
}

static void straight(Builder *b, float len)
{
	for (float s = 0.0f; s < len; s += 2.0f) {
		b->x += sinf(b->h) * 2.0f; b->z += cosf(b->h) * 2.0f; b->d += 2.0f;
		add(b);
	}
}

static void arc(Builder *b, float r, float deg)
{
	const float sign = r > 0.0f ? 1.0f : -1.0f;
	const float len = fabsf(r) * deg * 0.0174533f;
	for (float s = 0.0f; s < len; s += 2.0f) {
		b->h -= sign * 2.0f / fabsf(r);   /* the heading grows towards the left */
		b->x += sinf(b->h) * 2.0f; b->z += cosf(b->h) * 2.0f; b->d += 2.0f;
		add(b);
	}
}

static void start(Builder *b) { memset(b, 0, sizeof *b); add(b); }

void test_pacenotes(void)
{
	CHECK(pace_grade(12.0f) == 1 && pace_grade(25.0f) == 2 && pace_grade(40.0f) == 3);
	CHECK(pace_grade(70.0f) == 4 && pace_grade(120.0f) == 5 && pace_grade(400.0f) == 6);
	CHECK(pace_speed(15.0f) < pace_speed(60.0f) && pace_speed(60.0f) < pace_speed(200.0f));
	CHECK(pace_speed(0.0f) >= 5.0f && pace_speed(1e6f) <= 60.0f);

	static Builder b;
	F3DSPaceNote n[PACE_MAX];
	char text[64];

	start(&b);
	straight(&b, 400.0f);
	CHECK(pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, PACE_MAX) == 0);

	/* A right 90 at 45 m after 120 m of straight. */
	start(&b);
	straight(&b, 120.0f);
	arc(&b, 45.0f, 90.0f);
	straight(&b, 200.0f);
	int k = pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, PACE_MAX);
	CHECKF(k == 1, "bends %d", k);
	if (k == 1) {
		CHECK(n[0].dir == PACE_RIGHT);
		CHECKF(n[0].grade == 3, "grade %d radius %f", n[0].grade, n[0].radius);
		CHECKF(fabsf(n[0].dist - 120.0f) < 16.0f, "starts %f", n[0].dist);
		CHECKF(fabsf(n[0].angle - 90.0f) < 20.0f, "angle %f", n[0].angle);
		pace_text(&n[0], text, sizeof text);
		CHECKF(strcmp(text, "Droite 3") == 0, "text %s", text);
	}
	/* Seen from further on: the bend is nearer, and past it nothing is left. */
	k = pacenotes_scan(b.p, b.n, 80.0f, 300.0f, n, PACE_MAX);
	CHECK(k == 1 && n[0].dist < 60.0f);
	CHECK(pacenotes_scan(b.p, b.n, 330.0f, 300.0f, n, PACE_MAX) == 0);

	/* A left hairpin. */
	start(&b);
	straight(&b, 60.0f);
	arc(&b, -12.0f, 170.0f);
	straight(&b, 100.0f);
	k = pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, PACE_MAX);
	CHECK(k >= 1 && n[0].dir == PACE_LEFT && n[0].grade == 1);
	if (k >= 1) {
		pace_text(&n[0], text, sizeof text);
		CHECKF(strcmp(text, "Gauche épingle") == 0, "text %s", text);
	}

	/* An S: two bends the other way round, the first flagged as a chicane. */
	start(&b);
	straight(&b, 50.0f);
	arc(&b, 60.0f, 50.0f);
	arc(&b, -60.0f, 50.0f);
	straight(&b, 150.0f);
	k = pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, PACE_MAX);
	CHECKF(k == 2, "bends %d", k);
	if (k == 2) {
		CHECK(n[0].dir == PACE_RIGHT && n[1].dir == PACE_LEFT);
		CHECK((n[0].flags & PACE_CHICANE) != 0);
		CHECK(n[0].dist < n[1].dist);
	}

	/* A bend that closes in: wide then tight. */
	start(&b);
	straight(&b, 40.0f);
	arc(&b, 140.0f, 40.0f);
	arc(&b, 35.0f, 70.0f);
	straight(&b, 100.0f);
	k = pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, PACE_MAX);
	CHECK(k >= 1 && (n[0].flags & PACE_TIGHTENS) != 0);
	if (k >= 1) {
		pace_text(&n[0], text, sizeof text);
		CHECK(strstr(text, "se ferme") != NULL);
	}

	/* Rubbish in, nothing out. */
	CHECK(pacenotes_scan(NULL, 0, 0.0f, 300.0f, n, PACE_MAX) == 0);
	CHECK(pacenotes_scan(b.p, 2, 0.0f, 300.0f, n, PACE_MAX) == 0);
	CHECK(pacenotes_scan(b.p, b.n, 1e6f, 300.0f, n, PACE_MAX) == 0);
	CHECK(pacenotes_scan(b.p, b.n, 0.0f, 300.0f, n, 0) == 0);
}
