#include "test.h"
#include <math.h>
#include "lowerscreen.h"

static F3DSLsEvent tap(F3DSLowerScreen *ls, int x, int y, float car[3])
{
	F3DSLsTouch t = { true, true, x, y, 0.016f };
	lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
	t.down = false;
	for (int i = 0; i < 3; ++i)
		lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
	t.held = false;
	return lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
}

static void drag(F3DSLowerScreen *ls, int x0, int y0, int x1, int y1, float car[3])
{
	F3DSLsTouch t = { true, true, x0, y0, 0.016f };
	lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
	t.down = false;
	for (int i = 1; i <= 10; ++i) {
		t.x = x0 + (x1 - x0) * i / 10;
		t.y = y0 + (y1 - y0) * i / 10;
		lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
	}
	t.held = false;
	lowerscreen_touch(ls, &t, car[0], car[1], car[2], 8.0f);
}

void test_lowerscreen(void)
{
	F3DSLowerScreen ls;
	lowerscreen_init(&ls);
	float car[3] = { 100.0f, 200.0f, 0.0f };
	CHECK(ls.page == LS_PAGE_GAUGES && ls.follow && ls.filters == LS_FILTER_ALL);

	/* Tabs. */
	CHECK(tap(&ls, 20, 232, car).type == LS_EV_PAGE && ls.page == LS_PAGE_MAP);
	CHECK(tap(&ls, 300, 232, car).type == LS_EV_PAGE && ls.page == LS_PAGE_COPILOT);
	CHECK(tap(&ls, 300, 232, car).type == LS_EV_NONE);
	CHECK(tap(&ls, 170, 232, car).type == LS_EV_PAGE && ls.page == LS_PAGE_RACE);
	CHECK(lowerscreen_page_name(LS_PAGE_COPILOT)[0] != 0 && lowerscreen_page_name(9)[0] == 0);

	/* Swipes turn the pages, on the map they do not. */
	drag(&ls, 250, 100, 120, 105, car);
	CHECK(ls.page == LS_PAGE_COPILOT);
	drag(&ls, 100, 100, 250, 100, car);
	CHECK(ls.page == LS_PAGE_RACE);
	drag(&ls, 100, 100, 100, 180, car);
	CHECK(ls.page == LS_PAGE_RACE);

	/* The co-driver's voice toggles with a tap on its page. */
	ls.page = LS_PAGE_COPILOT;
	CHECK(tap(&ls, 150, 100, car).type == LS_EV_VOICE && !ls.voice);
	CHECK(tap(&ls, 150, 100, car).type == LS_EV_VOICE && ls.voice);

	/* Map: transform round trip, north up and heading up. */
	ls.page = LS_PAGE_MAP;
	for (int turned = 0; turned < 2; ++turned) {
		ls.headingUp = turned != 0;
		const float yaw = 0.9f;
		float wx, wz, sx, sy;
		lowerscreen_to_world(&ls, 100.0f, 200.0f, yaw, 3.0f, 200.0f, 60.0f, &wx, &wz);
		lowerscreen_to_screen(&ls, 100.0f, 200.0f, yaw, 3.0f, wx, wz, &sx, &sy);
		CHECKF(fabsf(sx - 200.0f) < 0.01f && fabsf(sy - 60.0f) < 0.01f, "%f %f", sx, sy);
		/* The centre of the map is the car. */
		lowerscreen_to_world(&ls, 100.0f, 200.0f, yaw, 3.0f, LS_MAP_CX, LS_MAP_CY, &wx, &wz);
		CHECK(fabsf(wx - 100.0f) < 0.001f && fabsf(wz - 200.0f) < 0.001f);
	}
	/* North up: a point north of the car is above it; west (-X) is to the right. */
	ls.headingUp = false;
	float sx, sy;
	lowerscreen_to_screen(&ls, 100.0f, 200.0f, 0.0f, 2.0f, 100.0f, 300.0f, &sx, &sy);
	CHECK(sy < LS_MAP_CY && fabsf(sx - LS_MAP_CX) < 0.01f);
	lowerscreen_to_screen(&ls, 100.0f, 200.0f, 0.0f, 2.0f, 50.0f, 200.0f, &sx, &sy);
	CHECK(sx > LS_MAP_CX);
	/* Heading up with the car facing east (+X, yaw 90 deg): what is ahead is up. */
	ls.headingUp = true;
	lowerscreen_to_screen(&ls, 100.0f, 200.0f, 1.5708f, 2.0f, 200.0f, 200.0f, &sx, &sy);
	CHECK(sy < LS_MAP_CY && fabsf(sx - LS_MAP_CX) < 0.1f);

	/* Buttons: zoom, turn, centre. */
	ls.headingUp = false;
	const int zoom0 = ls.zoom;
	int bx, by, bw, bh;
	lowerscreen_button_rect(0, &bx, &by, &bw, &bh);
	tap(&ls, bx + 5, by + 5, car);
	CHECK(ls.zoom == zoom0 + 1);
	for (int i = 0; i < 10; ++i)
		tap(&ls, bx + 5, by + 5, car);
	CHECK(ls.zoom == LS_ZOOMS - 1);
	lowerscreen_button_rect(1, &bx, &by, &bw, &bh);
	for (int i = 0; i < 10; ++i)
		tap(&ls, bx + 5, by + 5, car);
	CHECK(ls.zoom == 0);
	lowerscreen_button_rect(2, &bx, &by, &bw, &bh);
	tap(&ls, bx + 5, by + 5, car);
	CHECK(ls.headingUp);
	ls.headingUp = false;
	ls.zoom = 2;

	/* Dragging moves the map by the same distance as the stylus, and stops following. */
	ls.follow = true;
	drag(&ls, 100, 100, 140, 100, car);
	CHECK(!ls.follow);
	{
		const float mpp = 8.0f / lowerscreen_zoom_factor(&ls);
		/* The ground follows the stylus: dragging right moves the centre towards +X. */
		CHECKF(fabsf(ls.panX - (100.0f + 40.0f * mpp)) < 0.5f && fabsf(ls.panZ - 200.0f) < 0.5f, "pan %f %f", ls.panX, ls.panZ);
	}
	lowerscreen_button_rect(3, &bx, &by, &bw, &bh);
	tap(&ls, bx + 5, by + 5, car);
	CHECK(ls.follow);

	/* A tap marks a place, a second tap on it sends the navigation. */
	ls.pickSet = false;
	F3DSLsEvent ev = tap(&ls, 200, 150, car);
	CHECK(ev.type == LS_EV_PICK && ls.pickSet);
	float wx, wz;
	lowerscreen_to_world(&ls, 100.0f, 200.0f, 0.0f, 8.0f / lowerscreen_zoom_factor(&ls), 200.0f, 150.0f, &wx, &wz);
	CHECK(fabsf(ev.x - wx) < 0.01f && fabsf(ev.z - wz) < 0.01f);
	ev = tap(&ls, 204, 152, car);
	CHECK(ev.type == LS_EV_GPS && !ls.pickSet && fabsf(ev.x - wx) < 0.01f);
	/* Far from the mark: a new mark instead. */
	tap(&ls, 200, 150, car);
	ev = tap(&ls, 60, 60, car);
	CHECK(ev.type == LS_EV_PICK && ls.pickSet);

	/* Filters toggle; touches on them do not mark a place. */
	int cx, cy, cw, ch;
	lowerscreen_chip_rect(2, &cx, &cy, &cw, &ch);
	ls.pickSet = false;
	ev = tap(&ls, cx + 3, cy + 3, car);
	CHECK(ev.type == LS_EV_NONE && !ls.pickSet && !(ls.filters & LS_FILTER_WRECK));
	tap(&ls, cx + 3, cy + 3, car);
	CHECK(ls.filters == LS_FILTER_ALL);

	/* A long press is not a tap. */
	{
		F3DSLsTouch t = { true, true, 200, 150, 0.5f };
		lowerscreen_touch(&ls, &t, car[0], car[1], car[2], 8.0f);
		t.down = false;
		lowerscreen_touch(&ls, &t, car[0], car[1], car[2], 8.0f);
		lowerscreen_touch(&ls, &t, car[0], car[1], car[2], 8.0f);
		t.held = false;
		ls.pickSet = false;
		CHECK(lowerscreen_touch(&ls, &t, car[0], car[1], car[2], 8.0f).type == LS_EV_NONE);
	}
	/* Touches that begin on the tabs never act on the map. */
	ls.pickSet = false;
	drag(&ls, 100, 225, 100, 120, car);
	CHECK(!ls.pickSet && ls.page == LS_PAGE_MAP && ls.follow);
}
