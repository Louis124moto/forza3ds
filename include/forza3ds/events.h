/* Forza3DS - the calendar of the game and the events of Progression: daily and
 * weekly challenges, championships and a special race each week. Everything an
 * event asks is drawn from the island seed and the day, so it needs no saving
 * but the progress. Hardware independent. */
#ifndef F3DS_EVENTS_H
#define F3DS_EVENTS_H

#include "race.h"

/* ---- calendar ---------------------------------------------------------- */
#define CALENDAR_WEEK_DAYS 7
#define CALENDAR_SEASON_DAYS 14   /* two weeks; a year is four seasons */
typedef enum { SEASON_SPRING = 0, SEASON_SUMMER, SEASON_AUTUMN, SEASON_WINTER, SEASON_COUNT } F3DSSeason;

int calendar_day(float clockSeconds);        /* whole days of game time elapsed */
int calendar_week(int day);
int calendar_season(int day);                /* F3DSSeason */
int calendar_year(int day);
/* Position in the season, 0 at its first day .. 1 just before the next one. */
float calendar_season_progress(float clockSeconds);
const char *calendar_season_name(int season);

/* ---- challenges -------------------------------------------------------- */
#define EVENT_DAILY 3
#define EVENT_WEEKLY 2
#define EVENT_SLOTS (EVENT_DAILY + EVENT_WEEKLY)
#define EVENT_CHAMPS 3
#define EVENT_ROUNDS 4

typedef enum { EV_DISTANCE = 0, EV_TOPSPEED, EV_WINS, EV_FINISH, EV_WRECKS, EV_KINDS } F3DSEventKind;

typedef struct {
	int kind;
	float target;      /* km, km/h or a count, by kind */
	int reward;        /* yen */
} F3DSChallenge;

typedef struct {
	float clock;                    /* seconds of game time of this career */
	int32_t day, week;              /* the period the progress below belongs to */
	float progress[EVENT_SLOTS];
	uint32_t claimed;               /* bit per slot */
	int32_t round[EVENT_CHAMPS];    /* rounds of the current attempt done, 0..EVENT_ROUNDS */
	int32_t points[EVENT_CHAMPS];
	uint32_t titles;                /* bit per championship won */
	int32_t specialDone;            /* the special race of this week was won */
	int32_t reserved[4];
} F3DSEventData;

void events_init(F3DSEventData *e);
bool events_valid(const F3DSEventData *e);
/* Moves the clock; a new day or week clears what belongs to the old one. */
void events_advance(F3DSEventData *e, float dt);
void events_sync(F3DSEventData *e);

/* Slots 0..2 are the day's, 3..4 the week's. */
void events_challenge(uint32_t seed, const F3DSEventData *e, int slot, F3DSChallenge *out);
const char *events_kind_name(int kind);
bool events_done(const F3DSEventData *e, uint32_t seed, int slot);
bool events_claimed(const F3DSEventData *e, int slot);
/* Pays a completed challenge once: the yen, 0 when not done or already paid. */
int events_claim(F3DSEventData *e, uint32_t seed, int slot);

void events_note_distance(F3DSEventData *e, float metres);
void events_note_speed(F3DSEventData *e, float kmh);
void events_note_race(F3DSEventData *e, int place, int racers);
void events_note_wreck(F3DSEventData *e);

/* ---- championships ----------------------------------------------------- */
typedef struct {
	const char *name;
	int level;        /* F3DSRaceLevel of the rivals */
	int opponents;
	int need;         /* points to win the title */
	int money;
} F3DSChampInfo;
const F3DSChampInfo *events_champ(int tier);
/* The course of a round in the list of the island, -1 when it has none fit for a race. */
int events_champ_course(uint32_t seed, int tier, int round, const F3DSCourseList *courses);
int events_race_points(int place);
/* After a race of the round in play: 0 nothing, 1 round done, 2 title won (first time), 3 attempt over without the title,
 * 4 title won again. */
int events_champ_finish(F3DSEventData *e, int tier, int place);
void events_champ_restart(F3DSEventData *e, int tier);
/* Prizes of a title besides the money, chosen among what is not owned yet. -1 when none is left. */
int events_prize_car(uint32_t seed, int tier, uint32_t ownedCars);
int events_prize_engine(uint32_t seed, uint32_t ownedEngines);

/* ---- the special race of the week -------------------------------------- */
typedef struct {
	int course;       /* in the list, -1 none */
	int hour;         /* 0 day, 1 dusk, 2 night, 3 dawn */
	int rain;         /* 0 dry, 1 rain */
	int piMax;        /* the car must not be above */
	int level;
	int opponents;
	int reward;
} F3DSSpecial;
void events_special(uint32_t seed, int week, const F3DSCourseList *courses, F3DSSpecial *out);
float events_special_hour(int hourKind);
const char *events_special_hour_name(int hourKind);
/* The yen won for finishing first within the rules, 0 otherwise or when already won this week. */
int events_special_finish(F3DSEventData *e, const F3DSSpecial *s, int place, int carPi);

#endif
