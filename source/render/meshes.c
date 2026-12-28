#include "meshes.h"
#include <string.h>
#include "rng.h"

#define F3DS_UP fvec3(0.0f, 1.0f, 0.0f)

static const F3DSColor WHITE = { 1.0f, 1.0f, 1.0f };

static FVec3 V3(float x, float y, float z) { return fvec3(x, y, z); }

/* Surface seen from the driver's seat (facing -Z). */
static void panel(F3DSBuilder *b, float x0, float y0, float x1, float y1, float z, F3DSColor c)
{
	mb_quad(b, V3(x0, y0, z), V3(x1, y0, z), V3(x1, y1, z), V3(x0, y1, z), V3(0, 0, -1), c);
}

/* Flat ring in the XY plane at depth z, facing along "face" (+1 or -1). */
static void annulus(F3DSBuilder *b, float cx, float cy, float z, float inner, float outer,
	float from, float sweep, int segments, float face, F3DSColor c)
{
	for (int i = 0; i < segments; ++i) {
		const float a0 = from + sweep * i / segments, a1 = from + sweep * (i + 1) / segments;
		mb_quad(b, V3(cx + sinf(a0) * inner, cy + cosf(a0) * inner, z),
			V3(cx + sinf(a0) * outer, cy + cosf(a0) * outer, z),
			V3(cx + sinf(a1) * outer, cy + cosf(a1) * outer, z),
			V3(cx + sinf(a1) * inner, cy + cosf(a1) * inner, z), V3(0, 0, face), c);
	}
}

/* ----------------------------------------------------------------- cars -- */

/* A slice across the body: half widths and heights at one station. */
typedef struct { float z, yBottom, yWaist, yTop, wBottom, wWaist, wTop; } Slice;

#define SLICES 8

/* Eight stations along the car; the ends are rounded off with a pair of
 * extra stations each, so the nose and tail curve instead of ending flat. */
static void body_slices(const F3DSCarVisual *v, Slice s[SLICES])
{
	const float w = v->halfWidth, l = v->halfLength, f = v->floorY, belt = v->beltY;
	const float rear = fmaxf(v->cabinRear, -l + 0.16f), front = fminf(v->cabinFront, l - 0.24f);
	const float z[SLICES] = { -l, -l + 0.04f, -l + 0.14f, rear, front, l - 0.20f, l - 0.08f, l };
	const float top[SLICES] = { belt - v->tailDrop - 0.11f, belt - v->tailDrop - 0.04f, belt - v->tailDrop,
		belt, belt, belt - v->noseDrop, belt - v->noseDrop - 0.05f, belt - v->noseDrop - 0.13f };
	const float wide[SLICES] = { 0.90f, 0.95f, 0.99f, 1.0f, 1.0f, 1.0f, 0.97f, 0.92f };
	const float rise[SLICES] = { 0.10f, 0.06f, 0.02f, 0.0f, 0.0f, 0.01f, 0.05f, 0.09f };
	for (int i = 0; i < SLICES; ++i) {
		s[i].z = z[i];
		s[i].yBottom = f + rise[i];
		s[i].yTop = fmaxf(top[i], s[i].yBottom + 0.14f);
		s[i].yWaist = lerpf(s[i].yBottom, s[i].yTop, 0.62f);
		s[i].wWaist = w * wide[i];
		s[i].wBottom = s[i].wWaist * 0.95f;
		s[i].wTop = s[i].wWaist * 0.91f;
	}
}

/* Cross section of the body at a station: seven rings from the sill up to the
 * edge of the roof deck, a full round flank and rounded shoulders. */
#define RINGS 7
#define WAIST 2
static void body_rings(const Slice *s, float y[RINGS], float x[RINGS])
{
	static const float up[4] = { 0.35f, 0.65f, 0.88f, 1.0f }, in[4] = { 0.20f, 0.60f, 0.95f, 1.0f };
	y[0] = s->yBottom;                              x[0] = s->wBottom * 0.96f;
	y[1] = lerpf(s->yBottom, s->yWaist, 0.35f);     x[1] = lerpf(s->wBottom, s->wWaist, 0.80f);
	y[2] = s->yWaist;                               x[2] = s->wWaist;
	for (int i = 0; i < 4; ++i) {
		y[3 + i] = lerpf(s->yWaist, s->yTop, up[i]);
		x[3 + i] = lerpf(s->wWaist, s->wTop, in[i]);
	}
	x[5] *= 0.97f;
	x[6] *= 0.80f;
}

/* The body is built from eight stations; between two of them it is smoothed
 * with a monotone cubic (no overshoot at the short end segments), so the
 * hood, roof and tail curve instead of running in straight facets. */
#define BODY_SUBDIV 4

static float monotone(const float *v, const float *z, int i, float t)
{
	const int last = SLICES - 1;
	const float h = z[i + 1] - z[i];
	const float d = (v[i + 1] - v[i]) / h;
	float m0, m1;
	if (i == 0)
		m0 = d;
	else {
		const float dp = (v[i] - v[i - 1]) / (z[i] - z[i - 1]);
		m0 = dp * d <= 0.0f ? 0.0f : 0.5f * (dp + d);
	}
	if (i + 1 == last)
		m1 = d;
	else {
		const float dn = (v[i + 2] - v[i + 1]) / (z[i + 2] - z[i + 1]);
		m1 = dn * d <= 0.0f ? 0.0f : 0.5f * (d + dn);
	}
	/* Keep the tangents inside the monotone zone. */
	if (d != 0.0f) {
		const float a = m0 / d, c = m1 / d;
		const float s = a * a + c * c;
		if (s > 9.0f) {
			const float k = 3.0f / sqrtf(s);
			m0 *= k;
			m1 *= k;
		}
	}
	const float t2 = t * t, t3 = t2 * t;
	return (2 * t3 - 3 * t2 + 1) * v[i] + (t3 - 2 * t2 + t) * h * m0 +
		(-2 * t3 + 3 * t2) * v[i + 1] + (t3 - t2) * h * m1;
}

/* Slice at fraction t of segment i. */
static Slice slice_between(const Slice *s, int i, float t)
{
	float z[SLICES], a[SLICES], b[SLICES], c[SLICES], d[SLICES], e[SLICES];
	for (int k = 0; k < SLICES; ++k) {
		z[k] = s[k].z; a[k] = s[k].yBottom; b[k] = s[k].yTop;
		c[k] = s[k].wWaist; d[k] = s[k].wBottom; e[k] = s[k].wTop;
	}
	Slice r;
	r.z = lerpf(s[i].z, s[i + 1].z, t);
	r.yBottom = monotone(a, z, i, t);
	r.yTop = monotone(b, z, i, t);
	r.yWaist = lerpf(r.yBottom, r.yTop, 0.62f);
	r.wWaist = monotone(c, z, i, t);
	r.wBottom = monotone(d, z, i, t);
	r.wTop = monotone(e, z, i, t);
	return r;
}

/* The lower body: sides, underside and both ends. With "lower" the band below
 * the waist is built, otherwise everything above, deck included. */
static void body_shell(F3DSBuilder *b, const F3DSCarVisual *v, bool lower, int subdiv, F3DSColor c)
{
	Slice s[SLICES];
	body_slices(v, s);
	const int from = lower ? 0 : WAIST, to = lower ? WAIST : RINGS - 1;
	static const float lean[RINGS] = { -0.3f, -0.1f, 0.1f, 0.25f, 0.5f, 1.0f, 1.8f };
	for (int seg = 0; seg + 1 < SLICES; ++seg) {
		if (s[seg + 1].z - s[seg].z < 0.01f)
			continue;
		for (int sub = 0; sub < subdiv; ++sub) {
			const Slice sa = slice_between(s, seg, (float)sub / (float)subdiv);
			const Slice se = slice_between(s, seg, (float)(sub + 1) / (float)subdiv);
			const Slice *a = &sa, *e = &se;
			const bool bed = v->style == F3DS_BODY_PICKUP && seg < 3;
			float ya[RINGS], xa[RINGS], ye[RINGS], xe[RINGS];
			body_rings(a, ya, xa);
			body_rings(e, ye, xe);
			for (int side = -1; side <= 1; side += 2) {
				const float k = (float)side;
				for (int r = from; r < to; ++r)
					mb_quad(b, V3(k * xa[r], ya[r], a->z), V3(k * xe[r], ye[r], e->z),
						V3(k * xe[r + 1], ye[r + 1], e->z), V3(k * xa[r + 1], ya[r + 1], a->z),
						V3(k, lean[r + 1], 0), c);
			}
			/* A pickup bed is left open; a cabin floor closes everything else. */
			if (!lower && !bed)
				mb_quad(b, V3(-xa[RINGS - 1], a->yTop, a->z), V3(xa[RINGS - 1], a->yTop, a->z),
					V3(xe[RINGS - 1], e->yTop, e->z), V3(-xe[RINGS - 1], e->yTop, e->z), F3DS_UP, c);
		}
	}
	for (int end = 0; end < 2; ++end) {
		const Slice *a = &s[end ? SLICES - 1 : 0];
		const float out = end ? 1.0f : -1.0f;
		float y[RINGS], x[RINGS];
		body_rings(a, y, x);
		for (int r = from; r < to; ++r)
			mb_quad(b, V3(-x[r], y[r], a->z), V3(x[r], y[r], a->z), V3(x[r + 1], y[r + 1], a->z),
				V3(-x[r + 1], y[r + 1], a->z), V3(0, 0, out), c);
	}
}

static float deck_height(const F3DSCarVisual *v, float z)
{
	Slice s[SLICES];
	body_slices(v, s);
	for (int i = 0; i + 1 < SLICES; ++i)
		if (z <= s[i + 1].z) {
			/* Same curve as the shell, so what sits on the deck sits on the metal. */
			const float u = clampf((z - s[i].z) / fmaxf(s[i + 1].z - s[i].z, 0.01f), 0.0f, 1.0f);
			return s[i + 1].z - s[i].z < 0.01f ? lerpf(s[i].yTop, s[i + 1].yTop, u) :
				slice_between(s, i, u).yTop;
		}
	return s[SLICES - 1].yTop;
}

