#include "objmodel.h"
#include "save_io.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_LINE 400
#define MAX_FACE 64u
#define CACHE_MAGIC 0x4D4F3346u /* "F3OM" */

/* ------------------------------------------------------------ names -- */

static bool has(const char *s, const char *needle)
{
	const size_t n = strlen(needle);
	for (; *s; ++s)
		if (strncasecmp(s, needle, n) == 0)
			return true;
	return false;
}

int objmodel_classify(const char *name, bool *isWheel)
{
	if (isWheel)
		*isWheel = false;
	if (!name || !*name)
		return -1;
	if (has(name, "wheel") || has(name, "tire") || has(name, "tyre") || has(name, "rim") ||
	    has(name, "roue") || has(name, "jante") || has(name, "pneu")) {
		if (isWheel)
			*isWheel = true;
		return F3DS_OBJ_TRIM;
	}
	if (has(name, "glass") || has(name, "vitre") || has(name, "window") || has(name, "windshield") ||
	    has(name, "pare-brise") || has(name, "parebrise"))
		return F3DS_OBJ_GLASS;
	if (has(name, "tail") || has(name, "brake") || has(name, "stop") || has(name, "feu") ||
	    has(name, "rear_light") || has(name, "rearlight"))
		return F3DS_OBJ_TAILS;
	if (has(name, "head") || has(name, "phare") || has(name, "light") || has(name, "lamp"))
		return F3DS_OBJ_HEADS;
	if (has(name, "paint") || has(name, "body") || has(name, "carros") || has(name, "peinture") ||
	    has(name, "coque") || has(name, "shell") || has(name, "bodywork"))
		return F3DS_OBJ_PAINT;
	return -1;
}

/* ----------------------------------------------------------- config -- */

void objcfg_defaults(F3DSObjConfig *cfg)
{
	memset(cfg, 0, sizeof(*cfg));
	cfg->scale = 1.0f;
	cfg->clearance = 0.18f;
}

static bool number(const char **p, float *out)
{
	while (**p == ' ' || **p == '\t')
		++*p;
	char *end;
	const float v = strtof(*p, &end);
	if (end == *p || !isfinite(v) || fabsf(v) > 1e6f)
		return false;
	*out = v;
	*p = end;
	return true;
}

static void copy_text(char *dst, size_t size, const char *src)
{
	size_t n = 0;
	while (*src == ' ' || *src == '\t')
		++src;
	while (src[n] && src[n] != '\r' && src[n] != '\n' && n + 1 < size) {
		dst[n] = (char)(((unsigned char)src[n] >= 32 && (unsigned char)src[n] < 127) ? src[n] : '_');
		++n;
	}
	while (n > 0 && dst[n - 1] == ' ')
		--n;
	dst[n] = 0;
}

static bool numbers(const char *p, float *v, int n)
{
	for (int i = 0; i < n; ++i)
		if (!number(&p, &v[i]))
			return false;
	while (*p == ' ' || *p == '\t')
		++p;
	return *p == 0 || *p == '#' || *p == '\r';
}

