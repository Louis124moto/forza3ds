#include "app.h"
#include "wreck.h"
#include "fuel.h"
#include "worldcache.h"
#include "physics.h"
#include "groundref.h"
#include "daylight.h"
#include "rng.h"
#include "surroundings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_CATCH_UP (6.0f / 60.0f)
#define NEAR_COLLIDERS 48
#define COLLIDER_RADIUS 14.0f
/* Seconds under water before the car is brought back to a road. */
#define SUNK_LIMIT 2.0f

static void touch(F3DSApp *app) { app->uiRevision++; }

static void notify(F3DSApp *app, const char *text)
{
	snprintf(app->message, sizeof(app->message), "%s", text);
	app->messageTime = 3.0f;
	touch(app);
}

static F3DSVehicleDef *current_def(F3DSApp *app) { return &app->garage.def[app->garage.selected]; }

/* The island in play: the career's own, or the one of the settings. */
static uint32_t island_seed(const F3DSApp *app)
{
	return app->career.active ? app->career.d.seed : (uint32_t)app->settings.worldSeed;
}

static int island_km(const F3DSApp *app)
{
	const int km = app->career.active ? app->career.d.islandKm : app->settings.islandKm;
	return km > WORLD_KM_MAX ? WORLD_KM_MAX : km;
}

int app_car_rows(const F3DSApp *app, int out[F3DS_CAR_COUNT])
{
	int n = 0;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		if (!app->career.active || career_owns(&app->career, i))
			out[n++] = i;
	return n;
}

int app_shop_rows(const F3DSApp *app, int out[F3DS_CAR_COUNT])
{
	int n = 0;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		if (!career_owns(&app->career, i))
			out[n++] = i;
	return n;
}

int app_pause_rows(const F3DSApp *app, int out[PAUSE_COUNT])
{
	int n = 0;
	if (app->career.active) {
		/* No fast travel and no workshop on the road: all of that happens in a garage. */
		out[n++] = PAUSE_RESUME;
		out[n++] = PAUSE_RESET;
		if (app->race.active)
			out[n++] = PAUSE_TRAVEL; /* gives the race up */
		out[n++] = PAUSE_MAP;
		out[n++] = PAUSE_PHOTO;
		out[n++] = PAUSE_SETTINGS;
		out[n++] = PAUSE_AIDS;
		if (!app->race.active && app->career.d.fuel[app->garage.selected] <= 0.005f)
			out[n++] = PAUSE_TOW;
		out[n++] = PAUSE_MAIN;
		return n;
	}
	for (int i = 0; i <= PAUSE_MAIN; ++i)
		out[n++] = i;
	return n;
}

int app_pause_count(const F3DSApp *app)
{
	int rows[PAUSE_COUNT];
	return app_pause_rows(app, rows);
}

/* How far above the point it stands on the car is taken to be. */
#define BODY_HEIGHT 0.6f
#define OPEN_SKY 1e9f

typedef F3DSGroundRef GroundRef;

static float drawn_height(const void *ctx, float x, float z)
{
	const GroundRef *g = ctx;
	return world_visual_height_at(g->world, x, z, g->y);
}

void app_ground(const F3DSApp *app, F3DSGround *out)
{
	/* Flat asphalt until an island is loaded. */
	memset(out, 0, sizeof(*out));
	if (!app->worldReady)
		return;
	out->ctx = &app->ground;
	out->height = groundref_height;
	out->surface = groundref_surface;
	out->water = groundref_water;
	out->wet = season_slick(&app->season, app->weather.wet);
	weather_wind(&app->weather, island_seed(app), &out->windX, &out->windZ);
}

/* "level" is the height the car is dropped from: it picks the floor of a
 * tunnel or the hill above it. */
static void place_car(F3DSApp *app, float x, float z, float yaw, float level)
{
	app->ground.world = &app->world;
	app->ground.y = level;
	F3DSGround ground;
	app_ground(app, &ground);
	app->car.visualModelId = app->garage.selected;
	physics_place(current_def(app), &app->car, app->worldReady ? &ground : NULL, fvec3(x, 0.0f, z), yaw);
	/* In a career the damage stays until it is paid for. */
	if (app->career.active)
		career_apply_damage(&app->career, app->garage.selected, &app->car);
	app->prevPos = app->car.pos;
	app->prevYaw = app->car.yaw;
	app->prevOrient = app->car.orient;
	app->ground.y = app->car.pos.y + BODY_HEIGHT;
	app->pendingGearUp = app->pendingGearDown = 0;
	app->camera.orbitYaw = 0.0f;
	app->camera.wasStopped = true;
	app->camera.recentering = false;
	app->loop.accumulator = 0.0f;
	effects_reset(&app->effects, app->world.seed);
}

static void place_car_at_start(F3DSApp *app)
{
	place_car(app, app->world.spawnX, app->world.spawnZ, app->world.spawnYaw, OPEN_SKY);
}

/* The garage whose forecourt is closest to (x, z), -1 when the island has none. */
static int nearest_garage(const F3DSApp *app, float x, float z)
{
	int best = -1;
	float bd = 1.0e30f;
	for (int i = 0; i < app->world.garageCount; ++i) {
		const F3DSGarageSpot *g = &app->world.garage[i];
		const float d = hypotf(g->doorX - x, g->doorZ - z);
		if (d < bd) { bd = d; best = i; }
	}
	return best;
}

/* The car stands on the forecourt of a garage, facing the road. */
/* The station whose door is closest to (x, z), -1 when the island has none. */
static int nearest_station(const F3DSApp *app, float x, float z, float *distance)
{
	int best = -1;
	float bd = 1.0e30f;
	for (int i = 0; i < app->world.stationCount; ++i) {
		const F3DSGarageSpot *g = &app->world.station[i];
		const float d = hypotf(g->doorX - x, g->doorZ - z);
		if (d < bd) { bd = d; best = i; }
	}
	if (distance)
		*distance = bd;
	return best;
}

static void garage_place(F3DSApp *app, int i)
{
	const F3DSGarageSpot *g = &app->world.garage[i];
	app->garageAt = i;
	place_car(app, g->doorX, g->doorZ, g->yaw, OPEN_SKY);
}

/* Puts the car back on the closest road, heading the way it already was. */
static void place_car_on_road(F3DSApp *app)
{
	F3DSRoadHit hit;
	if (!app->worldReady || !world_road_search(&app->world, app->car.pos.x, app->car.pos.z, &hit)) {
		place_car_at_start(app);
		return;
	}
	const F3DSRoadSample *a = &app->world.samples[hit.sample], *b = a + 1;
	float yaw = atan2f(b->x - a->x, b->z - a->z);
	if (fabsf(wrap_angle(yaw - app->car.yaw)) > 0.5f * F3DS_PI)
		yaw = wrap_angle(yaw + F3DS_PI);
	place_car(app, hit.x, hit.z, yaw, hit.y + BODY_HEIGHT);
}

static void camera_from_settings(F3DSApp *app)
{
	app->camera.mode = (F3DSCameraMode)app->settings.cameraMode;
	app->camera.chaseDistance = app->settings.chaseDistance;
	app->camera.chaseHeight = app->settings.chaseHeight;
	app->camera.recenterSpeed = app->settings.recenterSpeed;
}

/* Camera changes made while driving become the saved custom position. */
static void camera_to_settings(F3DSApp *app)
{
	if (app->settings.cameraMode != (int)app->camera.mode ||
	    fabsf(app->settings.chaseDistance - app->camera.chaseDistance) > 0.001f ||
	    fabsf(app->settings.chaseHeight - app->camera.chaseHeight) > 0.001f) {
		app->settings.cameraMode = app->camera.mode;
		app->settings.chaseDistance = app->camera.chaseDistance;
		app->settings.chaseHeight = app->camera.chaseHeight;
		app->settingsDirty = true;
	}
}

static void autosave_settings(F3DSApp *app)
{
	camera_to_settings(app);
	if (!app->settingsDirty)
		return;
	if (settings_save(&app->settings, app->settingsPath))
		app->settingsDirty = false;
	else
		notify(app, "Réglages non sauvegardés (carte SD)");
}

static void go(F3DSApp *app, F3DSScreen screen, int selected)
{
	app->screen = screen;
	app->selected = selected;
	app->brakeLatch = screen == F3DS_SCREEN_DRIVE;
	app->rebindAction = -1;
	app->loop.accumulator = 0.0f;
	app->pendingGearUp = app->pendingGearDown = 0;
	touch(app);
}

/* ---------------------------------------------------- imported bodies -- */

static void model_unload(F3DSApp *app, int car)
{
	catalog_clear_custom(car);
	objmodel_free(&app->models[car]);
	app->modelView[car] = NULL;
	memset(&app->custom.slot[car], 0, sizeof(app->custom.slot[car]));
	app->modelRevision++;
}

/* Loads the package "dir" for a car and makes it the car's visual. A previous
 * body stays in place when the package cannot be read. */
static bool model_apply(F3DSApp *app, int car, const char *dir, const F3DSWheelTune *tune)
{
	F3DSObjModel m;
	if (!custom_load(app->customRoot, app->customCache, dir, &m, app->modelError))
		return false;
	objmodel_free(&app->models[car]);
	app->models[car] = m;
	catalog_clear_custom(car);
	F3DSWheelTune t;
	if (tune && custom_tune_valid(tune))
		t = *tune;
	else
		custom_default_tune(car, &app->models[car], &t);
	custom_activate(car, &app->models[car], &t);
	F3DSCustomSlot *slot = &app->custom.slot[car];
	memset(slot, 0, sizeof(*slot));
	snprintf(slot->dir, sizeof(slot->dir), "%s", dir);
	slot->active = 1;
	slot->tune = t;
	app->modelView[car] = &app->models[car];
	app->modelRevision++;
	return true;
}

static void model_restore(F3DSApp *app, int car, const F3DSCustomSlot *slot)
{
	if (!slot->active) {
		if (app->custom.slot[car].active)
			model_unload(app, car);
		return;
	}
	if (app->custom.slot[car].active && !strcmp(app->custom.slot[car].dir, slot->dir)) {
		/* Same body: only the wheels may have moved. */
		app->custom.slot[car] = *slot;
		custom_activate(car, &app->models[car], &slot->tune);
		app->modelRevision++;
		return;
	}
	if (!model_apply(app, car, slot->dir, &slot->tune))
		model_unload(app, car);
}

static void models_load_saved(F3DSApp *app)
{
	custom_set_defaults(&app->custom);
	F3DSCustomSet saved;
	const bool had = custom_set_load(&saved, app->customPath);
	if (!had)
		return;
	for (int car = 0; car < F3DS_CAR_COUNT; ++car) {
		if (!saved.slot[car].active)
			continue;
		if (!model_apply(app, car, saved.slot[car].dir, &saved.slot[car].tune)) {
			char text[64];
			snprintf(text, sizeof(text), "Modèle %.20s : %.30s", saved.slot[car].dir, app->modelError);
			notify(app, text);
			app->messageTime = 6.0f;
		}
	}
}

void app_init(F3DSApp *app, const char *dataDir)
{
	memset(app, 0, sizeof(*app));
	app->loadPercent = -1;
	season_neutral(&app->season);
	app->eventHour = -1.0f;
	app->eventWeather = -1;
	snprintf(app->settingsPath, sizeof(app->settingsPath), "%s/settings.bin", dataDir);
	snprintf(app->garagePath, sizeof(app->garagePath), "%s/saves/free_garage.bin", dataDir);
	snprintf(app->photoDir, sizeof(app->photoDir), "%s/photos", dataDir);
	settings_defaults(&app->settings);
	settings_load(&app->settings, app->settingsPath);
	garage_defaults(&app->garage);
	F3DSGarage saved;
	if (garage_load(&saved, app->garagePath))
		app->garage = saved;
	else {
		FILE *f = fopen(app->garagePath, "rb");
		if (f) {
			fclose(f);
			snprintf(app->message, sizeof(app->message), "Garage illisible : réglages d'origine");
			app->messageTime = 6.0f;
		}
	}
	snprintf(app->customRoot, sizeof(app->customRoot), "%s/models/cars", dataDir);
	snprintf(app->customCache, sizeof(app->customCache), "%s/cache/models", dataDir);
	snprintf(app->customPath, sizeof(app->customPath), "%s/saves/custom_models.bin", dataDir);
	{
		/* The folders where packages go, so that they are easy to find. */
		char dir[160];
		snprintf(dir, sizeof(dir), "%s/models", dataDir);
		mkdir(dir, 0777);
		mkdir(app->customRoot, 0777);
	}
	for (int car = 0; car < F3DS_CAR_COUNT; ++car)
		catalog_clear_custom(car);
	models_load_saved(app);
	snprintf(app->recordsPath, sizeof(app->recordsPath), "%s/saves/records.bin", dataDir);
	snprintf(app->careerPath, sizeof(app->careerPath), "%s/saves/career.bin", dataDir);
	snprintf(app->worldCachePath, sizeof(app->worldCachePath), "%s/saves/island_cache.bin", dataDir);
	app->careerSave = career_exists(app->careerPath);
	records_clear(&app->records);
	records_load(&app->records, app->recordsPath);
	race_init(&app->race);
	app->seedChoice = app->settings.worldSeed;
	app->sizeChoice = app->settings.islandKm > WORLD_KM_MAX ? WORLD_KM_MAX : app->settings.islandKm;
	app->hour = settings_hour(app->settings.timeMode);
	core_loop_init(&app->loop, settings_sim_dt(&app->settings), MAX_CATCH_UP);
	camera_init(&app->camera);
	camera_from_settings(app);
	app->rebindAction = -1;
	app->inspectAngle = 0.7f;
	place_car_at_start(app);
	app->loadPending = true;
	lowerscreen_init(&app->lower);
	copilot_init(&app->copilot);
	app->voiceCount = 0;
	app->uiRevision = 1;
}

