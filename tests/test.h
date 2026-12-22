/* Minimal check macros: report every failure, keep going. */
#ifndef F3DS_TEST_H
#define F3DS_TEST_H
#include <stdio.h>

extern int g_checks, g_failures;

/* Writable temporary directory: $TMPDIR when set, /tmp otherwise. */
const char *f3ds_test_tmp(void);

#define CHECK(cond) CHECKF(cond, "%s", "")
#define CHECKF(cond, ...) do { \
	g_checks++; \
	if (!(cond)) { \
		g_failures++; \
		printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); \
		printf(__VA_ARGS__); \
		printf("\n"); \
	} \
} while (0)

void test_core_input_camera(void);
void test_physics(void);
void test_collision(void);
void test_effects(void);
void test_world(void);
void test_island(void);
void test_saves(const char *dir);
void test_workshop_audio(void);
void test_procedural_audio(void);
void test_app(const char *dir);
void test_render(void);
void test_cluster(void);
void test_pacenotes(void);
void test_guideline(void);
void test_speech(void);
void test_copilot(void);
void test_lowerscreen(void);
void test_weather(void);
void test_season(void);
void test_look(const char *dir);
void test_ambience(void);
void test_camera_feel(void);
void test_bodydent(void);
void test_bodyhealth(void);
void test_aero(void);
void test_lightning(void);
void test_engines(void);
void test_photo(void);
void test_roadnet(void);
void test_traffic(void);
void test_race(void);
void test_objmodel(const char *dir);
void test_career(const char *dir);
void test_events(const char *dir);
void test_worldcache(const char *dir);
void test_wreck_placement(void);
void test_enginebank(void);
void test_parts(const char *dir);

#endif
