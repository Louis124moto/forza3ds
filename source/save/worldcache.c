#include "worldcache.h"
#include "save_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CACHE_MAGIC 0x43573346u /* "F3WC" */
#define CACHE_FORMAT 1u

typedef struct {
	uint32_t magic, format;
	uint32_t seed, detail, version, km;
	uint32_t structSize;
	uint32_t sampleCount, buildingCount, junctionCount, itemCount;
	uint32_t worldSum;    /* world_checksum of the structure */
	uint32_t bodyCrc;     /* of everything after this header */
	uint32_t headerCrc;   /* of the fields above */
} CacheHeader;

typedef struct {
	FILE *f;
	uint32_t crc;
	bool ok;
} Stream;

static uint32_t crc_update(uint32_t crc, const void *data, size_t n)
{
	/* save_crc32 has no running form: chain it through the previous value. */
	uint32_t pair[2] = { crc, save_crc32(data, n) };
	return save_crc32(pair, sizeof(pair));
}

static void put(Stream *s, const void *data, size_t n)
{
	if (!s->ok || n == 0)
		return;
	if (fwrite(data, 1, n, s->f) != n)
		s->ok = false;
	s->crc = crc_update(s->crc, data, n);
}

static void get(Stream *s, void *data, size_t n)
{
	if (!s->ok || n == 0)
		return;
	if (fread(data, 1, n, s->f) != n)
		s->ok = false;
	else
		s->crc = crc_update(s->crc, data, n);
}

static uint32_t header_crc(const CacheHeader *h)
{
	return save_crc32(h, offsetof(CacheHeader, headerCrc));
}

static void xfer(Stream *s, bool writing, void *data, size_t n)
{
	if (writing)
		put(s, data, n);
	else
		get(s, data, n);
}

/* The struct is stored whole with its pointers cleared; the arrays follow. */
static void body(Stream *s, F3DSWorld *copy, F3DSWorld *w, bool writing)
{
	const size_t nh = (size_t)copy->n * copy->n, nb = (size_t)copy->bn * copy->bn;
	xfer(s, writing, w->height, sizeof(int16_t) * nh);
	xfer(s, writing, w->biome, nb);
	xfer(s, writing, w->water, sizeof(int16_t) * nb);
	xfer(s, writing, w->samples, sizeof(F3DSRoadSample) * (size_t)copy->sampleCount);
	xfer(s, writing, w->junctions, sizeof(F3DSJunction) * (size_t)copy->junctionCount);
	xfer(s, writing, w->cellStart, sizeof(uint32_t) * ((size_t)copy->roadCells * copy->roadCells + 1));
	xfer(s, writing, w->cellItems, sizeof(uint16_t) * (size_t)copy->itemCount);
	xfer(s, writing, w->buildings, sizeof(F3DSBuilding) * (size_t)copy->buildingCount);
}

static void clear_pointers(F3DSWorld *w)
{
	w->height = NULL;
	w->biome = NULL;
	w->water = NULL;
	w->samples = NULL;
	w->junctions = NULL;
	w->cellStart = NULL;
	w->cellItems = NULL;
	w->buildings = NULL;
}

bool world_cache_save(const F3DSWorld *w, const char *path)
{
	if (!w->height || !w->biome || !w->water || !w->samples || !w->cellStart)
		return false;
	char tmp[300];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return false;
	CacheHeader h;
	memset(&h, 0, sizeof(h));
	h.magic = CACHE_MAGIC;
	h.format = CACHE_FORMAT;
	h.seed = w->seed;
	h.detail = w->detail;
	h.version = w->version;
	h.km = (uint32_t)w->km;
	h.structSize = (uint32_t)sizeof(F3DSWorld);
	h.sampleCount = (uint32_t)w->sampleCount;
	h.buildingCount = (uint32_t)w->buildingCount;
	h.junctionCount = (uint32_t)w->junctionCount;
	h.itemCount = w->itemCount;
	h.worldSum = world_checksum(w);
	/* The checksum of the body is known only afterwards: a placeholder first. */
	h.headerCrc = header_crc(&h);
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1;
	Stream s = { f, 0, ok };
	F3DSWorld *copy = malloc(sizeof(*copy));
	if (!copy) {
		fclose(f);
		remove(tmp);
		return false;
	}
	memcpy(copy, w, sizeof(*copy));
	clear_pointers(copy);
	put(&s, copy, sizeof(*copy));
	body(&s, copy, (F3DSWorld *)w, true);
	free(copy);
	h.bodyCrc = s.crc;
	h.headerCrc = header_crc(&h);
	ok = s.ok && fseek(f, 0, SEEK_SET) == 0 && fwrite(&h, sizeof(h), 1, f) == 1;
	ok = (fclose(f) == 0) && ok;
	if (ok) {
		remove(path);
		ok = rename(tmp, path) == 0;
	}
	if (!ok)
		remove(tmp);
	return ok;
}