/* Trees one by one need their models; the cel style and "by the road only" keep the baked ones. */
static uint8_t tree_models(const F3DSApp *app)
{
	return app->treeAssets && app->settings.treeDetail > 0 && app->settings.style != F3DS_STYLE_CEL;
}


bool app_load_world(F3DSApp *app, F3DSProgress progress, void *user)
{
	app->worldReady = false;
	app->loadPending = false;
	app->wreckMarkCount = 0;
	app->wreckMarkStale = true;
	world_free(&app->world);
	const uint32_t seed = island_seed(app);
	app->sizeReduced = false;
	const int wanted = island_km(app);
	int km = wanted;
	for (;; --km) {
		if (km < WORLD_KM_MIN)
			return false;
		bool cached = world_cache_load(&app->world, seed, seed, km, app->worldCachePath);
		if (cached && progress)
			progress(user, 100, "Île lue depuis la carte SD");
		if (!cached && !world_generate(&app->world, seed, seed, km, progress, user))
			continue;
		if (map_images_build(&app->map, &app->world)) {
			/* An island that had to be made is kept for the next start. */
			if (!cached)
				world_cache_save(&app->world, app->worldCachePath);
			break;
		}
		world_free(&app->world);
	}
	if (km != wanted) {
		char text[64];
		snprintf(text, sizeof(text), "Mémoire insuffisante : île de %d km", km);
		if (app->career.active) {
			app->career.d.islandKm = km;
		} else {
			app->settings.islandKm = app->sizeChoice = km;
			app->settingsDirty = true;
			autosave_settings(app);
		}
		app->sizeReduced = true;
		notify(app, text);
		app->messageTime = 8.0f;
	}
	app->world.vegetation = (uint8_t)app->settings.vegetation;
	app->world.treeModels = tree_models(app);
	app->world.floraModels = app->settings.style != F3DS_STYLE_CEL;
	app->world.treeDetail = (uint8_t)app->settings.treeDetail;
	app->world.grass = (uint8_t)app->settings.grass;
	app->world.wrecks = app->career.active ? 1 : 0;
	app->world.garageCount = 0;
	app->world.stationCount = 0;
	if (app->career.active) {
		world_find_garages(&app->world);
		world_find_stations(&app->world);
	}
	scenery_reset(&app->scenery, &app->world, false);
	gps_free(&app->gps);
	app->gpsReady = false;
	roadnet_free(&app->net);
	app->netReady = roadnet_build(&app->net, &app->world);
	if (app->netReady)
		app->gpsReady = gps_init(&app->gps, &app->net);
	regions_build(&app->regions, &app->world);
	app->world.regions = &app->regions;
	app->regionNow = -1;
	app->regionBanner = 0.0f;
	traffic_init(&app->traffic, &app->world, &app->net, seed);
	app->otherCount = 0;
	race_stop(&app->race);
	app->courses.count = 0;
	if (app->netReady)
		courses_build(&app->courses, &app->world, &app->net);
	app->courseChoice = 0;
	/* Another core may be looking: everything above is in place before the flag. */
	__sync_synchronize();
	app->worldReady = true;
	app->worldRevision++;
	weather_reset(&app->weather);
	lightning_reset(&app->lightning, (uint32_t)app->world.seed);
	season_neutral(&app->season);
	place_car_at_start(app);
	app->garageAt = -1;
	app->garageLatch = true;
	if (app->career.active && app->world.garageCount > 0) {
		/* A career begins, and resumes, in the garage nearest to where it was left. */
		const int g = app->career.d.hasPos ? nearest_garage(app, app->career.d.posX, app->career.d.posZ) : 0;
		garage_place(app, g < 0 ? 0 : g);
	}
	touch(app);
	return true;
}

void app_free(F3DSApp *app)
{
	app->worldReady = false;
	app->netReady = false;
	race_stop(&app->race);
	gps_free(&app->gps);
	app->gpsReady = false;
	roadnet_free(&app->net);
	world_free(&app->world);
	map_images_free(&app->map);
	for (int car = 0; car < F3DS_CAR_COUNT; ++car)
		model_unload(app, car);
}

static void move_selection(F3DSApp *app, int count)
{
	if (count <= 0)
		return;
	if (app->input.menuUp) { app->selected = (app->selected + count - 1) % count; touch(app); }
	if (app->input.menuDown) { app->selected = (app->selected + 1) % count; touch(app); }
}

static void open_settings(F3DSApp *app)
{
	camera_to_settings(app);
	app->settingsReturn = app->screen;
	go(app, F3DS_SCREEN_SETTINGS, 0);
	app->settingsPage = -1;
}

static void close_settings(F3DSApp *app)
{
	/* Growing the plants again is done once, on leaving. */
	if (app->worldReady && (app->world.vegetation != app->settings.vegetation ||
	    app->world.treeDetail != app->settings.treeDetail || app->world.grass != app->settings.grass ||
	    app->world.treeModels != tree_models(app) ||
	    app->world.floraModels != (app->settings.style != F3DS_STYLE_CEL))) {
		app->world.treeModels = tree_models(app);
		app->world.floraModels = app->settings.style != F3DS_STYLE_CEL;
		app->world.vegetation = (uint8_t)app->settings.vegetation;
		app->world.treeDetail = (uint8_t)app->settings.treeDetail;
		app->world.grass = (uint8_t)app->settings.grass;
		app->worldRevision++;
	}
	autosave_settings(app);
	go(app, app->settingsReturn, app->settingsReturn == F3DS_SCREEN_MAIN ? MAIN_SETTINGS : PAUSE_SETTINGS);
}

static void open_aids(F3DSApp *app)
{
	app->aidsReturn = app->screen;
	go(app, F3DS_SCREEN_AIDS, 0);
}

static void update_aids(F3DSApp *app)
{
	const F3DSInputState *in = &app->input;
	const int count = F3DS_AID_COUNT + 1; /* + back */
	move_selection(app, count);
	const bool onBack = app->selected == count - 1;
	if (in->menuBack || in->pausePressed || (in->menuConfirm && onBack)) {
		autosave_settings(app);
		if (app->aidsReturn == F3DS_SCREEN_PAUSE) {
			go(app, F3DS_SCREEN_PAUSE, PAUSE_AIDS);
		} else {
			int row = 0;
			while (row < settings_page_size(F3DS_SPAGE_DRIVING) &&
			       !settings_item_aids(settings_page_item(F3DS_SPAGE_DRIVING, row)))
				++row;
			go(app, F3DS_SCREEN_SETTINGS, row);
			app->settingsPage = F3DS_SPAGE_DRIVING;
		}
		return;
	}
	if ((in->menuLeft || in->menuRight || in->menuConfirm) &&
	    settings_aid_toggle(&app->settings, app->selected)) {
		app->settingsDirty = true;
		touch(app);
	}
}

static void update_settings(F3DSApp *app)
{
	const F3DSInputState *in = &app->input;
	if (app->rebindAction >= 0) {
		const u32 key = in->keysDown & F3DS_REBIND_KEYS;
		if (in->pausePressed) {
			app->rebindAction = -1;
			touch(app);
		} else if (key && !(key & (key - 1u))) {
			input_rebind(&app->settings.input, (F3DSAction)app->rebindAction, key);
			app->settingsDirty = true;
			app->rebindAction = -1;
			touch(app);
		}
		return;
	}
	/* The list of pages, then the settings of one page. */
	const int page = app->settingsPage;
	if (page < 0) {
		const int pages = F3DS_SPAGE_COUNT + 1; /* + back */
		move_selection(app, pages);
		if (in->menuBack || in->pausePressed || (in->menuConfirm && app->selected == pages - 1)) {
			close_settings(app);
		} else if ((in->menuConfirm || in->menuRight) && app->selected < F3DS_SPAGE_COUNT) {
			app->settingsPage = app->selected;
			app->selected = 0;
			touch(app);
		}
		return;
	}
	const int count = settings_page_size(page) + 1; /* + back */
	move_selection(app, count);
	const bool onBack = app->selected == count - 1;
	if (in->menuBack || in->pausePressed || (in->menuConfirm && onBack)) {
		app->settingsPage = -1;
		app->selected = page;
		touch(app);
		return;
	}
	const int item = settings_page_item(page, app->selected);
	if (item < 0)
		return;
	F3DSAction action;
	if (settings_item_binding(item, &action)) {
		if (in->menuConfirm) { app->rebindAction = action; touch(app); }
		return;
	}
	if (settings_item_aids(item)) {
		if (in->menuConfirm || in->menuRight)
			open_aids(app);
		return;
	}
	const int dir = in->menuLeft ? -1 : (in->menuRight || in->menuConfirm) ? 1 : 0;
	if (dir && settings_adjust(&app->settings, item, dir)) {
		app->settingsDirty = true;
		camera_from_settings(app);
		app->loop.dt = settings_sim_dt(&app->settings);
		if (app->settings.timeMode != F3DS_TIME_CYCLE)
			app->hour = settings_hour(app->settings.timeMode);
		touch(app);
	}
}

/* ------------------------------------------------------------------ races -- */

static void stop_race(F3DSApp *app)
{
	app->eventRace = 0;
	app->eventHour = -1.0f;
	app->eventWeather = -1;
	race_stop(&app->race);
	traffic_clear(&app->traffic);
	app->otherCount = 0;
}

static void go_home(F3DSApp *app, int mainRow, int careerRow);
static void open_events(F3DSApp *app);
static void select_car(F3DSApp *app, int car);

static void start_race(F3DSApp *app)
{
	if (!app->worldReady || !app->netReady || app->courses.count == 0)
		return;
	const F3DSCourse *course = &app->courses.course[app->courseChoice];
	app->ground.world = &app->world;
	app->ground.y = OPEN_SKY;
	F3DSGroundRef ref = { &app->world, OPEN_SKY };
	race_set_player_def(&app->garage.def[app->garage.selected]);
	if (!race_start(&app->race, &app->world, &app->net, course, app->raceMode,
	    app->eventRace ? app->eventOpponents : app->settings.raceOpponents,
	    app->eventRace ? app->eventLevel : app->settings.raceLevel, app->garage.selected, &app->records, &ref, season_slick(&app->season, app->weather.wet))) {
		notify(app, "Parcours impossible : mémoire");
		return;
	}
	autosave_settings(app);
	app->rewardPaid = false;
	app->raceReward = 0;
	float x, z, yaw;
	race_player_start(&app->race, &x, &z, &yaw);
	const F3DSRoute *route = &app->race.route;
	place_car(app, x, z, yaw, route->point[route_index_at(route, app->race.startLine)].y + 1.0f);
	traffic_clear(&app->traffic);
	app->input.brake = 1.0f;
	app->brakeLatch = true;
	go(app, F3DS_SCREEN_DRIVE, 0);
}

static void update_race_menu(F3DSApp *app)
{
	move_selection(app, RACEMENU_COUNT);
	const int dir = app->input.menuRight ? 1 : app->input.menuLeft ? -1 : 0;
	if (app->input.menuBack) {
		go_home(app, MAIN_RACE, CAREER_RACE);
		return;
	}
	if (dir || app->input.menuConfirm) {
		const int step = dir ? dir : 1;
		switch (app->selected) {
		case RACEMENU_MODE:
			app->raceMode = (app->raceMode + step + RACE_MODE_COUNT) % RACE_MODE_COUNT;
			touch(app);
			break;
		case RACEMENU_KIND:
			/* The next discipline the island has a course for. */
			if (app->courses.count > 0) {
				int kind = app->courses.course[app->courseChoice].kind;
				for (int i = 0; i < COURSE_KINDS; ++i) {
					kind = (kind + step + COURSE_KINDS) % COURSE_KINDS;
					const int first = course_nth_of_kind(&app->courses, kind, 0);
					if (first >= 0) {
						app->courseChoice = first;
						break;
					}
				}
				touch(app);
			}
			break;
		case RACEMENU_COURSE:
			if (app->courses.count > 0) {
				/* Round the courses of the discipline. */
				const int kind = app->courses.course[app->courseChoice].kind;
				const int of = courses_of_kind(&app->courses, kind);
				int at = 0;
				for (int i = 0; i < app->courseChoice; ++i)
					at += app->courses.course[i].kind == kind;
				app->courseChoice = course_nth_of_kind(&app->courses, kind, (at + step + of) % of);
				touch(app);
			}
			break;
		case RACEMENU_OPPONENTS: {
			int n = app->settings.raceOpponents + step;
			app->settings.raceOpponents = n < 1 ? RACE_AI_MAX : n > RACE_AI_MAX ? 1 : n;
			app->settingsDirty = true;
			touch(app);
			break;
		}
		case RACEMENU_LEVEL:
			app->settings.raceLevel = (app->settings.raceLevel + step + RACE_LEVEL_COUNT) % RACE_LEVEL_COUNT;
			app->settingsDirty = true;
			touch(app);
			break;
		case RACEMENU_START:
			if (app->input.menuConfirm)
				start_race(app);
			break;
		default:
			if (app->input.menuConfirm)
				go_home(app, MAIN_RACE, CAREER_RACE);
			break;
		}
	}
}

static void update_race_result(F3DSApp *app)
{
	if (app->input.menuConfirm || app->input.menuBack) {
		stop_race(app);
		place_car_at_start(app);
		go_home(app, MAIN_RACE, CAREER_RACE);
	}
}


/* ------------------------------------------------------------- career -- */

/* Where a menu returns to: the main menu, or the career hub. */
static void go_home(F3DSApp *app, int mainRow, int careerRow)
{
	if (app->career.active)
		go(app, F3DS_SCREEN_CAREER, careerRow);
	else
		go(app, F3DS_SCREEN_MAIN, mainRow);
}

static int car_row_of(const F3DSApp *app, int car)
{
	int rows[F3DS_CAR_COUNT];
	const int n = app_car_rows(app, rows);
	for (int i = 0; i < n; ++i)
		if (rows[i] == car)
			return i;
	return 0;
}