bool objcfg_parse(const char *text, F3DSObjConfig *cfg, char err[F3DS_OBJ_ERR])
{
	char line[MAX_LINE];
	unsigned no = 0;
	err[0] = 0;
	while (*text) {
		size_t n = 0;
		while (text[n] && text[n] != '\n')
			++n;
		++no;
		if (n >= sizeof(line)) {
			snprintf(err, F3DS_OBJ_ERR, "vehicle.cfg l.%u trop longue", no);
			return false;
		}
		memcpy(line, text, n);
		line[n] = 0;
		text += n + (text[n] ? 1 : 0);
		const char *p = line;
		while (*p == ' ' || *p == '\t')
			++p;
		if (!*p || *p == '#' || *p == '\r')
			continue;
		char key[24];
		size_t k = 0;
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && k + 1 < sizeof(key))
			key[k++] = *p++;
		key[k] = 0;
		float v[3];
		bool ok = true;
		if (!strcmp(key, "id"))
			copy_text(cfg->id, sizeof(cfg->id), p);
		else if (!strcmp(key, "name"))
			copy_text(cfg->name, sizeof(cfg->name), p);
		else if (!strcmp(key, "scale")) {
			ok = numbers(p, v, 1) && v[0] > 1e-4f && v[0] < 1e4f;
			if (ok) cfg->scale = v[0];
		} else if (!strcmp(key, "length")) {
			ok = numbers(p, v, 1) && v[0] >= 0.0f && v[0] < 30.0f;
			if (ok) cfg->length = v[0];
		} else if (!strcmp(key, "up")) {
			while (*p == ' ') ++p;
			if (tolower((unsigned char)*p) == 'y') cfg->up = 0;
			else if (tolower((unsigned char)*p) == 'z') cfg->up = 1;
			else ok = false;
		} else if (!strcmp(key, "forward")) {
			char a[4] = { 0 };
			while (*p == ' ') ++p;
			for (int i = 0; i < 2 && p[i] && p[i] != ' ' && p[i] != '\r'; ++i)
				a[i] = (char)tolower((unsigned char)p[i]);
			const char *s = a;
			bool neg = false;
			if (*s == '-' || *s == '+') {
				neg = *s == '-';
				++s;
			}
			if (*s == 'z') cfg->forward = neg ? F3DS_OBJ_FWD_NZ : F3DS_OBJ_FWD_PZ;
			else if (*s == 'x') cfg->forward = neg ? F3DS_OBJ_FWD_NX : F3DS_OBJ_FWD_PX;
			else ok = false;
		} else if (!strcmp(key, "origin")) {
			ok = numbers(p, v, 3);
			if (ok) {
				cfg->hasOrigin = true;
				memcpy(cfg->origin, v, sizeof(v));
			}
		} else if (!strcmp(key, "clearance")) {
			ok = numbers(p, v, 1) && v[0] >= 0.0f && v[0] < 2.0f;
			if (ok) cfg->clearance = v[0];
		} else if (!strcmp(key, "wheel_front") || !strcmp(key, "wheel_rear")) {
			ok = numbers(p, v, 2) && fabsf(v[0]) < 3.0f && fabsf(v[1]) < 8.0f;
			if (ok) {
				float *dst = key[6] == 'f' ? cfg->wheelFront : cfg->wheelRear;
				dst[0] = fabsf(v[0]);
				dst[1] = v[1];
				cfg->hasWheels = true;
			}
		} else if (!strcmp(key, "wheel_radius")) {
			ok = numbers(p, v, 1) && v[0] >= 0.15f && v[0] <= 0.8f;
			if (ok) cfg->wheelRadius = v[0];
		} else if (!strcmp(key, "wheel_width")) {
			ok = numbers(p, v, 1) && v[0] >= 0.05f && v[0] <= 0.5f;
			if (ok) cfg->wheelHalfWidth = v[0] * 0.5f;
		} else if (!strcmp(key, "box")) {
			ok = numbers(p, v, 3) && v[0] > 0.3f && v[1] > 0.3f && v[2] > 0.5f && v[0] < 5.0f &&
				v[1] < 5.0f && v[2] < 10.0f;
			if (ok) {
				cfg->hasBox = true;
				memcpy(cfg->box, v, sizeof(v));
			}
		}
		/* Unknown keys are ignored so newer packages still load. */
		if (!ok) {
			snprintf(err, F3DS_OBJ_ERR, "vehicle.cfg l.%u : %s", no, key);
			return false;
		}
	}
	return true;
}

/* ------------------------------------------------------- containers -- */

typedef struct {
	void *data;
	uint32_t count, capacity;
	size_t item;
	uint32_t limit;
} Array;

static void *push(Array *a)
{
	if (a->count >= a->limit)
		return NULL;
	if (a->count == a->capacity) {
		uint32_t cap = a->capacity ? a->capacity * 2u : 256u;
		if (cap > a->limit)
			cap = a->limit;
		void *grown = realloc(a->data, (size_t)cap * a->item);
		if (!grown)
			return NULL;
		a->data = grown;
		a->capacity = cap;
	}
	return (char *)a->data + (size_t)a->count++ * a->item;
}

typedef struct { float p[3], n[3], uv[2]; } Corner;
typedef struct {
	Corner c[3];
	uint8_t part;
	bool smooth;
	float col[3];
} Tri;

typedef struct {
	char name[32];
	float kd[3];
	bool hasKd;
	int part;      /* -1 when the name says nothing */
	bool wheel;
} Material;

static void material_defaults(Material *m, const char *name)
{
	memset(m, 0, sizeof(*m));
	snprintf(m->name, sizeof(m->name), "%s", name);
	m->part = objmodel_classify(name, &m->wheel);
}

/* ------------------------------------------------------------- MTL -- */

