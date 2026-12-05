#include "objmodel.h"
#include "save_io.h"
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_LEN 400
#define POLY_MAX 48

typedef struct { float p[3]; } P3;
typedef struct { float u, v; } P2;

typedef struct {
	char name[32];
	float kd[3];
	bool hasKd;
} Material;

typedef struct {
	float p[3][3], n[3][3], uv[3][2], fn[3];
	bool hasN[3];
	uint8_t part;
	float col[3];
} Tri;

static void fail(char err[F3DS_OBJ_ERR], const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#include <stdarg.h>
static void fail(char err[F3DS_OBJ_ERR], const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(err, F3DS_OBJ_ERR, fmt, ap);
	va_end(ap);
}

/* ---- configuration ----------------------------------------------------- */

void objcfg_defaults(F3DSObjConfig *c)
{
	memset(c, 0, sizeof(*c));
	c->scale = 1.0f;
	c->forward = F3DS_OBJ_FWD_PZ;
	c->clearance = 0.18f;
}

/* Next whitespace separated token of a line; NULL at the end. */
static char *token(char **cursor)
{
	char *s = *cursor;
	while (*s && isspace((unsigned char)*s))
		++s;
	if (!*s) {
		*cursor = s;
		return NULL;
	}
	char *start = s;
	while (*s && !isspace((unsigned char)*s))
		++s;
	if (*s)
		*s++ = '\0';
	*cursor = s;
	return start;
}

static bool number(char **cursor, float *out)
{
	char *t = token(cursor);
	if (!t)
		return false;
	char *end;
	errno = 0;
	const double v = strtod(t, &end);
	if (end == t || *end || errno || !isfinite(v) || fabs(v) > 1e6)
		return false;
	*out = (float)v;
	return true;
}

/* Copies the next line of "*text" into line; false at the end of the text. */
static bool next_line(const char **text, char *line, bool *tooLong)
{
	const char *s = *text;
	if (!*s)
		return false;
	size_t n = 0;
	*tooLong = false;
	while (*s && *s != '\n') {
		if (n < LINE_MAX_LEN - 1)
			line[n++] = *s;
		else
			*tooLong = true;
		++s;
	}
	line[n] = '\0';
	if (n && line[n - 1] == '\r')
		line[n - 1] = '\0';
	*text = *s ? s + 1 : s;
	return true;
}

static bool in_range(float v, float lo, float hi) { return v >= lo && v <= hi; }

bool objcfg_parse(const char *text, F3DSObjConfig *cfg, char err[F3DS_OBJ_ERR])
{
	objcfg_defaults(cfg);
	char line[LINE_MAX_LEN];
	bool tooLong;
	int lineNo = 0;
	while (next_line(&text, line, &tooLong)) {
		++lineNo;
		if (tooLong) {
			fail(err, "vehicle.cfg ligne %d trop longue", lineNo);
			return false;
		}
		char *hash = strchr(line, '#');
		if (hash)
			*hash = '\0';
		char *cur = line;
		char *key = token(&cur);
		if (!key)
			continue;
		for (char *k = key; *k; ++k)
			*k = (char)tolower((unsigned char)*k);
		bool ok = false;
		if (!strcmp(key, "id") || !strcmp(key, "name")) {
			char *v = token(&cur);
			char *dst = key[0] == 'i' ? cfg->id : cfg->name;
			if (v && *v) {
				size_t n = 0;
				/* A name may hold spaces: the rest of the line. */
				char *rest = v;
				if (key[0] == 'n' && cur[0]) {
					size_t len = strlen(v);
					v[len] = ' ';
					rest = v;
				}
				for (const char *c = rest; *c && n < 31; ++c)
					dst[n++] = (*c == '\t') ? ' ' : *c;
				while (n && dst[n - 1] == ' ')
					--n;
				dst[n] = '\0';
				ok = n > 0;
				cur += strlen(cur);
			}
			if (ok && key[0] == 'i')
				for (const char *c = cfg->id; *c; ++c)
					if (!isalnum((unsigned char)*c) && *c != '_' && *c != '-')
						ok = false;
		} else if (!strcmp(key, "scale")) {
			ok = number(&cur, &cfg->scale) && in_range(cfg->scale, 1e-4f, 1e3f);
		} else if (!strcmp(key, "length")) {
			ok = number(&cur, &cfg->length) && in_range(cfg->length, 0.8f, 20.0f);
		} else if (!strcmp(key, "up")) {
			char *v = token(&cur);
			ok = v && (!strcmp(v, "y") || !strcmp(v, "z"));
			if (ok)
				cfg->up = v[0] == 'z';
		} else if (!strcmp(key, "forward")) {
			char *v = token(&cur);
			static const char *const names[4] = { "+z", "-z", "+x", "-x" };
			for (int i = 0; v && i < 4; ++i)
				if (!strcmp(v, names[i]) || (i == 0 && !strcmp(v, "z")) || (i == 2 && !strcmp(v, "x"))) {
					cfg->forward = i;
					ok = true;
				}
		} else if (!strcmp(key, "origin")) {
			ok = number(&cur, &cfg->origin[0]) && number(&cur, &cfg->origin[1]) && number(&cur, &cfg->origin[2]);
			cfg->hasOrigin = ok;
		} else if (!strcmp(key, "clearance")) {
			ok = number(&cur, &cfg->clearance) && in_range(cfg->clearance, 0.0f, 1.0f);
		} else if (!strcmp(key, "wheel_front") || !strcmp(key, "wheel_rear")) {
			float *w = key[6] == 'f' ? cfg->wheelFront : cfg->wheelRear;
			ok = number(&cur, &w[0]) && number(&cur, &w[1]) && in_range(w[0], 0.3f, 1.6f) &&
				in_range(w[1], -4.5f, 4.5f);
			if (ok && (key[6] == 'f') == (w[1] < 0.0f))
				ok = false;
			if (ok)
				cfg->hasWheels = true; /* completeness checked below */
		} else if (!strcmp(key, "wheel_radius")) {
			ok = number(&cur, &cfg->wheelRadius) && in_range(cfg->wheelRadius, 0.15f, 0.65f);
		} else if (!strcmp(key, "wheel_width")) {
			ok = number(&cur, &cfg->wheelHalfWidth) && in_range(cfg->wheelHalfWidth, 0.05f, 0.30f);
		} else if (!strcmp(key, "box")) {
			ok = number(&cur, &cfg->box[0]) && number(&cur, &cfg->box[1]) && number(&cur, &cfg->box[2]) &&
				in_range(cfg->box[0], 0.3f, 3.0f) && in_range(cfg->box[1], 0.3f, 3.0f) &&
				in_range(cfg->box[2], 0.8f, 7.0f);
			cfg->hasBox = ok;
		} else {
			fail(err, "vehicle.cfg ligne %d : cle inconnue", lineNo);
			return false;
		}
		if (!ok || token(&cur)) {
			fail(err, "vehicle.cfg ligne %d : valeur invalide", lineNo);
			return false;
		}
	}
	if (cfg->hasWheels && (cfg->wheelFront[0] <= 0.0f || cfg->wheelRear[0] <= 0.0f)) {
		fail(err, "vehicle.cfg : wheel_front et wheel_rear");
		return false;
	}
	return true;
}

/* ---- material names ---------------------------------------------------- */

static bool has(const char *s, const char *needle) { return strstr(s, needle) != NULL; }

int objmodel_classify(const char *name, bool *isWheel)
{
	char low[40];
	size_t n = 0;
	for (; name[n] && n < sizeof(low) - 1; ++n)
		low[n] = (char)tolower((unsigned char)name[n]);
	low[n] = '\0';
	if (isWheel) {
		bool wheel = has(low, "wheel") || has(low, "tire") || has(low, "tyre") || has(low, "roue") ||
			has(low, "pneu") || has(low, "jante");
		/* "rim" alone, but not trim or primer. */
		for (const char *p = low; !wheel && (p = strstr(p, "rim")); p += 3) {
			const bool startOk = p == low || !isalpha((unsigned char)p[-1]);
			const bool endOk = !isalpha((unsigned char)p[3]) || p[3] == 's';
			wheel = startOk && endOk;
		}
		*isWheel = wheel;
	}
	if (has(low, "glass") || has(low, "vitre") || has(low, "window") || has(low, "windscreen") ||
	    has(low, "windshield") || has(low, "pare-brise") || has(low, "parebrise"))
		return F3DS_OBJ_GLASS;
	if (has(low, "tail") || has(low, "brake") || has(low, "stop") || has(low, "rear_l") ||
	    has(low, "light_r") || has(low, "feu"))
		return F3DS_OBJ_TAILS;
	if (has(low, "head") || has(low, "phare") || has(low, "light") || has(low, "lamp"))
		return F3DS_OBJ_HEADS;
	if (has(low, "paint") || has(low, "body") || has(low, "carross") || has(low, "peint") ||
	    has(low, "coque") || has(low, "shell"))
		return F3DS_OBJ_PAINT;
	return -1;
}

/* ---- MTL --------------------------------------------------------------- */

static int parse_mtl(const char *text, Material *mats, int cap)
{
	char line[LINE_MAX_LEN];
	bool tooLong;
	int count = 0;
	while (text && next_line(&text, line, &tooLong)) {
		char *cur = line;
		char *key = token(&cur);
		if (!key)
			continue;
		if (!strcmp(key, "newmtl")) {
			char *name = token(&cur);
			if (count < cap && name) {
				memset(&mats[count], 0, sizeof(Material));
				snprintf(mats[count].name, sizeof(mats[count].name), "%s", name);
				++count;
			}
		} else if (!strcmp(key, "Kd") && count > 0) {
			float c[3];
			if (number(&cur, &c[0]) && number(&cur, &c[1]) && number(&cur, &c[2])) {
				for (int i = 0; i < 3; ++i)
					mats[count - 1].kd[i] = clampf(c[i], 0.0f, 1.0f);
				mats[count - 1].hasKd = true;
			}
		}
	}
	return count;
}

/* ---- triangulation ----------------------------------------------------- */

typedef struct {
	Tri *tri;
	uint32_t count;
	uint32_t dropped;
} TriList;

static float tri_area2(const P3 *a, const P3 *b, const P3 *c)
{
	const FVec3 u = fvec3(b->p[0] - a->p[0], b->p[1] - a->p[1], b->p[2] - a->p[2]);
	const FVec3 v = fvec3(c->p[0] - a->p[0], c->p[1] - a->p[1], c->p[2] - a->p[2]);
	return fvec3_len(fvec3_cross(u, v));
}

/* Corners of one polygon, split into triangles of corner indices. */
static int triangulate(const P3 *pos, int n, int out[][3])
{
	if (n < 3)
		return 0;
	if (n == 3) {
		out[0][0] = 0; out[0][1] = 1; out[0][2] = 2;
		return 1;
	}
	if (n == 4) {
		const FVec3 d0 = fvec3(pos[2].p[0] - pos[0].p[0], pos[2].p[1] - pos[0].p[1], pos[2].p[2] - pos[0].p[2]);
		const FVec3 d1 = fvec3(pos[3].p[0] - pos[1].p[0], pos[3].p[1] - pos[1].p[1], pos[3].p[2] - pos[1].p[2]);
		if (fvec3_len(d0) <= fvec3_len(d1)) {
			out[0][0] = 0; out[0][1] = 1; out[0][2] = 2;
			out[1][0] = 0; out[1][1] = 2; out[1][2] = 3;
		} else {
			out[0][0] = 0; out[0][1] = 1; out[0][2] = 3;
			out[1][0] = 1; out[1][1] = 2; out[1][2] = 3;
		}
		return 2;
	}
	/* Ear clipping in the plane of the polygon. */
	FVec3 nrm = fvec3(0, 0, 0);
	for (int i = 0; i < n; ++i) {
		const P3 *a = &pos[i], *b = &pos[(i + 1) % n];
		nrm.x += (a->p[1] - b->p[1]) * (a->p[2] + b->p[2]);
		nrm.y += (a->p[2] - b->p[2]) * (a->p[0] + b->p[0]);
		nrm.z += (a->p[0] - b->p[0]) * (a->p[1] + b->p[1]);
	}
	int ax = 0; /* axis dropped by the projection */
	if (fabsf(nrm.y) > fabsf(nrm.x) && fabsf(nrm.y) >= fabsf(nrm.z))
		ax = 1;
	else if (fabsf(nrm.z) > fabsf(nrm.x) && fabsf(nrm.z) > fabsf(nrm.y))
		ax = 2;
	const int iu = (ax + 1) % 3, iv = (ax + 2) % 3;
	const float orient = (ax == 0 ? nrm.x : ax == 1 ? nrm.y : nrm.z) >= 0.0f ? 1.0f : -1.0f;
	int idx[POLY_MAX], left = n, made = 0;
	for (int i = 0; i < n; ++i)
		idx[i] = i;
	int guard = 0;
	while (left > 3 && guard++ < n * n) {
		bool clipped = false;
		for (int i = 0; i < left && !clipped; ++i) {
			const int a = idx[(i + left - 1) % left], b = idx[i], c = idx[(i + 1) % left];
			const float cross = ((pos[b].p[iu] - pos[a].p[iu]) * (pos[c].p[iv] - pos[a].p[iv]) -
				(pos[b].p[iv] - pos[a].p[iv]) * (pos[c].p[iu] - pos[a].p[iu])) * orient;
			if (cross <= 1e-12f)
				continue;
			bool inside = false;
			for (int j = 0; j < left && !inside; ++j) {
				const int q = idx[j];
				if (q == a || q == b || q == c)
					continue;
				float s[3];
				const int tri[3] = { a, b, c };
				for (int e = 0; e < 3; ++e) {
					const P3 *p0 = &pos[tri[e]], *p1 = &pos[tri[(e + 1) % 3]];
					s[e] = ((p1->p[iu] - p0->p[iu]) * (pos[q].p[iv] - p0->p[iv]) -
						(p1->p[iv] - p0->p[iv]) * (pos[q].p[iu] - p0->p[iu])) * orient;
				}
				inside = s[0] >= 0.0f && s[1] >= 0.0f && s[2] >= 0.0f;
			}
			if (inside)
				continue;
			out[made][0] = a; out[made][1] = b; out[made][2] = c;
			++made;
			for (int k = i; k < left - 1; ++k)
				idx[k] = idx[k + 1];
			--left;
			clipped = true;
		}
		if (!clipped)
			break;
	}
	if (left > 3) { /* not simple: fan what is left */
		for (int i = 1; i + 1 < left; ++i) {
			out[made][0] = idx[0]; out[made][1] = idx[i]; out[made][2] = idx[i + 1];
			++made;
		}
	} else {
		out[made][0] = idx[0]; out[made][1] = idx[1]; out[made][2] = idx[2];
		++made;
	}
	return made;
}

/* ---- building ---------------------------------------------------------- */

static bool parse_index(const char *tok, int *v, int *vt, int *vn, int nv, int nvt, int nvn)
{
	/* v, v/vt, v//vn or v/vt/vn; negative indices count from the end. */
	char buf[48];
	if (strlen(tok) >= sizeof(buf))
		return false;
	strcpy(buf, tok);
	int *out[3] = { v, vt, vn };
	*vt = -1;
	*vn = -1;
	const int limit[3] = { nv, nvt, nvn };
	char *part = buf;
	for (int k = 0; k < 3; ++k) {
		char *slash = strchr(part, '/');
		if (slash && k < 2)
			*slash = '\0';
		if (k == 0 || part[0]) {
			char *end;
			const long i = strtol(part, &end, 10);
			if (end == part || *end)
				return false;
			const long r = i < 0 ? limit[k] + i : i - 1;
			if (r < 0 || r >= limit[k])
				return false;
			*out[k] = (int)r;
		} else {
			*out[k] = -1;
		}
		if (!slash)
			break;
		part = slash + 1;
	}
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
	case F3DS_OBJ_FWD_PX: { const float t = x; x = -z; z = t; } break;
	case F3DS_OBJ_FWD_NX: { const float t = x; x = z; z = -t; } break;
	default: break;
	}
	out[0] = x; out[1] = y; out[2] = z;
}