static void wheel_arches(F3DSBuilder *b, const F3DSCarVisual *v, const F3DSVehicleDef *d)
{
	const float w = v->halfWidth, f = v->floorY, R = d->wheelRadius, axle = d->wheelBase * 0.5f;
	for (int s = -1; s <= 1; s += 2)
		for (int e = -1; e <= 1; e += 2) {
			const float z = e * axle, x = s * (w + 0.012f);
			const FVec3 out = V3((float)s, 0, 0);
			const FVec3 a = V3(x, f - 0.01f, z - R - 0.13f), c = V3(x, f - 0.01f, z + R + 0.13f);
			const FVec3 p = V3(x, 2.0f * R + 0.02f, z + R * 0.80f), q = V3(x, 2.0f * R + 0.02f, z - R * 0.80f);
			const FVec3 t = V3(x, 2.0f * R + 0.12f, z + R * 0.30f), u = V3(x, 2.0f * R + 0.12f, z - R * 0.30f);
			const F3DSColor black = RGBF(0.035f, 0.035f, 0.04f);
			mb_quad(b, a, c, p, q, out, black);
			mb_quad(b, q, p, t, u, out, black);
		}
}

static void flares(F3DSBuilder *b, const F3DSCarVisual *v, const F3DSVehicleDef *d, F3DSColor c)
{
	const float w = v->halfWidth, R = d->wheelRadius, axle = d->wheelBase * 0.5f;
	for (int s = -1; s <= 1; s += 2)
		for (int e = -1; e <= 1; e += 2) {
			const float z = e * axle;
			mb_beam(b, V3(s * (w + 0.02f), 2.0f * R + 0.06f, z - R * 0.65f),
				V3(s * (w + 0.02f), 2.0f * R + 0.15f, z), 0.04f, c);
			mb_beam(b, V3(s * (w + 0.02f), 2.0f * R + 0.15f, z),
				V3(s * (w + 0.02f), 2.0f * R + 0.06f, z + R * 0.65f), 0.04f, c);
		}
}

/* A short upright cylinder lying along Z: lamps, exhaust, spare wheel. */
static void disc_z(F3DSBuilder *b, float cx, float cy, float z0, float z1, float radius, int sides,
	float face, F3DSColor c)
{
	for (int i = 0; i < sides; ++i) {
		const float a0 = (float)i / sides * 2.0f * F3DS_PI, a1 = (float)(i + 1) / sides * 2.0f * F3DS_PI;
		const FVec3 p0 = V3(cx + cosf(a0) * radius, cy + sinf(a0) * radius, z0);
		const FVec3 p1 = V3(cx + cosf(a1) * radius, cy + sinf(a1) * radius, z0);
		if (z1 - z0 > 0.001f)
			mb_quad(b, p0, p1, V3(p1.x, p1.y, z1), V3(p0.x, p0.y, z1),
				V3(cosf((a0 + a1) * 0.5f), sinf((a0 + a1) * 0.5f), 0), c);
		const float z = face > 0.0f ? z1 : z0;
		const FVec3 cap[3] = { V3(cx, cy, z), V3(p0.x, p0.y, z), V3(p1.x, p1.y, z) };
		mb_tri(b, cap, NULL, V3(0, 0, face), c);
	}
}

/* A crowned roof: it falls away gently to the sides, the front and the back. */
static FVec3 roof_point(const F3DSCarVisual *v, int i, int j)
{
	const float u = (float)i / 3.0f - 1.0f, t = (float)j / 6.0f, e = 2.0f * t - 1.0f;
	const float x = u * v->halfWidth * 0.70f;
	const float y = v->roofY - 0.030f * u * u * u * u - 0.020f * e * e * e * e;
	return V3(x, y, lerpf(v->roofRear + 0.02f, v->roofFront - 0.03f, t));
}

static void roof_shell(F3DSBuilder *b, const F3DSCarVisual *v, F3DSColor c)
{
	const float w = v->halfWidth, low = v->roofY - 0.070f;
	for (int i = 0; i < 6; ++i)
		for (int j = 0; j < 6; ++j)
			mb_quad(b, roof_point(v, i, j), roof_point(v, i + 1, j), roof_point(v, i + 1, j + 1),
				roof_point(v, i, j + 1), F3DS_UP, c);
	/* The rounded edge down to the glass. */
	for (int j = 0; j < 6; ++j)
		for (int side = 0; side <= 6; side += 6) {
			const float k = side ? 1.0f : -1.0f;
			const FVec3 p = roof_point(v, side, j), q = roof_point(v, side, j + 1);
			mb_quad(b, p, q, V3(k * w * 0.765f, low, q.z), V3(k * w * 0.765f, low, p.z), V3(k, 0.6f, 0), c);
		}
	for (int i = 0; i < 6; ++i)
		for (int end = 0; end <= 6; end += 6) {
			const float out = end ? 1.0f : -1.0f, z = end ? v->roofFront + 0.04f : v->roofRear - 0.04f;
			const FVec3 p = roof_point(v, i, end), q = roof_point(v, i + 1, end);
			mb_quad(b, p, q, V3(q.x * 1.09f, low, z), V3(p.x * 1.09f, low, z), V3(0, 0.6f, out), c);
		}
}

/* The greenhouse: curved windscreen and rear window, flat side windows. */
static void greenhouse(F3DSBuilder *b, const F3DSCarVisual *v, F3DSColor c)
{
	const float w = v->halfWidth, y0 = v->beltY - 0.02f, y1 = v->roofY - 0.06f;
	const float bw = w * 0.87f, tw = w * 0.735f;
	for (int i = 0; i < 8; ++i) {
		const float u = (float)i / 4.0f - 1.0f, n = (float)(i + 1) / 4.0f - 1.0f;
		const float a = 1.0f - u * u, d = 1.0f - n * n;
		for (int end = 0; end < 2; ++end) {
			const float zb = end ? v->cabinFront : v->cabinRear, zt = end ? v->roofFront : v->roofRear;
			const float bulge = end ? 0.070f : -0.050f;
			mb_quad(b, V3(u * bw, y0, zb + bulge * a), V3(n * bw, y0, zb + bulge * d),
				V3(n * tw, y1, zt + bulge * 0.6f * d), V3(u * tw, y1, zt + bulge * 0.6f * a),
				V3((u + n) * 0.25f, 0.4f, end ? 1.0f : -1.0f), c);
		}
	}
	for (int s = -1; s <= 1; s += 2) {
		const float k = (float)s;
		mb_quad(b, V3(k * bw, y0, v->cabinRear), V3(k * bw, y0, v->cabinFront), V3(k * tw, y1, v->roofFront),
			V3(k * tw, y1, v->roofRear), V3(k, 0.3f, 0), c);
	}
}