static bool parse_mtl(const char *text, Array *mats, char err[F3DS_OBJ_ERR])
{
	char line[MAX_LINE];
	Material *cur = NULL;
	unsigned no = 0;
	while (text && *text) {
		size_t n = 0;
		while (text[n] && text[n] != '\n')
			++n;
		++no;
		if (n >= sizeof(line)) {
			snprintf(err, F3DS_OBJ_ERR, "MTL l.%u trop longue", no);
			return false;
		}
		memcpy(line, text, n);
		line[n] = 0;
		text += n + (text[n] ? 1 : 0);
		const char *p = line;
		while (*p == ' ' || *p == '\t')
			++p;
		if (!strncmp(p, "newmtl", 6) && (p[6] == ' ' || p[6] == '\t')) {
			cur = push(mats);
			if (!cur) {
				snprintf(err, F3DS_OBJ_ERR, "MTL : trop de matériaux");
				return false;
			}
			char name[32];
			copy_text(name, sizeof(name), p + 7);
			material_defaults(cur, name);
		} else if (cur && p[0] == 'K' && p[1] == 'd' && (p[2] == ' ' || p[2] == '\t')) {
			float v[3];
			if (!numbers(p + 2, v, 3)) {
				snprintf(err, F3DS_OBJ_ERR, "MTL l.%u : couleur Kd", no);
				return false;
			}
			for (int i = 0; i < 3; ++i)
				cur->kd[i] = clampf(v[i], 0.0f, 1.0f);
			cur->hasKd = true;
		}
	}
	return true;
}

/* ------------------------------------------------------- triangles -- */