static void colour_of(int part, const Material *m, float out[3])
{
	static const float WHITE[3] = { 1, 1, 1 }, HEAD[3] = { 1.0f, 0.95f, 0.78f }, TAIL[3] = { 0.90f, 0.05f, 0.04f };
	const float *kd = m && m->hasKd ? m->kd : NULL;
	switch (part) {
	case F3DS_OBJ_PAINT:
		memcpy(out, WHITE, sizeof(WHITE));
		break;
	case F3DS_OBJ_GLASS:
		for (int i = 0; i < 3; ++i)
			out[i] = kd ? kd[i] * 0.3f : 0.07f + 0.02f * i;
		break;
	case F3DS_OBJ_HEADS:
		memcpy(out, kd && kd[0] + kd[1] + kd[2] > 1.8f ? kd : HEAD, sizeof(HEAD));
		break;
	case F3DS_OBJ_TAILS:
		memcpy(out, kd && kd[0] > 0.5f && kd[1] < 0.4f && kd[2] < 0.4f ? kd : TAIL, sizeof(TAIL));
		break;
	default:
		for (int i = 0; i < 3; ++i)
			out[i] = kd ? kd[i] : 0.5f;
		break;
	}
}

static uint32_t quant_hash(const float p[3])
{
	const int32_t a = (int32_t)lroundf(p[0] * 1000.0f), b = (int32_t)lroundf(p[1] * 1000.0f),
		c = (int32_t)lroundf(p[2] * 1000.0f);
	return ((uint32_t)a * 73856093u ^ (uint32_t)b * 19349663u ^ (uint32_t)c * 83492791u) & 16383u;
}

