#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "app.h"
#include "screens.h"
#include "workshop.h"
#include "props.h"
#include "wreck.h"
#include "career.h"
#define WHEEL_RADIUS_ROW 4
#define WHEEL_DONE_ROW 7

#define FRAME (1.0f / 30.0f)

static uint16_t s_pixels[CANVAS_PIXELS];
static uint8_t s_font[256 * 8];

static void frame(F3DSApp *a, u32 down, u32 held, float elapsed)
{
	F3DSRawInput raw;
	memset(&raw, 0, sizeof(raw));
	raw.down = raw.repeat = down;
	raw.held = down | held;
	app_update(a, &raw, elapsed);
}

static void press(F3DSApp *a, u32 key)
{
	frame(a, key, 0, FRAME);
	frame(a, 0, 0, FRAME);
}

static void touch_frame(F3DSApp *a, bool down, bool held, int x, int y)
{
	F3DSRawInput raw;
	memset(&raw, 0, sizeof(raw));
	raw.down = down ? KEY_TOUCH : 0;
	raw.held = held ? KEY_TOUCH : 0;
	raw.touchX = x;
	raw.touchY = y;
	app_update(a, &raw, FRAME);
}

static void touch_tap(F3DSApp *a, int x, int y)
{
	touch_frame(a, true, true, x, y);
	touch_frame(a, false, true, x, y);
	touch_frame(a, false, true, x, y);
	touch_frame(a, false, false, x, y);
}

static void touch_drag(F3DSApp *a, int x0, int y0, int x1, int y1)
{
	touch_frame(a, true, true, x0, y0);
	for (int i = 1; i <= 8; ++i)
		touch_frame(a, false, true, x0 + (x1 - x0) * i / 8, y0 + (y1 - y0) * i / 8);
	touch_frame(a, false, false, x1, y1);
}

static void select_row(F3DSApp *a, int row)
{
	for (int i = 0; i < 80 && a->selected != row; ++i)
		press(a, KEY_DDOWN);
	CHECKF(a->selected == row, "row %d screen %d", row, a->screen);
}

static void choose(F3DSApp *a, int row)
{
	select_row(a, row);
	press(a, KEY_A);
}

static void draw_checked(const F3DSApp *a)
{
	F3DSCanvas c = { s_pixels, s_font, 0 };
	screens_draw(&c, a);
	CHECKF(c.clipped == 0, "screen %d page %d row %d map %d clipped %d", a->screen, a->page,
		a->selected, a->mapVisible, c.clipped);
}

/* Opens a page of the settings (from the list or from another page) and selects a row. */
static void goto_setting(F3DSApp *a, int page, int row)
{
	if (a->settingsPage != page) {
		if (a->settingsPage >= 0)
			press(a, KEY_B);
		CHECK(a->settingsPage == -1);
		select_row(a, page);
		press(a, KEY_A);
		CHECKF(a->settingsPage == page, "page %d", a->settingsPage);
	}
	select_row(a, row);
}

/* Finds the first setting whose text starts with a prefix. */
static bool find_setting(const F3DSApp *a, const char *prefix, int *page, int *row)
{
	for (int p = 0; p < F3DS_SPAGE_COUNT; ++p)
		for (int r = 0; r < settings_page_size(p); ++r) {
			char text[64];
			settings_item_text(&a->settings, settings_page_item(p, r), text, sizeof(text));
			if (!strncmp(text, prefix, strlen(prefix))) {
				*page = p;
				*row = r;
				return true;
			}
		}
	return false;
}

/* A fresh session with its island, replacing a previous one. */
static void launch(F3DSApp *a, const char *dir)
{
	app_free(a);
	app_init(a, dir);
	CHECK(a->loadPending && !a->worldReady);
	CHECK(app_load_world(a, NULL, NULL));
}

static float road_distance(const F3DSApp *a)
{
	F3DSRoadHit hit;
	return world_road_search(&a->world, a->car.pos.x, a->car.pos.z, &hit) ? hit.distance : 1e9f;
}

/* Collects the steps reported while the island is generated. */
static void progress(void *user, int percent, const char *step)
{
	int *last = user;
	CHECKF(percent >= *last && percent <= 100 && step, "percent %d after %d", percent, *last);
	*last = percent;
	F3DSCanvas c = { s_pixels, s_font, 0 };
	screens_draw_loading(&c, 9999, WORLD_KM_MAX, percent, step);
	CHECKF(c.clipped == 0, "loading %d %s", percent, step);
}

static void island(F3DSApp *a, const char *dir)
{
	CHECK(a->screen == F3DS_SCREEN_MAIN);
	choose(a, MAIN_ISLAND);
	CHECK(a->screen == F3DS_SCREEN_ISLAND && a->seedChoice == a->settings.worldSeed);
	for (int r = 0; r < ISLAND_COUNT; ++r) {
		select_row(a, r);
		draw_checked(a);
	}
	select_row(a, ISLAND_SEED);
	const int seed = a->seedChoice;
	press(a, KEY_DRIGHT);
	CHECK(a->seedChoice == seed + 1);
	press(a, KEY_DLEFT);
	press(a, KEY_DLEFT);
	CHECK(a->seedChoice == seed - 1);
	a->seedChoice = 1;
	press(a, KEY_DLEFT);
	CHECK(a->seedChoice == F3DS_SEED_MAX);
	press(a, KEY_DRIGHT);
	CHECK(a->seedChoice == 1);
	choose(a, ISLAND_RANDOM);
	CHECK(a->seedChoice >= 1 && a->seedChoice <= F3DS_SEED_MAX && !a->loadPending);
	/* The size of the island, from 2 to 12 km. */
	select_row(a, ISLAND_SIZE);
	CHECK(a->sizeChoice == WORLD_KM_DEFAULT && a->world.km == WORLD_KM_DEFAULT);
	for (int i = 0; i < 40; ++i)
		press(a, KEY_DRIGHT);
	CHECK(a->sizeChoice == WORLD_KM_MAX);
	draw_checked(a);
	for (int i = 0; i < 40; ++i)
		press(a, KEY_DLEFT);
	CHECK(a->sizeChoice == WORLD_KM_MIN && a->settings.islandKm == WORLD_KM_DEFAULT);
	draw_checked(a);
	press(a, KEY_DRIGHT);
	CHECK(a->sizeChoice == WORLD_KM_MIN + 1);
	a->seedChoice = 314;
	/* Choosing does not change the island until it is generated. */
	CHECK(a->settings.worldSeed == seed && a->world.seed == (uint32_t)seed);
	const uint32_t before = world_checksum(&a->world);
	choose(a, ISLAND_GENERATE);
	CHECK(a->loadPending && a->settings.worldSeed == 314);
	/* Nothing moves until the host has built it. */
	press(a, KEY_B);
	CHECK(a->screen == F3DS_SCREEN_ISLAND && a->loadPending);
	int last = 0;
	const uint32_t revision = a->worldRevision;
	CHECK(app_load_world(a, progress, &last));
	CHECK(!a->loadPending && a->worldReady && a->worldRevision == revision + 1 && a->world.seed == 314);
	CHECK(a->world.vegetation == a->settings.vegetation);
	CHECK(a->world.km == WORLD_KM_MIN + 1 && a->settings.islandKm == WORLD_KM_MIN + 1 && !a->sizeReduced);
	CHECK(world_checksum(&a->world) != before && last == 100);
	draw_checked(a);
	static F3DSApp saved;
	app_init(&saved, dir);
	CHECK(saved.settings.islandKm == WORLD_KM_MIN + 1 && saved.sizeChoice == WORLD_KM_MIN + 1);
	/* The map fits whatever the size. */
	press(a, KEY_B);
	choose(a, MAIN_ISLAND);
	CHECK(a->sizeChoice == WORLD_KM_MIN + 1);
	select_row(a, ISLAND_SIZE);
	while (a->sizeChoice < WORLD_KM_DEFAULT)
		press(a, KEY_DRIGHT);
	choose(a, ISLAND_GENERATE);
	last = 0;
	CHECK(app_load_world(a, progress, &last));
	CHECK(a->worldRevision == revision + 2 && a->world.km == WORLD_KM_DEFAULT);
	draw_checked(a);
	press(a, KEY_B);
	CHECK(a->screen == F3DS_SCREEN_MAIN && a->selected == MAIN_ISLAND);
	/* The seed is remembered. */
	static F3DSApp b;
	app_init(&b, dir);
	CHECK(b.settings.worldSeed == 314);
}

