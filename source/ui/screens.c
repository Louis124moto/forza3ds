#include "engines.h"
#include "screens.h"
#include "fuel.h"
#include "cluster.h"
#include "aero.h"
#include "damage.h"
#include <stdio.h>
#include <string.h>

#define C_BG      RGB565C(11, 17, 25)
#define C_HEADER  RGB565C(17, 27, 38)
#define C_CYAN    RGB565C(0, 214, 232)
#define C_ACCENT  RGB565C(222, 84, 50)
#define C_TEXT    RGB565C(232, 238, 242)
#define C_DIM     RGB565C(130, 150, 164)
#define C_ROW     RGB565C(18, 30, 42)
#define C_SELECT  RGB565C(0, 82, 106)
#define C_LINE    RGB565C(44, 64, 78)
#define C_GREEN   RGB565C(60, 210, 110)
#define C_YELLOW  RGB565C(245, 196, 60)
#define C_BLACK   RGB565C(0, 0, 0)
#define C_SITE    RGB565C(255, 255, 255)

#define ROW_H 15
#define LIST_TOP 38
#define LIST_ROWS 10
#define CAR_ROWS 5

static void frame(F3DSCanvas *c, const char *title, const char *help)
{
	canvas_fill(c, 0, 0, CANVAS_W, CANVAS_H, C_BG);
	canvas_fill(c, 0, 0, CANVAS_W, 32, C_HEADER);
	canvas_fill(c, 0, 0, CANVAS_W, 3, C_CYAN);
	canvas_text(c, 10, 8, 1, C_CYAN, "FORZA3DS");
	canvas_text(c, 10, 20, 1, C_TEXT, title);
	for (int i = 0; i < 28; ++i) {
		canvas_fill(c, 280 + i, 5 + i / 2, 2, 2, C_CYAN);
		canvas_fill(c, 291 + i, 5 + i / 2, 2, 2, C_ACCENT);
	}
	canvas_fill(c, 0, 222, CANVAS_W, 18, C_HEADER);
	canvas_fill(c, 0, 221, CANVAS_W, 1, C_CYAN);
	canvas_text(c, 8, 227, 1, C_DIM, help);
}

typedef void (*RowText)(const void *ctx, int row, char *out, int size);

/* Scrolling list keeping the selection visible. */
static void list(F3DSCanvas *c, int count, int selected, int visible, RowText text, const void *ctx)
{
	int first = selected - visible / 2;
	if (first > count - visible) first = count - visible;
	if (first < 0) first = 0;
	for (int i = 0; i < visible && first + i < count; ++i) {
		const int row = first + i;
		const int y = LIST_TOP + i * ROW_H;
		const bool sel = row == selected;
		canvas_fill(c, 10, y, 300, ROW_H - 1, sel ? C_SELECT : C_ROW);
		if (sel) canvas_fill(c, 10, y, 3, ROW_H - 1, C_CYAN);
		char buf[64];
		text(ctx, row, buf, sizeof(buf));
		canvas_text(c, 18, y + 3, 1, sel ? C_TEXT : C_DIM, buf);
	}
	if (first > 0) canvas_text(c, 300, LIST_TOP + 3, 1, C_CYAN, "^");
	if (first + visible < count) canvas_text(c, 300, LIST_TOP + (visible - 1) * ROW_H + 3, 1, C_CYAN, "v");
}

static void names_row(const void *ctx, int row, char *out, int size)
{
	snprintf(out, size, "%s", ((const char *const *)ctx)[row]);
}

static void draw_main(F3DSCanvas *c, const F3DSApp *app)
{
	static const char *items[MAIN_COUNT] = {
		"Mode Libre", "Course : d'un point à un autre", "Île : carte et graine", "Mode Progression",
		"Réglages", "Quitter" };
	frame(c, "Menu principal", "Croix : choisir   A : valider");
	list(c, MAIN_COUNT, app->selected, MAIN_COUNT, names_row, items);
	canvas_text(c, 18, 128, 1, C_TEXT, "Mode Libre : toutes les voitures,");
	canvas_text(c, 18, 140, 1, C_TEXT, "atelier complet, sans économie.");
	canvas_text(c, 18, 160, 1, C_DIM, "SELECT : carte de l'île");
	if (app->loadPercent >= 0 && app->loadPercent < 100) {
		char buf[48];
		snprintf(buf, sizeof(buf), "Île en préparation : %d %%", app->loadPercent);
		canvas_text(c, 18, 180, 1, C_CYAN, buf);
	}
}

static void car_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	int rows[F3DS_CAR_COUNT];
	const int n = app_car_rows(app, rows);
	if (row < n)
		snprintf(out, size, "%2d/%d  %s", row + 1, n, catalog_info(rows[row])->name);
	else
		snprintf(out, size, "Retour");
}

static void money_line(F3DSCanvas *c, const F3DSApp *app, int y)
{
	char buf[32];
	snprintf(buf, sizeof(buf), "%d ¥", (int)app->career.d.money);
	canvas_text(c, 310 - canvas_text_width(buf, 1), y, 1, C_YELLOW, buf);
}

static void draw_cars(F3DSCanvas *c, const F3DSApp *app)
{
	int rows[F3DS_CAR_COUNT];
	const int n = app_car_rows(app, rows);
	frame(c, app->career.active ? "Progression - garage" : "Mode Libre - choix de la voiture",
		"A:atelier  B:retour  < >:page  R:moteur");
	list(c, n + 1, app->selected, CAR_ROWS, car_row, app);
	if (app->career.active)
		money_line(c, app, 12);
	const int car = app->garage.selected;
	const F3DSVehicleDef *d = &app->garage.def[car];
	char buf[64];
	canvas_text(c, 18, 124, 1, C_CYAN, catalog_info(car)->summary);
	snprintf(buf, sizeof(buf), "Puissance %.0f kW   Masse %.0f kg", vehicle_peak_power_kw(d), d->mass);
	canvas_text(c, 18, 142, 1, C_TEXT, buf);
	const char *drive = d->frontTorqueShare <= 0.001f ? "propulsion" :
		d->frontTorqueShare >= 0.999f ? "traction" : "4x4";
	if (engine_is_electric(d->engineType))
		snprintf(buf, sizeof(buf), "%s, %s", drive, engine_name(d->engineType));
	else
		snprintf(buf, sizeof(buf), "%s, %s, %.1f L", drive, engine_name(d->engineType), d->displacementLitres);
	canvas_text(c, 18, 156, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Pneus %s%s", tire_name(d->tireType),
		d->inductionType != F3DS_INDUCTION_NONE ? ", suralimenté" : "");
	canvas_text(c, 18, 170, 1, C_TEXT, buf);
}

static void model_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	const F3DSCustomSlot *slot = &app->custom.slot[app->garage.selected];
	if (row == 0) {
		snprintf(out, size, "%sCarrosserie d'origine", slot->active ? "  " : "* ");
	} else if (row <= app->modelCount) {
		const F3DSCustomEntry *e = &app->modelList[row - 1];
		const bool cur = slot->active && !strcmp(slot->dir, e->dir);
		snprintf(out, size, "%s%.30s", cur ? "* " : "  ", e->name);
	} else if (slot->active && row == app->modelCount + 1) {
		snprintf(out, size, "  Placer les roues...");
	} else {
		snprintf(out, size, "  Valider");
	}
}

static void draw_models(F3DSCanvas *c, const F3DSApp *app)
{
	const int car = app->garage.selected;
	char title[64], buf[64];
	snprintf(title, sizeof(title), "Carrosserie 3D - %s", catalog_info(car)->name);
	frame(c, title, "A:valider  B:annuler  voir en haut");
	int rows = 1 + app->modelCount + (app->custom.slot[car].active ? 1 : 0) + 1;
	list(c, rows, app->selected, rows < 8 ? rows : 8, model_row, app);
	int y = LIST_TOP + (rows < 8 ? rows : 8) * ROW_H + 8;
	if (app->modelError[0]) {
		canvas_text(c, 18, y, 1, C_YELLOW, app->modelError);
		return;
	}
	if (app->modelCount == 0) {
		canvas_text(c, 18, y, 1, C_YELLOW, "Aucun paquet trouvé. Copier un dos-");
		canvas_text(c, 18, y + 12, 1, C_TEXT, "sier avec model.obj dans :");
		canvas_text(c, 18, y + 24, 1, C_CYAN, "3ds/forza3ds/models/cars/");
		return;
	}
	if (app->custom.slot[car].active) {
		const F3DSObjModel *m = &app->models[car];
		snprintf(buf, sizeof(buf), "%u triangles, %.1f x %.1f x %.1f m", (unsigned)m->tris,
			m->hi[0] - m->lo[0], m->hi[1] - m->lo[1], m->hi[2] - m->lo[2]);
		canvas_text(c, 18, y, 1, C_TEXT, buf);
		snprintf(buf, sizeof(buf), "Triangles de roues ignorés : %u", (unsigned)m->dropped);
		canvas_text(c, 18, y + 12, 1, C_DIM, buf);
		canvas_text(c, 18, y + 24, 1, C_DIM, "La mécanique de la voiture reste.");
	} else {
		canvas_text(c, 18, y, 1, C_DIM, "Carrosserie d'origine du jeu.");
	}
}

static void wheel_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	const F3DSWheelTune *t = &app->custom.slot[app->garage.selected].tune;
	switch (row) {
	case 0: snprintf(out, size, "Avant : écart      %.2f m", t->x[0]); break;
	case 1: snprintf(out, size, "Avant : position   %+.2f m", t->z[0]); break;
	case 2: snprintf(out, size, "Arrière : écart    %.2f m", t->x[1]); break;
	case 3: snprintf(out, size, "Arrière : position %+.2f m", t->z[1]); break;
	case 4: snprintf(out, size, "Rayon des roues    %.2f m", t->radius); break;
	case 5: snprintf(out, size, "Largeur des roues  %.2f m", t->halfWidth * 2.0f); break;
	case 6: snprintf(out, size, "Valeurs de départ"); break;
	default: snprintf(out, size, "Terminé"); break;
	}
}

static void draw_wheels(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Placer les roues", "< > : régler  A : valider  B : annuler");
	list(c, 8, app->selected, 8, wheel_row, app);
	canvas_text(c, 18, LIST_TOP + 8 * ROW_H + 8, 1, C_DIM, "Écart : centre de la roue au milieu.");
	canvas_text(c, 18, LIST_TOP + 8 * ROW_H + 20, 1, C_DIM, "Position : devant +, derrière -.");
}

static void home_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (row < F3DS_PAGE_COUNT) {
		snprintf(out, size, "%s", workshop_page_name((F3DSWorkshopPage)row));
		return;
	}
	switch (row) {
	case HOME_SWAP: snprintf(out, size, "Changer de moteur"); break;
	case HOME_DYNO: snprintf(out, size, "Banc de puissance"); break;
	case HOME_DRIVE: snprintf(out, size, "ESSAYER EN CONDUITE"); break;
	case HOME_SAVE: snprintf(out, size, "Sauvegarder le garage%s", app->garageDirty ? " *" : ""); break;
	case HOME_RESTORE: snprintf(out, size, "Restaurer le réglage d'origine"); break;
	case HOME_MODEL: snprintf(out, size, "Carrosserie 3D (OBJ)%s",
		app->custom.slot[app->garage.selected].active ? " *" : ""); break;
	default: snprintf(out, size, "Changer de voiture"); break;
	}
}

static void draw_workshop(F3DSCanvas *c, const F3DSApp *app)
{
	char title[64];
	snprintf(title, sizeof(title), "Atelier - %s", catalog_info(app->garage.selected)->name);
	frame(c, title, "A : ouvrir  B : voitures  R : moteur");
	list(c, HOME_COUNT, app->selected, LIST_ROWS, home_row, app);
	if (app->career.active)
		money_line(c, app, 12);
	const F3DSVehicleDef *d = &app->garage.def[app->garage.selected];
	char buf[64];
	snprintf(buf, sizeof(buf), "%.0f kW  %.0f tr/min  %s", vehicle_peak_power_kw(d), d->maxRpm,
		tire_name(d->tireType));
	canvas_text(c, 18, 206, 1, C_TEXT, buf);
}

static void page_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (row < workshop_item_count(app->page))
		workshop_item_text(&app->garage, app->page, row, out, size);
	else
		snprintf(out, size, "Retour");
}

static void draw_workshop_page(F3DSCanvas *c, const F3DSApp *app)
{
	char title[64];
	snprintf(title, sizeof(title), "Atelier - %s", workshop_page_name(app->page));
	frame(c, title, "Gauche/Droite : régler  B : retour");
	list(c, workshop_item_count(app->page) + 1, app->selected, LIST_ROWS, page_row, app);
	if (app->career.active)
		money_line(c, app, 12);
	const F3DSVehicleDef *d = &app->garage.def[app->garage.selected];
	char buf[64];
	snprintf(buf, sizeof(buf), "Puissance max : %.0f kW", vehicle_peak_power_kw(d));
	canvas_text(c, 18, 196, 1, C_CYAN, buf);
	canvas_text(c, 18, 209, 1, C_DIM, "R : faire monter en régime");
}

static void pause_row(const void *ctx, int row, char *out, int size)
{
	static const char *items[PAUSE_COUNT] = {
		"Reprendre", "Replacer sur la route", "Voyage rapide", "Carte", "Mode photo", "Réglages",
		"Aides à la conduite", "Retour à l'atelier",
		"Changer de voiture", "Menu principal", "Appeler la dépanneuse"
	};
	const F3DSApp *app = ctx;
	int rows[PAUSE_COUNT];
	const int action = app_pause_rows(app, rows) > row ? rows[row] : PAUSE_RESUME;
	if (action == PAUSE_TRAVEL && app->race.active)
		snprintf(out, size, "Abandonner la course");
	else if (action == PAUSE_MAIN && app->career.active)
		snprintf(out, size, "Quitter la progression%s", app->careerDirty ? " *" : "");
	else
		snprintf(out, size, "%s", items[action]);
}