static bool same_spot(const float a[3], const float b[3])
{
	return fabsf(a[0] - b[0]) < 0.0015f && fabsf(a[1] - b[1]) < 0.0015f && fabsf(a[2] - b[2]) < 0.0015f;
}

/* Smooth normals for corners that have none: average the faces meeting at a
 * point when they differ by less than about 50 degrees. */
static void smooth_flat(Tri *tri, uint32_t count)
{
	const uint32_t total = count * 3u;
	int32_t *head = malloc(16384 * sizeof(int32_t)), *next = malloc(total * sizeof(int32_t));
	if (!head || !next) {
		free(head);
		free(next);
		return;
	}
	for (int i = 0; i < 16384; ++i)
		head[i] = -1;
	for (uint32_t i = 0; i < total; ++i) {
		const float *p = tri[i / 3].p[i % 3];
		const uint32_t h = quant_hash(p);
		next[i] = head[h];
		head[h] = (int32_t)i;
	}
	float (*result)[3] = malloc(total * sizeof(float[3]));
	if (result) {
		for (uint32_t i = 0; i < total; ++i) {
			const Tri *t = &tri[i / 3];
			if (t->hasN[i % 3]) {
				memcpy(result[i], t->n[i % 3], sizeof(float[3]));
				continue;
			}
			const float *own = t->fn;
			float sum[3] = { 0, 0, 0 };
			for (int32_t j = head[quant_hash(t->p[i % 3])]; j >= 0; j = next[j]) {
				const Tri *o = &tri[j / 3];
				if (o->hasN[j % 3] || !same_spot(o->p[j % 3], t->p[i % 3]))
					continue;
				const float d = own[0] * o->fn[0] + own[1] * o->fn[1] + own[2] * o->fn[2];
				if (d > 0.64f)
					for (int k = 0; k < 3; ++k)
						sum[k] += o->fn[k];
			}
			const float len = sqrtf(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
			for (int k = 0; k < 3; ++k)
				result[i][k] = len > 1e-6f ? sum[k] / len : own[k];
		}
		for (uint32_t i = 0; i < total; ++i)
			memcpy(tri[i / 3].n[i % 3], result[i], sizeof(float[3]));
		free(result);
	}
	free(head);
	free(next);
}

void objmodel_free(F3DSObjModel *m)
{
	free(m->verts);
	memset(m, 0, sizeof(*m));
}

bool objmodel_build(const char *obj, const char *mtl, const F3DSObjConfig *cfgIn, F3DSObjModel *out,
	char err[F3DS_OBJ_ERR])
{
	memset(out, 0, sizeof(*out));
	out->cfg = *cfgIn;
	const F3DSObjConfig *cfg = &out->cfg;
	Material *mats = calloc(F3DS_OBJ_MAX_MATS, sizeof(Material));
	P3 *pos = malloc(F3DS_OBJ_MAX_POS * sizeof(P3));
	P3 *nrm = malloc(F3DS_OBJ_MAX_POS * sizeof(P3));
	P2 *uvs = malloc(F3DS_OBJ_MAX_POS * sizeof(P2));
	Tri *tris = malloc(F3DS_OBJ_MAX_TRIS * sizeof(Tri));
	bool ok = false;
	if (!mats || !pos || !nrm || !uvs || !tris) {
		fail(err, "memoire insuffisante");
		goto done;
	}
	const int matCount = mtl ? parse_mtl(mtl, mats, (int)F3DS_OBJ_MAX_MATS) : 0;
	int nPos = 0, nUv = 0, nNrm = 0;
	uint32_t nTris = 0, dropped = 0;
	int curMat = -1;
	char matName[32] = "", group[32] = "";
	int curPart = F3DS_OBJ_TRIM;
	bool curWheel = false;
	char line[LINE_MAX_LEN];
	bool tooLong;
	int lineNo = 0;
	for (const char *text = obj; next_line(&text, line, &tooLong);) {
		++lineNo;
		if (tooLong) {
			fail(err, "OBJ ligne %d trop longue", lineNo);
			goto done;
		}
		char *cur = line;
		char *key = token(&cur);
		if (!key || key[0] == '#')
			continue;
		if (!strcmp(key, "v") || !strcmp(key, "vn") || !strcmp(key, "vt")) {
			float c[3] = { 0, 0, 0 };
			const bool isUv = key[1] == 't';
			if (!number(&cur, &c[0]) || !number(&cur, &c[1]) || (!isUv && !number(&cur, &c[2]))) {
				fail(err, "OBJ ligne %d : nombre invalide", lineNo);
				goto done;
			}
			if (key[1] == '\0') {
				if ((unsigned)nPos >= F3DS_OBJ_MAX_POS) {
					fail(err, "OBJ : trop de sommets (max %u)", F3DS_OBJ_MAX_POS);
					goto done;
				}
				memcpy(pos[nPos++].p, c, sizeof(c));
			} else if (isUv) {
				if ((unsigned)nUv >= F3DS_OBJ_MAX_POS) {
					fail(err, "OBJ : trop de UV");
					goto done;
				}
				uvs[nUv].u = c[0];
				uvs[nUv++].v = c[1];
			} else {
				if ((unsigned)nNrm >= F3DS_OBJ_MAX_POS) {
					fail(err, "OBJ : trop de normales");
					goto done;
				}
				const float len = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
				for (int i = 0; i < 3; ++i)
					nrm[nNrm].p[i] = len > 1e-9f ? c[i] / len : (i == 1 ? 1.0f : 0.0f);
				++nNrm;
			}
		} else if (!strcmp(key, "usemtl") || !strcmp(key, "g") || !strcmp(key, "o")) {
			char *name = token(&cur);
			const bool isMat = key[0] == 'u';
			char *dst = isMat ? matName : group;
			snprintf(dst, 32, "%s", name ? name : "");
			if (isMat) {
				curMat = -1;
				for (int i = 0; i < matCount; ++i)
					if (!strcmp(mats[i].name, matName))
						curMat = i;
			}
			int part = objmodel_classify(matName, &curWheel);
			bool gw = false;
			if (part < 0)
				part = objmodel_classify(group, &gw);
			else
				objmodel_classify(group, &gw);
			curWheel = curWheel || gw;
			curPart = part < 0 ? F3DS_OBJ_TRIM : part;
		} else if (!strcmp(key, "f")) {
			P3 corner[POLY_MAX];
			P3 cn[POLY_MAX];
			P2 cuv[POLY_MAX];
			bool hn[POLY_MAX];
			int n = 0;
			for (char *t = token(&cur); t; t = token(&cur)) {
				if (n >= POLY_MAX) {
					fail(err, "OBJ ligne %d : face trop grande", lineNo);
					goto done;
				}
				int v, vt, vn;
				if (!parse_index(t, &v, &vt, &vn, nPos, nUv, nNrm)) {
					fail(err, "OBJ ligne %d : indice invalide", lineNo);
					goto done;
				}
				corner[n] = pos[v];
				cuv[n] = vt >= 0 ? uvs[vt] : (P2){ 0, 0 };
				hn[n] = vn >= 0;
				cn[n] = vn >= 0 ? nrm[vn] : (P3){ { 0, 0, 0 } };
				++n;
			}
			if (n < 3) {
				fail(err, "OBJ ligne %d : face de %d sommets", lineNo, n);
				goto done;
			}
			int split[POLY_MAX][3];
			const int made = triangulate(corner, n, split);
			for (int k = 0; k < made; ++k) {
				const int *s = split[k];
				if (tri_area2(&corner[s[0]], &corner[s[1]], &corner[s[2]]) < 1e-9f)
					continue;
				if (curWheel) {
					++dropped;
					continue;
				}
				if (nTris >= F3DS_OBJ_MAX_TRIS) {
					fail(err, "trop de triangles (max %u)", F3DS_OBJ_MAX_TRIS);
					goto done;
				}
				Tri *t = &tris[nTris++];
				memset(t, 0, sizeof(*t));
				t->part = (uint8_t)curPart;
				colour_of(curPart, curMat >= 0 ? &mats[curMat] : NULL, t->col);
				for (int c = 0; c < 3; ++c) {
					rotate_axes(cfg, corner[s[c]].p, t->p[c]);
					t->uv[c][0] = cuv[s[c]].u;
					t->uv[c][1] = cuv[s[c]].v;
					t->hasN[c] = hn[s[c]];
					if (hn[s[c]])
						rotate_axes(cfg, cn[s[c]].p, t->n[c]);
				}
			}
		}
	}
	if (nTris == 0) {
		fail(err, dropped ? "seulement des roues dans l'OBJ" : "aucune face dans l'OBJ");
		goto done;
	}

	/* Bounds of the rotated model, then scale and origin. */
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	for (uint32_t i = 0; i < nTris; ++i)
		for (int c = 0; c < 3; ++c)
			for (int a = 0; a < 3; ++a) {
				lo[a] = fminf(lo[a], tris[i].p[c][a]);
				hi[a] = fmaxf(hi[a], tris[i].p[c][a]);
			}
	float scale = cfg->scale;
	if (cfg->length > 0.0f) {
		if (hi[2] - lo[2] < 1e-6f) {
			fail(err, "longueur du modele nulle");
			goto done;
		}
		scale = cfg->length / (hi[2] - lo[2]);
	}
	float shift[3];
	if (cfg->hasOrigin) {
		float o[3];
		rotate_axes(cfg, cfg->origin, o);
		for (int a = 0; a < 3; ++a)
			shift[a] = -o[a] * scale;
	} else {
		shift[0] = -0.5f * (lo[0] + hi[0]) * scale;
		shift[1] = -lo[1] * scale + cfg->clearance;
		shift[2] = -0.5f * (lo[2] + hi[2]) * scale;
	}
	float size[3];
	for (int a = 0; a < 3; ++a)
		size[a] = (hi[a] - lo[a]) * scale;
	if (size[2] < 1.0f || size[2] > 12.0f || size[0] < 0.5f || size[0] > 4.0f || size[1] < 0.4f || size[1] > 3.5f) {
		fail(err, "taille %.1fx%.1fx%.1f m hors limites", size[0], size[1], size[2]);
		goto done;
	}
	float vol = 0.0f;
	for (uint32_t i = 0; i < nTris; ++i) {
		Tri *t = &tris[i];
		for (int c = 0; c < 3; ++c)
			for (int a = 0; a < 3; ++a)
				t->p[c][a] = t->p[c][a] * scale + shift[a];
		const FVec3 p0 = fvec3(t->p[0][0], t->p[0][1] - 0.5f, t->p[0][2]);
		const FVec3 p1 = fvec3(t->p[1][0], t->p[1][1] - 0.5f, t->p[1][2]);
		const FVec3 p2 = fvec3(t->p[2][0], t->p[2][1] - 0.5f, t->p[2][2]);
		vol += fvec3_dot(p0, fvec3_cross(p1, p2));
	}
	const bool flip = vol < 0.0f; /* triangles wound inwards */
	for (uint32_t i = 0; i < nTris; ++i) {
		Tri *t = &tris[i];
		if (flip) {
			float tmp[3];
			memcpy(tmp, t->p[1], sizeof(tmp)); memcpy(t->p[1], t->p[2], sizeof(tmp)); memcpy(t->p[2], tmp, sizeof(tmp));
			memcpy(tmp, t->n[1], sizeof(tmp)); memcpy(t->n[1], t->n[2], sizeof(tmp)); memcpy(t->n[2], tmp, sizeof(tmp));
			const bool b = t->hasN[1];
			t->hasN[1] = t->hasN[2];
			t->hasN[2] = b;
			float uv[2] = { t->uv[1][0], t->uv[1][1] };
			memcpy(t->uv[1], t->uv[2], sizeof(uv)); memcpy(t->uv[2], uv, sizeof(uv));
		}
		const FVec3 e1 = fvec3(t->p[1][0] - t->p[0][0], t->p[1][1] - t->p[0][1], t->p[1][2] - t->p[0][2]);
		const FVec3 e2 = fvec3(t->p[2][0] - t->p[0][0], t->p[2][1] - t->p[0][1], t->p[2][2] - t->p[0][2]);
		const FVec3 fn = fvec3_normalize(fvec3_cross(e1, e2));
		t->fn[0] = fn.x; t->fn[1] = fn.y; t->fn[2] = fn.z;
		for (int c = 0; c < 3; ++c)
			if (!t->hasN[c]) {
				t->n[c][0] = fn.x; t->n[c][1] = fn.y; t->n[c][2] = fn.z;
			}
	}
	smooth_flat(tris, nTris);

	out->verts = malloc((size_t)nTris * 3u * sizeof(F3DSVertex));
	if (!out->verts) {
		fail(err, "memoire insuffisante");
		goto done;
	}
	F3DSBuilder b;
	mb_init(&b, out->verts, nTris * 3u);
	for (int part = 0; part < F3DS_OBJ_PARTS; ++part) {
		const uint32_t start = b.count;
		for (uint32_t i = 0; i < nTris; ++i) {
			const Tri *t = &tris[i];
			if (t->part != part)
				continue;
			for (int c = 0; c < 3; ++c)
				mb_vertex(&b, fvec3(t->p[c][0], t->p[c][1], t->p[c][2]),
					fvec3(t->n[c][0], t->n[c][1], t->n[c][2]), t->uv[c][0], t->uv[c][1],
					RGBF(t->col[0], t->col[1], t->col[2]));
		}
		out->part[part] = mb_since(&b, start);
	}
	out->count = b.count;
	out->tris = nTris;
	out->dropped = dropped;
	for (int a = 0; a < 3; ++a) {
		out->lo[a] = lo[a] * scale + shift[a];
		out->hi[a] = hi[a] * scale + shift[a];
	}
	out->cfg.scale = scale;
	ok = true;
done:
	free(mats);
	free(pos);
	free(nrm);
	free(uvs);
	free(tris);
	if (!ok)
		objmodel_free(out);
	return ok;
}

/* ---- cache ------------------------------------------------------------- */

#define CACHE_MAGIC 0x434F3346u /* "F3OC" */
#define CACHE_VERSION 1u

typedef struct {
	uint32_t magic, version, converter, stamp, count, tris, dropped, crc;
	F3DSRange part[F3DS_OBJ_PARTS];
	float lo[3], hi[3];
	F3DSObjConfig cfg;
} CacheHeader;

uint32_t objmodel_stamp(const void *obj, size_t objLen, const void *mtl, size_t mtlLen,
	const void *cfg, size_t cfgLen)
{
	const uint32_t a = save_crc32(obj, objLen), b = mtlLen ? save_crc32(mtl, mtlLen) : 0u,
		c = cfgLen ? save_crc32(cfg, cfgLen) : 0u;
	uint32_t h = a * 16777619u ^ b;
	h = h * 16777619u ^ c;
	h = h * 16777619u ^ (uint32_t)objLen;
	return h * 16777619u ^ F3DS_OBJ_CONVERTER;
}

bool objmodel_cache_write(const char *path, uint32_t stamp, const F3DSObjModel *m)
{
	CacheHeader h;
	memset(&h, 0, sizeof(h));
	h.magic = CACHE_MAGIC;
	h.version = CACHE_VERSION;
	h.converter = F3DS_OBJ_CONVERTER;
	h.stamp = stamp;
	h.count = m->count;
	h.tris = m->tris;
	h.dropped = m->dropped;
	h.crc = save_crc32(m->verts, (size_t)m->count * sizeof(F3DSVertex));
	memcpy(h.part, m->part, sizeof(h.part));
	memcpy(h.lo, m->lo, sizeof(h.lo));
	memcpy(h.hi, m->hi, sizeof(h.hi));
	h.cfg = m->cfg;
	char tmp[256];
	if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
		return false;
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return false;
	const bool ok = fwrite(&h, sizeof(h), 1, f) == 1 &&
		fwrite(m->verts, sizeof(F3DSVertex), m->count, f) == m->count;
	const bool closed = fclose(f) == 0;
	if (!ok || !closed || rename(tmp, path) != 0) {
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
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == CACHE_MAGIC && h.version == CACHE_VERSION &&
		h.converter == F3DS_OBJ_CONVERTER && h.stamp == stamp && h.count > 0 && h.count <= F3DS_OBJ_MAX_VERTS &&
		h.count % 3u == 0 && h.tris * 3u == h.count;
	uint32_t next = 0;
	for (int i = 0; ok && i < F3DS_OBJ_PARTS; ++i) {
		ok = h.part[i].start == next && h.part[i].count % 3u == 0;
		next += h.part[i].count;
	}
	ok = ok && next == h.count;
	if (ok) {
		out->verts = malloc((size_t)h.count * sizeof(F3DSVertex));
		ok = out->verts && fread(out->verts, sizeof(F3DSVertex), h.count, f) == h.count &&
			save_crc32(out->verts, (size_t)h.count * sizeof(F3DSVertex)) == h.crc;
	}
	fclose(f);
	if (!ok) {
		objmodel_free(out);
		return false;
	}
	out->cfg = h.cfg;
	out->count = h.count;
	out->tris = h.tris;
	out->dropped = h.dropped;
	memcpy(out->part, h.part, sizeof(out->part));
	memcpy(out->lo, h.lo, sizeof(out->lo));
	memcpy(out->hi, h.hi, sizeof(out->hi));
	return true;
}