static void travel(F3DSApp *a)
{
	press(a, KEY_START);
	choose(a, PAUSE_TRAVEL);
	CHECK(a->screen == F3DS_SCREEN_TRAVEL && app_audio_paused(a));
	F3DSSynthParams audio;
	app_audio_params(a, &audio);
	CHECK(!audio.active);
	const int count = a->world.siteCount;
	for (int r = 0; r <= count; ++r) {
		select_row(a, r);
		draw_checked(a);
	}
	press(a, KEY_DLEFT);
	CHECK(a->selected == (count > 8 ? count - 8 : 0));
	press(a, KEY_DRIGHT);
	press(a, KEY_DRIGHT);
	CHECK(a->selected == count);
	press(a, KEY_B);
	CHECK(a->screen == F3DS_SCREEN_PAUSE && a->selected == PAUSE_TRAVEL);
	for (int i = 0; i < count; ++i) {
		if (a->screen != F3DS_SCREEN_PAUSE)
			press(a, KEY_START);
		choose(a, PAUSE_TRAVEL);
		choose(a, i);
		const F3DSSite *site = &a->world.sites[i];
		CHECK(a->screen == F3DS_SCREEN_DRIVE && !strcmp(a->message, site->name));
		CHECKF(hypotf(a->car.pos.x - site->roadX, a->car.pos.z - site->roadZ) < 1.0f, "%s", site->name);
		draw_checked(a);
		F3DSView v;
		app_view(a, &v);
		CHECK(isfinite(v.eye.y) && v.eye.y > world_height(&a->world, v.eye.x, v.eye.z) + 0.3f);
	}
	/* Driving into the sea brings the car back to a road. */
	a->car.pos = fvec3(a->world.half - 200.0f, -1.5f, 0.0f);
	a->car.vx = a->car.vz = 0.0f;
	a->message[0] = '\0';
	for (int i = 0; i < 200 && !a->message[0]; ++i)
		frame(a, 0, 0, FRAME);
	CHECK(!strcmp(a->message, "Voiture sortie de l'eau"));
	CHECK(road_distance(a) < 1.0f && a->car.submerged == 0.0f);
	/* The edge of the island is never left. */
	a->car.pos = fvec3(0.0f, 0.0f, a->world.half + 5.0f);
	frame(a, 0, 0, FRAME);
	CHECK(road_distance(a) < 1.0f);
	/* The time of day runs while driving, in a cycle. */
	const float hour = a->hour;
	for (int i = 0; i < 300; ++i)
		frame(a, 0, 0, FRAME);
	CHECKF(fabsf(a->hour - hour - 10.0f * 24.0f / F3DS_DAY_SECONDS) < 0.05f, "%f -> %f", hour, a->hour);
	a->hour = 23.99f;
	for (int i = 0; i < 30; ++i)
		frame(a, 0, 0, FRAME);
	CHECK(a->hour >= 0.0f && a->hour < 1.0f);
}