static void go_cars(F3DSApp *app) { go(app, F3DS_SCREEN_CARS, car_row_of(app, app->garage.selected)); }

/* Where driving begins: a garage in a career, else the start. */
static void place_for_drive(F3DSApp *app)
{
	if (app->career.active && app->worldReady && app->garageAt >= 0 && app->garageAt < app->world.garageCount)
		garage_place(app, app->garageAt);
	else
		place_car_at_start(app);
	app->garageLatch = true;
}

static bool career_do_save(F3DSApp *app)
{
	if (!career_save(&app->career, &app->garage, app->careerPath)) {
		notify(app, "Échec de la sauvegarde (carte SD)");
		return false;
	}
	app->careerDirty = false;
	app->careerSave = true;
	notify(app, "Progression sauvegardée");
	return true;
}

/* Begins a career: a new one with the chosen first car, or the saved one. The
 * Free garage is put aside, and the career's own island is loaded. */
static bool career_enter(F3DSApp *app, bool fresh, int starter)
{
	const bool was = app->career.active;
	if (!was) {
		app->freeGarage = app->garage;
		app->freeDirty = app->garageDirty;
	}
	if (fresh) {
		const uint32_t h = hash_2d((uint32_t)app->settings.worldSeed, (int)(app->time * 1000.0f), 77u);
		career_new(&app->career, &app->garage, h % F3DS_SEED_MAX + 1u, app->settings.islandKm, starter);
		app->careerDirty = true;
	} else if (career_load(&app->career, &app->garage, app->careerPath)) {
		app->careerDirty = false;
	} else {
		if (!was)
			app->garage = app->freeGarage;
		notify(app, "Sauvegarde de progression illisible");
		return false;
	}
	app->garageDirty = false;
	stop_race(app);
	app->raceReward = 0;
	app->rewardPaid = false;
	app->loadPending = true;
	return true;
}

static void career_leave(F3DSApp *app)
{
	stop_race(app);
	app->career.active = false;
	app->garage = app->freeGarage;
	app->garageDirty = app->freeDirty;
	app->loadPending = true;
	go(app, F3DS_SCREEN_MAIN, MAIN_PROGRESSION);
}

/* Winnings of the race that has just ended, paid once. */
static void career_pay_race(F3DSApp *app)
{
	const F3DSRace *r = &app->race;
	if (!app->career.active || app->rewardPaid || r->state != RACE_FINISHED)
		return;
	app->rewardPaid = true;
	const float length = app->courseChoice < app->courses.count ? app->courses.course[app->courseChoice].length : 0.0f;
	app->raceReward = career_race_reward(r->mode, r->place, r->racerCount, app->eventRace ? app->eventLevel : app->settings.raceLevel, length,
		r->newRecord, r->bestBefore < 0.0f);
	career_add_money(&app->career, app->raceReward);
	app->career.d.races++;
	if (r->mode == RACE_MODE_RACE && r->place == 1)
		app->career.d.wins++;
	app->careerDirty = true;
	events_note_race(&app->career.ev, r->mode == RACE_MODE_RACE ? r->place : 0, r->racerCount);
	app->eventNote[0] = '\0';
	const uint32_t seed = app->career.d.seed;
	if (app->eventRace == 1 && r->mode == RACE_MODE_RACE) {
		const int tier = app->eventTier;
		const F3DSChampInfo *info = events_champ(tier);
		const int pts = events_race_points(r->place);
		const int res = events_champ_finish(&app->career.ev, tier, r->place);
		if (res == 1) {
			snprintf(app->eventNote, sizeof(app->eventNote), "%.12s : +%d pts, %d/%d",
				info->name, pts, (int)app->career.ev.points[tier], info->need);
		} else if (res == 2) {
			const int car = events_prize_car(seed, tier, app->career.d.ownedCars);
			career_add_money(&app->career, info->money);
			app->raceReward += info->money;
			if (car >= 0) {
				career_grant_car(&app->career, &app->garage, car);
				snprintf(app->eventNote, sizeof(app->eventNote), "TITRE ! +%d et %.20s", info->money, catalog_info(car)->name);
			} else if (tier == 0) {
				const int eng = events_prize_engine(seed, app->career.d.engineOwned);
				if (eng >= 0)
					app->career.d.engineOwned |= 1u << eng;
				snprintf(app->eventNote, sizeof(app->eventNote), "TITRE ! +%d et un moteur", info->money);
			} else {
				snprintf(app->eventNote, sizeof(app->eventNote), "TITRE ! +%d", info->money);
			}
		} else if (res == 3) {
			snprintf(app->eventNote, sizeof(app->eventNote), "%.12s : %d pts, titre manqué", info->name,
				(int)app->career.ev.points[tier]);
		} else if (res == 4) {
			snprintf(app->eventNote, sizeof(app->eventNote), "%.12s : titre refait", info->name);
		}
	} else if (app->eventRace == 2) {
		const int pay = events_special_finish(&app->career.ev, &app->special, r->place, vehicle_pi(current_def(app)));
		if (pay > 0) {
			career_add_money(&app->career, pay);
			app->raceReward += pay;
			snprintf(app->eventNote, sizeof(app->eventNote), "Course spéciale gagnée : +%d", pay);
		} else {
			snprintf(app->eventNote, sizeof(app->eventNote), "Spéciale : il fallait gagner");
		}
	}
}

/* The "?" of the map: abandoned cars not found yet within reach of the car. */
static void refresh_wreck_marks(F3DSApp *app)
{
	app->wreckMarkCount = 0;
	app->wreckMarkAt[0] = app->car.pos.x;
	app->wreckMarkAt[1] = app->car.pos.z;
	app->wreckMarkStale = false;
	const F3DSWorld *w = &app->world;
	if (!app->career.active || !w->wrecks)
		return;
	const float cx = app->car.pos.x, cz = app->car.pos.z;
	const int i0 = (int)floorf((cx - WRECK_MARK_RADIUS + w->half) / WORLD_SECTOR);
	const int i1 = (int)floorf((cx + WRECK_MARK_RADIUS + w->half) / WORLD_SECTOR);
	const int j0 = (int)floorf((cz - WRECK_MARK_RADIUS + w->half) / WORLD_SECTOR);
	const int j1 = (int)floorf((cz + WRECK_MARK_RADIUS + w->half) / WORLD_SECTOR);
	for (int j = j0; j <= j1; ++j)
		for (int i = i0; i <= i1; ++i) {
			F3DSProp p;
			if (i < 0 || j < 0 || i >= w->sectors || j >= w->sectors || !props_wreck(w, i, j, &p))
				continue;
			if (hypotf(p.x - cx, p.z - cz) > WRECK_MARK_RADIUS || career_wreck_known(&app->career, wreck_key(p.x, p.z)) ||
			    app->wreckMarkCount >= WRECK_MARKS)
				continue;
			app->wreckMark[app->wreckMarkCount][0] = p.x;
			app->wreckMark[app->wreckMarkCount][1] = p.z;
			app->wreckMarkCount++;
		}
	touch(app);
}

/* Entering another region shows its name for a few seconds. */
static void region_tick(F3DSApp *app, float dt)
{
	if (app->regionBanner > 0.0f)
		app->regionBanner -= dt;
	if (app->regions.count <= 0)
		return;
	const int now = region_at(&app->regions, app->car.pos.x, app->car.pos.z);
	if (now != app->regionNow) {
		app->regionNow = now;
		app->regionBanner = 4.0f;
	}
}

/* The navigation follows the car; reaching the destination ends it. */
static void gps_tick(F3DSApp *app, float dt)
{
	if (!app->gpsReady || !app->gps.active || !app->netReady)
		return;
	gps_update(&app->gps, &app->net, app->car.pos.x, app->car.pos.z, dt);
	if (app->gps.turn == GPS_ARRIVED) {
		gps_clear(&app->gps);
		notify(app, "Vous êtes arrivé");
	}
}

/* The season of the calendar: only a career has one. It sets the look and the climate. */
static bool in_garage(const F3DSApp *app);

static void update_season(F3DSApp *app)
{
	if (app->career.active) {
		const float clock = app->career.ev.clock;
		season_look(calendar_season(calendar_day(clock)), calendar_season_progress(clock), &app->season);
	} else {
		season_neutral(&app->season);
	}
	const F3DSSeasonLook *s = &app->season;
	weather_set_climate(&app->weather, s->showerK, s->strengthK, s->fogK, s->cloudBase);
}

/* The calendar runs while driving; the challenges count the road covered and the top speed. */
static void career_event_tick(F3DSApp *app, float dt)
{
	if (!app->career.active || dt <= 0.0f)
		return;
	events_advance(&app->career.ev, dt);
	if (app->screen != F3DS_SCREEN_DRIVE)
		return;
	const float v = fabsf(app->car.speed);
	events_note_distance(&app->career.ev, v * dt);
	events_note_speed(&app->career.ev, v * 3.6f);
}

/* Fuel: burnt while driving, poured at a pump when stopped beside one. */
static void career_fuel_tick(F3DSApp *app, float dt)
{
	if (!app->career.active || !app->worldReady || dt <= 0.0f)
		return;
	const int car = app->garage.selected;
	const F3DSVehicleDef *d = current_def(app);
	app->refuelling = false;
	float dist;
	const int st = nearest_station(app, app->car.pos.x, app->car.pos.z, &dist);
	if (st >= 0 && dist <= STATION_SERVE_RADIUS && fabsf(app->car.speed) < 2.5f && !app->race.active &&
	    app->career.d.fuel[car] < 1.0f && app->career.d.money > 0) {
		app->refuelling = true;
		app->refuelPaid += career_refuel(&app->career, car, d, dt);
		app->careerDirty = true;
		if (app->career.d.fuel[car] >= 1.0f) {
			char text[64];
			snprintf(text, sizeof(text), "Plein fait : -%d ¥", app->refuelPaid);
			notify(app, text);
		}
		return;
	}
	if (!app->refuelling && app->career.d.fuel[car] >= 1.0f)
		app->refuelPaid = 0;
	if (app->race.active)
		return;
	const float before = app->career.d.fuel[car];
	const float left = career_burn(&app->career, car, d, app->car.rpm, app->car.engineLoad, dt);
	if (before > 0.0f && left <= 0.0f)
		notify(app, "Panne sèche ! Pause : dépanneuse");
	else if (left > FUEL_LOW)
		app->fuelWarned = false;
	else if (!app->fuelWarned) {
		app->fuelWarned = true;
		notify(app, "Réservoir presque vide : stations sur la carte");
	}
	if (before != left)
		app->careerDirty = true;
}

/* Driving onto the forecourt of a garage, slowly, goes in. */
static void career_check_garage(F3DSApp *app)
{
	if (!app->worldReady || app->race.active || app->screen != F3DS_SCREEN_DRIVE)
		return;
	const int g = nearest_garage(app, app->car.pos.x, app->car.pos.z);
	if (g < 0)
		return;
	const F3DSGarageSpot *spot = &app->world.garage[g];
	const float d = hypotf(spot->doorX - app->car.pos.x, spot->doorZ - app->car.pos.z);
	if (app->garageLatch) {
		if (d > 16.0f)
			app->garageLatch = false;
		return;
	}
	if (d > GARAGE_ENTER_RADIUS || fabsf(app->car.speed) > 10.0f || fabsf(app->car.pos.y - spot->y) > 4.0f)
		return;
	career_store_damage(&app->career, app->garage.selected, &app->car);
	garage_place(app, g);
	app->garageLatch = true;
	go(app, F3DS_SCREEN_CAREER, CAREER_DRIVE);
}

/* Abandoned cars found by driving close to them. */
static void career_check_garage_discovery(F3DSApp *app)
{
	if (!app->career.active || !app->worldReady || app->race.active || app->world.garageCount <= 0)
		return;
	for (int i = 0; i < app->world.garageCount; ++i) {
		const uint32_t bit = 1u << (i & 31);
		if (app->career.garageKnown[i >> 5] & bit)
			continue;
		const F3DSGarageSpot *g = &app->world.garage[i];
		if (hypotf(app->car.pos.x - g->doorX, app->car.pos.z - g->doorZ) > 100.0f)
			continue;
		app->career.garageKnown[i >> 5] |= bit;
		app->careerDirty = true;
		char msg[64];
		snprintf(msg, sizeof(msg), "Garage découvert : %.28s", app->world.sites[g->site].name);
		notify(app, msg);
	}
}

static void career_check_wrecks(F3DSApp *app)
{
	if (!app->career.active || !app->worldReady || app->race.active || (app->wreckTick++ & 7) != 0)
		return;
	if (app->wreckMarkStale || hypotf(app->car.pos.x - app->wreckMarkAt[0], app->car.pos.z - app->wreckMarkAt[1]) > 30.0f)
		refresh_wreck_marks(app);
	F3DSProp p;
	if (!scenery_find_wreck(&app->scenery, app->car.pos.x, app->car.pos.z, 4.0f, &p))
		return;
	const uint32_t key = wreck_key(p.x, p.z);
	const int car = p.variant % F3DS_CAR_COUNT;
	const F3DSWreckResult r = career_wreck_found(&app->career, &app->garage, key, car);
	if (!r.isNew)
		return;
	events_note_wreck(&app->career.ev);
	char text[64];
	if (r.gotCar)
		snprintf(text, sizeof(text), "Épave trouvée : %.20s restaurée !", catalog_info(car)->name);
	else
		snprintf(text, sizeof(text), "Épave : pièces revendues +%d ¥", r.money);
	if (r.engine >= 0) {
		char eng[40];
		catalog_engine_label(r.engine, eng, sizeof(eng));
		char more[92];
		snprintf(more, sizeof(more), "%.40s + moteur %.28s", text, eng);
		notify(app, more);
	} else {
		notify(app, text);
	}
	app->messageTime = 6.0f;
	app->careerDirty = true;
	app->wreckMarkStale = true;
}

