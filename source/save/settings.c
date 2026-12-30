#include "settings.h"
#include "camera.h"
#include "save_io.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define SETTINGS_MAGIC 0x46334453u
#define SETTINGS_VERSION 31u
/* Versions 3 to 5 are the same record without the fields added since. */
#define SETTINGS_V3_SIZE offsetof(F3DSSettings, worldSeed)
#define SETTINGS_V4_SIZE offsetof(F3DSSettings, esc)
#define SETTINGS_V5_SIZE offsetof(F3DSSettings, lodNear)
#define SETTINGS_V6_SIZE offsetof(F3DSSettings, weather)
#define SETTINGS_V7_SIZE offsetof(F3DSSettings, cameraEffects)
#define SETTINGS_V8_SIZE offsetof(F3DSSettings, haze)
#define SETTINGS_V9_SIZE offsetof(F3DSSettings, bodyDamage)
#define SETTINGS_V10_SIZE offsetof(F3DSSettings, dynamicLight)
#define SETTINGS_V11_SIZE offsetof(F3DSSettings, traffic)
#define SETTINGS_V12_SIZE offsetof(F3DSSettings, atmosphere)
#define SETTINGS_V13_SIZE offsetof(F3DSSettings, masterVolume)
#define SETTINGS_V14_SIZE offsetof(F3DSSettings, textureSharpness)
#define SETTINGS_V15_SIZE offsetof(F3DSSettings, guidance)
#define SETTINGS_V16_SIZE offsetof(F3DSSettings, lightning)
#define SETTINGS_V17_SIZE offsetof(F3DSSettings, treeDetail)
#define SETTINGS_V18_SIZE offsetof(F3DSSettings, grass)
#define SETTINGS_V19_SIZE offsetof(F3DSSettings, shadowSoft)
#define SETTINGS_V20_SIZE offsetof(F3DSSettings, postFx)
#define SETTINGS_V21_SIZE offsetof(F3DSSettings, speedFov)
#define SETTINGS_V22_SIZE offsetof(F3DSSettings, speedBlur)
#define SETTINGS_V23_SIZE offsetof(F3DSSettings, bloom)
#define SETTINGS_V24_SIZE offsetof(F3DSSettings, carShine)
#define SETTINGS_V25_SIZE offsetof(F3DSSettings, roadDetail)
#define SETTINGS_V26_SIZE offsetof(F3DSSettings, depthBlur)

/* On-disk layout written by the previous release. */
typedef struct {
	uint32_t magic, version;
	float steerSensitivity, deadzone;
	float chaseDistance, chaseHeight, recenterSpeed;
	int32_t fpsLimit, hudVisible;
	uint32_t keyThrottle, keyBrake, keyHandbrake, keyCamera;
	float orbitYaw, orbitPitch;
	int32_t cameraMode;
} SettingsV2;

void settings_defaults(F3DSSettings *s)
{
	memset(s, 0, sizeof(*s));
	input_config_defaults(&s->input);
	s->chaseDistance = 7.5f;
	s->chaseHeight = 2.8f;
	s->recenterSpeed = 2.5f;
	s->cameraMode = F3DS_CAM_CHASE;
	s->fpsLimit = 30;
	s->showHud = 1;
	s->showFps = 0;
	s->simProfile = F3DS_SIM_PERFORMANCE;
	s->abs = 1;
	s->tcs = 1;
	s->esc = 1;
	s->drawDistance = F3DS_DRAW_MEDIUM;
	s->shadows = 1;
	s->engineVolume = 0.8f;
	s->ambienceVolume = 0.6f;
	s->masterVolume = 1.0f;
	s->tyreVolume = 0.8f;
	s->windVolume = 0.6f;
	s->soundView = F3DS_SOUNDVIEW_AUTO;
	s->audioQuality = 1;
	s->textureSharpness = 1;
	s->guidance = 2;
	s->lightning = 1;
	s->treeDetail = 1;
	s->grass = 3;
	s->shadowSoft = 2;
	s->postFx = 1;
	s->speedFov = s->speedLines = s->speedShake = s->speedBlur = 2;
	s->bloom = 2;
	s->carShine = 2;
	s->roadDetail = 2;
	s->depthBlur = 1;
	s->colorGrade = 2;
	s->edgeSmooth = 1;
	s->treeNear = 36;
	s->treeMid = 140;
	s->hdTextures = 1;
	s->floraReach = 36;
	s->animals = 1;
	s->worldSeed = 2027;
	s->timeMode = F3DS_TIME_CYCLE;
	s->lodNear = 250;
	s->lodMid = 800;
	s->viewDistance = 3500;
	s->vegetation = 100;
	s->islandKm = WORLD_KM_DEFAULT;
	s->style = F3DS_STYLE_REAL;
	s->outlines = 1;
	s->antiAlias = F3DS_AA_X4;
	s->weather = F3DS_WEATHER_AUTO;
	s->cameraEffects = 1;
	s->haze = 2;
	s->reflections = 1;
	s->bodyDamage = 1;
	s->clouds = 2;
	s->dynamicLight = 2;
	s->atmosphere = 2;
	s->traffic = 1;
	s->raceOpponents = 3;
	s->raceLevel = 1;
}

static bool in_range(float v, float lo, float hi) { return isfinite(v) && v >= lo && v <= hi; }
static bool flag(int v) { return v == 0 || v == 1; }

bool settings_valid(const F3DSSettings *s)
{
	return input_config_valid(&s->input) &&
		in_range(s->chaseDistance, 3.0f, 20.0f) && in_range(s->chaseHeight, 1.0f, 12.0f) &&
		in_range(s->recenterSpeed, 0.2f, 8.0f) &&
		(s->cameraMode >= 0 && s->cameraMode < F3DS_CAM_MODES) &&
		(s->fpsLimit == 30 || s->fpsLimit == 60) && flag(s->showHud) && flag(s->showFps) &&
		(s->simProfile == F3DS_SIM_PERFORMANCE || s->simProfile == F3DS_SIM_PRECISE) &&
		flag(s->abs) && flag(s->tcs) && flag(s->shadows) &&
		s->drawDistance >= 0 && s->drawDistance < F3DS_DRAW_COUNT &&
		in_range(s->engineVolume, 0.0f, 1.0f) && in_range(s->ambienceVolume, 0.0f, 1.0f) &&
		s->worldSeed >= 1 && s->worldSeed <= F3DS_SEED_MAX &&
		s->timeMode >= 0 && s->timeMode < F3DS_TIME_COUNT && flag(s->esc) &&
		s->lodNear >= F3DS_LOD_NEAR_MIN && s->lodNear <= F3DS_LOD_NEAR_MAX &&
		s->lodMid >= F3DS_LOD_MID_MIN && s->lodMid <= F3DS_LOD_MID_MAX &&
		s->viewDistance >= F3DS_VIEW_MIN && s->viewDistance <= F3DS_VIEW_MAX &&
		s->vegetation >= F3DS_VEGETATION_MIN && s->vegetation <= 100 &&
		s->islandKm >= WORLD_KM_MIN && s->islandKm <= WORLD_KM_SAVED_MAX &&
		s->style >= 0 && s->style < F3DS_STYLE_COUNT && flag(s->outlines) &&
		s->antiAlias >= 0 && s->antiAlias < F3DS_AA_COUNT &&
		s->weather >= 0 && s->weather < F3DS_WEATHER_COUNT && s->cameraEffects >= 0 && s->cameraEffects <= 2 &&
		s->haze >= 0 && s->haze < F3DS_HAZE_COUNT && (s->reflections == 0 || s->reflections == 1) &&
		(s->bodyDamage == 0 || s->bodyDamage == 1) && s->clouds >= 0 && s->clouds <= 2 &&
		s->dynamicLight >= 0 && s->dynamicLight <= 2 && s->traffic >= 0 && s->traffic <= 2 &&
		s->raceOpponents >= 1 && s->raceOpponents <= 5 && s->raceLevel >= 0 && s->raceLevel <= 2 &&
		s->atmosphere >= 0 && s->atmosphere <= 2 &&
		in_range(s->masterVolume, 0.0f, 1.0f) && in_range(s->tyreVolume, 0.0f, 1.0f) &&
		in_range(s->windVolume, 0.0f, 1.0f) && s->soundView >= 0 && s->soundView < F3DS_SOUNDVIEW_COUNT &&
		flag(s->audioQuality) && s->textureSharpness >= 0 && s->textureSharpness < F3DS_TEXSHARP_COUNT &&
		s->guidance >= 0 && s->guidance <= 2 &&
		s->lightning >= 0 && s->lightning <= 1 &&
		s->treeDetail >= 0 && s->treeDetail <= 2 &&
		s->grass >= 0 && s->grass <= 3 &&
		s->shadowSoft >= 0 && s->shadowSoft <= 3 &&
		s->postFx >= 0 && s->postFx <= 2 &&
		s->speedFov >= 0 && s->speedFov <= 3 && s->speedLines >= 0 && s->speedLines <= 3 &&
		s->speedShake >= 0 && s->speedShake <= 3 && s->speedBlur >= 0 && s->speedBlur <= 3 &&
		s->bloom >= 0 && s->bloom <= 3 &&
		s->carShine >= 0 && s->carShine <= 3 && s->roadDetail >= 0 && s->roadDetail <= 3 &&
		s->depthBlur >= 0 && s->depthBlur <= 3 && s->colorGrade >= 0 && s->colorGrade <= 3 &&
		s->edgeSmooth >= 0 && s->edgeSmooth <= 2 &&
		s->treeNear >= 12 && s->treeNear <= 80 && s->treeMid >= 60 && s->treeMid <= 300 &&
		s->hdTextures >= 0 && s->hdTextures <= 1 &&
		s->floraReach >= 16 && s->floraReach <= 64 && flag(s->animals);
}

