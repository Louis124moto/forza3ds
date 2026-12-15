#include "test.h"
#include "events.h"
#include "settings.h"
#include "career.h"
#include "save_io.h"
#include "catalog.h"
#include "kit.h"
#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

static void calendar(void)
{
	CHECK(calendar_day(0.0f) == 0 && calendar_day(F3DS_DAY_SECONDS - 1.0f) == 0 && calendar_day(F3DS_DAY_SECONDS) == 1);
	CHECK(calendar_day(-5.0f) == 0);
	CHECK(calendar_week(6) == 0 && calendar_week(7) == 1);
	/* Two weeks a season, four seasons a year. */
	CHECK(calendar_season(0) == SEASON_SPRING && calendar_season(13) == SEASON_SPRING && calendar_season(14) == SEASON_SUMMER);
	CHECK(calendar_season(28) == SEASON_AUTUMN && calendar_season(42) == SEASON_WINTER && calendar_season(56) == SEASON_SPRING);
	CHECK(calendar_year(55) == 0 && calendar_year(56) == 1);
	CHECK(calendar_season_progress(0.0f) == 0.0f);
	const float mid = F3DS_DAY_SECONDS * 7.0f;
	CHECK(fabsf(calendar_season_progress(mid) - 0.5f) < 1e-4f);
	CHECK(calendar_season_progress(F3DS_DAY_SECONDS * 14.0f * 3.0f + 5.0f) < 0.01f);
	for (int s = 0; s < SEASON_COUNT; ++s)
		CHECK(strlen(calendar_season_name(s)) > 3);
}

static void challenges(void)
{
	F3DSEventData e;
	events_init(&e);
	events_advance(&e, 1.0f);
	const uint32_t seed = 777u;
	/* The same island and day always offer the same. */
	for (int slot = 0; slot < EVENT_SLOTS; ++slot) {
		F3DSChallenge a, b;
		events_challenge(seed, &e, slot, &a);
		events_challenge(seed, &e, slot, &b);
		CHECK(a.kind == b.kind && a.target == b.target && a.reward == b.reward);
		CHECK(a.target > 0.0f && a.reward >= 100 && a.reward % 10 == 0 && a.kind >= 0 && a.kind < EV_KINDS);
	}
	/* Other days and other islands differ somewhere. */
	int differ = 0;
	for (int day = 1; day < 30; ++day) {
		F3DSEventData d = e;
		d.day = day;
		for (int slot = 0; slot < EVENT_DAILY; ++slot) {
			F3DSChallenge a, b;
			events_challenge(seed, &e, slot, &a);
			events_challenge(seed, &d, slot, &b);
			differ += a.target != b.target;
		}
	}
	CHECK(differ > 20);
	/* Progress: distance, speed and races feed the challenges of their kind. */
	F3DSChallenge dist, speed, fin;
	events_challenge(seed, &e, 0, &dist);
	events_challenge(seed, &e, 1, &speed);
	events_challenge(seed, &e, 2, &fin);
	CHECK(dist.kind == EV_DISTANCE && speed.kind == EV_TOPSPEED && fin.kind == EV_FINISH);
	CHECK(!events_done(&e, seed, 0));
	events_note_distance(&e, dist.target * 500.0f);
	CHECK(!events_done(&e, seed, 0));
	events_note_distance(&e, dist.target * 500.0f + 1.0f);
	CHECK(events_done(&e, seed, 0));
	events_note_speed(&e, speed.target - 30.0f);
	CHECK(!events_done(&e, seed, 1));
	events_note_speed(&e, speed.target + 1.0f);
	events_note_speed(&e, 20.0f); /* a lower speed never takes it back */
	CHECK(events_done(&e, seed, 1));
	for (int i = 0; i < (int)fin.target; ++i)
		events_note_race(&e, 3, 4);
	CHECK(events_done(&e, seed, 2));
	/* A bad value is ignored. */
	events_note_distance(&e, NAN);
	events_note_distance(&e, -50.0f);
	CHECK(events_valid(&e));
	/* The prize is paid once. */
	CHECK(events_claim(&e, seed, 0) == dist.reward && events_claimed(&e, 0));
	CHECK(events_claim(&e, seed, 0) == 0);
	CHECK(events_claim(&e, seed, 3) == 0); /* not done */
	CHECK(events_claim(&e, seed, 99) == 0);
	/* A new day clears the day's challenges, not the week's. */
	F3DSChallenge wk;
	events_challenge(seed, &e, 3, &wk);
	CHECK(wk.kind == EV_WINS);
	for (int i = 0; i < (int)wk.target; ++i)
		events_note_race(&e, 1, 4);
	CHECK(events_done(&e, seed, 3));
	events_advance(&e, F3DS_DAY_SECONDS);
	CHECK(e.day == 1 && e.progress[0] == 0.0f && !events_claimed(&e, 0) && events_done(&e, seed, 3));
	events_advance(&e, F3DS_DAY_SECONDS * 6.0f);
	CHECK(e.week == 1 && e.progress[3] == 0.0f && !events_done(&e, seed, 3));
	/* Odd weeks ask for finds. */
	F3DSChallenge odd;
	events_challenge(seed, &e, 4, &odd);
	CHECK(odd.kind == EV_WRECKS);
	events_note_wreck(&e);
	CHECK(e.progress[4] == 1.0f);
}