static void update_progression(F3DSApp *app)
{
	move_selection(app, PROG_COUNT);
	if (app->input.menuBack) {
		go(app, F3DS_SCREEN_MAIN, MAIN_PROGRESSION);
		return;
	}
	if (!app->input.menuConfirm)
		return;
	switch (app->selected) {
	case PROG_CONTINUE:
		if (!app->careerSave)
			notify(app, "Aucune progression sauvegardée");
		else if (career_enter(app, false, 0))
			go(app, F3DS_SCREEN_CAREER, CAREER_DRIVE);
		break;
	case PROG_NEW:
		career_starters(app->starter);
		app->previewBack = app->garage.selected;
		select_car(app, app->starter[0]);
		go(app, F3DS_SCREEN_STARTER, 0);
		break;
	default:
		go(app, F3DS_SCREEN_MAIN, MAIN_PROGRESSION);
		break;
	}
}

static void update_starter(F3DSApp *app)
{
	move_selection(app, 4);
	if (app->selected < 3)
		select_car(app, app->starter[app->selected]);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected == 3)) {
		select_car(app, app->previewBack);
		go(app, F3DS_SCREEN_PROGRESSION, PROG_NEW);
	} else if (app->input.menuConfirm) {
		const int car = app->starter[app->selected];
		app->garage.selected = app->previewBack; /* the Free garage as it was */
		if (career_enter(app, true, car))
			go(app, F3DS_SCREEN_CAREER, CAREER_DRIVE);
	}
}

static void update_shop(F3DSApp *app)
{
	int rows[F3DS_CAR_COUNT];
	const int n = app_shop_rows(app, rows);
	move_selection(app, n + 1);
	if (app->selected < n)
		select_car(app, rows[app->selected]);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected >= n)) {
		select_car(app, app->previewBack);
		go(app, F3DS_SCREEN_CAREER, CAREER_SHOP);
	} else if (app->input.menuConfirm) {
		const int car = rows[app->selected];
		const int price = career_car_price(car);
		if (career_buy_car(&app->career, &app->garage, car) == 0) {
			char text[64];
			snprintf(text, sizeof(text), "%.20s achetée : -%d ¥", catalog_info(car)->name, price);
			app->careerDirty = true;
			app->previewBack = car;
			notify(app, text);
			const int left = app_shop_rows(app, rows);
			if (app->selected >= left)
				app->selected = left;
			if (app->selected < left)
				select_car(app, rows[app->selected]);
		} else {
			char text[64];
			snprintf(text, sizeof(text), "Il manque %d ¥", (int)(price - app->career.d.money));
			notify(app, text);
		}
	}
}

static void update_confirm_leave(F3DSApp *app)
{
	if (app->input.menuConfirm)
		career_leave(app);
	else if (app->input.menuBack) {
		if (app->leaveReturn == F3DS_SCREEN_PAUSE)
			go(app, F3DS_SCREEN_PAUSE, app_pause_count(app) - 1);
		else
			go(app, F3DS_SCREEN_CAREER, CAREER_LEAVE);
	}
}

static void update_career(F3DSApp *app)
{
	move_selection(app, CAREER_COUNT);
	if (!app->input.menuConfirm)
		return;
	switch (app->selected) {
	case CAREER_DRIVE:
		place_for_drive(app);
		go(app, F3DS_SCREEN_DRIVE, 0);
		break;
	case CAREER_RACE:
		if (app->courses.count == 0) {
			notify(app, "Aucun parcours sur cette île");
			break;
		}
		if (app->courseChoice >= app->courses.count)
			app->courseChoice = 0;
		go(app, F3DS_SCREEN_RACE_MENU, RACEMENU_START);
		break;
	case CAREER_BOARD:
		if (app->courses.count == 0) {
			notify(app, "Aucun parcours sur cette île");
			break;
		}
		go(app, F3DS_SCREEN_BOARD, 0);
		break;
	case CAREER_EVENTS:
		open_events(app);
		break;
	case CAREER_GARAGE:
		go_cars(app);
		break;
	case CAREER_SHOP:
		app->previewBack = app->garage.selected;
		go(app, F3DS_SCREEN_SHOP, 0);
		break;
	case CAREER_REPAIR: {
		static const char *const text[3] = { "Réparée", "Rien à réparer", "Pas assez d'argent" };
		const int cost = career_repair_cost(&app->car);
		const int r = career_repair(&app->career, app->garage.selected, &app->car);
		char buf[64];
		if (r == 0)
			snprintf(buf, sizeof(buf), "%s : -%d ¥", text[0], cost);
		else
			snprintf(buf, sizeof(buf), "%s", text[r]);
		if (r == 0)
			app->careerDirty = true;
		notify(app, buf);
		break;
	}
	case CAREER_SAVE:
		career_do_save(app);
		break;
	default:
		if (app->careerDirty) {
			app->leaveReturn = F3DS_SCREEN_CAREER;
			go(app, F3DS_SCREEN_CONFIRM_LEAVE, 0);
		} else {
			career_leave(app);
		}
		break;
	}
}

static void update_main(F3DSApp *app)
{
	move_selection(app, MAIN_COUNT);
	if (!app->input.menuConfirm)
		return;
	switch (app->selected) {
	case MAIN_FREE: go_cars(app); break;
	case MAIN_RACE:
		if (app->courses.count == 0) {
			notify(app, "Aucun parcours sur cette île");
			break;
		}
		if (app->courseChoice >= app->courses.count)
			app->courseChoice = 0;
		go(app, F3DS_SCREEN_RACE_MENU, RACEMENU_START);
		break;
	case MAIN_ISLAND:
		app->seedChoice = app->settings.worldSeed;
		app->sizeChoice = app->settings.islandKm > WORLD_KM_MAX ? WORLD_KM_MAX : app->settings.islandKm;
		go(app, F3DS_SCREEN_ISLAND, ISLAND_SEED);
		break;
	case MAIN_PROGRESSION: go(app, F3DS_SCREEN_PROGRESSION, 0); break;
	case MAIN_SETTINGS: open_settings(app); break;
	default:
		if (app->garageDirty) go(app, F3DS_SCREEN_CONFIRM_QUIT, 0);
		else app->quit = true;
		break;
	}
}

static void update_island(F3DSApp *app)
{
	move_selection(app, ISLAND_COUNT);
	const F3DSInputState *in = &app->input;
	if (in->menuBack || (in->menuConfirm && app->selected == ISLAND_BACK)) {
		go(app, F3DS_SCREEN_MAIN, MAIN_ISLAND);
		return;
	}
	const int dir = in->menuLeft ? -1 : in->menuRight ? 1 : 0;
	if (app->selected == ISLAND_SEED && dir) {
		app->seedChoice = (app->seedChoice - 1 + dir + F3DS_SEED_MAX) % F3DS_SEED_MAX + 1;
		touch(app);
	} else if (app->selected == ISLAND_SIZE && dir) {
		/* One km at a time up to 12 km, then by 4 km. */
		const int step = (dir > 0 ? app->sizeChoice >= WORLD_STRIDE_KM : app->sizeChoice > WORLD_STRIDE_KM) ? 4 : 1;
		app->sizeChoice += dir * step;
		if (app->sizeChoice < WORLD_KM_MIN)
			app->sizeChoice = WORLD_KM_MIN;
		if (app->sizeChoice > WORLD_KM_MAX)
			app->sizeChoice = WORLD_KM_MAX;
		touch(app);
	}
	if (!in->menuConfirm)
		return;
	if (app->selected == ISLAND_RANDOM) {
		/* The moment of the key press picks the seed. */
		const uint32_t h = hash_2d((uint32_t)app->seedChoice, (int)(app->time * 1000.0f),
			(int)app->uiRevision);
		app->seedChoice = (int)(h % F3DS_SEED_MAX) + 1;
		touch(app);
	} else if (app->selected == ISLAND_GENERATE) {
		app->settings.worldSeed = app->seedChoice;
		app->settings.islandKm = app->sizeChoice;
		app->settingsDirty = true;
		autosave_settings(app);
		app->loadPending = true;
		touch(app);
	}
}

static void select_car(F3DSApp *app, int car)
{
	if (app->garage.selected != car) {
		app->garage.selected = car;
		place_car_at_start(app);
	}
}

static void update_cars(F3DSApp *app)
{
	int rows[F3DS_CAR_COUNT];
	const int n = app_car_rows(app, rows);
	move_selection(app, n + 1);
	/* Left and right jump a whole page of the list. */
	const int page = app->input.menuRight ? 5 : app->input.menuLeft ? -5 : 0;
	if (page) {
		const int next = app->selected + page;
		app->selected = next < 0 ? 0 : next > n ? n : next;
		touch(app);
	}
	if (app->selected < n)
		select_car(app, rows[app->selected]); /* live preview in the garage */
	if (app->input.menuBack || (app->input.menuConfirm && app->selected == n)) {
		go_home(app, MAIN_FREE, CAREER_GARAGE);
	} else if (app->input.menuConfirm) {
		app->homeSelected = HOME_ENGINE;
		go(app, F3DS_SCREEN_WORKSHOP, HOME_ENGINE);
	}
}

/* Rows of the bodies menu: the stock body, each package, the wheels (when a
 * body is in place) and the confirmation. */
static int models_rows(const F3DSApp *app)
{
	return 1 + app->modelCount + (app->custom.slot[app->garage.selected].active ? 1 : 0) + 1;
}

static void open_models(F3DSApp *app)
{
	const int car = app->garage.selected;
	app->modelCount = custom_scan(app->customRoot, app->modelList, F3DS_CUSTOM_LIST);
	app->modelBackup = app->custom.slot[car];
	app->modelError[0] = 0;
	int row = 0;
	for (int i = 0; i < app->modelCount; ++i)
		if (app->modelBackup.active && !strcmp(app->modelList[i].dir, app->modelBackup.dir))
			row = 1 + i;
	app->modelTried = row;
	go(app, F3DS_SCREEN_MODELS, row);
}

static void commit_models(F3DSApp *app)
{
	if (custom_set_save(&app->custom, app->customPath))
		notify(app, "Carrosserie enregistrée");
	else
		notify(app, "Échec de la sauvegarde (carte SD)");
	/* Parked cars of this model use the new wheel placement. */
	app->modelRevision++;
}

static void update_models(F3DSApp *app)
{
	const int car = app->garage.selected;
	move_selection(app, models_rows(app));
	const int rows = models_rows(app);
	if (app->selected >= rows)
		app->selected = rows - 1;
	/* Moving over a body shows it at once on the top screen. */
	const int row = app->selected;
	if (row <= app->modelCount && row != app->modelTried) {
		app->modelTried = row;
		if (row == 0) {
			if (app->custom.slot[car].active)
				model_unload(app, car);
			app->modelError[0] = 0;
		} else {
			const F3DSCustomEntry *e = &app->modelList[row - 1];
			if (app->custom.slot[car].active && !strcmp(app->custom.slot[car].dir, e->dir))
				app->modelError[0] = 0;   /* already in place, wheels as tuned */
			else if (!e->ok)
				snprintf(app->modelError, sizeof(app->modelError), "%s", e->err);
			else if (model_apply(app, car, e->dir, NULL))
				app->modelError[0] = 0;
			else if (app->custom.slot[car].active)
				model_unload(app, car);   /* the row and the top screen must agree */
		}
		touch(app);
	}
	if (app->input.menuBack) {
		model_restore(app, car, &app->modelBackup);
		go(app, F3DS_SCREEN_WORKSHOP, HOME_MODEL);
		return;
	}
	if (!app->input.menuConfirm)
		return;
	if (app->custom.slot[car].active && row == 1 + app->modelCount) {
		app->wheelBackup = app->custom.slot[car].tune;
		go(app, F3DS_SCREEN_WHEELS, 0);
	} else if (row == 0 || row == rows - 1 || (row <= app->modelCount && app->custom.slot[car].active)) {
		commit_models(app);
		go(app, F3DS_SCREEN_WORKSHOP, HOME_MODEL);
	}
}

enum { WHEEL_FRONT_X = 0, WHEEL_FRONT_Z, WHEEL_REAR_X, WHEEL_REAR_Z, WHEEL_RADIUS, WHEEL_WIDTH,
	WHEEL_RESET, WHEEL_DONE, WHEEL_COUNT };

static void update_wheels(F3DSApp *app)
{
	const int car = app->garage.selected;
	F3DSCustomSlot *slot = &app->custom.slot[car];
	if (!slot->active) {
		go(app, F3DS_SCREEN_MODELS, 0);
		return;
	}
	move_selection(app, WHEEL_COUNT);
	if (app->input.menuBack) {
		slot->tune = app->wheelBackup;
		custom_activate(car, &app->models[car], &slot->tune);
		app->modelTried = -1;
		go(app, F3DS_SCREEN_MODELS, 1 + app->modelCount);
		return;
	}
	const int dir = app->input.menuRight ? 1 : app->input.menuLeft ? -1 : 0;
	F3DSWheelTune t = slot->tune;
	switch (app->selected) {
	case WHEEL_FRONT_X: t.x[0] += dir * 0.02f; break;
	case WHEEL_FRONT_Z: t.z[0] += dir * 0.02f; break;
	case WHEEL_REAR_X: t.x[1] += dir * 0.02f; break;
	case WHEEL_REAR_Z: t.z[1] += dir * 0.02f; break;
	case WHEEL_RADIUS: t.radius += dir * 0.01f; break;
	case WHEEL_WIDTH: t.halfWidth += dir * 0.005f; break;
	default: break;
	}
	if (dir && app->selected < WHEEL_RESET) {
		if (custom_tune_valid(&t)) {
			slot->tune = t;
			custom_activate(car, &app->models[car], &t);
		}
		touch(app);
	}
	if (!app->input.menuConfirm)
		return;
	if (app->selected == WHEEL_RESET) {
		F3DSWheelTune d;
		catalog_clear_custom(car);
		custom_default_tune(car, &app->models[car], &d);
		slot->tune = d;
		custom_activate(car, &app->models[car], &d);
		touch(app);
	} else if (app->selected == WHEEL_DONE) {
		commit_models(app);
		app->modelBackup = *slot;
		app->modelTried = -1;
		go(app, F3DS_SCREEN_MODELS, 1 + app->modelCount);
	}
}

