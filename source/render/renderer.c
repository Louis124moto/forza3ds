/* Forza3DS - Citro3D renderer: textures, materials, draw submission and the
 * worker thread that builds the island sectors. */
#include "renderer.h"
#include "trees.h"
#include "hdstream.h"
#include <citro3d.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "meshes.h"
#include "photo.h"
#include "scene.h"
#include "stream.h"
#include "textures.h"
#include "tex_ground_bin.h"
#include "tex_rockgrain_bin.h"
#include "vshader_shbin.h"

#define DISPLAY_TRANSFER_FLAGS(scale) \
	(GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
	GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
	GX_TRANSFER_SCALING(scale))

/* Long distances draw many sectors. */
#define COMMAND_BUFFER 0x100000
/* Linear memory left free for the sound and the system. */
#define LINEAR_RESERVE (2u << 20)
#define WORKER_STACK (64 * 1024)
#define PRIME_JOBS 64
/* A jump of the camera larger than this rebuilds the surroundings at once. */
#define TELEPORT 180.0f

typedef struct {
	int mvp, tint, sunDir, sunCol, ambCol, upDir, sideDir, eye, uvScale, shadowOff, hemi, refl, fog;
	int reflective, shadowPass, cel, glossy, detail, wind, windy;
} Locations;

static DVLB_s *s_dvlb;
static shaderProgram_s s_program;
static Locations s_loc;
static C3D_RenderTarget *s_target;
static int s_antiAlias; /* the level asked for, F3DS_AA_* */
static int s_level;     /* the level of the target in use */

/* Image effects (speed blur, bloom). The scene is drawn into the screen target as usual, then copied as
 * it is (a colour buffer has the layout of a texture) by the copy engine into a texture in main memory:
 * sampling a texture held in video memory stops the emulator that checks this code, and the library
 * refuses a target in main memory. The copy is drawn back over the target in a few zoomed taps for the
 * blur; for the bloom the bright parts are drawn into three small targets, each from the one before,
 * copied to textures, and added back. */
#define BLOOM_LEVELS 3
/* The tree models and their atlas. */
static F3DSTreeLib s_treeLib;
static F3DSVertex *s_treeVertices;
static C3D_Tex s_treeTex;
static C3D_Tex s_floraTex;
static F3DSVertex *s_floraVertices;
static F3DSFlora s_flora;
static bool s_treesReady;
/* High definition ground and facades: the set shown and the one being read. */
static C3D_Tex s_hdGround[2], s_hdWalls[2];
static F3DSHdStream s_hd;
static int s_hdFront;
static bool s_hdReady, s_hdUse, s_romfs;
static FILE *s_hdFile;
static void hd_update(int wanted);
static C3D_Tex s_capTex;          /* the picture as the target holds it, in a texture of powers of two */
static float s_capFu, s_capFv;   /* the share of the texture the picture covers */
static C3D_RenderTarget *s_brightTarget[BLOOM_LEVELS];
static C3D_Tex s_bloomTex[BLOOM_LEVELS];
static F3DSVertex *s_quad;       /* two triangles over the whole target, linear memory */
static bool s_postReady, s_postFailed;
static bool s_bloomReady, s_bloomFailed;
/* The far distance out of focus: a half size blurred copy of the picture and a copy of the depth. */
#define DOF_W 128
#define DOF_H 256
static C3D_RenderTarget *s_dofTarget;
static C3D_Tex s_dofTex, s_depthTex;
static bool s_dofReady, s_dofFailed;
#define POST_TAPS 4
#define BLOOM_W 64
#define BLOOM_H 128
/* Per-pixel lighting of the cars: one environment for each of paint, glass and rim, with its own
 * glint width and Fresnel curve. Only the specular colour and the Fresnel factor are used; the diffuse
 * light stays in the vertex shader. */
#define SHINE_COUNT 4
#define SHINE_ROAD 3
typedef struct {
	C3D_LightEnv env;
	C3D_Light light;
	C3D_LightLut glint, sheen, fresnel;
	float base, grazing;      /* what the Fresnel table holds */
} Shine;
static Shine s_shine[SHINE_COUNT];
static float s_carShine;       /* 0: off, the glint is per vertex */
static float s_roadDetail;     /* 0: off, the road is the plain texture */
static float s_roadWet;        /* 0 dry to 1 soaked */
static bool s_roadSky;         /* wet asphalt may mirror the sky */
static C3D_Tex s_textures[F3DS_TEX_COUNT];
static int s_textureCount;
static F3DSVertex *s_static, *s_streamVertices, *s_farVertices;
static uint16_t *s_terrain[SECTOR_LODS], *s_farIndices, *s_farScratch;
static F3DSMeshes s_meshes;
static F3DSStream *s_stream;
static F3DSScene s_scene;
static bool s_c3d;
static int s_fpsLimit;
static float s_textureBias = 0.0f;
static uint32_t s_revision;
static uint32_t s_customRevision;
static FVec3 s_lastEye;
/* What the textures are painted for, and the light of the cel bands. */
static unsigned s_look;
static bool s_cel;
static float s_bandLight[6];

static Thread s_thread;
static LightEvent s_start, s_done;
static volatile bool s_quit;
static bool s_busy;
static F3DSJob s_job;

/* --------------------------------------------------------------- stream -- */

/* Builds a job and writes it out of this core's data cache. */
static void run_job(F3DSJob *job)
{
	stream_build(s_stream, job);
	if (job->kind == STREAM_JOB_FAR) {
		svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)job->data, FAR_VERTICES_MAX * sizeof(F3DSVertex));
		if (job->indices == s_farIndices)
			svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)job->indices, FAR_INDICES_MAX * sizeof(uint16_t));
	} else {
		svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)job->data,
			job->mesh.vertices * sizeof(F3DSVertex));
	}
}

static void worker(void *unused)
{
	(void)unused;
	while (true) {
		LightEvent_Wait(&s_start);
		if (s_quit)
			break;
		run_job(&s_job);
		LightEvent_Signal(&s_done);
	}
}

/* The New 3DS has a spare core for applications. Elsewhere the system core
 * lends part of its time, and without it the sectors are built between two
 * frames. */
static void worker_start(bool newModel)
{
	LightEvent_Init(&s_start, RESET_ONESHOT);
	LightEvent_Init(&s_done, RESET_ONESHOT);
	s_quit = s_busy = false;
	s32 priority = 0x30;
	svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
	s_thread = newModel ? threadCreate(worker, NULL, WORKER_STACK, priority + 1, 2, false) : NULL;
	if (!s_thread && R_SUCCEEDED(APT_SetAppCpuTimeLimit(30)))
		s_thread = threadCreate(worker, NULL, WORKER_STACK, priority + 1, 1, false);
}

void renderer_wait_idle(void)
{
	if (s_busy) {
		LightEvent_Wait(&s_done);
		s_busy = false;
	}
	/* The island may be about to change: forget everything built from it. */
	if (s_stream)
		stream_reset(s_stream, NULL);
}

static void worker_stop(void)
{
	if (!s_thread)
		return;
	renderer_wait_idle();
	s_quit = true;
	LightEvent_Signal(&s_start);
	threadJoin(s_thread, U64_MAX);
	threadFree(s_thread);
	s_thread = NULL;
}

/* Builds everything missing around the camera before it is shown. */
static void prime(const F3DSView *v, FVec3 light)
{
	if (s_busy) {
		LightEvent_Wait(&s_done);
		s_busy = false;
		stream_commit(s_stream, &s_job);
	}
	F3DSJob job;
	for (int i = 0; i < PRIME_JOBS &&
	     stream_plan(s_stream, v->eye.x, v->eye.z, v->lodNear, v->lodMid, light, &job); ++i) {
		run_job(&job);
		stream_commit(s_stream, &job);
	}
}

/* Called while the GPU is idle: swaps in finished meshes, starts new work. */
static void update_stream(const F3DSView *v)
{
	if (v->garageScene || !v->world)
		return;
	F3DSDaylight day;
	daylight_compute(v->hour, &day);
	s_stream->season = season_active(&v->season) ? v->season.stage : -1;
	const float jump = hypotf(v->eye.x - s_lastEye.x, v->eye.z - s_lastEye.z);
	s_lastEye = v->eye;
	if (s_stream->world != v->world || s_revision != v->worldRevision) {
		renderer_wait_idle();
		stream_reset(s_stream, v->world);
		s_revision = v->worldRevision;
		prime(v, day.light);
		return;
	}
	if (jump > TELEPORT) {
		prime(v, day.light);
		return;
	}
	if (s_busy) {
		if (!LightEvent_TryWait(&s_done))
			return;
		s_busy = false;
		stream_commit(s_stream, &s_job);
	}
	if (!stream_plan(s_stream, v->eye.x, v->eye.z, v->lodNear, v->lodMid, day.light, &s_job))
		return;
	if (s_thread) {
		s_busy = true;
		LightEvent_Signal(&s_start);
	} else {
		run_job(&s_job);
		stream_commit(s_stream, &s_job);
	}
}

/* ------------------------------------------------------------- textures -- */

/* Paints the textures of "which" (one bit each) for a look. The GPU must be
 * idle. False when there is no memory to paint in; the textures then stay as
 * they were. */
static bool textures_paint(unsigned look, uint32_t which)
{
	uint8_t *paint = malloc(F3DS_TEX_MAX_PIXELS * 4), *half = malloc(F3DS_TEX_MAX_PIXELS);
	if (!paint || !half) {
		free(paint);
		free(half);
		return false;
	}
	for (int id = 0; id < F3DS_TEX_COUNT; ++id) {
		if (!(which & (1u << id)))
			continue;
		const F3DSTextureInfo *info = texture_info((F3DSTextureId)id);
		C3D_Tex *tex = &s_textures[id];
		texture_paint((F3DSTextureId)id, look, paint);
		uint8_t *src = paint, *dst = half;
		int width = info->width, height = info->height;
		for (int level = 0; level < info->levels; ++level) {
			u32 size = 0;
			void *out = C3D_Tex2DGetImagePtr(tex, level, &size);
			texture_encode(src, width, height, info->format, out);
			if (level + 1 < info->levels) {
				texture_downsample(src, width, height, dst, id == F3DS_TEX_FOLIAGE);
				uint8_t *swap = src;
				src = dst;
				dst = swap;
				width /= 2;
				height /= 2;
			}
		}
		C3D_TexFlush(tex);
	}
	free(paint);
	free(half);
	s_look = look;
	/* The light bands are written again for the next frame. */
	s_bandLight[0] = -1.0f;
	return true;
}