static void car_exterior(F3DSBuilder *b, F3DSCarMesh *m, int car)
{
	const F3DSCarVisual *v = catalog_visual(car);
	F3DSVehicleDef d;
	catalog_def(car, &d);
	const float w = v->halfWidth, l = v->halfLength, f = v->floorY, belt = v->beltY, roof = v->roofY;
	const bool open = catalog_open_top(v);
	const bool twoTone = v->trim & F3DS_TRIM_TWO_TONE;
	const F3DSColor black = RGBF(0.07f, 0.07f, 0.08f), plastic = RGBF(0.13f, 0.13f, 0.14f);
	const float noseTop = belt - v->noseDrop - 0.12f;
	const float lampY = lerpf(f + 0.07f, noseTop, 0.74f);

	/* Paint. */
	uint32_t start = b->count;
	body_shell(b, v, false, BODY_SUBDIV, WHITE);
	if (!twoTone)
		body_shell(b, v, true, BODY_SUBDIV, WHITE);
	for (int s = -1; s <= 1; s += 2) {
		/* Pillars and mirrors. */
		mb_beam(b, V3(s * w * 0.88f, belt - 0.02f, v->cabinFront - 0.03f),
			V3(s * w * 0.75f, roof - 0.05f, v->roofFront), 0.040f, WHITE);
		if (!open) {
			mb_beam(b, V3(s * w * 0.88f, belt - 0.02f, v->cabinRear + 0.03f),
				V3(s * w * 0.75f, roof - 0.05f, v->roofRear), 0.055f, WHITE);
			if (v->cabinFront - v->cabinRear > 1.7f) {
				const float t = 0.46f;
				mb_beam(b, V3(s * w * 0.885f, belt - 0.02f, lerpf(v->cabinRear, v->cabinFront, t)),
					V3(s * w * 0.752f, roof - 0.05f, lerpf(v->roofRear, v->roofFront, t)), 0.035f, WHITE);
			}
		}
		mb_box(b, s * (w + 0.09f) - 0.09f, belt + 0.01f, v->cabinFront - 0.18f,
			s * (w + 0.09f) + 0.09f, belt + 0.13f, v->cabinFront - 0.03f, WHITE, MB_ALL);
	}
	if (!open)
		roof_shell(b, v, WHITE);
	if (v->trim & F3DS_TRIM_LIP)
		mb_box(b, -w * 0.84f, belt - v->tailDrop - 0.01f, -l + 0.04f, w * 0.84f,
			belt - v->tailDrop + 0.07f, -l + 0.22f, WHITE, MB_ALL);
	if (v->trim & F3DS_TRIM_WING)
		mb_box(b, -w * 0.90f, belt + 0.22f, -l + 0.02f, w * 0.90f, belt + 0.27f, -l + 0.34f, WHITE, MB_ALL);
	if (v->trim & F3DS_TRIM_SCOOP) {
		const float z = lerpf(v->cabinFront, l, 0.42f), y = deck_height(v, z);
		mb_frustum(b, y - 0.03f, z - 0.34f, z + 0.28f, 0.28f, y + 0.09f, z - 0.20f, z + 0.24f, 0.20f,
			WHITE, MB_SOLID);
	}
	if (v->trim & F3DS_TRIM_FLARES)
		flares(b, v, &d, twoTone ? RGBF(0.35f, 0.35f, 0.36f) : WHITE);
	m->paint = mb_since(b, start);
	mb_smooth(b, m->paint);
	/* Clear coat: the paint is deeper low down and lighter towards the roof. */
	for (uint32_t i = 0; i < m->paint.count; ++i) {
		F3DSVertex *pv = &b->data[m->paint.start + i];
		const float t = clampf((pv->y - f) / fmaxf(roof - f, 0.3f), 0.0f, 1.0f);
		/* Sober metallic: deep flanks, a lighter sheen on what looks at the sky. */
		const float sky = fmaxf((float)pv->ny / 127.0f, 0.0f);
		const float shade = fminf(0.72f + 0.20f * sqrtf(t) + 0.08f * sky, 1.0f);
		pv->r = (uint8_t)(pv->r * shade);
		pv->g = (uint8_t)(pv->g * shade);
		pv->b = (uint8_t)(pv->b * shade);
	}

	/* Glass: the whole greenhouse, or only the windscreen of an open car. */
	start = b->count;
	const F3DSColor glass = RGBF(0.10f, 0.15f, 0.20f);
	if (!open) {
		greenhouse(b, v, glass);
	} else {
		mb_quad(b, V3(-w * 0.86f, belt, v->cabinFront), V3(w * 0.86f, belt, v->cabinFront),
			V3(w * 0.74f, roof - 0.07f, v->roofFront), V3(-w * 0.74f, roof - 0.07f, v->roofFront),
			V3(0, 0.4f, 1), glass);
	}
	m->glass = mb_since(b, start);

	/* Matte parts. */
	start = b->count;
	if (twoTone)
		body_shell(b, v, true, BODY_SUBDIV, plastic);
	wheel_arches(b, v, &d);
	/* Underside. */
	mb_quad(b, V3(-w * 0.9f, f, -l + 0.15f), V3(w * 0.9f, f, -l + 0.15f), V3(w * 0.9f, f, l - 0.2f),
		V3(-w * 0.9f, f, l - 0.2f), V3(0, -1, 0), black);
	/* Grille, splitter, diffuser, number plate and exhaust. */
	mb_box(b, -w * 0.44f, f + 0.09f, l - 0.02f, w * 0.44f, f + 0.22f, l + 0.015f, black, MB_ALL);
	mb_box(b, -w * 0.98f, f - 0.05f, l - 0.26f, w * 0.98f, f + 0.04f, l + 0.04f, plastic, MB_ALL);
	mb_box(b, -w * 0.9f, f - 0.05f, -l - 0.04f, w * 0.9f, f + 0.09f, -l + 0.2f, plastic, MB_ALL);
	panel(b, -0.22f, f + 0.17f, 0.22f, f + 0.31f, -l - 0.012f, RGBF(0.92f, 0.94f, 0.90f));
	mb_box(b, -w * 0.62f, f - 0.02f, -l - 0.12f, -w * 0.45f, f + 0.08f, -l, RGBF(0.55f, 0.55f, 0.58f), MB_ALL);
	/* Side skirts. */
	for (int s = -1; s <= 1; s += 2)
		mb_box(b, s * w * 0.97f - 0.05f, f - 0.04f, -d.wheelBase * 0.5f + d.wheelRadius + 0.14f,
			s * w * 0.97f + 0.05f, f + 0.05f, d.wheelBase * 0.5f - d.wheelRadius - 0.14f, plastic, MB_ALL);
	if (v->trim & F3DS_TRIM_WING)
		for (int s = -1; s <= 1; s += 2)
			mb_box(b, s * w * 0.6f - 0.04f, belt - 0.12f, -l + 0.12f, s * w * 0.6f + 0.04f, belt + 0.23f,
				-l + 0.22f, black, MB_ALL);
	if (v->trim & F3DS_TRIM_STRIPES)
		for (int s = -1; s <= 1; s += 2) {
			const float x0 = s * 0.13f, x1 = s * 0.30f;
			const float z0 = v->cabinFront + 0.02f, z1 = l - 0.22f;
			mb_quad(b, V3(x0, deck_height(v, z0) + 0.008f, z0), V3(x1, deck_height(v, z0) + 0.008f, z0),
				V3(x1, deck_height(v, z1) + 0.008f, z1), V3(x0, deck_height(v, z1) + 0.008f, z1),
				F3DS_UP, RGBF(0.93f, 0.93f, 0.91f));
			if (!open)
				mb_quad(b, V3(x0, roof + 0.008f, v->roofRear + 0.06f), V3(x1, roof + 0.008f, v->roofRear + 0.06f),
					V3(x1, roof + 0.008f, v->roofFront - 0.08f), V3(x0, roof + 0.008f, v->roofFront - 0.08f),
					F3DS_UP, RGBF(0.93f, 0.93f, 0.91f));
		}
	if (v->trim & F3DS_TRIM_ROOF_RACK) {
		for (int s = -1; s <= 1; s += 2)
			mb_box(b, s * w * 0.58f - 0.02f, roof + 0.06f, v->roofRear + 0.10f, s * w * 0.58f + 0.02f,
				roof + 0.10f, v->roofFront - 0.12f, black, MB_ALL);
		for (int i = 0; i < 3; ++i) {
			const float z = lerpf(v->roofRear + 0.16f, v->roofFront - 0.18f, i * 0.5f);
			mb_box(b, -w * 0.66f, roof - 0.02f, z - 0.02f, w * 0.66f, roof + 0.09f, z + 0.02f, black, MB_ALL);
		}
	}
	if (v->trim & F3DS_TRIM_SPARE) {
		disc_z(b, 0.0f, belt - 0.10f, -l - 0.18f, -l - 0.01f, d.wheelRadius * 0.95f, 10, -1.0f, black);
		disc_z(b, 0.0f, belt - 0.10f, -l - 0.195f, -l - 0.19f, d.wheelRadius * 0.5f, 10, -1.0f,
			RGBF(0.55f, 0.56f, 0.60f));
	}
	if (v->trim & F3DS_TRIM_ROLL_BAR) {
		const float z = v->style == F3DS_BODY_PICKUP ? v->cabinRear - 0.20f : v->cabinRear + 0.30f;
		const float top = v->style == F3DS_BODY_BUGGY ? roof : fminf(roof - 0.02f, belt + 0.46f);
		for (int s = -1; s <= 1; s += 2) {
			mb_beam(b, V3(s * w * 0.78f, belt - 0.10f, z), V3(s * w * 0.70f, top, z), 0.04f, black);
			if (v->style == F3DS_BODY_BUGGY)
				mb_beam(b, V3(s * w * 0.70f, top, z), V3(s * w * 0.74f, roof - 0.04f, v->roofFront), 0.035f, black);
		}
		mb_beam(b, V3(-w * 0.70f, top - 0.02f, z), V3(w * 0.70f, top - 0.02f, z), 0.04f, black);
		if (v->style == F3DS_BODY_BUGGY)
			mb_beam(b, V3(-w * 0.74f, roof - 0.06f, v->roofFront), V3(w * 0.74f, roof - 0.06f, v->roofFront),
				0.035f, black);
	}
	if (v->style == F3DS_BODY_PICKUP) {
		const float y = belt - 0.34f;
		mb_quad(b, V3(-w * 0.88f, y, -l + 0.14f), V3(w * 0.88f, y, -l + 0.14f),
			V3(w * 0.88f, y, v->cabinRear), V3(-w * 0.88f, y, v->cabinRear), F3DS_UP, black);
	}
	if (open) {
		/* The seats can be seen from outside. */
		for (int s = -1; s <= 1; s += 2)
			mb_box(b, s * 0.34f - 0.22f, belt - 0.12f, v->cabinRear + 0.18f, s * 0.34f + 0.22f,
				belt + 0.24f, v->cabinRear + 0.34f, plastic, MB_ALL);
		mb_quad(b, V3(-w * 0.82f, belt + 0.004f, v->cabinRear + 0.10f), V3(w * 0.82f, belt + 0.004f, v->cabinRear + 0.10f),
			V3(w * 0.82f, belt + 0.004f, v->cabinFront - 0.06f), V3(-w * 0.82f, belt + 0.004f, v->cabinFront - 0.06f),
			F3DS_UP, black);
	}
	/* Fine detail: door cuts and handles, grille slats, tailpipes, indicators,
	 * wipers, mirror glass and an aerial. */
	{
		Slice sl[SLICES];
		body_slices(v, sl);
		float ry[RINGS], rx[RINGS];
		body_rings(&sl[3], ry, rx);
		const F3DSColor cut = RGBF(0.05f, 0.05f, 0.06f), chrome = RGBF(0.72f, 0.73f, 0.76f);
		const float doorA = v->cabinRear + 0.04f, doorB = lerpf(v->cabinRear, v->cabinFront, 0.50f),
			doorC = v->cabinFront - 0.04f;
		const bool wagon = v->style == F3DS_BODY_VAN;
		for (int side = -1; side <= 1; side += 2) {
			const float k = (float)side;
			const float cuts[3] = { doorA, doorB, doorC };
			for (int c = 0; c < (open ? 2 : 3); ++c) {
				const float z = open ? (c ? doorC : doorA + 0.4f) : cuts[c];
				for (int r = 0; r < RINGS - 2; ++r)
					mb_quad(b, V3(k * rx[r] * 1.004f, ry[r], z - 0.006f), V3(k * rx[r] * 1.004f, ry[r], z + 0.006f),
						V3(k * rx[r + 1] * 1.004f, ry[r + 1], z + 0.006f), V3(k * rx[r + 1] * 1.004f, ry[r + 1], z - 0.006f),
						V3(k, 0.1f, 0), cut);
			}
			/* Handles, one per door. */
			const float hy = lerpf(ry[WAIST], ry[WAIST + 1], 0.8f), hx = lerpf(rx[WAIST], rx[WAIST + 1], 0.8f);
			const int doors = (open || wagon) ? 1 : 2;
			for (int dI = 0; dI < doors; ++dI) {
				const float z = dI ? lerpf(v->cabinRear, v->cabinFront, 0.30f) : lerpf(v->cabinRear, v->cabinFront, 0.80f);
				mb_box(b, k * hx * 1.005f - 0.012f, hy - 0.012f, z - 0.07f, k * hx * 1.005f + 0.012f, hy + 0.012f,
					z + 0.07f, chrome, MB_ALL);
			}
			/* Tailpipes at both sides, round and polished. */
			disc_z(b, k * w * 0.55f, f + 0.045f, -l - 0.11f, -l - 0.01f, 0.045f, 8, -1.0f, chrome);
			/* Indicators at the nose corners, brake light bar across the tail. */
			panel(b, k * w * 0.86f - (k > 0 ? 0.0f : 0.07f), lampY - 0.03f, k * w * 0.86f + (k > 0 ? 0.07f : 0.0f),
				lampY + 0.02f, l + 0.0125f, RGBF(1.0f, 0.55f, 0.05f));
			/* Mirror glass. */
			panel(b, k * (w + 0.09f) - 0.075f, belt + 0.025f, k * (w + 0.09f) + 0.075f, belt + 0.115f,
				v->cabinFront - 0.184f, RGBF(0.30f, 0.34f, 0.38f));
		}
		/* Grille slats, wipers and the aerial. */
		for (int i = 0; i < 3; ++i)
			panel(b, -w * 0.40f, f + 0.115f + 0.035f * (float)i, w * 0.40f, f + 0.125f + 0.035f * (float)i,
				l + 0.018f, RGBF(0.22f, 0.22f, 0.24f));
		if (!open) {
			const float t = 0.13f, wy = belt + (roof - belt) * t, wz = v->cabinFront + (v->roofFront - v->cabinFront) * t + 0.072f;
			mb_beam(b, V3(-w * 0.55f, wy, wz), V3(-w * 0.02f, wy + 0.05f, wz + 0.01f), 0.008f, black);
			mb_beam(b, V3(w * 0.04f, wy, wz), V3(w * 0.57f, wy + 0.05f, wz + 0.01f), 0.008f, black);
			if (!(v->trim & F3DS_TRIM_ROOF_RACK) && !(v->trim & F3DS_TRIM_STRIPES))
				mb_beam(b, V3(w * 0.62f, roof, v->roofRear + 0.14f), V3(w * 0.60f, roof + 0.30f, v->roofRear + 0.12f),
					0.006f, black);
		}
	}
	/* Lamp housings: dark surrounds with chrome rings on the nose, a dark frame on the tail. */
	for (int side = -1; side <= 1; side += 2) {
		const float k = (float)side, chromeGrey = 0.70f;
		if (v->trim & F3DS_TRIM_ROUND_LIGHTS) {
			annulus(b, k * w * 0.62f, lampY, l + 0.015f, 0.11f, 0.135f, 0.0f, 2.0f * F3DS_PI, 16, 1.0f,
				RGBF(chromeGrey, chromeGrey, chromeGrey + 0.03f));
		} else {
			mb_quad(b, V3(k * w * 0.43f, lampY - 0.070f, l + 0.009f), V3(k * w * 0.87f, lampY - 0.060f, l + 0.009f),
				V3(k * w * 0.87f, lampY + 0.080f, l + 0.009f), V3(k * w * 0.47f, lampY + 0.060f, l + 0.009f),
				V3(0, 0, 1), black);
			annulus(b, k * w * 0.72f, lampY + 0.008f, l + 0.015f, 0.030f, 0.043f, 0.0f, 2.0f * F3DS_PI, 10, 1.0f,
				RGBF(chromeGrey, chromeGrey, chromeGrey + 0.03f));
		}
		const float ty = lerpf(f + 0.07f, belt - v->tailDrop - 0.09f, 0.76f);
		panel(b, k * w * 0.48f, ty - 0.090f, k * w * 0.89f, ty + 0.080f, -l - 0.008f, black);
	}
	m->trim = mb_since(b, start);

	/* Head lamps on the nose, light pod on the roof. */
	start = b->count;

	const F3DSColor warm = RGBF(1.0f, 0.97f, 0.80f);
	for (int s = -1; s <= 1; s += 2) {
		if (v->trim & F3DS_TRIM_ROUND_LIGHTS) {
			disc_z(b, s * w * 0.62f, lampY, l + 0.012f, l + 0.014f, 0.11f, 8, 1.0f, warm);
		} else {
			mb_quad(b, V3(s * w * 0.46f, lampY - 0.05f, l + 0.012f), V3(s * w * 0.84f, lampY - 0.04f, l + 0.012f),
				V3(s * w * 0.84f, lampY + 0.06f, l + 0.012f), V3(s * w * 0.50f, lampY + 0.04f, l + 0.012f),
				V3(0, 0, 1), warm);
		}
	}
	/* Fog lamps low in the front bumper. */
	for (int side = -1; side <= 1; side += 2)
		disc_z(b, (float)side * w * 0.70f, f - 0.005f, l + 0.043f, l + 0.045f, 0.035f, 8, 1.0f, warm);
	if (v->trim & F3DS_TRIM_LIGHT_POD)
		for (int i = -1; i <= 1; ++i) {
			const float y = open ? roof + 0.05f : roof + 0.07f;
			disc_z(b, i * w * 0.36f, y, v->roofFront - 0.04f, v->roofFront + 0.05f, 0.085f, 8, 1.0f, warm);
		}
	m->heads = mb_since(b, start);

	start = b->count;
	const float tailTop = belt - v->tailDrop - 0.09f;
	const float tailY = lerpf(f + 0.07f, tailTop, 0.76f);
	for (int s = -1; s <= 1; s += 2)
		panel(b, s * w * 0.50f, tailY - 0.07f, s * w * 0.87f, tailY + 0.06f, -l - 0.012f,
			RGBF(0.95f, 0.10f, 0.08f));
	panel(b, -w * 0.46f, tailY - 0.012f, w * 0.46f, tailY + 0.016f, -l - 0.011f, RGBF(0.55f, 0.05f, 0.05f));
	/* Lenses in two shades, a reversing light and the high brake light. */
	for (int s = -1; s <= 1; s += 2) {
		panel(b, s * w * 0.54f, tailY - 0.040f, s * w * 0.83f, tailY - 0.022f, -l - 0.014f,
			RGBF(1.0f, 0.45f, 0.30f));
		panel(b, s * w * 0.52f, tailY - 0.066f, s * w * 0.62f, tailY - 0.046f, -l - 0.014f,
			RGBF(0.85f, 0.88f, 0.90f));
	}
	if (!open)
		panel(b, -0.14f, roof - 0.050f, 0.14f, roof - 0.028f, v->roofRear - 0.045f, RGBF(0.90f, 0.08f, 0.06f));
	m->tails = mb_since(b, start);

	/* A coarse shell of the body: what casts the shadow. */
	start = b->count;
	body_shell(b, v, false, 1, WHITE);
	body_shell(b, v, true, 1, WHITE);
	if (!open) {
		mb_frustum(b, belt - 0.02f, v->cabinRear, v->cabinFront, w * 0.87f,
			roof - 0.06f, v->roofRear, v->roofFront, w * 0.735f, WHITE,
			MB_BACK | MB_FRONT | MB_LEFT | MB_RIGHT);
		mb_quad(b, V3(-w * 0.72f, roof, v->roofRear), V3(w * 0.72f, roof, v->roofRear),
			V3(w * 0.72f, roof, v->roofFront), V3(-w * 0.72f, roof, v->roofFront), F3DS_UP, WHITE);
	}
	m->hull = mb_since(b, start);
}

