#include "test.h"
#include <stdlib.h>

int g_checks, g_failures;

const char *f3ds_test_tmp(void)
{
	const char *tmp = getenv("TMPDIR");
	return tmp && *tmp ? tmp : "/tmp";
}

int main(void)
{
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