static bool valid_payload(const void *p) { return settings_valid(p); }

/* The distances that the three presets of the older versions stood for. */
static void distances_from_preset(F3DSSettings *s)
{
	static const int mid[F3DS_DRAW_COUNT] = { 300, 450, 625 };
	static const int view[F3DS_DRAW_COUNT] = { 1400, 2200, 3000 };
	if (s->drawDistance < 0 || s->drawDistance >= F3DS_DRAW_COUNT)
		return;
	s->lodMid = mid[s->drawDistance];
	s->viewDistance = view[s->drawDistance];
}

/* An older record is a prefix of the current one: the rest keeps defaults. */
static void upgrade(F3DSSettings *s, const void *payload, size_t size)
{
	settings_defaults(s);
	memcpy(s, payload, size);
	distances_from_preset(s);
}

static bool valid_v3(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V3_SIZE);
	return settings_valid(&s);
}

static bool valid_v4(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V4_SIZE);
	return settings_valid(&s);
}

static bool valid_v5(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V5_SIZE);
	return settings_valid(&s);
}

static bool valid_v26(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V26_SIZE);
	return settings_valid(&s);
}

static bool migrate_v26(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V26_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 26u, old, sizeof(old), valid_v26))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v25(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V25_SIZE);
	return settings_valid(&s);
}

static bool migrate_v25(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V25_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 25u, old, sizeof(old), valid_v25))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v24(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V24_SIZE);
	return settings_valid(&s);
}

static bool migrate_v24(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V24_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 24u, old, sizeof(old), valid_v24))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v23(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V23_SIZE);
	return settings_valid(&s);
}

static bool migrate_v23(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V23_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 23u, old, sizeof(old), valid_v23))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v22(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V22_SIZE);
	return settings_valid(&s);
}

static bool migrate_v22(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V22_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 22u, old, sizeof(old), valid_v22))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v21(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V21_SIZE);
	return settings_valid(&s);
}

static bool migrate_v21(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V21_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 21u, old, sizeof(old), valid_v21))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v20(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V20_SIZE);
	return settings_valid(&s);
}

static bool migrate_v20(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V20_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 20u, old, sizeof(old), valid_v20))
		return false;
	upgrade(s, old, sizeof(old));
	s->style = F3DS_STYLE_REAL;
	return true;
}

static bool valid_v19(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V19_SIZE);
	return settings_valid(&s);
}

static bool migrate_v19(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V19_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 19u, old, sizeof(old), valid_v19))
		return false;
	upgrade(s, old, sizeof(old));
	s->style = F3DS_STYLE_REAL; /* the realistic look is the default from here on */
	return true;
}

static bool valid_v18(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V18_SIZE);
	return settings_valid(&s);
}

static bool migrate_v18(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V18_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 18u, old, sizeof(old), valid_v18))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v17(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V17_SIZE);
	return settings_valid(&s);
}

static bool migrate_v17(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V17_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 17u, old, sizeof(old), valid_v17))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v16(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V16_SIZE);
	return settings_valid(&s);
}

static bool migrate_v16(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V16_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 16u, old, sizeof(old), valid_v16))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v15(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V15_SIZE);
	return settings_valid(&s);
}

static bool migrate_v15(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V15_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 15u, old, sizeof(old), valid_v15))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v14(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V14_SIZE);
	return settings_valid(&s);
}

static bool migrate_v14(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V14_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 14u, old, sizeof(old), valid_v14))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v13(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V13_SIZE);
	return settings_valid(&s);
}

static bool migrate_v13(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V13_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 13u, old, sizeof(old), valid_v13))
		return false;
	upgrade(s, old, sizeof(old));
	/* Before the split, one volume covered the tyres, the wind, the rain and the nature. */
	s->tyreVolume = s->windVolume = s->ambienceVolume;
	return true;
}

static bool valid_v12(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V12_SIZE);
	return settings_valid(&s);
}

static bool migrate_v12(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V12_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 12u, old, sizeof(old), valid_v12))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v11(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V11_SIZE);
	return settings_valid(&s);
}

static bool migrate_v11(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V11_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 11u, old, sizeof(old), valid_v11))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v10(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V10_SIZE);
	return settings_valid(&s);
}

static bool migrate_v10(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V10_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 10u, old, sizeof(old), valid_v10))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v9(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V9_SIZE);
	return settings_valid(&s);
}

static bool migrate_v9(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V9_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 9u, old, sizeof(old), valid_v9))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v8(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V8_SIZE);
	return settings_valid(&s);
}

static bool migrate_v8(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V8_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 8u, old, sizeof(old), valid_v8))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v7(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V7_SIZE);
	return settings_valid(&s);
}

static bool migrate_v7(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V7_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 7u, old, sizeof(old), valid_v7))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool valid_v6(const void *payload)
{
	F3DSSettings s;
	upgrade(&s, payload, SETTINGS_V6_SIZE);
	return settings_valid(&s);
}

static bool migrate_v6(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V6_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 6u, old, sizeof(old), valid_v6))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool migrate_v5(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V5_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 5u, old, sizeof(old), valid_v5))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool migrate_v4(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V4_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 4u, old, sizeof(old), valid_v4))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool migrate_v3(F3DSSettings *s, const char *path)
{
	uint8_t old[SETTINGS_V3_SIZE];
	if (!save_read(path, SETTINGS_MAGIC, 3u, old, sizeof(old), valid_v3))
		return false;
	upgrade(s, old, sizeof(old));
	return true;
}