/* Decals that follow the bodywork: stripes along the top, a side stripe, race numbers, a painted
 * bonnet and roof. Flat quads a hair above the surface, white (the colour is the tint). */
static void car_vinyl(F3DSBuilder *b, F3DSCarMesh *m, int car)
{
	const F3DSCarVisual *v = catalog_visual(car);
	const float w = v->halfWidth, l = v->halfLength, belt = v->beltY, roof = v->roofY;
	const bool open = catalog_open_top(v);
	Slice s[SLICES];
	body_slices(v, s);
	const float lift = 0.012f;
	/* Stripes of a given width across the deck, centred at x0. The deck is followed station by station;
	 * the cabin is crossed on the roof. */
	for (int kind = 1; kind < F3DS_VINYL_COUNT; ++kind) {
		const uint32_t start = b->count;
		if (kind == 1 || kind == 2) {
			const int stripes = kind == 1 ? 2 : 2;
			for (int k = 0; k < stripes; ++k) {
				const float centre = kind == 1 ? (k ? 0.10f : -0.10f) * w : (k ? 0.58f : -0.58f) * w;
				const float half = kind == 1 ? 0.085f * w : 0.028f * w;
				for (int i = 0; i + 1 < SLICES; ++i) {
					if (s[i + 1].z - s[i].z < 0.01f)
						continue;
					/* The cabin is covered by the roof panel: skip decks under it. */
					if (!open && s[i].z >= v->cabinRear - 0.01f && s[i + 1].z <= v->cabinFront + 0.01f)
						continue;
					mb_quad(b, V3(centre - half, s[i].yTop + lift, s[i].z), V3(centre + half, s[i].yTop + lift, s[i].z),
						V3(centre + half, s[i + 1].yTop + lift, s[i + 1].z), V3(centre - half, s[i + 1].yTop + lift, s[i + 1].z),
						F3DS_UP, WHITE);
				}
				if (!open)
					mb_quad(b, V3(centre - half, roof + lift, v->roofRear), V3(centre + half, roof + lift, v->roofRear),
						V3(centre + half, roof + lift, v->roofFront), V3(centre - half, roof + lift, v->roofFront), F3DS_UP, WHITE);
			}
		} else if (kind == 3) {
			for (int side = -1; side <= 1; side += 2) {
				const float x = (float)side * (w + 0.014f);
				mb_quad(b, V3(x, belt - 0.20f, -l * 0.82f), V3(x, belt - 0.20f, l * 0.82f), V3(x, belt - 0.08f, l * 0.82f),
					V3(x, belt - 0.08f, -l * 0.82f), V3((float)side, 0, 0), WHITE);
				mb_quad(b, V3(x, belt - 0.045f, -l * 0.82f), V3(x, belt - 0.045f, l * 0.82f), V3(x, belt - 0.025f, l * 0.82f),
					V3(x, belt - 0.025f, -l * 0.82f), V3((float)side, 0, 0), WHITE);
			}
		} else if (kind == 4) {
			/* A disc on each door and one on the bonnet. */
			const float zc = lerpf(v->cabinRear, v->cabinFront, 0.55f), yc = lerpf(s[3].yBottom, belt, 0.55f), r = 0.20f;
			for (int side = -1; side <= 1; side += 2) {
				const float x = (float)side * (w + 0.016f);
				for (int i = 0; i < 8; ++i) {
					const float a0 = 2.0f * F3DS_PI * (float)i / 8.0f, a1 = 2.0f * F3DS_PI * (float)(i + 1) / 8.0f;
					const FVec3 tri[3] = { V3(x, yc, zc), V3(x, yc + sinf(a0) * r, zc + cosf(a0) * r),
						V3(x, yc + sinf(a1) * r, zc + cosf(a1) * r) };
					FVec3 t2[3] = { tri[0], side > 0 ? tri[1] : tri[2], side > 0 ? tri[2] : tri[1] };
					mb_tri(b, t2, NULL, V3((float)side, 0, 0), WHITE);
				}
			}
		} else {
			/* Bonnet and roof in one colour, with a thin border left in body paint. */
			const float edge = 0.10f * w;
			for (int i = 3; i + 1 < SLICES; ++i) {
				if (s[i + 1].z - s[i].z < 0.01f || s[i].z < v->cabinFront - 0.01f)
					continue;
				mb_quad(b, V3(-s[i].wTop * 0.8f + edge, s[i].yTop + lift, s[i].z), V3(s[i].wTop * 0.8f - edge, s[i].yTop + lift, s[i].z),
					V3(s[i + 1].wTop * 0.8f - edge, s[i + 1].yTop + lift, s[i + 1].z),
					V3(-s[i + 1].wTop * 0.8f + edge, s[i + 1].yTop + lift, s[i + 1].z), F3DS_UP, WHITE);
			}
			if (!open)
				mb_quad(b, V3(-w * 0.62f, roof + lift, v->roofRear), V3(w * 0.62f, roof + lift, v->roofRear),
					V3(w * 0.62f, roof + lift, v->roofFront), V3(-w * 0.62f, roof + lift, v->roofFront), F3DS_UP, WHITE);
		}
		m->vinyl[kind] = mb_since(b, start);
	}
}