static void flow(const char *dir)
{
	static F3DSApp a;
	app_init(&a, dir);
	CHECK(a.screen == F3DS_SCREEN_MAIN && !a.quit && !a.message[0]);
	CHECK(a.loadPending && !a.worldReady);
	/* Menus ignore keys while the island is still missing. */
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_MAIN);
	draw_checked(&a);
	F3DSView none;
	app_view(&a, &none);
	CHECK(!none.world);
	int last = 0;
	CHECK(app_load_world(&a, progress, &last));
	CHECK(a.worldReady && !a.loadPending && a.worldRevision == 1 && last == 100);
	F3DSSynthParams audio;
	app_audio_params(&a, &audio);
	CHECK(!audio.active);
	draw_checked(&a);

	/* Progression is an information screen. */
	choose(&a, MAIN_PROGRESSION);
	CHECK(a.screen == F3DS_SCREEN_PROGRESSION);
	draw_checked(&a);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_MAIN && a.selected == MAIN_PROGRESSION);

	choose(&a, MAIN_FREE);
	CHECK(a.screen == F3DS_SCREEN_CARS);
	for (int car = 0; car <= F3DS_CAR_COUNT; ++car) {
		select_row(&a, car);
		draw_checked(&a);
		if (car < F3DS_CAR_COUNT) CHECK(a.garage.selected == car);
	}
	choose(&a, 1);
	CHECK(a.screen == F3DS_SCREEN_WORKSHOP && a.garage.selected == 1);
	app_audio_params(&a, &audio);
	CHECK(audio.active && audio.speed == 0.0f);
	/* The garage engine revs while R is held. */
	const float idle = a.car.rpm;
	for (int i = 0; i < 45; ++i) frame(&a, 0, KEY_R, FRAME);
	CHECK(a.car.rpm > idle + 2000.0f);
	for (int i = 0; i < 90; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.car.rpm < idle + 200.0f);

	/* Every workshop page and row draws; B returns to the same entry. */
	for (int p = 0; p < F3DS_PAGE_COUNT; ++p) {
		choose(&a, p);
		CHECK(a.screen == F3DS_SCREEN_WORKSHOP_PAGE && (int)a.page == p);
		for (int r = 0; r <= workshop_item_count(a.page); ++r) {
			select_row(&a, r);
			draw_checked(&a);
		}
		press(&a, KEY_A); /* "back" row */
		CHECK(a.screen == F3DS_SCREEN_WORKSHOP && a.selected == p);
	}
	CHECK(!a.garageDirty);
	choose(&a, F3DS_PAGE_ENGINE);
	const float boost = a.garage.def[1].turboBoostBar;
	select_row(&a, 3);
	for (int i = 0; i < 5; ++i) press(&a, KEY_DRIGHT);
	CHECK(a.garage.def[1].turboBoostBar > boost && a.garageDirty);
	press(&a, KEY_B);

	/* Save, then reload in a second session. */
	choose(&a, HOME_SAVE);
	CHECK(!a.garageDirty && a.message[0]);
	draw_checked(&a);
	static F3DSApp b;
	app_init(&b, dir);
	CHECK(b.garage.selected == 1 && b.garage.def[1].turboBoostBar == a.garage.def[1].turboBoostBar);
	for (int i = 0; i < 150; ++i) frame(&a, 0, 0, FRAME);
	CHECK(!a.message[0]);

	/* Drive. */
	choose(&a, HOME_DRIVE);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	const FVec3 start = a.car.pos;
	for (int i = 0; i < 90; ++i) frame(&a, 0, KEY_A, FRAME);
	CHECK(a.car.speed > 5.0f);
	CHECK(fvec3_len(fvec3_sub(a.car.pos, start)) > 5.0f);
	draw_checked(&a);
	app_audio_params(&a, &audio);
	CHECK(audio.active && audio.speed > 5.0f);

	/* A gear request on a frame without a simulation step is not lost. */
	a.garage.def[1].manualTransmission = 1;
	a.car.gear = 2;
	a.car.shiftTimer = 0.0f;
	a.loop.accumulator = 0.0f;
	frame(&a, KEY_R, 0, 0.0f);
	CHECK(a.car.gear == 2);
	for (int i = 0; i < 30; ++i) frame(&a, 0, 0, FRAME);
	CHECKF(a.car.gear == 3, "gear %d", a.car.gear);
	a.garage.def[1].manualTransmission = 0;

	/* Camera toggle works while driving. */
	CHECK(a.camera.mode == F3DS_CAM_CHASE);
	press(&a, KEY_X);
	CHECK(a.camera.mode == F3DS_CAM_COCKPIT);
	app_audio_params(&a, &audio);
	CHECK(audio.cockpit);
	/* Bonnet, bumper, then back to the chase view; only the driver's seat sounds muffled. */
	press(&a, KEY_X);
	CHECK(a.camera.mode == F3DS_CAM_HOOD);
	app_audio_params(&a, &audio);
	CHECK(!audio.cockpit);
	press(&a, KEY_X);
	CHECK(a.camera.mode == F3DS_CAM_BUMPER);
	press(&a, KEY_X);
	CHECK(a.camera.mode == F3DS_CAM_CHASE);

	/* A long stall does not teleport the car; bad time steps are ignored. */
	const FVec3 before = a.car.pos;
	frame(&a, 0, 0, 5.0f);
	CHECK(fvec3_len(fvec3_sub(a.car.pos, before)) < 0.15f * fabsf(a.car.speed) + 0.5f);
	frame(&a, 0, 0, NAN);
	frame(&a, 0, 0, -1.0f);
	CHECK(isfinite(a.car.pos.x) && isfinite(a.car.speed));

	/* The pages of the lower screen: SELECT turns them, the stylus taps tabs and map. */
	a.lower.page = LS_PAGE_GAUGES;
	for (int i = 0; i < LS_PAGE_COUNT; ++i) {
		draw_checked(&a);
		press(&a, KEY_SELECT);
		CHECK(!a.mapVisible && a.screen == F3DS_SCREEN_DRIVE);
	}
	CHECK(a.lower.page == LS_PAGE_GAUGES);
	/* The car page in every state: cold and fine, then everything wrong at once. */
	a.lower.page = LS_PAGE_CAR;
	draw_checked(&a);
	a.car.engineTemp = 140.0f;
	a.car.engineHealth = 0.2f;
	a.car.draft = 1.0f;
	a.car.boost = 3.0f;
	a.car.rpm = 12000.0f;
	a.car.speed = 80.0f;
	for (int i = 0; i < 4; ++i) {
		a.car.tireTemp[i] = 190.0f - 150.0f * (float)(i & 1);
		a.car.tirePressure[i] = 0.0f;
		a.car.brakeTemp[i] = 1100.0f;
		a.car.damage[i] = 1.0f;
	}
	draw_checked(&a);
	a.car.engineTemp = -40.0f;
	a.car.speed = -5.0f;
	a.car.gear = 0;
	a.car.pos.y = 5000.0f;
	draw_checked(&a);
	vehicle_state_reset(&a.car, &a.garage.def[a.garage.selected], a.car.pos, 0.0f);
	a.lower.page = LS_PAGE_GAUGES;
	touch_tap(&a, 20, 232);
	CHECK(a.lower.page == LS_PAGE_MAP);
	draw_checked(&a);
	/* Zoom in with its button, then drag the map: it stops following the car. */
	const int zoom0 = a.lower.zoom;
	touch_tap(&a, LS_BTN_X + 5, LS_BTN_Y0 + 5);
	CHECK(a.lower.zoom == zoom0 + 1 && a.lower.follow);
	touch_drag(&a, 100, 100, 160, 140);
	CHECK(!a.lower.follow);
	draw_checked(&a);
	/* Two touches on a place with a road send the navigation there. */
	a.lower.zoom = 4;
	a.lower.headingUp = false;
	a.lower.panX = a.world.sites[0].x;
	a.lower.panZ = a.world.sites[0].z;
	gps_clear(&a.gps);
	touch_tap(&a, (int)LS_MAP_CX, (int)LS_MAP_CY);
	CHECK(a.lower.pickSet && !a.gps.active);
	draw_checked(&a);
	touch_tap(&a, (int)LS_MAP_CX, (int)LS_MAP_CY);
	CHECKF(a.gps.active && !a.lower.pickSet, "gps %d message %s", a.gps.active, a.message);
	draw_checked(&a);
	touch_tap(&a, 20, 232);
	touch_tap(&a, 280, 232);
	CHECK(a.lower.page == LS_PAGE_COPILOT);
	for (int i = 0; i < 20; ++i) frame(&a, 0, 0, 0.1f);
	draw_checked(&a);
	/* A touch on the page switches the voice of the co-driver. */
	CHECK(a.lower.voice);
	touch_tap(&a, 160, 100);
	CHECK(!a.lower.voice);
	draw_checked(&a);
	{
		int w[SPEECH_UTTERANCE_MAX], n = 0;
		float vol = 0.0f;
		for (int i = 0; i < 20; ++i) frame(&a, 0, 0, 0.1f);
		CHECK(!app_audio_voice(&a, w, &n, &vol));   /* silent: nothing is said */
		touch_tap(&a, 160, 100);
		CHECK(a.lower.voice);
		a.voiceWords[0] = SPEECH_GAUCHE;
		a.voiceWords[1] = SPEECH_TROIS;
		a.voiceCount = 2;
		CHECK(app_audio_voice(&a, w, &n, &vol) && n == 2 && w[0] == SPEECH_GAUCHE && w[1] == SPEECH_TROIS);
		CHECK(vol == a.settings.masterVolume && !app_audio_voice(&a, w, &n, &vol));
	}
	draw_checked(&a);
	touch_tap(&a, 230, 232);
	CHECK(a.lower.page == LS_PAGE_RACE);
	draw_checked(&a);
	a.lower.follow = true;
	a.lower.page = LS_PAGE_GAUGES;
	gps_clear(&a.gps);

	/* The map of the menus is still there. */
	a.mapVisible = true;
	draw_checked(&a);
	a.mapVisible = false;

	/* Lid closed: pause, and stay paused until asked. */
	app_suspend(&a);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && app_audio_paused(&a));
	const FVec3 paused = a.car.pos;
	const float pausedSpeed = a.car.speed;
	for (int i = 0; i < 60; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && a.car.pos.x == paused.x && a.car.speed == pausedSpeed);
	app_audio_params(&a, &audio);
	CHECK(!audio.active);
	draw_checked(&a);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE);

	/* Settings from pause, saved on exit; every row draws. */
	choose(&a, PAUSE_SETTINGS);
	CHECK(a.screen == F3DS_SCREEN_SETTINGS && app_audio_paused(&a));
	F3DSView view;
	app_view(&a, &view);
	CHECK(!view.garageScene);
	CHECK(a.settingsPage == -1);
	/* The list of pages, then every row of every page, draw without clipping. */
	for (int r = 0; r <= F3DS_SPAGE_COUNT; ++r) {
		select_row(&a, r);
		draw_checked(&a);
	}
	for (int p = 0; p < F3DS_SPAGE_COUNT; ++p) {
		CHECK(settings_page_size(p) > 0 && settings_page_name(p)[0]);
		for (int r = 0; r <= settings_page_size(p); ++r) {
			goto_setting(&a, p, r);
			draw_checked(&a);
		}
	}
	/* Every item is on exactly one page, and has a line of help. */
	for (int item = 0; item < settings_item_count(); ++item) {
		int found = 0;
		for (int p = 0; p < F3DS_SPAGE_COUNT; ++p)
			found += settings_item_row(p, item) >= 0;
		CHECKF(found == 1, "item %d on %d pages", item, found);
		CHECKF(settings_item_help(item)[0], "item %d without help", item);
	}
	press(&a, KEY_B);
	CHECK(a.settingsPage == -1 && a.selected == F3DS_SPAGE_COUNT - 1);
	int adjustable = -1, binding = -1;
	for (int r = 0; r < settings_page_size(F3DS_SPAGE_CONTROLS); ++r) {
		F3DSAction act;
		if (settings_item_binding(settings_page_item(F3DS_SPAGE_CONTROLS, r), &act) && act == F3DS_ACT_THROTTLE)
			binding = r;
	}
	adjustable = settings_page_size(F3DS_SPAGE_DISPLAY) - 1;
	CHECK(adjustable >= 0 && binding >= 0);
	const F3DSSettings old = a.settings;
	goto_setting(&a, F3DS_SPAGE_DISPLAY, adjustable);
	press(&a, KEY_DRIGHT);
	if (memcmp(&old, &a.settings, sizeof(old)) == 0) press(&a, KEY_DLEFT);
	CHECK(memcmp(&old, &a.settings, sizeof(old)) != 0 && a.settingsDirty);

	/* The driving aids menu, from the settings: each aid on its own. */
	int aids = -1;
	for (int r = 0; r < settings_page_size(F3DS_SPAGE_DRIVING); ++r)
		if (settings_item_aids(settings_page_item(F3DS_SPAGE_DRIVING, r))) aids = r;
	CHECK(aids >= 0);
	goto_setting(&a, F3DS_SPAGE_DRIVING, aids);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_AIDS && app_audio_paused(&a));
	app_view(&a, &view);
	CHECK(!view.garageScene);
	for (int aid = 0; aid < F3DS_AID_COUNT; ++aid) {
		const F3DSSettings before = a.settings;
		choose(&a, aid);
		draw_checked(&a);
		CHECK((a.settings.abs != before.abs) == (aid == F3DS_AID_ABS));
		CHECK((a.settings.tcs != before.tcs) == (aid == F3DS_AID_TCS));
		CHECK((a.settings.esc != before.esc) == (aid == F3DS_AID_ESC));
		choose(&a, aid);
		CHECK(!memcmp(&before, &a.settings, sizeof(before)));
	}
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_SETTINGS && a.selected == aids && a.settingsPage == F3DS_SPAGE_DRIVING);

	/* Rebinding: START cancels, a key assigns, SELECT does not open the map. */
	goto_setting(&a, F3DS_SPAGE_CONTROLS, binding);
	press(&a, KEY_A);
	CHECK(a.rebindAction == F3DS_ACT_THROTTLE);
	draw_checked(&a);
	press(&a, KEY_START);
	CHECK(a.rebindAction < 0 && a.screen == F3DS_SCREEN_SETTINGS);
	press(&a, KEY_A);
	press(&a, KEY_SELECT);
	CHECK(a.rebindAction == F3DS_ACT_THROTTLE && !a.mapVisible);
	press(&a, KEY_ZR);
	CHECK(a.rebindAction < 0 && a.settings.input.keys[F3DS_ACT_THROTTLE] == KEY_ZR);

	/* Free distances apply at once; the plants grow again on leaving. */
	int veg, near, style, ink, smooth, pv, pn, ps, pi, pm;
	CHECK(find_setting(&a, "Style", &ps, &style) && find_setting(&a, "Contours", &pi, &ink) &&
		find_setting(&a, "Anticrénelage", &pm, &smooth) && find_setting(&a, "Végétation", &pv, &veg) &&
		find_setting(&a, "Détail proche", &pn, &near));
	/* The realistic look is the default; cel shading with outlines is a choice, and both can go. */
	CHECK(a.settings.style == F3DS_STYLE_REAL);
	a.settings.style = F3DS_STYLE_CEL;
	app_view(&a, &view);
	CHECK(view.cel && view.outlines && view.antiAlias == F3DS_AA_X4);
	goto_setting(&a, pi, ink);
	press(&a, KEY_DRIGHT);
	app_view(&a, &view);
	CHECK(view.cel && !view.outlines);
	press(&a, KEY_DRIGHT);
	goto_setting(&a, ps, style);
	press(&a, KEY_DRIGHT);
	app_view(&a, &view);
	CHECK(a.settings.style == F3DS_STYLE_REAL && !view.cel && !view.outlines);
	/* Outlines belong to the cel style: nothing changes in the other. */
	goto_setting(&a, pi, ink);
	press(&a, KEY_DRIGHT);
	CHECK(a.settings.outlines);
	goto_setting(&a, ps, style);
	press(&a, KEY_DLEFT);
	app_view(&a, &view);
	CHECK(view.cel && view.outlines);
	/* Anti-aliasing: x4 to start with, then off, x2 and x4 again. */
	goto_setting(&a, pm, smooth);
	for (int level = 1; level <= F3DS_AA_COUNT; ++level) {
		press(&a, KEY_DRIGHT);
		app_view(&a, &view);
		CHECK(view.antiAlias == (F3DS_AA_X4 + level) % F3DS_AA_COUNT);
	}
	press(&a, KEY_DLEFT);
	CHECK(a.settings.antiAlias == F3DS_AA_X2);
	press(&a, KEY_DRIGHT);
	const uint32_t revision = a.worldRevision;
	goto_setting(&a, pn, near);
	press(&a, KEY_DRIGHT);
	app_view(&a, &view);
	CHECK(a.settings.lodNear == 260 && view.lodNear == 260.0f && view.lodMid == (float)a.settings.lodMid);
	press(&a, KEY_DLEFT);
	goto_setting(&a, pv, veg);
	press(&a, KEY_DLEFT);
	press(&a, KEY_DLEFT);
	CHECK(a.settings.vegetation == 90 && a.world.vegetation == 100 && a.worldRevision == revision);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_SETTINGS && a.settingsPage == -1);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && a.selected == PAUSE_SETTINGS && !a.settingsDirty);
	CHECK(a.world.vegetation == 90 && a.worldRevision == revision + 1);
	app_init(&b, dir);
	CHECK(b.settings.input.keys[F3DS_ACT_THROTTLE] == KEY_ZR);

	/* From the pause menu the aids reach the simulation on the next step. */
	choose(&a, PAUSE_AIDS);
	CHECK(a.screen == F3DS_SCREEN_AIDS && app_audio_paused(&a));
	choose(&a, F3DS_AID_ESC);
	choose(&a, F3DS_AID_ABS);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && a.selected == PAUSE_AIDS && !a.settingsDirty);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	frame(&a, 0, 0, FRAME);
	CHECK(a.input.escEnabled == 0 && a.input.absEnabled == 0 && a.input.tcsEnabled == 1);
	F3DSSettings saved;
	CHECK(settings_load(&saved, a.settingsPath) && !saved.esc && !saved.abs && saved.tcs);
	press(&a, KEY_START);
	choose(&a, PAUSE_AIDS);
	choose(&a, F3DS_AID_ESC);
	choose(&a, F3DS_AID_ABS);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && a.settings.esc && a.settings.abs);

	/* B leaves the menus without braking or selecting reverse; a new press
	 * brakes as usual. */
	choose(&a, PAUSE_RESET);
	press(&a, KEY_START);
	frame(&a, KEY_B, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	for (int i = 0; i < 60; ++i) frame(&a, 0, KEY_B, FRAME);
	CHECK(a.car.gear == 1 && a.input.brake == 0.0f);
	frame(&a, 0, 0, FRAME);
	for (int i = 0; i < 60; ++i) frame(&a, 0, KEY_B, FRAME);
	CHECKF(a.input.brake > 0.5f && a.car.gear == 0, "brake %f gear %d", a.input.brake, a.car.gear);
	frame(&a, 0, 0, FRAME);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE);

	choose(&a, PAUSE_MAP);
	CHECK(a.mapVisible);
	const int sel = a.selected;
	press(&a, KEY_DDOWN);
	CHECK(a.selected == sel);
	press(&a, KEY_B);
	CHECK(!a.mapVisible && a.screen == F3DS_SCREEN_PAUSE);

	/* The new binding drives the car. */
	choose(&a, PAUSE_RESET);
	CHECK(a.screen == F3DS_SCREEN_DRIVE && fabsf(a.car.speed) < 0.5f);
	CHECK(road_distance(&a) < 1.0f);
	for (int i = 0; i < 60; ++i) frame(&a, 0, KEY_ZR, FRAME);
	CHECK(a.car.speed > 3.0f);

	travel(&a);

	/* A fixed time of day is applied when leaving the settings. */
	press(&a, KEY_START);
	choose(&a, PAUSE_SETTINGS);
	a.settings.timeMode = F3DS_TIME_NIGHT;
	press(&a, KEY_B);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	for (int i = 0; i < 60; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.hour == settings_hour(F3DS_TIME_NIGHT));

	/* Pause -> workshop -> immediate change -> drive. */
	press(&a, KEY_START);
	choose(&a, PAUSE_WORKSHOP);
	CHECK(a.screen == F3DS_SCREEN_WORKSHOP && a.selected == HOME_DRIVE && a.car.speed == 0.0f);
	app_view(&a, &view);
	CHECK(view.garageScene && !view.cockpit);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	press(&a, KEY_START);
	choose(&a, PAUSE_CARS);
	CHECK(a.screen == F3DS_SCREEN_CARS && a.selected == 1);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_MAIN);

	island(&a, dir);

	/* Restore factory settings. */
	choose(&a, MAIN_FREE);
	choose(&a, 1);
	choose(&a, HOME_RESTORE);
	CHECK(a.garage.def[1].turboBoostBar == boost && a.garageDirty);

	/* Leaving the workshop does not save; quitting warns. */
	press(&a, KEY_B);
	press(&a, KEY_B);
	choose(&a, MAIN_QUIT);
	CHECK(a.screen == F3DS_SCREEN_CONFIRM_QUIT && !a.quit);
	draw_checked(&a);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_MAIN);
	choose(&a, MAIN_QUIT);
	press(&a, KEY_A);
	CHECK(a.quit);
	app_shutdown(&a);
	launch(&b, dir);
	CHECK(b.garage.def[1].turboBoostBar != boost); /* the saved build survived */
	choose(&b, MAIN_QUIT);
	CHECK(b.quit);

	/* A damaged garage is reported, not silently accepted. */
	char path[200];
	snprintf(path, sizeof(path), "%s/saves/free_garage.bin", dir);
	FILE *f = fopen(path, "wb");
	fputs("garbage", f);
	fclose(f);
	strcat(path, ".bak");
	remove(path);
	app_free(&b);
	app_init(&b, dir);
	CHECK(b.message[0] && b.garage.def[1].turboBoostBar == boost);
	draw_checked(&b);
	app_free(&a);
	app_free(&b);
}