static bool textures_init(void)
{
	/* The photographic plates, built into the program. */
	texture_set_photo(F3DS_TEX_GROUND, tex_ground_bin, (size_t)(tex_ground_bin_end - tex_ground_bin));
	texture_set_photo(F3DS_TEX_ROCK, tex_rockgrain_bin, (size_t)(tex_rockgrain_bin_end - tex_rockgrain_bin));
	static const GPU_TEXCOLOR formats[] = {
		GPU_RGB565, GPU_RGBA5551, GPU_RGBA4, GPU_A8, GPU_RGBA8 };
	for (int id = 0; id < F3DS_TEX_COUNT; ++id) {
		const F3DSTextureInfo *info = texture_info((F3DSTextureId)id);
		C3D_Tex *tex = &s_textures[id];
		const C3D_TexInitParams params = { info->width, info->height, (u8)(info->levels - 1),
			formats[info->format], GPU_TEX_2D, false };
		if (!C3D_TexInitWithParams(tex, NULL, params))
			return false;
		++s_textureCount;
		C3D_TexSetFilter(tex, GPU_LINEAR, GPU_LINEAR);
		if (info->levels > 1)
			/* Blend between the mip levels, or the distance shimmers and bands. */
			C3D_TexSetFilterMipmap(tex, GPU_LINEAR);
		/* The road keeps its finer copies twice as far along the grazing
		 * direction: across, where its markings are, that is still sharp. */
		if (id == F3DS_TEX_ROAD)
			C3D_TexSetLodBias(tex, -1.0f);
		C3D_TexSetWrap(tex, info->repeatU ? GPU_REPEAT : GPU_CLAMP_TO_EDGE,
			info->repeatV ? GPU_REPEAT : GPU_CLAMP_TO_EDGE);
	}
	/* The default look: the first frame repaints for another one. */
	return textures_paint(F3DS_LOOK_CEL | F3DS_LOOK_INK, ~0u);
}

/* Cel shading: the light of the hour becomes the colours of the bands. */
static void update_light_bands(void)
{
	const F3DSMaterialLight *l = &s_scene.light[F3DS_MAT_PAINT];
	const float now[6] = { l->sun[0], l->sun[1], l->sun[2], l->ambient[0], l->ambient[1], l->ambient[2] };
	float change = 0.0f;
	for (int i = 0; i < 6; ++i)
		change = fmaxf(change, fabsf(now[i] - s_bandLight[i]));
	if (change < 0.006f)
		return;
	C3D_Tex *tex = &s_textures[F3DS_TEX_FOG];
	static uint8_t paint[128 * 32 * 4];
	const F3DSTextureInfo *info = texture_info(F3DS_TEX_FOG);
	if ((size_t)info->width * info->height * 4 > sizeof(paint))
		return;
	texture_paint_light(l->sun, l->ambient, paint);
	u32 size = 0;
	void *out = C3D_Tex2DGetImagePtr(tex, 0, &size);
	texture_encode(paint, info->width, info->height, info->format, out);
	C3D_TexFlush(tex);
	memcpy(s_bandLight, now, sizeof(now));
}

/* ------------------------------------------------------------ materials -- */

static u32 colour(const float rgb[3], float alpha)
{
	const u32 r = (u32)(clampf(rgb[0], 0.0f, 1.0f) * 255.0f + 0.5f);
	const u32 g = (u32)(clampf(rgb[1], 0.0f, 1.0f) * 255.0f + 0.5f);
	const u32 b = (u32)(clampf(rgb[2], 0.0f, 1.0f) * 255.0f + 0.5f);
	const u32 a = (u32)(clampf(alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
	return r | g << 8 | b << 16 | a << 24;
}

/* A stage that passes the previous result through. */
static C3D_TexEnv *stage(int i)
{
	C3D_TexEnv *env = C3D_GetTexEnv(i);
	C3D_TexEnvInit(env);
	C3D_TexEnvSrc(env, C3D_Both, GPU_PREVIOUS, 0, 0);
	return env;
}

static void combine(C3D_TexEnv *env, C3D_TexEnvMode mode, GPU_COMBINEFUNC func, GPU_TEVSRC a,
	GPU_TEVSRC b, GPU_TEVSRC c)
{
	C3D_TexEnvSrc(env, mode, a, b, c);
	C3D_TexEnvFunc(env, mode, func);
}

static void fog_stage(int i, const float fog[3])
{
	C3D_TexEnv *env = stage(i);
	combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_CONSTANT, GPU_PREVIOUS, GPU_TEXTURE2);
	C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
	C3D_TexEnvColor(env, colour(fog, 1.0f));
}

/* The sky seen in wet asphalt. */
static void sheen_stage(int i)
{
	C3D_TexEnv *env = stage(i);
	combine(env, C3D_RGB, GPU_ADD, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvColor(env, colour(s_scene.sheen, 1.0f));
}

/* Materials the sun lights: in cel shading their light comes in bands. */
static bool lit_material(int material)
{
	switch (material) {
	case F3DS_MAT_PAINT:
	case F3DS_MAT_GLASS:
	case F3DS_MAT_RIM:
	case F3DS_MAT_TRIM:
	case F3DS_MAT_TERRAIN:
	case F3DS_MAT_ROAD:
	case F3DS_MAT_BUILDING:
	case F3DS_MAT_SOLID:
	case F3DS_MAT_FOLIAGE:
	case F3DS_MAT_TREE:
	case F3DS_MAT_FLORA:
	case F3DS_MAT_SEA:
	case F3DS_MAT_WATER:
	case F3DS_MAT_FLOOR:
		return true;
	default:
		return false;
	}
}

/* Multiplies the colour so far by the band of light of this point. */
static void band_stage(int i)
{
	C3D_TexEnv *env = stage(i);
	combine(env, C3D_RGB, GPU_MODULATE, GPU_PREVIOUS, GPU_TEXTURE2, 0);
	C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
}

/* The combiners of a lit material in cel shading; returns the stages used. */
static int cel_environment(int material)
{
	const F3DSScene *s = &s_scene;
	C3D_TexEnv *env = stage(0);
	switch (material) {
	case F3DS_MAT_PAINT:
	case F3DS_MAT_GLASS:
	case F3DS_MAT_RIM: {
		const float k = material == F3DS_MAT_PAINT ? 0.65f : material == F3DS_MAT_GLASS ? 0.55f : 0.45f;
		float gleam[3];
		for (int i = 0; i < 3; ++i)
			gleam[i] = s->envTint[i] * k;
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		C3D_TexEnvColor(env, colour(gleam, 1.0f));
		band_stage(1);
		/* Drawn gleams from the environment map. */
		env = stage(2);
		combine(env, C3D_RGB, GPU_MULTIPLY_ADD, GPU_TEXTURE1, GPU_CONSTANT, GPU_PREVIOUS);
		C3D_TexEnvColor(env, colour(gleam, 1.0f));
		return 3;
	}
	case F3DS_MAT_SEA:
	case F3DS_MAT_WATER:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_PRIMARY_COLOR, GPU_TEXTURE2, 0);
		C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
		if (material == F3DS_MAT_WATER)
			combine(env, C3D_Alpha, GPU_ADD, GPU_PRIMARY_COLOR, GPU_CONSTANT, 0);
		else
			combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		C3D_TexEnvColor(env, colour(s->envTint, material == F3DS_MAT_WATER ? 0.58f : 1.0f));
		/* The sky shows at grazing angles. */
		env = stage(1);
		combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_CONSTANT, GPU_PREVIOUS, GPU_PRIMARY_COLOR);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		C3D_TexEnvColor(env, colour(s->envTint, 1.0f));
		env = stage(2);
		combine(env, C3D_RGB, GPU_ADD_SIGNED, GPU_PREVIOUS, GPU_TEXTURE0, 0);
		return 3;
	case F3DS_MAT_TERRAIN:
		combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_TEXTURE1, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		env = stage(1);
		combine(env, C3D_RGB, GPU_MODULATE, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
		band_stage(2);
		return 3;
	case F3DS_MAT_BUILDING:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		band_stage(1);
		env = stage(2);
		combine(env, C3D_RGB, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
		C3D_TexEnvColor(env, colour(s->windowGlow, 1.0f));
		return 3;
	case F3DS_MAT_FOLIAGE:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_TEXTURE0, 0, 0);
		break;
	case F3DS_MAT_TREE:
	case F3DS_MAT_FLORA:
		/* The alpha of the vertex dissolves one level of detail into the next. */
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		break;
	case F3DS_MAT_ROAD:
		combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		band_stage(1);
		sheen_stage(2);
		return 3;
	case F3DS_MAT_SOLID:
		combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
		break;
	default: /* trim and floor */
		combine(env, C3D_Both, GPU_REPLACE, GPU_PRIMARY_COLOR, 0, 0);
		break;
	}
	band_stage(1);
	return 2;
}

static int shine_of(int material)
{
	if (s_cel)
		return -1;
	if (material == F3DS_MAT_ROAD)
		return s_roadDetail > 0.0f ? SHINE_ROAD : -1;
	if (s_carShine <= 0.0f)
		return -1;
	return material == F3DS_MAT_PAINT ? 0 : material == F3DS_MAT_GLASS ? 1 : material == F3DS_MAT_RIM ? 2 : -1;
}

static void finish_environment(int material, int used);

/* Asphalt up close: grain lit through its normal map, and when it rains water in
 * patches that darkens the stones and mirrors the sky at grazing angles. The
 * first texture unit is the road, the second the grain and the puddles. */
static int road_environment(void)
{
	const F3DSScene *s = &s_scene;
	const float strength = clampf(s_roadDetail, 0.0f, 1.5f);
	const float puddles = clampf(s_roadWet * 0.55f * strength, 0.0f, 0.85f);
	C3D_TexEnv *env = stage(0);
	combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
	/* Alpha carries the water from stage to stage. */
	combine(env, C3D_Alpha, GPU_MODULATE, GPU_TEXTURE1, GPU_CONSTANT, 0);
	C3D_TexEnvColor(env, (u32)(puddles * 255.0f + 0.5f) << 24);
	/* The stones: the tilt of the normal brightens one side of each. */
	env = stage(1);
	combine(env, C3D_RGB, GPU_ADD_SIGNED, GPU_PREVIOUS, GPU_TEXTURE1, 0);
	C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_R, GPU_TEVOP_RGB_SRC_COLOR);
	/* Water darkens what lies under it. The reflection factor that follows is
	 * the Fresnel factor times the water plus a film over the whole road. */
	env = stage(2);
	static const float deep[3] = { 0.03f, 0.04f, 0.05f };
	combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_CONSTANT, GPU_PREVIOUS, GPU_PREVIOUS);
	C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
	combine(env, C3D_Alpha, GPU_ADD_MULTIPLY, GPU_PREVIOUS, GPU_CONSTANT, GPU_FRAGMENT_SECONDARY_COLOR);
	C3D_TexEnvColor(env, colour(deep, clampf(s_roadWet * 0.22f * strength, 0.0f, 0.4f)));
	env = stage(3);
	float sky[3];
	for (int i = 0; i < 3; ++i)
		sky[i] = s_roadSky ? s->envTint[i] * 0.68f : deep[i];
	combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_CONSTANT, GPU_PREVIOUS, GPU_PREVIOUS);
	C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
	C3D_TexEnvColor(env, colour(sky, 1.0f));
	/* The glint of the sun or the moon, where it reaches. */
	env = stage(4);
	combine(env, C3D_RGB, GPU_MULTIPLY_ADD, GPU_FRAGMENT_SECONDARY_COLOR, GPU_PRIMARY_COLOR, GPU_PREVIOUS);
	C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR);
	combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
	C3D_TexEnvColor(env, 0xFF000000u);
	return 5;
}