static void draw_pause(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Pause", "A : valider   B/START : reprendre");
	list(c, app_pause_count(app), app->selected, LIST_ROWS, pause_row, app);
	if (app->career.active)
		money_line(c, app, 12);
	else if (app->garageDirty)
		canvas_text(c, 18, 190, 1, C_YELLOW, "Garage modifié non sauvegardé");
}

static void photo_row(const void *ctx, int row, char *out, int size)
{
	photo_row_text(&((const F3DSApp *)ctx)->photo, row, out, size);
}

static void draw_photo(F3DSCanvas *c, const F3DSApp *app)
{
	if (!app->photoPanel) {
		frame(c, "Mode photo", "A : photo   START : panneau");
		canvas_text(c, 18, 60, 1, C_DIM, "Pad : avancer  C-stick : regarder");
		canvas_text(c, 18, 74, 1, C_DIM, "Y + pad : regarder  X + pad : monter");
		canvas_text(c, 18, 88, 1, C_DIM, "L / R : zoom   B : retour");
		return;
	}
	frame(c, "Mode photo", "A valider  START masquer  B retour");
	list(c, F3DS_PHOTO_ROW_COUNT, app->selected, 10, photo_row, app);
	canvas_text(c, 18, 194, 1, C_CYAN, photo_row_help(app->selected));
	canvas_text(c, 18, 208, 1, C_DIM, "Y/X + pad : tourner / monter");
}

static void settings_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (app->settingsPage < 0) {
		if (row < F3DS_SPAGE_COUNT)
			snprintf(out, size, "%s", settings_page_name(row));
		else
			snprintf(out, size, "Retour");
		return;
	}
	const int item = settings_page_item(app->settingsPage, row);
	if (item >= 0)
		settings_item_text(&app->settings, item, out, size);
	else
		snprintf(out, size, "Retour");
}

static void draw_settings(F3DSCanvas *c, const F3DSApp *app)
{
	const int page = app->settingsPage;
	char title[40];
	snprintf(title, sizeof(title), "%s", page < 0 ? "Réglages" : settings_page_name(page));
	frame(c, title, app->rebindAction >= 0 ? "Appuie sur une touche  START : annuler"
		: page < 0 ? "A : ouvrir  B : retour" : "Gauche/Droite : régler  B : pages");
	list(c, (page < 0 ? F3DS_SPAGE_COUNT : settings_page_size(page)) + 1, app->selected, 10, settings_row, app);
	if (app->rebindAction >= 0) {
		/* Covers whole list rows. */
		const int y = LIST_TOP + 3 * ROW_H;
		canvas_fill(c, 10, y, 300, 4 * ROW_H, C_HEADER);
		canvas_fill(c, 10, y, 300, 2, C_ACCENT);
		canvas_text(c, 32, y + 14, 1, C_TEXT, input_action_name((F3DSAction)app->rebindAction));
		canvas_text(c, 32, y + 36, 1, C_DIM, "A B X Y L R ZL ZR");
	} else {
		const char *help = "";
		if (page < 0 && app->selected < F3DS_SPAGE_COUNT)
			help = settings_page_help(app->selected);
		else if (page >= 0)
			help = settings_item_help(settings_page_item(page, app->selected));
		canvas_text(c, 18, 194, 1, C_CYAN, help);
		canvas_text(c, 18, 208, 1, C_DIM, "Sauvegarde automatique à la sortie");
	}
}

static void aids_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (row < F3DS_AID_COUNT)
		settings_aid_text(&app->settings, row, out, size);
	else
		snprintf(out, size, "Retour");
}

static void draw_aids(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Aides à la conduite", "A/Gauche/Droite : changer  B : retour");
	list(c, F3DS_AID_COUNT + 1, app->selected, F3DS_AID_COUNT + 1, aids_row, app);
	canvas_text(c, 18, 116, 1, C_CYAN, settings_aid_help(app->selected));
	canvas_text(c, 18, 140, 1, C_DIM, "Chaque aide agit seule. Désactivée,");
	canvas_text(c, 18, 153, 1, C_DIM, "elle n'intervient jamais.");
	canvas_text(c, 18, 172, 1, C_DIM, "La direction n'est jamais corrigée :");
	canvas_text(c, 18, 185, 1, C_DIM, "contre-braquer est ton travail.");
}

/* Draws the part of a square map picture centred on picture pixel (u, v),
 * "zoom" screen pixels per picture pixel, clipped to a rectangle. */
static void blit_map(F3DSCanvas *c, const uint16_t *px, int size, float u, float v, int zoom,
	int x, int y, int w, int h)
{
	const int u0 = (int)floorf(u) - w / (2 * zoom), v0 = (int)floorf(v) - h / (2 * zoom);
	const uint16_t sea = RGB565C(28, 82, 140);
	for (int j = 0; j < h; ++j)
		for (int i = 0; i < w; ++i) {
			const int su = u0 + i / zoom, sv = v0 + j / zoom;
			const int dx = x + i, dy = y + j;
			if (dx < 0 || dy < 0 || dx >= CANVAS_W || dy >= CANVAS_H)
				continue;
			c->px[canvas_index(dx, dy)] =
				su >= 0 && sv >= 0 && su < size && sv < size ? px[sv * size + su] : sea;
		}
}

/* The car as an arrow: north (+Z) up and +X to the left. */
static void car_marker(F3DSCanvas *c, float x, float y, float yaw, float length)
{
	const FVec3 f = yaw_forward(yaw);
	const float tx = x - f.x * length, ty = y - f.z * length;
	canvas_line(c, x, y, tx, ty, 4, C_BLACK);
	canvas_disc(c, x, y, length * 0.45f, C_BLACK);
	canvas_disc(c, x, y, length * 0.45f - 1.5f, C_ACCENT);
	canvas_line(c, x, y, tx, ty, 2, C_CYAN);
}

#define MAP_X 8
#define MAP_Y 35

/* The whole island with its places, ramps and the car. */
/* A garage: a white square. */
static void garage_mark(F3DSCanvas *c, float x, float y, bool current)
{
	canvas_fill(c, (int)x - 4, (int)y - 4, 9, 9, C_BLACK);
	canvas_fill(c, (int)x - 3, (int)y - 3, 7, 7, current ? C_GREEN : C_TEXT);
}

/* A petrol station: a red square. */
static void station_mark(F3DSCanvas *c, float x, float y)
{
	canvas_fill(c, (int)x - 3, (int)y - 3, 7, 7, C_BLACK);
	canvas_fill(c, (int)x - 2, (int)y - 2, 5, 5, C_ACCENT);
}

/* A "?" : somewhere around here lies an abandoned car. */
static void wreck_mark(F3DSCanvas *c, float x, float y)
{
	canvas_disc(c, x, y, 5.0f, C_BLACK);
	canvas_text(c, (int)x - 2, (int)y - 3, 1, C_YELLOW, "?");
}

static void draw_overview(F3DSCanvas *c, const F3DSApp *app, int highlight)
{
	if (!app->worldReady)
		return;
	const float scale = MAP_OVERVIEW / app->world.size;
	const float half = app->world.half;
	blit_map(c, app->map.overview, MAP_OVERVIEW, MAP_OVERVIEW * 0.5f, MAP_OVERVIEW * 0.5f, 1,
		MAP_X, MAP_Y, MAP_OVERVIEW, MAP_OVERVIEW);
	for (int i = 0; i < app->world.rampCount; ++i) {
		const int x = MAP_X + (int)((half - app->world.ramps[i].x) * scale);
		const int y = MAP_Y + (int)((half - app->world.ramps[i].z) * scale);
		canvas_fill(c, x - 1, y - 1, 3, 3, C_ACCENT);
	}
	for (int i = 0; i < app->regions.count; ++i) {
		static const uint16_t tint[REGION_KINDS] = { C_TEXT, C_CYAN, C_GREEN, C_GREEN, C_YELLOW };
		const F3DSRegion *g = &app->regions.region[i];
		const char letter[2] = { "ACPFM"[g->kind], 0 };
		canvas_text(c, MAP_X + (int)((half - g->x) * scale) - 3, MAP_Y + (int)((half - g->z) * scale) - 4, 1,
			tint[g->kind], letter);
	}
	for (int i = 0; i < app->world.siteCount; ++i) {
		const float x = MAP_X + (half - app->world.sites[i].x) * scale;
		const float y = MAP_Y + (half - app->world.sites[i].z) * scale;
		canvas_disc(c, x, y, i == highlight ? 6.0f : 2.5f, C_BLACK);
		canvas_disc(c, x, y, i == highlight ? 4.5f : 1.5f, i == highlight ? C_YELLOW : C_SITE);
	}
	for (int i = 0; i < app->world.garageCount; ++i) {
		if (!app->career.active || !(app->career.garageKnown[i >> 5] & (1u << (i & 31))))
			continue;
		garage_mark(c, MAP_X + (half - app->world.garage[i].doorX) * scale,
			MAP_Y + (half - app->world.garage[i].doorZ) * scale, app->garageAt == i);
	}
	for (int i = 0; i < app->world.stationCount; ++i)
		station_mark(c, MAP_X + (half - app->world.station[i].doorX) * scale,
			MAP_Y + (half - app->world.station[i].doorZ) * scale);
	for (int i = 0; i < app->wreckMarkCount; ++i)
		wreck_mark(c, MAP_X + (half - app->wreckMark[i][0]) * scale, MAP_Y + (half - app->wreckMark[i][1]) * scale);
	if (app->gps.active && app->gps.route.count > 1) {
		const F3DSRoute *r = &app->gps.route;
		float px = 0.0f, py = 0.0f;
		for (int i = 0; i < r->count; i += 6) {
			const int k = i + 6 >= r->count ? r->count - 1 : i;
			const float x = MAP_X + (half - r->point[k].x) * scale, y = MAP_Y + (half - r->point[k].z) * scale;
			if (i > 0)
				canvas_line(c, px, py, x, y, 2, C_CYAN);
			px = x;
			py = y;
		}
		const float dx = MAP_X + (half - app->gps.destX) * scale, dy = MAP_Y + (half - app->gps.destZ) * scale;
		canvas_disc(c, dx, dy, 5.5f, C_BLACK);
		canvas_disc(c, dx, dy, 3.5f, C_YELLOW);
	}
	car_marker(c, MAP_X + (half - app->car.pos.x) * scale,
		MAP_Y + (half - app->car.pos.z) * scale, app->car.yaw, 10.0f);
	if (app->mapVisible && app->screen != F3DS_SCREEN_DRIVE && highlight < 0) {
		const int cx = MAP_X + (int)((half - app->mapCursorX) * scale), cy = MAP_Y + (int)((half - app->mapCursorZ) * scale);
		canvas_fill(c, cx - 7, cy - 1, 15, 3, C_BLACK);
		canvas_fill(c, cx - 1, cy - 7, 3, 15, C_BLACK);
		canvas_fill(c, cx - 6, cy, 13, 1, C_TEXT);
		canvas_fill(c, cx, cy - 6, 1, 13, C_TEXT);
	}
}

static void draw_map(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Carte de l'île",
		app->screen == F3DS_SCREEN_DRIVE ? "SELECT : fermer la carte" : "+:viser A:route B:fermer");
	draw_overview(c, app, -1);
	char buf[48];
	canvas_text(c, 200, 40, 1, C_TEXT, "N en haut");
	snprintf(buf, sizeof(buf), "Graine %d", (int)app->settings.worldSeed);
	canvas_text(c, 200, 56, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "%d lieux", app->world.siteCount);
	canvas_text(c, 200, 72, 1, C_DIM, buf);
	snprintf(buf, sizeof(buf), "%.0f km", app->world.roadLength / 1000.0f);
	canvas_text(c, 200, 84, 1, C_DIM, buf);
	canvas_text(c, 200, 96, 1, C_DIM, "de routes");
	canvas_fill(c, 200, 120, 5, 5, C_ACCENT);
	canvas_text(c, 210, 119, 1, C_DIM, "Rampe");
	canvas_fill(c, 200, 134, 5, 5, C_SITE);
	canvas_text(c, 210, 133, 1, C_DIM, "Lieu");
	canvas_fill(c, 200, 148, 5, 5, C_YELLOW);
	canvas_text(c, 210, 147, 1, C_DIM, "Route");
	canvas_text(c, 210, 157, 1, C_DIM, "principale");
	if (app->career.active) {
		canvas_text(c, 200, 168, 1, C_YELLOW, "?");
		canvas_text(c, 210, 168, 1, C_DIM, "Épave");
		canvas_fill(c, 200, 180, 5, 5, C_TEXT);
		canvas_text(c, 210, 180, 1, C_DIM, "Garage");
	}
	if (app->worldReady) {
		canvas_text(c, 200, 194, 1, C_TEXT, "Ici :");
		canvas_text(c, 200, 206, 1, C_GREEN,
			world_biome_name(world_biome(&app->world, app->car.pos.x, app->car.pos.z)));
		const int rg = region_at(&app->regions, app->car.pos.x, app->car.pos.z);
		if (rg >= 0) {
			char line[16];
			canvas_text(c, 200, 218, 1, C_CYAN, region_kind_name(app->regions.region[rg].kind));
			const char *of = strstr(app->regions.region[rg].name, " de ");
			snprintf(line, sizeof(line), "%.15s", of ? of + 1 : "");
			canvas_text(c, 200, 229, 1, C_DIM, line);
		}
		if (app->mapVisible && app->screen != F3DS_SCREEN_DRIVE && app->career.active) {
			const float radius = fmaxf(90.0f, app->world.size / (float)MAP_OVERVIEW * 7.0f);
			int found = -1;
			float best = radius;
			for (int i = 0; i < app->world.garageCount; ++i) {
				if (!(app->career.garageKnown[i >> 5] & (1u << (i & 31)))) continue;
				const float d = hypotf(app->world.garage[i].doorX - app->mapCursorX,
					app->world.garage[i].doorZ - app->mapCursorZ);
				if (d <= best) { best = d; found = i; }
			}
			if (found >= 0) {
				const F3DSGarageSpot *g = &app->world.garage[found];
				canvas_text(c, 200, 194, 1, C_YELLOW, "GARAGE");
				canvas_text(c, 200, 206, 1, C_TEXT, app->world.sites[g->site].name);
				char info[32];
				snprintf(info, sizeof(info), "%.0f m - %s", best, app->garageAt == found ? "Ici" : "Découvert");
				canvas_text(c, 200, 218, 1, app->garageAt == found ? C_GREEN : C_DIM, info);
				canvas_text(c, 200, 229, 1, C_CYAN, "A : définir GPS");
			}
		}
	}
}