static void install_demo(const char *dir)
{
	char cmd[400];
	snprintf(cmd, sizeof(cmd), "mkdir -p '%s/models/cars' && cp -r models/demo/cars/demo-coupe '%s/models/cars/'", dir, dir);
	CHECK(system(cmd) == 0);
}

/* Imported bodies: preview, wheels, cancel, save and reload. */
static void models_flow(const char *dir)
{
	install_demo(dir);
	static F3DSApp a, b;
	launch(&a, dir);
	const int car = a.garage.selected;
	CHECK(!a.custom.slot[car].active && !catalog_is_custom(car));
	choose(&a, MAIN_FREE);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_WORKSHOP);
	draw_checked(&a);
	choose(&a, HOME_MODEL);
	CHECK(a.screen == F3DS_SCREEN_MODELS && a.modelCount == 1 && a.selected == 0);
	draw_checked(&a);
	const uint32_t rev = a.modelRevision;
	press(&a, KEY_DDOWN);
	CHECK(a.selected == 1 && a.custom.slot[car].active && catalog_is_custom(car) &&
		a.modelView[car] == &a.models[car] && a.modelRevision > rev);
	CHECK(catalog_visual(car)->halfLength > 2.0f && catalog_visual(car)->halfLength < 2.3f);
	draw_checked(&a);
	/* Cancelling puts the stock body back. */
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_WORKSHOP && !a.custom.slot[car].active && !catalog_is_custom(car) &&
		a.modelView[car] == NULL);
	/* Choose it for good, then move the wheels. */
	choose(&a, HOME_MODEL);
	press(&a, KEY_DDOWN);
	CHECK(a.custom.slot[car].active);
	select_row(&a, 2);
	draw_checked(&a);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_WHEELS);
	draw_checked(&a);
	const F3DSWheelTune start = a.custom.slot[car].tune;
	CHECK(fabsf(start.x[0] - 0.78f) < 1e-4f && fabsf(start.z[1] + 1.30f) < 1e-4f && start.radius == 0.31f);
	for (int i = 0; i < 3; ++i)
		press(&a, KEY_DRIGHT);
	CHECK(fabsf(a.custom.slot[car].tune.x[0] - start.x[0] - 0.06f) < 1e-4f);
	F3DSWheelSpot spot;
	catalog_wheel(car, &a.garage.def[car], 0, &spot);
	CHECK(fabsf(spot.x - start.x[0] - 0.06f) < 1e-4f && spot.z == start.z[0]);
	select_row(&a, WHEEL_RADIUS_ROW);
	for (int i = 0; i < 100; ++i)
		press(&a, KEY_DRIGHT);          /* stops at the limit instead of breaking */
	CHECK(custom_tune_valid(&a.custom.slot[car].tune) && a.custom.slot[car].tune.radius <= 0.8f + 1e-4f);
	draw_checked(&a);
	press(&a, KEY_B);                   /* wheels back as they were */
	CHECK(a.screen == F3DS_SCREEN_MODELS && fabsf(a.custom.slot[car].tune.x[0] - start.x[0]) < 1e-5f &&
		a.custom.slot[car].tune.radius == start.radius);
	select_row(&a, 2);
	press(&a, KEY_A);
	for (int i = 0; i < 2; ++i)
		press(&a, KEY_DRIGHT);
	const float chosen = a.custom.slot[car].tune.x[0];
	choose(&a, WHEEL_DONE_ROW);
	CHECK(a.screen == F3DS_SCREEN_MODELS && a.message[0]);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_WORKSHOP && a.custom.slot[car].active &&
		fabsf(a.custom.slot[car].tune.x[0] - chosen) < 1e-5f);
	/* A new session finds the body and the wheels. */
	app_free(&a);
	CHECK(!catalog_is_custom(car));
	launch(&b, dir);
	CHECK(b.custom.slot[car].active && catalog_is_custom(car) && b.modelView[car] &&
		fabsf(b.custom.slot[car].tune.x[0] - chosen) < 1e-5f && !strcmp(b.custom.slot[car].dir, "demo-coupe"));
	/* Back to the stock body, confirmed. */
	choose(&b, MAIN_FREE);
	press(&b, KEY_A);
	choose(&b, HOME_MODEL);
	CHECK(b.selected == 1);
	select_row(&b, 0);
	press(&b, KEY_A);
	CHECK(b.screen == F3DS_SCREEN_WORKSHOP && !b.custom.slot[car].active && !catalog_is_custom(car));
	app_free(&b);
	/* A package that disappeared is reported, not fatal. */
	char cmd[300];
	snprintf(cmd, sizeof(cmd), "rm -rf '%s/models/cars/demo-coupe'", dir);
	CHECK(system(cmd) == 0);
	app_init(&b, dir);
	CHECK(!b.custom.slot[car].active && !catalog_is_custom(car));
	app_free(&b);
	install_demo(dir);
}


