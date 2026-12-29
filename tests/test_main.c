#include "test.h"
#include <stdio.h>
#include <stdlib.h>
#include "textures.h"

int g_checks, g_failures;

const char *f3ds_test_tmp(void)
{
	const char *tmp = getenv("TMPDIR");
	return tmp && *tmp ? tmp : "/tmp";
}

/* The photographic plates are data files; the game embeds the same ones. */
static uint8_t s_plateGround[512 * 512 * 2], s_plateRock[512 * 512];

static void load_plates(void)
{
	FILE *f = fopen("data/tex_ground.bin", "rb");
	if (f) {
		if (fread(s_plateGround, 1, sizeof(s_plateGround), f) == sizeof(s_plateGround))
			texture_set_photo(F3DS_TEX_GROUND, s_plateGround, sizeof(s_plateGround));
		fclose(f);
	}
	f = fopen("data/tex_rockgrain.bin", "rb");
	if (f) {
		if (fread(s_plateRock, 1, sizeof(s_plateRock), f) == sizeof(s_plateRock))
			texture_set_photo(F3DS_TEX_ROCK, s_plateRock, sizeof(s_plateRock));
		fclose(f);
	}
}

void test_trees(void);
int main(void)
{
	load_plates();
	{
		/* The ground comes from the plate, and the cel look stays painted. */
		static uint8_t px[512 * 512 * 4];
		texture_paint(F3DS_TEX_GROUND, 0, px);
		const unsigned v = s_plateGround[0] | ((unsigned)s_plateGround[1] << 8);
		CHECK(px[0] == (uint8_t)(((v >> 11) * 255 + 15) / 31));
		texture_paint(F3DS_TEX_GROUND, F3DS_LOOK_CEL, px);
		CHECK(px[3] == 255);
	}
	char dir[512];
	snprintf(dir, sizeof dir, "%s/f3ds-test-XXXXXX", f3ds_test_tmp());
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 2;
	}
	test_core_input_camera();
	test_physics();
	test_collision();
	test_effects();
	test_world();
	test_island();
	test_saves(dir);
	test_workshop_audio();
	test_procedural_audio();
	test_app(dir);
	test_render();
	test_cluster();
	test_pacenotes();
	test_guideline();
	test_speech();
	test_copilot();
	test_lowerscreen();
	test_weather();
	test_season();
	test_ambience();
	test_trees();
	test_camera_feel();
	test_bodydent();
	test_bodyhealth();
	test_aero();
	test_lightning();
	test_engines();
	test_photo();
	test_roadnet();
	test_traffic();
	test_race();
	test_objmodel(dir);
	test_career(dir);
	test_look(dir);
	test_events(dir);
	test_worldcache(dir);
	test_wreck_placement();
	test_enginebank();
	test_parts(dir);
	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