static void texture_environment(int material)
{
	if (s_cel && lit_material(material)) {
		finish_environment(material, cel_environment(material));
		return;
	}
	const F3DSScene *s = &s_scene;
	int used = 1;
	C3D_TexEnv *env = stage(0);
	switch (material) {
	case F3DS_MAT_PAINT:
	case F3DS_MAT_GLASS:
	case F3DS_MAT_RIM: {
		static const float dark[3] = { 0.62f, 0.70f, 0.82f };
		float tint[3];
		for (int i = 0; i < 3; ++i)
			/* The paint takes less of the sky than glass and rims, or it looks milky and pink. */
			tint[i] = s->envTint[i] * (material == F3DS_MAT_GLASS ? dark[i] :
				material == F3DS_MAT_PAINT ? 0.62f : 1.0f);
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE1, GPU_CONSTANT, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		C3D_TexEnvColor(env, colour(tint, 1.0f));
		/* Reflection weighted by the Fresnel factor. */
		env = stage(1);
		combine(env, C3D_RGB, GPU_MODULATE, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR);
		if (shine_of(material) >= 0)
			C3D_TexEnvSrc(env, C3D_RGB, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
		/* Added to the lit paint. */
		env = stage(2);
		combine(env, C3D_RGB, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_PRIMARY_COLOR, GPU_PREVIOUS);
		used = 3;
		if (shine_of(material) >= 0) {
			/* The glint of the sun on top. */
			env = stage(3);
			combine(env, C3D_RGB, GPU_ADD, GPU_PREVIOUS, GPU_FRAGMENT_SECONDARY_COLOR, 0);
			used = 4;
		}
		break;
	}
	case F3DS_MAT_SEA:
	case F3DS_MAT_WATER:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE1, GPU_CONSTANT, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		C3D_TexEnvColor(env, colour(s->envTint, 1.0f));
		env = stage(1);
		combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_PREVIOUS, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		if (material == F3DS_MAT_WATER) {
			/* Clearer when seen from above, more opaque at grazing angles. */
			combine(env, C3D_Alpha, GPU_ADD, GPU_PRIMARY_COLOR, GPU_CONSTANT, 0);
			C3D_TexEnvColor(env, colour(s->envTint, 0.58f));
		}
		env = stage(2);
		combine(env, C3D_RGB, GPU_ADD_SIGNED, GPU_PREVIOUS, GPU_TEXTURE0, 0);
		used = 3;
		break;
	case F3DS_MAT_TERRAIN:
		combine(env, C3D_RGB, GPU_INTERPOLATE, GPU_TEXTURE1, GPU_TEXTURE0, GPU_PRIMARY_COLOR);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_ALPHA);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		env = stage(1);
		combine(env, C3D_RGB, GPU_MODULATE, GPU_PREVIOUS, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
		used = 2;
		break;
	case F3DS_MAT_BUILDING:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		/* Lit windows at night. */
		env = stage(1);
		combine(env, C3D_RGB, GPU_MULTIPLY_ADD, GPU_TEXTURE0, GPU_CONSTANT, GPU_PREVIOUS);
		C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_ALPHA, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_COLOR);
		C3D_TexEnvColor(env, colour(s->windowGlow, 1.0f));
		used = 2;
		break;
	case F3DS_MAT_FOLIAGE:
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_TEXTURE0, 0, 0);
		break;
	case F3DS_MAT_TREE:
	case F3DS_MAT_FLORA:
		/* The alpha of the vertex dissolves one level of detail into the next. */
		combine(env, C3D_RGB, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		combine(env, C3D_Alpha, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		break;
	case F3DS_MAT_ROAD:
		if (shine_of(material) == SHINE_ROAD) {
			used = road_environment();
			break;
		}
		combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		sheen_stage(1);
		used = 2;
		break;
	case F3DS_MAT_TUNNEL:
		combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		break;
	case F3DS_MAT_SOLID:
		combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
		C3D_TexEnvScale(env, C3D_RGB, GPU_TEVSCALE_2);
		break;
	case F3DS_MAT_SPRITE:
	case F3DS_MAT_CLOUDS:
	case F3DS_MAT_SHADOW:
	case F3DS_MAT_BLOB:
	case F3DS_MAT_GLOW:
	case F3DS_MAT_MARK:
	case F3DS_MAT_PARTICLE:
		combine(env, C3D_RGB, GPU_REPLACE, GPU_PRIMARY_COLOR, 0, 0);
		combine(env, C3D_Alpha, GPU_MODULATE, GPU_PRIMARY_COLOR, GPU_TEXTURE0, 0);
		break;
	default: /* trim, emissive, sky, stars, car shadow, floor, outlines */
		combine(env, C3D_Both, GPU_REPLACE, GPU_PRIMARY_COLOR, 0, 0);
		break;
	}
	finish_environment(material, used);
}

/* Adds the fog after the material's own stages and empties the rest. */
static void finish_environment(int material, int used)
{
	const F3DSScene *s = &s_scene;
	const F3DSMaterialLight *light = &s->light[material];
	const bool fog = material != F3DS_MAT_SHADOW && material != F3DS_MAT_CAR_SHADOW &&
		material != F3DS_MAT_BLOB && material != F3DS_MAT_GLOW &&
		(light->fog[0] != 0.0f || light->fog[1] != 0.0f);
	if (fog)
		fog_stage(used++, s->fogColor);
	while (used < 6)
		stage(used++);
}

static C3D_Tex *main_texture(int material)
{
	switch (material) {
	case F3DS_MAT_TERRAIN:
	case F3DS_MAT_SOLID: return s_hdUse ? &s_hdGround[s_hdFront] : &s_textures[F3DS_TEX_GROUND];
	case F3DS_MAT_ROAD:
	case F3DS_MAT_TUNNEL: return &s_textures[F3DS_TEX_ROAD];
	case F3DS_MAT_BUILDING: return s_hdUse ? &s_hdWalls[s_hdFront] : &s_textures[F3DS_TEX_BUILDING];
	case F3DS_MAT_FOLIAGE: return &s_textures[F3DS_TEX_FOLIAGE];
	case F3DS_MAT_TREE: return &s_treeTex;
	case F3DS_MAT_FLORA: return &s_floraTex;
	case F3DS_MAT_SEA:
	case F3DS_MAT_WATER: return &s_textures[F3DS_TEX_WATER];
	case F3DS_MAT_SPRITE:
	case F3DS_MAT_SHADOW:
	case F3DS_MAT_BLOB:
	case F3DS_MAT_GLOW:
	case F3DS_MAT_MARK:
	case F3DS_MAT_PARTICLE: return &s_textures[F3DS_TEX_SPRITE];
	case F3DS_MAT_CLOUDS: return &s_textures[F3DS_TEX_CLOUD];
	default: return &s_textures[F3DS_TEX_WHITE];
	}
}

/* The Fresnel factor seen at n.v = x: base + grazing * (1 - x)^2, as the vertex shader has it. */
static float s_fresnelBase;

static float fresnel_curve(float nv, float grazing)
{
	const float a = 1.0f - nv;
	return clampf(s_fresnelBase + a * a * grazing, 0.0f, 1.0f);
}

static void shine_init(void)
{
	/* Paint: a tight hard glint over a wide soft one; glass tighter; rims broad. */
	static const float sharp[SHINE_COUNT] = { 90.0f, 180.0f, 30.0f, 70.0f },
		wide[SHINE_COUNT] = { 24.0f, 40.0f, 10.0f, 14.0f };
	static const C3D_Material black = { { 0, 0, 0 }, { 0, 0, 0 }, { 1, 1, 1 }, { 1, 1, 1 }, { 0, 0, 0 } };
	for (int i = 0; i < SHINE_COUNT; ++i) {
		Shine *h = &s_shine[i];
		C3D_LightEnvInit(&h->env);
		C3D_LightEnvMaterial(&h->env, &black);
		C3D_LightEnvAmbient(&h->env, 0.0f, 0.0f, 0.0f);
		LightLut_Phong(&h->glint, sharp[i]);
		LightLut_Phong(&h->sheen, wide[i]);
		C3D_LightEnvLut(&h->env, GPU_LUT_D0, GPU_LUTINPUT_NH, false, &h->glint);
		C3D_LightEnvLut(&h->env, GPU_LUT_D1, GPU_LUTINPUT_NH, false, &h->sheen);
		C3D_LightEnvFresnel(&h->env, GPU_SEC_ALPHA_FRESNEL);
		C3D_LightEnvClampHighlights(&h->env, true);
		if (i == SHINE_ROAD) {
			C3D_LightEnvBumpSel(&h->env, 1);
			C3D_LightEnvBumpMode(&h->env, GPU_BUMP_AS_BUMP);
		}
		C3D_LightInit(&h->light, &h->env);
		h->base = h->grazing = -1.0f;
	}
}

/* The road: a faint glaze when dry, a mirror of the sun when wet. */
static void road_apply(const F3DSMaterialLight *l)
{
	Shine *h = &s_shine[SHINE_ROAD];
	if (h->base != 0.04f) {
		h->base = 0.04f;
		s_fresnelBase = h->base;
		LightLut_FromFunc(&h->fresnel, fresnel_curve, 0.96f, false);
		C3D_LightEnvLut(&h->env, GPU_LUT_FR, GPU_LUTINPUT_NV, false, &h->fresnel);
	}
	const float strength = clampf(s_roadDetail, 0.0f, 1.5f);
	const float k = (0.05f + 0.55f * s_roadWet) * strength, wide = (0.05f + 0.12f * s_roadWet) * strength;
	C3D_LightSpecular0(&h->light, clampf(l->sun[0] * k, 0.0f, 1.0f), clampf(l->sun[1] * k, 0.0f, 1.0f),
		clampf(l->sun[2] * k, 0.0f, 1.0f));
	C3D_LightSpecular1(&h->light, clampf(l->sun[0] * wide, 0.0f, 1.0f), clampf(l->sun[1] * wide, 0.0f, 1.0f),
		clampf(l->sun[2] * wide, 0.0f, 1.0f));
}

/* The colour of the sun and the Fresnel curve of the hour. */
static void shine_apply(int which, const F3DSMaterialLight *l)
{
	Shine *h = &s_shine[which];
	if (h->base != l->reflect[0] || h->grazing != l->reflect[1]) {
		h->base = l->reflect[0];
		h->grazing = l->reflect[1];
		s_fresnelBase = h->base;
		LightLut_FromFunc(&h->fresnel, fresnel_curve, h->grazing, false);
		C3D_LightEnvLut(&h->env, GPU_LUT_FR, GPU_LUTINPUT_NV, false, &h->fresnel);
	}
	/* White light on top of the colour: more than this washes the paint out. */
	const float k = l->reflect[2] * s_carShine * 0.32f;
	C3D_LightSpecular0(&h->light, clampf(l->sun[0] * k, 0.0f, 1.0f), clampf(l->sun[1] * k, 0.0f, 1.0f),
		clampf(l->sun[2] * k, 0.0f, 1.0f));
	C3D_LightSpecular1(&h->light, clampf(l->sun[0] * k * 0.10f, 0.0f, 1.0f),
		clampf(l->sun[1] * k * 0.10f, 0.0f, 1.0f), clampf(l->sun[2] * k * 0.10f, 0.0f, 1.0f));
}

static void apply_material(int material)
{
	const F3DSScene *s = &s_scene;
	const F3DSMaterialLight *l = &s->light[material];
	const bool reflective = material == F3DS_MAT_PAINT || material == F3DS_MAT_GLASS ||
		material == F3DS_MAT_RIM || material == F3DS_MAT_SEA || material == F3DS_MAT_WATER;

	C3D_TexBind(0, main_texture(material));
	const int shine = shine_of(material);
	C3D_TexBind(1, &s_textures[reflective ? F3DS_TEX_ENV : shine == SHINE_ROAD ? F3DS_TEX_ASPHALT :
		material == F3DS_MAT_TERRAIN ? F3DS_TEX_ROCK : F3DS_TEX_WHITE]);
	C3D_TexBind(2, &s_textures[F3DS_TEX_FOG]);
	texture_environment(material);

	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.reflective, reflective);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.shadowPass, material == F3DS_MAT_SHADOW);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.cel, s_cel && lit_material(material));
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.sunCol, l->sun[0], l->sun[1], l->sun[2], 0.0f);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.ambCol, l->ambient[0], l->ambient[1], l->ambient[2], 1.0f);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.hemi, l->hemi[0], l->hemi[1], 0.0f, 0.0f);
	if (shine == SHINE_ROAD)
		road_apply(l);
	else if (shine >= 0)
		shine_apply(shine, l);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.glossy, shine == SHINE_ROAD);
	/* The second coordinates: rock detail, or the grain tile of the road (one
	 * tile across the road, 32 m along it). */
	if (material == F3DS_MAT_ROAD)
		C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.detail, 8.0f, 0.25f, 0.0f, 0.0f);
	else
		C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.detail, 0.73f, 0.73f, 0.0f, 0.0f);
	C3D_LightEnvBind(shine >= 0 ? &s_shine[shine].env : NULL);
	/* The per-vertex glint gives way to the per-pixel one. */
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.refl, l->reflect[0], l->reflect[1], shine >= 0 ? 0.0f : l->reflect[2],
		0.0f);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.fog, l->fog[0], l->fog[1], 0.0f, 0.0f);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.shadowOff, s->shadowOff[0], s->shadowOff[1], 0.0f, 0.0f);

	/* Depth, blending and the tests. */
	const bool additive = material == F3DS_MAT_STARS || material == F3DS_MAT_SPRITE ||
		material == F3DS_MAT_GLOW;
	const bool blended = material == F3DS_MAT_CLOUDS || material == F3DS_MAT_SHADOW ||
		material == F3DS_MAT_CAR_SHADOW || material == F3DS_MAT_BLOB || material == F3DS_MAT_WATER ||
		material == F3DS_MAT_FLOOR || material == F3DS_MAT_MARK || material == F3DS_MAT_PARTICLE;
	if (additive)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_ZERO, GPU_ONE);
	else if (blended)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA,
			GPU_ZERO, GPU_ONE);
	else
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	const bool writeDepth = !additive && material != F3DS_MAT_SKY && material != F3DS_MAT_CLOUDS &&
		material != F3DS_MAT_SHADOW && material != F3DS_MAT_CAR_SHADOW && material != F3DS_MAT_BLOB &&
		material != F3DS_MAT_WATER && material != F3DS_MAT_MARK && material != F3DS_MAT_PARTICLE;
	C3D_DepthTest(true, GPU_GEQUAL, writeDepth ? GPU_WRITE_ALL : GPU_WRITE_COLOR);

	if (material == F3DS_MAT_FOLIAGE || material == F3DS_MAT_TREE)
		C3D_AlphaTest(true, GPU_GREATER, 0x70);
	else if (material == F3DS_MAT_FLORA)
		C3D_AlphaTest(true, GPU_GREATER, 0x58);
	else if (material == F3DS_MAT_SHADOW)
		C3D_AlphaTest(true, GPU_GREATER, 0x08);
	else
		C3D_AlphaTest(false, GPU_ALWAYS, 0);

	/* Overlapping shadows darken the ground only once. */
	const bool once = material == F3DS_MAT_SHADOW || material == F3DS_MAT_CAR_SHADOW;
	C3D_StencilTest(once, GPU_EQUAL, 0, 0xFF, 0xFF);
	C3D_StencilOp(GPU_STENCIL_KEEP, GPU_STENCIL_KEEP, once ? GPU_STENCIL_INCR : GPU_STENCIL_KEEP);
}