/* Right-hand drive cockpit built around the fixed eye position. */
static void car_cockpit(F3DSBuilder *b, F3DSCarMesh *m, int car)
{
	const F3DSCarVisual *v = catalog_visual(car);
	const float w = v->halfWidth, l = v->halfLength, belt = v->beltY, roof = v->roofY;
	const float ex = v->seatX, ey = v->eyeY, ez = v->eyeZ;
	const float dashTop = ey - 0.235f, dashNear = ez + 0.56f;
	const bool open = catalog_open_top(v);

	/* Bonnet seen through the windscreen, A pillars, mirrors. */
	uint32_t start = b->count;
	const float nose = l - 0.02f;
	mb_quad(b, V3(-w * 0.95f, belt, v->cabinFront), V3(w * 0.95f, belt, v->cabinFront),
		V3(w * 0.88f, belt - v->noseDrop - 0.08f, nose), V3(-w * 0.88f, belt - v->noseDrop - 0.08f, nose),
		V3(0, 1, 0.1f), WHITE);
	for (int s = -1; s <= 1; s += 2) {
		mb_beam(b, V3(s * w * 0.93f, belt - 0.02f, v->cabinFront + 0.04f),
			V3(s * w * 0.80f, roof + 0.02f, v->roofFront + 0.12f), 0.028f, WHITE);
		mb_box(b, s * (w + 0.09f) - 0.09f, belt + 0.01f, v->cabinFront - 0.12f,
			s * (w + 0.09f) + 0.09f, belt + 0.13f, v->cabinFront + 0.02f, WHITE, MB_ALL);
	}
	m->cockpitPaint = mb_since(b, start);

	start = b->count;
	/* The cabin is in the shade of its own roof. */
	b->sun = open ? 0.8f : 0.35f;
	const F3DSColor dash = RGBF(0.17f, 0.17f, 0.20f), dark = RGBF(0.09f, 0.09f, 0.11f);
	mb_box(b, -w * 0.93f, v->floorY, dashNear, w * 0.93f, dashTop, v->cabinFront + 0.04f, dash, MB_SOLID);
	mb_box(b, -w * 0.95f, dashTop - 0.015f, dashNear - 0.015f, w * 0.95f, dashTop + 0.012f,
		dashNear + 0.03f, RGBF(0.30f, 0.30f, 0.36f), MB_ALL);
	mb_quad(b, V3(-w * 0.93f, v->floorY, v->cabinRear), V3(w * 0.93f, v->floorY, v->cabinRear),
		V3(w * 0.93f, v->floorY, dashNear), V3(-w * 0.93f, v->floorY, dashNear), F3DS_UP, dark);
	for (int s = -1; s <= 1; s += 2) {
		const float x = s * w * 0.93f;
		mb_quad(b, V3(x, v->floorY, v->cabinRear), V3(x, v->floorY, v->cabinFront),
			V3(x, belt + 0.01f, v->cabinFront), V3(x, belt + 0.01f, v->cabinRear),
			V3((float)-s, 0, 0), RGBF(0.21f, 0.21f, 0.26f));
	}
	/* Roof edge and interior mirror. */
	if (!open)
		mb_box(b, -w * 0.80f, roof, v->roofFront + 0.06f, w * 0.80f, roof + 0.06f, v->roofFront + 0.16f,
			dark, MB_ALL);
	else
		mb_beam(b, V3(-w * 0.80f, roof, v->roofFront + 0.11f), V3(w * 0.80f, roof, v->roofFront + 0.11f),
			0.022f, dark);
	mb_box(b, -0.12f, roof - 0.10f, v->roofFront + 0.08f, 0.12f, roof - 0.035f, v->roofFront + 0.11f,
		RGBF(0.40f, 0.50f, 0.60f), MB_ALL);
	const float iz = ez + F3DS_DIAL_Z + 0.012f;
	mb_box(b, ex - 0.165f, ey - 0.40f, iz + 0.001f, ex + 0.165f, ey - 0.215f, dashNear, dash, MB_ALL);
	panel(b, ex - 0.155f, ey - 0.39f, ex + 0.155f, ey - 0.225f, iz, dark);
	/* Seats beside and behind the driver, the centre console and its lever. */
	const F3DSColor seat = RGBF(0.13f, 0.13f, 0.15f), fabric = RGBF(0.22f, 0.22f, 0.25f);
	if (v->roofFront > v->cabinRear + 0.3f) {
		const float px = -ex, sz = ez - 0.30f;
		mb_box(b, px - 0.23f, ey - 0.66f, sz - 0.07f, px + 0.23f, ey - 0.08f, sz + 0.07f, seat, MB_ALL);
		mb_box(b, px - 0.10f, ey - 0.08f, sz - 0.04f, px + 0.10f, ey + 0.12f, sz + 0.04f, fabric, MB_ALL);
		mb_box(b, px - 0.23f, ey - 0.66f, sz + 0.07f, px + 0.23f, ey - 0.50f, sz + 0.52f, fabric, MB_ALL);
	}
	mb_box(b, -0.085f, v->floorY, ez - 0.30f, 0.085f, ey - 0.54f, dashNear - 0.06f, dash, MB_ALL);
	mb_box(b, -0.09f, ey - 0.545f, ez + 0.05f, 0.09f, ey - 0.53f, ez + 0.28f, dark, MB_ALL);
	mb_beam(b, V3(0.0f, ey - 0.53f, ez + 0.14f), V3(0.0f, ey - 0.43f, ez + 0.17f), 0.014f, RGBF(0.55f, 0.56f, 0.60f));
	mb_box(b, -0.022f, ey - 0.445f, ez + 0.15f, 0.022f, ey - 0.405f, ez + 0.19f, RGBF(0.05f, 0.05f, 0.06f), MB_ALL);
	/* Air vents with slats. */
	for (int side = -1; side <= 1; side += 2)
		for (int k = 0; k < 4; ++k) {
			const float x0 = side * 0.30f, x1 = side * 0.44f, y = ey - 0.355f + 0.012f * (float)k;
			panel(b, fminf(x0, x1), y, fmaxf(x0, x1), y + 0.007f, dashNear - 0.018f, RGBF(0.04f, 0.04f, 0.05f));
		}
	/* Door cards: armrest, pull handle, speaker and a chrome line. */
	for (int s = -1; s <= 1; s += 2) {
		const float x = s * w * 0.93f, in = x - s * 0.06f, mid = ez - 0.05f;
		mb_box(b, fminf(x, in), ey - 0.46f, mid - 0.30f, fmaxf(x, in), ey - 0.415f, mid + 0.22f, fabric, MB_ALL);
		mb_box(b, fminf(x, x - s * 0.025f), ey - 0.385f, mid + 0.10f, fmaxf(x, x - s * 0.025f), ey - 0.365f,
			mid + 0.22f, RGBF(0.60f, 0.61f, 0.64f), MB_ALL);
		mb_box(b, fminf(x, x - s * 0.008f), ey - 0.245f, v->cabinRear + 0.1f, fmaxf(x, x - s * 0.008f),
			ey - 0.233f, v->cabinFront - 0.1f, RGBF(0.45f, 0.46f, 0.50f), MB_ALL);
		mb_box(b, fminf(x, x - s * 0.012f), ey - 0.68f, mid + 0.14f, fmaxf(x, x - s * 0.012f), ey - 0.54f,
			mid + 0.34f, dark, MB_ALL);
	}
	/* Glove box, climate knobs, a row of switches, column stalks, pedals and sun visors. */
	panel(b, -ex - 0.20f, ey - 0.42f, -ex + 0.20f, ey - 0.412f, dashNear - 0.018f, RGBF(0.05f, 0.05f, 0.06f));
	for (int k = -1; k <= 1; ++k) {
		disc_z(b, (float)k * 0.065f, ey - 0.455f, dashNear - 0.040f, dashNear - 0.016f, 0.018f, 8, -1.0f,
			RGBF(0.50f, 0.51f, 0.55f));
		panel(b, (float)k * 0.05f - 0.018f, ey - 0.425f, (float)k * 0.05f + 0.018f, ey - 0.410f,
			dashNear - 0.018f, RGBF(0.32f, 0.33f, 0.36f));
	}
	for (int s = -1; s <= 1; s += 2) {
		mb_beam(b, V3(ex + s * 0.06f, ey - 0.36f, dashNear - 0.04f), V3(ex + s * 0.21f, ey - 0.33f, dashNear - 0.09f),
			0.012f, dark);
		mb_box(b, ex + s * 0.09f - 0.035f, v->floorY + 0.04f, dashNear - 0.03f, ex + s * 0.09f + 0.035f,
			v->floorY + 0.17f, dashNear - 0.01f, RGBF(0.40f, 0.40f, 0.44f), MB_ALL);
	}
	if (!open)
		for (int s = -1; s <= 1; s += 2)
			mb_box(b, s * 0.36f - 0.17f, roof - 0.035f, v->roofFront - 0.10f, s * 0.36f + 0.17f, roof - 0.015f,
				v->roofFront + 0.04f, fabric, MB_ALL);
	b->sun = 1.0f;
	m->cockpitTrim = mb_since(b, start);

	start = b->count;
	/* Centre screen and two dials. */
	panel(b, -0.12f, ey - 0.40f, 0.12f, ey - 0.27f, dashNear - 0.017f, RGBF(0.03f, 0.24f, 0.31f));
	for (int dial = -1; dial <= 1; dial += 2) {
		const float cx = ex + dial * F3DS_DIAL_OFFSET_X, cy = ey + F3DS_DIAL_Y;
		annulus(b, cx, cy, iz - 0.002f, F3DS_DIAL_RADIUS, F3DS_DIAL_RADIUS + 0.006f,
			0.0f, 2.0f * F3DS_PI, 24, -1.0f, RGBF(0.55f, 0.62f, 0.68f));
		/* Ticks from -135 to +135 degrees, clockwise for the driver. The
		 * driver's right is -X, so the angle is mirrored. */
		for (int t = 0; t <= 8; ++t) {
			const float a = -(-0.75f * F3DS_PI + 1.5f * F3DS_PI * t / 8.0f);
			annulus(b, cx, cy, iz - 0.003f, F3DS_DIAL_RADIUS - 0.017f, F3DS_DIAL_RADIUS - 0.004f,
				a - 0.035f, 0.07f, 1, -1.0f,
				/* "+X" dial is the speedometer, "-X" the tachometer. */
				dial < 0 && t >= 7 ? RGBF(1.0f, 0.20f, 0.12f) : RGBF(0.80f, 0.90f, 0.95f));
		}
	}
	m->cockpitGlow = mb_since(b, start);

	start = b->count;
	b->sun = 0.6f;
	const F3DSColor rim = RGBF(0.07f, 0.07f, 0.08f);
	annulus(b, 0.0f, 0.0f, 0.0f, 0.145f, 0.172f, 0.0f, 2.0f * F3DS_PI, 24, -1.0f, rim);
	annulus(b, 0.0f, 0.0f, -0.001f, 0.150f, 0.172f, -0.12f, 0.24f, 2, -1.0f, RGBF(0.95f, 0.30f, 0.15f));
	/* Spokes low on the wheel so the dials stay readable. */
	panel(b, -0.150f, -0.018f, -0.040f, 0.006f, -0.002f, rim);
	panel(b, 0.040f, -0.018f, 0.150f, 0.006f, -0.002f, rim);
	panel(b, -0.018f, -0.150f, 0.018f, -0.040f, -0.002f, rim);
	annulus(b, 0.0f, 0.0f, -0.003f, 0.0f, 0.045f, 0.0f, 2.0f * F3DS_PI, 12, -1.0f, RGBF(0.24f, 0.24f, 0.28f));
	b->sun = 1.0f;
	m->steering = mb_since(b, start);
}

