#include "lowerscreen.h"
#include <stdlib.h>
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static const float k_zoom[LS_ZOOMS] = { 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };

void lowerscreen_init(F3DSLowerScreen *ls)
{
	memset(ls, 0, sizeof *ls);
	ls->page = LS_PAGE_GAUGES;
	ls->zoom = 4;
	ls->headingUp = true;
	ls->follow = true;
	ls->filters = LS_FILTER_ALL;
	ls->voice = true;
}

float lowerscreen_zoom_factor(const F3DSLowerScreen *ls)
{
	return k_zoom[clampi(ls->zoom, 0, LS_ZOOMS - 1)];
}

const char *lowerscreen_page_name(int page)
{
	static const char *names[LS_PAGE_COUNT] = { "Carte", "Compteur", "Voiture", "Course", "Copilote" };
	return page >= 0 && page < LS_PAGE_COUNT ? names[page] : "";
}

void lowerscreen_button_rect(int index, int *x, int *y, int *w, int *h)
{
	*x = LS_BTN_X;
	*y = LS_BTN_Y0 + index * LS_BTN_STEP;
	*w = *h = LS_BTN_SIZE;
}

void lowerscreen_chip_rect(int index, int *x, int *y, int *w, int *h)
{
	*x = 4 + index * (LS_CHIP_W + 3);
	*y = LS_CHIP_Y;
	*w = LS_CHIP_W;
	*h = LS_CHIP_H;
}

static bool inside(int px, int py, int x, int y, int w, int h)
{
	return px >= x && py >= y && px < x + w && py < y + h;
}

/* The screen right and up as world directions: north (+Z) is up and +X to the
 * left when the map is not turned; turned, the car's heading is up. */
static void axes(const F3DSLowerScreen *ls, float yaw, float *rx, float *rz, float *ux, float *uz)
{
	const float h = ls->headingUp ? yaw : 0.0f;
	*ux = sinf(h);
	*uz = cosf(h);
	*rx = -cosf(h);
	*rz = sinf(h);
}

void lowerscreen_to_world(const F3DSLowerScreen *ls, float carX, float carZ, float carYaw,
	float metresPerPx, float sx, float sy, float *wx, float *wz)
{
	float rx, rz, ux, uz;
	axes(ls, carYaw, &rx, &rz, &ux, &uz);
	const float cx = ls->follow ? carX : ls->panX, cz = ls->follow ? carZ : ls->panZ;
	const float right = (sx - LS_MAP_CX) * metresPerPx, up = (LS_MAP_CY - sy) * metresPerPx;
	*wx = cx + rx * right + ux * up;
	*wz = cz + rz * right + uz * up;
}

void lowerscreen_to_screen(const F3DSLowerScreen *ls, float carX, float carZ, float carYaw,
	float metresPerPx, float wx, float wz, float *sx, float *sy)
{
	float rx, rz, ux, uz;
	axes(ls, carYaw, &rx, &rz, &ux, &uz);
	const float cx = ls->follow ? carX : ls->panX, cz = ls->follow ? carZ : ls->panZ;
	const float dx = wx - cx, dz = wz - cz;
	*sx = LS_MAP_CX + (dx * rx + dz * rz) / metresPerPx;
	*sy = LS_MAP_CY - (dx * ux + dz * uz) / metresPerPx;
}

static bool on_buttons(int x, int y)
{
	for (int i = 0; i < 4; ++i) {
		int bx, by, bw, bh;
		lowerscreen_button_rect(i, &bx, &by, &bw, &bh);
		if (inside(x, y, bx - 2, by - 2, bw + 4, bh + 4))
			return true;
	}
	return false;
}

static bool on_chips(int x, int y)
{
	return y < LS_CHIP_Y + LS_CHIP_H + 4 && x < 4 + LS_FILTER_COUNT * (LS_CHIP_W + 3);
}

