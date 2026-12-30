#include "test.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "camera.h"
#include "garage.h"
#include <stddef.h>
#include "save_io.h"
#include "daylight.h"
#include "settings.h"

static void corrupt(const char *path, long offset)
{
	FILE *f = fopen(path, "r+b");
	CHECK(f != NULL);
	if (!f) return;
	fseek(f, offset, SEEK_SET);
	const int c = fgetc(f);
	fseek(f, offset, SEEK_SET);
	fputc(c ^ 0x5A, f);
	fclose(f);
}

static bool exists(const char *path) { return access(path, F_OK) == 0; }

static void settings_files(const char *dir)
{
	char path[160], bak[170], tmp[170];
	snprintf(path, sizeof(path), "%s/new/deep/settings.bin", dir);
	snprintf(bak, sizeof(bak), "%s.bak", path);
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);

	F3DSSettings a, b;
	settings_defaults(&a);
	CHECK(settings_valid(&a));
	CHECK(a.fpsLimit == 30);
	settings_defaults(&b);
	b.chaseDistance = 11.0f;
	CHECK(!settings_load(&b, path)); /* missing file */
	CHECK(b.chaseDistance == 11.0f);

	a.chaseDistance = 9.5f;
	input_rebind(&a.input, F3DS_ACT_THROTTLE, KEY_ZR);
	CHECK(settings_save(&a, path)); /* creates the folders */
	CHECK(!exists(tmp));
	memset(&b, 0, sizeof(b));
	CHECK(settings_load(&b, path) && memcmp(&a, &b, sizeof(a)) == 0);

	/* A second save keeps the first as backup; damage falls back to it. */
	F3DSSettings c = a;
	c.chaseDistance = 12.0f;
	CHECK(settings_save(&c, path) && exists(bak));
	corrupt(path, 24);
	CHECK(settings_load(&b, path) && b.chaseDistance == 9.5f);
	/* Saving over a damaged file must not replace the good backup with it. */
	c.chaseDistance = 13.0f;
	CHECK(settings_save(&c, path));
	corrupt(path, 24);
	CHECK(settings_load(&b, path) && b.chaseDistance == 9.5f);
	/* Both damaged: refuse, leaving the caller's data alone. */
	corrupt(bak, 5);
	b.chaseDistance = 4.0f;
	CHECK(!settings_load(&b, path) && b.chaseDistance == 4.0f);

	/* Invalid values are never written. */
	CHECK(settings_save(&a, path));
	c = a;
	c.fpsLimit = 45;
	CHECK(!settings_save(&c, path));
	c = a;
	c.chaseHeight = NAN;
	CHECK(!settings_save(&c, path));
	c = a;
	c.input.keys[0] = c.input.keys[1];
	CHECK(!settings_save(&c, path));
	CHECK(settings_load(&b, path) && b.chaseDistance == a.chaseDistance);
	/* Truncated and oversized files. */
	remove(bak);
	CHECK(truncate(path, 12) == 0);
	CHECK(!settings_load(&b, path));
	CHECK(settings_save(&a, path));
	FILE *f = fopen(path, "ab");
	fputc(0, f);
	fclose(f);
	remove(bak);
	CHECK(!settings_load(&b, path));

	/* Version 2 files from the previous release are migrated. */
	snprintf(path, sizeof(path), "%s/v2.bin", dir);
	struct {
		unsigned magic, version;
		float sens, dead, dist, height, recenter;
		int fps, hud;
		unsigned throttle, brake, hand, camera;
		float orbitYaw, orbitPitch;
		int mode;
	} old = { 0x46334453u, 2u, 1.4f, 0.2f, 10.0f, 4.0f, 3.0f, 60, 0,
		KEY_R, KEY_L, KEY_X, KEY_Y, 0.0f, 0.3f, 1 };
	f = fopen(path, "wb");
	fwrite(&old, sizeof(old), 1, f);
	fclose(f);
	CHECK(settings_load(&b, path));
	CHECK(b.input.steerSensitivity == 1.4f && b.input.deadzone == 0.2f && b.chaseDistance == 10.0f);
	CHECK(b.fpsLimit == 60 && !b.showHud && b.cameraMode == F3DS_CAM_COCKPIT);
	CHECK(b.input.keys[F3DS_ACT_THROTTLE] == KEY_R && b.input.keys[F3DS_ACT_BRAKE] == KEY_L);
	CHECK(input_config_valid(&b.input));

	/* Version 3 files keep every choice and get the new defaults. */
	snprintf(path, sizeof(path), "%s/v3.bin", dir);
	settings_defaults(&a);
	a.chaseDistance = 7.5f;
	a.drawDistance = F3DS_DRAW_FAR;
	a.worldSeed = 42;
	CHECK(save_write(path, 0x46334453u, 3u, &a, offsetof(F3DSSettings, worldSeed), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.chaseDistance == 7.5f && b.drawDistance == F3DS_DRAW_FAR);
	CHECK(b.worldSeed == 2027 && b.timeMode == F3DS_TIME_CYCLE);

	/* Version 4 files keep every choice, stability control starts on. */
	snprintf(path, sizeof(path), "%s/v4.bin", dir);
	settings_defaults(&a);
	a.abs = 0;
	a.worldSeed = 99;
	a.esc = 0; /* not part of the old record */
	CHECK(save_write(path, 0x46334453u, 4u, &a, offsetof(F3DSSettings, esc), NULL));
	CHECK(settings_load(&b, path));
	CHECK(!b.abs && b.tcs && b.worldSeed == 99 && b.esc == 1);
	CHECK(settings_save(&a, path) && settings_load(&b, path) && !b.esc);
	a.esc = 2;
	CHECK(!settings_valid(&a));
	a.esc = 1;

	/* Version 5 files keep every choice; the draw distance becomes the free
	 * distances and the new settings take their defaults. */
	snprintf(path, sizeof(path), "%s/v5.bin", dir);
	settings_defaults(&a);
	a.drawDistance = F3DS_DRAW_FAR;
	a.worldSeed = 77;
	a.esc = 0;
	a.islandKm = 3; /* not part of the old record */
	a.lodNear = 300;
	CHECK(save_write(path, 0x46334453u, 5u, &a, offsetof(F3DSSettings, lodNear), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 77 && !b.esc && b.drawDistance == F3DS_DRAW_FAR);
	CHECK(b.lodNear == 250 && b.lodMid == 625 && b.viewDistance == 3000 && b.vegetation == 100);
	CHECK(b.islandKm == WORLD_KM_DEFAULT && b.style == F3DS_STYLE_REAL && b.outlines == 1 &&
		b.antiAlias == F3DS_AA_X4);

	/* Version 26 files gain the far blur and the grading. */
	snprintf(path, sizeof(path), "%s/v26.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 1111;
	a.roadDetail = 1;
	CHECK(save_write(path, 0x46334453u, 26u, &a, offsetof(F3DSSettings, depthBlur), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 1111 && b.roadDetail == 1 && b.depthBlur == 1 && b.colorGrade == 2);
	b.depthBlur = 4;
	CHECK(!settings_valid(&b));
	b.depthBlur = 2;
	b.colorGrade = -1;
	CHECK(!settings_valid(&b));

	/* Version 25 files gain the detail of the road. */
	snprintf(path, sizeof(path), "%s/v25.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 999;
	a.carShine = 1;
	CHECK(save_write(path, 0x46334453u, 25u, &a, offsetof(F3DSSettings, roadDetail), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 999 && b.carShine == 1 && b.roadDetail == 2);
	b.roadDetail = 4;
	CHECK(!settings_valid(&b));

	/* Version 24 files gain the per-pixel glint of the cars. */
	snprintf(path, sizeof(path), "%s/v24.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 888;
	a.bloom = 1;
	CHECK(save_write(path, 0x46334453u, 24u, &a, offsetof(F3DSSettings, carShine), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 888 && b.bloom == 1 && b.carShine == 2);
	b.carShine = 4;
	CHECK(!settings_valid(&b));

	/* Version 23 files gain the glow around bright parts. */
	snprintf(path, sizeof(path), "%s/v23.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 777;
	a.speedBlur = 1;
	CHECK(save_write(path, 0x46334453u, 23u, &a, offsetof(F3DSSettings, bloom), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 777 && b.speedBlur == 1 && b.bloom == 2);
	b.bloom = 4;
	CHECK(!settings_valid(&b));
	b.bloom = -1;
	CHECK(!settings_valid(&b));

	/* Version 22 files gain the speed blur. */
	snprintf(path, sizeof(path), "%s/v22.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 555;
	a.speedLines = 3;
	CHECK(save_write(path, 0x46334453u, 22u, &a, offsetof(F3DSSettings, speedBlur), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 555 && b.speedLines == 3 && b.speedBlur == 2);
	b.speedBlur = 4;
	CHECK(!settings_valid(&b));
	b.speedBlur = -1;
	CHECK(!settings_valid(&b));

	/* Version 21 files gain the three parts of the sense of speed. */
	snprintf(path, sizeof(path), "%s/v21.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 321;
	a.postFx = 2;
	CHECK(save_write(path, 0x46334453u, 21u, &a, offsetof(F3DSSettings, speedFov), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 321 && b.postFx == 2 && b.speedFov == 2 && b.speedLines == 2 && b.speedShake == 2);
	b.speedLines = 4;
	CHECK(!settings_valid(&b));
	CHECK(settings_speed_scale(0) == 0.0f && settings_speed_scale(2) == 1.0f && settings_speed_scale(3) > 1.0f);
	/* An island saved when 40 km was allowed still loads, and is played at the new limit. */
	settings_defaults(&a);
	a.islandKm = 40;
	CHECK(settings_valid(&a));

	/* Version 20 files gain the image effects and the realistic look. */
	snprintf(path, sizeof(path), "%s/v20.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 123;
	a.style = F3DS_STYLE_CEL;
	a.shadowSoft = 3;
	CHECK(save_write(path, 0x46334453u, 20u, &a, offsetof(F3DSSettings, postFx), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 123 && b.shadowSoft == 3 && b.postFx == 1 && b.style == F3DS_STYLE_REAL);
	b.postFx = 3;
	CHECK(!settings_valid(&b));
	settings_defaults(&a);
	settings_apply_profile(&a, F3DS_PROFILE_MAXIMUM);
	CHECK(a.postFx == 2 && a.style == F3DS_STYLE_REAL);
	settings_apply_profile(&a, F3DS_PROFILE_PERFORMANCE);
	CHECK(a.postFx == 0);

	/* Version 19 files gain the soft shadows. */
	snprintf(path, sizeof(path), "%s/v19.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 99;
	a.grass = 0;
	CHECK(save_write(path, 0x46334453u, 19u, &a, offsetof(F3DSSettings, shadowSoft), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 99 && b.grass == 0 && b.shadowSoft == 2 && b.postFx == 1);
	b.shadowSoft = 4;
	CHECK(!settings_valid(&b));
	settings_defaults(&a);
	settings_apply_profile(&a, F3DS_PROFILE_MAXIMUM);
	CHECK(a.shadowSoft == 3);
	settings_apply_profile(&a, F3DS_PROFILE_PERFORMANCE);
	CHECK(a.shadowSoft == 1);

	/* Version 30 files: whoever had grass gets the thickest. */
	snprintf(path, sizeof(path), "%s/v30.bin", dir);
	settings_defaults(&a);
	a.grass = 2;
	a.worldSeed = 77;
	CHECK(save_write(path, 0x46334453u, 30u, &a, offsetof(F3DSSettings, floraReach), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 77 && b.grass == 3 && b.floraReach == 36 && b.animals == 1);
	a.grass = 0;
	CHECK(save_write(path, 0x46334453u, 30u, &a, offsetof(F3DSSettings, floraReach), NULL));
	CHECK(settings_load(&b, path) && b.grass == 0);

	/* Version 18 files gain the grass. */
	snprintf(path, sizeof(path), "%s/v18.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 88;
	a.treeDetail = 0;
	CHECK(save_write(path, 0x46334453u, 18u, &a, offsetof(F3DSSettings, grass), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 88 && b.treeDetail == 0 && b.grass == 3);
	CHECK(b.floraReach == 36 && b.animals == 1);
	b.grass = 4;
	CHECK(!settings_valid(&b));
	settings_defaults(&a);
	settings_apply_profile(&a, F3DS_PROFILE_MAXIMUM);
	CHECK(a.grass == 3 && a.floraReach == 48 && a.animals == 1);
	settings_apply_profile(&a, F3DS_PROFILE_PERFORMANCE);
	CHECK(a.grass == 0 && a.treeDetail == 0);

	/* Version 17 files gain the tree detail. */
	snprintf(path, sizeof(path), "%s/v17.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 66;
	CHECK(save_write(path, 0x46334453u, 17u, &a, offsetof(F3DSSettings, treeDetail), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 66 && b.treeDetail == 1 && b.lightning == a.lightning);
	b.treeDetail = 3;
	CHECK(!settings_valid(&b));
	settings_defaults(&a);
	settings_apply_profile(&a, F3DS_PROFILE_MAXIMUM);
	CHECK(a.treeDetail == 2);

	/* Version 16 files gain the lightning. */
	snprintf(path, sizeof(path), "%s/v16.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 55;
	CHECK(save_write(path, 0x46334453u, 16u, &a, offsetof(F3DSSettings, lightning), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 55 && b.lightning == 1 && b.guidance == a.guidance);
	b.lightning = 2;
	CHECK(!settings_valid(&b));

	/* Version 15 files gain the guidance. */
	snprintf(path, sizeof(path), "%s/v15.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 77;
	a.textureSharpness = 0;
	CHECK(save_write(path, 0x46334453u, 15u, &a, offsetof(F3DSSettings, guidance), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 77 && b.textureSharpness == 0 && b.guidance == 2);
	b.guidance = 3;
	CHECK(!settings_valid(&b));
	b.guidance = 0;
	CHECK(settings_valid(&b));
	settings_defaults(&a);
	int guide = -1;
	for (int item = 0; item < settings_item_count() && guide < 0; ++item) {
		char t[64];
		settings_item_text(&a, item, t, sizeof(t));
		if (strstr(t, "Guidage"))
			guide = item;
	}
	CHECK(guide >= 0 && settings_item_row(F3DS_SPAGE_DRIVING, guide) >= 0);
	settings_adjust(&a, guide, 1);
	CHECK(a.guidance == 0);
	settings_adjust(&a, guide, -1);
	CHECK(a.guidance == 2);

	/* Version 14 files gain the texture sharpness. */
	snprintf(path, sizeof(path), "%s/v14.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 99;
	a.audioQuality = 0;
	CHECK(save_write(path, 0x46334453u, 14u, &a, offsetof(F3DSSettings, textureSharpness), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 99 && b.audioQuality == 0 && b.textureSharpness == 1);
	CHECK(settings_texture_bias(&b) == 0.0f);
	b.textureSharpness = 0;
	CHECK(settings_valid(&b) && settings_texture_bias(&b) > 0.0f);
	b.textureSharpness = 2;
	CHECK(settings_valid(&b) && settings_texture_bias(&b) < 0.0f);
	b.textureSharpness = F3DS_TEXSHARP_COUNT;
	CHECK(!settings_valid(&b));
	/* The page lists it and it cycles both ways. */
	settings_defaults(&a);
	int found = -1;
	for (int item = 0; item < settings_item_count() && found < 0; ++item) {
		char t[64];
		settings_item_text(&a, item, t, sizeof(t));
		if (strstr(t, "Netteté"))
			found = item;
	}
	CHECK(found >= 0 && settings_item_row(F3DS_SPAGE_GRAPHICS, found) >= 0);
	settings_adjust(&a, found, 1);
	CHECK(a.textureSharpness == 2);
	settings_adjust(&a, found, 1);
	CHECK(a.textureSharpness == 0);
	settings_adjust(&a, found, -1);
	CHECK(a.textureSharpness == 2);

	/* Version 28 files gain the smoothing; the crisp textures it had forced go back to normal. */
	snprintf(path, sizeof(path), "%s/v28.bin", dir);
	settings_defaults(&a);
	a.textureSharpness = 2;
	a.antiAlias = F3DS_AA_X2;
	CHECK(save_write(path, 0x46334453u, 28u, &a, offsetof(F3DSSettings, edgeSmooth), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.textureSharpness == 1 && b.antiAlias == F3DS_AA_X2 && b.edgeSmooth == 1);
	b.edgeSmooth = 3;
	CHECK(!settings_valid(&b));

	/* Version 27 files are sharpened once, choices away from the old defaults are kept. */
	snprintf(path, sizeof(path), "%s/v27.bin", dir);
	settings_defaults(&a);
	a.antiAlias = F3DS_AA_OFF;
	a.textureSharpness = 1;
	a.depthBlur = 2;
	a.lodNear = 130;
	a.lodMid = 450;
	a.viewDistance = 2200;
	CHECK(save_write(path, 0x46334453u, 27u, &a, offsetof(F3DSSettings, edgeSmooth), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.antiAlias == F3DS_AA_X4 && b.textureSharpness == 1 && b.depthBlur == 1 && b.edgeSmooth == 1);
	CHECK(b.lodNear == 250 && b.lodMid == 800 && b.viewDistance == 3500);
	a.antiAlias = F3DS_AA_X2;
	a.textureSharpness = 0;
	a.depthBlur = 3;
	a.viewDistance = 1600;
	CHECK(save_write(path, 0x46334453u, 27u, &a, offsetof(F3DSSettings, edgeSmooth), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.antiAlias == F3DS_AA_X2 && b.textureSharpness == 0 && b.depthBlur == 3 && b.viewDistance == 1600);

	/* Version 13 files had one volume for the tyres, the wind, the rain and the nature. */
	snprintf(path, sizeof(path), "%s/v13.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 88;
	a.ambienceVolume = 0.3f;
	CHECK(save_write(path, 0x46334453u, 13u, &a, offsetof(F3DSSettings, masterVolume), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 88 && b.ambienceVolume == 0.3f && b.tyreVolume == 0.3f && b.windVolume == 0.3f);
	CHECK(b.masterVolume == 1.0f && b.soundView == F3DS_SOUNDVIEW_AUTO && b.audioQuality == 1);
	b.soundView = F3DS_SOUNDVIEW_COUNT;
	CHECK(!settings_valid(&b));
	b.soundView = F3DS_SOUNDVIEW_OUTSIDE;
	b.masterVolume = 1.5f;
	CHECK(!settings_valid(&b));
	b.masterVolume = 0.5f;
	CHECK(settings_valid(&b));

	/* Version 12 files gain the atmosphere setting. */
	snprintf(path, sizeof(path), "%s/v12.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 66;
	a.traffic = 2;
	a.atmosphere = 0;
	CHECK(save_write(path, 0x46334453u, 12u, &a, offsetof(F3DSSettings, atmosphere), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 66 && b.traffic == 2 && b.atmosphere == 2);
	b.atmosphere = 3;
	CHECK(!settings_valid(&b));
	b.atmosphere = 1;
	CHECK(settings_valid(&b));

	/* Version 11 files gain traffic and race options. */
	snprintf(path, sizeof(path), "%s/v11.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 55;
	a.traffic = 0;
	a.raceOpponents = 5;
	CHECK(save_write(path, 0x46334453u, 11u, &a, offsetof(F3DSSettings, traffic), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 55 && b.traffic == 1 && b.raceOpponents == 3 && b.raceLevel == 1);
	b.traffic = 3;
	CHECK(!settings_valid(&b));
	b.traffic = 2;
	b.raceOpponents = 0;
	CHECK(!settings_valid(&b));
	b.raceOpponents = 5;
	b.raceLevel = 3;
	CHECK(!settings_valid(&b));
	b.raceLevel = 2;
	CHECK(settings_valid(&b));

	/* Version 10 files gain the dynamic light. */
	snprintf(path, sizeof(path), "%s/v10.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 77;
	a.dynamicLight = 0;
	CHECK(save_write(path, 0x46334453u, 10u, &a, offsetof(F3DSSettings, dynamicLight), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 77 && b.dynamicLight == 2);
	b.dynamicLight = 3;
	CHECK(!settings_valid(&b));
	b.dynamicLight = 1;
	CHECK(settings_valid(&b));

	/* Version 9 files gain body damage and clouds. */
	snprintf(path, sizeof(path), "%s/v9.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 66;
	a.clouds = 0;
	CHECK(save_write(path, 0x46334453u, 9u, &a, offsetof(F3DSSettings, bodyDamage), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 66 && b.clouds == 2 && b.bodyDamage == 1);
	b.clouds = 3;
	CHECK(!settings_valid(&b));
	b.clouds = 1;
	b.bodyDamage = 2;
	CHECK(!settings_valid(&b));
	b.bodyDamage = 0;
	CHECK(settings_valid(&b));

	/* Version 8 files gain haze and reflections. */
	snprintf(path, sizeof(path), "%s/v8.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 55;
	a.haze = 0;
	CHECK(save_write(path, 0x46334453u, 8u, &a, offsetof(F3DSSettings, haze), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 55 && b.haze == 2 && b.reflections == 1);
	b.haze = F3DS_HAZE_COUNT;
	CHECK(!settings_valid(&b));
	b.haze = 3;
	b.reflections = 2;
	CHECK(!settings_valid(&b));
	b.reflections = 0;
	CHECK(settings_valid(&b));
	CHECK(settings_haze_start(&b) < 0.2f && settings_haze_reach(&b) < 1.0f);

	/* Version 7 files gain the camera effects. */
	snprintf(path, sizeof(path), "%s/v7.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 77;
	CHECK(save_write(path, 0x46334453u, 7u, &a, offsetof(F3DSSettings, cameraEffects), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 77 && b.cameraEffects == 1);
	b.cameraEffects = 3;
	CHECK(!settings_valid(&b));
	b.cameraEffects = 2;
	CHECK(settings_valid(&b));

	/* Version 6 files gain the automatic weather. */
	snprintf(path, sizeof(path), "%s/v6.bin", dir);
	settings_defaults(&a);
	a.worldSeed = 91;
	a.weather = F3DS_WEATHER_RAIN; /* not part of the old record */
	CHECK(save_write(path, 0x46334453u, 6u, &a, offsetof(F3DSSettings, weather), NULL));
	CHECK(settings_load(&b, path));
	CHECK(b.worldSeed == 91 && b.weather == F3DS_WEATHER_AUTO);
	b.weather = F3DS_WEATHER_COUNT;
	CHECK(!settings_valid(&b));
	b.weather = F3DS_WEATHER_SUN;

	/* The new settings are saved and bounded. */
	b.lodNear = 200;
	b.lodMid = 700;
	b.viewDistance = 3900;
	b.vegetation = 60;
	b.islandKm = 12;
	b.style = F3DS_STYLE_REAL;
	b.outlines = 0;
	b.antiAlias = F3DS_AA_X4;
	CHECK(settings_save(&b, path));
	CHECK(settings_load(&a, path) && !memcmp(&a, &b, sizeof(a)));
	const struct { int *value; int low, high; } bounds[] = {
		{ &a.lodNear, F3DS_LOD_NEAR_MIN, F3DS_LOD_NEAR_MAX },
		{ &a.lodMid, F3DS_LOD_MID_MIN, F3DS_LOD_MID_MAX },
		{ &a.viewDistance, F3DS_VIEW_MIN, F3DS_VIEW_MAX },
		{ &a.islandKm, WORLD_KM_MIN, WORLD_KM_SAVED_MAX },
		{ &a.style, 0, F3DS_STYLE_COUNT - 1 },
		{ &a.outlines, 0, 1 },
		{ &a.antiAlias, 0, F3DS_AA_COUNT - 1 },
	};
	for (size_t i = 0; i < sizeof(bounds) / sizeof(bounds[0]); ++i) {
		const int kept = *bounds[i].value;
		*bounds[i].value = bounds[i].low - 1;
		CHECKF(!settings_valid(&a), "setting %d below", (int)i);
		*bounds[i].value = bounds[i].high + 1;
		CHECKF(!settings_valid(&a), "setting %d above", (int)i);
		*bounds[i].value = kept;
		CHECK(settings_valid(&a));
	}
	settings_defaults(&a);

	/* The island seed and time of day are saved and bounded. */
	a.worldSeed = 4321;
	a.timeMode = F3DS_TIME_NIGHT;
	CHECK(settings_save(&a, path) && settings_load(&b, path));
	CHECK(b.worldSeed == 4321 && b.timeMode == F3DS_TIME_NIGHT);
	a.worldSeed = 0;
	CHECK(!settings_valid(&a) && !settings_save(&a, path));
	a.worldSeed = F3DS_SEED_MAX + 1;
	CHECK(!settings_valid(&a));
	a.worldSeed = 1;
	a.timeMode = F3DS_TIME_COUNT;
	CHECK(!settings_valid(&a));
	for (int t = 0; t < F3DS_TIME_COUNT; ++t)
		CHECK(settings_hour(t) >= 0.0f && settings_hour(t) < 24.0f);
	/* The fixed times look like their names: a low but lit evening sun. */
	F3DSDaylight morning, evening, night;
	daylight_compute(settings_hour(F3DS_TIME_MORNING), &morning);
	daylight_compute(settings_hour(F3DS_TIME_EVENING), &evening);
	daylight_compute(settings_hour(F3DS_TIME_NIGHT), &night);
	CHECK(morning.night == 0.0f && evening.night < 0.05f && night.night > 0.95f);
	CHECKF(evening.sun.y > 0.08f && evening.sun.y < 0.3f, "%f", evening.sun.y);
	CHECK(evening.sunColor[0] > 1.2f * evening.sunColor[2]);

	/* The detailed distance never passes the simple one. */
	settings_defaults(&a);
	int near = -1, mid = -1;
	for (int i = 0; i < settings_item_count(); ++i) {
		char text[64];
		settings_item_text(&a, i, text, sizeof(text));
		if (strstr(text, "proche")) near = i;
		if (strstr(text, "moyen :")) mid = i;
	}
	CHECK(near >= 0 && mid >= 0);
	for (int k = 0; k < 60; ++k) {
		settings_adjust(&a, near, 1);
		CHECK(a.lodNear <= a.lodMid);
	}
	CHECK(a.lodNear == F3DS_LOD_NEAR_MAX && a.lodMid >= F3DS_LOD_NEAR_MAX && settings_valid(&a));
	for (int k = 0; k < 60; ++k) {
		settings_adjust(&a, mid, -1);
		CHECK(a.lodNear <= a.lodMid);
	}
	CHECK(a.lodMid == F3DS_LOD_MID_MIN && settings_valid(&a));

	/* Every settings entry can be shown and adjusted without leaving bounds. */
	settings_defaults(&a);
	for (int i = 0; i < settings_item_count(); ++i) {
		char text[64] = "";
		settings_item_text(&a, i, text, sizeof(text));
		CHECKF(text[0] && text[0] != '?', "item %d", i);
		for (int k = 0; k < 60; ++k) settings_adjust(&a, i, k < 30 ? 1 : -1);
		CHECKF(settings_valid(&a), "item %d", i);
	}
}

/* A garage written by the four-car release is migrated. */
static void garage_v1(const char *dir)
{
	/* Same record layout as version 2, four of them. */
	char path[160], v2[160];
	snprintf(v2, sizeof(v2), "%s/mig/v2.bin", dir);
	snprintf(path, sizeof(path), "%s/mig/v1.bin", dir);
	F3DSGarage a, b;
	garage_defaults(&a);
	a.selected = 3;
	a.paint[3] = 7;
	a.def[1].turboBoostBar = 1.9f;
	CHECK(garage_save(&a, v2));
	static uint8_t file[64 * 1024];
	FILE *f = fopen(v2, "rb");
	CHECK(f != NULL);
	if (!f) return;
	const size_t n = fread(file, 1, sizeof(file), f);
	fclose(f);
	const size_t record = (n - 16 - 4 - 4 * F3DS_CAR_COUNT) / F3DS_CAR_COUNT; /* v5: engines follow the records */
	CHECK(record * F3DS_CAR_COUNT + 20 + 4 * F3DS_CAR_COUNT == n);
	uint32_t head[4];
	memcpy(head, file, sizeof(head));
	head[1] = 1u;
	head[2] = (uint32_t)(4 + 4 * record);
	head[3] = save_crc32(file + 16, head[2]);
	memcpy(file, head, sizeof(head));
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (!f) return;
	CHECK(fwrite(file, 1, 16 + head[2], f) == 16 + head[2]);
	fclose(f);
	garage_defaults(&b);
	CHECK(garage_load(&b, path));
	CHECK(b.selected == 3 && b.paint[3] == 7 && b.def[1].turboBoostBar == 1.9f);
	F3DSVehicleDef stock;
	catalog_def(9, &stock);
	CHECK(memcmp(&b.def[9], &stock, sizeof(stock)) == 0);
	/* Saving afterwards writes the current version over it. */
	b.def[9].maxRpm = 9000.0f;
	CHECK(garage_save(&b, path));
	CHECK(garage_load(&a, path) && a.def[9].maxRpm == 9000.0f && a.paint[3] == 7);
}

/* A version 2 garage held a petrol engine for the car that is electric now. */
static void garage_v2(const char *dir)
{
	char path[160];
	snprintf(path, sizeof(path), "%s/mig/v2old.bin", dir);
	F3DSGarage a, b;
	garage_defaults(&a);
	a.selected = 10;
	a.paint[10] = 4;
	a.def[10].maxRpm = 6500.0f; /* the old petrol engine */
	a.def[10].gearCount = 6;
	a.def[3].maxRpm = 7300.0f;
	CHECK(garage_save(&a, path));
	static uint8_t file[64 * 1024];
	FILE *f = fopen(path, "rb");
	CHECK(f != NULL);
	if (!f) return;
	const size_t n = fread(file, 1, sizeof(file), f);
	fclose(f);
	/* Versions 2 and 3 held sixteen records. */
	const size_t record = (n - 16 - 4 - 4 * F3DS_CAR_COUNT) / F3DS_CAR_COUNT;
	uint32_t head[4];
	memcpy(head, file, sizeof(head));
	head[1] = 2u;
	head[2] = (uint32_t)(4 + 16 * record);
	head[3] = save_crc32(file + 16, head[2]);
	memcpy(file, head, sizeof(head));
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (!f) return;
	CHECK(fwrite(file, 1, 16 + head[2], f) == 16 + head[2]);
	fclose(f);
	garage_defaults(&b);
	CHECK(garage_load(&b, path));
	F3DSVehicleDef stock;
	catalog_def(10, &stock);
	CHECK(b.selected == 10 && b.paint[10] == 4);
	CHECK(memcmp(&b.def[10], &stock, sizeof(stock)) == 0 && b.def[10].gearCount == 1);
	CHECK(b.def[3].maxRpm == 7300.0f); /* other cars keep their tuning */
	/* The same file as a version 3: nothing is dropped, the new cars are stock. */
	{
		uint8_t raw[64 * 1024];
		FILE *g = fopen(path, "rb");
		CHECK(g != NULL);
		if (!g) return;
		const size_t m = fread(raw, 1, sizeof(raw), g);
		fclose(g);
		uint32_t h[4];
		memcpy(h, raw, sizeof(h));
		h[1] = 3u;
		memcpy(raw, h, sizeof(h));
		g = fopen(path, "wb");
		if (!g) return;
		CHECK(fwrite(raw, 1, m, g) == m);
		fclose(g);
		F3DSGarage c;
		garage_defaults(&c);
		CHECK(garage_load(&c, path));
		CHECK(c.selected == 10 && c.def[3].maxRpm == 7300.0f);
		F3DSVehicleDef late;
		catalog_def(20, &late);
		CHECK(memcmp(&c.def[20], &late, sizeof(late)) == 0);
	}
}

static void garage_files(const char *dir)
{
	char path[160];
	snprintf(path, sizeof(path), "%s/saves/free_garage.bin", dir);
	F3DSGarage a, b;
	garage_defaults(&a);
	garage_defaults(&b);
	a.selected = 2;
	a.def[1].turboBoostBar = 25.0f; /* no ceiling survives a round trip */
	a.def[1].maxRpm = 18000.0f;
	a.def[2].rideHeight[1] = 0.31f;
	a.def[3].gearCount = 10;
	a.def[3].gearRatios[9] = 0.30f;
	a.part[0][F3DS_SLOT_INTAKE] = (int16_t)(parts_count(F3DS_SLOT_INTAKE) - 1);
	parts_apply(&a.def[0], a.part[0]);
	a.paint[0] = 6;
	a.rim[0] = 2;
	CHECK(garage_save(&a, path));
	CHECK(garage_load(&b, path));
	CHECK(memcmp(&a, &b, sizeof(a)) == 0);
	a.paint[0] = 5;
	CHECK(garage_save(&a, path));
	corrupt(path, 40);
	CHECK(garage_load(&b, path) && b.paint[0] == 6);
	a.def[0].springRate[0] = -1.0f;
	CHECK(!garage_save(&a, path));
	/* A settings file is not a garage. */
	snprintf(path, sizeof(path), "%s/other.bin", dir);
	F3DSSettings s;
	settings_defaults(&s);
	CHECK(settings_save(&s, path));
	b.paint[0] = 3;
	CHECK(!garage_load(&b, path) && b.paint[0] == 3);
	CHECK(save_crc32("123456789", 9) == 0xCBF43926u);
}

/* Fitted engines survive a save; a version 4 file (no engines) reads as stock. */
static void garage_v5(const char *dir)
{
	char path[160];
	snprintf(path, sizeof(path), "%s/mig/v5.bin", dir);
	static F3DSGarage a, b;
	garage_defaults(&a);
	a.paint[2] = 5;
	garage_set_engine(&a, 2, 7);
	a.def[2].torqueBase *= 0.9f;
	CHECK(garage_save(&a, path));
	garage_defaults(&b);
	CHECK(garage_load(&b, path));
	CHECK(b.engine[2] == 7 && b.engine[3] == 3 && b.paint[2] == 5);
	CHECK(memcmp(&b.def[2], &a.def[2], sizeof(a.def[2])) == 0);
	/* The same file as version 4: the engine block is simply not there. */
	static uint8_t file[64 * 1024];
	FILE *f = fopen(path, "rb");
	CHECK(f != NULL);
	if (!f) return;
	const size_t n = fread(file, 1, sizeof(file), f);
	fclose(f);
	uint32_t head[4];
	memcpy(head, file, sizeof(head));
	head[1] = 4u;
	head[2] -= (uint32_t)(4 * F3DS_CAR_COUNT);
	head[3] = save_crc32(file + 16, head[2]);
	memcpy(file, head, sizeof(head));
	(void)n;
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (!f) return;
	CHECK(fwrite(file, 1, 16 + head[2], f) == 16 + head[2]);
	fclose(f);
	garage_defaults(&b);
	CHECK(garage_load(&b, path));
	CHECK(b.paint[2] == 5 && b.engine[2] == 2);
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		CHECK(b.engine[i] == i);
}

void test_saves(const char *dir)
{
	settings_files(dir);
	garage_files(dir);
	garage_v1(dir);
	garage_v2(dir);
	garage_v5(dir);
}