/* Progression: a new career, a purchase, the save with its island, the return
 * to Free mode and the continued career. */
static void career_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	const int freeCar = a.garage.selected;
	const int freeSeed = a.settings.worldSeed;
	choose(&a, MAIN_PROGRESSION);
	CHECK(a.screen == F3DS_SCREEN_PROGRESSION && !a.careerSave);
	press(&a, KEY_A); /* Continue with no save */
	CHECK(a.screen == F3DS_SCREEN_PROGRESSION && a.message[0]);
	choose(&a, PROG_NEW);
	CHECK(a.screen == F3DS_SCREEN_STARTER);
	draw_checked(&a);
	for (int i = 0; i < 4; ++i) { select_row(&a, i); draw_checked(&a); }
	select_row(&a, 1);
	const int starter = a.starter[1];
	press(&a, KEY_A);
	CHECK(a.career.active && a.loadPending);
	CHECK(app_load_world(&a, NULL, NULL));
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.garage.selected == starter);
	CHECK(a.career.d.money == CAREER_START_MONEY && career_owns(&a.career, starter));
	CHECK(a.world.seed == a.career.d.seed);
	const uint32_t seed = a.career.d.seed;
	for (int i = 0; i < CAREER_COUNT; ++i) { select_row(&a, i); draw_checked(&a); }
	/* The garage lists only the owned cars. */
	choose(&a, CAREER_GARAGE);
	CHECK(a.screen == F3DS_SCREEN_CARS);
	int rows[F3DS_CAR_COUNT];
	CHECK(app_car_rows(&a, rows) == 1 && rows[0] == starter);
	draw_checked(&a);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_CAREER);
	/* A car too expensive is refused, nothing is taken. */
	choose(&a, CAREER_SHOP);
	CHECK(a.screen == F3DS_SCREEN_SHOP);
	draw_checked(&a);
	const int n = app_shop_rows(&a, rows);
	CHECK(n == F3DS_CAR_COUNT - 1);
	int dear = -1;
	for (int i = 0; i < n; ++i)
		if (career_car_price(rows[i]) > a.career.d.money) dear = i;
	CHECK(dear >= 0);
	select_row(&a, dear);
	press(&a, KEY_A);
	CHECK(!career_owns(&a.career, rows[dear]) && a.career.d.money == CAREER_START_MONEY);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.garage.selected == starter);
	/* Money buys a car. */
	career_add_money(&a.career, 50000);
	choose(&a, CAREER_SHOP);
	const int bought = rows[0] == starter ? rows[1] : app_shop_rows(&a, rows) ? rows[0] : 0;
	app_shop_rows(&a, rows);
	select_row(&a, 0);
	const int first = rows[0];
	const int money = a.career.d.money;
	press(&a, KEY_A);
	(void)bought;
	CHECK(career_owns(&a.career, first) && a.career.d.money == money - career_car_price(first) && a.careerDirty);
	press(&a, KEY_B);
	/* Leaving with unsaved changes asks first, and discards them. */
	choose(&a, CAREER_LEAVE);
	CHECK(a.screen == F3DS_SCREEN_CONFIRM_LEAVE);
	draw_checked(&a);
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.career.active);
	choose(&a, CAREER_SAVE);
	CHECK(!a.careerDirty && a.careerSave);
	choose(&a, CAREER_LEAVE);
	CHECK(a.screen == F3DS_SCREEN_MAIN && !a.career.active && a.loadPending);
	CHECK(app_load_world(&a, NULL, NULL));
	CHECK(a.garage.selected == freeCar && a.settings.worldSeed == freeSeed && a.world.seed == (uint32_t)freeSeed);
	/* Continue: the saved island, garage and money come back. */
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_CONTINUE);
	CHECK(a.career.active && a.loadPending);
	CHECK(app_load_world(&a, NULL, NULL));
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.career.d.seed == seed && a.world.seed == seed);
	CHECK(career_owns(&a.career, first) && a.career.d.money == money - career_car_price(first));
	/* Driving: the damage is kept, the repair is paid. */
	CHECK(a.world.garageCount >= 1 && a.garageAt >= 0);
	const F3DSGarageSpot gs = a.world.garage[a.garageAt];
	CHECK(hypotf(a.car.pos.x - gs.doorX, a.car.pos.z - gs.doorZ) < 1.5f); /* the career resumes in a garage */
	choose(&a, CAREER_DRIVE);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	for (int i = 0; i < 30; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_DRIVE); /* leaving does not go straight back in */
	/* On the road: no fast travel, no workshop, no repair; only leaving. */
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE);
	{
		int pr[PAUSE_COUNT];
		const int pn = app_pause_rows(&a, pr);
		bool travel = false, workshop = false, cars = false;
		for (int i = 0; i < pn; ++i) {
			travel |= pr[i] == PAUSE_TRAVEL;
			workshop |= pr[i] == PAUSE_WORKSHOP;
			cars |= pr[i] == PAUSE_CARS;
		}
		CHECK(pn >= 5 && !travel && !workshop && !cars && pr[pn - 1] == PAUSE_MAIN);
		for (int i = 0; i < pn; ++i) { select_row(&a, i); draw_checked(&a); }
	}
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	/* Away from the garage, then back onto its forecourt: the garage opens. */
	a.car.pos.x = gs.doorX + 60.0f * cosf(gs.yaw);
	a.car.pos.z = gs.doorZ - 60.0f * sinf(gs.yaw);
	for (int i = 0; i < 40; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_DRIVE && !a.garageLatch);
	a.car.pos.x = gs.doorX;
	a.car.pos.z = gs.doorZ;
	a.car.speed = 0.0f;
	for (int i = 0; i < 40 && a.screen == F3DS_SCREEN_DRIVE; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_CAREER && hypotf(a.car.pos.x - gs.doorX, a.car.pos.z - gs.doorZ) < 1.5f);
	draw_checked(&a);
	/* The map shows the garages and what may be abandoned nearby. */
	a.mapVisible = true;
	draw_checked(&a);
	a.mapVisible = false;
	app_free(&a);
}