/* A tyre of unit radius and half width centred on (cx, cy, cz), scaled:
 * a flat tread, rounded shoulders and the side walls. */
static void tyre_shape(F3DSBuilder *b, float cx, float cy, float cz, float halfWidth, float radius,
	int segments, bool hub)
{
	const F3DSColor rubber = RGBF(0.075f, 0.075f, 0.085f), wall = RGBF(0.050f, 0.050f, 0.056f);
	for (int i = 0; i < segments; ++i) {
		const float a0 = (float)i / segments * 2.0f * F3DS_PI;
		const float a1 = (float)(i + 1) / segments * 2.0f * F3DS_PI;
		const FVec3 o0 = V3(0, cosf(a0), sinf(a0)), o1 = V3(0, cosf(a1), sinf(a1));
		const FVec3 out = fvec3_normalize(fvec3_add(o0, o1));
		#define AT(x, o, k) V3(cx + (x) * halfWidth, cy + (o).y * radius * (k), cz + (o).z * radius * (k))
		/* Tread blocks make the rotation visible. */
		mb_quad(b, AT(-0.74f, o0, 1), AT(0.74f, o0, 1), AT(0.74f, o1, 1), AT(-0.74f, o1, 1), out,
			i & 1 ? rubber : RGBF(0.11f, 0.11f, 0.12f));
		for (int s = -1; s <= 1; s += 2) {
			const float x = (float)s;
			mb_quad(b, AT(x * 0.74f, o0, 1), AT(x * 0.95f, o0, 0.95f), AT(x * 0.95f, o1, 0.95f), AT(x * 0.74f, o1, 1),
				V3(x * 0.6f, out.y, out.z), rubber);
			mb_quad(b, AT(x * 0.95f, o0, 0.95f), AT(x, o0, 0.86f), AT(x, o1, 0.86f), AT(x * 0.95f, o1, 0.95f),
				V3(x, out.y * 0.5f, out.z * 0.5f), rubber);
			mb_quad(b, AT(x, o0, 0.86f), AT(x, o0, 0.68f), AT(x, o1, 0.68f), AT(x, o1, 0.86f), V3(x, 0, 0), wall);
			/* Raised lettering on the sidewall. */
			if (segments >= 16 && i % 4 == 0)
				mb_quad(b, AT(x * 1.004f, o0, 0.76f), AT(x * 1.004f, o0, 0.80f), AT(x * 1.004f, o1, 0.80f),
					AT(x * 1.004f, o1, 0.76f), V3(x, 0, 0), RGBF(0.22f, 0.22f, 0.24f));
			if (hub) {
				const FVec3 cap[3] = { V3(cx + x * halfWidth, cy, cz), AT(x, o0, 0.68f), AT(x, o1, 0.68f) };
				mb_tri(b, cap, NULL, V3(x, 0, 0), i & 1 ? RGBF(0.62f, 0.64f, 0.68f) : RGBF(0.45f, 0.46f, 0.50f));
			}
		}
		#undef AT
	}
}

#define RIM_SIDES 24

/* A wheel in one of the styles: five spokes, seven thin spokes, or a plain
 * steel dish with bolts. Every style also shows a brake caliper over the
 * disc. */
static F3DSRange rim_style(F3DSBuilder *b, int spokes, float rootAngle, float tipAngle, bool dish, F3DSColor caliper)
{
	const uint32_t start = b->count;
	for (int s = -1; s <= 1; s += 2) {
		const float x = (float)s;
		/* Dark well, then five spokes and a rim lip over it. */
		for (int i = 0; i < RIM_SIDES; ++i) {
			const float a0 = i / (float)RIM_SIDES * 2.0f * F3DS_PI, a1 = (i + 1) / (float)RIM_SIDES * 2.0f * F3DS_PI;
			const FVec3 well[3] = { V3(x * 0.80f, 0, 0), V3(x * 0.80f, cosf(a0) * 0.68f, sinf(a0) * 0.68f),
				V3(x * 0.80f, cosf(a1) * 0.68f, sinf(a1) * 0.68f) };
			mb_tri(b, well, NULL, V3(x, 0, 0), RGBF(0.10f, 0.10f, 0.11f));
			mb_quad(b, V3(x * 1.01f, cosf(a0) * 0.56f, sinf(a0) * 0.56f), V3(x * 1.01f, cosf(a0) * 0.69f, sinf(a0) * 0.69f),
				V3(x * 1.01f, cosf(a1) * 0.69f, sinf(a1) * 0.69f), V3(x * 1.01f, cosf(a1) * 0.56f, sinf(a1) * 0.56f),
				V3(x, 0, 0), WHITE);
		}
		if (dish) {
			/* A dished steel wheel: a solid face with a ring of holes drawn as dark dots. */
			for (int i = 0; i < RIM_SIDES; ++i) {
				const float a0 = i / (float)RIM_SIDES * 2.0f * F3DS_PI, a1 = (i + 1) / (float)RIM_SIDES * 2.0f * F3DS_PI;
				mb_quad(b, V3(x * 0.99f, cosf(a0) * 0.17f, sinf(a0) * 0.17f), V3(x * 0.99f, cosf(a0) * 0.58f, sinf(a0) * 0.58f),
					V3(x * 0.99f, cosf(a1) * 0.58f, sinf(a1) * 0.58f), V3(x * 0.99f, cosf(a1) * 0.17f, sinf(a1) * 0.17f),
					V3(x, 0, 0), RGBF(0.34f, 0.35f, 0.37f));
			}
		} else {
			for (int k = 0; k < spokes; ++k) {
				const float a = (float)k / (float)spokes * 2.0f * F3DS_PI;
				mb_quad(b, V3(x * 0.99f, cosf(a - rootAngle) * 0.14f, sinf(a - rootAngle) * 0.14f),
					V3(x * 0.99f, cosf(a - tipAngle) * 0.58f, sinf(a - tipAngle) * 0.58f),
					V3(x * 0.99f, cosf(a + tipAngle) * 0.58f, sinf(a + tipAngle) * 0.58f),
					V3(x * 0.99f, cosf(a + rootAngle) * 0.14f, sinf(a + rootAngle) * 0.14f), V3(x, 0, 0), WHITE);
				/* The sides of the spoke give it depth. */
				for (int e = -1; e <= 1; e += 2) {
					const float r0 = a + e * rootAngle, r1 = a + e * tipAngle;
					mb_quad(b, V3(x * 0.99f, cosf(r0) * 0.14f, sinf(r0) * 0.14f), V3(x * 0.99f, cosf(r1) * 0.58f, sinf(r1) * 0.58f),
						V3(x * 0.85f, cosf(r1) * 0.58f, sinf(r1) * 0.58f), V3(x * 0.85f, cosf(r0) * 0.14f, sinf(r0) * 0.14f),
						V3(0, -sinf(a) * e, cosf(a) * e), RGBF(0.45f, 0.45f, 0.48f));
				}
			}
		}
		/* Brake disc with slots, seen between the spokes, and the polished lip. */
		for (int i = 0; i < RIM_SIDES; ++i) {
			const float a0 = i / (float)RIM_SIDES * 2.0f * F3DS_PI, a1 = (i + 1) / (float)RIM_SIDES * 2.0f * F3DS_PI;
			mb_quad(b, V3(x * 0.84f, cosf(a0) * 0.34f, sinf(a0) * 0.34f), V3(x * 0.84f, cosf(a0) * 0.58f, sinf(a0) * 0.58f),
				V3(x * 0.84f, cosf(a1) * 0.58f, sinf(a1) * 0.58f), V3(x * 0.84f, cosf(a1) * 0.34f, sinf(a1) * 0.34f),
				V3(x, 0, 0), i & 1 ? RGBF(0.40f, 0.40f, 0.43f) : RGBF(0.24f, 0.24f, 0.27f));
			mb_quad(b, V3(x * 1.02f, cosf(a0) * 0.685f, sinf(a0) * 0.685f), V3(x * 1.02f, cosf(a0) * 0.72f, sinf(a0) * 0.72f),
				V3(x * 1.02f, cosf(a1) * 0.72f, sinf(a1) * 0.72f), V3(x * 1.02f, cosf(a1) * 0.685f, sinf(a1) * 0.685f),
				V3(x, 0, 0), RGBF(0.92f, 0.93f, 0.95f));
		}
		/* Lug nuts on the hub. */
		const int bolts = dish ? 5 : spokes > 5 ? 5 : spokes;
		for (int k = 0; k < bolts; ++k) {
			const float a = (k + 0.5f) / (float)bolts * 2.0f * F3DS_PI, cx = cosf(a) * 0.105f, cz = sinf(a) * 0.105f;
			const FVec3 nut[3] = { V3(x * 1.06f, cx, cz), V3(x * 1.05f, cx + 0.032f, cz - 0.018f),
				V3(x * 1.05f, cx - 0.01f, cz + 0.034f) };
			mb_tri(b, nut, NULL, V3(x, 0, 0), RGBF(0.28f, 0.28f, 0.30f));
		}
		/* The caliper clamped on the disc, at the top of the front of the wheel. */
		for (int i = 0; i < 3; ++i) {
			const float a0 = 0.35f + i * 0.17f, a1 = a0 + 0.17f;
			mb_quad(b, V3(x * 0.86f, cosf(a0) * 0.37f, sinf(a0) * 0.37f), V3(x * 0.86f, cosf(a0) * 0.60f, sinf(a0) * 0.60f),
				V3(x * 0.86f, cosf(a1) * 0.60f, sinf(a1) * 0.60f), V3(x * 0.86f, cosf(a1) * 0.37f, sinf(a1) * 0.37f),
				V3(x, 0, 0), caliper);
		}
		for (int i = 0; i < 6; ++i) {
			const float a0 = i / 6.0f * 2.0f * F3DS_PI, a1 = (i + 1) / 6.0f * 2.0f * F3DS_PI;
			const FVec3 cap[3] = { V3(x * 1.04f, 0, 0), V3(x * 1.0f, cosf(a0) * 0.17f, sinf(a0) * 0.17f),
				V3(x * 1.0f, cosf(a1) * 0.17f, sinf(a1) * 0.17f) };
			mb_tri(b, cap, NULL, V3(x, 0, 0), RGBF(0.80f, 0.80f, 0.80f));
		}
	}
	return mb_since(b, start);
}