static void draw_travel(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Voyage rapide", "A:y aller  B:retour  < >:page");
	draw_overview(c, app, app->selected < app->world.siteCount ? app->selected : -1);
	const int count = app->world.siteCount + 1, visible = 11;
	int first = app->selected - visible / 2;
	if (first > count - visible) first = count - visible;
	if (first < 0) first = 0;
	for (int i = 0; i < visible && first + i < count; ++i) {
		const int row = first + i, y = LIST_TOP + i * 16;
		const bool sel = row == app->selected;
		/* Names longer than the column are cut. */
		char name[16];
		const char *full = row < app->world.siteCount ? app->world.sites[row].name : "Retour";
		int n = 0, glyphs = 0;
		while (full[n] && n < (int)sizeof(name) - 1) {
			if (((unsigned char)full[n] & 0xC0) != 0x80 && ++glyphs > 14)
				break;
			name[n] = full[n];
			++n;
		}
		while (n > 0 && full[n] && ((unsigned char)full[n] & 0xC0) == 0x80)
			--n;
		name[n] = '\0';
		canvas_fill(c, 196, y, 120, 15, sel ? C_SELECT : C_ROW);
		canvas_text(c, 200, y + 4, 1, sel ? C_TEXT : C_DIM, name);
	}
}

static void island_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	switch (row) {
	case ISLAND_SEED: snprintf(out, size, "Graine : < %d >", app->seedChoice); break;
	case ISLAND_SIZE: snprintf(out, size, "Taille : < %d km >", app->sizeChoice); break;
	case ISLAND_RANDOM: snprintf(out, size, "Graine au hasard"); break;
	case ISLAND_GENERATE: snprintf(out, size, "GÉNÉRER CETTE ÎLE"); break;
	default: snprintf(out, size, "Retour"); break;
	}
}

static void draw_island(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Île procédurale", "A:valider  B:retour  < >:changer");
	list(c, ISLAND_COUNT, app->selected, ISLAND_COUNT, island_row, app);
	if (!app->worldReady)
		return;
	/* Half size picture of the island in play. */
	for (int j = 0; j < MAP_OVERVIEW / 2; ++j)
		for (int i = 0; i < MAP_OVERVIEW / 2; ++i)
			c->px[canvas_index(214 + i, 120 + j)] = app->map.overview[2 * j * MAP_OVERVIEW + 2 * i];
	char buf[48];
	canvas_text(c, 18, 120, 1, C_CYAN, "Île actuelle");
	snprintf(buf, sizeof(buf), "Graine %d, %d km", (int)app->settings.worldSeed, app->world.km);
	canvas_text(c, 18, 134, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "%.0f km de routes", app->world.roadLength / 1000.0f);
	canvas_text(c, 18, 148, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "%d lieux, %d rampes", app->world.siteCount, app->world.rampCount);
	canvas_text(c, 18, 162, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Sommet : %.0f m", app->world.peakHeight);
	canvas_text(c, 18, 176, 1, C_TEXT, buf);
	canvas_text(c, 18, 202, 1, C_DIM, "Même graine, même île");
}

void screens_draw_loading(F3DSCanvas *c, int seed, int km, int percent, const char *step)
{
	frame(c, "Chargement de l'île",
		km > WORLD_KM_DEFAULT ? "Une grande île demande plus de temps" : "Patiente quelques secondes");
	char buf[48];
	snprintf(buf, sizeof(buf), "Graine %d, %d km", seed, km);
	canvas_text(c, 18, 70, 2, C_TEXT, buf);
	canvas_fill(c, 18, 118, 284, 16, C_ROW);
	canvas_fill(c, 20, 120, (int)(280.0f * clampf(percent / 100.0f, 0.0f, 1.0f)), 12, C_CYAN);
	snprintf(buf, sizeof(buf), "%d %%", percent);
	canvas_text(c, 160 - canvas_text_width(buf, 1) / 2, 142, 1, C_TEXT, buf);
	if (step)
		canvas_text(c, 18, 164, 1, C_DIM, step);
}

/* A lamp: lit while working; a driving aid switched off is barely visible. */
static void indicator(F3DSCanvas *c, int x, int y, const char *label, bool on, uint16_t color,
	bool fitted)
{
	canvas_fill(c, x, y, 34, 13, on ? color : fitted ? C_ROW : C_BG);
	canvas_text(c, x + (34 - canvas_text_width(label, 1)) / 2, y + 3, 1,
		on ? C_BG : fitted ? C_DIM : C_LINE, label);
}


static void format_time(char *out, int size, float t)
{
	if (!(t >= 0.0f) || t > 5999.0f) {
		snprintf(out, size, "--:--.-");
		return;
	}
	const int tenths = (int)(t * 10.0f);
	snprintf(out, size, "%02d:%02d.%d", tenths / 600, (tenths / 10) % 60, tenths % 10);
}

static void race_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	switch (row) {
	case RACEMENU_MODE:
		if (app->courses.count > 0 && app->courses.course[app->courseChoice].kind == COURSE_DRIFT)
			snprintf(out, size, "Mode : Score (seul)");
		else
			snprintf(out, size, "Mode : < %s >", race_mode_name(app->raceMode));
		break;
	case RACEMENU_KIND:
		snprintf(out, size, "Discipline : < %s >",
			app->courses.count > 0 ? course_kind_name(app->courses.course[app->courseChoice].kind) : "-");
		break;
	case RACEMENU_COURSE: {
		const int kind = app->courses.count > 0 ? app->courses.course[app->courseChoice].kind : 0;
		int at = 1;
		for (int i = 0; i < app->courseChoice; ++i)
			at += app->courses.course[i].kind == kind;
		snprintf(out, size, "Parcours : < %d / %d >", at, courses_of_kind(&app->courses, kind));
		break;
	}
	case RACEMENU_OPPONENTS:
		if (app->raceMode == RACE_MODE_TRIAL) snprintf(out, size, "Adversaires : aucun");
		else snprintf(out, size, "Adversaires : < %d >", (int)app->settings.raceOpponents);
		break;
	case RACEMENU_LEVEL:
		if (app->raceMode == RACE_MODE_TRIAL) snprintf(out, size, "Niveau de l'IA : -");
		else snprintf(out, size, "Niveau de l'IA : < %s >", race_level_name(app->settings.raceLevel));
		break;
	case RACEMENU_START: snprintf(out, size, "DÉPART"); break;
	default: snprintf(out, size, "Retour"); break;
	}
}

static void draw_race_menu(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Course", "A:valider  B:retour  < >:changer");
	list(c, RACEMENU_COUNT, app->selected, RACEMENU_COUNT, race_row, app);
	if (app->courses.count <= 0)
		return;
	const F3DSCourse *course = &app->courses.course[app->courseChoice];
	char buf[64];
	snprintf(buf, sizeof(buf), "%.34s", course->name);
	canvas_text(c, 18, 146, 1, C_YELLOW, buf);
	snprintf(buf, sizeof(buf), "De : %.28s", course->startName);
	canvas_text(c, 18, 158, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "A  : %.28s", course->endName);
	canvas_text(c, 18, 170, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "Route %.1f km, droit %.1f km", course->length / 1000.0f, course->straight / 1000.0f);
	canvas_text(c, 18, 184, 1, C_TEXT, buf);
	const F3DSRecord *best = records_find(&app->records, course->key);
	char t[16];
	if (course->kind == COURSE_DRIFT) {
		snprintf(buf, sizeof(buf), "Record : %s", best ? "" : "-");
		if (best)
			snprintf(buf, sizeof(buf), "Record : %d points", (int)drift_score_from_record(best->best));
	} else {
		format_time(t, sizeof(t), best ? best->best : -1.0f);
		snprintf(buf, sizeof(buf), "Record : %s%s", t, best ? "  (fantôme)" : "");
	}
	canvas_text(c, 18, 198, 1, C_YELLOW, buf);
	const int rg = region_at(&app->regions, course->startX, course->startZ);
	if (rg >= 0) {
		snprintf(buf, sizeof(buf), "Région : %.28s", app->regions.region[rg].name);
		canvas_text(c, 18, 226, 1, C_CYAN, buf);
	}
	canvas_text(c, 18, 212, 1, C_DIM,
		course->kind == COURSE_DRIFT ? "Angle x vitesse x enchaînement." :
		course->kind == COURSE_RALLY ? "Terre et gravier, peu d'adhérence." :
		course->kind == COURSE_MOUNTAIN ? "Une montée : le départ est en bas." : "Pas de trafic pendant une course.");
}

static void draw_race_reward(F3DSCanvas *c, const F3DSApp *app)
{
	char buf[48];
	snprintf(buf, sizeof(buf), "Gains : +%d ¥   Total : %d ¥", app->raceReward, (int)app->career.d.money);
	canvas_text(c, 18, 190, 1, C_YELLOW, buf);
}

static void draw_race_result(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSRace *r = &app->race;
	frame(c, "Résultats", "A : continuer");
	char buf[64], t[16];
	if (r->course.kind == COURSE_DRIFT) {
		snprintf(buf, sizeof(buf), "%d points", (int)r->driftScore);
		canvas_text(c, 18, 50, 2, C_TEXT, buf);
		format_time(t, sizeof(t), r->finishTime);
		snprintf(buf, sizeof(buf), "Temps : %s", t);
		canvas_text(c, 18, 80, 1, C_DIM, buf);
	} else if (r->mode == RACE_MODE_TRIAL) {
		format_time(t, sizeof(t), r->finishTime);
		snprintf(buf, sizeof(buf), "Temps : %s", t);
		canvas_text(c, 18, 50, 2, C_TEXT, buf);
	} else {
		snprintf(buf, sizeof(buf), "Vous finissez %d%s sur %d", r->place, race_place_suffix(r->place), r->racerCount + 1);
		canvas_text(c, 18, 44, 1, C_TEXT, buf);
		F3DSStanding st[RACE_AI_MAX + 1];
		const int n = race_standings(r, st);
		for (int i = 0; i < n; ++i) {
			format_time(t, sizeof(t), st[i].time);
			snprintf(buf, sizeof(buf), "%d. %-14.14s %s%s", i + 1, st[i].player ? "VOUS" : catalog_info(st[i].car)->name,
				t, st[i].finished ? "" : " ~");
			canvas_fill(c, 10, 60 + i * ROW_H, 300, ROW_H - 1, st[i].player ? C_SELECT : C_ROW);
			canvas_text(c, 18, 63 + i * ROW_H, 1, st[i].player ? C_TEXT : C_DIM, buf);
		}
		format_time(t, sizeof(t), r->finishTime);
		snprintf(buf, sizeof(buf), "Votre temps : %s", t);
		canvas_text(c, 18, 60 + n * ROW_H + 8, 1, C_TEXT, buf);
	}
	if (app->career.active)
		draw_race_reward(c, app);
	if (app->career.active && app->eventNote[0])
		canvas_text(c, 18, 204, 1, C_GREEN, app->eventNote);
	if (r->newRecord)
		canvas_text(c, 18, 178, 1, C_GREEN, "NOUVEAU RECORD PERSONNEL !");
	else if (r->bestBefore >= 0.0f) {
		if (r->course.kind == COURSE_DRIFT)
			snprintf(buf, sizeof(buf), "Record à battre : %d pts", (int)drift_score_from_record(r->bestBefore));
		else {
			format_time(t, sizeof(t), r->bestBefore);
			snprintf(buf, sizeof(buf), "Record à battre : %s", t);
		}
		canvas_text(c, 18, 178, 1, C_DIM, buf);
	}
}