static void championships(void)
{
	F3DSEventData e;
	events_init(&e);
	CHECK(events_race_points(1) == 10 && events_race_points(2) == 7 && events_race_points(6) == 1 &&
		events_race_points(7) == 0 && events_race_points(0) == 0);
	for (int t = 0; t < EVENT_CHAMPS; ++t) {
		const F3DSChampInfo *i = events_champ(t);
		CHECK(i->need <= 10 * EVENT_ROUNDS && i->need > 10 * EVENT_ROUNDS / 2 && i->opponents >= 1 && i->opponents <= RACE_AI_MAX);
		CHECK(i->money > 0 && strlen(i->name) > 4);
		if (t > 0)
			CHECK(i->need > events_champ(t - 1)->need && i->money > events_champ(t - 1)->money && i->level > events_champ(t - 1)->level);
	}
	/* Four wins give every title; the points are kept between rounds. */
	for (int t = 0; t < EVENT_CHAMPS; ++t) {
		for (int r = 0; r < EVENT_ROUNDS - 1; ++r)
			CHECK(events_champ_finish(&e, t, 1) == 1);
		CHECK(e.round[t] == EVENT_ROUNDS - 1 && e.points[t] == 10 * (EVENT_ROUNDS - 1));
		CHECK(events_champ_finish(&e, t, 1) == 2 && (e.titles >> t & 1u));
		CHECK(events_champ_finish(&e, t, 1) == 0); /* the attempt is over */
	}
	CHECK(events_valid(&e));
	/* A poor attempt misses the title and can start again; a second title pays no prize. */
	events_champ_restart(&e, 0);
	CHECK(e.round[0] == 0 && e.points[0] == 0);
	for (int r = 0; r < EVENT_ROUNDS - 1; ++r)
		events_champ_finish(&e, 0, 6);
	CHECK(events_champ_finish(&e, 0, 6) == 3);
	events_champ_restart(&e, 0);
	for (int r = 0; r < EVENT_ROUNDS - 1; ++r)
		events_champ_finish(&e, 0, 1);
	CHECK(events_champ_finish(&e, 0, 1) == 4);
	/* A new week does not take a title back. */
	events_advance(&e, F3DS_DAY_SECONDS * 30.0f);
	CHECK((e.titles & 7u) == 7u);
	/* Prizes: cups give an engine or an unowned car, and nothing twice. */
	CHECK(events_prize_car(9u, 0, 0u) == -1);
	uint32_t owned = 0;
	for (int t = 1; t < EVENT_CHAMPS; ++t) {
		const int car = events_prize_car(9u, t, owned);
		CHECK(car >= 0 && car < F3DS_CAR_COUNT && !(owned >> car & 1u));
		F3DSVehicleDef d;
		catalog_def(car, &d);
		CHECK(vehicle_pi(&d) >= (t == 1 ? 440 : 520));
		CHECK(events_prize_car(9u, t, owned) == car); /* stable */
		owned |= 1u << car;
	}
	CHECK(events_prize_car(9u, 2, 0xFFFFFFFFu) == -1);
	const int eng = events_prize_engine(9u, 0u);
	CHECK(eng >= 0 && events_prize_engine(9u, 1u << eng) != eng && events_prize_engine(9u, 0xFFFFFFFFu) == -1);
}

static F3DSCourseList list;

static void make_list(void)
{
	memset(&list, 0, sizeof(list));
	for (int i = 0; i < 12; ++i) {
		list.course[i].kind = i % COURSE_KINDS;
		list.course[i].length = 3000.0f + 100.0f * (float)i;
		list.course[i].startX = 10.0f * (float)i;
	}
	list.count = 12;
}