static void shared_parts(F3DSBuilder *b, F3DSMeshes *m)
{
	uint32_t start = b->count;
	tyre_shape(b, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 24, false);
	m->tyre = mb_since(b, start);

	m->rimStyle[0] = rim_style(b, 5, 0.34f, 0.13f, false, RGBF(0.55f, 0.55f, 0.58f));
	m->rimStyle[1] = rim_style(b, 7, 0.20f, 0.075f, false, RGBF(0.80f, 0.07f, 0.05f));
	m->rimStyle[2] = rim_style(b, 5, 0.34f, 0.13f, true, RGBF(0.30f, 0.30f, 0.33f));
	m->rim = m->rimStyle[0];

	start = b->count;
	const FVec3 hand[3] = { V3(-0.09f, -0.18f, 0), V3(0.09f, -0.18f, 0), V3(0.0f, 1.0f, 0) };
	mb_tri(b, hand, NULL, V3(0, 0, -1), RGBF(1.0f, 0.35f, 0.10f));
	m->needle = mb_since(b, start);

	/* Sprites use the left half (soft) or right half (sun) of the atlas. */
	start = b->count;
	mb_quad_uv(b, V3(-1, 0, -1), V3(1, 0, -1), V3(1, 0, 1), V3(-1, 0, 1), 0.0f, 0.0f, 0.5f, 1.0f, F3DS_UP, WHITE);
	m->blob = mb_since(b, start);

	start = b->count;
	/* Brightest a few metres ahead, spreading with the distance. */
	mb_quad_uv(b, V3(-1.4f, 0, 2.2f), V3(1.4f, 0, 2.2f), V3(4.6f, 0, 15.0f), V3(-4.6f, 0, 15.0f),
		0.02f, 0.22f, 0.48f, 0.98f, F3DS_UP, WHITE);
	m->beam = mb_since(b, start);

	start = b->count;
	mb_quad_uv(b, V3(1, -1, 0), V3(-1, -1, 0), V3(-1, 1, 0), V3(1, 1, 0), 0.5f, 0.0f, 1.0f, 1.0f, V3(0, 0, -1), WHITE);
	m->sunDisc = mb_since(b, start);
	start = b->count;
	mb_quad_uv(b, V3(1, -1, 0), V3(-1, -1, 0), V3(-1, 1, 0), V3(1, 1, 0), 0.0f, 0.0f, 0.5f, 1.0f, V3(0, 0, -1), WHITE);
	m->glow = mb_since(b, start);

	start = b->count;
	mb_box(b, -1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f, WHITE, MB_ALL);
	m->box = mb_since(b, start);
}

static void parked_wheels(F3DSBuilder *b, F3DSCarMesh *m, int car)
{
	const F3DSCarVisual *v = catalog_visual(car);
	F3DSVehicleDef d;
	catalog_def(car, &d);
	const uint32_t start = b->count;
	(void)v;
	for (int axle = 0; axle < 2; ++axle) {
		F3DSWheelSpot spot;
		catalog_wheel(car, &d, axle, &spot);
		for (int side = -1; side <= 1; side += 2)
			tyre_shape(b, side * spot.x, spot.radius, spot.z, spot.halfWidth, spot.radius, 10, true);
	}
	m->parkedWheels = mb_since(b, start);
}

/* ------------------------------------------------------------------ sky -- */

static void dome_vertex(F3DSBuilder *b, float elevation, float azimuth)
{
	const float c = cosf(elevation);
	const float t = clampf(sinf(fmaxf(elevation, 0.0f)), 0.0f, 1.0f);
	/* The length of the normal is the position in the colour gradient: it is
	 * lit from straight above. */
	mb_vertex(b, V3(cosf(azimuth) * c, sinf(elevation), sinf(azimuth) * c),
		V3(0.0f, sqrtf(t), 0.0f), 0.0f, 0.0f, WHITE);
}

static void sky(F3DSBuilder *b, F3DSMeshes *m)
{
	static const float elevation[] = { -0.30f, -0.02f, 0.06f, 0.14f, 0.26f, 0.45f, 0.72f, 1.10f, 1.5707f };
	const int rings = (int)(sizeof(elevation) / sizeof(elevation[0])), sides = 20;
	uint32_t start = b->count;
	for (int r = 0; r + 1 < rings; ++r)
		for (int i = 0; i < sides; ++i) {
			const float a0 = (float)i / sides * 2.0f * F3DS_PI, a1 = (float)(i + 1) / sides * 2.0f * F3DS_PI;
			dome_vertex(b, elevation[r], a0);
			dome_vertex(b, elevation[r], a1);
			dome_vertex(b, elevation[r + 1], a1);
			dome_vertex(b, elevation[r], a0);
			dome_vertex(b, elevation[r + 1], a1);
			dome_vertex(b, elevation[r + 1], a0);
		}
	m->sky = mb_since(b, start);

	start = b->count;
	F3DSRng r = rng_make(1234);
	for (int i = 0; i < 220; ++i) {
		const float y = rng_range(&r, 0.08f, 0.98f), a = rng_range(&r, 0.0f, 2.0f * F3DS_PI);
		const float c = sqrtf(1.0f - y * y), size = rng_range(&r, 0.0016f, 0.0040f);
		const FVec3 p = V3(cosf(a) * c * 0.97f, y * 0.97f, sinf(a) * c * 0.97f);
		const FVec3 side = V3(-sinf(a) * size, 0.0f, cosf(a) * size);
		const FVec3 up = V3(-cosf(a) * y * size, c * size, -sinf(a) * y * size);
		const float k = rng_range(&r, 0.45f, 1.0f);
		const F3DSColor col = RGBF(k, k, fminf(k * 1.12f, 1.0f));
		const FVec3 tri[3] = { fvec3_sub(p, side), fvec3_add(p, side), fvec3_add(p, up) };
		mb_tri(b, tri, NULL, fvec3_scale(p, -1.0f), col);
	}
	m->stars = mb_since(b, start);

	start = b->count;
	static const float radius[] = { 0.0f, 0.18f, 0.36f, 0.56f, 0.78f, 1.0f };
	for (int ring = 0; ring + 1 < 6; ++ring)
		for (int i = 0; i < 16; ++i) {
			const float a0 = i / 16.0f * 2.0f * F3DS_PI, a1 = (i + 1) / 16.0f * 2.0f * F3DS_PI;
			const float rr[6] = { radius[ring], radius[ring], radius[ring + 1], radius[ring], radius[ring + 1], radius[ring + 1] };
			const float aa[6] = { a0, a1, a1, a0, a1, a0 };
			for (int k = 0; k < 6; ++k) {
				const float x = cosf(aa[k]) * rr[k], z = sinf(aa[k]) * rr[k];
				b->factor = clampf((1.0f - rr[k]) * 1.8f, 0.0f, 1.0f);
				mb_vertex(b, V3(x, 0.0f, z), F3DS_UP, x * 2.4f, z * 2.4f, WHITE);
			}
		}
	b->factor = 1.0f;
	m->clouds = mb_since(b, start);

	/* Finer near the viewer, who is always close to the middle. */
	static const float at[] = { -3200, -2000, -1200, -760, -480, -300, -180, -100, -48, 0,
		48, 100, 180, 300, 480, 760, 1200, 2000, 3200 };
	const int n = (int)(sizeof(at) / sizeof(at[0]));
	start = b->count;
	for (int j = 0; j + 1 < n; ++j)
		for (int i = 0; i + 1 < n; ++i) {
			const float x[6] = { at[i], at[i + 1], at[i + 1], at[i], at[i + 1], at[i] };
			const float z[6] = { at[j], at[j + 1], at[j], at[j], at[j + 1], at[j + 1] };
			/* Counter clockwise seen from above. */
			static const int order[6] = { 0, 1, 2, 3, 5, 4 };
			for (int k = 0; k < 6; ++k) {
				const int q = order[k];
				mb_vertex(b, V3(x[q], 0.0f, z[q]), F3DS_UP, x[q] / F3DS_SEA_TILE, z[q] / F3DS_SEA_TILE,
					RGBF(0.06f, 0.27f, 0.36f));
			}
		}
	m->sea = mb_since(b, start);
}