static void update_workshop(F3DSApp *app)
{
	move_selection(app, HOME_COUNT);
	if (app->input.menuBack) {
		go_cars(app);
		return;
	}
	if (!app->input.menuConfirm)
		return;
	app->homeSelected = app->selected;
	switch (app->selected) {
	case HOME_DRIVE:
		place_car_at_start(app);
		go(app, F3DS_SCREEN_DRIVE, 0);
		break;
	case HOME_SAVE:
		if (app->career.active)
			career_do_save(app);
		else if (garage_save(&app->garage, app->garagePath)) {
			app->garageDirty = false;
			notify(app, "Garage Libre sauvegardé");
		} else {
			notify(app, "Échec de la sauvegarde (carte SD)");
		}
		break;
	case HOME_RESTORE:
		garage_restore_car(&app->garage, app->garage.selected);
		app->garageDirty = true;
		notify(app, "Réglage d'origine restauré");
		break;
	case HOME_SWAP:
		go(app, F3DS_SCREEN_ENGINES, app->garage.engine[app->garage.selected]);
		break;
	case HOME_DYNO:
		go(app, F3DS_SCREEN_DYNO, 0);
		break;
	case HOME_MODEL:
		open_models(app);
		break;
	case HOME_CARS:
		go_cars(app);
		break;
	default:
		app->page = (F3DSWorkshopPage)app->selected;
		go(app, F3DS_SCREEN_WORKSHOP_PAGE, 0);
		break;
	}
}

int app_board_rows(const F3DSApp *app, int out[BOARD_ROWS])
{
	if (!app->worldReady || app->courses.count <= 0)
		return 0;
	float px = app->car.pos.x, pz = app->car.pos.z;
	if (app->garageAt >= 0 && app->garageAt < app->world.garageCount) {
		px = app->world.garage[app->garageAt].doorX;
		pz = app->world.garage[app->garageAt].doorZ;
	}
	float dist[BOARD_ROWS];
	int n = 0;
	for (int i = 0; i < app->courses.count; ++i) {
		const F3DSCourse *cs = &app->courses.course[i];
		const float d = hypotf(cs->startX - px, cs->startZ - pz);
		int at = n < BOARD_ROWS ? n : BOARD_ROWS;
		while (at > 0 && dist[at - 1] > d)
			--at;
		if (at >= BOARD_ROWS)
			continue;
		const int last = n < BOARD_ROWS ? n : BOARD_ROWS - 1;
		for (int j = last; j > at; --j) {
			dist[j] = dist[j - 1];
			out[j] = out[j - 1];
		}
		dist[at] = d;
		out[at] = i;
		if (n < BOARD_ROWS)
			++n;
	}
	return n;
}

/* ------------------------------------------------------------- events -- */

static void open_events(F3DSApp *app)
{
	events_sync(&app->career.ev);
	events_special(app->career.d.seed, app->career.ev.week, &app->courses, &app->special);
	go(app, F3DS_SCREEN_EVENTS, 0);
}

/* Starts a round of a cup (row EVROW_CHAMP + tier) or the special race. */
static void start_event_race(F3DSApp *app, int row)
{
	F3DSEventData *ev = &app->career.ev;
	int course, opponents, level;
	if (row == EVROW_SPECIAL) {
		if (ev->specialDone) {
			notify(app, "Spéciale déjà gagnée cette semaine");
			return;
		}
		if (app->special.course < 0) {
			notify(app, "Aucun parcours sur cette île");
			return;
		}
		const int pi = vehicle_pi(current_def(app));
		if (pi > app->special.piMax) {
			char t[64];
			snprintf(t, sizeof(t), "Voiture trop forte : PI %d (max %d)", pi, app->special.piMax);
			notify(app, t);
			return;
		}
		course = app->special.course;
		opponents = app->special.opponents;
		level = app->special.level;
	} else {
		const int tier = row - EVROW_CHAMP;
		if (ev->round[tier] >= EVENT_ROUNDS)
			events_champ_restart(ev, tier);
		course = events_champ_course(app->career.d.seed, tier, ev->round[tier], &app->courses);
		if (course < 0) {
			notify(app, "Aucun parcours sur cette île");
			return;
		}
		opponents = events_champ(tier)->opponents;
		level = events_champ(tier)->level;
		app->eventTier = tier;
	}
	app->courseChoice = course;
	app->raceMode = RACE_MODE_RACE;
	app->eventOpponents = opponents;
	app->eventLevel = level;
	app->eventRace = row == EVROW_SPECIAL ? 2 : 1;
	if (row == EVROW_SPECIAL) {
		app->eventHour = events_special_hour(app->special.hour);
		app->hour = app->eventHour;
		app->eventWeather = app->special.rain ? F3DS_WEATHER_RAIN : F3DS_WEATHER_SUN;
	}
	start_race(app);
	if (app->screen != F3DS_SCREEN_DRIVE) { /* start_race gave up */
		app->eventRace = 0;
		app->eventHour = -1.0f;
		app->eventWeather = -1;
	}
}

static void update_events(F3DSApp *app)
{
	F3DSEventData *ev = &app->career.ev;
	move_selection(app, EVROW_COUNT);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected == EVROW_BACK)) {
		go(app, F3DS_SCREEN_CAREER, CAREER_EVENTS);
		return;
	}
	const int row = app->selected;
	const bool race = row >= EVROW_CHAMP && row < EVROW_BACK;
	if (app->input.menuConfirm && row < EVENT_SLOTS) {
		const int pay = events_claim(ev, app->career.d.seed, row);
		if (pay > 0) {
			char t[48];
			career_add_money(&app->career, pay);
			snprintf(t, sizeof(t), "Défi réussi : +%d ¥", pay);
			notify(app, t);
			app->careerDirty = true;
		}
	} else if (app->input.menuConfirm && race) {
		start_event_race(app, row);
	} else if ((app->input.keysDown & KEY_Y) && race && app->gpsReady) {
		/* The navigation takes the player to the start of the next race. */
		int course = -1;
		if (row == EVROW_SPECIAL)
			course = app->special.course;
		else
			course = events_champ_course(app->career.d.seed, row - EVROW_CHAMP,
				ev->round[row - EVROW_CHAMP] >= EVENT_ROUNDS ? 0 : ev->round[row - EVROW_CHAMP], &app->courses);
		if (course >= 0 && gps_set_destination(&app->gps, &app->net, app->courses.course[course].startX,
		    app->courses.course[course].startZ, app->car.pos.x, app->car.pos.z) == GPS_OK) {
			notify(app, "Navigation vers le départ");
			place_for_drive(app);
			go(app, F3DS_SCREEN_DRIVE, 0);
		} else {
			notify(app, "Départ introuvable");
		}
	}
}

static void update_board(F3DSApp *app)
{
	int rows[BOARD_ROWS];
	const int n = app_board_rows(app, rows);
	move_selection(app, n + 1);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected >= n)) {
		go(app, F3DS_SCREEN_CAREER, CAREER_BOARD);
		return;
	}
	if (app->input.menuConfirm) {
		app->courseChoice = rows[app->selected];
		go(app, F3DS_SCREEN_RACE_MENU, RACEMENU_START);
	}
}

/* Moves the map cursor and sets or cancels the destination of the navigation. */
static int map_garage_at(const F3DSApp *app, float x, float z, float radius)
{
	if (!app->career.active)
		return -1;
	int best = -1;
	float bestD = radius;
	for (int i = 0; i < app->world.garageCount; ++i) {
		if (!(app->career.garageKnown[i >> 5] & (1u << (i & 31))))
			continue;
		const float d = hypotf(app->world.garage[i].doorX - x, app->world.garage[i].doorZ - z);
		if (d <= bestD) { bestD = d; best = i; }
	}
	return best;
}

/* Sends the navigation to a point of the map, or cancels it when it was already
 * the destination (a garage near the point counts as the point). */
static void map_goto(F3DSApp *app, float x, float z)
{
	if (!app->worldReady || !app->gpsReady)
		return;
	const float reach = app->world.size / (float)MAP_OVERVIEW * 7.0f;
	const int garage = map_garage_at(app, x, z, fmaxf(90.0f, reach));
	if (garage >= 0) {
		const F3DSGarageSpot *spot = &app->world.garage[garage];
		const int r = gps_set_destination(&app->gps, &app->net, spot->doorX, spot->doorZ,
			app->car.pos.x, app->car.pos.z);
		if (r == GPS_OK) {
			char msg[64];
			snprintf(msg, sizeof(msg), "GPS : garage %.22s", app->world.sites[spot->site].name);
			notify(app, msg);
		} else {
			notify(app, r == GPS_NO_ROAD ? "Aucune route vers ce garage" :
				r == GPS_NO_MEMORY ? "Mémoire GPS insuffisante" : "Garage inaccessible");
		}
		return;
	}
	if (app->gps.active && hypotf(app->gps.destX - x, app->gps.destZ - z) < reach) {
		gps_clear(&app->gps);
		notify(app, "Itinéraire annulé");
		return;
	}
	static const char *const why[] = { "", "Aucune route ici", "Rejoignez une route d'abord", "Lieu inaccessible",
		"Mémoire insuffisante" };
	const int r = gps_set_destination(&app->gps, &app->net, x, z, app->car.pos.x,
		app->car.pos.z);
	if (r == GPS_OK) {
		char text[48];
		snprintf(text, sizeof(text), "Itinéraire : %.1f km", app->gps.route.length / 1000.0f);
		notify(app, text);
	} else {
		notify(app, why[r]);
	}
}

static void map_pick(F3DSApp *app)
{
	if (!app->worldReady)
		return;
	const float step = app->world.size / (float)MAP_OVERVIEW * 4.0f;
	const float lim = app->world.half;
	if (app->input.menuUp) app->mapCursorZ += step;
	if (app->input.menuDown) app->mapCursorZ -= step;
	if (app->input.menuLeft) app->mapCursorX += step; /* east is to the left of the map */
	if (app->input.menuRight) app->mapCursorX -= step;
	app->mapCursorX = clampf(app->mapCursorX, -lim, lim);
	app->mapCursorZ = clampf(app->mapCursorZ, -lim, lim);
	if (app->input.menuConfirm)
		map_goto(app, app->mapCursorX, app->mapCursorZ);
}

static void update_dyno(F3DSApp *app)
{
	if (app->input.menuBack || app->input.menuConfirm)
		go(app, F3DS_SCREEN_WORKSHOP, HOME_DYNO);
}

static void update_engines(F3DSApp *app)
{
	move_selection(app, F3DS_CAR_COUNT + 1);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected >= F3DS_CAR_COUNT)) {
		go(app, F3DS_SCREEN_WORKSHOP, HOME_SWAP);
		return;
	}
	if (!app->input.menuConfirm)
		return;
	const int car = app->garage.selected, e = app->selected;
	if (e == app->garage.engine[car]) {
		notify(app, "Ce moteur est déjà monté");
		return;
	}
	char text[64];
	if (app->career.active) {
		const int price = career_engine_price(e);
		if (!career_owns_engine(&app->career, e) && career_buy_engine(&app->career, e) != 0) {
			snprintf(text, sizeof(text), "Il manque %d ¥", (int)(price - app->career.d.money));
			notify(app, text);
			return;
		}
		career_fit_engine(&app->career, &app->garage, car, e);
		app->careerDirty = true;
	} else {
		garage_set_engine(&app->garage, car, e);
		app->garageDirty = true;
	}
	catalog_engine_label(e, text, sizeof(text));
	char msg[64];
	snprintf(msg, sizeof(msg), "Monté : %.40s", text);
	notify(app, msg);
	touch(app);
}

static void update_workshop_page(F3DSApp *app)
{
	const int count = workshop_item_count(app->page) + 1;
	move_selection(app, count);
	if (app->input.menuBack || (app->input.menuConfirm && app->selected == count - 1)) {
		go(app, F3DS_SCREEN_WORKSHOP, app->homeSelected);
		return;
	}
	const int dir = app->input.menuLeft ? -1 : (app->input.menuRight || app->input.menuConfirm) ? 1 : 0;
	if (dir && app->selected < count - 1) {
		if (app->career.active) {
			char msg[48];
			msg[0] = 0;
			if (career_adjust(&app->career, &app->garage, app->page, app->selected, dir, msg)) {
				app->careerDirty = true;
				touch(app);
			}
			if (msg[0])
				notify(app, msg);
		} else if (workshop_adjust(&app->garage, app->page, app->selected, dir)) {
			app->garageDirty = true;
			touch(app);
		}
	}
}

static void resume_drive(F3DSApp *app)
{
	autosave_settings(app);
	go(app, F3DS_SCREEN_DRIVE, 0);
}

/* ------------------------------------------------------------ photo mode -- */

static void open_photo(F3DSApp *app)
{
	camera_to_settings(app);
	FVec3 eye = app->camera.eye, target = app->camera.target;
	if (app->camera.mode == F3DS_CAM_COCKPIT) {
		/* From the driver's seat the car would hide: start behind it. */
		const FVec3 f = yaw_forward(app->car.yaw);
		eye = fvec3(app->car.pos.x - f.x * 6.0f, app->car.pos.y + 2.2f, app->car.pos.z - f.z * 6.0f);
		target = fvec3_add(app->car.pos, fvec3(0.0f, 0.7f, 0.0f));
	}
	photo_begin(&app->photo, eye, target, app->hour, app->settings.haze, F3DS_FOV_BASE);
	app->photo.steer = clampf(app->car.steerAngle / fmaxf(current_def(app)->maxSteerAngle, 0.1f), -1.0f, 1.0f);
	app->photo.steer = roundf(app->photo.steer * 10.0f) / 10.0f;
	app->photoCar = app->car;
	app->photoPanel = true;
	app->photoShoot = false;
	go(app, F3DS_SCREEN_PHOTO, 0);
}

