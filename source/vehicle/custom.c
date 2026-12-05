#include "custom.h"
#include "save_io.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void cpy(char *d, size_t n, const char *s)
{
	const size_t l = strnlen(s, n - 1);
	memcpy(d, s, l);
	d[l] = 0;
}

#define CUSTOM_MAGIC 0x53433346u /* "F3CS" */
#define CUSTOM_VERSION 1u

/* Whole file as NUL terminated text; NULL when missing, too large or short of
 * memory (tooBig tells the last two apart from absence). */
static char *read_text(const char *path, size_t limit, size_t *len, bool *tooBig)
{
	if (tooBig)
		*tooBig = false;
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size < 0 || (size_t)size > limit) {
		fclose(f);
		if (tooBig)
			*tooBig = true;
		return NULL;
	}
	char *text = malloc((size_t)size + 1);
	if (!text) {
		fclose(f);
		if (tooBig)
			*tooBig = true;
		return NULL;
	}
	const size_t got = fread(text, 1, (size_t)size, f);
	fclose(f);
	if (got != (size_t)size) {
		free(text);
		return NULL;
	}
	text[size] = 0;
	if (len)
		*len = (size_t)size;
	return text;
}

static bool safe_dir(const char *dir)
{
	if (!*dir || strlen(dir) >= F3DS_CUSTOM_DIR || dir[0] == '.')
		return false;
	for (const char *p = dir; *p; ++p)
		if ((unsigned char)*p < 32 || (unsigned char)*p > 126 || *p == '/' || *p == '\\' || *p == ':')
			return false;
	return true;
}

static int by_name(const void *a, const void *b)
{
	return strcmp(((const F3DSCustomEntry *)a)->dir, ((const F3DSCustomEntry *)b)->dir);
}

int custom_scan(const char *root, F3DSCustomEntry *list, int max)
{
	DIR *d = opendir(root);
	if (!d)
		return 0;
	int n = 0;
	struct dirent *e;
	while (n < max && (e = readdir(d)) != NULL) {
		if (!safe_dir(e->d_name))
			continue;
		char path[320];
		if (snprintf(path, sizeof(path), "%s/%s/model.obj", root, e->d_name) >= (int)sizeof(path))
			continue;
		FILE *f = fopen(path, "rb");
		if (!f)
			continue;
		fclose(f);
		F3DSCustomEntry *c = &list[n++];
		memset(c, 0, sizeof(*c));
		cpy(c->dir, sizeof(c->dir), e->d_name);
		cpy(c->name, sizeof(c->name), e->d_name);
		c->ok = true;
		snprintf(path, sizeof(path), "%s/%s/vehicle.cfg", root, e->d_name);
		char *cfgText = read_text(path, 8192, NULL, NULL);
		if (cfgText) {
			F3DSObjConfig cfg;
			objcfg_defaults(&cfg);
			if (!objcfg_parse(cfgText, &cfg, c->err))
				c->ok = false;
			else if (cfg.name[0])
				cpy(c->name, sizeof(c->name), cfg.name);
			free(cfgText);
		}
	}
	closedir(d);
	qsort(list, (size_t)n, sizeof(*list), by_name);
	return n;
}

bool custom_load(const char *root, const char *cacheDir, const char *dir, F3DSObjModel *out,
	char err[F3DS_OBJ_ERR])
{
	memset(out, 0, sizeof(*out));
	if (!safe_dir(dir)) {
		snprintf(err, F3DS_OBJ_ERR, "nom de dossier invalide");
		return false;
	}
	char path[320];
	size_t objLen = 0, mtlLen = 0, cfgLen = 0;
	bool big;
	snprintf(path, sizeof(path), "%s/%s/model.obj", root, dir);
	char *obj = read_text(path, F3DS_OBJ_MAX_FILE, &objLen, &big);
	if (!obj) {
		snprintf(err, F3DS_OBJ_ERR, big ? "model.obj trop gros (max 2 Mo)" : "model.obj introuvable");
		return false;
	}
	snprintf(path, sizeof(path), "%s/%s/model.mtl", root, dir);
	char *mtl = read_text(path, F3DS_OBJ_MAX_FILE, &mtlLen, NULL);
	snprintf(path, sizeof(path), "%s/%s/vehicle.cfg", root, dir);
	char *cfgText = read_text(path, 8192, &cfgLen, NULL);
	bool ok = false;
	F3DSObjConfig cfg;
	objcfg_defaults(&cfg);
	if (cfgText && !objcfg_parse(cfgText, &cfg, err))
		goto done;
	if (!cfg.id[0])
		cpy(cfg.id, sizeof(cfg.id), dir);
	if (!cfg.name[0])
		cpy(cfg.name, sizeof(cfg.name), dir);

	const uint32_t stamp = objmodel_stamp(obj, objLen, mtl, mtlLen, cfgText, cfgLen);
	char cache[320];
	snprintf(cache, sizeof(cache), "%s/%s.f3om", cacheDir, dir);
	if (objmodel_cache_read(cache, stamp, out)) {
		out->cfg = cfg;
		ok = true;
		goto done;
	}
	if (!objmodel_build(obj, mtl, &cfg, out, err))
		goto done;
	if (mkdir(cacheDir, 0777) != 0 && errno != EEXIST) {
		/* No cache: the model still loads, only slower next time. */
	} else {
		objmodel_cache_write(cache, stamp, out);
	}
	ok = true;
done:
	free(obj);
	free(mtl);
	free(cfgText);
	return ok;
}