bool world_cache_load(F3DSWorld *w, uint32_t seed, uint32_t detail, int km, const char *path)
{
	memset(w, 0, sizeof(*w));
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	CacheHeader h;
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == CACHE_MAGIC && h.format == CACHE_FORMAT &&
		h.headerCrc == header_crc(&h) && h.seed == seed && h.detail == detail &&
		h.version == WORLD_GEN_VERSION && h.km == (uint32_t)km && h.structSize == sizeof(F3DSWorld);
	F3DSWorld *copy = ok ? malloc(sizeof(*copy)) : NULL;
	if (!copy) {
		fclose(f);
		return false;
	}
	Stream s = { f, 0, true };
	get(&s, copy, sizeof(*copy));
	/* What the file says about sizes must agree with the header and the
	 * limits before anything is allocated from it. */
	F3DSWorld dims;
	memset(&dims, 0, sizeof(dims));
	world_set_size(&dims, km);
	ok = s.ok && copy->seed == seed && copy->detail == detail && copy->version == WORLD_GEN_VERSION &&
		copy->km == dims.km && copy->n == dims.n && copy->bn == dims.bn && copy->roadCells == dims.roadCells &&
		copy->sampleCount == (int)h.sampleCount && copy->buildingCount == (int)h.buildingCount &&
		copy->junctionCount == (int)h.junctionCount && copy->itemCount == h.itemCount &&
		copy->sampleCount > 2 && copy->sampleCount <= dims.sampleMax &&
		copy->buildingCount >= 0 && copy->buildingCount <= dims.buildingMax &&
		copy->junctionCount >= 0 && copy->junctionCount <= 65535 &&
		copy->roadCount >= 0 && copy->roadCount <= WORLD_ROAD_MAX &&
		copy->siteCount > 0 && copy->siteCount <= WORLD_SITE_MAX &&
		copy->fallCount >= 0 && copy->fallCount <= WORLD_FALL_MAX &&
		copy->rampCount >= 0 && copy->rampCount <= WORLD_RAMP_MAX &&
		copy->tunnelCount >= 0 && copy->tunnelCount <= WORLD_TUNNEL_MAX &&
		copy->itemCount <= 4000000u;
	if (!ok) {
		free(copy);
		fclose(f);
		return false;
	}
	const size_t nh = (size_t)copy->n * copy->n, nb = (size_t)copy->bn * copy->bn;
	const size_t cells = (size_t)copy->roadCells * copy->roadCells + 1;
	*w = *copy;
	clear_pointers(w);
	/* Sized like the island that was made: samples and buildings exactly. */
	w->sampleMax = copy->sampleCount;
	w->buildingMax = copy->buildingCount > 0 ? copy->buildingCount : 1;
	w->height = malloc(sizeof(int16_t) * nh);
	w->biome = malloc(nb);
	w->water = malloc(sizeof(int16_t) * nb);
	w->samples = malloc(sizeof(F3DSRoadSample) * (size_t)w->sampleMax);
	w->junctions = malloc(sizeof(F3DSJunction) * (size_t)(copy->junctionCount > 0 ? copy->junctionCount : 1));
	w->cellStart = malloc(sizeof(uint32_t) * cells);
	w->cellItems = malloc(sizeof(uint16_t) * (size_t)(copy->itemCount > 0 ? copy->itemCount : 1));
	w->buildings = malloc(sizeof(F3DSBuilding) * (size_t)w->buildingMax);
	ok = w->height && w->biome && w->water && w->samples && w->junctions && w->cellStart &&
		w->cellItems && w->buildings;
	if (ok) {
		body(&s, copy, w, false);
		ok = s.ok && s.crc == h.bodyCrc && fgetc(f) == EOF && world_checksum(w) == h.worldSum;
	}
	free(copy);
	fclose(f);
	if (!ok)
		world_free(w);
	return ok;
}