static float tri_area2(const float *a, const float *b, const float *c)
{
	const FVec3 u = fvec3(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
	const FVec3 v = fvec3(c[0] - a[0], c[1] - a[1], c[2] - a[2]);
	return fvec3_len(fvec3_cross(u, v));
}

/* Ear clipping of a polygon of "n" corners; emits n - 2 index triples. */
static int triangulate(const Corner *poly, int n, int out[][3])
{
	if (n == 3) {
		out[0][0] = 0; out[0][1] = 1; out[0][2] = 2;
		return 1;
	}
	/* Newell normal picks the projection plane. */
	FVec3 nrm = fvec3(0, 0, 0);
	for (int i = 0; i < n; ++i) {
		const float *a = poly[i].p, *b = poly[(i + 1) % n].p;
		nrm.x += (a[1] - b[1]) * (a[2] + b[2]);
		nrm.y += (a[2] - b[2]) * (a[0] + b[0]);
		nrm.z += (a[0] - b[0]) * (a[1] + b[1]);
	}
	const float ax = fabsf(nrm.x), ay = fabsf(nrm.y), az = fabsf(nrm.z);
	const int i0 = (ax >= ay && ax >= az) ? 1 : (ay >= az ? 2 : 0);
	const int i1 = (ax >= ay && ax >= az) ? 2 : (ay >= az ? 0 : 1);
	const float sign = ((ax >= ay && ax >= az) ? nrm.x : (ay >= az ? nrm.y : nrm.z)) >= 0.0f ? 1.0f : -1.0f;
	int idx[MAX_FACE];
	for (int i = 0; i < n; ++i)
		idx[i] = i;
	int left = n, made = 0, guard = 0;
	while (left > 3 && guard++ < 4 * n * n) {
		bool clipped = false;
		for (int i = 0; i < left && !clipped; ++i) {
			const int ia = idx[(i + left - 1) % left], ib = idx[i], ic = idx[(i + 1) % left];
			const float *a = poly[ia].p, *b = poly[ib].p, *c = poly[ic].p;
			const float cross = sign * ((b[i0] - a[i0]) * (c[i1] - a[i1]) - (b[i1] - a[i1]) * (c[i0] - a[i0]));
			if (cross <= 1e-9f)
				continue;
			bool inside = false;
			for (int j = 0; j < left && !inside; ++j) {
				const int k = idx[j];
				if (k == ia || k == ib || k == ic)
					continue;
				const float *q = poly[k].p;
				const float d1 = sign * ((b[i0] - a[i0]) * (q[i1] - a[i1]) - (b[i1] - a[i1]) * (q[i0] - a[i0]));
				const float d2 = sign * ((c[i0] - b[i0]) * (q[i1] - b[i1]) - (c[i1] - b[i1]) * (q[i0] - b[i0]));
				const float d3 = sign * ((a[i0] - c[i0]) * (q[i1] - c[i1]) - (a[i1] - c[i1]) * (q[i0] - c[i0]));
				inside = d1 >= 0.0f && d2 >= 0.0f && d3 >= 0.0f;
			}
			if (inside)
				continue;
			out[made][0] = ia; out[made][1] = ib; out[made][2] = ic;
			++made;
			for (int j = i; j < left - 1; ++j)
				idx[j] = idx[j + 1];
			--left;
			clipped = true;
		}
		if (!clipped)
			break;
	}
	if (left == 3) {
		out[made][0] = idx[0]; out[made][1] = idx[1]; out[made][2] = idx[2];
		++made;
	} else {
		/* Self-intersecting outline: fall back to a fan so nothing is lost. */
		made = 0;
		for (int i = 1; i + 1 < n; ++i) {
			out[made][0] = 0; out[made][1] = i; out[made][2] = i + 1;
			++made;
		}
	}
	return made;
}

/* ---------------------------------------------------------- parser -- */

static bool index_of(const char **p, int count, uint32_t *out, bool *present)
{
	*present = false;
	if (**p == '/' || **p == ' ' || **p == 0 || **p == '\r')
		return true;
	char *end;
	const long v = strtol(*p, &end, 10);
	if (end == *p)
		return false;
	*p = end;
	if (v == 0)
		return false;
	const long at = v > 0 ? v - 1 : (long)count + v;
	if (at < 0 || at >= count)
		return false;
	*out = (uint32_t)at;
	*present = true;
	return true;
}

static void rotate_axes(const F3DSObjConfig *cfg, const float in[3], float out[3])
{
	float x = in[0], y = in[1], z = in[2];
	if (cfg->up == 1) {
		const float t = y;
		y = z;
		z = -t;
	}
	switch (cfg->forward) {
	case F3DS_OBJ_FWD_NZ: x = -x; z = -z; break;
	case F3DS_OBJ_FWD_PX: { const float t = x; x = -z; z = t; break; }
	case F3DS_OBJ_FWD_NX: { const float t = x; x = z; z = -t; break; }
	default: break;
	}
	out[0] = x; out[1] = y; out[2] = z;
}

typedef struct {
	Array pos, uv, nrm, mats, tris;
} Work;

static void work_free(Work *w)
{
	free(w->pos.data); free(w->uv.data); free(w->nrm.data); free(w->mats.data); free(w->tris.data);
}

static const Material *find_material(const Array *mats, const char *name)
{
	const Material *m = mats->data;
	for (uint32_t i = 0; i < mats->count; ++i)
		if (!strcmp(m[i].name, name))
			return &m[i];
	return NULL;
}

static bool read_float3(const char *p, float *v, int n)
{
	return numbers(p, v, n);
}

static bool parse_obj(const char *text, const F3DSObjConfig *cfg, Work *w, uint32_t *dropped,
	char err[F3DS_OBJ_ERR])
{
	char line[MAX_LINE];
	Material fallback;
	material_defaults(&fallback, "");
	const Material *cur = &fallback;
	char group[32] = "";
	Material groupMat;
	material_defaults(&groupMat, "");
	unsigned no = 0;
	while (*text) {
		size_t n = 0;
		while (text[n] && text[n] != '\n')
			++n;
		++no;
		if (n >= sizeof(line)) {
			snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u trop longue", no);
			return false;
		}
		memcpy(line, text, n);
		line[n] = 0;
		text += n + (text[n] ? 1 : 0);
		const char *p = line;
		while (*p == ' ' || *p == '\t')
			++p;
		if (p[0] == 'v' && (p[1] == ' ' || p[1] == '\t')) {
			float v[3], r[3];
			if (!read_float3(p + 1, v, 3)) {
				/* Extra components (colours) after xyz are tolerated. */
				const char *q = p + 1;
				if (!number(&q, &v[0]) || !number(&q, &v[1]) || !number(&q, &v[2])) {
					snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : sommet invalide", no);
					return false;
				}
			}
			rotate_axes(cfg, v, r);
			if (w->pos.count >= w->pos.limit) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ : trop de sommets (max %u)", F3DS_OBJ_MAX_POS);
				return false;
			}
			float *o = push(&w->pos);
			if (!o) {
				snprintf(err, F3DS_OBJ_ERR, "mémoire insuffisante");
				return false;
			}
			memcpy(o, r, sizeof(r));
		} else if (p[0] == 'v' && p[1] == 'n' && (p[2] == ' ' || p[2] == '\t')) {
			float v[3], r[3];
			const char *q = p + 2;
			if (!number(&q, &v[0]) || !number(&q, &v[1]) || !number(&q, &v[2])) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : normale invalide", no);
				return false;
			}
			rotate_axes(cfg, v, r);
			float *o = push(&w->nrm);
			if (!o) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ : trop de normales");
				return false;
			}
			memcpy(o, r, sizeof(r));
		} else if (p[0] == 'v' && p[1] == 't' && (p[2] == ' ' || p[2] == '\t')) {
			float v[2];
			const char *q = p + 2;
			if (!number(&q, &v[0]) || !number(&q, &v[1])) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : UV invalide", no);
				return false;
			}
			float *o = push(&w->uv);
			if (!o) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ : trop de UV");
				return false;
			}
			memcpy(o, v, sizeof(v));
		} else if (!strncmp(p, "usemtl", 6) && (p[6] == ' ' || p[6] == '\t')) {
			char name[32];
			copy_text(name, sizeof(name), p + 7);
			cur = find_material(&w->mats, name);
			if (!cur) {
				/* Unknown to the MTL: the name alone still picks the part. */
				Material *m = push(&w->mats);
				if (!m) {
					snprintf(err, F3DS_OBJ_ERR, "OBJ : trop de matériaux");
					return false;
				}
				material_defaults(m, name);
				cur = m;
			}
		} else if ((p[0] == 'g' || p[0] == 'o') && (p[1] == ' ' || p[1] == '\t')) {
			copy_text(group, sizeof(group), p + 2);
			material_defaults(&groupMat, group);
		} else if (p[0] == 'f' && (p[1] == ' ' || p[1] == '\t')) {
			Corner poly[MAX_FACE];
			bool hasN[MAX_FACE];
			uint32_t count = 0;
			const char *q = p + 1;
			const float *pos = w->pos.data, *uv = w->uv.data, *nr = w->nrm.data;
			while (*q) {
				while (*q == ' ' || *q == '\t' || *q == '\r')
					++q;
				if (!*q)
					break;
				if (count >= MAX_FACE) {
					snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : face trop grande", no);
					return false;
				}
				uint32_t vi = 0, ti = 0, ni = 0;
				bool hv, ht = false, hn = false;
				if (!index_of(&q, (int)w->pos.count, &vi, &hv) || !hv) {
					snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : indice invalide", no);
					return false;
				}
				if (*q == '/') {
					++q;
					if (!index_of(&q, (int)w->uv.count, &ti, &ht)) {
						snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : indice UV", no);
						return false;
					}
					if (*q == '/') {
						++q;
						if (!index_of(&q, (int)w->nrm.count, &ni, &hn)) {
							snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : indice normale", no);
							return false;
						}
					}
				}
				if (*q && *q != ' ' && *q != '\t' && *q != '\r') {
					snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : face illisible", no);
					return false;
				}
				Corner *c = &poly[count];
				memcpy(c->p, &pos[3 * vi], sizeof(c->p));
				c->uv[0] = ht ? uv[2 * ti] : 0.0f;
				c->uv[1] = ht ? uv[2 * ti + 1] : 0.0f;
				if (hn)
					memcpy(c->n, &nr[3 * ni], sizeof(c->n));
				else
					memset(c->n, 0, sizeof(c->n));
				hasN[count] = hn;
				++count;
			}
			if (count < 3) {
				snprintf(err, F3DS_OBJ_ERR, "OBJ l.%u : face < 3 sommets", no);
				return false;
			}
			/* Part: the material name first, then the group name. */
			int part = cur->part;
			bool wheel = cur->wheel;
			if (part < 0 && !wheel) {
				part = groupMat.part;
				wheel = groupMat.wheel;
			}
			int tri[MAX_FACE][3];
			const int made = triangulate(poly, (int)count, tri);
			for (int t = 0; t < made; ++t) {
				const Corner *c0 = &poly[tri[t][0]], *c1 = &poly[tri[t][1]], *c2 = &poly[tri[t][2]];
				if (tri_area2(c0->p, c1->p, c2->p) < 1e-10f)
					continue;
				if (wheel) {
					++*dropped;
					continue;
				}
				Tri *o = push(&w->tris);
				if (!o) {
					snprintf(err, F3DS_OBJ_ERR, "OBJ : trop de triangles (max %u)", F3DS_OBJ_MAX_TRIS);
					return false;
				}
				o->c[0] = *c0; o->c[1] = *c1; o->c[2] = *c2;
				o->part = (uint8_t)(part < 0 ? F3DS_OBJ_TRIM : part);
				const bool own = hasN[tri[t][0]] && hasN[tri[t][1]] && hasN[tri[t][2]];
				o->smooth = !own;
				if (!own) {
					const FVec3 nn = fvec3_normalize(fvec3_cross(
						fvec3(c1->p[0] - c0->p[0], c1->p[1] - c0->p[1], c1->p[2] - c0->p[2]),
						fvec3(c2->p[0] - c0->p[0], c2->p[1] - c0->p[1], c2->p[2] - c0->p[2])));
					for (int k = 0; k < 3; ++k) {
						o->c[k].n[0] = nn.x; o->c[k].n[1] = nn.y; o->c[k].n[2] = nn.z;
					}
				}
				const Material *src = cur->part >= 0 || cur->hasKd ? cur : (groupMat.part >= 0 ? &groupMat : cur);
				static const float dflt[F3DS_OBJ_PARTS][3] = {
					{ 1.0f, 1.0f, 1.0f }, { 0.05f, 0.09f, 0.12f }, { 0.30f, 0.30f, 0.32f },
					{ 1.0f, 0.95f, 0.80f }, { 0.90f, 0.10f, 0.08f } };
				for (int k = 0; k < 3; ++k)
					o->col[k] = src->hasKd ? src->kd[k] : dflt[o->part][k];
				if (o->part == F3DS_OBJ_PAINT)
					o->col[0] = o->col[1] = o->col[2] = 1.0f;
			}
		}
		/* Everything else (comments, s, mtllib, l, p...) is ignored. */
	}
	return true;
}