/* Race information on the lower screen: place, time, checkpoints, countdown. */
static void draw_race_hud(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSRace *r = &app->race;
	char buf[40], t[16];
	if (r->state == RACE_COUNTDOWN) {
		const int n = (int)ceilf(r->countdown - 1.0f);
		if (n > 0) {
			snprintf(buf, sizeof(buf), "%d", n);
			canvas_text(c, 100 - canvas_text_width(buf, 8) / 2, 20, 8, C_YELLOW, buf);
		}
	} else if (r->state == RACE_RUNNING && r->time < 1.2f) {
		canvas_text(c, 100 - canvas_text_width("GO", 8) / 2, 20, 8, C_GREEN, "GO");
	}
	if (r->course.kind == COURSE_DRIFT) {
		snprintf(buf, sizeof(buf), "%d pts", (int)r->driftScore);
		canvas_text(c, 200, 134, 1, r->drifting ? C_GREEN : C_YELLOW, buf);
		if (r->driftCombo > 1.05f) {
			snprintf(buf, sizeof(buf), "x%.1f", r->driftCombo);
			canvas_text(c, 276, 134, 1, C_ACCENT, buf);
		}
	} else if (r->mode == RACE_MODE_RACE) {
		snprintf(buf, sizeof(buf), "Place %d/%d", r->place, r->racerCount + 1);
		canvas_text(c, 200, 134, 1, C_YELLOW, buf);
	} else {
		canvas_text(c, 200, 134, 1, C_YELLOW, "Chrono");
	}
	format_time(t, sizeof(t), r->state == RACE_FINISHED ? r->finishTime : r->time);
	snprintf(buf, sizeof(buf), "Temps %s", t);
	canvas_text(c, 200, 148, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Point %d/%d", r->cpNext < r->cpCount ? r->cpNext + 1 : r->cpCount, r->cpCount);
	canvas_text(c, 200, 162, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "Reste %.1f km", race_remaining(r) / 1000.0f);
	canvas_text(c, 200, 176, 1, C_TEXT, buf);
	if (r->splitShown > 0.0f) {
		format_time(t, sizeof(t), r->lastSplit);
		snprintf(buf, sizeof(buf), "Point : %s", t);
		canvas_text(c, 200, 186, 1, C_GREEN, buf);
	}
	if (r->bestBefore >= 0.0f) {
		if (r->course.kind == COURSE_DRIFT)
			snprintf(buf, sizeof(buf), "Rec %d pts", (int)drift_score_from_record(r->bestBefore));
		else {
			format_time(t, sizeof(t), r->bestBefore);
			snprintf(buf, sizeof(buf), "Record %s", t);
		}
		canvas_text(c, 200, 196, 1, C_DIM, buf);
	}
	if (r->playerAway > 2.0f)
		canvas_text(c, 200, 208, 1, C_ACCENT, "Hors parcours !");
}

/* Next turn as an arrow with its distance, and what is left of the trip. */
static void gps_hud(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSGps *g = &app->gps;
	const float x = 206.0f, y = 139.0f;
	if (g->lost) {
		canvas_text(c, 200, 134, 1, C_ACCENT, "Hors route");
		return;
	}
	if (g->turn == GPS_LEFT || g->turn == GPS_RIGHT) {
		const float s = g->turn == GPS_LEFT ? -1.0f : 1.0f;
		canvas_line(c, x - s * 5.0f, y, x + s * 5.0f, y, 2, C_CYAN);
		canvas_line(c, x + s * 5.0f, y, x + s * 1.0f, y - 4.0f, 2, C_CYAN);
		canvas_line(c, x + s * 5.0f, y, x + s * 1.0f, y + 4.0f, 2, C_CYAN);
	} else {
		canvas_line(c, x, y + 5.0f, x, y - 5.0f, 2, C_CYAN);
		canvas_line(c, x, y - 5.0f, x - 4.0f, y - 1.0f, 2, C_CYAN);
		canvas_line(c, x, y - 5.0f, x + 4.0f, y - 1.0f, 2, C_CYAN);
	}
	char buf[24];
	if (g->toTurn < 1000.0f)
		snprintf(buf, sizeof(buf), "%d m", (int)(g->toTurn / 10.0f) * 10);
	else
		snprintf(buf, sizeof(buf), "%.1fk", g->toTurn / 1000.0f);
	canvas_text(c, 218, 134, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "%.1fkm", g->remaining / 1000.0f);
	canvas_text(c, 268, 134, 1, C_YELLOW, buf);
	const int rg = region_at(&app->regions, g->destX, g->destZ);
	if (rg >= 0)
	{
		char kind[13];
		snprintf(kind, sizeof(kind), "%.12s", region_kind_name(app->regions.region[rg].kind));
		canvas_text(c, 218, 146, 1, C_DIM, kind);
	}
}

/* Colour of a tyre by how hard it slides or spins. */
static uint16_t slip_colour(float v)
{
	return v < 0.35f ? C_GREEN : v < 0.7f ? C_YELLOW : C_ACCENT;
}

/* Under the small map: the surface, each tyre, the g forces, boost, fuel, clock. */
static void side_panel(F3DSCanvas *c, const F3DSApp *app, const F3DSVehicleDef *d)
{
	const F3DSVehicleState *car = &app->car;
	char buf[32];
	canvas_text(c, 200, 146, 1, car->surface == F3DS_SURFACE_ASPHALT ? C_GREEN : C_YELLOW, surface_name(car->surface));
	if (car->wet > 0.05f) {
		snprintf(buf, sizeof(buf), "Hum%d%%", (int)(car->wet * 100.0f));
		canvas_text(c, 262, 146, 1, C_CYAN, buf);
	}
	/* The car from above: the bodywork, then a box per tyre. */
	const bool dented = car->dentCount > 0;
	canvas_fill(c, 208, 159, 24, 52, dented ? C_ACCENT : C_LINE);
	canvas_fill(c, 209, 160, 22, 50, C_ROW);
	canvas_fill(c, 213, 161, 14, 3, C_DIM);
	for (int i = 0; i < 4; ++i) {
		const int x = (i & 1) ? 233 : 200, y = i < 2 ? 163 : 193;
		const bool hurt = car->damage[i] > 0.05f;
		canvas_fill(c, x - 1, y - 1, 9, 16, hurt ? C_ACCENT : C_BG);
		canvas_fill(c, x, y, 7, 14, car->wheelContact[i] ? slip_colour(car->slipAmount[i]) : C_LINE);
	}
	snprintf(buf, sizeof(buf), "Lat %.1fg", fabsf(car->accelLat) / F3DS_GRAVITY);
	canvas_text(c, 244, 160, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Lon %+.1fg", car->accelLong / F3DS_GRAVITY);
	canvas_text(c, 244, 172, 1, C_TEXT, buf);
	if (d->inductionType != F3DS_INDUCTION_NONE) {
		const float full = fmaxf(d->turboBoostBar, 0.1f);
		canvas_fill(c, 244, 185, 72, 6, C_ROW);
		canvas_fill(c, 244, 185, (int)(72.0f * clampf(car->boost / full, 0.0f, 1.0f)), 6, C_CYAN);
		snprintf(buf, sizeof(buf), "Boost %.1f", car->boost);
		canvas_text(c, 244, 193, 1, C_DIM, buf);
	}
	if (app->career.active) {
		const float fuel = app->career.d.fuel[app->garage.selected];
		const bool low = fuel <= FUEL_LOW, blink = low && ((int)(app->loop.simTime * 3.0f) & 1);
		canvas_fill(c, 244, 203, 72, 6, C_ROW);
		canvas_fill(c, 244, 203, (int)(72.0f * fuel), 6, low ? C_ACCENT : C_GREEN);
		if (fuel <= 0.0f)
			snprintf(buf, sizeof(buf), "PANNE");
		else if (app->refuelling)
			snprintf(buf, sizeof(buf), "-%d ¥", app->refuelPaid);
		else
			snprintf(buf, sizeof(buf), "Ess.%d%%", (int)(fuel * 100.0f));
		canvas_text(c, 244, 211, 1, blink ? C_TEXT : low ? C_ACCENT : C_DIM, buf);
	} else {
		const int minutes = (int)(app->hour * 60.0f) % (24 * 60);
		snprintf(buf, sizeof(buf), "%02d:%02d", minutes / 60, minutes % 60);
		canvas_text(c, 244, 203, 1, C_TEXT, buf);
	}
}

static void draw_gauges(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSVehicleState *car = &app->car;
	const F3DSVehicleDef *d = &app->garage.def[app->garage.selected];
	canvas_fill(c, 0, 0, CANVAS_W, CANVAS_H, C_BG);
	if (app->settings.showFps) {
		char buf[16];
		snprintf(buf, sizeof(buf), "%d FPS", app->loop.fps);
		canvas_text(c, 4, 4, 1, C_YELLOW, buf);
	}
	if (!app->settings.showHud) {
		canvas_text(c, 76, 210, 1, C_LINE, "START : pause");
		return;
	}

	{
		float rgb[3];
		catalog_paint_color(app->garage.paint[app->garage.selected], rgb);
		cluster_draw(c, cluster_style(d), cluster_accent(rgb), d, car);
	}

	indicator(c, 4, 210, "ABS", car->absActive, C_YELLOW, app->settings.abs);
	indicator(c, 42, 210, "TCS", car->tcsActive, C_YELLOW, app->settings.tcs);
	indicator(c, 80, 210, "ESC", car->escActive, C_YELLOW, app->settings.esc);
	indicator(c, 118, 210, "DRIFT", car->slip[1] > 0.25f, C_ACCENT, true);
	indicator(c, 156, 210, "AIR", car->airborne, C_CYAN, true);
	/* Mini map: about a kilometre around the car. */
	if (app->worldReady) {
		/* Zoomed so that the view keeps about the same reach on every size
		 * of island. */
		const float metres = app->world.size / MAP_DETAIL;
		const int zoom = metres < 12.0f ? 1 : metres < 20.0f ? 2 : 3;
		const float u = (app->world.half - car->pos.x) / metres;
		const float v = (app->world.half - car->pos.z) / metres;
		canvas_fill(c, 195, 7, 122, 122, C_LINE);
		blit_map(c, app->map.detail, MAP_DETAIL, u, v, zoom, 196, 8, 120, 120);
		for (int i = 0; i < app->world.garageCount; ++i) {
			if (!app->career.active || !(app->career.garageKnown[i >> 5] & (1u << (i & 31))))
				continue;
			const float mx = 256.0f + zoom * ((app->world.half - app->world.garage[i].doorX) / metres - u);
			const float my = 68.0f + zoom * ((app->world.half - app->world.garage[i].doorZ) / metres - v);
			if (mx > 202.0f && mx < 310.0f && my > 14.0f && my < 122.0f)
				garage_mark(c, mx, my, app->garageAt == i);
		}
		for (int i = 0; i < app->world.stationCount; ++i) {
			const float mx = 256.0f + zoom * ((app->world.half - app->world.station[i].doorX) / metres - u);
			const float my = 68.0f + zoom * ((app->world.half - app->world.station[i].doorZ) / metres - v);
			if (mx > 202.0f && mx < 310.0f && my > 14.0f && my < 122.0f)
				station_mark(c, mx, my);
		}
		for (int i = 0; i < app->wreckMarkCount; ++i) {
			const float mx = 256.0f + zoom * ((app->world.half - app->wreckMark[i][0]) / metres - u);
			const float my = 68.0f + zoom * ((app->world.half - app->wreckMark[i][1]) / metres - v);
			if (mx > 202.0f && mx < 310.0f && my > 14.0f && my < 122.0f)
				wreck_mark(c, mx, my);
		}
		if (app->gps.active) {
			float px = 0.0f, py = 0.0f;
			bool have = false;
			for (float a = 0.0f; a < 1400.0f; a += 14.0f) {
				float x, z;
				if (!gps_point_ahead(&app->gps, a, &x, &z))
					break;
				const float mx = 256.0f + zoom * ((app->world.half - x) / metres - u);
				const float my = 68.0f + zoom * ((app->world.half - z) / metres - v);
				const bool in = mx > 198.0f && mx < 314.0f && my > 10.0f && my < 126.0f;
				if (have && in)
					canvas_line(c, px, py, mx, my, 2, C_CYAN);
				px = mx;
				py = my;
				have = in || have;
			}
			const float dxm = 256.0f + zoom * ((app->world.half - app->gps.destX) / metres - u);
			const float dym = 68.0f + zoom * ((app->world.half - app->gps.destZ) / metres - v);
			if (dxm > 202.0f && dxm < 310.0f && dym > 14.0f && dym < 122.0f) {
				canvas_disc(c, dxm, dym, 5.0f, C_BLACK);
				canvas_disc(c, dxm, dym, 3.0f, C_YELLOW);
			}
		}
		car_marker(c, 256.0f + zoom * (u - floorf(u)), 68.0f + zoom * (v - floorf(v)), car->yaw, 11.0f);
		if (app->gps.active && !app->race.active)
			gps_hud(c, app);
		else if (!app->race.active)
			canvas_text(c, 200, 134, 1, C_CYAN,
				world_biome_name(world_biome(&app->world, car->pos.x, car->pos.z)));
	}
	if (app->race.active) {
		draw_race_hud(c, app);
		return;
	}
	side_panel(c, app, d);
}

/* ------------------------------------------------- lower screen pages -- */

/* The map as one big picture, turned and zoomed with the stylus. */
static void map_surface(F3DSCanvas *c, const F3DSApp *app, float yaw)
{
	const F3DSLowerScreen *ls = &app->lower;
	const F3DSWorld *w = &app->world;
	const float im = w->size / (float)MAP_DETAIL;       /* metres per picture pixel */
	const float zoom = lowerscreen_zoom_factor(ls);
	const float h = ls->headingUp ? yaw : 0.0f;
	const float ux = sinf(h), uz = cosf(h), rx = -cosf(h), rz = sinf(h);
	const float cx = ls->follow ? app->car.pos.x : ls->panX, cz = ls->follow ? app->car.pos.z : ls->panZ;
	/* Picture coordinates of the screen's pixels: u = (half - x) / im, v = (half - z) / im. */
	const float u0 = (w->half - cx) / im, v0 = (w->half - cz) / im;
	/* One screen pixel to the right / up, in picture pixels. */
	const float dux = -rx / zoom, dvx = -rz / zoom;
	const float duy = -ux / zoom, dvy = -uz / zoom;
	const int fx = (int)(dux * 65536.0f), fvx = (int)(dvx * 65536.0f);
	const int fuy = (int)(duy * 65536.0f), fvy = (int)(dvy * 65536.0f);
	const uint16_t sea = RGB565C(28, 82, 140);
	const uint16_t *px = app->map.detail;
	const int rows = LS_TAB_Y;
	for (int x = 0; x < CANVAS_W; ++x) {
		/* Top of the column, y = 0: (CY - 0) pixels above the centre. */
		int32_t u = (int32_t)((u0 + dux * ((float)x - LS_MAP_CX) + duy * LS_MAP_CY) * 65536.0f);
		int32_t v = (int32_t)((v0 + dvx * ((float)x - LS_MAP_CX) + dvy * LS_MAP_CY) * 65536.0f);
		uint16_t *col = c->px + x * CANVAS_H + (CANVAS_H - 1);
		for (int y = 0; y < rows; ++y) {
			const int iu = u >> 16, iv = v >> 16;
			*col-- = (unsigned)iu < MAP_DETAIL && (unsigned)iv < MAP_DETAIL ? px[iv * MAP_DETAIL + iu] : sea;
			u -= fuy;  /* one pixel down is one pixel less up */
			v -= fvy;
		}
	}
	(void)fx; (void)fvx;
}

static void map_point(const F3DSApp *app, float x, float z, float *sx, float *sy)
{
	const float im = app->world.size / (float)MAP_DETAIL;
	lowerscreen_to_screen(&app->lower, app->car.pos.x, app->car.pos.z, app->car.yaw,
		im / lowerscreen_zoom_factor(&app->lower), x, z, sx, sy);
}

static bool on_map(float x, float y)
{
	return x > 2.0f && x < 318.0f && y > 24.0f && y < (float)LS_TAB_Y - 2.0f;
}

static void ramp_mark(F3DSCanvas *c, float x, float y)
{
	canvas_fill(c, (int)x - 2, (int)y - 2, 5, 5, C_BLACK);
	canvas_fill(c, (int)x - 1, (int)y - 1, 3, 3, C_ACCENT);
}

static void site_mark(F3DSCanvas *c, float x, float y)
{
	canvas_disc(c, x, y, 3.0f, C_BLACK);
	canvas_disc(c, x, y, 2.0f, C_SITE);
}

static void chip_icon(F3DSCanvas *c, int index, float x, float y)
{
	switch (index) {
	case 0: garage_mark(c, x, y, false); break;
	case 1: station_mark(c, x, y); break;
	case 2: wreck_mark(c, x, y); break;
	case 3: ramp_mark(c, x, y); break;
	default: site_mark(c, x, y); break;
	}
}

static void draw_map_page(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSLowerScreen *ls = &app->lower;
	if (!app->worldReady) {
		canvas_text(c, 100, 100, 1, C_DIM, "Pas d'île");
		return;
	}
	const F3DSWorld *w = &app->world;
	const float im = w->size / (float)MAP_DETAIL;
	const float mpp = im / lowerscreen_zoom_factor(ls);
	map_surface(c, app, app->car.yaw);
	float sx, sy;

	/* The route to the destination, or the one of the race. */
	const F3DSRoute *route = app->race.active ? &app->race.route : app->gps.active ? &app->gps.route : NULL;
	if (route && route->count > 1) {
		const int stride = (int)fmaxf(1.0f, 10.0f * (mpp / 4.0f));
		float px = 0.0f, py = 0.0f;
		bool have = false;
		for (int i = 0; i < route->count; i += stride) {
			const int k = i + stride >= route->count ? route->count - 1 : i;
			map_point(app, route->point[k].x, route->point[k].z, &sx, &sy);
			if (have && (on_map(sx, sy) || on_map(px, py)))
				canvas_line(c, px, py, sx, sy, 3, C_BLACK);
			px = sx;
			py = sy;
			have = true;
		}
		have = false;
		for (int i = 0; i < route->count; i += stride) {
			const int k = i + stride >= route->count ? route->count - 1 : i;
			map_point(app, route->point[k].x, route->point[k].z, &sx, &sy);
			if (have && (on_map(sx, sy) || on_map(px, py)))
				canvas_line(c, px, py, sx, sy, 1, app->race.active ? C_GREEN : C_CYAN);
			px = sx;
			py = sy;
			have = true;
		}
	}
	if (app->race.active) {
		for (int i = 0; i < app->race.cpCount; ++i) {
			float x, z, yaw;
			route_at(&app->race.route, app->race.cpDist[i], &x, &z, &yaw);
			map_point(app, x, z, &sx, &sy);
			if (on_map(sx, sy)) {
				canvas_disc(c, sx, sy, 4.0f, C_BLACK);
				canvas_disc(c, sx, sy, 2.5f, i == app->race.cpNext ? C_YELLOW : C_TEXT);
			}
		}
	}

	/* Points of interest, as the filters allow. */
	const unsigned f = ls->filters;
	const bool names = lowerscreen_zoom_factor(ls) >= 1.0f;
	if (f & LS_FILTER_SITE)
		for (int i = 0; i < w->siteCount; ++i) {
			map_point(app, w->sites[i].x, w->sites[i].z, &sx, &sy);
			if (!on_map(sx, sy))
				continue;
			site_mark(c, sx, sy);
			if (names) {
				const int tw = canvas_text_width(w->sites[i].name, 1);
				const int lx = (int)sx + 5 + tw > CANVAS_W - 2 ? (int)sx - 5 - tw : (int)sx + 5;
				canvas_text(c, lx, (int)sy - 4, 1, C_TEXT, w->sites[i].name);
			}
		}
	if (f & LS_FILTER_RAMP)
		for (int i = 0; i < w->rampCount; ++i) {
			map_point(app, w->ramps[i].x, w->ramps[i].z, &sx, &sy);
			if (on_map(sx, sy))
				ramp_mark(c, sx, sy);
		}
	if (f & LS_FILTER_STATION)
		for (int i = 0; i < w->stationCount; ++i) {
			map_point(app, w->station[i].doorX, w->station[i].doorZ, &sx, &sy);
			if (on_map(sx, sy))
				station_mark(c, sx, sy);
		}
	if ((f & LS_FILTER_GARAGE) && app->career.active)
		for (int i = 0; i < w->garageCount; ++i) {
			if (!(app->career.garageKnown[i >> 5] & (1u << (i & 31))))
				continue;
			map_point(app, w->garage[i].doorX, w->garage[i].doorZ, &sx, &sy);
			if (on_map(sx, sy))
				garage_mark(c, sx, sy, app->garageAt == i);
		}
	if (f & LS_FILTER_WRECK)
		for (int i = 0; i < app->wreckMarkCount; ++i) {
			map_point(app, app->wreckMark[i][0], app->wreckMark[i][1], &sx, &sy);
			if (on_map(sx, sy))
				wreck_mark(c, sx, sy);
		}
	if (app->gps.active) {
		map_point(app, app->gps.destX, app->gps.destZ, &sx, &sy);
		if (on_map(sx, sy)) {
			canvas_disc(c, sx, sy, 6.0f, C_BLACK);
			canvas_disc(c, sx, sy, 4.0f, C_YELLOW);
		}
	}
	/* Named regions, when zoomed out enough to read them. */
	if (lowerscreen_zoom_factor(ls) <= 1.0f)
		for (int i = 0; i < app->regions.count; ++i) {
			const F3DSRegion *g = &app->regions.region[i];
			map_point(app, g->x, g->z, &sx, &sy);
			const char *of = strstr(g->name, " de ");
			const char *label = of ? of + 4 : g->name;
			const int tw = canvas_text_width(label, 1);
			if (on_map(sx - tw * 0.5f, sy) && on_map(sx + tw * 0.5f, sy)) {
				canvas_text(c, (int)sx - tw / 2 + 1, (int)sy - 3, 1, C_BLACK, label);
				canvas_text(c, (int)sx - tw / 2, (int)sy - 4, 1, C_TEXT, label);
			}
		}
	/* The mark waiting for a second touch. */
	if (ls->pickSet) {
		map_point(app, ls->pickX, ls->pickZ, &sx, &sy);
		if (on_map(sx, sy)) {
			canvas_fill(c, (int)sx - 8, (int)sy - 1, 17, 3, C_BLACK);
			canvas_fill(c, (int)sx - 1, (int)sy - 8, 3, 17, C_BLACK);
			canvas_fill(c, (int)sx - 7, (int)sy, 15, 1, C_YELLOW);
			canvas_fill(c, (int)sx, (int)sy - 7, 1, 15, C_YELLOW);
		}
		canvas_fill(c, 4, 205, 220, 15, C_BLACK);
		canvas_text(c, 8, 209, 1, C_YELLOW, "Toucher la croix : itinéraire");
	}
	/* The car. */
	map_point(app, app->car.pos.x, app->car.pos.z, &sx, &sy);
	if (on_map(sx, sy))
		car_marker(c, sx, sy, ls->headingUp ? 0.0f : app->car.yaw - 0.0f, 11.0f);

	/* Scale bar, north, and where the car is. */
	static const float bars[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000 };
	float len = bars[0];
	for (int i = 0; i < 8; ++i)
		if (bars[i] / mpp <= 80.0f)
			len = bars[i];
	canvas_fill(c, 6, 214, (int)(len / mpp) + 2, 5, C_BLACK);
	canvas_fill(c, 7, 216, (int)(len / mpp), 2, C_TEXT);
	char buf[24];
	snprintf(buf, sizeof(buf), len >= 1000.0f ? "%.0f km" : "%.0f m", len >= 1000.0f ? len / 1000.0f : len);
	canvas_text(c, 8, 204, 1, C_BLACK, buf);
	canvas_text(c, 7, 203, 1, C_TEXT, buf);
	{
		const float hh = ls->headingUp ? app->car.yaw : 0.0f;
		const float nx = 262.0f, ny = 52.0f;
		canvas_disc(c, nx, ny, 9.0f, C_BLACK);
		canvas_line(c, nx, ny, nx + sinf(hh) * 7.0f, ny - cosf(hh) * 7.0f, 2, C_ACCENT);
		canvas_text(c, (int)(nx + sinf(hh) * 13.0f) - 3, (int)(ny - cosf(hh) * 13.0f) - 4, 1, C_TEXT, "N");
	}
	if (!ls->follow) {
		canvas_fill(c, 230, 205, 56, 15, C_BLACK);
		canvas_text(c, 234, 209, 1, C_YELLOW, "Libre");
	}

	/* Buttons and filters. */
	for (int i = 0; i < 4; ++i) {
		int bx, by, bw, bh;
		lowerscreen_button_rect(i, &bx, &by, &bw, &bh);
		canvas_fill(c, bx - 1, by - 1, bw + 2, bh + 2, C_BLACK);
		canvas_fill(c, bx, by, bw, bh, C_HEADER);
		const int mx = bx + bw / 2, my = by + bh / 2;
		if (i == 0) {
			canvas_fill(c, mx - 6, my - 1, 13, 3, C_TEXT);
			canvas_fill(c, mx - 1, my - 6, 3, 13, C_TEXT);
		} else if (i == 1) {
			canvas_fill(c, mx - 6, my - 1, 13, 3, C_TEXT);
		} else if (i == 2) {
			canvas_text(c, mx - 4, my - 4, 1, C_CYAN, ls->headingUp ? "^" : "N");
		} else {
			canvas_disc(c, mx, my, 6.0f, ls->follow ? C_GREEN : C_TEXT);
			canvas_disc(c, mx, my, 3.0f, C_HEADER);
			canvas_disc(c, mx, my, 1.0f, ls->follow ? C_GREEN : C_TEXT);
		}
	}
	for (int i = 0; i < LS_FILTER_COUNT; ++i) {
		int cx0, cy0, cw, ch;
		lowerscreen_chip_rect(i, &cx0, &cy0, &cw, &ch);
		const bool on = (ls->filters & (1u << i)) != 0;
		canvas_fill(c, cx0 - 1, cy0 - 1, cw + 2, ch + 2, C_BLACK);
		canvas_fill(c, cx0, cy0, cw, ch, on ? C_SELECT : C_ROW);
		if (on)
			chip_icon(c, i, (float)(cx0 + cw / 2), (float)(cy0 + ch / 2));
		else
			canvas_fill(c, cx0 + cw / 2 - 3, cy0 + ch / 2 - 1, 7, 2, C_LINE);
	}
	if (app->gps.active && !app->gps.lost) {
		snprintf(buf, sizeof(buf), "%.1f km", app->gps.remaining / 1000.0f);
		canvas_fill(c, 160, 4, 96, 14, C_BLACK);
		canvas_text(c, 164, 7, 1, C_YELLOW, buf);
		if (app->gps.turn == GPS_LEFT || app->gps.turn == GPS_RIGHT) {
			snprintf(buf, sizeof(buf), "%s %d m", app->gps.turn == GPS_LEFT ? "G" : "D", (int)(app->gps.toTurn / 10.0f) * 10);
			canvas_text(c, 212, 7, 1, C_CYAN, buf);
		}
	}
}

/* One bend of the co-driver's list: a bent arrow, its grade and distance. */
static void pace_icon(F3DSCanvas *c, int x, int y, const F3DSPaceNote *n, uint16_t colour)
{
	const float s = n->dir == PACE_LEFT ? -1.0f : 1.0f;
	/* A road coming from the bottom and bending: the sharper, the more it turns. */
	const float turn = clampf((7.0f - (float)n->grade) / 6.0f, 0.15f, 1.0f);
	float px = (float)x, py = (float)y + 30.0f;
	float ang = 0.0f;
	for (int i = 0; i < 8; ++i) {
		ang += s * turn * 0.30f * (i > 2 ? 1.0f : 0.0f);
		const float nx = px + sinf(ang) * 3.2f, ny = py - cosf(ang) * 3.2f;
		canvas_line(c, px, py, nx, ny, 3, colour);
		px = nx;
		py = ny;
	}
	canvas_line(c, px, py, px - sinf(ang - s * 0.7f) * 6.0f, py + cosf(ang - s * 0.7f) * 6.0f, 2, colour);
	canvas_line(c, px, py, px - sinf(ang + s * 0.7f) * 6.0f, py + cosf(ang + s * 0.7f) * 6.0f, 2, colour);
}

static void draw_copilot_page(F3DSCanvas *c, const F3DSApp *app)
{
	static const char *const sources[] = { "", "Course", "Itinéraire", "Route devant" };
	canvas_text(c, 8, 6, 1, C_CYAN, "COPILOTE");
	canvas_text(c, 100, 6, 1, C_DIM, sources[app->noteSource]);
	canvas_fill(c, 228, 2, 86, 14, app->lower.voice ? C_SELECT : C_ROW);
	canvas_text(c, 234, 5, 1, app->lower.voice ? C_GREEN : C_DIM, app->lower.voice ? "Voix : oui" : "Voix : non");
	if (app->noteCount == 0) {
		canvas_text(c, 8, 60, 1, C_TEXT, app->noteSource ? "Route droite devant." : "Aucune route proche.");
		canvas_text(c, 8, 76, 1, C_DIM, "Les virages à venir s'affichent");
		canvas_text(c, 8, 88, 1, C_DIM, "ici, sur la course, l'itinéraire");
		canvas_text(c, 8, 100, 1, C_DIM, "GPS ou la route devant toi.");
		return;
	}
	for (int i = 0; i < app->noteCount && i < 5; ++i) {
		const F3DSPaceNote *n = &app->notes[i];
		const int y = 22 + i * 40;
		const uint16_t tone = n->grade <= 2 ? C_ACCENT : n->grade <= 4 ? C_YELLOW : C_GREEN;
		canvas_fill(c, 6, y, 308, 37, i == 0 ? C_SELECT : C_ROW);
		canvas_fill(c, 6, y, 4, 37, tone);
		pace_icon(c, 36, y + 4, n, tone);
		char text[48];
		pace_text(n, text, sizeof(text));
		const int big = i == 0 && canvas_text_width(text, 2) < 170 ? 2 : 1;
		canvas_text(c, 62, y + (big == 2 ? 4 : 6), big, C_TEXT, text);
		char buf[40];
		snprintf(buf, sizeof(buf), "%d m", (int)(n->dist / 5.0f) * 5);
		canvas_text(c, 62, y + 24, 1, C_CYAN, buf);
		snprintf(buf, sizeof(buf), "%d m  R%d", (int)n->length, (int)n->radius);
		canvas_text(c, 120, y + 24, 1, C_DIM, buf);
		const float safe = pace_speed(n->radius) * 3.6f;
		snprintf(buf, sizeof(buf), "%d", (int)(safe / 5.0f) * 5);
		canvas_text(c, 296 - canvas_text_width(buf, 2), y + 4, 2, tone, buf);
		canvas_text(c, 296 - canvas_text_width("km/h", 1), y + 22, 1, C_DIM, "km/h");
	}
}

static void draw_race_page(F3DSCanvas *c, const F3DSApp *app)
{
	char buf[48], t[16];
	const F3DSRace *r = &app->race;
	if (!r->active) {
		canvas_text(c, 8, 6, 1, C_CYAN, "TRAJET");
		const int total = (int)app->tripTime;
		snprintf(buf, sizeof(buf), "%d:%02d:%02d", total / 3600, total / 60 % 60, total % 60);
		canvas_text(c, 8, 28, 1, C_DIM, "Temps de route");
		canvas_text(c, 8, 40, 2, C_TEXT, buf);
		snprintf(buf, sizeof(buf), "%.1f km", app->tripDist / 1000.0f);
		canvas_text(c, 8, 66, 1, C_DIM, "Distance");
		canvas_text(c, 8, 78, 2, C_TEXT, buf);
		snprintf(buf, sizeof(buf), "%d km/h", app->tripTime > 1.0f ? (int)(app->tripDist / app->tripTime * 3.6f) : 0);
		canvas_text(c, 8, 104, 1, C_DIM, "Vitesse moyenne");
		canvas_text(c, 8, 116, 2, C_TEXT, buf);
		snprintf(buf, sizeof(buf), "%d km/h", (int)(app->tripTop * 3.6f));
		canvas_text(c, 8, 142, 1, C_DIM, "Vitesse maximale");
		canvas_text(c, 8, 154, 2, C_YELLOW, buf);
		if (app->career.active) {
			snprintf(buf, sizeof(buf), "%d courses  %d victoires", (int)app->career.d.races, (int)app->career.d.wins);
			canvas_text(c, 8, 186, 1, C_DIM, buf);
		}
		canvas_text(c, 176, 40, 1, C_DIM, "Lance une course :");
		canvas_text(c, 176, 52, 1, C_DIM, "position, écarts");
		canvas_text(c, 176, 64, 1, C_DIM, "et temps ici.");
		return;
	}
	if (r->state == RACE_COUNTDOWN) {
		const int n = (int)ceilf(r->countdown - 1.0f);
		if (n > 0) {
			snprintf(buf, sizeof(buf), "%d", n);
			canvas_text(c, 160 - canvas_text_width(buf, 8) / 2, 70, 8, C_YELLOW, buf);
		}
	} else if (r->state == RACE_RUNNING && r->time < 1.2f) {
		canvas_text(c, 160 - canvas_text_width("GO", 8) / 2, 70, 8, C_GREEN, "GO");
	}
	if (r->course.kind == COURSE_DRIFT) {
		snprintf(buf, sizeof(buf), "%d pts", (int)r->driftScore);
		canvas_text(c, 8, 8, 3, r->drifting ? C_GREEN : C_YELLOW, buf);
		if (r->driftCombo > 1.05f) {
			snprintf(buf, sizeof(buf), "x%.1f", r->driftCombo);
			canvas_text(c, 8, 38, 2, C_ACCENT, buf);
		}
	} else if (r->mode == RACE_MODE_RACE) {
		snprintf(buf, sizeof(buf), "%d/%d", r->place, r->racerCount + 1);
		canvas_text(c, 8, 8, 4, C_YELLOW, buf);
		canvas_text(c, 8, 44, 1, C_DIM, "Position");
	} else {
		canvas_text(c, 8, 8, 3, C_YELLOW, "Chrono");
	}
	format_time(t, sizeof(t), r->state == RACE_FINISHED ? r->finishTime : r->time);
	canvas_text(c, 150, 8, 3, C_TEXT, t);
	if (r->bestBefore >= 0.0f && r->course.kind != COURSE_DRIFT) {
		format_time(t, sizeof(t), r->bestBefore);
		snprintf(buf, sizeof(buf), "Record %s", t);
		canvas_text(c, 150, 38, 1, C_DIM, buf);
	}
	/* Progress along the route with the checkpoints. */
	const float len = fmaxf(r->route.length, 1.0f);
	canvas_fill(c, 8, 64, 304, 10, C_ROW);
	canvas_fill(c, 8, 64, (int)(304.0f * clampf(r->playerProgress / len, 0.0f, 1.0f)), 10, C_CYAN);
	for (int i = 0; i < r->cpCount; ++i)
		canvas_fill(c, 8 + (int)(304.0f * clampf(r->cpDist[i] / len, 0.0f, 1.0f)) - 1, 60, 2, 18,
			i < r->cpNext ? C_GREEN : C_YELLOW);
	for (int i = 0; i < r->racerCount; ++i) {
		const int x = 8 + (int)(304.0f * clampf(r->racer[i].progress / len, 0.0f, 1.0f));
		canvas_fill(c, x - 1, 76, 3, 4, C_ACCENT);
	}
	snprintf(buf, sizeof(buf), "Point %d/%d", r->cpNext < r->cpCount ? r->cpNext + 1 : r->cpCount, r->cpCount);
	canvas_text(c, 8, 86, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "Reste %.1f km", race_remaining(r) / 1000.0f);
	canvas_text(c, 110, 86, 1, C_TEXT, buf);
	if (r->splitShown > 0.0f) {
		format_time(t, sizeof(t), r->lastSplit);
		snprintf(buf, sizeof(buf), "Point : %s", t);
		canvas_text(c, 220, 86, 1, C_GREEN, buf);
	}
	/* Gaps to the cars on either side, from their distance along the route. */
	if (r->mode == RACE_MODE_RACE && r->racerCount > 0) {
		float ahead = 1e9f, behind = 1e9f;
		for (int i = 0; i < r->racerCount; ++i) {
			const float d = r->racer[i].progress - r->playerProgress;
			if (d > 0.0f) ahead = fminf(ahead, d);
			else behind = fminf(behind, -d);
		}
		const float v = fmaxf(app->car.speed, 8.0f);
		if (ahead < 1e8f) {
			snprintf(buf, sizeof(buf), "Devant  +%.1f s  (%d m)", ahead / v, (int)ahead);
			canvas_text(c, 8, 106, 1, C_ACCENT, buf);
		}
		if (behind < 1e8f) {
			snprintf(buf, sizeof(buf), "Derrière  -%.1f s  (%d m)", behind / v, (int)behind);
			canvas_text(c, 8, 120, 1, C_GREEN, buf);
		}
		/* The standings, by progress. */
		int order[RACE_AI_MAX + 1], count = 0;
		float key[RACE_AI_MAX + 1];
		for (int i = 0; i < r->racerCount && count < RACE_AI_MAX; ++i) {
			order[count] = i;
			key[count++] = r->racer[i].progress;
		}
		order[count] = -1;
		key[count++] = r->playerProgress;
		for (int i = 1; i < count; ++i)
			for (int j = i; j > 0 && key[j] > key[j - 1]; --j) {
				const float kt = key[j]; key[j] = key[j - 1]; key[j - 1] = kt;
				const int ot = order[j]; order[j] = order[j - 1]; order[j - 1] = ot;
			}
		for (int i = 0; i < count && i < 6; ++i) {
			const bool me = order[i] < 0;
			canvas_fill(c, 8, 136 + i * 13, 150, 12, me ? C_SELECT : C_ROW);
			snprintf(buf, sizeof(buf), "%d  %.14s", i + 1, me ? "Toi" : catalog_info(r->racer[order[i]].carId)->name);
			canvas_text(c, 12, 138 + i * 13, 1, me ? C_TEXT : C_DIM, buf);
		}
	}
	if (r->playerAway > 2.0f)
		canvas_text(c, 170, 138, 1, C_ACCENT, "Hors parcours !");
	/* An arrow to the next checkpoint and how far it is. */
	if (app->settings.guidance >= 2 && r->state != RACE_FINISHED && r->cpNext < r->cpCount && r->route.count > 1) {
		float gx, gz, gyaw;
		route_at(&r->route, r->cpDist[r->cpNext], &gx, &gz, &gyaw);
		const float dx = gx - app->car.pos.x, dz = gz - app->car.pos.z;
		float rel = atan2f(dx, dz) - app->car.yaw;
		while (rel > F3DS_PI) rel -= 2.0f * F3DS_PI;
		while (rel < -F3DS_PI) rel += 2.0f * F3DS_PI;
		const float ux = -sinf(rel), uy = -cosf(rel);   /* up is ahead, left is positive */
		const float cx = 276.0f, cy = 174.0f;
		canvas_disc(c, cx, cy, 24.0f, C_ROW);
		const float tipX = cx + ux * 19.0f, tipY = cy + uy * 19.0f;
		const float tailX = cx - ux * 14.0f, tailY = cy - uy * 14.0f;
		canvas_line(c, tailX, tailY, tipX, tipY, 4, C_YELLOW);
		canvas_line(c, tipX, tipY, tipX - ux * 10.0f + uy * 8.0f, tipY - uy * 10.0f - ux * 8.0f, 3, C_YELLOW);
		canvas_line(c, tipX, tipY, tipX - ux * 10.0f - uy * 8.0f, tipY - uy * 10.0f + ux * 8.0f, 3, C_YELLOW);
		const float dist = hypotf(dx, dz);
		if (dist >= 1000.0f)
			snprintf(buf, sizeof(buf), "%.1f km", dist / 1000.0f);
		else
			snprintf(buf, sizeof(buf), "%d m", (int)dist);
		canvas_text(c, (int)cx - canvas_text_width(buf, 1) / 2, 204, 1, C_TEXT, buf);
	}
}

static void draw_tabs(F3DSCanvas *c, const F3DSApp *app)
{
	const int w = CANVAS_W / LS_PAGE_COUNT;
	canvas_fill(c, 0, LS_TAB_Y - 1, CANVAS_W, 1, C_CYAN);
	for (int i = 0; i < LS_PAGE_COUNT; ++i) {
		const bool on = i == app->lower.page;
		canvas_fill(c, i * w, LS_TAB_Y, w - 1, LS_TAB_H, on ? C_SELECT : C_HEADER);
		const char *name = lowerscreen_page_name(i);
		canvas_text(c, i * w + (w - canvas_text_width(name, 1)) / 2, LS_TAB_Y + 4, 1, on ? C_TEXT : C_DIM, name);
	}
}

/* ------------------------------------------------------ car state page -- */

/* A horizontal bar with its label on the left and a reading on the right. */
static void state_bar(F3DSCanvas *c, int x, int y, int w, const char *label, float value, uint16_t colour,
	const char *reading)
{
	canvas_text(c, x, y, 1, C_DIM, label);
	const int bx = x + 48, bw = w - 48 - 52;
	canvas_fill(c, bx, y + 1, bw, 6, C_ROW);
	canvas_fill(c, bx, y + 1, (int)((float)bw * clampf(value, 0.0f, 1.0f)), 6, colour);
	canvas_text(c, bx + bw + 4, y, 1, C_TEXT, reading);
}

static uint16_t heat_colour(float t, float cold, float warm, float hot)
{
	return t < cold ? C_CYAN : t < warm ? C_GREEN : t < hot ? C_YELLOW : C_ACCENT;
}

static uint16_t health_colour(float v)
{
	return v > 0.75f ? C_GREEN : v > 0.45f ? C_YELLOW : C_ACCENT;
}

static void draw_car_page(F3DSCanvas *c, const F3DSApp *app)
{
	const F3DSVehicleState *car = &app->car;
	const F3DSVehicleDef *d = &app->garage.def[app->garage.selected];
	char buf[40];
	const int lx = 4, lw = 150;

	canvas_text(c, lx, 4, 1, C_CYAN, "MOTEUR");
	snprintf(buf, sizeof(buf), "%dC", (int)car->engineTemp);
	state_bar(c, lx, 16, lw, "Eau", (car->engineTemp - 40.0f) / 100.0f,
		heat_colour(car->engineTemp, 70.0f, 105.0f, 118.0f), buf);
	snprintf(buf, sizeof(buf), "%d%%", (int)(car->engineHealth * damage_engine(car) * 100.0f + 0.5f));
	state_bar(c, lx, 28, lw, "Sante", car->engineHealth * damage_engine(car),
		health_colour(car->engineHealth * damage_engine(car)), buf);
	snprintf(buf, sizeof(buf), "%d", (int)(car->rpm / 100.0f) * 100);
	state_bar(c, lx, 40, lw, "Regime", car->rpm / fmaxf(d->maxRpm, 1.0f),
		car->revLimited ? C_ACCENT : car->rpm > 0.9f * d->maxRpm ? C_YELLOW : C_GREEN, buf);
	if (d->inductionType != F3DS_INDUCTION_NONE) {
		snprintf(buf, sizeof(buf), "%.1fb", car->boost);
		state_bar(c, lx, 52, lw, "Boost", car->boost / fmaxf(d->turboBoostBar, 0.1f), C_CYAN, buf);
	} else {
		snprintf(buf, sizeof(buf), "%d%%", (int)(car->engineLoad * 100.0f));
		state_bar(c, lx, 52, lw, "Charge", car->engineLoad, C_GREEN, buf);
	}
	if (app->career.active) {
		const float fuel = app->career.d.fuel[app->garage.selected];
		snprintf(buf, sizeof(buf), "%d%%", (int)(fuel * 100.0f));
		state_bar(c, lx, 64, lw, "Carbu", fuel, fuel <= FUEL_LOW ? C_ACCENT : C_GREEN, buf);
	}

	canvas_text(c, lx, 82, 1, C_CYAN, "AERO");
	const float speed = fmaxf(fabsf(car->speed), 0.0f);
	const float weight = d->mass * F3DS_GRAVITY;
	const float down = aero_downforce(d, car, speed);
	snprintf(buf, sizeof(buf), "%+dN", (int)down);
	state_bar(c, lx, 94, lw, down < 0.0f ? "Lift" : "Appui", fabsf(down) / weight, down < 0.0f ? C_YELLOW : C_GREEN, buf);
	const float drag = aero_drag_coefficient(d, car, speed, 1.0f / 60.0f) * speed * speed;
	snprintf(buf, sizeof(buf), "%dN", (int)drag);
	state_bar(c, lx, 106, lw, "Drag", drag / (0.5f * weight), C_YELLOW, buf);
	snprintf(buf, sizeof(buf), "%d%%", (int)(car->draft * 100.0f));
	state_bar(c, lx, 118, lw, "Sill.", car->draft, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "%dm", (int)car->pos.y);
	state_bar(c, lx, 130, lw, "Air", aero_air_density(car->pos.y), C_DIM, buf);

	canvas_text(c, lx, 148, 1, C_CYAN, "CARROSSERIE");
	snprintf(buf, sizeof(buf), "%d%%", (int)((1.0f - damage_front(car)) * 100.0f));
	state_bar(c, lx, 160, lw, "Avant", 1.0f - damage_front(car), health_colour(1.0f - damage_front(car)), buf);
	snprintf(buf, sizeof(buf), "%d%%", (int)((1.0f - damage_rear(car)) * 100.0f));
	state_bar(c, lx, 172, lw, "Arr.", 1.0f - damage_rear(car), health_colour(1.0f - damage_rear(car)), buf);
	snprintf(buf, sizeof(buf), "%d%%", (int)(damage_headlights(car) * 100.0f));
	state_bar(c, lx, 184, lw, "Phares", damage_headlights(car), health_colour(damage_headlights(car)), buf);
	snprintf(buf, sizeof(buf), "%d%%", (int)((1.0f - damage_glass(car)) * 100.0f));
	state_bar(c, lx, 196, lw, "Vitres", 1.0f - damage_glass(car), health_colour(1.0f - damage_glass(car)), buf);
	snprintf(buf, sizeof(buf), "Lat %.1fg  Lon %+.1fg", fabsf(car->accelLat) / F3DS_GRAVITY,
		car->accelLong / F3DS_GRAVITY);
	canvas_text(c, lx, 211, 1, C_DIM, buf);

	/* The car from above with, at each wheel, the tire, its pressure and the disc. */
	canvas_text(c, 172, 4, 1, C_CYAN, "ROUES");
	canvas_fill(c, 228, 34, 28, 134, C_LINE);
	canvas_fill(c, 229, 35, 26, 132, C_ROW);
	canvas_fill(c, 233, 38, 18, 6, C_DIM);
	canvas_fill(c, 233, 158, 18, 6, C_DIM);
	for (int i = 0; i < 4; ++i) {
		const int bx = (i & 1) ? 262 : 164, by = i < 2 ? 18 : 98, w = 54, h = 46;
		const float opt = aero_tire_optimum(d->tireType), win = aero_tire_window(d->tireType);
		const float t = car->tireTemp[i];
		const uint16_t tc = t < opt - 0.6f * win ? C_CYAN : t > opt + 0.8f * win ? C_ACCENT :
			t > opt + 0.4f * win ? C_YELLOW : C_GREEN;
		const float p = car->tirePressure[i];
		const float b = car->brakeTemp[i];
		canvas_fill(c, bx, by, w, h, tc);
		canvas_fill(c, bx + 2, by + 2, w - 4, h - 4, C_ROW);
		snprintf(buf, sizeof(buf), "%dC", (int)t);
		canvas_text(c, bx + 5, by + 5, 1, tc, buf);
		snprintf(buf, sizeof(buf), "%d%%", (int)(p * 100.0f + 0.5f));
		canvas_text(c, bx + 5, by + 16, 1, p < 0.5f ? C_ACCENT : p < 0.9f ? C_YELLOW : C_TEXT, buf);
		snprintf(buf, sizeof(buf), "D%d", (int)b);
		canvas_text(c, bx + 5, by + 29, 1, b > 600.0f ? C_ACCENT : b > 350.0f ? C_YELLOW : C_DIM, buf);
		/* The corner's own bent-ness, a thin bar under the box. */
		canvas_fill(c, bx, by + h + 2, (int)((float)w * (1.0f - clampf(car->damage[i], 0.0f, 1.0f))), 3,
			health_colour(1.0f - car->damage[i]));
	}
	canvas_text(c, 164, 156, 1, C_DIM, "Pneu/pression/frein");
	snprintf(buf, sizeof(buf), "Pneus %s", tire_name(d->tireType));
	canvas_text(c, 164, 168, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Vitesse %d km/h", (int)(car->speed * 3.6f));
	canvas_text(c, 164, 180, 1, C_TEXT, buf);
	if (car->gear == 0)
		snprintf(buf, sizeof(buf), "Rapport R");
	else
		snprintf(buf, sizeof(buf), "Rapport %d/%d", car->gear, d->gearCount);
	canvas_text(c, 164, 192, 1, C_TEXT, buf);
}

static void draw_hud(F3DSCanvas *c, const F3DSApp *app)
{
	const int page = app->lower.page;
	if (page == LS_PAGE_MAP) {
		draw_map_page(c, app);
	} else if (page == LS_PAGE_GAUGES) {
		draw_gauges(c, app);
	} else {
		canvas_fill(c, 0, 0, CANVAS_W, CANVAS_H, C_BG);
		if (page == LS_PAGE_CAR)
			draw_car_page(c, app);
		else if (page == LS_PAGE_RACE)
			draw_race_page(c, app);
		else
			draw_copilot_page(c, app);
	}
	draw_tabs(c, app);
	if ((page == LS_PAGE_MAP || page == LS_PAGE_GAUGES) && app->regionBanner > 0.0f && app->regionNow >= 0 &&
	    app->regionNow < app->regions.count) {
		char name[40];
		snprintf(name, sizeof(name), "%.36s", app->regions.region[app->regionNow].name);
		const int w = (int)strlen(name) * 8;
		canvas_fill(c, (CANVAS_W - w) / 2 - 6, 24, w + 12, 16, C_BLACK);
		canvas_text(c, (CANVAS_W - w) / 2, 28, 1, C_TEXT, name);
	}
}

static void progression_row(const void *ctx, int row, char *out, int size)
{
	static const char *items[PROG_COUNT] = { "Continuer la progression", "Nouvelle progression", "Retour" };
	(void)ctx;
	snprintf(out, size, "%s", items[row]);
}

static void draw_progression(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Mode Progression", "A : valider   B : retour");
	list(c, PROG_COUNT, app->selected, PROG_COUNT, progression_row, NULL);
	canvas_text(c, 18, 100, 1, C_TEXT, app->careerSave ? "Une progression est sauvegardée" : "Aucune progression sauvegardée");
	canvas_text(c, 18, 116, 1, C_DIM, "Ile, garage, argent et épaves");
	canvas_text(c, 18, 128, 1, C_DIM, "sont dans la sauvegarde.");
	canvas_text(c, 18, 148, 1, C_DIM, "Gagnez des courses, retrouvez des");
	canvas_text(c, 18, 160, 1, C_DIM, "épaves, achetez et améliorez.");
}

static void career_row(const void *ctx, int row, char *out, int size)
{
	static const char *items[CAREER_COUNT] = { "Sortir du garage", "Course", "Classements", "Événements", "Voitures et atelier", "Concession", "Réparer",
		"Sauvegarder", "Quitter la progression" };
	const F3DSApp *app = ctx;
	if (row == CAREER_REPAIR)
		snprintf(out, size, "Réparer : %d ¥", career_repair_cost(&app->car));
	else if (row == CAREER_SAVE)
		snprintf(out, size, "Sauvegarder%s", app->careerDirty ? " *" : "");
	else
		snprintf(out, size, "%s", items[row]);
}

static void draw_career(F3DSCanvas *c, const F3DSApp *app)
{
	char title[64] = "Garage";
	if (app->garageAt >= 0 && app->garageAt < app->world.garageCount)
		snprintf(title, sizeof(title), "Garage - %.28s", app->world.sites[app->world.garage[app->garageAt].site].name);
	frame(c, title, "A : valider");
	money_line(c, app, 12);
	list(c, CAREER_COUNT, app->selected, CAREER_COUNT, career_row, app);
	char buf[64];
	int owned = 0;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		owned += career_owns(&app->career, i) ? 1 : 0;
	snprintf(buf, sizeof(buf), "%.20s - %d courses, %d victoires", catalog_info(app->garage.selected)->name,
		(int)app->career.d.races, (int)app->career.d.wins);
	canvas_text(c, 18, 178, 1, C_TEXT, buf);
	snprintf(buf, sizeof(buf), "Voitures : %d/%d   Epaves : %d", owned, F3DS_CAR_COUNT, (int)app->career.d.wreckCount);
	canvas_text(c, 18, 191, 1, C_DIM, buf);
	snprintf(buf, sizeof(buf), "Ile %u - %d km", (unsigned)app->career.d.seed, (int)app->career.d.islandKm);
	canvas_text(c, 18, 204, 1, C_DIM, buf);
}

/* ------------------------------------------------------------- events -- */

static void event_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	const F3DSEventData *ev = &app->career.ev;
	const uint32_t seed = app->career.d.seed;
	if (row < EVENT_SLOTS) {
		F3DSChallenge ch;
		events_challenge(seed, ev, row, &ch);
		const float have = ev->progress[row];
		char what[24];
		switch (ch.kind) {
		case EV_DISTANCE: snprintf(what, sizeof(what), "Rouler %d km", (int)ch.target); break;
		case EV_TOPSPEED: snprintf(what, sizeof(what), "Atteindre %d km/h", (int)ch.target); break;
		case EV_WINS: snprintf(what, sizeof(what), "Gagner %d courses", (int)ch.target); break;
		case EV_FINISH: snprintf(what, sizeof(what), "Finir %d courses", (int)ch.target); break;
		default: snprintf(what, sizeof(what), "Trouver %d épaves", (int)ch.target); break;
		}
		if (events_claimed(ev, row))
			snprintf(out, size, "%s%s  fait", row < EVENT_DAILY ? "" : "Sem. ", what);
		else if (events_done(ev, seed, row))
			snprintf(out, size, "%s%s  A : +%d", row < EVENT_DAILY ? "" : "Sem. ", what, ch.reward);
		else if (ch.kind == EV_DISTANCE)
			snprintf(out, size, "%s%s  %.1f/%d", row < EVENT_DAILY ? "" : "Sem. ", what, have, (int)ch.target);
		else
			snprintf(out, size, "%s%s  %d/%d", row < EVENT_DAILY ? "" : "Sem. ", what, (int)have, (int)ch.target);
	} else if (row < EVROW_SPECIAL) {
		const int tier = row - EVROW_CHAMP;
		const F3DSChampInfo *info = events_champ(tier);
		if (ev->round[tier] >= EVENT_ROUNDS)
			snprintf(out, size, "%s  %d pts  %s", info->name, (int)ev->points[tier],
				ev->points[tier] >= info->need ? "titre !" : "à refaire");
		else
			snprintf(out, size, "%s  manche %d/%d  %d/%d pts", info->name, (int)ev->round[tier] + 1, EVENT_ROUNDS,
				(int)ev->points[tier], info->need);
	} else if (row == EVROW_SPECIAL) {
		if (ev->specialDone)
			snprintf(out, size, "Spéciale de la semaine : gagnée");
		else
			snprintf(out, size, "Spéciale %s  +%d", events_special_hour_name(app->special.hour), app->special.reward);
	} else {
		snprintf(out, size, "Retour");
	}
}

static void draw_events(F3DSCanvas *c, const F3DSApp *app)
{
	const int day = calendar_day(app->career.ev.clock);
	char title[48];
	snprintf(title, sizeof(title), "Événements - jour %d, %s", day + 1, calendar_season_name(calendar_season(day)));
	frame(c, title, "A : valider   Y : guider");
	list(c, EVROW_COUNT, app->selected, 10, event_row, app);
	char buf[64] = "";
	const int row = app->selected;
	if (row < EVENT_DAILY)
		snprintf(buf, sizeof(buf), "Défi du jour : A = prime");
	else if (row < EVENT_SLOTS)
		snprintf(buf, sizeof(buf), "Défi de la semaine");
	else if (row < EVROW_SPECIAL)
		snprintf(buf, sizeof(buf), "%d rivaux, titre à %d pts : +%d ¥", events_champ(row - EVROW_CHAMP)->opponents,
			events_champ(row - EVROW_CHAMP)->need, events_champ(row - EVROW_CHAMP)->money);
	else if (row == EVROW_SPECIAL)
		snprintf(buf, sizeof(buf), "PI max %d%s, %d rivaux", app->special.piMax, app->special.rain ? ", pluie" : "",
			app->special.opponents);
	canvas_text(c, 18, 194, 1, C_CYAN, buf);
	canvas_text(c, 18, 208, 1, C_DIM, "Les gagnants de coupe : prix en plus");
}

static void starter_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (row < 3)
		snprintf(out, size, "%-20.20s %.0f kW", catalog_info(app->starter[row])->name,
			vehicle_peak_power_kw(&app->garage.def[app->starter[row]]));
	else
		snprintf(out, size, "Retour");
}

static void draw_starter(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Votre première voiture", "A : choisir   B : retour");
	list(c, 4, app->selected, 4, starter_row, app);
	if (app->selected < 3) {
		const int car = app->starter[app->selected];
		const F3DSVehicleDef *d = &app->garage.def[car];
		char buf[64];
		canvas_text(c, 18, 112, 1, C_CYAN, catalog_info(car)->summary);
		snprintf(buf, sizeof(buf), "%.0f kW   %.0f kg", vehicle_peak_power_kw(d), d->mass);
		canvas_text(c, 18, 128, 1, C_TEXT, buf);
	}
	canvas_text(c, 18, 156, 1, C_DIM, "Offerte, avec 1000 ¥ pour débuter.");
	canvas_text(c, 18, 168, 1, C_DIM, "Les autres : achat ou épaves.");
}

static void shop_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	int rows[F3DS_CAR_COUNT];
	const int n = app_shop_rows(app, rows);
	if (row < n)
		snprintf(out, size, "%-20.20s %d ¥", catalog_info(rows[row])->name, career_car_price(rows[row]));
	else
		snprintf(out, size, "Retour");
}