static void update_photo(F3DSApp *app, const F3DSRawInput *raw, float dt)
{
	F3DSPhoto *p = &app->photo;
	const F3DSInputState *in = &app->input;
	if (in->menuBack) {
		int rows[PAUSE_COUNT];
		const int count = app_pause_rows(app, rows);
		int at = 0;
		for (int i = 0; i < count; ++i)
			if (rows[i] == PAUSE_PHOTO)
				at = i;
		go(app, F3DS_SCREEN_PAUSE, at);
		return;
	}
	if (in->pausePressed) {
		app->photoPanel = !app->photoPanel;
		touch(app);
	}
	if (app->photoPanel) {
		/* The circle pad flies the camera: only the d-pad drives the panel. */
		if (raw->repeat & KEY_DUP) { app->selected = (app->selected + F3DS_PHOTO_ROW_COUNT - 1) % F3DS_PHOTO_ROW_COUNT; touch(app); }
		if (raw->repeat & KEY_DDOWN) { app->selected = (app->selected + 1) % F3DS_PHOTO_ROW_COUNT; touch(app); }
		const int dir = (raw->repeat & KEY_DLEFT) ? -1 : ((raw->repeat & KEY_DRIGHT) || in->menuConfirm) ? 1 : 0;
		if (dir && app->selected == F3DS_PHOTO_ROW_SHOOT) {
			if (in->menuConfirm)
				app->photoShoot = true;
		} else if (dir && app->selected == F3DS_PHOTO_ROW_BACK) {
			if (in->menuConfirm) {
				int rows[PAUSE_COUNT];
				const int count = app_pause_rows(app, rows);
				int at = 0;
				for (int i = 0; i < count; ++i)
					if (rows[i] == PAUSE_PHOTO)
						at = i;
				go(app, F3DS_SCREEN_PAUSE, at);
				return;
			}
		} else if (dir) {
			photo_adjust(p, app->selected, dir);
			touch(app);
		}
	} else if (in->menuConfirm) {
		app->photoShoot = true;
	}
	photo_move(p, raw, dt);
	photo_limit(p, app->car.pos);
	if (app->worldReady) {
		const float x = p->eye.x, z = p->eye.z;
		const float floor = fmaxf(world_height_at(&app->world, x, z, p->eye.y), world_water_level(&app->world, x, z)) + 0.4f;
		p->eye.y = fmaxf(p->eye.y, floor);
	}
	app->photoCar.steerAngle = p->steer * current_def(app)->maxSteerAngle;
}

bool app_photo_request(F3DSApp *app, char *path, int size)
{
	if (!app->photoShoot || app->screen != F3DS_SCREEN_PHOTO)
		return false;
	app->photoShoot = false;
	mkdir(app->photoDir, 0777);
	return photo_next_path(app->photoDir, path, size);
}

void app_photo_done(F3DSApp *app, bool ok)
{
	if (ok) {
		app->photo.shots++;
		notify(app, "Photo enregistrée (SD : photos)");
	} else {
		notify(app, "Photo impossible : carte SD ?");
	}
	touch(app);
}

static void update_pause(F3DSApp *app)
{
	move_selection(app, app_pause_count(app));
	if (app->input.menuBack || app->input.pausePressed) {
		resume_drive(app);
		return;
	}
	if (!app->input.menuConfirm)
		return;
	int rows[PAUSE_COUNT];
	const int count = app_pause_rows(app, rows);
	switch (rows[app->selected < count ? app->selected : 0]) {
	case PAUSE_RESUME: resume_drive(app); break;
	case PAUSE_RESET:
		if (app->race.active) {
			float x, z, yaw;
			race_player_reset(&app->race, &x, &z, &yaw);
			const F3DSRoute *route = &app->race.route;
			place_car(app, x, z, yaw, route->point[route_index_at(route, app->race.playerProgress)].y + 1.0f);
		} else {
			place_car_on_road(app);
		}
		resume_drive(app);
		break;
	case PAUSE_TRAVEL:
		if (app->race.active) {
			/* Giving up the race. */
			stop_race(app);
			place_car_at_start(app);
			go_home(app, MAIN_RACE, CAREER_RACE);
		} else {
			go(app, F3DS_SCREEN_TRAVEL, 0);
		}
		break;
	case PAUSE_TOW: {
		const int g = nearest_garage(app, app->car.pos.x, app->car.pos.z);
		if (g < 0)
			break;
		const int fee = career_tow(&app->career, app->garage.selected);
		career_store_damage(&app->career, app->garage.selected, &app->car);
		garage_place(app, g);
		app->garageLatch = true;
		app->careerDirty = true;
		go(app, F3DS_SCREEN_CAREER, CAREER_DRIVE);
		char text[48];
		snprintf(text, sizeof(text), "Dépanneuse : -%d ¥, 20 %% d'essence", fee);
		notify(app, text);
		break;
	}
	case PAUSE_MAP:
		app->mapVisible = true;
		app->mapCursorX = app->car.pos.x;
		app->mapCursorZ = app->car.pos.z;
		touch(app);
		break;
	case PAUSE_PHOTO: open_photo(app); break;
	case PAUSE_SETTINGS: open_settings(app); break;
	case PAUSE_AIDS: open_aids(app); break;
	case PAUSE_WORKSHOP:
		autosave_settings(app);
		stop_race(app);
		place_car_at_start(app);
		app->homeSelected = HOME_DRIVE;
		go(app, F3DS_SCREEN_WORKSHOP, HOME_DRIVE);
		break;
	case PAUSE_CARS:
		autosave_settings(app);
		stop_race(app);
		if (app->career.active)
			career_store_damage(&app->career, app->garage.selected, &app->car);
		place_car_at_start(app);
		go_cars(app);
		break;
	default:
		autosave_settings(app);
		stop_race(app);
		if (app->career.active) {
			career_store_damage(&app->career, app->garage.selected, &app->car);
			if (app->careerDirty) {
				app->leaveReturn = F3DS_SCREEN_PAUSE;
				go(app, F3DS_SCREEN_CONFIRM_LEAVE, 0);
			} else {
				career_leave(app);
			}
		} else {
			place_car_at_start(app);
			go(app, F3DS_SCREEN_MAIN, MAIN_FREE);
		}
		break;
	}
}

static void update_travel(F3DSApp *app)
{
	const int count = app->world.siteCount + 1; /* + back */
	move_selection(app, count);
	const int page = app->input.menuRight ? 8 : app->input.menuLeft ? -8 : 0;
	if (page) {
		const int next = app->selected + page;
		app->selected = next < 0 ? 0 : next >= count ? count - 1 : next;
		touch(app);
	}
	if (app->input.menuBack || (app->input.menuConfirm && app->selected == count - 1)) {
		go(app, F3DS_SCREEN_PAUSE, PAUSE_TRAVEL);
	} else if (app->input.pausePressed) {
		resume_drive(app);
	} else if (app->input.menuConfirm) {
		const F3DSSite *site = &app->world.sites[app->selected];
		place_car(app, site->roadX, site->roadZ, site->roadYaw, OPEN_SKY);
		resume_drive(app);
		notify(app, site->name);
	}
}

/* Traffic level in force: none during a race. */
static int traffic_wanted(const F3DSApp *app)
{
	return app->race.active ? 0 : app->settings.traffic;
}

static void update_drive(F3DSApp *app, int steps)
{
	app->pendingGearUp |= app->input.gearUp;
	app->pendingGearDown |= app->input.gearDown;
	app->input.absEnabled = app->settings.abs;
	app->input.tcsEnabled = app->settings.tcs;
	app->input.escEnabled = app->settings.esc;
	if (app->brakeLatch) {
		if (app->input.brake > 0.0f)
			app->input.brake = 0.0f;
		else
			app->brakeLatch = false;
	}
	float impact = 0.0f;
	F3DSHit hit = { 0 };
	F3DSGround ground;
	app_ground(app, &ground);
	const bool traffic_on = app->worldReady && app->netReady && traffic_wanted(app) > 0;
	traffic_set_level(&app->traffic, traffic_wanted(app));
	/* The obstacles around the car barely change within one frame. */
	F3DSCollider near[NEAR_COLLIDERS];
	const int obstacles = scenery_colliders(&app->scenery, app->car.pos.x, app->car.pos.z,
		COLLIDER_RADIUS, near, NEAR_COLLIDERS);
	for (int i = 0; i < steps; ++i) {
		F3DSInputState step = app->input;
		/* A shift request is delivered to exactly one simulation step, even
		 * if this frame had none. */
		step.gearUp = app->pendingGearUp;
		step.gearDown = app->pendingGearDown;
		if (app->race.active)
			race_player_input(&app->race, &step);
		else if (app->career.active && app->career.d.fuel[app->garage.selected] <= 0.0f)
			step.throttle = 0.0f; /* dry */
		app->pendingGearUp = app->pendingGearDown = 0;
		app->prevPos = app->car.pos;
		app->prevYaw = app->car.yaw;
		app->prevOrient = app->car.orient;
		app->ground.y = app->car.pos.y + BODY_HEIGHT;
		app->car.draft = app->race.active ? race_draft(&app->race, &app->car, &app->car, -1) : 0.0f;
		physics_step(current_def(app), &app->car, &step, &ground, app->loop.dt);
		collision_resolve_swept(current_def(app), &app->car, near, obstacles, app->prevPos,
			app->loop.dt);
		if (traffic_on) {
			const F3DSCarVisual *vis = catalog_visual(app->garage.selected);
			const F3DSTrafficPlayer who = { app->car.pos.x, app->car.pos.z, app->car.vx, app->car.vz,
				app->car.yaw, vis->halfWidth, vis->halfLength };
			traffic_step(&app->traffic, &who, &app->scenery, app->loop.dt);
			traffic_collide(&app->traffic, current_def(app), &app->car, app->loop.dt);
		}
		if (app->race.active)
			race_update(&app->race, &app->scenery, current_def(app), &app->car, &app->records,
				season_slick(&app->season, app->weather.wet), app->loop.dt);
		impact = fmaxf(impact, app->car.impact);
		if (app->car.hit.speed + app->car.hit.slide > hit.speed + hit.slide)
			hit = app->car.hit;
	}
	app->otherCount = 0;
	if (traffic_on) {
		traffic_pose(&app->traffic);
		app->otherCount = traffic_others(&app->traffic, app->others, OTHERS_MAX);
	}
	if (app->race.active)
		app->otherCount = race_others(&app->race, app->others, OTHERS_MAX, core_loop_alpha(&app->loop));
	/* The finish: the record is kept, then the result shows. */
	if (app->race.active && app->race.state == RACE_FINISHED && app->race.finishedFor > 3.0f) {
		if (app->race.newRecord)
			records_save(&app->records, app->recordsPath);
		career_pay_race(app);
		go(app, F3DS_SCREEN_RACE_RESULT, 0);
	}
	if (app->career.active) {
		career_store_damage(&app->career, app->garage.selected, &app->car);
		app->career.d.hasPos = true;
		app->career.d.posX = app->car.pos.x;
		app->career.d.posZ = app->car.pos.z;
		app->career.d.yaw = app->car.yaw;
		career_fuel_tick(app, steps * app->loop.dt);
		career_event_tick(app, steps * app->loop.dt);
		career_check_wrecks(app);
		career_check_garage_discovery(app);
		career_check_garage(app);
	}
	if (steps > 0 && !app->race.active)
		gps_tick(app, steps * app->loop.dt);
	if (steps > 0)
		region_tick(app, steps * app->loop.dt);
	if (steps > 0) {
		app->car.impact = impact;
		app->car.hit = hit;
		app->ground.y = app->car.pos.y + BODY_HEIGHT;
		const F3DSGround drawn = { .ctx = &app->ground, .height = app->worldReady ? drawn_height : NULL };
		effects_update(&app->effects, current_def(app), &app->car, &drawn, steps * app->loop.dt);
	}
	if (app->car.submerged > SUNK_LIMIT || fabsf(app->car.pos.x) > app->world.half - 8.0f ||
	    fabsf(app->car.pos.z) > app->world.half - 8.0f) {
		place_car_on_road(app);
		notify(app, "Voiture sortie de l'eau");
	}
	app->hour = app->eventHour >= 0.0f ? app->eventHour : app->settings.timeMode == F3DS_TIME_CYCLE ?
		fmodf(app->hour + steps * app->loop.dt * 24.0f / F3DS_DAY_SECONDS, 24.0f) :
		settings_hour(app->settings.timeMode);
	update_season(app);
	weather_update(&app->weather, app->eventWeather >= 0 ? app->eventWeather : app->settings.weather, (uint32_t)app->world.seed,
		steps * app->loop.dt);
	lightning_update(&app->lightning, app->weather.rain, app->settings.lightning != 0 && !in_garage(app),
		steps * app->loop.dt);
}

/* Stationary engine preview in the garage; holding R revs it. */
static void update_preview_engine(F3DSApp *app, bool rev, float dt)
{
	const F3DSVehicleDef *d = current_def(app);
	F3DSVehicleState *c = &app->car;
	const float target = rev ? d->maxRpm * 0.96f : d->idleRpm;
	c->rpm = approachf(clampf(c->rpm, d->idleRpm, d->maxRpm), target, (rev ? 5200.0f : 3800.0f) * dt);
	c->engineLoad = rev ? 0.9f : 0.08f;
	const float spool = smoothstepf((c->rpm - d->idleRpm) / fmaxf((d->maxRpm - d->idleRpm) * 0.5f, 1.0f));
	c->boost = approachf(c->boost, d->inductionType != F3DS_INDUCTION_NONE && rev ? d->turboBoostBar * spool : 0.0f,
		(rev ? 2.0f : 6.0f) * fmaxf(d->turboBoostBar, 0.5f) * dt);
}

