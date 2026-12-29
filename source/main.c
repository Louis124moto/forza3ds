/* Forza3DS - 3DS entry point: hardware glue around the application. */
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "engine_audio.h"
#include "platform.h"
#include "renderer.h"
#include "screens.h"

#define DATA_DIR "sdmc:/3ds/forza3ds"
#define HUD_PERIOD (1.0f / 30.0f)

static F3DSApp s_app;
static uint16_t s_lower[CANVAS_PIXELS];
static bool s_resumed;

static void apt_hook(APT_HookType type, void *param)
{
	(void)param;
	if (type == APTHOOK_ONSUSPEND || type == APTHOOK_ONSLEEP) {
		/* Lid closed or HOME: stop the game and stay paused afterwards. */
		app_suspend(&s_app);
		engine_audio_pause(true);
	} else if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP) {
		s_resumed = true;
	}
}

static void present_lower(void)
{
	F3DSCanvas canvas = { s_lower, consoleGetDefault()->font.gfx, 0 };
	screens_draw(&canvas, &s_app);
	u16 width = 0, height = 0;
	u8 *fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &width, &height);
	memcpy(fb, s_lower, sizeof(s_lower));
	GSPGPU_FlushDataCache(fb, sizeof(s_lower));
	gfxScreenSwapBuffers(GFX_BOTTOM, false);
}

/* The generator reports its progress: show it on the lower screen. */
static void loading_progress(void *user, int percent, const char *step)
{
	(void)user;
	F3DSCanvas canvas = { s_lower, consoleGetDefault()->font.gfx, 0 };
	screens_draw_loading(&canvas, s_app.settings.worldSeed, s_app.settings.islandKm, percent, step);
	u16 width = 0, height = 0;
	u8 *fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, &width, &height);
	memcpy(fb, s_lower, sizeof(s_lower));
	GSPGPU_FlushDataCache(fb, sizeof(s_lower));
	gfxScreenSwapBuffers(GFX_BOTTOM, false);
}

/* The island is made on another core while the menus are up. */
#define LOADER_STACK (256 * 1024)
static Thread s_loader;
static volatile bool s_loaderDone, s_loaderOk;
static volatile int s_loaderPercent;

static void background_progress(void *user, int percent, const char *step)
{
	(void)user;
	(void)step;
	s_loaderPercent = percent;
}

static void loader_thread(void *arg)
{
	(void)arg;
	s_loaderOk = app_load_world(&s_app, background_progress, NULL);
	s_loaderDone = true;
}

static bool loader_start(bool isNew3DS)
{
	s_loaderDone = s_loaderOk = false;
	s_loaderPercent = 0;
	s_app.loadPercent = 0;
	s32 priority = 0x30;
	svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
	/* Core 3 is free on a New 3DS (2 builds the sectors); an Old 3DS shares the system core. */
	s_loader = threadCreate(loader_thread, NULL, LOADER_STACK, priority + 1, isNew3DS ? 3 : 1, false);
	if (!s_loader)
		s_app.loadPercent = -1;
	return s_loader != NULL;
}

static void loader_join(void)
{
	if (!s_loader)
		return;
	threadJoin(s_loader, U64_MAX);
	threadFree(s_loader);
	s_loader = NULL;
	s_app.loadPercent = -1;
}

/* Screens that work without the island: menus, garage, atelier, settings. */
static bool screen_without_island(int screen)
{
	switch (screen) {
	case F3DS_SCREEN_MAIN: case F3DS_SCREEN_CARS: case F3DS_SCREEN_WORKSHOP:
	case F3DS_SCREEN_WORKSHOP_PAGE: case F3DS_SCREEN_SETTINGS: case F3DS_SCREEN_AIDS:
	case F3DS_SCREEN_ISLAND: case F3DS_SCREEN_MODELS: case F3DS_SCREEN_WHEELS:
	case F3DS_SCREEN_ENGINES: case F3DS_SCREEN_CONFIRM_QUIT:
		return true;
	default:
		return false;
	}
}

static bool load_island(void)
{
	/* The sector builder must not read the island being replaced. */
	renderer_wait_idle();
	engine_audio_pause(true);
	aptSetSleepAllowed(false);
	const bool ok = app_load_world(&s_app, loading_progress, NULL);
	aptSetSleepAllowed(true);
	return ok;
}

/* Shows a message and waits for START; used when the game cannot run. */
static void fatal(const char *message)
{
	consoleInit(GFX_BOTTOM, NULL);
	printf("Forza3DS\n\n%s\n\nSTART : quitter\n", message);
	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}
}

#ifdef PROFILE
/* Developer build only (make PROFILE=1): one CSV line per second. */
static void profile_frame(float elapsed, float updateMs, float lowerMs)
{
	static FILE *log;
	static float time, worst, sumUpdate, sumLower;
	static int frames;
	if (!log) {
		log = fopen(DATA_DIR "/perf.csv", "w");
		if (!log)
			return;
		fputs("screen,car,fps,worst_ms,update_ms,lower_ms,gpu_cpu_ms,gpu_draw_ms,draws,"
			"vertices,cmdbuf,linear_free\n", log);
	}
	frames++;
	time += elapsed;
	worst = fmaxf(worst, elapsed);
	sumUpdate += updateMs;
	sumLower += lowerMs;
	if (time < 1.0f)
		return;
	F3DSRenderStats st;
	renderer_stats(&st);
	fprintf(log, "%d,%d,%.1f,%.1f,%.2f,%.2f,%.2f,%.2f,%d,%lu,%.2f,%lu\n", (int)s_app.screen,
		(int)s_app.garage.selected, frames / time, worst * 1000.0f, sumUpdate / frames,
		sumLower / frames, st.cpuMs, st.gpuMs, st.draws, (unsigned long)st.vertices,
		st.cmdBufUsage, (unsigned long)linearSpaceFree());
	fflush(log);
	time = worst = sumUpdate = sumLower = 0.0f;
	frames = 0;
}
#endif