static bool migrate_v2(F3DSSettings *s, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	SettingsV2 v;
	const bool read = fread(&v, sizeof(v), 1, f) == 1 && fgetc(f) == EOF;
	fclose(f);
	if (!read || v.magic != SETTINGS_MAGIC || v.version != 2u)
		return false;
	F3DSSettings out;
	settings_defaults(&out);
	out.input.steerSensitivity = v.steerSensitivity;
	out.input.deadzone = v.deadzone;
	/* Swap-based rebinding keeps the gear keys unique. */
	input_rebind(&out.input, F3DS_ACT_THROTTLE, v.keyThrottle);
	input_rebind(&out.input, F3DS_ACT_BRAKE, v.keyBrake);
	input_rebind(&out.input, F3DS_ACT_HANDBRAKE, v.keyHandbrake);
	input_rebind(&out.input, F3DS_ACT_CAMERA, v.keyCamera);
	out.chaseDistance = v.chaseDistance;
	out.chaseHeight = v.chaseHeight;
	out.recenterSpeed = v.recenterSpeed;
	out.cameraMode = v.cameraMode;
	out.fpsLimit = v.fpsLimit;
	out.showHud = v.hudVisible;
	if (!settings_valid(&out))
		return false;
	*s = out;
	return true;
}

/* Records older than 29: the crisp textures shimmered in the distance, so normal ones replace
 * them; the older defaults for edges and detail distances move up as they did in 28. */
static void sharpen(F3DSSettings *s)
{
	if (s->antiAlias == F3DS_AA_OFF)
		s->antiAlias = F3DS_AA_X4;
	if (s->textureSharpness == F3DS_TEXSHARP_COUNT - 1)
		s->textureSharpness = 1;
	if (s->depthBlur == 2)
		s->depthBlur = 1;
	if ((s->lodNear == 130 || s->lodNear == 250) && s->lodMid == 450 && s->viewDistance == 2200) {
		s->lodNear = 250;
		s->lodMid = 800;
		s->viewDistance = 3500;
	}
}

/* Before 31 the grass stopped at "dense"; those who had it get the thickest. */
static bool migrate_v30(F3DSSettings *s, const char *path)
{
	F3DSSettings old;
	settings_defaults(&old);
	const int32_t reach = old.floraReach, animals = old.animals;
	if (!save_read(path, SETTINGS_MAGIC, 30u, &old, offsetof(F3DSSettings, floraReach), NULL))
		return false;
	old.floraReach = reach;
	old.animals = animals;
	if (old.grass > 0)
		old.grass = 3;
	if (!settings_valid(&old))
		return false;
	*s = old;
	return true;
}

static bool migrate_v29(F3DSSettings *s, const char *path)
{
	F3DSSettings old;
	settings_defaults(&old);
	const int32_t near = old.treeNear, mid = old.treeMid;
	if (!save_read(path, SETTINGS_MAGIC, 29u, &old, offsetof(F3DSSettings, treeNear), NULL))
		return false;
	old.treeNear = near;
	old.treeMid = mid;
	if (!settings_valid(&old))
		return false;
	*s = old;
	return true;
}

static bool migrate_v28(F3DSSettings *s, const char *path)
{
	F3DSSettings old;
	settings_defaults(&old);
	const int32_t smooth = old.edgeSmooth;
	if (!save_read(path, SETTINGS_MAGIC, 28u, &old, offsetof(F3DSSettings, edgeSmooth), NULL))
		return false;
	old.edgeSmooth = smooth;
	if (!settings_valid(&old))
		return false;
	/* Version 28 had switched them to crisp itself. */
	if (old.textureSharpness == F3DS_TEXSHARP_COUNT - 1)
		old.textureSharpness = 1;
	*s = old;
	return true;
}

static bool migrate_v27(F3DSSettings *s, const char *path)
{
	F3DSSettings old;
	settings_defaults(&old);
	const int32_t smooth = old.edgeSmooth;
	if (!save_read(path, SETTINGS_MAGIC, 27u, &old, offsetof(F3DSSettings, edgeSmooth), NULL))
		return false;
	old.edgeSmooth = smooth;
	if (!settings_valid(&old))
		return false;
	*s = old;
	return true;
}

bool settings_load(F3DSSettings *s, const char *path)
{
	if (save_read(path, SETTINGS_MAGIC, SETTINGS_VERSION, s, sizeof(*s), valid_payload))
		return true;
	if (migrate_v30(s, path) || migrate_v29(s, path) || migrate_v28(s, path))
		return true;
	if (!(migrate_v27(s, path) || migrate_v26(s, path) || migrate_v25(s, path) || migrate_v24(s, path) || migrate_v23(s, path) || migrate_v22(s, path) || migrate_v21(s, path) || migrate_v20(s, path) || migrate_v19(s, path) || migrate_v18(s, path) || migrate_v17(s, path) || migrate_v16(s, path) || migrate_v15(s, path) || migrate_v14(s, path) || migrate_v13(s, path) || migrate_v12(s, path) || migrate_v11(s, path) || migrate_v10(s, path) || migrate_v9(s, path) || migrate_v8(s, path) || migrate_v7(s, path) || migrate_v6(s, path) || migrate_v5(s, path) || migrate_v4(s, path) || migrate_v3(s, path) || migrate_v2(s, path)))
		return false;
	sharpen(s);
	return true;
}

bool settings_save(const F3DSSettings *s, const char *path)
{
	return save_write(path, SETTINGS_MAGIC, SETTINGS_VERSION, s, sizeof(*s), valid_payload);
}

float settings_sim_dt(const F3DSSettings *s)
{
	return s->simProfile == F3DS_SIM_PRECISE ? 1.0f / 120.0f : 1.0f / 60.0f;
}

float settings_hour(int timeMode)
{
	static const float hour[F3DS_TIME_COUNT] = { 13.0f, 8.0f, 13.0f, 16.8f, 23.0f };
	return hour[(unsigned)timeMode < F3DS_TIME_COUNT ? timeMode : 0];
}

enum {
	ITEM_VIEW, ITEM_DISTANCE, ITEM_HEIGHT, ITEM_RECENTER, ITEM_SENSITIVITY, ITEM_DEADZONE, ITEM_CAMFX,
	ITEM_BIND_FIRST,
	ITEM_AIDS = ITEM_BIND_FIRST + F3DS_ACT_COUNT, ITEM_SIM, ITEM_FPSLIMIT, ITEM_FPS,
	ITEM_HUD, ITEM_PROFILE, ITEM_STYLE, ITEM_OUTLINES, ITEM_ANTIALIAS, ITEM_LOD_NEAR, ITEM_LOD_MID, ITEM_VIEW_DISTANCE, ITEM_VEGETATION, ITEM_SHADOWS, ITEM_HAZE, ITEM_REFLECTIONS, ITEM_CLOUDS, ITEM_DAMAGE, ITEM_DYNLIGHT, ITEM_ATMOSPHERE, ITEM_TRAFFIC, ITEM_TIME, ITEM_WEATHER, ITEM_MASTER_VOLUME, ITEM_ENGINE_VOLUME, ITEM_TYRE_VOLUME, ITEM_WIND_VOLUME, ITEM_AMBIENCE_VOLUME, ITEM_SOUND_VIEW, ITEM_AUDIO_QUALITY, ITEM_TEXSHARP, ITEM_GUIDE, ITEM_LIGHTNING, ITEM_TREES, ITEM_GRASS, ITEM_SHADOWSOFT, ITEM_POSTFX, ITEM_SPEEDFOV, ITEM_SPEEDLINES, ITEM_SPEEDSHAKE, ITEM_SPEEDBLUR, ITEM_BLOOM, ITEM_CARSHINE, ITEM_ROADDETAIL, ITEM_DEPTHBLUR, ITEM_GRADE, ITEM_SMOOTH, ITEM_TREE_NEAR, ITEM_TREE_MID, ITEM_HDTEX, ITEM_FLORA_REACH, ITEM_ANIMALS, ITEM_COUNT
};