static GPU_CULLMODE cull_mode(int material, int flags)
{
	switch (material) {
	case F3DS_MAT_FOLIAGE:
	case F3DS_MAT_TREE:
	case F3DS_MAT_FLORA:
	case F3DS_MAT_STARS:
	case F3DS_MAT_SPRITE:
	case F3DS_MAT_CLOUDS:
	case F3DS_MAT_SHADOW:
	case F3DS_MAT_CAR_SHADOW:
	case F3DS_MAT_BLOB:
	case F3DS_MAT_WATER:
	case F3DS_MAT_GLOW:
	case F3DS_MAT_MARK:
	case F3DS_MAT_PARTICLE:
		return GPU_CULL_NONE;
	case F3DS_MAT_OUTLINE:
		return flags & F3DS_DRAW_MIRRORED ? GPU_CULL_BACK_CCW : GPU_CULL_FRONT_CCW;
	default:
		return flags & F3DS_DRAW_MIRRORED ? GPU_CULL_FRONT_CCW : GPU_CULL_BACK_CCW;
	}
}

/* ----------------------------------------------------------------- frame -- */

static void bind_buffer(int buffer)
{
	const F3DSVertex *data = s_static;
	if (buffer == F3DS_BUF_FAR)
		data = s_stream->farData[s_stream->farFront];
	else if (buffer == F3DS_BUF_FX)
		data = s_scene.fx;
	else if (buffer == F3DS_BUF_TREES)
		data = s_treeVertices;
	else if (buffer == F3DS_BUF_FLORA)
		data = s_floraVertices;
	else if (buffer >= F3DS_BUF_SLOT)
		data = s_stream->slot[buffer - F3DS_BUF_SLOT].data;
	C3D_BufInfo *buf = C3D_GetBufInfo();
	BufInfo_Init(buf);
	BufInfo_Add(buf, data, sizeof(F3DSVertex), 4, 0x3210);
}

static void set_vector(int location, const float v[3])
{
	C3D_FVUnifSet(GPU_VERTEX_SHADER, location, v[0], v[1], v[2], 0.0f);
}

static void submit(void)
{
	int material = -1, buffer = -1, cull = -1;
	for (int i = 0; i < s_scene.count; ++i) {
		const F3DSDraw *d = &s_scene.draws[i];
		if (d->material != material) {
			material = d->material;
			apply_material(material);
		}
		if (d->buffer != buffer) {
			buffer = d->buffer;
			bind_buffer(buffer);
		}
		const GPU_CULLMODE mode = cull_mode(material, d->flags);
		if ((int)mode != cull) {
			cull = (int)mode;
			C3D_CullFace(mode);
		}
		C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_loc.mvp, &d->mvp);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.tint, d->tint[0], d->tint[1], d->tint[2], d->tint[3]);
		set_vector(s_loc.sunDir, d->sunDir);
		set_vector(s_loc.upDir, d->upDir);
		set_vector(s_loc.sideDir, d->sideDir);
		set_vector(s_loc.eye, d->eye);
		const bool windy = d->wind[0] != 0.0f || d->wind[1] != 0.0f;
		C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.windy, windy);
		if (windy)
			C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.wind, d->wind[0], d->wind[1], d->wind[2], d->wind[3]);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.uvScale, d->uv[0], d->uv[1], d->uv[2], d->uv[3]);
		const int shine = shine_of(material);
		if (shine >= 0) {
			/* The sun of this body, turned like the normals in the vertex shader. */
			C3D_FVec sun = FVec4_New(d->sunDir[2], d->sunDir[0], d->sunDir[1], 0.0f);
			C3D_LightPosition(&s_shine[shine].light, &sun);
		}
		if (d->flags & F3DS_DRAW_INDEXED) {
			const uint16_t *indices = buffer == F3DS_BUF_FAR ? s_farIndices :
				s_terrain[s_stream->slot[buffer - F3DS_BUF_SLOT].mesh.lod];
			C3D_DrawElements(GPU_TRIANGLES, (int)d->range.count, C3D_UNSIGNED_SHORT,
				indices + d->range.start);
		} else {
			C3D_DrawArrays(GPU_TRIANGLES, (int)d->range.start, (int)d->range.count);
		}
	}
}

