#include "test.h"
#include "worldcache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long file_size(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fclose(f);
	return n;
}

static void flip(const char *path, long at)
{
	FILE *f = fopen(path, "r+b");
	CHECK(f != NULL);
	if (!f)
		return;
	fseek(f, at, SEEK_SET);
	int c = fgetc(f);
	fseek(f, at, SEEK_SET);
	fputc(c ^ 0x5A, f);
	fclose(f);
}

void test_worldcache(const char *dir)
{
	char path[300], copy[300];
	snprintf(path, sizeof(path), "%s/island_cache.bin", dir);
	snprintf(copy, sizeof(copy), "%s/island_copy.bin", dir);
	static F3DSWorld made, read;
	CHECK(world_generate(&made, 777u, 777u, 2, NULL, NULL));
	const uint32_t sum = world_checksum(&made);
	CHECK(world_cache_save(&made, path));
	CHECK(file_size(path) > 100000);

	/* The same island comes back, and the file is complete. */
	CHECK(world_cache_load(&read, 777u, 777u, 2, path));
	CHECK(world_checksum(&read) == sum);
	CHECK(read.seed == 777u && read.km == 2 && read.sampleCount == made.sampleCount &&
		read.buildingCount == made.buildingCount && read.siteCount == made.siteCount &&
		read.roadCount == made.roadCount && read.itemCount == made.itemCount);
	CHECK(!memcmp(read.sectorBuildings, made.sectorBuildings, sizeof(read.sectorBuildings)));
	CHECK(!memcmp(read.sectorJunctions, made.sectorJunctions, sizeof(read.sectorJunctions)));
	CHECK(!memcmp(read.cellStart, made.cellStart, sizeof(uint32_t) * ((size_t)made.roadCells * made.roadCells + 1)));
	CHECK(!memcmp(read.cellItems, made.cellItems, sizeof(uint16_t) * made.itemCount));
	/* Queries give the same answers. */
	for (int i = 0; i < 200; ++i) {
		const float x = (float)(i * 37 % 1800) - 900.0f, z = (float)(i * 91 % 1800) - 900.0f;
		CHECK(world_height(&read, x, z) == world_height(&made, x, z));
		CHECK(world_biome(&read, x, z) == world_biome(&made, x, z));
		CHECK(world_water_level(&read, x, z) == world_water_level(&made, x, z));
	}
	CHECK(world_memory(&read) > 0);
	world_free(&read);

	/* Another seed, size, detail or a missing file is refused, the world empty. */
	CHECK(!world_cache_load(&read, 778u, 778u, 2, path) && !read.height);
	CHECK(!world_cache_load(&read, 777u, 777u, 3, path) && !read.height);
	CHECK(!world_cache_load(&read, 777u, 1u, 2, path) && !read.height);
	char none[300];
	snprintf(none, sizeof(none), "%s/none.bin", dir);
	CHECK(!world_cache_load(&read, 777u, 777u, 2, none));

	/* Damage anywhere is caught: header, structure, arrays, the very end. */
	const long size = file_size(path);
	const long spots[] = { 3, 40, 200, 4000, size / 3, size / 2, size - 2 };
	for (size_t i = 0; i < sizeof(spots) / sizeof(spots[0]); ++i) {
		char cmd[1000];
		snprintf(cmd, sizeof(cmd), "cp '%s' '%s'", path, copy);
		CHECK(system(cmd) == 0);
		flip(copy, spots[i]);
		CHECKF(!world_cache_load(&read, 777u, 777u, 2, copy) && !read.height, "flip at %ld", spots[i]);
	}
	/* A truncated file too. */
	{
		char cmd[1000];
		snprintf(cmd, sizeof(cmd), "head -c %ld '%s' > '%s'", size - 100, path, copy);
		CHECK(system(cmd) == 0);
		CHECK(!world_cache_load(&read, 777u, 777u, 2, copy));
		snprintf(cmd, sizeof(cmd), "cp '%s' '%s' && echo x >> '%s'", path, copy, copy);
		CHECK(system(cmd) == 0);
		CHECK(!world_cache_load(&read, 777u, 777u, 2, copy));
	}
	/* Nothing was left behind by the write. */
	char tmp[310];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	CHECK(file_size(tmp) < 0);
	world_free(&made);
}