int settings_item_count(void) { return ITEM_COUNT; }

/* ------------------------------------------------------------------ pages -- */

static const char *const PAGE_NAME[F3DS_SPAGE_COUNT] = {
	"Conduite", "Commandes", "Caméra", "Graphismes", "Distances et détail", "Monde", "Son", "Affichage",
};
static const char *const PAGE_HELP[F3DS_SPAGE_COUNT] = {
	"Aides, simulation, direction", "Touches de la manette", "Vue, distance, effets",
	"Style, ombres, lumière, brume", "Détail, vue, végétation", "Heure et météo",
	"Volumes, écoute, qualité", "HUD, FPS, limiteur",
};

const char *settings_page_name(int page)
{
	return (unsigned)page < F3DS_SPAGE_COUNT ? PAGE_NAME[page] : "";
}

const char *settings_page_help(int page)
{
	return (unsigned)page < F3DS_SPAGE_COUNT ? PAGE_HELP[page] : "";
}

static const int PAGE_DRIVING[] = { ITEM_AIDS, ITEM_SIM, ITEM_SENSITIVITY, ITEM_DEADZONE, ITEM_TRAFFIC, ITEM_GUIDE };
static const int PAGE_CAMERA[] = { ITEM_VIEW, ITEM_DISTANCE, ITEM_HEIGHT, ITEM_RECENTER, ITEM_CAMFX, ITEM_SPEEDFOV, ITEM_SPEEDLINES, ITEM_SPEEDBLUR, ITEM_SPEEDSHAKE };
static const int PAGE_GRAPHICS[] = { ITEM_PROFILE, ITEM_STYLE, ITEM_OUTLINES, ITEM_ANTIALIAS, ITEM_SHADOWS, ITEM_SHADOWSOFT,
	ITEM_REFLECTIONS, ITEM_CLOUDS, ITEM_DAMAGE, ITEM_DYNLIGHT, ITEM_ATMOSPHERE, ITEM_HAZE, ITEM_TEXSHARP, ITEM_POSTFX, ITEM_BLOOM, ITEM_CARSHINE, ITEM_ROADDETAIL, ITEM_DEPTHBLUR, ITEM_GRADE, ITEM_SMOOTH, ITEM_HDTEX };
static const int PAGE_DISTANCE[] = { ITEM_LOD_NEAR, ITEM_LOD_MID, ITEM_VIEW_DISTANCE, ITEM_VEGETATION, ITEM_TREES, ITEM_TREE_NEAR, ITEM_TREE_MID, ITEM_GRASS, ITEM_FLORA_REACH, ITEM_ANIMALS };
static const int PAGE_WORLD[] = { ITEM_TIME, ITEM_WEATHER, ITEM_LIGHTNING };
static const int PAGE_SOUND[] = { ITEM_MASTER_VOLUME, ITEM_ENGINE_VOLUME, ITEM_TYRE_VOLUME, ITEM_WIND_VOLUME,
	ITEM_AMBIENCE_VOLUME, ITEM_SOUND_VIEW, ITEM_AUDIO_QUALITY };
static const int PAGE_DISPLAY[] = { ITEM_HUD, ITEM_FPS, ITEM_FPSLIMIT };
#define COUNT_OF(a) ((int)(sizeof(a) / sizeof((a)[0])))

int settings_page_size(int page)
{
	switch (page) {
	case F3DS_SPAGE_DRIVING: return COUNT_OF(PAGE_DRIVING);
	case F3DS_SPAGE_CONTROLS: return F3DS_ACT_COUNT;
	case F3DS_SPAGE_CAMERA: return COUNT_OF(PAGE_CAMERA);
	case F3DS_SPAGE_GRAPHICS: return COUNT_OF(PAGE_GRAPHICS);
	case F3DS_SPAGE_DISTANCE: return COUNT_OF(PAGE_DISTANCE);
	case F3DS_SPAGE_WORLD: return COUNT_OF(PAGE_WORLD);
	case F3DS_SPAGE_SOUND: return COUNT_OF(PAGE_SOUND);
	case F3DS_SPAGE_DISPLAY: return COUNT_OF(PAGE_DISPLAY);
	default: return 0;
	}
}

int settings_page_item(int page, int row)
{
	if (row < 0 || row >= settings_page_size(page))
		return -1;
	switch (page) {
	case F3DS_SPAGE_DRIVING: return PAGE_DRIVING[row];
	case F3DS_SPAGE_CONTROLS: return ITEM_BIND_FIRST + row;
	case F3DS_SPAGE_CAMERA: return PAGE_CAMERA[row];
	case F3DS_SPAGE_GRAPHICS: return PAGE_GRAPHICS[row];
	case F3DS_SPAGE_DISTANCE: return PAGE_DISTANCE[row];
	case F3DS_SPAGE_WORLD: return PAGE_WORLD[row];
	case F3DS_SPAGE_SOUND: return PAGE_SOUND[row];
	default: return PAGE_DISPLAY[row];
	}
}

int settings_item_row(int page, int item)
{
	for (int r = 0; r < settings_page_size(page); ++r)
		if (settings_page_item(page, r) == item)
			return r;
	return -1;
}