static void draw_shop(F3DSCanvas *c, const F3DSApp *app)
{
	int rows[F3DS_CAR_COUNT];
	const int n = app_shop_rows(app, rows);
	frame(c, "Concession", "A : acheter   B : retour");
	money_line(c, app, 12);
	list(c, n + 1, app->selected, CAR_ROWS, shop_row, app);
	if (app->selected < n) {
		const int car = rows[app->selected];
		const F3DSVehicleDef *d = &app->garage.def[car];
		char buf[64];
		canvas_text(c, 18, 124, 1, C_CYAN, catalog_info(car)->summary);
		snprintf(buf, sizeof(buf), "%.0f kW   %.0f kg", vehicle_peak_power_kw(d), d->mass);
		canvas_text(c, 18, 142, 1, C_TEXT, buf);
	} else if (n == 0) {
		canvas_text(c, 18, 124, 1, C_GREEN, "Toutes les voitures sont à vous !");
	}
}

static void engine_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	if (row >= F3DS_CAR_COUNT) {
		snprintf(out, size, "Retour");
		return;
	}
	char lab[40];
	catalog_engine_label(row, lab, sizeof(lab));
	const char *mark = "";
	char tail[16] = "";
	if (row == app->garage.engine[app->garage.selected])
		mark = " *";
	else if (app->career.active && !career_owns_engine(&app->career, row))
		snprintf(tail, sizeof(tail), " %d", career_engine_price(row));
	snprintf(out, size, "%-26.26s%s%s", lab, mark, tail);
}