/* The "?" of the map: where an abandoned car lies, never which one. */
static void wreck_marks_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_NEW);
	press(&a, KEY_A);
	CHECK(app_load_world(&a, NULL, NULL));
	F3DSProp w;
	bool have = false;
	for (int sz = 0; sz < a.world.sectors && !have; ++sz)
		for (int sx = 0; sx < a.world.sectors && !have; ++sx)
			have = props_wreck(&a.world, sx, sz, &w);
	CHECK(have);
	if (have) {
		choose(&a, CAREER_DRIVE);
		CHECK(a.screen == F3DS_SCREEN_DRIVE);
		a.car.pos.x = w.x + 120.0f;
		a.car.pos.z = w.z;
		for (int i = 0; i < 40; ++i) frame(&a, 0, 0, FRAME);
		bool seen = false;
		for (int i = 0; i < a.wreckMarkCount; ++i)
			seen |= a.wreckMark[i][0] == w.x && a.wreckMark[i][1] == w.z;
		CHECKF(seen, "%d marks", a.wreckMarkCount);
		draw_checked(&a);
		a.mapVisible = true;
		draw_checked(&a);
		a.mapVisible = false;
		/* Found: the mark goes. */
		career_wreck_found(&a.career, &a.garage, wreck_key(w.x, w.z), w.variant);
		a.wreckMarkStale = true;
		for (int i = 0; i < 40; ++i) frame(&a, 0, 0, FRAME);
		seen = false;
		for (int i = 0; i < a.wreckMarkCount; ++i)
			seen |= a.wreckMark[i][0] == w.x && a.wreckMark[i][1] == w.z;
		CHECK(!seen);
		/* Far from it nothing is marked. */
		a.car.pos.x = w.x + 1000.0f;
		for (int i = 0; i < 40; ++i) frame(&a, 0, 0, FRAME);
		for (int i = 0; i < a.wreckMarkCount; ++i)
			CHECK(hypotf(a.wreckMark[i][0] - a.car.pos.x, a.wreckMark[i][1] - a.car.pos.z) <= WRECK_MARK_RADIUS + 1.0f);
	}
	app_free(&a);
}

/* Random input for a long time: nothing may leave its valid range. */
/* Fuel: burnt on the road, poured at a pump, dry, towed. */
static void fuel_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_NEW);
	press(&a, KEY_A);
	CHECK(app_load_world(&a, NULL, NULL));
	CHECK(a.world.stationCount >= 1 && a.world.stationCount <= a.world.garageCount);
	/* The board of the garage: the closest starts first, each row can be raced. */
	{
		int rows[BOARD_ROWS];
		const int n = app_board_rows(&a, rows);
		CHECK(n >= 1 && n <= BOARD_ROWS);
		const F3DSGarageSpot *gs = &a.world.garage[a.garageAt];
		float last = -1.0f;
		for (int i = 0; i < n; ++i) {
			const F3DSCourse *bc = &a.courses.course[rows[i]];
			const float d = hypotf(bc->startX - gs->doorX, bc->startZ - gs->doorZ);
			CHECK(d >= last);
			last = d;
			for (int j = 0; j < i; ++j)
				CHECK(rows[j] != rows[i]);
		}
		choose(&a, CAREER_BOARD);
		CHECK(a.screen == F3DS_SCREEN_BOARD);
		for (int i = 0; i <= n; ++i) { select_row(&a, i); draw_checked(&a); }
		press(&a, KEY_B);
		CHECK(a.screen == F3DS_SCREEN_CAREER && a.selected == CAREER_BOARD);
		choose(&a, CAREER_BOARD);
		choose(&a, n - 1);
		CHECK(a.screen == F3DS_SCREEN_RACE_MENU && a.courseChoice == rows[n - 1]);
		press(&a, KEY_B);
		while (a.screen != F3DS_SCREEN_CAREER && a.screen != F3DS_SCREEN_DRIVE)
			press(&a, KEY_B);
		CHECK(a.screen == F3DS_SCREEN_CAREER);
	}
	choose(&a, CAREER_DRIVE);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	const int car = a.garage.selected;
	CHECK(a.career.d.fuel[car] > 0.999f);
	for (int i = 0; i < 60; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.career.d.fuel[car] < 1.0f && a.career.d.fuel[car] > 0.99f);
	draw_checked(&a);
	/* Dry: the pedal does nothing, the pause menu offers the tow truck. */
	a.car.vx = a.car.vz = a.car.speed = 0.0f;
	a.career.d.fuel[car] = 0.0f;
	a.career.d.money = 1000;
	for (int i = 0; i < 60; ++i) frame(&a, 0, KEY_A, FRAME);
	CHECK(fabsf(a.car.speed) < 1.5f && a.career.d.fuel[car] == 0.0f);
	/* The same pedal with fuel moves the car. */
	a.career.d.fuel[car] = 0.5f;
	float fastest = 0.0f; /* it may reach a tree before the end: the best speed counts */
	for (int i = 0; i < 150; ++i) {
		frame(&a, 0, KEY_A, FRAME);
		fastest = fmaxf(fastest, fabsf(a.car.speed));
	}
	CHECKF(fastest > 2.5f, "speed %.2f", fastest);
	a.career.d.fuel[car] = 0.0f;
	a.car.vx = a.car.vz = a.car.speed = 0.0f;
	draw_checked(&a);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE);
	int rows[PAUSE_COUNT];
	const int n = app_pause_rows(&a, rows);
	CHECK(rows[n - 2] == PAUSE_TOW && rows[n - 1] == PAUSE_MAIN);
	draw_checked(&a);
	select_row(&a, n - 2);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_CAREER);
	CHECK(a.career.d.fuel[car] >= 0.2f && a.career.d.money == 1000 - CAREER_TOW_FEE);
	/* With fuel left the offer is not there. */
	choose(&a, CAREER_DRIVE);
	press(&a, KEY_START);
	const int n2 = app_pause_rows(&a, rows);
	CHECK(rows[n2 - 1] == PAUSE_MAIN && (n2 < 2 || rows[n2 - 2] != PAUSE_TOW));
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	/* At a pump, stopped: the tank fills and the money goes. */
	if (a.world.stationCount > 0) {
		const F3DSGarageSpot *st = &a.world.station[0];
		a.career.d.fuel[car] = 0.4f;
		a.career.d.money = 5000;
		a.car.pos.x = st->doorX;
		a.car.pos.z = st->doorZ;
		a.car.vx = a.car.vz = a.car.speed = 0.0f;
		for (int i = 0; i < 30; ++i) frame(&a, 0, 0, FRAME);
		CHECK(a.refuelling && a.career.d.fuel[car] > 0.4f && a.career.d.money < 5000);
		draw_checked(&a);
		for (int i = 0; i < 30 * 12 && a.career.d.fuel[car] < 1.0f; ++i) frame(&a, 0, 0, FRAME);
		CHECK(a.career.d.fuel[car] == 1.0f && a.career.d.money < 5000 && a.career.d.money > 4500);
		/* Driving past does not pour: it is the stop that counts. */
		a.car.vx = 12.0f; a.car.speed = 12.0f;
		a.career.d.fuel[car] = 0.5f;
		frame(&a, 0, 0, FRAME);
		CHECK(!a.refuelling);
	}
	app_free(&a);
}