/* Replaces the top screen target by one for an anti-aliasing level: drawn
 * twice as large along one or both axes (the framebuffer is 240 wide and 400
 * long), and averaged down by the copy to the screen. Without the video memory
 * for a level the next lower one is used. Only between two frames. */
static void post_free(void)
{
	if (s_bloomReady) {
		for (int i = 0; i < BLOOM_LEVELS; ++i) {
			C3D_RenderTargetDelete(s_brightTarget[i]);
			C3D_TexDelete(&s_bloomTex[i]);
			s_brightTarget[i] = NULL;
		}
		s_bloomReady = false;
	}
	if (s_dofReady) {
		C3D_RenderTargetDelete(s_dofTarget);
		C3D_TexDelete(&s_dofTex);
		C3D_TexDelete(&s_depthTex);
		s_dofTarget = NULL;
		s_dofReady = false;
	}
	if (s_postReady) {
		C3D_TexDelete(&s_capTex);
		s_postReady = false;
	}
	s_postFailed = s_bloomFailed = s_dofFailed = false;
}

static bool target_set(int level)
{
	post_free();
	if (s_target) {
		/* Waits for the GPU and for the copy to the screen. */
		C3D_RenderTargetDelete(s_target);
		s_target = NULL;
	}
	for (; level >= F3DS_AA_OFF; --level) {
		s_target = C3D_RenderTargetCreate(level == F3DS_AA_OFF ? 240 : 480,
			level == F3DS_AA_X4 ? 800 : 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
		if (s_target)
			break;
	}
	if (!s_target)
		return false;
	s_level = level;
	C3D_RenderTargetSetOutput(s_target, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS(
		level == F3DS_AA_X4 ? GX_TRANSFER_SCALE_XY :
		level == F3DS_AA_X2 ? GX_TRANSFER_SCALE_X : GX_TRANSFER_SCALE_NO));
	return true;
}

/* The road keeps a finer copy: its own bias comes before the player's. */
static void textures_bias(float bias)
{
	for (int id = 0; id < s_textureCount; ++id)
		C3D_TexSetLodBias(&s_textures[id], (id == F3DS_TEX_ROAD ? -1.0f : 0.0f) + bias);
	s_textureBias = bias;
}

static bool post_ready(void)
{
	if (s_postReady)
		return true;
	if (s_postFailed || !s_target)
		return false;
	if (!s_quad) {
		s_quad = linearAlloc(6 * sizeof(F3DSVertex));
		if (!s_quad) {
			s_postFailed = true;
			return false;
		}
		static const int8_t corner[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
		for (int i = 0; i < 6; ++i) {
			F3DSVertex *v = &s_quad[i];
			memset(v, 0, sizeof(*v));
			v->x = (float)corner[i][0];
			v->y = (float)corner[i][1];
			v->u = corner[i][0] > 0 ? (int16_t)F3DS_UV_ONE : 0;
			v->v = corner[i][1] > 0 ? (int16_t)F3DS_UV_ONE : 0;
			v->nz = 127;
			v->r = v->g = v->b = v->a = 255;
		}
		GSPGPU_FlushDataCache(s_quad, 6 * sizeof(F3DSVertex));
	}
	const unsigned w = (unsigned)s_target->frameBuf.width, h = (unsigned)s_target->frameBuf.height;
	unsigned pw = 8, ph = 8;
	while (pw < w)
		pw <<= 1;
	while (ph < h)
		ph <<= 1;
	if (!C3D_TexInit(&s_capTex, (u16)pw, (u16)ph, GPU_RGBA8)) {
		s_postFailed = true;
		return false;
	}
	s_capFu = (float)w / (float)pw;
	s_capFv = (float)h / (float)ph;
	C3D_TexSetFilter(&s_capTex, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(&s_capTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	s_postReady = true;
	return true;
}

static bool bloom_ready(void)
{
	if (s_bloomReady)
		return true;
	if (s_bloomFailed)
		return false;
	int made = 0;
	for (; made < BLOOM_LEVELS; ++made) {
		s_brightTarget[made] = C3D_RenderTargetCreate(BLOOM_W >> made, BLOOM_H >> made, GPU_RB_RGBA8, -1);
		if (!s_brightTarget[made])
			break;
		if (!C3D_TexInit(&s_bloomTex[made], BLOOM_W >> made, BLOOM_H >> made, GPU_RGBA8)) {
			C3D_RenderTargetDelete(s_brightTarget[made]);
			s_brightTarget[made] = NULL;
			break;
		}
		C3D_TexSetFilter(&s_bloomTex[made], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&s_bloomTex[made], GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	}
	if (made < BLOOM_LEVELS) {
		for (int i = 0; i < made; ++i) {
			C3D_RenderTargetDelete(s_brightTarget[i]);
			C3D_TexDelete(&s_bloomTex[i]);
			s_brightTarget[i] = NULL;
		}
		s_bloomFailed = true;
		return false;
	}
	s_bloomReady = true;
	return true;
}

static bool dof_ready(void)
{
	if (s_dofReady)
		return true;
	if (s_dofFailed)
		return false;
	s_dofTarget = C3D_RenderTargetCreate(DOF_W, DOF_H, GPU_RB_RGBA8, -1);
	if (s_dofTarget && C3D_TexInit(&s_dofTex, DOF_W, DOF_H, GPU_RGBA8)) {
		/* The depth buffer has the layout of the picture, so the same size of texture. */
		if (C3D_TexInit(&s_depthTex, s_capTex.width, s_capTex.height, GPU_RGBA8)) {
			C3D_TexSetFilter(&s_dofTex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&s_dofTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			/* Depth bytes must not be mixed: neighbouring texels only. */
			C3D_TexSetFilter(&s_depthTex, GPU_NEAREST, GPU_NEAREST);
			C3D_TexSetWrap(&s_depthTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			s_dofReady = true;
			return true;
		}
		C3D_TexDelete(&s_dofTex);
	}
	if (s_dofTarget)
		C3D_RenderTargetDelete(s_dofTarget);
	s_dofTarget = NULL;
	s_dofFailed = true;
	return false;
}

/* The state every pass over a quad shares. */
static void quad_state(void)
{
	C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_StencilTest(false, GPU_ALWAYS, 0, 0xFF, 0xFF);
	C3D_CullFace(GPU_CULL_NONE);
	C3D_LightEnvBind(NULL);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.reflective, false);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.shadowPass, false);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.cel, false);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.glossy, false);
	C3D_BoolUnifSet(GPU_VERTEX_SHADER, s_loc.windy, false);
	C3D_Mtx identity;
	Mtx_Identity(&identity);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, s_loc.mvp, &identity);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.tint, 1.0f, 1.0f, 1.0f, 1.0f);
	C3D_BufInfo *buf = C3D_GetBufInfo();
	BufInfo_Init(buf);
	BufInfo_Add(buf, s_quad, sizeof(F3DSVertex), 4, 0x3210);
}

/* One copy of a texture over the target. The picture fills the share fu x fv of the texture from its
 * first row, which is the top of the vertical texture coordinate and also the top of the quad (the GPU
 * stores a target and a texture the same way, v = 0 last); it is enlarged by zoom about its centre and
 * shifted by ou, ov. The vertical axis of the quad runs across the screen: the wrong sign mirrors it. */
static void quad_draw(C3D_Tex *tex, float fu, float fv, float zoom, float ou, float ov)
{
	const float scaleU = fu * zoom, scaleV = fv * zoom;
	const float offU = fu * 0.5f * (1.0f - zoom) + ou, offV = 1.0f - fv * 0.5f * (1.0f + zoom) + ov;
	C3D_TexBind(0, tex);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.uvScale, scaleU / F3DS_UV_ONE, scaleV / F3DS_UV_ONE, offU, offV);
	C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
}

static void quad_tap_blend(C3D_Tex *tex, float fu, float fv, float ou, float ov)
{
	quad_draw(tex, fu, fv, 1.0f, ou, ov);
}

static void quad_tap(C3D_Tex *tex, float fu, float fv, float zoom, float ou, float ov, bool add)
{
	if (add)
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ONE, GPU_ONE);
	else
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
	quad_draw(tex, fu, fv, zoom, ou, ov);
}

static u32 grey(float v)
{
	const u32 c = (u32)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f);
	return c | (c << 8) | (c << 16) | 0xFF000000u;
}

/* Texture times a grey. */
static void env_weight(float w)
{
	C3D_TexEnv *env = stage(0);
	combine(env, C3D_Both, GPU_MODULATE, GPU_TEXTURE0, GPU_CONSTANT, 0);
	C3D_TexEnvColor(env, grey(w));
	for (int k = 1; k < 6; ++k)
		stage(k);
}

