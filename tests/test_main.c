#include "test.h"
#include <stdlib.h>

int g_checks, g_failures;

int main(void)
{
	char dir[] = "/tmp/f3ds-test-XXXXXX";
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 2;
	}
	test_core_input_camera();
	test_physics();
	test_effects();
	test_world();
	test_island();
	test_saves(dir);
	test_workshop_audio();
	test_app(dir);
	test_render();
	test_weather();
	test_ambience();
	test_camera_feel();
	test_bodydent();
	test_engines();
	test_roadnet();
	test_traffic();
	test_race();
	test_objmodel(dir);
	test_career(dir);
	test_worldcache(dir);
	test_wreck_placement();
	printf("%d checks, %d failures\n", g_checks, g_failures);
	return g_failures ? 1 : 0;
}