/* Navigation: pick a place on the map from the pause menu, follow it, arrive. */
static void gps_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_NEW);
	press(&a, KEY_A);
	CHECK(app_load_world(&a, NULL, NULL));
	choose(&a, CAREER_DRIVE);
	CHECK(a.screen == F3DS_SCREEN_DRIVE && a.gpsReady && !a.gps.active);
	const F3DSCourse *course = &a.courses.course[a.courses.count - 1];
	draw_checked(&a);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_PAUSE);
	int rows[PAUSE_COUNT];
	const int n = app_pause_rows(&a, rows);
	int mapRow = -1;
	for (int i = 0; i < n; ++i)
		if (rows[i] == PAUSE_MAP) mapRow = i;
	CHECK(mapRow >= 0);
	choose(&a, mapRow);
	CHECK(a.mapVisible && fabsf(a.mapCursorX - a.car.pos.x) < 0.01f);
	/* The d-pad moves the cursor: east is to the left on the map. */
	const float cx = a.mapCursorX, cz = a.mapCursorZ;
	press(&a, KEY_DUP);
	CHECK(a.mapCursorZ > cz && a.mapCursorX == cx);
	press(&a, KEY_DLEFT);
	CHECK(a.mapCursorX > cx);
	press(&a, KEY_DRIGHT);
	press(&a, KEY_DRIGHT);
	CHECK(a.mapCursorX < cx);
	/* Out in the sea: refused. */
	a.mapCursorX = -a.world.half;
	a.mapCursorZ = -a.world.half;
	press(&a, KEY_A);
	CHECK(a.mapVisible && (a.gps.active ? hypotf(a.gps.destX - a.mapCursorX, a.gps.destZ - a.mapCursorZ) < GPS_SNAP : true));
	gps_clear(&a.gps);
	/* At a place with a road: a route. */
	a.mapCursorX = course->endX;
	a.mapCursorZ = course->endZ;
	press(&a, KEY_A);
	CHECK(a.gps.active && a.gps.route.length > 100.0f && a.mapVisible);
	draw_checked(&a);
	/* A second A on the same spot cancels it; once more brings it back. */
	press(&a, KEY_A);
	CHECK(!a.gps.active);
	press(&a, KEY_A);
	CHECK(a.gps.active);
	press(&a, KEY_B);
	CHECK(!a.mapVisible && a.screen == F3DS_SCREEN_PAUSE);
	press(&a, KEY_START);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	for (int i = 0; i < 20; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.gps.active && a.gps.remaining > 100.0f);
	draw_checked(&a);
	/* SELECT while driving turns the pages of the lower screen, the route stays drawn. */
	const int page0 = a.lower.page;
	press(&a, KEY_SELECT);
	CHECK(a.lower.page == (page0 + 1) % LS_PAGE_COUNT && !a.mapVisible);
	draw_checked(&a);
	a.lower.page = LS_PAGE_MAP;
	draw_checked(&a);
	/* Drive it: the car put near the end, the trip ends by itself. */
	float x, z, yaw;
	route_at(&a.gps.route, a.gps.route.length - 12.0f, &x, &z, &yaw);
	a.car.pos.x = x;
	a.car.pos.z = z;
	a.car.vx = a.car.vz = a.car.speed = 0.0f;
	for (int i = 0; i < 10 && a.gps.active; ++i) frame(&a, 0, 0, FRAME);
	CHECK(!a.gps.active);
	draw_checked(&a);
	/* Regions: the name shows on entering one, then goes. */
	CHECK(a.regions.count >= 2 && a.regionNow >= 0);
	const int other = (a.regionNow + 1) % a.regions.count;
	a.car.pos.x = a.regions.region[other].x;
	a.car.pos.z = a.regions.region[other].z;
	a.car.vx = a.car.vz = a.car.speed = 0.0f;
	frame(&a, 0, 0, FRAME);
	CHECK(a.regionNow == other && a.regionBanner > 3.0f);
	draw_checked(&a);
	for (int i = 0; i < 160 && a.regionBanner > 0.0f; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.regionBanner <= 0.0f);
	app_free(&a);
}

static void fuzz(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	static const u32 keys[] = { KEY_A, KEY_A, KEY_A, KEY_B, KEY_START, KEY_SELECT, KEY_DUP,
		KEY_DDOWN, KEY_DDOWN, KEY_DDOWN, KEY_DLEFT, KEY_DRIGHT, KEY_DRIGHT, KEY_X, KEY_Y, KEY_L, KEY_R,
		KEY_ZL, KEY_ZR };
	srand(1234);
	int visited = 0, bad = 0, islands = 0;
	u32 held = 0;
	const int allScreens = (1 << (F3DS_SCREEN_EVENTS + 1)) - 1;
	const int rareScreens = (1 << F3DS_SCREEN_RACE_RESULT) | (1 << F3DS_SCREEN_WHEELS) | (1 << F3DS_SCREEN_CAREER) |
		(1 << F3DS_SCREEN_STARTER) | (1 << F3DS_SCREEN_SHOP) | (1 << F3DS_SCREEN_CONFIRM_LEAVE) | (1 << F3DS_SCREEN_ENGINES) |
		(1 << F3DS_SCREEN_DYNO) | (1 << F3DS_SCREEN_BOARD) | (1 << F3DS_SCREEN_PHOTO) | (1 << F3DS_SCREEN_EVENTS);
	/* At least 200000 frames, more until every screen random input can reach has been seen. */
	for (int i = 0; i < 1500000 && (i < 200000 || (visited | rareScreens) != allScreens); ++i) {
		F3DSRawInput raw;
		memset(&raw, 0, sizeof(raw));
		if (rand() % 4 == 0) {
			raw.down = raw.repeat = keys[rand() % (int)(sizeof(keys) / sizeof(keys[0]))];
		}
		if (rand() % 20 == 0) held = keys[rand() % (int)(sizeof(keys) / sizeof(keys[0]))];
		raw.held = held | raw.down;
		raw.circleX = rand() % 321 - 160;
		raw.cstickX = rand() % 321 - 160;
		app_update(&a, &raw, (float)(rand() % 100) / 1000.0f);
		/* Generating takes seconds: only a few of the requested islands. */
		if (a.loadPending && islands < 3) {
			CHECK(app_load_world(&a, NULL, NULL));
			++islands;
		}
		a.loadPending = false;
		if (a.quit) a.quit = false;
		visited |= 1 << a.screen;
		if (!isfinite(a.car.pos.x) || !isfinite(a.car.pos.y) || !isfinite(a.car.pos.z) ||
		    !isfinite(a.car.speed) || !isfinite(a.car.rpm) || !isfinite(a.camera.eye.x) ||
		    !settings_valid(&a.settings) || !vehicle_def_valid(&a.garage.def[a.garage.selected]) ||
		    a.screen > F3DS_SCREEN_EVENTS)
			bad++;
		if (i % 97 == 0) draw_checked(&a);
	}
	CHECKF(bad == 0, "%d invalid frames", bad);
	/* The result screen needs a finished race, the wheel screen a chosen body (see
	 * models_flow): random input does not get there. */
	const int rare = (1 << F3DS_SCREEN_RACE_RESULT) | (1 << F3DS_SCREEN_WHEELS) | (1 << F3DS_SCREEN_CAREER) |
		(1 << F3DS_SCREEN_STARTER) | (1 << F3DS_SCREEN_SHOP) | (1 << F3DS_SCREEN_CONFIRM_LEAVE) | (1 << F3DS_SCREEN_ENGINES) | (1 << F3DS_SCREEN_DYNO) | (1 << F3DS_SCREEN_BOARD) | (1 << F3DS_SCREEN_PHOTO) | (1 << F3DS_SCREEN_EVENTS);
	CHECKF((visited | rare) == (1 << (F3DS_SCREEN_EVENTS + 1)) - 1, "visited %x", visited);
	app_free(&a);
}

/* Photo mode: from the pause menu, a free camera, the look, and the file asked for. */
static void photo_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_NEW);
	press(&a, KEY_A);
	CHECK(app_load_world(&a, NULL, NULL));
	choose(&a, CAREER_DRIVE);
	CHECK(a.screen == F3DS_SCREEN_DRIVE);
	press(&a, KEY_START);
	int rows[PAUSE_COUNT];
	const int n = app_pause_rows(&a, rows);
	int at = -1;
	for (int i = 0; i < n; ++i)
		if (rows[i] == PAUSE_PHOTO) at = i;
	CHECK(at >= 0);
	choose(&a, at);
	CHECK(a.screen == F3DS_SCREEN_PHOTO && a.photoPanel && app_audio_paused(&a));
	F3DSView v;
	app_view(&a, &v);
	CHECK(!v.garageScene && !v.graded && v.bars == 0.0f && v.state == &a.photoCar);
	/* Every row of the panel fits the screen. */
	for (int row = 0; row < F3DS_PHOTO_ROW_COUNT; ++row) {
		select_row(&a, row);
		draw_checked(&a);
	}
	/* The look: a filter tints the light, a frame adds bars, weather is forced. */
	select_row(&a, F3DS_PHOTO_ROW_FILTER);
	press(&a, KEY_DRIGHT);
	CHECK(a.photo.filter == F3DS_PHOTO_FILTER_WARM);
	app_view(&a, &v);
	CHECK(v.graded && v.gradeSun[0] > v.gradeSun[2]);
	select_row(&a, F3DS_PHOTO_ROW_FRAME);
	press(&a, KEY_DRIGHT);
	press(&a, KEY_DRIGHT);
	app_view(&a, &v);
	CHECK(v.bars == photo_frame_bars(F3DS_PHOTO_FRAME_CINEMA));
	select_row(&a, F3DS_PHOTO_ROW_WEATHER);
	press(&a, KEY_DRIGHT);
	press(&a, KEY_DRIGHT);
	app_view(&a, &v);
	CHECK(v.rain > 0.5f && v.wet > 0.5f);
	select_row(&a, F3DS_PHOTO_ROW_HOUR);
	for (int i = 0; i < 8; ++i) press(&a, KEY_DRIGHT);
	app_view(&a, &v);
	CHECK(fabsf(v.hour - a.photo.hour) < 1e-4f);
	select_row(&a, F3DS_PHOTO_ROW_STEER);
	for (int i = 0; i < 10; ++i) press(&a, KEY_DRIGHT);
	CHECK(a.photo.steer == 1.0f && a.photoCar.steerAngle > 0.05f);
	select_row(&a, F3DS_PHOTO_ROW_BRAKE);
	press(&a, KEY_DRIGHT);
	app_view(&a, &v);
	CHECK(v.braking);
	/* The camera flies: the pad walks it, and it stays above the ground. */
	const FVec3 before = a.photo.eye;
	F3DSRawInput raw;
	memset(&raw, 0, sizeof(raw));
	raw.circleY = 150;
	for (int i = 0; i < 30; ++i) app_update(&a, &raw, FRAME);
	CHECK(hypotf(a.photo.eye.x - before.x, a.photo.eye.z - before.z) > 3.0f);
	a.photo.eye.y = -500.0f;
	frame(&a, 0, 0, FRAME);
	CHECK(a.photo.eye.y > world_height_at(&a.world, a.photo.eye.x, a.photo.eye.z, a.photo.eye.y) - 0.5f);
	/* A picture is asked for with A on the first row, then handed to the host. */
	char path[200];
	CHECK(!app_photo_request(&a, path, sizeof(path)));
	select_row(&a, F3DS_PHOTO_ROW_SHOOT);
	press(&a, KEY_A);
	CHECK(app_photo_request(&a, path, sizeof(path)) && strstr(path, "/photos/photo_0001.bmp"));
	CHECK(!app_photo_request(&a, path, sizeof(path)));
	app_photo_done(&a, true);
	CHECK(a.photo.shots == 1);
	/* START hides the panel; A takes a picture then. */
	press(&a, KEY_START);
	CHECK(!a.photoPanel);
	draw_checked(&a);
	press(&a, KEY_A);
	CHECK(app_photo_request(&a, path, sizeof(path)));
	press(&a, KEY_START);
	CHECK(a.photoPanel);
	/* B goes back to the pause menu on the same row. */
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_PAUSE && a.selected == at);
	draw_checked(&a);
	app_free(&a);
}