const char *settings_item_help(int item)
{
	if (item >= ITEM_BIND_FIRST && item < ITEM_BIND_FIRST + F3DS_ACT_COUNT)
		return "A, puis la touche voulue";
	switch (item) {
	case ITEM_VIEW: return "Extérieure ou dans l'habitacle";
	case ITEM_DISTANCE: return "Recul de la caméra extérieure";
	case ITEM_HEIGHT: return "Hauteur de la caméra extérieure";
	case ITEM_RECENTER: return "Retour derrière la voiture";
	case ITEM_SENSITIVITY: return "Force de la direction au stick";
	case ITEM_DEADZONE: return "Course du stick sans effet";
	case ITEM_CAMFX: return "Vitesse, bosses, poids";
	case ITEM_AIDS: return "ABS, antipatinage, stabilité";
	case ITEM_SIM: return "Précise : plus fidèle, plus lourde";
	case ITEM_FPSLIMIT: return "30 : plus stable, 60 : plus fluide";
	case ITEM_FPS: return "Affiche les images par seconde";
	case ITEM_HUD: return "Cadran, carte et infos de conduite";
	case ITEM_PROFILE: return "Qualité ou performance en un geste";
	case ITEM_STYLE: return "BD marqué ou réaliste";
	case ITEM_OUTLINES: return "Contours noirs du style BD";
	case ITEM_ANTIALIAS: return "Lisse les bords, coûte du calcul";
	case ITEM_LOD_NEAR: return "Distance du détail maximal";
	case ITEM_LOD_MID: return "Distance du détail simplifié";
	case ITEM_VIEW_DISTANCE: return "Où commence le lointain";
	case ITEM_VEGETATION: return "Part des plantes dessinées";
	case ITEM_SHADOWS: return "Ombres des voitures et du décor";
	case ITEM_HAZE: return "Voile de l'air au loin";
	case ITEM_REFLECTIONS: return "Ciel sur route mouillée, peinture";
	case ITEM_CLOUDS: return "Nombre de couches de nuages";
	case ITEM_DAMAGE: return "Carrosserie froissée après un choc";
	case ITEM_DYNLIGHT: return "Soleil et lampes dynamiques";
	case ITEM_ATMOSPHERE: return "Couleurs, halo du soleil, rayons";
	case ITEM_TRAFFIC: return "Trafic sur les routes";
	case ITEM_TIME: return "Cycle jour/nuit ou heure fixe";
	case ITEM_WEATHER: return "Auto : averses de temps en temps";
	case ITEM_MASTER_VOLUME: return "Niveau de tous les sons";
	case ITEM_ENGINE_VOLUME: return "Moteur, turbo, échappement";
	case ITEM_TYRE_VOLUME: return "Roulage, crissement, chocs, boîte";
	case ITEM_WIND_VOLUME: return "Vent de la vitesse et pluie";
	case ITEM_AMBIENCE_VOLUME: return "Oiseaux, insectes, mer, ruisseau";
	case ITEM_SOUND_VIEW: return "Où se place l'oreille";
	case ITEM_AUDIO_QUALITY: return "Légère : moins de CPU";
	case ITEM_TEXSHARP: return "Douce : plus rapide, nette : fine";
	case ITEM_GUIDE: return "Vert, jaune, rouge selon la vitesse";
	case ITEM_LIGHTNING: return "Éclairs et tonnerre sous forte pluie";
	case ITEM_GRASS: return "Herbe haute, fleurs, fougères";
	case ITEM_SHADOWSOFT: return "Finesse du bord des ombres";
	case ITEM_POSTFX: return "Vignettage cinéma sur l'image";
	case ITEM_SPEEDFOV: return "Image plus large avec la vitesse";
	case ITEM_SPEEDLINES: return "Traînées sur les bords de l'image";
	case ITEM_SPEEDSHAKE: return "Caméra qui vibre à grande vitesse";
	case ITEM_SPEEDBLUR: return "Flou sur les bords à grande vitesse";
	case ITEM_BLOOM: return "Halo autour des lumières vives";
	case ITEM_CARSHINE: return "Éclat du soleil sur les voitures";
	case ITEM_ROADDETAIL: return "Grain, flaques et reflets de la route";
	case ITEM_DEPTHBLUR: return "Flou léger du lointain";
	case ITEM_GRADE: return "Couleurs de cinéma";
	case ITEM_SMOOTH: return "Adoucit les escaliers restants";
	case ITEM_TREES: return "Arbres en volume de près";
	case ITEM_TREE_NEAR: return "Modèles complets jusqu'ici";
	case ITEM_TREE_MID: return "Ensuite : image à plat";
	case ITEM_HDTEX: return "Sol et façades, lus sur la SD";
	case ITEM_FLORA_REACH: return "Herbe et fleurs jusqu'ici";
	case ITEM_ANIMALS: return "Troupeaux et oiseaux";
	default: return "";
	}
}


static const char *yes_no(int v) { return v ? "oui" : "non"; }