/* ------------------------------------------------------------- workshop -- */

#define ROOM 11.0f
#define ROOM_HEIGHT 6.0f

static void garage(F3DSBuilder *b, F3DSMeshes *m)
{
	const float R = ROOM, H = ROOM_HEIGHT;
	uint32_t start = b->count;
	/* Floor: drawn translucent over the mirrored car. */
	for (int ix = 0; ix < 8; ++ix)
		for (int iz = 0; iz < 8; ++iz) {
			const float x0 = -R + ix * R * 0.25f, z0 = -R + iz * R * 0.25f;
			const float x1 = x0 + R * 0.25f, z1 = z0 + R * 0.25f;
			b->factor = 0.80f;
			mb_quad_uv(b, V3(x0, -0.01f, z0), V3(x1, -0.01f, z0), V3(x1, -0.01f, z1), V3(x0, -0.01f, z1),
				0, 0, 1, 1, F3DS_UP, ((ix + iz) & 1) ? RGBF(0.50f, 0.53f, 0.60f) : RGBF(0.38f, 0.41f, 0.47f));
		}
	b->factor = 1.0f;
	/* Turntable ring under the car. */
	for (int i = 0; i < 32; ++i) {
		const float a0 = i / 32.0f * 2.0f * F3DS_PI, a1 = (i + 1) / 32.0f * 2.0f * F3DS_PI;
		mb_quad_uv(b, V3(cosf(a0) * 3.1f, -0.004f, sinf(a0) * 3.1f), V3(cosf(a0) * 3.35f, -0.004f, sinf(a0) * 3.35f),
			V3(cosf(a1) * 3.35f, -0.004f, sinf(a1) * 3.35f), V3(cosf(a1) * 3.1f, -0.004f, sinf(a1) * 3.1f),
			0, 0, 0.1f, 0.1f, F3DS_UP, (i & 1) ? RGBF(0.95f, 0.75f, 0.10f) : RGBF(0.12f, 0.12f, 0.12f));
	}
	m->garageFloor = mb_since(b, start);

	start = b->count;
	b->sun = 0.55f;
	for (int w = 0; w < 4; ++w) {
		const float a = w * F3DS_PI * 0.5f;
		const FVec3 n = V3(sinf(a), 0.0f, cosf(a)), s = V3(cosf(a), 0.0f, -sinf(a));
		const FVec3 in = fvec3_scale(n, -1.0f);
		const FVec3 p0 = fvec3_add(fvec3_scale(n, R), fvec3_scale(s, -R));
		const FVec3 p1 = fvec3_add(fvec3_scale(n, R), fvec3_scale(s, R));
		for (int band = 0; band < 3; ++band) {
			const float y0 = band == 0 ? -0.01f : band == 1 ? 1.15f : 1.45f;
			const float y1 = band == 0 ? 1.15f : band == 1 ? 1.45f : H;
			const F3DSColor col = band == 1 ? RGBF(0.88f, 0.30f, 0.16f) :
				(w & 1) ? RGBF(0.56f, 0.61f, 0.68f) : RGBF(0.50f, 0.55f, 0.63f);
			mb_quad(b, V3(p0.x, y0, p0.z), V3(p1.x, y0, p1.z), V3(p1.x, y1, p1.z), V3(p0.x, y1, p0.z), in, col);
		}
		if (w == 0)
			for (int slat = 0; slat < 7; ++slat) {
				const FVec3 q0 = fvec3_add(fvec3_scale(n, R - 0.05f), fvec3_scale(s, -3.6f));
				const FVec3 q1 = fvec3_add(fvec3_scale(n, R - 0.05f), fvec3_scale(s, 3.6f));
				const float y0 = 0.05f + slat * 0.55f, y1 = y0 + 0.48f;
				mb_quad(b, V3(q0.x, y0, q0.z), V3(q1.x, y0, q1.z), V3(q1.x, y1, q1.z), V3(q0.x, y1, q0.z), in,
					RGBF(0.72f, 0.74f, 0.77f));
			}
	}
	mb_quad(b, V3(-R, H, -R), V3(R, H, -R), V3(R, H, R), V3(-R, H, R), V3(0, -1, 0), RGBF(0.22f, 0.25f, 0.31f));
	/* Tool chests and tyre stacks along the walls. */
	for (int i = -1; i <= 1; i += 2) {
		mb_box(b, i * 9.4f - 0.7f, 0.0f, -4.0f, i * 9.4f + 0.7f, 1.2f, -1.2f, RGBF(0.82f, 0.15f, 0.10f), MB_SOLID);
		mb_box(b, i * 9.4f - 0.75f, 1.2f, -4.1f, i * 9.4f + 0.75f, 1.3f, -1.1f, RGBF(0.16f, 0.16f, 0.18f), MB_ALL);
		for (int k = 0; k < 4; ++k)
			mb_box(b, i * 9.2f - 0.4f, k * 0.28f, 4.0f, i * 9.2f + 0.4f, k * 0.28f + 0.24f, 4.8f,
				RGBF(0.09f, 0.09f, 0.10f), MB_ALL);
	}
	b->sun = 1.0f;
	m->garage = mb_since(b, start);

	start = b->count;
	for (int i = -1; i <= 1; i += 2)
		mb_quad(b, V3(-6.0f, H - 0.03f, i * 3.0f - 0.25f), V3(6.0f, H - 0.03f, i * 3.0f - 0.25f),
			V3(6.0f, H - 0.03f, i * 3.0f + 0.25f), V3(-6.0f, H - 0.03f, i * 3.0f + 0.25f), V3(0, -1, 0),
			RGBF(1.0f, 0.98f, 0.84f));
	m->garageLamps = mb_since(b, start);
}

static void body_bounds(F3DSCarMesh *car, const F3DSVertex *data)
{
	const F3DSRange part[3] = { car->paint, car->trim, car->glass };
	float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
	for (int p = 0; p < 3; ++p)
		for (uint32_t i = part[p].start; i < part[p].start + part[p].count; ++i) {
			const float at[3] = { data[i].x, data[i].y, data[i].z };
			for (int a = 0; a < 3; ++a) {
				lo[a] = fminf(lo[a], at[a]);
				hi[a] = fmaxf(hi[a], at[a]);
			}
		}
	for (int a = 0; a < 3; ++a) {
		car->centre[a] = 0.5f * (lo[a] + hi[a]);
		car->half[a] = fmaxf(0.5f * (hi[a] - lo[a]), 0.1f);
	}
}

bool meshes_build(F3DSMeshes *m, F3DSVertex *buffer, uint32_t capacity)
{
	memset(m, 0, sizeof(*m));
	if (!buffer)
		return false;
	F3DSBuilder b;
	mb_init(&b, buffer, capacity);
	sky(&b, m);
	garage(&b, m);
	for (int car = 0; car < F3DS_CAR_COUNT; ++car) {
		car_exterior(&b, &m->cars[car], car);
		car_cockpit(&b, &m->cars[car], car);
		car_vinyl(&b, &m->cars[car], car);
		parked_wheels(&b, &m->cars[car], car);
		if (!b.overflow)
			body_bounds(&m->cars[car], buffer);
	}
	shared_parts(&b, m);
	m->data = buffer;
	m->count = b.count;
	memcpy(m->stock, m->cars, sizeof(m->stock));
	return !b.overflow;
}

bool meshes_apply_customs(F3DSMeshes *m, F3DSVertex *buffer, uint32_t capacity,
	const F3DSObjModel *const models[F3DS_CAR_COUNT])
{
	if (!m->data || capacity <= F3DS_MESH_CAPACITY)
		return false;
	bool all = true;
	uint32_t at = F3DS_MESH_CAPACITY;
	for (int car = 0; car < F3DS_CAR_COUNT; ++car) {
		m->cars[car] = m->stock[car];
		const F3DSObjModel *model = models[car];
		if (!model || !model->count)
			continue;
		/* The wheels parked cars use are four short cylinders. */
		const uint32_t need = model->count + 4u * 240u;
		if (at + need > capacity) {
			all = false;
			continue;
		}
		F3DSCarMesh *cm = &m->cars[car];
		memset(cm->vinyl, 0, sizeof(cm->vinyl)); /* decals of the stock body do not fit this one */
		memcpy(&buffer[at], model->verts, sizeof(F3DSVertex) * model->count);
		F3DSRange *dst[F3DS_OBJ_PARTS] = { &cm->paint, &cm->glass, &cm->trim, &cm->heads, &cm->tails };
		for (int p = 0; p < F3DS_OBJ_PARTS; ++p) {
			dst[p]->start = at + model->part[p].start;
			dst[p]->count = model->part[p].count;
		}
		cm->hull = cm->paint; /* an imported body casts its own shadow */
		at += model->count;
		F3DSBuilder b;
		mb_init(&b, buffer, capacity);
		b.count = at;
		parked_wheels(&b, cm, car);
		if (b.overflow) {
			m->cars[car] = m->stock[car];
			all = false;
			at -= model->count;
			continue;
		}
		at = b.count;
		for (int a = 0; a < 3; ++a) {
			cm->centre[a] = 0.5f * (model->lo[a] + model->hi[a]);
			cm->half[a] = fmaxf(0.5f * (model->hi[a] - model->lo[a]), 0.1f);
		}
	}
	return all;
}