static void board_row(const void *ctx, int row, char *out, int size)
{
	const F3DSApp *app = ctx;
	int rows[BOARD_ROWS];
	const int n = app_board_rows(app, rows);
	if (row >= n) {
		snprintf(out, size, "Retour");
		return;
	}
	const F3DSCourse *course = &app->courses.course[rows[row]];
	const F3DSRecord *best = records_find(&app->records, course->key);
	F3DSRankEntry field[RANK_MAX];
	int rank;
	const int count = course_ranking(course, best && course->kind != COURSE_DRIFT ? best->best : -1.0f, field, &rank);
	char place[16];
	if (rank > 0)
		snprintf(place, sizeof(place), "%d/%d", rank % 100, count % 10);
	else
		snprintf(place, sizeof(place), "--");
	if (course->kind == COURSE_DRIFT) {
		if (best)
			snprintf(place, sizeof(place), "%dp", (int)drift_score_from_record(best->best) % 100000);
		else
			snprintf(place, sizeof(place), "--");
	}
	snprintf(out, size, "%c %.12s>%.8s %3.1fkm %s", course_kind_name(course->kind)[0], course->startName,
		course->endName, course->length / 1000.0f, place);
}

static void draw_board(F3DSCanvas *c, const F3DSApp *app)
{
	char title[64] = "Classements";
	if (app->garageAt >= 0 && app->garageAt < app->world.garageCount)
		snprintf(title, sizeof(title), "Classements - %.20s",
			app->world.sites[app->world.garage[app->garageAt].site].name);
	frame(c, title, "A : courir   B : retour");
	int rows[BOARD_ROWS];
	const int n = app_board_rows(app, rows);
	list(c, n + 1, app->selected, 6, board_row, app);
	if (app->selected >= n)
		return;
	const F3DSCourse *course = &app->courses.course[rows[app->selected]];
	const F3DSRecord *best = records_find(&app->records, course->key);
	if (course->kind == COURSE_DRIFT) {
		char buf[48];
		if (best)
			snprintf(buf, sizeof(buf), "Record : %d points", (int)drift_score_from_record(best->best));
		else
			snprintf(buf, sizeof(buf), "Pas encore de score : glissez !");
		canvas_text(c, 18, 134, 1, best ? C_YELLOW : C_CYAN, buf);
		return;
	}
	F3DSRankEntry field[RANK_MAX];
	int rank;
	const int count = course_ranking(course, best ? best->best : -1.0f, field, &rank);
	for (int i = 0; i < count; ++i) {
		char t[16], buf[48];
		format_time(t, sizeof(t), field[i].time);
		snprintf(buf, sizeof(buf), "%d. %-8.8s %s", i + 1, field[i].name, t);
		canvas_text(c, 18, 134 + i * 11, 1, field[i].player ? C_YELLOW : C_DIM, buf);
	}
	if (rank == 0)
		canvas_text(c, 18, 134 + count * 11, 1, C_CYAN, "Pas encore de temps : courez !");
}