void settings_item_text(const F3DSSettings *s, int item, char *out, int size)
{
	F3DSAction a;
	if (settings_item_binding(item, &a)) {
		snprintf(out, size, "%s : %s", input_action_name(a), input_key_name(s->input.keys[a]));
		return;
	}
	switch (item) {
	case ITEM_VIEW: {
		static const char *const names[F3DS_CAM_MODES] = { "extérieure", "cockpit", "capot", "pare-chocs" };
		snprintf(out, size, "Vue : %s", names[(unsigned)s->cameraMode < F3DS_CAM_MODES ? s->cameraMode : 0]);
		break;
	}
	case ITEM_DISTANCE: snprintf(out, size, "Distance caméra : %.1f m", s->chaseDistance); break;
	case ITEM_HEIGHT: snprintf(out, size, "Hauteur caméra : %.2f m", s->chaseHeight); break;
	case ITEM_RECENTER: snprintf(out, size, "Vitesse de recentrage : %.1f", s->recenterSpeed); break;
	case ITEM_SENSITIVITY: snprintf(out, size, "Sensibilité direction : %.1f", s->input.steerSensitivity); break;
	case ITEM_DEADZONE: snprintf(out, size, "Zone morte : %.2f", s->input.deadzone); break;
	case ITEM_AIDS: snprintf(out, size, "Aides à la conduite..."); break;
	case ITEM_SIM: snprintf(out, size, "Simulation : %s", s->simProfile ? "précise 120 Hz" : "performance 60 Hz"); break;
	case ITEM_FPSLIMIT: snprintf(out, size, "Limiteur : %d FPS", (int)s->fpsLimit); break;
	case ITEM_FPS: snprintf(out, size, "Compteur FPS : %s", yes_no(s->showFps)); break;
	case ITEM_HUD: snprintf(out, size, "HUD : %s", s->showHud ? "visible" : "masqué"); break;
	case ITEM_PROFILE: {
		static const char *const names[F3DS_PROFILE_COUNT] = { "qualité", "performances", "maximum", "personnalisé" };
		snprintf(out, size, "Profil graphique : %s", names[settings_profile(s)]);
		break;
	}
	case ITEM_CAMFX: {
		static const char *const fx[3] = { "aucun", "normal", "fort" };
		snprintf(out, size, "Effets de caméra : %s", fx[(unsigned)s->cameraEffects <= 2 ? s->cameraEffects : 1]);
		break;
	}
	case ITEM_STYLE: snprintf(out, size, "Style : %s", s->style == F3DS_STYLE_CEL ? "cel shading (BD)" : "réaliste"); break;
	case ITEM_OUTLINES:
		if (s->style == F3DS_STYLE_CEL)
			snprintf(out, size, "Contours noirs : %s", yes_no(s->outlines));
		else
			snprintf(out, size, "Contours noirs : cel shading seul");
		break;
	case ITEM_ANTIALIAS: {
		static const char *const aa[F3DS_AA_COUNT] = { "non", "x2", "x4" };
		snprintf(out, size, "Anticrénelage : %s", aa[(unsigned)s->antiAlias < F3DS_AA_COUNT ? s->antiAlias : 0]);
		break;
	}
	case ITEM_LOD_NEAR: snprintf(out, size, "Détail proche : %d m", (int)s->lodNear); break;
	case ITEM_LOD_MID: snprintf(out, size, "Détail moyen : %d m", (int)s->lodMid); break;
	case ITEM_VIEW_DISTANCE: snprintf(out, size, "Distance de vue : %d m", (int)s->viewDistance); break;
	case ITEM_VEGETATION: snprintf(out, size, "Végétation : %d %%", (int)s->vegetation); break;
	case ITEM_SHADOWS: snprintf(out, size, "Ombres : %s", yes_no(s->shadows)); break;
	case ITEM_HAZE: {
		static const char *const names[F3DS_HAZE_COUNT] = { "aucune", "légère", "normale", "épaisse" };
		snprintf(out, size, "Brume atmosphérique : %s", names[(unsigned)s->haze < F3DS_HAZE_COUNT ? s->haze : 2]);
		break;
	}
	case ITEM_CLOUDS: {
		static const char *const names[3] = { "aucun", "une couche", "deux couches" };
		snprintf(out, size, "Nuages : %s", names[(unsigned)s->clouds <= 2 ? s->clouds : 2]);
		break;
	}
	case ITEM_DYNLIGHT: {
		static const char *const names[3] = { "désactivée", "simple", "complète" };
		snprintf(out, size, "Lumière dynamique : %s", names[(unsigned)s->dynamicLight <= 2 ? s->dynamicLight : 2]);
		break;
	}
	case ITEM_ATMOSPHERE: {
		static const char *const names[3] = { "simple", "riche", "maximale" };
		snprintf(out, size, "Ambiance : %s", names[(unsigned)s->atmosphere <= 2 ? s->atmosphere : 2]);
		break;
	}
	case ITEM_TRAFFIC: {
		static const char *const names[3] = { "aucun", "faible", "normal" };
		snprintf(out, size, "Trafic : %s", names[(unsigned)s->traffic <= 2 ? s->traffic : 1]);
		break;
	}
	case ITEM_DAMAGE: snprintf(out, size, "Carrosserie abîmée : %s", yes_no(s->bodyDamage)); break;
	case ITEM_REFLECTIONS: snprintf(out, size, "Reflets (route mouillée) : %s", yes_no(s->reflections)); break;
	case ITEM_TIME: {
		static const char *time[F3DS_TIME_COUNT] = { "cycle jour/nuit", "matin", "midi", "soir", "nuit" };
		snprintf(out, size, "Heure : %s", time[(unsigned)s->timeMode % F3DS_TIME_COUNT]);
		break;
	}
	case ITEM_WEATHER: {
		static const char *weather[F3DS_WEATHER_COUNT] = { "auto", "soleil", "pluie", "brouillard" };
		snprintf(out, size, "Météo : %s", weather[(unsigned)s->weather % F3DS_WEATHER_COUNT]);
		break;
	}
	case ITEM_MASTER_VOLUME: snprintf(out, size, "Volume général : %d %%", (int)lroundf(s->masterVolume * 100.0f)); break;
	case ITEM_ENGINE_VOLUME: snprintf(out, size, "Moteur : %d %%", (int)lroundf(s->engineVolume * 100.0f)); break;
	case ITEM_TYRE_VOLUME: snprintf(out, size, "Pneus et route : %d %%", (int)lroundf(s->tyreVolume * 100.0f)); break;
	case ITEM_WIND_VOLUME: snprintf(out, size, "Vent et pluie : %d %%", (int)lroundf(s->windVolume * 100.0f)); break;
	case ITEM_AMBIENCE_VOLUME: snprintf(out, size, "Nature et ville : %d %%", (int)lroundf(s->ambienceVolume * 100.0f)); break;
	case ITEM_SOUND_VIEW: {
		static const char *const names[F3DS_SOUNDVIEW_COUNT] = { "selon la caméra", "habitacle", "extérieur" };
		snprintf(out, size, "Écoute : %s", names[(unsigned)s->soundView < F3DS_SOUNDVIEW_COUNT ? s->soundView : 0]);
		break;
	}
	case ITEM_AUDIO_QUALITY: snprintf(out, size, "Qualité audio : %s", s->audioQuality ? "complète" : "légère"); break;
	case ITEM_GRASS: {
		static const char *const names[4] = { "non", "normale", "dense", "très dense" };
		snprintf(out, size, "Herbe : %s", names[(unsigned)s->grass < 4 ? s->grass : 1]);
		break;
	}
	case ITEM_FLORA_REACH:
		snprintf(out, size, "Portée de l'herbe : %d m", (int)s->floraReach);
		break;
	case ITEM_ANIMALS:
		snprintf(out, size, "Animaux : %s", s->animals ? "oui" : "non");
		break;
	case ITEM_TREE_NEAR:
		snprintf(out, size, "Arbres détaillés : %d m", (int)s->treeNear);
		break;
	case ITEM_TREE_MID:
		snprintf(out, size, "Arbres simplifiés : %d m", (int)s->treeMid);
		break;
	case ITEM_HDTEX:
		snprintf(out, size, "Textures HD : %s", s->hdTextures ? "oui" : "non");
		break;
	case ITEM_TREES: {
		static const char *const names[3] = { "route", "tous", "riches" };
		snprintf(out, size, "Arbres 3D : %s", names[(unsigned)s->treeDetail < 3 ? s->treeDetail : 1]);
		break;
	}
	case ITEM_SPEEDFOV: case ITEM_SPEEDLINES: case ITEM_SPEEDSHAKE: case ITEM_SPEEDBLUR: {
		static const char *const lv[4] = { "aucun", "léger", "normal", "fort" };
		const int v = item == ITEM_SPEEDFOV ? s->speedFov : item == ITEM_SPEEDLINES ? s->speedLines : item == ITEM_SPEEDBLUR ? s->speedBlur : s->speedShake;
		snprintf(out, size, "%s : %s", item == ITEM_SPEEDFOV ? "Champ de vision" :
			item == ITEM_SPEEDLINES ? "Traînées de vitesse" : item == ITEM_SPEEDBLUR ? "Flou de vitesse" : "Vibrations de vitesse", lv[(unsigned)v < 4 ? v : 2]);
		break;
	}
	case ITEM_BLOOM: {
		static const char *const lv[4] = { "aucun", "léger", "normal", "fort" };
		snprintf(out, size, "Halo lumineux : %s", lv[(unsigned)s->bloom < 4 ? s->bloom : 2]);
		break;
	}
	case ITEM_CARSHINE: {
		static const char *const lv[4] = { "simples", "légers", "normaux", "forts" };
		snprintf(out, size, "Reflets voitures : %s", lv[(unsigned)s->carShine < 4 ? s->carShine : 2]);
		break;
	}
	case ITEM_ROADDETAIL: {
		static const char *const lv[4] = { "simple", "légère", "normale", "forte" };
		snprintf(out, size, "Route détaillée : %s", lv[(unsigned)s->roadDetail < 4 ? s->roadDetail : 2]);
		break;
	}
	case ITEM_DEPTHBLUR: {
		static const char *const lv[4] = { "aucun", "léger", "normal", "fort" };
		snprintf(out, size, "Flou du lointain : %s", lv[(unsigned)s->depthBlur < 4 ? s->depthBlur : 2]);
		break;
	}
	case ITEM_GRADE: {
		static const char *const lv[4] = { "aucun", "léger", "normal", "fort" };
		snprintf(out, size, "Étalonnage cinéma : %s", lv[(unsigned)s->colorGrade < 4 ? s->colorGrade : 2]);
		break;
	}
	case ITEM_SMOOTH: {
		static const char *const lv[3] = { "aucun", "léger", "fort" };
		snprintf(out, size, "Lissage des bords : %s", lv[(unsigned)s->edgeSmooth < 3 ? s->edgeSmooth : 1]);
		break;
	}
	case ITEM_POSTFX: {
		static const char *const names[3] = { "aucun", "vignettage", "fort" };
		snprintf(out, size, "Effets d'image : %s", names[(unsigned)s->postFx < 3 ? s->postFx : 1]);
		break;
	}
	case ITEM_SHADOWSOFT: {
		static const char *const names[4] = { "net", "doux", "plus doux", "max" };
		snprintf(out, size, "Ombres douces : %s", names[(unsigned)s->shadowSoft < 4 ? s->shadowSoft : 2]);
		break;
	}
	case ITEM_LIGHTNING: snprintf(out, size, "Orages : %s", yes_no(s->lightning)); break;
	case ITEM_GUIDE: {
		static const char *const names[3] = { "aucun", "ligne", "ligne + flèche" };
		snprintf(out, size, "Guidage : %s", names[(unsigned)s->guidance < 3 ? s->guidance : 2]);
		break;
	}
	case ITEM_TEXSHARP: {
		static const char *const names[F3DS_TEXSHARP_COUNT] = { "douce", "normale", "nette" };
		snprintf(out, size, "Netteté des textures : %s", names[(unsigned)s->textureSharpness < F3DS_TEXSHARP_COUNT ? s->textureSharpness : 1]);
		break;
	}
	default: snprintf(out, size, "?"); break;
	}
}

bool settings_item_binding(int item, F3DSAction *action)
{
	if (item < ITEM_BIND_FIRST || item >= ITEM_BIND_FIRST + F3DS_ACT_COUNT)
		return false;
	if (action)
		*action = (F3DSAction)(item - ITEM_BIND_FIRST);
	return true;
}

