#include "trees.h"

#include <math.h>
#include <string.h>

typedef struct {
	char magic[4];
	uint32_t version, width, height, kinds, vertices;
} Header;

bool trees_parse(F3DSTreeLib *lib, const void *data, size_t size)
{
	const uint8_t *bytes = data;
	Header h;
	if (!data || ((uintptr_t)data & 3u) || size < sizeof(h) + F3DS_TREE_KINDS * 16u)
		return false;
	memcpy(&h, bytes, sizeof(h));
	if (memcmp(h.magic, "F3TR", 4) || h.version != 1u || h.width != F3DS_TREE_ATLAS_W ||
	    h.height != F3DS_TREE_ATLAS_H || h.kinds != F3DS_TREE_KINDS || h.vertices > 100000u)
		return false;
	const size_t table = sizeof(h), verts = table + F3DS_TREE_KINDS * 16u;
	const size_t atlas = verts + (size_t)h.vertices * sizeof(F3DSVertex);
	if (size != atlas + (size_t)F3DS_TREE_ATLAS_W * F3DS_TREE_ATLAS_H * 4u)
		return false;
	for (int k = 0; k < F3DS_TREE_KINDS; ++k)
		for (int level = 0; level < 2; ++level) {
			F3DSRange r;
			memcpy(&r, bytes + table + (size_t)(k * 2 + level) * sizeof(r), sizeof(r));
			if (r.start > h.vertices || r.count > h.vertices - r.start || !r.count || r.count % 3u)
				return false;
			lib->model[k][level] = r;
		}
	lib->vertices = (const F3DSVertex *)(const void *)(bytes + verts);
	lib->count = h.vertices;
	lib->atlas = bytes + atlas;
	return true;
}

static int16_t milli(float metres)
{
	return (int16_t)clampf(metres * 1000.0f + 0.5f, 1.0f, 32767.0f);
}

static uint8_t tint_byte(float v)
{
	return (uint8_t)clampf(v * F3DS_TREE_TINT_ONE + 0.5f, 0.0f, 255.0f);
}

F3DSVertex trees_record(float x, float y, float z, float width, float height, float yaw, int kind,
	float r, float g, float b)
{
	float turn = yaw / (2.0f * F3DS_PI);
	turn -= floorf(turn);
	return (F3DSVertex){ .x = x, .y = y, .z = z, .u = milli(width), .v = milli(height),
		.nx = (int8_t)((int)(turn * 256.0f) - 128), .ny = (int8_t)kind, .nz = 0, .nw = 0,
		.r = tint_byte(r), .g = tint_byte(g), .b = tint_byte(b), .a = 255 };
}

void trees_unpack(const F3DSVertex *record, float *width, float *height, float *yaw, int *kind, float tint[3])
{
	*width = record->u * 0.001f;
	*height = record->v * 0.001f;
	*yaw = (float)(record->nx + 128) / 256.0f * 2.0f * F3DS_PI;
	*kind = record->ny >= 0 && record->ny < F3DS_TREE_KINDS ? record->ny : 0;
	tint[0] = record->r / F3DS_TREE_TINT_ONE;
	tint[1] = record->g / F3DS_TREE_TINT_ONE;
	tint[2] = record->b / F3DS_TREE_TINT_ONE;
}

float trees_dissolve(float shown)
{
	/* The leaves have alphas from 150 to 255 and are kept above 112: times
	 * 0.44 none passes, times 0.75 all of them do. */
	return shown >= 1.0f ? 1.0f : 0.45f + 0.30f * clampf(shown, 0.0f, 1.0f);
}

void trees_picture(F3DSVertex out[6], float x, float y, float z, float width, float height, int kind,
	float rx, float rz, float nx, float ny, float nz, const float tint[3], float shown)
{
	/* The pictures: five across the right half of the atlas, two rows of 102 x 256. */
	const float u0 = (512.0f + (float)(kind % 5) * 102.0f + 1.0f) / F3DS_TREE_ATLAS_W;
	const float u1 = (512.0f + (float)(kind % 5) * 102.0f + 101.0f) / F3DS_TREE_ATLAS_W;
	const float v0 = ((float)(kind / 5) * 256.0f + 0.5f) / F3DS_TREE_ATLAS_H;
	const float v1 = ((float)(kind / 5) * 256.0f + 255.0f) / F3DS_TREE_ATLAS_H;
	/* The picture was taken 1.1 widths wide and 1.02 heights tall. */
	const float dx = rx * width * 0.55f, dz = rz * width * 0.55f, top = y + height * 1.02f;
	const uint8_t r = (uint8_t)clampf(tint[0] * 255.0f, 0.0f, 255.0f);
	const uint8_t g = (uint8_t)clampf(tint[1] * 255.0f, 0.0f, 255.0f);
	const uint8_t b = (uint8_t)clampf(tint[2] * 255.0f, 0.0f, 255.0f);
	const F3DSVertex base = { .nx = (int8_t)(nx * 127.0f), .ny = (int8_t)(ny * 127.0f), .nz = (int8_t)(nz * 127.0f),
		.nw = (int8_t)(trees_dissolve(shown) * 127.0f), .r = r, .g = g, .b = b, .a = 255 };
	const float corner[4][5] = {
		{ x - dx, y, z - dz, u0, v0 }, { x + dx, y, z + dz, u1, v0 },
		{ x + dx, top, z + dz, u1, v1 }, { x - dx, top, z - dz, u0, v1 } };
	static const int order[6] = { 0, 1, 2, 0, 2, 3 };
	for (int i = 0; i < 6; ++i) {
		const float *c = corner[order[i]];
		out[i] = base;
		out[i].x = c[0];
		out[i].y = c[1];
		out[i].z = c[2];
		out[i].u = (int16_t)(c[3] * F3DS_UV_ONE + 0.5f);
		out[i].v = (int16_t)(c[4] * F3DS_UV_ONE + 0.5f);
	}
}