static void draw_dyno(F3DSCanvas *c, const F3DSApp *app)
{
	char title[64];
	snprintf(title, sizeof(title), "Banc - %.20s", catalog_info(app->garage.selected)->name);
	frame(c, title, "A ou B : retour");
	const F3DSVehicleDef *d = &app->garage.def[app->garage.selected];
	enum { N = 64, GX = 34, GY = 52, GW = 268, GH = 128 };
	float rpm[N], tq[N], kw[N];
	int pt, pp;
	vehicle_power_curve(d, N, rpm, tq, kw, &pt, &pp);
	const float tMax = fmaxf(tq[pt] * 1.1f, 1.0f), kMax = fmaxf(kw[pp] * 1.1f, 1.0f);
	canvas_fill(c, GX, GY, GW, GH, C_ROW);
	for (int i = 1; i < 4; i++) {
		canvas_fill(c, GX, GY + GH * i / 4, GW, 1, C_LINE);
		canvas_fill(c, GX + GW * i / 4, GY, 1, GH, C_LINE);
	}
	for (int i = 1; i < N; i++) {
		const float x0 = GX + GW * (float)(i - 1) / (N - 1), x1 = GX + GW * (float)i / (N - 1);
		canvas_line(c, x0, GY + GH * (1.0f - tq[i - 1] / tMax), x1, GY + GH * (1.0f - tq[i] / tMax), 1, C_YELLOW);
		canvas_line(c, x0, GY + GH * (1.0f - kw[i - 1] / kMax), x1, GY + GH * (1.0f - kw[i] / kMax), 1, C_CYAN);
	}
	canvas_disc(c, GX + GW * (float)pp / (N - 1), GY + GH * (1.0f - kw[pp] / kMax), 2.5f, C_TEXT);
	canvas_disc(c, GX + GW * (float)pt / (N - 1), GY + GH * (1.0f - tq[pt] / tMax), 2.5f, C_TEXT);
	char buf[80];
	snprintf(buf, sizeof(buf), "%.0f kW à %.0f tr/min", kw[pp], rpm[pp]);
	canvas_text(c, 18, 32, 1, C_CYAN, buf);
	snprintf(buf, sizeof(buf), "%.0f Nm à %.0f", tq[pt], rpm[pt]);
	canvas_text(c, 190, 32, 1, C_YELLOW, buf);
	snprintf(buf, sizeof(buf), "%.0f", rpm[0]);
	canvas_text(c, GX, GY + GH + 4, 1, C_DIM, buf);
	snprintf(buf, sizeof(buf), "%.0f tr/min", rpm[N - 1]);
	canvas_text(c, GX + GW - 88, GY + GH + 4, 1, C_DIM, buf);
	char eng[48];
	catalog_engine_label(app->garage.engine[app->garage.selected], eng, sizeof(eng));
	canvas_text(c, 18, 194, 1, C_TEXT, eng);
}