void custom_default_tune(int car, const F3DSObjModel *m, F3DSWheelTune *t)
{
	F3DSWheelTune base;
	catalog_default_wheels(car, &base);
	const F3DSCarVisual *stock = catalog_visual(car);
	const bool wasCustom = catalog_is_custom(car);
	float lengthRatio = 1.0f;
	if (!wasCustom && stock->halfLength > 0.5f)
		lengthRatio = fmaxf(fabsf(m->hi[2]), fabsf(m->lo[2])) / stock->halfLength;
	const float hx = fmaxf(fabsf(m->lo[0]), fabsf(m->hi[0]));
	*t = base;
	t->radius = m->cfg.wheelRadius > 0.0f ? m->cfg.wheelRadius : base.radius;
	t->halfWidth = m->cfg.wheelHalfWidth > 0.0f ? m->cfg.wheelHalfWidth : base.halfWidth;
	for (int a = 0; a < 2; ++a) {
		t->x[a] = clampf(0.96f * hx - t->halfWidth, 0.3f, 2.0f);
		t->z[a] = clampf(base.z[a] * lengthRatio, -4.0f, 4.0f);
	}
	if (m->cfg.hasWheels) {
		t->x[0] = m->cfg.wheelFront[0];
		t->z[0] = m->cfg.wheelFront[1];
		t->x[1] = m->cfg.wheelRear[0];
		t->z[1] = m->cfg.wheelRear[1];
	}
}

bool custom_tune_valid(const F3DSWheelTune *t)
{
	for (int a = 0; a < 2; ++a)
		if (!(t->x[a] >= 0.2f && t->x[a] <= 2.5f && fabsf(t->z[a]) <= 5.0f))
			return false;
	return t->z[0] > t->z[1] && t->radius >= 0.15f && t->radius <= 0.8f && t->halfWidth >= 0.03f &&
		t->halfWidth <= 0.35f;
}

void custom_activate(int car, const F3DSObjModel *m, const F3DSWheelTune *tune)
{
	/* Dimensions come from the body on top of the *stock* car. */
	const bool was = catalog_is_custom(car);
	if (was)
		catalog_clear_custom(car);
	F3DSWheelTune t;
	if (tune)
		t = *tune;
	else
		custom_default_tune(car, m, &t);
	F3DSCarVisual vis;
	catalog_custom_visual(car, m->lo, m->hi, m->cfg.hasBox ? m->cfg.box : NULL, &vis);
	catalog_set_custom(car, &vis, &t);
}

void custom_set_defaults(F3DSCustomSet *s)
{
	memset(s, 0, sizeof(*s));
}

static bool valid_set(const void *p)
{
	const F3DSCustomSet *s = p;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		const F3DSCustomSlot *c = &s->slot[i];
		if (c->active != 0 && c->active != 1)
			return false;
		if (!c->active)
			continue;
		if (memchr(c->dir, 0, sizeof(c->dir)) == NULL || !safe_dir(c->dir) || !custom_tune_valid(&c->tune))
			return false;
	}
	return true;
}

bool custom_set_load(F3DSCustomSet *s, const char *path)
{
	static F3DSCustomSet tmp;
	if (!save_read(path, CUSTOM_MAGIC, CUSTOM_VERSION, &tmp, sizeof(tmp), valid_set))
		return false;
	*s = tmp;
	return true;
}

bool custom_set_save(const F3DSCustomSet *s, const char *path)
{
	return save_write(path, CUSTOM_MAGIC, CUSTOM_VERSION, s, sizeof(*s), valid_set);
}
