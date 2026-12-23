/* Forza3DS - the lower screen while driving: five pages (map, gauges, car
 * state, race, co-driver) changed with the tabs or a swipe, and a map that can be zoomed,
 * turned and dragged with the stylus. Hardware independent: the drawing is in
 * screens.c, this holds the state and the touch logic. */
#ifndef F3DS_LOWERSCREEN_H
#define F3DS_LOWERSCREEN_H

#include "common.h"

enum { LS_PAGE_MAP = 0, LS_PAGE_GAUGES, LS_PAGE_CAR, LS_PAGE_RACE, LS_PAGE_COPILOT, LS_PAGE_COUNT };

/* Layout of the 320x240 screen. */
#define LS_TAB_Y 225
#define LS_TAB_H 15
#define LS_MAP_CX 160.0f
#define LS_MAP_CY 112.0f
#define LS_BTN_X 288
#define LS_BTN_SIZE 26
#define LS_BTN_STEP 30
#define LS_BTN_Y0 30
#define LS_CHIP_Y 4
#define LS_CHIP_W 26
#define LS_CHIP_H 18

/* Point classes of the map that can be hidden. */
enum {
	LS_FILTER_GARAGE = 1 << 0,
	LS_FILTER_STATION = 1 << 1,
	LS_FILTER_WRECK = 1 << 2,
	LS_FILTER_RAMP = 1 << 3,
	LS_FILTER_SITE = 1 << 4,
	LS_FILTER_ALL = 31
};
#define LS_FILTER_COUNT 5

#define LS_ZOOMS 7

typedef enum {
	LS_EV_NONE = 0,
	LS_EV_PAGE,       /* page changed (ls->page) */
	LS_EV_PICK,       /* a place was marked on the map (world x, z) */
	LS_EV_GPS,        /* the same place touched again: send the navigation there */
	LS_EV_VOICE       /* the co-driver's voice was switched (ls->voice) */
} F3DSLsEventType;

typedef struct {
	F3DSLsEventType type;
	float x, z;
} F3DSLsEvent;

typedef struct {
	bool down, held;  /* pressed this frame / touching now */
	int x, y;
	float dt;
} F3DSLsTouch;

typedef struct {
	int page;
	int zoom;            /* index of LS_ZOOMS */
	bool headingUp;      /* the map turns with the car, else north is up */
	bool follow;         /* centred on the car, else on pan */
	float panX, panZ;    /* world point at the centre of the map when not following */
	unsigned filters;    /* LS_FILTER_* shown */
	bool voice;          /* the co-driver speaks */
	bool pickSet;        /* a place is marked, waiting for the second touch */
	float pickX, pickZ;
	/* Touch tracking. */
	bool touching;
	int startX, startY, lastX, lastY;
	float time;
	bool moved;
	bool onMap;          /* the touch began on the map surface */
} F3DSLowerScreen;

void lowerscreen_init(F3DSLowerScreen *ls);
/* Screen pixels per map picture pixel at the current zoom. */
float lowerscreen_zoom_factor(const F3DSLowerScreen *ls);
/* World point at the screen position (sx, sy) of the map surface, and back. */
void lowerscreen_to_world(const F3DSLowerScreen *ls, float carX, float carZ, float carYaw,
	float metresPerPx, float sx, float sy, float *wx, float *wz);
void lowerscreen_to_screen(const F3DSLowerScreen *ls, float carX, float carZ, float carYaw,
	float metresPerPx, float wx, float wz, float *sx, float *sy);
/* Handles one frame of stylus input. imageMetres is the size of a pixel of
 * the map picture in metres. Returns the event it caused, if any. */
F3DSLsEvent lowerscreen_touch(F3DSLowerScreen *ls, const F3DSLsTouch *t, float carX, float carZ,
	float carYaw, float imageMetres);
/* Screen rectangle of a map button (0 zoom in, 1 zoom out, 2 turn, 3 centre) or
 * of a filter chip. */
void lowerscreen_button_rect(int index, int *x, int *y, int *w, int *h);
void lowerscreen_chip_rect(int index, int *x, int *y, int *w, int *h);
const char *lowerscreen_page_name(int page);

#endif