/* Events of Progression: the screen, the prizes, a round of a cup and the special race. */
static void events_flow(const char *dir)
{
	static F3DSApp a;
	launch(&a, dir);
	choose(&a, MAIN_PROGRESSION);
	choose(&a, PROG_NEW);
	press(&a, KEY_A);
	CHECK(app_load_world(&a, NULL, NULL));
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.career.active);
	CHECK(a.courses.count > 0);
	choose(&a, CAREER_EVENTS);
	CHECK(a.screen == F3DS_SCREEN_EVENTS);
	for (int row = 0; row < EVROW_COUNT; ++row) {
		select_row(&a, row);
		draw_checked(&a);
	}
	/* The calendar runs while driving. */
	const float clock0 = a.career.ev.clock;
	press(&a, KEY_B);
	CHECK(a.screen == F3DS_SCREEN_CAREER && a.selected == CAREER_EVENTS);
	draw_checked(&a);
	choose(&a, CAREER_DRIVE);
	for (int i = 0; i < 120; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.career.ev.clock > clock0 + 1.0f);
	/* The season follows the calendar: spring first, white winter, then back. */
	CHECK(season_active(&a.season) && a.season.snow == 0.0f && a.season.stage < SEASON_STAGES_PER_SEASON);
	a.career.ev.clock = (3.5f * CALENDAR_SEASON_DAYS) * F3DS_DAY_SECONDS;
	for (int i = 0; i < 20; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.season.snow > 0.99f && a.season.snowfall && a.season.stage >= 3 * SEASON_STAGES_PER_SEASON);
	CHECK(a.weather.strengthK < 1.0f && a.weather.fogK > 1.0f);
	CHECK(season_slick(&a.season, 0.0f) > 0.7f);
	{
		F3DSView v;
		app_view(&a, &v);
		CHECK(v.season.snow > 0.99f && season_active(&v.season));
		draw_checked(&a);
	}
	a.career.ev.clock = (1.5f * CALENDAR_SEASON_DAYS) * F3DS_DAY_SECONDS;
	for (int i = 0; i < 20; ++i) frame(&a, 0, 0, FRAME);
	CHECK(a.season.snow == 0.0f && !a.season.snowfall && a.season.stage == season_stage(1, 0.5f));
	a.career.ev.clock = clock0 + 2.0f;
	for (int i = 0; i < 5; ++i) frame(&a, 0, 0, FRAME);
	press(&a, KEY_START);
	/* A finished challenge is paid with A, once. */
	a.career.ev.progress[0] = 1.0e6f;
	a.screen = F3DS_SCREEN_CAREER;
	choose(&a, CAREER_EVENTS);
	const int money = a.career.d.money;
	F3DSChallenge ch;
	events_challenge(a.career.d.seed, &a.career.ev, 0, &ch);
	select_row(&a, 0);
	press(&a, KEY_A);
	CHECK(a.career.d.money == money + ch.reward && events_claimed(&a.career.ev, 0));
	press(&a, KEY_A);
	CHECK(a.career.d.money == money + ch.reward);
	/* A car above the limit cannot start the special race. */
	const int saved = a.special.piMax;
	a.special.piMax = 1;
	select_row(&a, EVROW_SPECIAL);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_EVENTS && !a.eventRace && !a.race.active);
	a.special.piMax = saved;
	/* A round of the bronze cup: the rivals and the course are the cup's. */
	select_row(&a, EVROW_CHAMP);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_DRIVE && a.race.active && a.eventRace == 1 && a.race.racerCount == events_champ(0)->opponents);
	CHECK(a.courseChoice == events_champ_course(a.career.d.seed, 0, 0, &a.courses));
	/* The racing line and the arrow to the next checkpoint follow the route. */
	for (int i = 0; i < 10; ++i) frame(&a, 0, 0, FRAME);
	{
		F3DSView gv;
		a.settings.guidance = 2;
		app_view(&a, &gv);
		CHECK(gv.guideCount > 10 && gv.guideCount <= GUIDE_MAX);
		for (int i = 0; i < gv.guideCount; ++i)
			CHECK(gv.guideClass[i] <= GUIDE_RED && gv.guide[i].speed >= 5.0f);
		a.lower.page = LS_PAGE_RACE;
		draw_checked(&a);
		a.settings.guidance = 1;
		draw_checked(&a);
		a.settings.guidance = 0;
		app_view(&a, &gv);
		CHECK(gv.guideCount == 0);
		a.settings.guidance = 2;
		a.lower.page = LS_PAGE_GAUGES;
	}
	/* It ends first: points, the winnings and a line for the result. */
	const int before = a.career.d.money;
	a.race.state = RACE_FINISHED;
	a.race.finishTime = 100.0f; /* nobody finished before: first place */
	a.race.finishedFor = 4.0f;
	frame(&a, 0, 0, FRAME);
	CHECK(a.screen == F3DS_SCREEN_RACE_RESULT && a.race.place == 1);
	CHECK(a.career.ev.round[0] == 1 && a.career.ev.points[0] == 10 && a.eventNote[0] && a.career.d.money > before);
	draw_checked(&a);
	press(&a, KEY_A);
	CHECK(!a.eventRace && !a.race.active);
	/* The special race: held at its hour and in its weather, paid once. */
	choose(&a, CAREER_EVENTS);
	a.special.piMax = 9999;
	a.special.hour = 2;
	a.special.rain = 1;
	select_row(&a, EVROW_SPECIAL);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_DRIVE && a.eventRace == 2 && a.eventHour == events_special_hour(2) && a.eventWeather == F3DS_WEATHER_RAIN);
	frame(&a, 0, 0, FRAME);
	CHECK(fabsf(a.hour - events_special_hour(2)) < 0.01f);
	const int m2 = a.career.d.money;
	a.race.state = RACE_FINISHED;
	a.race.finishTime = 100.0f;
	a.race.finishedFor = 4.0f;
	frame(&a, 0, 0, FRAME);
	CHECK(a.career.ev.specialDone && a.career.d.money >= m2 + a.special.reward);
	press(&a, KEY_A);
	CHECK(a.eventHour < 0.0f && a.eventWeather < 0);
	choose(&a, CAREER_EVENTS);
	draw_checked(&a);
	select_row(&a, EVROW_SPECIAL);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_EVENTS && !a.race.active);
	/* Leaving the screen and the career. */
	select_row(&a, EVROW_BACK);
	press(&a, KEY_A);
	CHECK(a.screen == F3DS_SCREEN_CAREER);
	app_free(&a);
}

void test_app(const char *dir)
{
	char sub[160], other[160];
	snprintf(sub, sizeof(sub), "%s/app", dir);
	snprintf(other, sizeof(other), "%s/fuzz", dir);
	memset(s_font, 0xAA, sizeof(s_font));
	flow(sub);
	{ char c2[160]; snprintf(c2, sizeof(c2), "%s/career", dir); career_flow(c2); }
	{ char c3[160]; snprintf(c3, sizeof(c3), "%s/marks", dir); wreck_marks_flow(c3); }
	{ char c4[160]; snprintf(c4, sizeof(c4), "%s/fuel", dir); fuel_flow(c4); }
	{ char c5[160]; snprintf(c5, sizeof(c5), "%s/gps", dir); gps_flow(c5); }
	{ char c6[160]; snprintf(c6, sizeof(c6), "%s/photo", dir); photo_flow(c6); }
	{ char c7[160]; snprintf(c7, sizeof(c7), "%s/events", dir); events_flow(c7); }
	models_flow(sub);
	install_demo(other);
	fuzz(other);
}