/* The menus opened over a paused drive, directly or through one another. */
static bool over_drive(const F3DSApp *app)
{
	if (app->screen == F3DS_SCREEN_AIDS)
		return app->aidsReturn == F3DS_SCREEN_PAUSE ||
			app->settingsReturn == F3DS_SCREEN_PAUSE;
	return app->screen == F3DS_SCREEN_SETTINGS && app->settingsReturn == F3DS_SCREEN_PAUSE;
}

static bool in_garage(const F3DSApp *app)
{
	if (!app->worldReady)
		return true;
	switch (app->screen) {
	case F3DS_SCREEN_DRIVE:
	case F3DS_SCREEN_PAUSE:
	case F3DS_SCREEN_TRAVEL:
	case F3DS_SCREEN_PHOTO:
		return false;
	case F3DS_SCREEN_SETTINGS:
	case F3DS_SCREEN_AIDS:
		return !over_drive(app);
	default:
		return true;
	}
}

/* The road in front of the car as a route, for the co-driver when no race or
 * navigation is under way. Returns the number of points. */
static int road_ahead(const F3DSApp *app, F3DSRoutePoint *out, int max)
{
	const F3DSWorld *w = &app->world;
	F3DSRoadHit h;
	if (!app->worldReady || !world_road_nearest(w, app->car.pos.x, app->car.pos.z, 14.0f, &h))
		return 0;
	const F3DSRoadSample *a = &w->samples[h.sample];
	if (a->flags & F3DS_SAMPLE_LAST)
		return 0;
	const F3DSRoadSample *b = a + 1;
	const FVec3 f = yaw_forward(app->car.yaw);
	const int dir = (b->x - a->x) * f.x + (b->z - a->z) * f.z >= 0.0f ? 1 : -1;
	int n = 0;
	memset(&out[0], 0, sizeof out[0]);
	out[0].x = h.x;
	out[0].z = h.z;
	n = 1;
	int s = dir > 0 ? h.sample + 1 : h.sample;
	float dist = 0.0f;
	while (n < max && s >= 0 && s < w->sampleCount) {
		const F3DSRoadSample *p = &w->samples[s];
		dist += hypotf(p->x - out[n - 1].x, p->z - out[n - 1].z);
		memset(&out[n], 0, sizeof out[n]);
		out[n].x = p->x;
		out[n].z = p->z;
		out[n].dist = dist;
		++n;
		if (dist > 520.0f)
			break;
		if (dir > 0) {
			if (p->flags & F3DS_SAMPLE_LAST)
				break;
			++s;
		} else {
			if (s == 0 || (w->samples[s - 1].flags & F3DS_SAMPLE_LAST))
				break;
			--s;
		}
	}
	return n;
}

/* The stylus on the lower screen while driving, and the bends ahead for the
 * co-driver page. */
static void update_lower_screen(F3DSApp *app, const F3DSRawInput *raw, float dt)
{
	F3DSLowerScreen *ls = &app->lower;
	if (app->worldReady) {
		const F3DSLsTouch t = { (raw->down & KEY_TOUCH) != 0, (raw->held & KEY_TOUCH) != 0,
			raw->touchX, raw->touchY, dt };
		const F3DSLsEvent ev = lowerscreen_touch(ls, &t, app->car.pos.x, app->car.pos.z, app->car.yaw,
			app->world.size / (float)MAP_DETAIL);
		if (ev.type == LS_EV_GPS)
			map_goto(app, ev.x, ev.z);
		if (ev.type != LS_EV_NONE)
			touch(app);
		if (t.held)
			touch(app);  /* the map follows the stylus */
	}
	app->tripTime += dt;
	app->tripDist += fabsf(app->car.speed) * dt;
	app->tripTop = fmaxf(app->tripTop, fabsf(app->car.speed));
	app->noteTimer -= dt;
	if (app->noteTimer > 0.0f)
		return;
	app->noteTimer = 0.25f;
	const F3DSRoute *route = NULL;
	float progress = 0.0f;
	if (app->race.active && app->race.route.count > 2) {
		route = &app->race.route;
		progress = app->race.playerProgress;
	} else if (app->gpsReady && app->gps.active && app->gps.route.count > 2) {
		route = &app->gps.route;
		progress = app->gps.progress;
	}
	if (route) {
		app->noteCount = pacenotes_scan(route->point, route->count, progress, 450.0f, app->notes, PACE_MAX);
		app->noteSource = app->race.active ? 1 : 2;
	} else {
		static F3DSRoutePoint ahead[300];
		const int n = road_ahead(app, ahead, 300);
		app->noteCount = n > 3 ? pacenotes_scan(ahead, n, 0.0f, 450.0f, app->notes, PACE_MAX) : 0;
		app->noteSource = n > 3 ? 3 : 0;
	}
	/* The co-driver calls the bend coming up. */
	const bool racing = !app->race.active || app->race.state == RACE_RUNNING;
	if (ls->voice && racing && app->screen == F3DS_SCREEN_DRIVE && app->noteCount > 0 && app->voiceCount == 0)
		app->voiceCount = copilot_update(&app->copilot, app->notes, app->noteCount, app->tripDist,
			fabsf(app->car.speed), 0.25f, app->voiceWords);
	else
		copilot_update(&app->copilot, NULL, 0, app->tripDist, 0.0f, 0.25f, app->voiceWords);
}

bool app_audio_voice(F3DSApp *app, int *words, int *count, float *volume)
{
	if (app->voiceCount <= 0)
		return false;
	memcpy(words, app->voiceWords, sizeof(int) * (size_t)app->voiceCount);
	*count = app->voiceCount;
	*volume = app->settings.masterVolume;
	app->voiceCount = 0;
	return true;
}

void app_update(F3DSApp *app, const F3DSRawInput *raw, float elapsed)
{
	if (!isfinite(elapsed) || elapsed < 0.0f)
		elapsed = 0.0f;
	input_map(&app->input, &app->settings.input, raw);
	const int steps = core_loop_advance(&app->loop, elapsed);
	const float dt = fminf(elapsed, 0.1f);
	app->time = fmodf(app->time + dt, 3600.0f);
	/* Waiting for the host to build the island. */
	if (app->loadPending)
		return;
	app->car.impact = 0.0f;
	if (app->messageTime > 0.0f) {
		app->messageTime -= dt;
		if (app->messageTime <= 0.0f) { app->message[0] = '\0'; touch(app); }
	}

	/* The map can be opened from anywhere. */
	const bool binding = app->screen == F3DS_SCREEN_SETTINGS && app->rebindAction >= 0;
	if (app->input.mapPressed && !binding && app->screen == F3DS_SCREEN_DRIVE && !app->mapVisible) {
		/* While driving SELECT turns the pages of the lower screen. */
		app->lower.page = (app->lower.page + 1) % LS_PAGE_COUNT;
		touch(app);
	} else if (app->input.mapPressed && !binding) {
		app->mapVisible = !app->mapVisible;
		app->mapCursorX = app->car.pos.x;
		app->mapCursorZ = app->car.pos.z;
		touch(app);
	} else if (app->mapVisible && app->screen != F3DS_SCREEN_DRIVE) {
		/* In menus the map takes the input until closed; the d-pad moves a cursor
		 * and A sends the navigation there (or cancels it, on the same spot). */
		map_pick(app);
		if (app->input.menuBack || app->input.pausePressed) {
			app->mapVisible = false;
			touch(app);
		}
		return;
	}

	if (app->screen == F3DS_SCREEN_DRIVE && !app->mapVisible)
		update_lower_screen(app, raw, dt);

	if (in_garage(app)) {
		app->inspectAngle = wrap_angle(app->inspectAngle +
			(fabsf(app->input.orbit) > 0.02f ? -app->input.orbit * 2.4f : 0.18f) * dt);
		update_preview_engine(app, (raw->held & KEY_R) != 0, dt);
	}

	switch (app->screen) {
	case F3DS_SCREEN_MAIN: update_main(app); break;
	case F3DS_SCREEN_CARS: update_cars(app); break;
	case F3DS_SCREEN_WORKSHOP: update_workshop(app); break;
	case F3DS_SCREEN_WORKSHOP_PAGE: update_workshop_page(app); break;
	case F3DS_SCREEN_MODELS: update_models(app); break;
	case F3DS_SCREEN_WHEELS: update_wheels(app); break;
	case F3DS_SCREEN_DRIVE:
		if (app->input.pausePressed) {
			camera_to_settings(app);
			go(app, F3DS_SCREEN_PAUSE, PAUSE_RESUME);
			break;
		}
		update_drive(app, steps);
		break;
	case F3DS_SCREEN_PAUSE: update_pause(app); break;
	case F3DS_SCREEN_PHOTO: update_photo(app, raw, dt); break;
	case F3DS_SCREEN_TRAVEL: update_travel(app); break;
	case F3DS_SCREEN_ISLAND: update_island(app); break;
	case F3DS_SCREEN_RACE_MENU: update_race_menu(app); break;
	case F3DS_SCREEN_RACE_RESULT: update_race_result(app); break;
	case F3DS_SCREEN_SETTINGS: update_settings(app); break;
	case F3DS_SCREEN_AIDS: update_aids(app); break;
	case F3DS_SCREEN_PROGRESSION: update_progression(app); break;
	case F3DS_SCREEN_CAREER: update_career(app); break;
	case F3DS_SCREEN_STARTER: update_starter(app); break;
	case F3DS_SCREEN_SHOP: update_shop(app); break;
	case F3DS_SCREEN_ENGINES: update_engines(app); break;
	case F3DS_SCREEN_DYNO: update_dyno(app); break;
	case F3DS_SCREEN_BOARD: update_board(app); break;
	case F3DS_SCREEN_EVENTS: update_events(app); break;
	case F3DS_SCREEN_CONFIRM_LEAVE: update_confirm_leave(app); break;
	case F3DS_SCREEN_CONFIRM_QUIT:
		if (app->input.menuConfirm) app->quit = true;
		else if (app->input.menuBack) go(app, F3DS_SCREEN_MAIN, MAIN_QUIT);
		break;
	default: break;
	}

	if (app->screen == F3DS_SCREEN_DRIVE) {
		F3DSView v;
		app_view(app, &v);
		camera_motion(&app->camera, app->car.vx, app->car.vz);
		camera_update(&app->camera, catalog_visual(v.carId), v.pos, v.orient, app->car.speed,
			&app->input, dt);
		app->camera.fovScale = settings_speed_scale(app->settings.speedFov);
		app->camera.shakeScale = settings_speed_scale(app->settings.speedShake);
		camera_feel(&app->camera, &app->car, settings_camera_strength(&app->settings), dt);
		/* The race cameras: the start line during the countdown, the finish line after it. */
		F3DSCineKind cine = F3DS_CINE_NONE;
		float cineTime = 0.0f;
		if (app->race.active && settings_camera_strength(&app->settings) > 0.0f) {
			if (app->race.state == RACE_COUNTDOWN) {
				cine = F3DS_CINE_START;
				cineTime = fmaxf(COUNTDOWN_SECONDS - app->race.countdown, 0.0f);
			} else if (app->race.state == RACE_FINISHED && app->race.finishedFor < 3.2f) {
				cine = F3DS_CINE_FINISH;
				cineTime = app->race.finishedFor;
			}
		}
		camera_cinematic(&app->camera, cine, v.pos, v.yaw, cineTime, COUNTDOWN_SECONDS - 0.3f, dt);
		/* The chase view and the race cameras stay above the ground. */
		if ((app->camera.mode == F3DS_CAM_CHASE || app->camera.cineBlend > 0.0f) && app->worldReady) {
			const float x = app->camera.eye.x, z = app->camera.eye.z;
			const float level = app->car.pos.y + BODY_HEIGHT;
			app->camera.eye.y = fmaxf(app->camera.eye.y, fmaxf(world_height_at(&app->world, x, z,
				level), world_water_level(&app->world, x, z)) + 0.6f);
			/* It follows the car through tunnels instead of cutting walls. */
			world_tunnel_clamp(&app->world, level, 0.35f, &app->camera.eye);
		}
	} else if (app->screen == F3DS_SCREEN_PAUSE || (over_drive(app) && !in_garage(app))) {
		/* Preview camera settings without letting the pause inputs move it. */
		F3DSInputState still;
		memset(&still, 0, sizeof(still));
		F3DSCamera *cam = &app->camera;
		camera_update(cam, catalog_visual(app->garage.selected), app->car.pos, app->car.orient,
			0.0f, &still, 0.0f);
		cam->fov = F3DS_FOV_BASE;
	}
}

void app_suspend(F3DSApp *app)
{
	if (app->screen == F3DS_SCREEN_DRIVE) {
		camera_to_settings(app);
		go(app, F3DS_SCREEN_PAUSE, PAUSE_RESUME);
	}
	app->loop.accumulator = 0.0f;
}

void app_shutdown(F3DSApp *app)
{
	autosave_settings(app);
}