static float ms_since(u64 start)
{
	return (float)(svcGetSystemTick() - start) / (float)(SYSCLOCK_ARM11 / 1000);
}

int main(void)
{
	gfxInitDefault();
	F3DSPlatformInfo platform;
	platform_init(&platform);
	app_init(&s_app, DATA_DIR);
	if (!renderer_init(platform.isNew3DS)) {
		fatal("Impossible d'initialiser le rendu 3D\n(mémoire insuffisante).");
		gfxExit();
		return 1;
	}
	s_app.treeAssets = renderer_trees_ready();
	gfxSetScreenFormat(GFX_BOTTOM, GSP_RGB565_OES);
	input_hw_init();
	if (!engine_audio_init())
		snprintf(s_app.message, sizeof(s_app.message), "Pas de son : dspfirm.cdc manquant");
	if (s_app.message[0])
		s_app.messageTime = 6.0f;

	aptHookCookie hook;
	aptHook(&hook, apt_hook, NULL);
	/* The menus come up at once; the island loads behind them (or here if no thread). */
	bool failed = false;
	const bool background = loader_start(platform.isNew3DS);
	if (!background)
		failed = !load_island();

	u64 previous = svcGetSystemTick();
	uint32_t drawnRevision = 0;
	float hudTimer = 0.0f;
	while (!failed && aptMainLoop()) {
		const u64 now = svcGetSystemTick();
		float elapsed = (float)(now - previous) / (float)SYSCLOCK_ARM11;
		previous = now;
		if (s_resumed) {
			/* Time spent suspended is not simulated. */
			s_resumed = false;
			elapsed = 0.0f;
			drawnRevision = 0;
		}

		F3DSRawInput raw;
		input_hw_read(&raw);
		app_update(&s_app, &raw, elapsed);
		if (s_app.quit)
			break;
		if (s_loader) {
			const int percent = s_loaderPercent;
			if (s_loaderDone) {
				loader_join();
				if (!s_loaderOk) {
					failed = true;
					break;
				}
				previous = svcGetSystemTick();
				drawnRevision = 0;
			} else if (!screen_without_island(s_app.screen) || s_app.loadPending) {
				/* The island is needed now: wait for it, showing how far it is. */
				while (!s_loaderDone && aptMainLoop()) {
					loading_progress(NULL, s_loaderPercent, "Île en préparation");
					svcSleepThread(100000000LL);
				}
				loader_join();
				if (!s_loaderOk) {
					failed = true;
					break;
				}
				previous = svcGetSystemTick();
				drawnRevision = 0;
			} else if (percent != s_app.loadPercent) {
				s_app.loadPercent = percent;
				s_app.uiRevision++;
			}
		}
		if (s_app.loadPending) {
			failed = !load_island();
			if (failed)
				break;
			if (!s_app.sizeReduced) {
				snprintf(s_app.message, sizeof(s_app.message), "Nouvelle île prête");
				s_app.messageTime = 4.0f;
			}
			/* The time spent loading is not simulated. */
			previous = svcGetSystemTick();
			drawnRevision = 0;
		}

		F3DSSynthParams sound;
		app_audio_params(&s_app, &sound);
		F3DSAmbienceParams around;
		app_audio_ambience(&s_app, &sound, &around);
		engine_audio_set(&sound, &around);
		int callWords[SPEECH_UTTERANCE_MAX], callCount;
		float callVolume;
		if (app_audio_voice(&s_app, callWords, &callCount, &callVolume))
			engine_audio_speak(callWords, callCount, callVolume);
		engine_audio_pause(app_audio_paused(&s_app));
		const float updateMs = ms_since(now);

		F3DSView view;
		app_view(&s_app, &view);
		renderer_render(&view, s_app.settings.fpsLimit);
		char photoPath[160];
		if (app_photo_request(&s_app, photoPath, sizeof(photoPath)))
			app_photo_done(&s_app, renderer_capture(photoPath));

		/* Menus redraw on change, the instruments about 30 times a second. */
		const u64 lowerStart = svcGetSystemTick();
		hudTimer += elapsed;
		const bool live = s_app.screen == F3DS_SCREEN_DRIVE;
		if (drawnRevision != s_app.uiRevision || (live && hudTimer >= HUD_PERIOD * 0.9f)) {
			drawnRevision = s_app.uiRevision;
			hudTimer = 0.0f;
			present_lower();
		}
#ifdef PROFILE
		profile_frame(elapsed, updateMs, ms_since(lowerStart));
#else
		(void)updateMs;
		(void)lowerStart;
#endif
	}

	if (failed) {
		engine_audio_pause(true);
		fatal("Impossible de créer l'île\n(mémoire insuffisante).");
	}
	if (s_loader) {
		/* Let the island finish: it is writing into the application. */
		while (!s_loaderDone)
			svcSleepThread(10000000LL);
		loader_join();
	}
	app_shutdown(&s_app);
	aptUnhook(&hook);
	engine_audio_exit();
	renderer_exit();
	app_free(&s_app);
	gfxExit();
	return failed ? 1 : 0;
}