F3DSLsEvent lowerscreen_touch(F3DSLowerScreen *ls, const F3DSLsTouch *t, float carX, float carZ,
	float carYaw, float imageMetres)
{
	F3DSLsEvent ev = { LS_EV_NONE, 0.0f, 0.0f };
	const float mpp = imageMetres / lowerscreen_zoom_factor(ls);
	if (t->held && t->down) {
		ls->touching = true;
		ls->startX = ls->lastX = t->x;
		ls->startY = ls->lastY = t->y;
		ls->time = 0.0f;
		ls->moved = false;
		ls->onMap = ls->page == LS_PAGE_MAP && t->y < LS_TAB_Y && !on_buttons(t->x, t->y) && !on_chips(t->x, t->y);
		return ev;
	}
	if (t->held && ls->touching) {
		ls->time += t->dt;
		if (!ls->moved && abs(t->x - ls->startX) + abs(t->y - ls->startY) > 8) {
			/* The drag starts where the stylus went down: no jump. */
			ls->moved = true;
			ls->lastX = ls->startX;
			ls->lastY = ls->startY;
		}
		if (ls->onMap && ls->moved) {
			/* Drag: the ground follows the stylus. */
			if (ls->follow) {
				ls->follow = false;
				ls->panX = carX;
				ls->panZ = carZ;
			}
			float ax, az, bx, bz;
			lowerscreen_to_world(ls, carX, carZ, carYaw, mpp, (float)ls->lastX, (float)ls->lastY, &ax, &az);
			lowerscreen_to_world(ls, carX, carZ, carYaw, mpp, (float)t->x, (float)t->y, &bx, &bz);
			ls->panX += ax - bx;
			ls->panZ += az - bz;
		}
		ls->lastX = t->x;
		ls->lastY = t->y;
		return ev;
	}
	if (t->held || !ls->touching)
		return ev;

	/* Released. */
	ls->touching = false;
	const int x = ls->lastX, y = ls->lastY;
	const int dx = x - ls->startX;
	const bool tap = !ls->moved && ls->time < 0.7f;

	if (ls->startY >= LS_TAB_Y) {
		if (tap && y >= LS_TAB_Y) {
			const int page = clampi(x * LS_PAGE_COUNT / 320, 0, LS_PAGE_COUNT - 1);
			if (page != ls->page) {
				ls->page = page;
				ev.type = LS_EV_PAGE;
			}
		}
		return ev;
	}
	/* A swipe across a page that is not the map turns the page. */
	if (ls->page != LS_PAGE_MAP && ls->moved && abs(dx) > 60 && abs(dx) > 2 * abs(y - ls->startY)) {
		ls->page = clampi(ls->page + (dx < 0 ? 1 : -1), 0, LS_PAGE_COUNT - 1);
		ev.type = LS_EV_PAGE;
		return ev;
	}
	if (!tap)
		return ev;

	if (ls->page == LS_PAGE_COPILOT) {
		ls->voice = !ls->voice;
		ev.type = LS_EV_VOICE;
		return ev;
	}
	if (ls->page != LS_PAGE_MAP)
		return ev;

	for (int i = 0; i < 4; ++i) {
		int bx, by, bw, bh;
		lowerscreen_button_rect(i, &bx, &by, &bw, &bh);
		if (!inside(x, y, bx - 2, by - 2, bw + 4, bh + 4))
			continue;
		if (i == 0)
			ls->zoom = clampi(ls->zoom + 1, 0, LS_ZOOMS - 1);
		else if (i == 1)
			ls->zoom = clampi(ls->zoom - 1, 0, LS_ZOOMS - 1);
		else if (i == 2) {
			/* Turning with the car or north up: the view stays on what it shows. */
			ls->headingUp = !ls->headingUp;
		} else {
			ls->follow = true;
		}
		return ev;
	}
	for (int i = 0; i < LS_FILTER_COUNT; ++i) {
		int cx, cy, cw, ch;
		lowerscreen_chip_rect(i, &cx, &cy, &cw, &ch);
		if (inside(x, y, cx, cy, cw, ch)) {
			ls->filters ^= 1u << i;
			return ev;
		}
	}
	if (!ls->onMap)
		return ev;
	float wx, wz;
	lowerscreen_to_world(ls, carX, carZ, carYaw, mpp, (float)x, (float)y, &wx, &wz);
	if (ls->pickSet) {
		float px, py;
		lowerscreen_to_screen(ls, carX, carZ, carYaw, mpp, ls->pickX, ls->pickZ, &px, &py);
		if (fabsf(px - (float)x) < 16.0f && fabsf(py - (float)y) < 16.0f) {
			ev.type = LS_EV_GPS;
			ev.x = ls->pickX;
			ev.z = ls->pickZ;
			ls->pickSet = false;
			return ev;
		}
	}
	ls->pickSet = true;
	ls->pickX = wx;
	ls->pickZ = wz;
	ev.type = LS_EV_PICK;
	ev.x = wx;
	ev.z = wz;
	return ev;
}