void app_view(const F3DSApp *app, F3DSView *v)
{
	memset(v, 0, sizeof(*v));
	v->garageScene = in_garage(app);
	v->customModels = app->modelView;
	v->customRevision = app->modelRevision;
	v->carId = app->garage.selected;
	v->paint = app->garage.paint[v->carId];
	v->rim = app->garage.rim[v->carId];
	v->def = &app->garage.def[v->carId];
	v->state = &app->car;
	v->shadows = app->settings.shadows;
	v->shadowSoft = (uint8_t)app->settings.shadowSoft;
	v->postFx = (uint8_t)app->settings.postFx;
	v->speedBlurOn = app->settings.speedBlur > 0 && app->screen == F3DS_SCREEN_DRIVE;
	{
		/* From about 100 km/h, full at 250: the edges smear, the car in the middle stays sharp. */
		const float fast = clampf((fabsf(app->car.speed) - 28.0f) / 42.0f, 0.0f, 1.0f);
		v->speedBlur = v->speedBlurOn ? fast * settings_speed_scale(app->settings.speedBlur) *
			(1.0f - app->camera.cineBlend) : 0.0f;
		if (v->speedBlur > 1.0f)
			v->speedBlur = 1.0f;
	}
	v->bloom = app->screen == F3DS_SCREEN_DRIVE || app->screen == F3DS_SCREEN_PHOTO ? settings_speed_scale(app->settings.bloom) : 0.0f;
	v->carShine = settings_speed_scale(app->settings.carShine);
	v->roadDetail = settings_speed_scale(app->settings.roadDetail);
	v->depthBlur = app->screen == F3DS_SCREEN_DRIVE || app->screen == F3DS_SCREEN_PHOTO ?
		settings_speed_scale(app->settings.depthBlur) : 0.0f;
	v->colorGrade = settings_speed_scale(app->settings.colorGrade);
	v->edgeSmooth = (uint8_t)app->settings.edgeSmooth;
	v->treeNear = (float)app->settings.treeNear;
	v->treeMid = (float)app->settings.treeMid;
	v->hdTextures = (uint8_t)app->settings.hdTextures;
	v->grass = app->settings.grass;
	v->grassReach = (float)app->settings.floraReach;
	v->animals = app->settings.animals != 0;
	v->regionKind = -1;
	if (app->regions.count > 0) {
		const int here = region_at(&app->regions, app->car.pos.x, app->car.pos.z);
		if (here >= 0 && here < app->regions.count)
			v->regionKind = (int8_t)app->regions.region[here].kind;
	}
	v->textureBias = settings_texture_bias(&app->settings);
	v->cel = app->settings.style == F3DS_STYLE_CEL;
	v->outlines = v->cel && app->settings.outlines;
	v->antiAlias = (uint8_t)app->settings.antiAlias;
	v->lodNear = (float)app->settings.lodNear;
	v->lodMid = (float)app->settings.lodMid;
	v->viewDistance = (float)app->settings.viewDistance;
	v->hour = app->hour;
	v->fov = F3DS_FOV_BASE;
	v->hazeStart = settings_haze_start(&app->settings);
	v->hazeReach = settings_haze_reach(&app->settings);
	v->reflections = app->settings.reflections != 0;
	v->showDamage = app->settings.bodyDamage != 0;
	v->clouds = app->settings.clouds;
	v->lightLevel = app->settings.dynamicLight;
	v->atmosphere = app->settings.atmosphere;
	v->rain = app->weather.rain;
	v->cloud = app->weather.cloud;
	v->flash = in_garage(app) || app->settings.lightning == 0 ? 0.0f : app->lightning.flash;
	v->wet = app->weather.wet;
	v->fog = app->weather.fog;
	v->season = app->season;
	v->time = app->time;
	v->world = app->worldReady ? &app->world : NULL;
	if (app->race.active && app->screen == F3DS_SCREEN_DRIVE) {
		const F3DSRace *r = &app->race;
		v->raceShown = true;
		v->raceCountdown = r->state == RACE_COUNTDOWN ? (int)ceilf(r->countdown - 1.0f) :
			(r->state == RACE_RUNNING && r->time < 1.2f) ? 0 : -1;
		v->raceTime = r->state == RACE_FINISHED ? r->finishTime : r->time;
		v->racePlace = r->place;
		v->raceCars = r->racerCount + 1;
		if (r->state != RACE_FINISHED && r->cpNext < r->cpCount && r->route.count > 1) {
			const float d = r->cpDist[r->cpNext];
			float gx, gz, gyaw;
			route_at(&r->route, d, &gx, &gz, &gyaw);
			const F3DSRoutePoint *rp = &r->route.point[route_index_at(&r->route, d)];
			v->raceGate = true;
			v->raceGateFinish = r->cpNext == r->cpCount - 1;
			v->raceGatePos = fvec3(gx, rp->y + road_deck_lift(rp->type), gz);
			v->raceGateYaw = gyaw;
			v->raceGateHalf = road_half_width(rp->type) + 1.0f;
		}
	} else {
		v->raceCountdown = -1;
	}
	v->guideCount = 0;
	if (app->settings.guidance >= 1 && app->screen == F3DS_SCREEN_DRIVE && !v->garageScene) {
		const F3DSRoute *route = NULL;
		float progress = 0.0f;
		if (app->race.active && app->race.state != RACE_FINISHED && app->race.route.count > 2) {
			route = &app->race.route;
			progress = app->race.playerProgress;
		} else if (app->gpsReady && app->gps.active && app->gps.route.count > 2) {
			route = &app->gps.route;
			progress = app->gps.progress;
		}
		if (route) {
			v->guideCount = guideline_build(route->point, route->count, progress, 190.0f, true, v->guide, GUIDE_MAX);
			for (int i = 0; i < v->guideCount; ++i)
				v->guideClass[i] = (uint8_t)guideline_class(fabsf(app->car.speed), v->guide[i].speed);
		}
	}
	v->others = app->others;
	v->otherCount = app->screen == F3DS_SCREEN_DRIVE || app->screen == F3DS_SCREEN_PAUSE || app->screen == F3DS_SCREEN_PHOTO ? app->otherCount : 0;
	v->worldRevision = app->worldRevision;
	if (v->garageScene) {
		/* Inspection camera orbiting the car inside the garage. */
		v->pos = fvec3(0.0f, 0.0f, 0.0f);
		v->yaw = 0.0f;
		v->orient = quat_yaw(0.0f);
		v->groundY = v->pos.y;
		v->groundNormal = fvec3(0.0f, 1.0f, 0.0f);
		v->eye = fvec3(v->pos.x + sinf(app->inspectAngle) * 6.4f, 2.5f,
			v->pos.z + cosf(app->inspectAngle) * 6.4f);
		v->target = fvec3(v->pos.x, 0.6f, v->pos.z);
		v->up = fvec3(0.0f, 1.0f, 0.0f);
		return;
	}
	const float a = app->screen == F3DS_SCREEN_DRIVE ? core_loop_alpha(&app->loop) : 1.0f;
	v->pos = fvec3_add(app->prevPos, fvec3_scale(fvec3_sub(app->car.pos, app->prevPos), a));
	v->yaw = wrap_angle(app->prevYaw + wrap_angle(app->car.yaw - app->prevYaw) * a);
	v->cockpit = app->camera.mode == F3DS_CAM_COCKPIT && camera_close_view(&app->camera);
	v->closeView = camera_close_view(&app->camera);
	v->fov = camera_view_fov(&app->camera);
	{
		/* Only well above 150 km/h, and faint: a trace of motion at the edges. */
		const float fast = clampf((fabsf(app->car.speed) - 30.0f) / 40.0f, 0.0f, 1.0f);
		v->speedLines = app->screen == F3DS_SCREEN_DRIVE ? fast * 0.55f * settings_speed_scale(app->settings.speedLines) *
			(1.0f - app->camera.cineBlend) : 0.0f;
	}
	v->eye = app->camera.eye;
	v->target = app->camera.target;
	v->up = app->camera.up;
	if (app->screen == F3DS_SCREEN_PHOTO) {
		const F3DSPhoto *ph = &app->photo;
		F3DSSettings look = app->settings;
		look.haze = ph->haze;
		static const float rain[F3DS_PHOTO_WEATHER_COUNT] = { 0, 0, 0.8f, 0 }, cloud[F3DS_PHOTO_WEATHER_COUNT] = { 0, 0.1f, 0.9f, 0.5f },
			wet[F3DS_PHOTO_WEATHER_COUNT] = { 0, 0, 0.8f, 0 }, fog[F3DS_PHOTO_WEATHER_COUNT] = { 0, 0, 0.15f, 0.8f };
		v->eye = ph->eye;
		v->target = photo_target(ph);
		v->up = fvec3(0.0f, 1.0f, 0.0f);
		v->fov = ph->fov;
		v->cockpit = false;
		v->hour = ph->hour;
		v->hazeStart = settings_haze_start(&look);
		v->hazeReach = settings_haze_reach(&look);
		if (ph->weather != F3DS_PHOTO_WEATHER_NOW) {
			v->rain = rain[ph->weather];
			v->cloud = cloud[ph->weather];
			v->wet = wet[ph->weather];
			v->fog = fog[ph->weather];
		}
		v->state = &app->photoCar;
		v->bars = photo_frame_bars(ph->frame);
		if (ph->filter != F3DS_PHOTO_FILTER_NONE) {
			v->graded = true;
			photo_filter_light(ph->filter, v->gradeSun, v->gradeAmb);
		}
	}

	/* Blend the two last orientations along the shorter way. */
	const FQuat p = app->prevOrient, q = app->car.orient;
	const float sign = p.w * q.w + p.x * q.x + p.y * q.y + p.z * q.z < 0.0f ? -1.0f : 1.0f;
	const FQuat mix = { lerpf(p.w, q.w * sign, a), lerpf(p.x, q.x * sign, a),
		lerpf(p.y, q.y * sign, a), lerpf(p.z, q.z * sign, a) };
	v->orient = quat_normalize(mix);

	v->braking = (app->screen == F3DS_SCREEN_DRIVE && app->input.brake > 0.05f) ||
		(app->screen == F3DS_SCREEN_PHOTO && app->photo.brake);

	v->effects = &app->effects;
	/* Roads are drawn a little above the ground the wheels roll on: show the
	 * car, its shadow and the camera riding on that surface. */
	const float level = v->pos.y + BODY_HEIGHT;
	const float lift = world_deck_lift_at(&app->world, v->pos.x, v->pos.z, level);
	v->pos.y += lift;
	v->eye.y += lift;
	v->target.y += lift;
	v->groundY = world_height_at(&app->world, v->pos.x, v->pos.z, level) + lift;
	const float e = 1.0f;
	const float dx = world_height_at(&app->world, v->pos.x + e, v->pos.z, level) -
		world_height_at(&app->world, v->pos.x - e, v->pos.z, level);
	const float dz = world_height_at(&app->world, v->pos.x, v->pos.z + e, level) -
		world_height_at(&app->world, v->pos.x, v->pos.z - e, level);
	/* Sides and backs of ramps are steps, not slopes. */
	v->groundNormal = fvec3_normalize(fvec3(-clampf(dx / (2.0f * e), -0.5f, 0.5f), 1.0f,
		-clampf(dz / (2.0f * e), -0.5f, 0.5f)));
}

bool app_audio_paused(const F3DSApp *app)
{
	return app->screen == F3DS_SCREEN_PAUSE || app->screen == F3DS_SCREEN_TRAVEL || app->screen == F3DS_SCREEN_PHOTO ||
		over_drive(app);
}

void app_audio_params(F3DSApp *app, F3DSSynthParams *p)
{
	const F3DSVehicleDef *d = current_def(app);
	synth_params_from_car(p, d, &app->car);
	const float master = app->settings.masterVolume;
	p->engineVolume = app->settings.engineVolume * master;
	p->tyreVolume = app->settings.tyreVolume * master;
	p->windVolume = app->settings.windVolume * master;
	p->lite = !app->settings.audioQuality;
	const bool driving = app->screen == F3DS_SCREEN_DRIVE;
	/* The listener follows the camera, or stays inside or outside. */
	p->cockpit = driving && (app->settings.soundView == F3DS_SOUNDVIEW_AUTO ?
		app->camera.mode == F3DS_CAM_COCKPIT : app->settings.soundView == F3DS_SOUNDVIEW_COCKPIT);
	if (!driving) {
		p->speed = 0.0f;
		p->slip = 0.0f;
		p->impact = 0.0f;
	}
	/* Silence in the main menu, progression notice and quit prompt. */
	p->active = !app_audio_paused(app) && app->screen != F3DS_SCREEN_MAIN &&
		app->screen != F3DS_SCREEN_ISLAND &&
		app->screen != F3DS_SCREEN_PROGRESSION && app->screen != F3DS_SCREEN_CONFIRM_QUIT &&
		app->screen != F3DS_SCREEN_CAREER && app->screen != F3DS_SCREEN_CONFIRM_LEAVE &&
		!((app->screen == F3DS_SCREEN_SETTINGS || app->screen == F3DS_SCREEN_AIDS) &&
		  app->settingsReturn == F3DS_SCREEN_MAIN);
}

void app_audio_ambience(F3DSApp *app, const F3DSSynthParams *car, F3DSAmbienceParams *out)
{
	F3DSAmbienceParams *a = &app->around;
	if (in_garage(app)) {
		a->forest = a->city = a->sea = a->stream = 0.0f;
		a->reverb = F3DS_REVERB_GARAGE;
	} else if (app->worldReady && (app->aroundTicks++ % 8) == 0) {
		surroundings_sample(&app->world, app->car.pos.x, app->car.pos.z, app->car.yaw,
			app->car.pos.y + BODY_HEIGHT, a);
	}
	F3DSDaylight day;
	daylight_compute(app->hour, &day);
	a->active = car->active;
	a->night = in_garage(app) ? 0.0f : day.night;
	a->rain = in_garage(app) ? 0.0f : app->weather.rain;
	a->thunder = in_garage(app) || app->settings.lightning == 0 ? 0.0f : lightning_thunder(&app->lightning);
	a->speed = car->speed;
	const float range = fmaxf(car->maxRpm - car->idleRpm, 1.0f);
	a->engine = clampf(0.6f * car->load + 0.5f * (car->rpm - car->idleRpm) / range, 0.0f, 1.0f);
	a->cockpit = car->cockpit;
	a->volume = app->settings.ambienceVolume * app->settings.masterVolume;
	a->rainVolume = app->settings.windVolume * app->settings.masterVolume;
	*out = *a;
}