/* Normals of faces meeting at less than about 50 degrees are averaged. */
static void smooth_normals(Tri *tris, uint32_t count)
{
	const uint32_t total = count * 3u;
	enum { BUCKETS = 16384, CELL_INV = 25 };
	int32_t *head = malloc(sizeof(int32_t) * BUCKETS);
	int32_t *next = malloc(sizeof(int32_t) * total);
	int32_t *cell = malloc(sizeof(int32_t) * 3u * total);
	float *out = malloc(sizeof(float) * 3u * total);
	if (!head || !next || !cell || !out) {
		free(head); free(next); free(cell); free(out);
		return;
	}
#define CORNER(i) (tris[(i) / 3].c[(i) % 3])
#define HASH(x, y, z) (((uint32_t)(x) * 73856093u ^ (uint32_t)(y) * 19349663u ^ (uint32_t)(z) * 83492791u) & (BUCKETS - 1u))
	for (int i = 0; i < BUCKETS; ++i)
		head[i] = -1;
	for (uint32_t i = 0; i < total; ++i) {
		const Corner *c = &CORNER(i);
		for (int a = 0; a < 3; ++a)
			cell[3 * i + a] = (int32_t)floorf(c->p[a] * CELL_INV);
		const uint32_t h = HASH(cell[3 * i], cell[3 * i + 1], cell[3 * i + 2]);
		next[i] = head[h];
		head[h] = (int32_t)i;
	}
	for (uint32_t i = 0; i < total; ++i) {
		const Corner *ci = &CORNER(i);
		if (!tris[i / 3].smooth) {
			memcpy(&out[3 * i], ci->n, sizeof(float) * 3);
			continue;
		}
		FVec3 sum = fvec3(0, 0, 0);
		const FVec3 own = fvec3(ci->n[0], ci->n[1], ci->n[2]);
		for (int dx = -1; dx <= 1; ++dx)
			for (int dy = -1; dy <= 1; ++dy)
				for (int dz = -1; dz <= 1; ++dz) {
					const int32_t x = cell[3 * i] + dx, y = cell[3 * i + 1] + dy, z = cell[3 * i + 2] + dz;
					for (int32_t j = head[HASH(x, y, z)]; j >= 0; j = next[j]) {
						if (cell[3 * j] != x || cell[3 * j + 1] != y || cell[3 * j + 2] != z)
							continue;
						const Corner *cj = &CORNER((uint32_t)j);
						if (!tris[j / 3].smooth)
							continue;
						if (fabsf(ci->p[0] - cj->p[0]) > 0.02f || fabsf(ci->p[1] - cj->p[1]) > 0.02f ||
						    fabsf(ci->p[2] - cj->p[2]) > 0.02f)
							continue;
						const FVec3 n = fvec3(cj->n[0], cj->n[1], cj->n[2]);
						if (fvec3_dot(own, n) > 0.64f)
							sum = fvec3_add(sum, n);
					}
				}
		sum = fvec3_normalize(sum);
		out[3 * i] = sum.x; out[3 * i + 1] = sum.y; out[3 * i + 2] = sum.z;
	}
	for (uint32_t i = 0; i < total; ++i)
		memcpy(CORNER(i).n, &out[3 * i], sizeof(float) * 3);
#undef CORNER
#undef HASH
	free(head); free(next); free(cell); free(out);
}

