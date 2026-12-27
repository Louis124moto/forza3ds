/* Forza3DS - textures painted by the game itself (original, nothing to
 * license) and their conversion to the PICA200 memory layout. Hardware
 * independent. */
#ifndef F3DS_TEXTURES_H
#define F3DS_TEXTURES_H

#include "common.h"

typedef enum {
	F3DS_TEX_WHITE = 0,
	F3DS_TEX_GROUND,    /* grass and soil detail, tinted by the vertex colour */
	F3DS_TEX_ROCK,
	F3DS_TEX_ROAD,      /* 8 columns, see F3DS_ROADTEX_* */
	F3DS_TEX_BUILDING,  /* 8 columns; alpha marks the windows lit at night */
	F3DS_TEX_FOLIAGE,   /* 8 columns by 2 rows, alpha tested */
	F3DS_TEX_WATER,     /* ripples around middle grey */
	F3DS_TEX_ENV,       /* what paint and water reflect */
	F3DS_TEX_SPRITE,    /* left: soft disc, right: sun disc with halo */
	F3DS_TEX_CLOUD,
	F3DS_TEX_FOG,       /* alpha: fog curve by u; colour: cel light bands by v */
	F3DS_TEX_ASPHALT,   /* road close up: RGB tangent space normal of the grain, alpha puddles */
	F3DS_TEX_COUNT
} F3DSTextureId;

/* Columns of the road atlas, in road type order, then the extra ones. */
enum { F3DS_ROADTEX_CONCRETE = 6, F3DS_ROADTEX_STRIPES = 7 };
/* Columns of the building atlas. */
enum {
	F3DS_WALL_APARTMENT = 0, F3DS_WALL_TOWER, F3DS_WALL_HOUSE, F3DS_WALL_SHOP,
	F3DS_WALL_WAREHOUSE, F3DS_WALL_ROOF, F3DS_WALL_PLAIN, F3DS_WALL_PLANKS
};
/* Cells of the foliage atlas, row after row: single plants, then the clumps
 * that stand for a patch of forest in the distance. */
#define F3DS_LEAF_COLUMNS 8
#define F3DS_LEAF_ROWS 2
enum {
	F3DS_LEAF_PINE = 0, F3DS_LEAF_CEDAR, F3DS_LEAF_SAKURA, F3DS_LEAF_MAPLE,
	F3DS_LEAF_BAMBOO, F3DS_LEAF_PALM, F3DS_LEAF_BUSH, F3DS_LEAF_SNOWPINE,
	F3DS_LEAF_OAK, F3DS_LEAF_WOOD_PINE, F3DS_LEAF_WOOD_CEDAR, F3DS_LEAF_WOOD_BROAD,
	F3DS_LEAF_WOOD_MAPLE, F3DS_LEAF_WOOD_BAMBOO, F3DS_LEAF_WOOD_SNOW, F3DS_LEAF_WOOD_SAKURA,
	F3DS_LEAF_CELLS
};

typedef enum {
	F3DS_FMT_RGB565 = 0, F3DS_FMT_RGB5A1, F3DS_FMT_RGBA4, F3DS_FMT_A8, F3DS_FMT_RGBA8
} F3DSTexFormat;

/* How the textures are painted: the cel style uses smooth flat colours, and
 * "ink" adds black outlines to the plants and window frames. */
enum { F3DS_LOOK_CEL = 1, F3DS_LOOK_INK = 2 };

/* Light level of the cel bands, see texture_paint_light. */
#define F3DS_BAND_MID 0.14f
#define F3DS_BAND_LIT 0.50f

/* Photographic detail plates (made by tools/make_photo_plates.py from CC0 photos):
 * the ground as RGB565 little endian at its own size, the rock grain as an 8 bit
 * multiplier (128 = x1). Without them, or in the cel style, the textures are
 * painted by code alone. */
void texture_set_photo(F3DSTextureId id, const uint8_t *data, size_t size);

typedef struct {
	uint16_t width, height;
	uint8_t format;     /* F3DSTexFormat */
	uint8_t levels;     /* mipmap levels, at least 1 */
	uint8_t repeatU, repeatV;
} F3DSTextureInfo;

#define F3DS_TEX_MAX_PIXELS (512 * 512)

const F3DSTextureInfo *texture_info(F3DSTextureId id);
int texture_bytes_per_pixel(int format);
/* Fills width * height pixels, 4 bytes each (r, g, b, a). Row 0 is v = 0. */
void texture_paint(F3DSTextureId id, unsigned look, uint8_t *rgba);
/* The fog texture with the cel light bands for one light: half the colour a
 * lit surface is multiplied by, per light level v (0 shaded, 1 facing). */
void texture_paint_light(const float sun[3], const float ambient[3], uint8_t *rgba);
/* Halves both dimensions. "cutout" keeps alpha tested shapes from thinning. */
void texture_downsample(const uint8_t *src, int width, int height, uint8_t *dst, bool cutout);
/* Writes one level in the tiled GPU layout; returns the number of bytes. */
size_t texture_encode(const uint8_t *rgba, int width, int height, int format, void *out);

#endif