static void draw_engines(F3DSCanvas *c, const F3DSApp *app)
{
	frame(c, "Changer de moteur", "A : monter   B : retour");
	if (app->career.active)
		money_line(c, app, 12);
	list(c, F3DS_CAR_COUNT + 1, app->selected, LIST_ROWS, engine_row, app);
	if (app->selected < F3DS_CAR_COUNT) {
		F3DSEngineInfo e;
		catalog_engine_info(app->selected, &e);
		char buf[64];
		snprintf(buf, sizeof(buf), "%.0f kW  %.0f Nm  %.0f kg  %.0f tr/min", e.peakKw, e.torque, e.mass, e.maxRpm);
		canvas_text(c, 18, 196, 1, C_CYAN, buf);
		canvas_text(c, 18, 209, 1, C_DIM, "R : faire monter en régime");
	}
}

static void draw_confirm_leave(F3DSCanvas *c)
{
	frame(c, "Quitter la progression ?", "A : quitter   B : retour");
	canvas_text(c, 18, 70, 1, C_YELLOW, "Changements non sauvegardés.");
	canvas_text(c, 18, 84, 1, C_YELLOW, "Ils seront perdus.");
	canvas_text(c, 18, 110, 1, C_TEXT, "Pour les garder : B, puis");
	canvas_text(c, 18, 124, 1, C_TEXT, "Sauvegarder.");
}

void screens_draw(F3DSCanvas *c, const F3DSApp *app)
{
	if (app->mapVisible) {
		draw_map(c, app);
		return;
	}
	switch (app->screen) {
	case F3DS_SCREEN_MAIN: draw_main(c, app); break;
	case F3DS_SCREEN_CARS: draw_cars(c, app); break;
	case F3DS_SCREEN_WORKSHOP: draw_workshop(c, app); break;
	case F3DS_SCREEN_WORKSHOP_PAGE: draw_workshop_page(c, app); break;
	case F3DS_SCREEN_MODELS: draw_models(c, app); break;
	case F3DS_SCREEN_WHEELS: draw_wheels(c, app); break;
	case F3DS_SCREEN_DRIVE: draw_hud(c, app); break;
	case F3DS_SCREEN_PAUSE: draw_pause(c, app); break;
	case F3DS_SCREEN_PHOTO: draw_photo(c, app); break;
	case F3DS_SCREEN_SETTINGS: draw_settings(c, app); break;
	case F3DS_SCREEN_AIDS: draw_aids(c, app); break;
	case F3DS_SCREEN_PROGRESSION: draw_progression(c, app); break;
	case F3DS_SCREEN_CAREER: draw_career(c, app); break;
	case F3DS_SCREEN_STARTER: draw_starter(c, app); break;
	case F3DS_SCREEN_SHOP: draw_shop(c, app); break;
	case F3DS_SCREEN_ENGINES: draw_engines(c, app); break;
	case F3DS_SCREEN_DYNO: draw_dyno(c, app); break;
	case F3DS_SCREEN_BOARD: draw_board(c, app); break;
	case F3DS_SCREEN_EVENTS: draw_events(c, app); break;
	case F3DS_SCREEN_CONFIRM_LEAVE: draw_confirm_leave(c); break;
	case F3DS_SCREEN_TRAVEL: draw_travel(c, app); break;
	case F3DS_SCREEN_ISLAND: draw_island(c, app); break;
	case F3DS_SCREEN_RACE_MENU: draw_race_menu(c, app); break;
	case F3DS_SCREEN_RACE_RESULT: draw_race_result(c, app); break;
	case F3DS_SCREEN_CONFIRM_QUIT:
		frame(c, "Quitter ?", "A : quitter   B : retour");
		canvas_text(c, 18, 70, 1, C_YELLOW, "Le garage Libre a des changements");
		canvas_text(c, 18, 84, 1, C_YELLOW, "non sauvegardés.");
		canvas_text(c, 18, 110, 1, C_TEXT, "Pour les garder : B, Mode Libre,");
		canvas_text(c, 18, 124, 1, C_TEXT, "puis Sauvegarder le garage.");
		break;
	default: break;
	}
	if (app->message[0]) {
		canvas_fill(c, 0, 204, CANVAS_W, 16, C_SELECT);
		canvas_text(c, 8, 208, 1, C_TEXT, app->message);
	}
}