bool objmodel_build(const char *obj, const char *mtl, const F3DSObjConfig *cfg, F3DSObjModel *out,
	char err[F3DS_OBJ_ERR])
{
	memset(out, 0, sizeof(*out));
	err[0] = 0;
	Work w;
	memset(&w, 0, sizeof(w));
	w.pos = (Array){ .item = 3 * sizeof(float), .limit = F3DS_OBJ_MAX_POS };
	w.nrm = (Array){ .item = 3 * sizeof(float), .limit = F3DS_OBJ_MAX_POS };
	w.uv = (Array){ .item = 2 * sizeof(float), .limit = F3DS_OBJ_MAX_POS };
	w.mats = (Array){ .item = sizeof(Material), .limit = F3DS_OBJ_MAX_MATS };
	w.tris = (Array){ .item = sizeof(Tri), .limit = F3DS_OBJ_MAX_TRIS };
	bool ok = (!mtl || parse_mtl(mtl, &w.mats, err)) && parse_obj(obj, cfg, &w, &out->dropped, err);
	if (ok && w.tris.count == 0) {
		snprintf(err, F3DS_OBJ_ERR, "OBJ : aucun triangle de carrosserie");
		ok = false;
	}
	if (!ok) {
		work_free(&w);
		return false;
	}
	Tri *tris = w.tris.data;
	const uint32_t count = w.tris.count;
	smooth_normals(tris, count);   /* only touches corners without file normals */

	/* Bounds in the rotated frame decide scale and origin. */
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	for (uint32_t t = 0; t < count; ++t)
		for (int k = 0; k < 3; ++k)
			for (int a = 0; a < 3; ++a) {
				lo[a] = fminf(lo[a], tris[t].c[k].p[a]);
				hi[a] = fmaxf(hi[a], tris[t].c[k].p[a]);
			}
	float scale = cfg->scale;
	if (cfg->length > 0.0f && hi[2] - lo[2] > 1e-6f)
		scale = cfg->length / (hi[2] - lo[2]);
	float org[3];
	if (cfg->hasOrigin) {
		float r[3];
		rotate_axes(cfg, cfg->origin, r);
		memcpy(org, r, sizeof(org));
	} else {
		org[0] = 0.5f * (lo[0] + hi[0]);
		org[1] = lo[1] - cfg->clearance / scale;
		org[2] = 0.5f * (lo[2] + hi[2]);
	}
	for (int a = 0; a < 3; ++a) {
		out->lo[a] = (lo[a] - org[a]) * scale;
		out->hi[a] = (hi[a] - org[a]) * scale;
	}
	const float sx = out->hi[0] - out->lo[0], sy = out->hi[1] - out->lo[1], sz = out->hi[2] - out->lo[2];
	if (!isfinite(sx + sy + sz) || sz < 1.5f || sz > 12.0f || sx < 0.8f || sx > 4.0f || sy < 0.4f || sy > 4.0f) {
		snprintf(err, F3DS_OBJ_ERR, "taille %.1fx%.1fx%.1f m hors limites", sx, sy, sz);
		work_free(&w);
		return false;
	}
	out->verts = malloc(sizeof(F3DSVertex) * count * 3u);
	if (!out->verts) {
		snprintf(err, F3DS_OBJ_ERR, "mémoire insuffisante");
		work_free(&w);
		return false;
	}
	F3DSBuilder b;
	mb_init(&b, out->verts, count * 3u);
	for (int part = 0; part < F3DS_OBJ_PARTS; ++part) {
		const uint32_t start = b.count;
		for (uint32_t t = 0; t < count; ++t) {
			if (tris[t].part != part)
				continue;
			for (int k = 0; k < 3; ++k) {
				const Corner *c = &tris[t].c[k];
				mb_vertex(&b, fvec3((c->p[0] - org[0]) * scale, (c->p[1] - org[1]) * scale,
					(c->p[2] - org[2]) * scale), fvec3_normalize(fvec3(c->n[0], c->n[1], c->n[2])),
					c->uv[0], c->uv[1], RGBF(tris[t].col[0], tris[t].col[1], tris[t].col[2]));
			}
			++out->tris;
		}
		out->part[part] = mb_since(&b, start);
	}
	out->count = b.count;
	out->cfg = *cfg;
	if (out->cfg.length > 0.0f)
		out->cfg.scale = scale;
	work_free(&w);
	return true;
}