/* Brightest parts only: (colour - threshold) times four, times the weight of the tap. */
static void env_bright(float threshold, float w)
{
	C3D_TexEnv *env = stage(0);
	combine(env, C3D_Both, GPU_SUBTRACT, GPU_TEXTURE0, GPU_CONSTANT, 0);
	C3D_TexEnvColor(env, grey(threshold));
	for (int k = 1; k < 4; ++k) {
		env = stage(k);
		if (k < 3) {
			combine(env, C3D_Both, GPU_ADD, GPU_PREVIOUS, GPU_PREVIOUS, 0);
		} else {
			/* Weighted by the green of the picture: white and yellow lights glow, red paint does not. */
			combine(env, C3D_RGB, GPU_MODULATE, GPU_PREVIOUS, GPU_TEXTURE0, 0);
			C3D_TexEnvOpRgb(env, GPU_TEVOP_RGB_SRC_COLOR, GPU_TEVOP_RGB_SRC_G, GPU_TEVOP_RGB_SRC_COLOR);
		}
	}
	env = stage(4);
	combine(env, C3D_Both, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvColor(env, grey(w));
	stage(5);
}

/* The picture of the target into the texture: whole rows of tiles, with the texture's wider rows skipped. */
static void capture_scene(void)
{
	const u32 w = (u32)s_target->frameBuf.width, h = (u32)s_target->frameBuf.height;
	const u32 pw = s_capTex.width;
	/* A row of tiles is w * 8 pixels of 4 bytes; the engine counts in 16 bytes. */
	C3D_SyncTextureCopy((u32 *)s_target->frameBuf.colorBuf, GX_BUFFER_DIM(w * 2u, 0),
		(u32 *)s_capTex.data, GX_BUFFER_DIM(w * 2u, (pw - w) * 2u), w * h * 4u, 8);
}

/* The glow: the bright parts into a 64 x 128 target, then each smaller from the one before (a quarter, an
 * eighth, a sixteenth of the size of the picture's long side), each copied to its texture. */
static void bloom_build(void)
{
	for (int level = 0; level < BLOOM_LEVELS; ++level) {
		C3D_Tex *src = level ? &s_bloomTex[level - 1] : &s_capTex;
		const float fu = level ? 1.0f : s_capFu, fv = level ? 1.0f : s_capFv;
		/* Two texels from the centre for the first, much larger step down; one for the halvings. */
		const float reach = level ? 1.0f : 2.0f;
		const float du = reach / (float)src->width, dv = reach / (float)src->height;
		C3D_FrameDrawOn(s_brightTarget[level]);
		quad_state();
		if (level)
			env_weight(0.25f);
		else
			env_bright(0.80f, 0.25f);
		for (int i = 0; i < 4; ++i)
			quad_tap(src, fu, fv, 1.0f, (i & 1) ? du : -du, (i & 2) ? dv : -dv, i > 0);
		C3D_SyncTextureCopy((u32 *)s_brightTarget[level]->frameBuf.colorBuf, 0, (u32 *)s_bloomTex[level].data, 0,
			(u32)(s_bloomTex[level].width * s_bloomTex[level].height * 4u), 8);
		/* A second pass over the small picture, half a texel off: without it the glow shows its texels.
		 * (Any wider and the four copies stand apart.) */
		const float su = 1.0f / (float)s_bloomTex[level].width, sv = 1.0f / (float)s_bloomTex[level].height;
		C3D_FrameDrawOn(s_brightTarget[level]);
		quad_state();
		env_weight(0.25f);
		for (int i = 0; i < 4; ++i)
			quad_tap(&s_bloomTex[level], 1.0f, 1.0f, 1.0f, (i & 1) ? 0.5f * su : -0.5f * su,
				(i & 2) ? 0.5f * sv : -0.5f * sv, i > 0);
		C3D_SyncTextureCopy((u32 *)s_brightTarget[level]->frameBuf.colorBuf, 0, (u32 *)s_bloomTex[level].data, 0,
			(u32)(s_bloomTex[level].width * s_bloomTex[level].height * 4u), 8);
	}
}

/* The blurred picture at half size. */
static void dof_build(void)
{
	const float du = 1.0f / (float)s_capTex.width, dv = 1.0f / (float)s_capTex.height;
	C3D_FrameDrawOn(s_dofTarget);
	quad_state();
	env_weight(0.25f);
	for (int i = 0; i < 4; ++i)
		quad_tap(&s_capTex, s_capFu, s_capFv, 1.0f, (i & 1) ? du : -du, (i & 2) ? dv : -dv, i > 0);
	C3D_SyncTextureCopy((u32 *)s_dofTarget->frameBuf.colorBuf, 0, (u32 *)s_dofTex.data, 0,
		(u32)(DOF_W * DOF_H * 4), 8);
	/* A second pass over the small picture: without it the four copies show apart. */
	const float su = 0.75f / (float)DOF_W, sv = 0.75f / (float)DOF_H;
	C3D_FrameDrawOn(s_dofTarget);
	quad_state();
	env_weight(0.25f);
	for (int i = 0; i < 4; ++i)
		quad_tap(&s_dofTex, 1.0f, 1.0f, 1.0f, (i & 1) ? su : -su, (i & 2) ? sv : -sv, i > 0);
	C3D_SyncTextureCopy((u32 *)s_dofTarget->frameBuf.colorBuf, 0, (u32 *)s_dofTex.data, 0,
		(u32)(DOF_W * DOF_H * 4), 8);
	const u32 w = (u32)s_target->frameBuf.width, h = (u32)s_target->frameBuf.height;
	C3D_SyncTextureCopy((u32 *)s_target->frameBuf.depthBuf, GX_BUFFER_DIM(w * 2u, 0),
		(u32 *)s_depthTex.data, GX_BUFFER_DIM(w * 2u, (s_depthTex.width - w) * 2u), w * h * 4u, 8);
}

/* The blurred picture laid over the far parts. The top byte of the depth (the green of the copy) is
 * about 100 / distance in metres: 0 past 100 m, 1 past 50 m and so on. 64 times it, taken from one,
 * is the share of blur: full past 100 m, a quarter at 30 m, nothing nearer. */
static void dof_draw(float amount)
{
	C3D_TexEnv *env = stage(0);
	combine(env, C3D_RGB, GPU_REPLACE, GPU_TEXTURE1, 0, 0);
	combine(env, C3D_Alpha, GPU_REPLACE, GPU_TEXTURE0, 0, 0);
	C3D_TexEnvOpAlpha(env, GPU_TEVOP_A_SRC_G, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA);
	C3D_TexEnvScale(env, C3D_Alpha, GPU_TEVSCALE_4);
	for (int k = 1; k < 3; ++k) {
		env = stage(k);
		C3D_TexEnvScale(env, C3D_Alpha, GPU_TEVSCALE_4);
	}
	env = stage(3);
	combine(env, C3D_Alpha, GPU_MODULATE, GPU_PREVIOUS, GPU_CONSTANT, 0);
	C3D_TexEnvOpAlpha(env, GPU_TEVOP_A_ONE_MINUS_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA, GPU_TEVOP_A_SRC_ALPHA);
	C3D_TexEnvColor(env, (u32)(clampf(amount, 0.0f, 1.0f) * 255.0f + 0.5f) << 24);
	stage(4);
	stage(5);
	C3D_TexBind(1, &s_dofTex);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
	/* The depth copy is read like the picture; the second coordinates cover the whole blurred one. */
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.detail, 1.0f / s_capFu, 1.0f / s_capFv, 0.0f, 1.0f - 1.0f / s_capFv);
	C3D_FVUnifSet(GPU_VERTEX_SHADER, s_loc.uvScale, s_capFu / F3DS_UV_ONE, s_capFv / F3DS_UV_ONE, 0.0f,
		1.0f - s_capFv);
	C3D_TexBind(0, &s_depthTex);
	C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
}

/* Cinema colours, straight on the picture: a little black taken off (more red than blue, so the
 * shadows turn cool), then a gain (more red than blue, so the lights turn warm). */
static void grade_draw(float strength)
{
	static const float off[3] = { 0.045f, 0.030f, 0.004f }, gain[3] = { 0.13f, 0.09f, 0.02f };
	float o[3], g[3];
	for (int i = 0; i < 3; ++i) {
		o[i] = off[i] * strength;
		g[i] = gain[i] * strength;
	}
	C3D_FrameDrawOn(s_target);
	quad_state();
	C3D_TexEnv *env = stage(0);
	combine(env, C3D_Both, GPU_REPLACE, GPU_CONSTANT, 0, 0);
	for (int k = 1; k < 6; ++k)
		stage(k);
	C3D_TexEnvColor(env, colour(o, 1.0f));
	C3D_AlphaBlend(GPU_BLEND_REVERSE_SUBTRACT, GPU_BLEND_ADD, GPU_ONE, GPU_ONE, GPU_ZERO, GPU_ONE);
	C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
	C3D_TexEnvColor(env, colour(g, 1.0f));
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_DST_COLOR, GPU_ONE, GPU_ZERO, GPU_ONE);
	C3D_DrawArrays(GPU_TRIANGLES, 0, 6);
}

/* The effects over the finished scene: the copy of the picture in POST_TAPS zooms (blur), then the glow. */
static void post_draw(float blur, float bloom, float depth, u32 bar)
{
	capture_scene();
	if (depth > 0.0f)
		dof_build();
	if (bloom > 0.0f)
		bloom_build();
	C3D_FrameDrawOn(s_target);
	quad_state();
	/* The black bars of the photo mode stay black: the effects only draw between them. */
	if (bar)
		C3D_SetScissor(GPU_SCISSOR_NORMAL, bar, 0, s_target->frameBuf.width - bar, s_target->frameBuf.height);
	const int taps = blur > 0.02f ? POST_TAPS : 0;
	if (taps) {
		env_weight(1.0f / (float)taps);
		for (int i = 0; i < taps; ++i) {
			/* Zoomed in about the centre: the edges smear outwards, the middle stays sharp. */
			const float z = 1.0f - blur * 0.07f * (float)i / (float)(taps - 1);
			quad_tap(&s_capTex, s_capFu, s_capFv, z, 0.0f, 0.0f, i > 0);
		}
	}
	/* Over the speed blur: what is far stays out of focus. */
	if (depth > 0.0f) {
		dof_draw(depth);
		for (int k = 0; k < 6; ++k)
			stage(k);
	}
	if (bloom > 0.0f) {
		/* The three sizes of the glow, wide ones lighter: each bilinearly enlarged from a small picture. */
		static const float level[BLOOM_LEVELS] = { 0.5f, 0.35f, 0.25f };
		for (int i = 0; i < BLOOM_LEVELS; ++i) {
			env_weight(clampf(bloom * level[i], 0.0f, 1.0f));
			quad_tap(&s_bloomTex[i], 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, true);
		}
	}
}

/* Smooths the finished picture: two copies a little to each side are blended over it. */
static void smooth_draw(int level, u32 bar)
{
	capture_scene();
	C3D_FrameDrawOn(s_target);
	if (bar)
		C3D_SetScissor(GPU_SCISSOR_NORMAL, bar, 0, s_target->frameBuf.width - bar, s_target->frameBuf.height);
	quad_state();
	/* About half a screen pixel, whatever the anti-aliasing level. */
	const float du = (s_level == F3DS_AA_OFF ? 0.5f : 1.0f) / (float)s_capTex.width;
	const float dv = (s_level == F3DS_AA_X4 ? 1.0f : 0.5f) / (float)s_capTex.height;
	for (int i = 0; i < 2; ++i) {
		/* Constant alpha: with the picture already there this averages three copies. */
		const float a = level >= 2 ? (i ? 1.0f / 3.0f : 0.5f) : (i ? 0.2f : 0.25f);
		C3D_TexEnv *env = stage(0);
		combine(env, C3D_RGB, GPU_REPLACE, GPU_TEXTURE0, 0, 0);
		combine(env, C3D_Alpha, GPU_REPLACE, GPU_CONSTANT, 0, 0);
		C3D_TexEnvColor(env, (u32)(a * 255.0f + 0.5f) << 24);
		for (int k = 1; k < 6; ++k)
			stage(k);
		const float side = i ? -1.0f : 1.0f;
		C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ZERO, GPU_ONE);
		quad_tap_blend(&s_capTex, s_capFu, s_capFv, side * du, side * dv);
	}
}