static float step(float v, int dir, float inc, float lo, float hi)
{
	/* Snap to the step grid so repeated changes do not accumulate error. */
	return clampf(roundf((v + dir * inc) / inc) * inc, lo, hi);
}

static int whole(int32_t v, int dir, int inc, int lo, int hi)
{
	return (int)step((float)v, dir, (float)inc, (float)lo, (float)hi);
}

bool settings_adjust(F3DSSettings *s, int item, int dir)
{
	if (dir == 0)
		return false;
	dir = dir > 0 ? 1 : -1;
	switch (item) {
	case ITEM_VIEW: s->cameraMode = (s->cameraMode + F3DS_CAM_MODES + dir) % F3DS_CAM_MODES; break;
	case ITEM_DISTANCE: s->chaseDistance = step(s->chaseDistance, dir, 0.5f, 3.0f, 20.0f); break;
	case ITEM_HEIGHT: s->chaseHeight = step(s->chaseHeight, dir, 0.25f, 1.0f, 12.0f); break;
	case ITEM_RECENTER: s->recenterSpeed = step(s->recenterSpeed, dir, 0.2f, 0.2f, 8.0f); break;
	case ITEM_SENSITIVITY: s->input.steerSensitivity = step(s->input.steerSensitivity, dir, 0.1f, 0.1f, 3.0f); break;
	case ITEM_DEADZONE: s->input.deadzone = step(s->input.deadzone, dir, 0.02f, 0.0f, 0.5f); break;
	case ITEM_SIM: s->simProfile = !s->simProfile; break;
	case ITEM_FPSLIMIT: s->fpsLimit = s->fpsLimit == 30 ? 60 : 30; break;
	case ITEM_FPS: s->showFps = !s->showFps; break;
	case ITEM_HUD: s->showHud = !s->showHud; break;
	case ITEM_PROFILE: {
		const int now = settings_profile(s);
		/* Performance, quality, maximum, round again; a custom mix starts from a clean preset. */
		static const int order[3] = { F3DS_PROFILE_PERFORMANCE, F3DS_PROFILE_QUALITY, F3DS_PROFILE_MAXIMUM };
		int at = -1;
		for (int k = 0; k < 3; ++k)
			if (order[k] == now)
				at = k;
		settings_apply_profile(s, at < 0 ? (dir > 0 ? F3DS_PROFILE_QUALITY : F3DS_PROFILE_PERFORMANCE) :
			order[(at + dir + 3) % 3]);
		break;
	}
	case ITEM_CAMFX: s->cameraEffects = (s->cameraEffects + dir + 3) % 3; break;
	case ITEM_STYLE: s->style = (s->style + dir + F3DS_STYLE_COUNT) % F3DS_STYLE_COUNT; break;
	case ITEM_OUTLINES:
		if (s->style != F3DS_STYLE_CEL)
			return false;
		s->outlines = !s->outlines;
		break;
	case ITEM_ANTIALIAS: s->antiAlias = (s->antiAlias + dir + F3DS_AA_COUNT) % F3DS_AA_COUNT; break;
	/* The detailed distance never passes the simple one: each pushes the
	 * other along. */
	case ITEM_LOD_NEAR:
		s->lodNear = whole(s->lodNear, dir, F3DS_LOD_NEAR_STEP, F3DS_LOD_NEAR_MIN, F3DS_LOD_NEAR_MAX);
		if (s->lodMid < s->lodNear)
			s->lodMid = (s->lodNear + F3DS_LOD_MID_STEP - 1) / F3DS_LOD_MID_STEP * F3DS_LOD_MID_STEP;
		break;
	case ITEM_LOD_MID:
		s->lodMid = whole(s->lodMid, dir, F3DS_LOD_MID_STEP, F3DS_LOD_MID_MIN, F3DS_LOD_MID_MAX);
		if (s->lodNear > s->lodMid)
			s->lodNear = s->lodMid / F3DS_LOD_NEAR_STEP * F3DS_LOD_NEAR_STEP;
		break;
	case ITEM_VIEW_DISTANCE:
		s->viewDistance = whole(s->viewDistance, dir, F3DS_VIEW_STEP, F3DS_VIEW_MIN, F3DS_VIEW_MAX);
		break;
	case ITEM_VEGETATION:
		s->vegetation = whole(s->vegetation, dir, F3DS_VEGETATION_STEP, F3DS_VEGETATION_MIN, 100);
		break;
	case ITEM_SHADOWS: s->shadows = !s->shadows; break;
	case ITEM_HAZE: s->haze = (s->haze + dir + F3DS_HAZE_COUNT) % F3DS_HAZE_COUNT; break;
	case ITEM_REFLECTIONS: s->reflections = !s->reflections; break;
	case ITEM_CLOUDS: s->clouds = (s->clouds + dir + 3) % 3; break;
	case ITEM_DAMAGE: s->bodyDamage = !s->bodyDamage; break;
	case ITEM_DYNLIGHT: s->dynamicLight = (s->dynamicLight + dir + 3) % 3; break;
	case ITEM_ATMOSPHERE: s->atmosphere = (s->atmosphere + dir + 3) % 3; break;
	case ITEM_TRAFFIC: s->traffic = (s->traffic + dir + 3) % 3; break;
	case ITEM_WEATHER: s->weather = (s->weather + dir + F3DS_WEATHER_COUNT) % F3DS_WEATHER_COUNT; break;
	case ITEM_TIME: s->timeMode = (s->timeMode + dir + F3DS_TIME_COUNT) % F3DS_TIME_COUNT; break;
	case ITEM_ENGINE_VOLUME: s->engineVolume = step(s->engineVolume, dir, 0.1f, 0.0f, 1.0f); break;
	case ITEM_AMBIENCE_VOLUME: s->ambienceVolume = step(s->ambienceVolume, dir, 0.1f, 0.0f, 1.0f); break;
	case ITEM_MASTER_VOLUME: s->masterVolume = step(s->masterVolume, dir, 0.1f, 0.0f, 1.0f); break;
	case ITEM_TYRE_VOLUME: s->tyreVolume = step(s->tyreVolume, dir, 0.1f, 0.0f, 1.0f); break;
	case ITEM_WIND_VOLUME: s->windVolume = step(s->windVolume, dir, 0.1f, 0.0f, 1.0f); break;
	case ITEM_SOUND_VIEW: s->soundView = (s->soundView + dir + F3DS_SOUNDVIEW_COUNT) % F3DS_SOUNDVIEW_COUNT; break;
	case ITEM_AUDIO_QUALITY: s->audioQuality = !s->audioQuality; break;
	case ITEM_GUIDE: s->guidance = (s->guidance + dir + 3) % 3; break;
	case ITEM_LIGHTNING: s->lightning = !s->lightning; break;
	case ITEM_GRASS: s->grass = (s->grass + dir + 4) % 4; break;
	case ITEM_ANIMALS: s->animals = !s->animals; break;
	case ITEM_FLORA_REACH: {
		const int32_t v = s->floraReach + 4 * dir;
		s->floraReach = v < 16 ? 16 : v > 64 ? 64 : v;
		break;
	}
	case ITEM_SHADOWSOFT: s->shadowSoft = (s->shadowSoft + dir + 4) % 4; break;
	case ITEM_POSTFX: s->postFx = (s->postFx + dir + 3) % 3; break;
	case ITEM_BLOOM: s->bloom = (s->bloom + dir + 4) % 4; break;
	case ITEM_CARSHINE: s->carShine = (s->carShine + dir + 4) % 4; break;
	case ITEM_ROADDETAIL: s->roadDetail = (s->roadDetail + dir + 4) % 4; break;
	case ITEM_DEPTHBLUR: s->depthBlur = (s->depthBlur + dir + 4) % 4; break;
	case ITEM_GRADE: s->colorGrade = (s->colorGrade + dir + 4) % 4; break;
	case ITEM_SMOOTH: s->edgeSmooth = (s->edgeSmooth + dir + 3) % 3; break;
	case ITEM_SPEEDFOV: s->speedFov = (s->speedFov + dir + 4) % 4; break;
	case ITEM_SPEEDLINES: s->speedLines = (s->speedLines + dir + 4) % 4; break;
	case ITEM_SPEEDSHAKE: s->speedShake = (s->speedShake + dir + 4) % 4; break;
	case ITEM_SPEEDBLUR: s->speedBlur = (s->speedBlur + dir + 4) % 4; break;
	case ITEM_TREES: s->treeDetail = (s->treeDetail + dir + 3) % 3; break;
	case ITEM_HDTEX: s->hdTextures = !s->hdTextures; break;
	case ITEM_TREE_NEAR: {
		const int32_t v = s->treeNear + 4 * dir;
		s->treeNear = v < 12 ? 12 : v > 80 ? 80 : v;
		break;
	}
	case ITEM_TREE_MID: {
		const int32_t v = s->treeMid + 20 * dir;
		s->treeMid = v < 60 ? 60 : v > 300 ? 300 : v;
		break;
	}
	case ITEM_TEXSHARP: s->textureSharpness = (s->textureSharpness + dir + F3DS_TEXSHARP_COUNT) % F3DS_TEXSHARP_COUNT; break;
	default: return false;
	}
	return true;
}