static void courses(void)
{
	make_list();
	for (int t = 0; t < EVENT_CHAMPS; ++t)
		for (int r = 0; r < EVENT_ROUNDS; ++r) {
			const int c = events_champ_course(5u, t, r, &list);
			CHECK(c >= 0 && c < list.count && list.course[c].kind != COURSE_DRIFT);
			CHECK(c == events_champ_course(5u, t, r, &list));
		}
	/* Only drifts on the island: nothing to race. */
	F3DSCourseList d;
	memset(&d, 0, sizeof(d));
	for (int i = 0; i < 3; ++i) d.course[i].kind = COURSE_DRIFT;
	d.count = 3;
	CHECK(events_champ_course(5u, 0, 0, &d) == -1);
	F3DSCourseList none;
	memset(&none, 0, sizeof(none));
	CHECK(events_champ_course(5u, 0, 0, &none) == -1 && events_champ_course(5u, 0, 0, NULL) == -1);
	CHECK(events_champ_course(5u, 7, 0, &list) == -1 && events_champ_course(5u, 0, 9, &list) == -1);
	/* A road course for a road round when the island has one. */
	CHECK(list.course[events_champ_course(5u, 0, 0, &list)].kind == COURSE_ROAD);

	F3DSSpecial s;
	int rain = 0, night = 0;
	for (int w = 0; w < 40; ++w) {
		events_special(5u, w, &list, &s);
		CHECK(s.course >= 0 && list.course[s.course].kind != COURSE_DRIFT && s.hour >= 0 && s.hour < 4);
		CHECK(s.piMax >= 400 && s.piMax <= 600 && s.level >= RACE_MEDIUM && s.opponents >= 3 && s.reward >= 2000 && s.reward % 10 == 0);
		const float h = events_special_hour(s.hour);
		CHECK(h >= 0.0f && h < 24.0f && strlen(events_special_hour_name(s.hour)) > 3);
		rain += s.rain;
		night += s.hour == 2;
		F3DSSpecial again;
		events_special(5u, w, &list, &again);
		CHECK(!memcmp(&s, &again, sizeof(s)));
	}
	CHECK(rain > 3 && rain < 30 && night > 3);
	events_special(5u, 3, &none, &s);
	CHECK(s.course == -1);
	/* Winning it: once a week, first place, a car within the limit. */
	F3DSEventData e;
	events_init(&e);
	events_special(5u, 0, &list, &s);
	CHECK(events_special_finish(&e, &s, 2, 300) == 0);
	CHECK(events_special_finish(&e, &s, 1, s.piMax + 1) == 0);
	CHECK(events_special_finish(&e, &s, 1, s.piMax) == s.reward);
	CHECK(events_special_finish(&e, &s, 1, 300) == 0);
	events_advance(&e, F3DS_DAY_SECONDS * 8.0f);
	CHECK(events_special_finish(&e, &s, 1, 300) == s.reward);
}

static void saving(const char *dir)
{
	char path[300];
	snprintf(path, sizeof(path), "%s/events_career.bin", dir);
	static F3DSCareer c, r;
	static F3DSGarage g, g2;
	career_new(&c, &g, 31u, 6, 0);
	events_advance(&c.ev, F3DS_DAY_SECONDS * 9.5f);
	events_note_distance(&c.ev, 4000.0f);
	events_champ_finish(&c.ev, 1, 2);
	c.ev.claimed |= 1u;
	CHECK(career_save(&c, &g, path));
	CHECK(career_load(&r, &g2, path));
	CHECK(!memcmp(&r.ev, &c.ev, sizeof(c.ev)));
	CHECK(r.ev.day == 9 && r.ev.week == 1 && r.ev.points[1] == 7 && r.ev.round[1] == 1);
	/* A save from before the events (version 4) reads, with an empty calendar. */
	static struct {
		F3DSCareerData d;
		int32_t selected;
		uint8_t garage[CAREER_GARAGE_BYTES];
	} old;
	memset(&old, 0, sizeof(old));
	old.d = c.d;
	old.selected = g.selected;
	CHECK(garage_blob_write(&g, old.garage, sizeof(old.garage)));
	snprintf(path, sizeof(path), "%s/events_v4.bin", dir);
	CHECK(save_write(path, 0x41433346u, 4u, &old, sizeof(old), NULL));
	CHECK(career_exists(path));
	memset(&r, 0, sizeof(r));
	CHECK(career_load(&r, &g2, path) && r.active && r.d.seed == 31u);
	CHECK(r.ev.clock == 0.0f && r.ev.titles == 0 && r.ev.round[1] == 0);
	/* A calendar out of range is refused. */
	F3DSEventData bad;
	events_init(&bad);
	bad.progress[2] = NAN;
	CHECK(!events_valid(&bad));
	events_init(&bad);
	bad.round[0] = EVENT_ROUNDS + 1;
	CHECK(!events_valid(&bad));
	events_init(&bad);
	bad.claimed = 1u << EVENT_SLOTS;
	CHECK(!events_valid(&bad));
	events_init(&bad);
	bad.clock = -1.0f;
	CHECK(!events_valid(&bad));
	CHECK(events_valid(&c.ev));
}

void test_events(const char *dir)
{
	calendar();
	challenges();
	championships();
	courses();
	saving(dir);
}