void renderer_render(const F3DSView *view, int fpsLimit)
{
	if (view->textureBias != s_textureBias)
		textures_bias(view->textureBias);
	if (fpsLimit != s_fpsLimit) {
		s_fpsLimit = fpsLimit;
		C3D_FrameRate(fpsLimit == 60 ? 60.0f : 30.0f);
	}

	const int wantAa = view->antiAlias;
	if (wantAa != s_antiAlias || !s_target) {
		s_antiAlias = wantAa;
		if (!target_set(s_antiAlias))
			return;
	}

	/* SYNCDRAW paces the loop to the limit and waits for the previous frame:
	 * from here the GPU is idle until the new commands are submitted. */
	if (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW))
		return;
	if (view->customModels && s_customRevision != view->customRevision) {
		/* The GPU is idle: imported bodies are rewritten after the fixed meshes. */
		s_customRevision = view->customRevision;
		meshes_apply_customs(&s_meshes, s_static, F3DS_MESH_TOTAL, view->customModels);
		svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)(s_static + F3DS_MESH_CAPACITY),
			F3DS_IMPORT_CAPACITY * sizeof(F3DSVertex));
	}
	const unsigned look = !view->cel ? 0u : F3DS_LOOK_CEL | (view->outlines ? F3DS_LOOK_INK : 0u);
	if (look != s_look) {
		/* The outlines alone only touch the plants and the walls. */
		const bool inkOnly = (look ^ s_look) == F3DS_LOOK_INK;
		textures_paint(look, inkOnly ? (1u << F3DS_TEX_FOLIAGE) | (1u << F3DS_TEX_BUILDING) : ~0u);
	}
	s_cel = (s_look & F3DS_LOOK_CEL) != 0;
	s_carShine = view->carShine;
	s_roadDetail = view->roadDetail;
	s_roadWet = clampf(view->wet, 0.0f, 1.0f);
	s_roadSky = view->reflections;
	update_stream(view);
	const bool hd = view->hdTextures && !view->cel && !view->garageScene;
	if (hd)
		hd_update(view->regionKind);
	s_hdUse = hd && s_hdReady && s_hd.shown >= 0;
	scene_build(&s_scene, &s_meshes, view->garageScene || !view->world ? NULL : s_stream, view);
	if (s_scene.fxCount)
		svcFlushProcessDataCache(CUR_PROCESS_HANDLE, (u32)s_scene.fx,
			s_scene.fxCount * sizeof(F3DSVertex));
	if (s_cel)
		update_light_bands();
	/* Bars are what the clear leaves outside the scissor: black. */
	const bool wantBlur = view->speedBlurOn && view->speedBlur > 0.02f;
	const bool wantBloom = view->bloom > 0.02f;
	const bool wantDepth = view->depthBlur > 0.02f;
	const bool wantGrade = view->colorGrade > 0.02f;
	const bool wantSmooth = view->edgeSmooth > 0;
	const bool post = (wantBlur || wantBloom || wantDepth || wantGrade || wantSmooth) && post_ready();
	const bool world = post && !view->garageScene;
	const bool glow = world && wantBloom && bloom_ready();
	const bool depth = world && wantDepth && dof_ready();
	C3D_RenderTargetClear(s_target, C3D_CLEAR_ALL, view->bars > 0.0f ? 0x000000FFu : s_scene.clearColor, 0);
	C3D_FrameDrawOn(s_target);
	/* The target is turned: its width is the height of the screen. */
	const u32 bar = view->bars > 0.0f ? (u32)(view->bars * (float)s_target->frameBuf.width) : 0;
	if (bar) {
		C3D_SetScissor(GPU_SCISSOR_NORMAL, bar, 0, s_target->frameBuf.width - bar, s_target->frameBuf.height);
	} else {
		C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
	}
	submit();
	if (world && (wantBlur || glow || depth)) {
		/* From the cockpit the near plane is closer and the same depth is nearer. */
		const float soft = view->depthBlur * 0.6f * (view->cockpit || view->closeView ? 0.5f : 1.0f);
		post_draw(wantBlur ? view->speedBlur : 0.0f, glow ? view->bloom : 0.0f, depth ? soft : 0.0f, bar);
	}
	if (world && wantSmooth)
		smooth_draw(view->edgeSmooth, bar);
	if (post && wantGrade)
		grade_draw(clampf(view->colorGrade, 0.0f, 1.5f));
	C3D_FrameEnd(0);
}

bool renderer_capture(const char *path)
{
	if (!s_target)
		return false;
	const size_t size = (size_t)F3DS_PHOTO_SHOT_W * F3DS_PHOTO_SHOT_H * 3u;
	/* A little slack: the copy engine writes whole blocks, and the picture must never run over. */
	uint8_t *buf = linearAlloc(size + 4096u);
	if (!buf)
		return false;
	const int scale = s_level == F3DS_AA_X4 ? GX_TRANSFER_SCALE_XY : s_level == F3DS_AA_X2 ? GX_TRANSFER_SCALE_X :
		GX_TRANSFER_SCALE_NO;
	/* The engine takes the size of the picture it reads for both ends and derives the
	 * smaller output from the scaling flag, as C3D_FrameBufTransfer does for the screen:
	 * giving it the final 240x400 here made it write twice as much with anti-aliasing. */
	const u32 dim = GX_BUFFER_DIM(s_target->frameBuf.width, s_target->frameBuf.height);
	memset(buf, 0, size + 4096u);
	GSPGPU_FlushDataCache(buf, size + 4096u);
	C3D_SyncDisplayTransfer((u32 *)s_target->frameBuf.colorBuf, dim, (u32 *)buf, dim,
		DISPLAY_TRANSFER_FLAGS(scale));
	GSPGPU_InvalidateDataCache(buf, size + 4096u);
	FILE *f = fopen(path, "wb");
	bool ok = false;
	if (f) {
		ok = photo_write_bmp(f, buf);
		ok = fclose(f) == 0 && ok;
	}
	linearFree(buf);
	return ok;
}

void renderer_stats(F3DSRenderStats *out)
{
	out->cpuMs = C3D_GetProcessingTime();
	out->gpuMs = C3D_GetDrawingTime();
	out->draws = s_scene.count;
	out->vertices = s_scene.vertices;
	out->cmdBufUsage = C3D_GetCmdBufUsage();
}

/* ------------------------------------------------------------------ setup -- */

static int location(const char *name)
{
	return shaderInstanceGetUniformLocation(s_program.vertexShader, name);
}