void objmodel_free(F3DSObjModel *m)
{
	free(m->verts);
	memset(m, 0, sizeof(*m));
}

/* ----------------------------------------------------------- cache -- */

uint32_t objmodel_stamp(const void *obj, size_t objLen, const void *mtl, size_t mtlLen,
	const void *cfg, size_t cfgLen)
{
	uint32_t h = save_crc32(obj, objLen);
	h = h * 31u ^ save_crc32(mtl ? mtl : "", mtl ? mtlLen : 0);
	h = h * 31u ^ save_crc32(cfg ? cfg : "", cfg ? cfgLen : 0);
	h ^= (uint32_t)objLen * 2654435761u ^ (uint32_t)mtlLen * 40503u ^ (uint32_t)cfgLen * 97u;
	return h ^ F3DS_OBJ_CONVERTER * 0x9E3779B1u;
}

typedef struct {
	uint32_t magic, converter, stamp, count, tris, dropped;
	F3DSRange part[F3DS_OBJ_PARTS];
	float lo[3], hi[3];
	F3DSObjConfig cfg;
} CacheHeader;

bool objmodel_cache_write(const char *path, uint32_t stamp, const F3DSObjModel *m)
{
	char tmp[256];
	if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
		return false;
	CacheHeader h;
	memset(&h, 0, sizeof(h));
	h.magic = CACHE_MAGIC;
	h.converter = F3DS_OBJ_CONVERTER;
	h.stamp = stamp;
	h.count = m->count;
	h.tris = m->tris;
	h.dropped = m->dropped;
	memcpy(h.part, m->part, sizeof(h.part));
	memcpy(h.lo, m->lo, sizeof(h.lo));
	memcpy(h.hi, m->hi, sizeof(h.hi));
	h.cfg = m->cfg;
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return false;
	const size_t bytes = sizeof(F3DSVertex) * m->count;
	uint32_t crc = save_crc32(&h, sizeof(h)) ^ save_crc32(m->verts, bytes);
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(m->verts, 1, bytes, f) == bytes &&
		fwrite(&crc, sizeof(crc), 1, f) == 1;
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		remove(tmp);
		return false;
	}
	remove(path);
	if (rename(tmp, path) != 0) {
		remove(tmp);
		return false;
	}
	return true;
}