bool settings_item_aids(int item) { return item == ITEM_AIDS; }

void settings_aid_text(const F3DSSettings *s, int aid, char *out, int size)
{
	switch (aid) {
	case F3DS_AID_ABS: snprintf(out, size, "ABS : %s", yes_no(s->abs)); break;
	case F3DS_AID_TCS: snprintf(out, size, "Antipatinage (TCS) : %s", yes_no(s->tcs)); break;
	case F3DS_AID_ESC: snprintf(out, size, "Stabilité (ESC) : %s", yes_no(s->esc)); break;
	default: snprintf(out, size, "?"); break;
	}
}

const char *settings_aid_help(int aid)
{
	switch (aid) {
	case F3DS_AID_ABS: return "Dose le frein des roues qui bloquent.";
	case F3DS_AID_TCS: return "Réduit le couple si ça patine.";
	case F3DS_AID_ESC: return "Coupe du couple moteur, sans frein.";
	default: return "";
	}
}

bool settings_aid_toggle(F3DSSettings *s, int aid)
{
	switch (aid) {
	case F3DS_AID_ABS: s->abs = !s->abs; break;
	case F3DS_AID_TCS: s->tcs = !s->tcs; break;
	case F3DS_AID_ESC: s->esc = !s->esc; break;
	default: return false;
	}
	return true;
}

/* The display settings of each profile; the rest is the player's. */
static const struct {
	int lodNear, lodMid, view, vegetation, shadows, antiAlias, outlines;
} PRESET[3] = {
	{ 250, 800, 3500, 100, 1, F3DS_AA_X2, 1 },  /* quality */
	{ 120, 350, 1600, 50, 0, F3DS_AA_OFF, 1 },  /* performance */
	{ F3DS_LOD_NEAR_MAX, F3DS_LOD_MID_MAX, F3DS_VIEW_MAX, 100, 1, F3DS_AA_X4, 1 },  /* maximum */
};

int settings_profile(const F3DSSettings *s)
{
	for (int p = 0; p < 3; ++p)
		if (s->lodNear == PRESET[p].lodNear && s->lodMid == PRESET[p].lodMid &&
			s->viewDistance == PRESET[p].view && s->vegetation == PRESET[p].vegetation &&
			s->shadows == PRESET[p].shadows && s->antiAlias == PRESET[p].antiAlias &&
			s->outlines == PRESET[p].outlines)
			return p;
	return F3DS_PROFILE_CUSTOM;
}

void settings_apply_profile(F3DSSettings *s, int profile)
{
	if (profile < 0 || profile > 2)
		return;
	s->lodNear = PRESET[profile].lodNear;
	s->lodMid = PRESET[profile].lodMid;
	s->viewDistance = PRESET[profile].view;
	s->vegetation = PRESET[profile].vegetation;
	s->shadows = PRESET[profile].shadows;
	s->antiAlias = PRESET[profile].antiAlias;
	s->outlines = PRESET[profile].outlines;
	/* The plants follow the profile too. */
	s->grass = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->floraReach = profile == F3DS_PROFILE_MAXIMUM ? 48 : profile == F3DS_PROFILE_QUALITY ? 36 : 24;
	s->animals = profile != F3DS_PROFILE_PERFORMANCE;
	s->treeDetail = profile == F3DS_PROFILE_MAXIMUM ? 2 : profile == F3DS_PROFILE_QUALITY ? 1 : 0;
	s->shadowSoft = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 1;
	s->postFx = profile == F3DS_PROFILE_MAXIMUM ? 2 : profile == F3DS_PROFILE_QUALITY ? 1 : 0;
	s->bloom = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->carShine = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->roadDetail = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->depthBlur = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->colorGrade = profile == F3DS_PROFILE_MAXIMUM ? 3 : profile == F3DS_PROFILE_QUALITY ? 2 : 0;
	s->edgeSmooth = profile == F3DS_PROFILE_PERFORMANCE ? 0 : 1;
	s->hdTextures = profile != F3DS_PROFILE_PERFORMANCE;
	s->treeNear = profile == F3DS_PROFILE_MAXIMUM ? 48 : profile == F3DS_PROFILE_QUALITY ? 36 : 24;
	s->treeMid = profile == F3DS_PROFILE_MAXIMUM ? 200 : profile == F3DS_PROFILE_QUALITY ? 140 : 80;
	if (profile != F3DS_PROFILE_PERFORMANCE)
		s->style = F3DS_STYLE_REAL; /* Forza Horizon look; cel shading stays a choice in the style item */
	if (profile == F3DS_PROFILE_MAXIMUM) {
		/* Quality over a steady frame rate: all the fine detail on. */
		s->textureSharpness = F3DS_TEXSHARP_COUNT - 1;
		s->reflections = 1;
		s->clouds = 2;
		s->dynamicLight = 2;
		s->atmosphere = 2;
		s->haze = 2;
		s->audioQuality = 1;
		s->fpsLimit = 30;
	}
}

float settings_camera_strength(const F3DSSettings *s)
{
	static const float strength[3] = { 0.0f, 0.7f, 1.0f };
	return strength[(unsigned)s->cameraEffects <= 2 ? s->cameraEffects : 1];
}

float settings_speed_scale(int level)
{
	static const float scale[4] = { 0.0f, 0.6f, 1.0f, 1.5f };
	return scale[(unsigned)level < 4 ? level : 2];
}

float settings_texture_bias(const F3DSSettings *s)
{
	static const float bias[F3DS_TEXSHARP_COUNT] = { 1.0f, 0.0f, -0.5f };
	return bias[(unsigned)s->textureSharpness < F3DS_TEXSHARP_COUNT ? s->textureSharpness : 1];
}

float settings_haze_start(const F3DSSettings *s)
{
	static const float start[F3DS_HAZE_COUNT] = { 0.55f, 0.42f, 0.30f, 0.12f };
	return start[(unsigned)s->haze < F3DS_HAZE_COUNT ? s->haze : 2];
}

float settings_haze_reach(const F3DSSettings *s)
{
	static const float reach[F3DS_HAZE_COUNT] = { 1.0f, 1.0f, 1.0f, 0.78f };
	return reach[(unsigned)s->haze < F3DS_HAZE_COUNT ? s->haze : 2];
}