/* The grass, animal and bird models and their atlas, made at start. */
static bool flora_load(void)
{
	uint8_t *src = malloc((size_t)F3DS_FLORA_ATLAS_W * F3DS_FLORA_ATLAS_H * 4u);
	uint8_t *half = malloc((size_t)F3DS_FLORA_ATLAS_W * F3DS_FLORA_ATLAS_H);
	s_floraVertices = linearAlloc(F3DS_FLORA_MAX_VERTICES * sizeof(F3DSVertex));
	const C3D_TexInitParams params = { F3DS_FLORA_ATLAS_W, F3DS_FLORA_ATLAS_H, 3, GPU_RGBA4, GPU_TEX_2D, false };
	const bool ok = src && half && s_floraVertices &&
		flora_build(&s_flora.lib, s_floraVertices, F3DS_FLORA_MAX_VERTICES) &&
		C3D_TexInitWithParams(&s_floraTex, NULL, params);
	if (ok) {
		GSPGPU_FlushDataCache(s_floraVertices, s_flora.lib.count * sizeof(F3DSVertex));
		flora_paint(src);
		int width = F3DS_FLORA_ATLAS_W, height = F3DS_FLORA_ATLAS_H;
		for (int level = 0; level <= 3; ++level) {
			u32 bytes = 0;
			void *out = C3D_Tex2DGetImagePtr(&s_floraTex, level, &bytes);
			texture_encode(src, width, height, F3DS_FMT_RGBA4, out);
			if (level < 3) {
				texture_downsample(src, width, height, half, true);
				memcpy(src, half, (size_t)(width / 2) * (height / 2) * 4u);
				width /= 2;
				height /= 2;
			}
		}
		C3D_TexFlush(&s_floraTex);
		C3D_TexSetFilter(&s_floraTex, GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetFilterMipmap(&s_floraTex, GPU_LINEAR);
		C3D_TexSetWrap(&s_floraTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		s_scene.flora = &s_flora;
	}
	free(src);
	free(half);
	return ok;
}

/* The tree models and their atlas, from the RomFS inside the .3dsx. Without
 * them the trees stay baked into the sectors. */

static bool trees_load(void)
{
	if (!s_romfs)
		return false;
	bool ok = false;
	FILE *f = fopen("romfs:/trees.f3a", "rb");
	uint8_t *file = NULL, *half = NULL;
	long size = 0;
	if (f && !fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 && !fseek(f, 0, SEEK_SET) &&
	    (file = malloc((size_t)size)) && fread(file, 1, (size_t)size, f) == (size_t)size &&
	    trees_parse(&s_treeLib, file, (size_t)size)) {
		s_treeVertices = linearAlloc(s_treeLib.count * sizeof(F3DSVertex));
		half = malloc((size_t)F3DS_TREE_ATLAS_W * F3DS_TREE_ATLAS_H);
		const C3D_TexInitParams params = { F3DS_TREE_ATLAS_W, F3DS_TREE_ATLAS_H, 4, GPU_RGBA4,
			GPU_TEX_2D, false };
		if (s_treeVertices && half && C3D_TexInitWithParams(&s_treeTex, NULL, params)) {
			memcpy(s_treeVertices, s_treeLib.vertices, s_treeLib.count * sizeof(F3DSVertex));
			GSPGPU_FlushDataCache(s_treeVertices, s_treeLib.count * sizeof(F3DSVertex));
			/* Mipmaps: the picture halved over itself in the file buffer. */
			uint8_t *src = file + (s_treeLib.atlas - file), *dst = half;
			int width = F3DS_TREE_ATLAS_W, height = F3DS_TREE_ATLAS_H;
			for (int level = 0; level <= 4; ++level) {
				u32 bytes = 0;
				void *out = C3D_Tex2DGetImagePtr(&s_treeTex, level, &bytes);
				texture_encode(src, width, height, F3DS_FMT_RGBA4, out);
				if (level < 4) {
					texture_downsample(src, width, height, dst, true);
					memcpy(src, dst, (size_t)(width / 2) * (height / 2) * 4u);
					width /= 2;
					height /= 2;
				}
			}
			C3D_TexFlush(&s_treeTex);
			C3D_TexSetFilter(&s_treeTex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetFilterMipmap(&s_treeTex, GPU_LINEAR);
			C3D_TexSetWrap(&s_treeTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			s_scene.trees = &s_treeLib;
			ok = true;
		}
	}
	if (f)
		fclose(f);
	free(half);
	/* Only the ranges of the models are needed from now on. */
	free(file);
	s_treeLib.vertices = NULL;
	s_treeLib.atlas = NULL;
	return ok;
}

bool renderer_trees_ready(void)
{
	return s_treesReady;
}

static void hd_free(void)
{
	if (s_hdFile)
		fclose(s_hdFile);
	s_hdFile = NULL;
	for (int i = 0; i < 2; ++i) {
		if (s_hdGround[i].data)
			C3D_TexDelete(&s_hdGround[i]);
		if (s_hdWalls[i].data)
			C3D_TexDelete(&s_hdWalls[i]);
		s_hdGround[i].data = s_hdWalls[i].data = NULL;
	}
	s_hdReady = false;
}

/* Two sets, taken after everything the game cannot do without. */
static void hd_alloc(void)
{
	hd_init(&s_hd);
	if (!s_romfs)
		return;
	const C3D_TexInitParams ground = { 1024, 1024, 5, GPU_RGB565, GPU_TEX_2D, false };
	const C3D_TexInitParams walls = { 1024, 256, 3, GPU_RGBA5551, GPU_TEX_2D, false };
	for (int i = 0; i < 2; ++i) {
		if (!C3D_TexInitWithParams(&s_hdGround[i], NULL, ground) ||
		    !C3D_TexInitWithParams(&s_hdWalls[i], NULL, walls) ||
		    C3D_TexCalcTotalSize(s_hdGround[i].size, 5) != F3DS_HD_GROUND_BYTES ||
		    C3D_TexCalcTotalSize(s_hdWalls[i].size, 3) != F3DS_HD_WALLS_BYTES) {
			hd_free();
			return;
		}
		C3D_TexSetFilter(&s_hdGround[i], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetFilterMipmap(&s_hdGround[i], GPU_LINEAR);
		C3D_TexSetWrap(&s_hdGround[i], GPU_REPEAT, GPU_REPEAT);
		C3D_TexSetFilter(&s_hdWalls[i], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetFilterMipmap(&s_hdWalls[i], GPU_LINEAR);
		C3D_TexSetWrap(&s_hdWalls[i], GPU_CLAMP_TO_EDGE, GPU_REPEAT);
	}
	s_hdReady = true;
}

/* One piece of the textures of the region around the car, per frame. */
static void hd_update(int wanted)
{
	uint32_t at, bytes;
	const int before = s_hd.loading;
	if (!s_hdReady || !hd_next(&s_hd, wanted, &at, &bytes))
		return;
	const bool ground = at < F3DS_HD_GROUND_BYTES;
	const int back = s_hdFront ^ 1;
	uint8_t *to = ground ? (uint8_t *)s_hdGround[back].data + at :
		(uint8_t *)s_hdWalls[back].data + (at - F3DS_HD_GROUND_BYTES);
	if (before != s_hd.loading || !s_hdFile || at == F3DS_HD_GROUND_BYTES) {
		if (s_hdFile)
			fclose(s_hdFile);
		char path[32];
		snprintf(path, sizeof(path), "romfs:/hd/%s%d.tex", ground ? "ground" : "walls", s_hd.loading);
		s_hdFile = fopen(path, "rb");
		if (s_hdFile)
			setvbuf(s_hdFile, NULL, _IONBF, 0);
	}
	if (!s_hdFile || fread(to, 1, bytes, s_hdFile) != bytes) {
		hd_fail(&s_hd);
		return;
	}
	if (hd_advance(&s_hd, bytes)) {
		fclose(s_hdFile);
		s_hdFile = NULL;
		C3D_TexFlush(&s_hdGround[back]);
		C3D_TexFlush(&s_hdWalls[back]);
		s_hdFront = back;
	}
}

static bool buffers_init(void)
{
	s_static = linearAlloc(F3DS_MESH_TOTAL * sizeof(F3DSVertex));
	s_farVertices = linearAlloc(2 * FAR_VERTICES_MAX * sizeof(F3DSVertex));
	s_terrain[0] = linearAlloc(TERRAIN_INDICES(TERRAIN0_CELLS) * sizeof(uint16_t));
	s_terrain[1] = linearAlloc(TERRAIN_INDICES(TERRAIN1_CELLS) * sizeof(uint16_t));
	s_farIndices = linearAlloc(FAR_INDICES_MAX * sizeof(uint16_t));
	s_farScratch = malloc(FAR_INDICES_MAX * sizeof(uint16_t));
	s_stream = malloc(sizeof(*s_stream));
	s_scene.fx = linearAlloc(F3DS_FX_VERTICES * sizeof(F3DSVertex));
	s_scene.fxCapacity = F3DS_FX_VERTICES;
	if (!s_static || !s_farVertices || !s_terrain[0] || !s_terrain[1] ||
	    !s_farIndices || !s_farScratch || !s_stream || !s_scene.fx)
		return false;
	F3DSRange quads[SECTOR_QUADS];
	sector_terrain_indices(SECTOR_LOD0, s_terrain[0], quads);
	sector_terrain_indices(SECTOR_LOD1, s_terrain[1], quads);
	return true;
}

/* Last of the buffers: the sector meshes take as much of what is left as the
 * longest distances can use, so a console with little memory keeps fewer. */
static bool stream_buffers_init(void)
{
	const size_t spare = linearSpaceFree();
	int slots0, slots1;
	stream_fit(spare > LINEAR_RESERVE ? spare - LINEAR_RESERVE : 0, &slots0, &slots1);
	/* The free memory may be in several pieces. */
	for (;;) {
		s_streamVertices = linearAlloc(STREAM_VERTICES(slots0, slots1) * sizeof(F3DSVertex));
		if (s_streamVertices)
			break;
		if (slots0 <= STREAM_SLOTS0_MIN && slots1 <= STREAM_SLOTS1_MIN)
			return false;
		if (slots0 > STREAM_SLOTS0_MIN)
			--slots0;
		slots1 = slots1 - 4 > STREAM_SLOTS1_MIN ? slots1 - 4 : STREAM_SLOTS1_MIN;
	}
	stream_init(s_stream, s_streamVertices, slots0, slots1, s_farVertices, s_farIndices, s_farScratch);
	return true;
}

bool renderer_init(bool newModel)
{
	if (!C3D_Init(COMMAND_BUFFER))
		return false;
	s_c3d = true;
	s_antiAlias = F3DS_AA_OFF;
	const bool target = target_set(s_antiAlias);
	s_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
	if (!target || !s_dvlb || !buffers_init() || !textures_init() ||
	    !meshes_build(&s_meshes, s_static, F3DS_MESH_CAPACITY) ||
	    !(s_romfs = R_SUCCEEDED(romfsInit()), s_treesReady = trees_load(), flora_load() && stream_buffers_init())) {
		renderer_exit();
		return false;
	}
	shine_init();
	shaderProgramInit(&s_program);
	shaderProgramSetVsh(&s_program, &s_dvlb->DVLE[0]);
	C3D_BindProgram(&s_program);
	s_loc = (Locations){ location("mvp"), location("tint"), location("sunDir"), location("sunCol"),
		location("ambCol"), location("upDir"), location("sideDir"), location("eye"),
		location("uvScale"), location("shadowOff"), location("hemi"), location("refl"), location("fog"),
		location("reflective"), location("shadowPass"), location("cel"),
		location("glossy"), location("detail"), location("wind"), location("windy") };

	C3D_AttrInfo *attr = C3D_GetAttrInfo();
	AttrInfo_Init(attr);
	AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
	AttrInfo_AddLoader(attr, 1, GPU_SHORT, 2);
	AttrInfo_AddLoader(attr, 2, GPU_BYTE, 4);
	AttrInfo_AddLoader(attr, 3, GPU_UNSIGNED_BYTE, 4);

	worker_start(newModel);
	s_fpsLimit = 0;
	hd_alloc();
	return true;
}

void renderer_exit(void)
{
	hd_free();
	if (s_romfs) {
		romfsExit();
		s_romfs = false;
	}
	if (s_treesReady) {
		C3D_TexDelete(&s_treeTex);
		s_treesReady = false;
		s_scene.trees = NULL;
	}
	if (s_scene.flora) {
		C3D_TexDelete(&s_floraTex);
		s_scene.flora = NULL;
	}
	if (s_floraVertices) {
		linearFree(s_floraVertices);
		s_floraVertices = NULL;
	}
	if (s_treeVertices) {
		linearFree(s_treeVertices);
		s_treeVertices = NULL;
	}
	worker_stop();
	post_free();
	if (s_quad) {
		linearFree(s_quad);
		s_quad = NULL;
	}
	if (s_dvlb) {
		shaderProgramFree(&s_program);
		DVLB_Free(s_dvlb);
		s_dvlb = NULL;
	}
	for (int i = 0; i < s_textureCount; ++i)
		C3D_TexDelete(&s_textures[i]);
	s_textureCount = 0;
	void *linear[] = { s_static, s_streamVertices, s_farVertices, s_terrain[0], s_terrain[1], s_farIndices,
		s_scene.fx };
	for (unsigned i = 0; i < sizeof(linear) / sizeof(linear[0]); ++i)
		if (linear[i])
			linearFree(linear[i]);
	s_static = s_streamVertices = s_farVertices = NULL;
	s_terrain[0] = s_terrain[1] = s_farIndices = NULL;
	s_scene.fx = NULL;
	s_scene.fxCapacity = 0;
	free(s_farScratch);
	free(s_stream);
	s_farScratch = NULL;
	s_stream = NULL;
	if (s_target) {
		C3D_RenderTargetDelete(s_target);
		s_target = NULL;
	}
	if (s_c3d) {
		C3D_Fini();
		s_c3d = false;
	}
}