bool objmodel_cache_read(const char *path, uint32_t stamp, F3DSObjModel *out)
{
	memset(out, 0, sizeof(*out));
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	CacheHeader h;
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == CACHE_MAGIC &&
		h.converter == F3DS_OBJ_CONVERTER && h.stamp == stamp && h.count > 0 &&
		h.count <= F3DS_OBJ_MAX_VERTS && h.count % 3u == 0 && h.tris * 3u == h.count;
	uint32_t sum = 0;
	for (int i = 0; ok && i < F3DS_OBJ_PARTS; ++i) {
		ok = h.part[i].start == sum && h.part[i].start + h.part[i].count <= h.count;
		sum += h.part[i].count;
	}
	ok = ok && sum == h.count;
	F3DSVertex *v = ok ? malloc(sizeof(F3DSVertex) * h.count) : NULL;
	uint32_t crc = 0;
	ok = ok && v && fread(v, sizeof(F3DSVertex), h.count, f) == h.count && fread(&crc, sizeof(crc), 1, f) == 1 &&
		crc == (save_crc32(&h, sizeof(h)) ^ save_crc32(v, sizeof(F3DSVertex) * h.count));
	fclose(f);
	if (!ok) {
		free(v);
		return false;
	}
	out->verts = v;
	out->count = h.count;
	out->tris = h.tris;
	out->dropped = h.dropped;
	memcpy(out->part, h.part, sizeof(out->part));
	memcpy(out->lo, h.lo, sizeof(out->lo));
	memcpy(out->hi, h.hi, sizeof(out->hi));
	out->cfg = h.cfg;
	return true;
}
