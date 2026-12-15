/* Forza3DS - Progression mode: money, the cars owned, what has been bought for
 * them, damage until a paid repair, abandoned cars found on the island and
 * race winnings. One manual save holds all of it, with the island. Kept apart
 * from the Free mode garage. Hardware independent. */
#ifndef F3DS_CAREER_H
#define F3DS_CAREER_H

#include "garage.h"
#include "workshop.h"
#include "events.h"

#define CAREER_WRECKS_MAX 256
#define CAREER_PARTS 5            /* intake, exhaust, camshaft, injectors, pistons */
#define CAREER_STATS 4            /* torque, max rpm, boost pressure, tyre grip */
#define CAREER_GARAGE_BYTES 6144
#define CAREER_MONEY_MAX 99999999
#define CAREER_START_MONEY 1000

typedef struct {
	int32_t dentCount;
	F3DSDent dent[F3DS_DENTS];
	float corner[4];
} F3DSCareerDamage;

typedef struct {
	/* The island of this career. */
	uint32_t seed, genVersion;
	int32_t islandKm;
	/* Economy. */
	int32_t money;
	uint32_t ownedCars, paintOwned, rimOwned, turboOwned;
	uint32_t tireOwned[F3DS_CAR_COUNT];
	int32_t partLevel[F3DS_CAR_COUNT][CAREER_PARTS];
	float statMax[F3DS_CAR_COUNT][CAREER_STATS]; /* highest values paid for */
	F3DSCareerDamage damage[F3DS_CAR_COUNT];
	/* Discoveries. */
	uint32_t wreck[CAREER_WRECKS_MAX];
	int32_t wreckCount;
	/* Where the player was. */
	int32_t hasPos;
	float posX, posZ, yaw;
	int32_t races, wins;
	uint32_t engineOwned;      /* bit per engine (named by the car it comes from) */
	float fuel[F3DS_CAR_COUNT]; /* share of the tank, 0..1, of every car */
} F3DSCareerData;

typedef struct {
	F3DSCareerData d;
	bool active;
	F3DSEventData ev;          /* calendar, challenges and championships */
	uint32_t garageKnown[4];   /* discovered world garages, persisted in career save */
	float owed;                /* yen of fuel poured and not yet taken from the money */
} F3DSCareer;

/* --- prices ------------------------------------------------------------- */
int career_car_price(int car);
/* The three cheapest cars: the ones to start with. */
void career_starters(int out[3]);
int career_part_price(int part, int level);       /* one step, to reach "level" */
int career_turbo_price(void);
int career_tire_price(int type);
int career_paint_price(void);
/* Price of raising a stat from one value to a higher one (0 when not higher). */
int career_stat_price(int stat, float from, float to);
int career_rim_price(void);
int career_engine_price(int engine);

/* --- life of a career --------------------------------------------------- */
/* A fresh career: the three-way choice has been made, garage reset. */
void career_new(F3DSCareer *c, F3DSGarage *garage, uint32_t seed, int islandKm, int starter);
bool career_owns_engine(const F3DSCareer *c, int engine);
/* 0 bought, 1 owned already, 2 too expensive. */
int career_buy_engine(F3DSCareer *c, int engine);
/* Fits an owned engine in a car of the garage; the money side of the tune is
 * re-based on the new engine. False when the engine is not owned. */
bool career_fit_engine(F3DSCareer *c, F3DSGarage *g, int car, int engine);
/* Burns fuel for "dt" seconds of driving; returns the share left. */
float career_burn(F3DSCareer *c, int car, const F3DSVehicleDef *d, float rpm, float load, float dt);
/* Pours fuel for "dt" seconds at a pump, paid from the money as it goes; returns
 * the yen taken. Stops when the tank is full or the money is out. */
int career_refuel(F3DSCareer *c, int car, const F3DSVehicleDef *d, float dt);
/* The tow truck: pays what it can (a fixed fee, or all the money if less), puts
 * a fifth of a tank in. Returns the fee taken. */
#define CAREER_TOW_FEE 250
int career_tow(F3DSCareer *c, int car);
bool career_owns(const F3DSCareer *c, int car);
/* 0 bought, 1 already owned, 2 too expensive. */
int career_buy_car(F3DSCareer *c, F3DSGarage *garage, int car);

/* A prize car: owned from now on, restored, for no price. */
void career_grant_car(F3DSCareer *c, F3DSGarage *g, int car);

/* Workshop change under the rules of a career: raising what has to be bought
 * (engine parts, turbo, torque, revs, boost, tyres and grip, paint, rims) is paid for once, lowering and
 * settings are free, and what was bought stays bought. false when nothing
 * changed; msg then says why (too expensive) or what was paid. */
bool career_adjust(F3DSCareer *c, F3DSGarage *garage, F3DSWorkshopPage page, int item, int dir, char msg[48]);

/* --- damage ------------------------------------------------------------- */
int career_repair_cost(const F3DSVehicleState *s);
void career_store_damage(F3DSCareer *c, int car, const F3DSVehicleState *s);
void career_apply_damage(const F3DSCareer *c, int car, F3DSVehicleState *s);
/* Pays and clears the damage of the car. 0 done, 1 nothing to repair, 2 too expensive. */
int career_repair(F3DSCareer *c, int car, F3DSVehicleState *s);

/* --- winnings ----------------------------------------------------------- */
int career_race_reward(int mode, int place, int racers, int level, float lengthM, bool newRecord, bool firstRun);
void career_add_money(F3DSCareer *c, int amount);

/* --- abandoned cars ----------------------------------------------------- */
bool career_wreck_known(const F3DSCareer *c, uint32_t key);
typedef struct { bool isNew; bool gotCar; int money; int engine; /* engine pulled from the wreck, -1 none */ } F3DSWreckResult;
/* Records the find. The car is owned from now on, restored; a car already
 * owned brings the value of its parts instead. */
F3DSWreckResult career_wreck_found(F3DSCareer *c, F3DSGarage *garage, uint32_t key, int car);

/* --- the save ----------------------------------------------------------- */
bool career_save(const F3DSCareer *c, const F3DSGarage *garage, const char *path);
/* Fills c (active) and the garage. false when there is no valid save. */
bool career_load(F3DSCareer *c, F3DSGarage *garage, const char *path);
bool career_exists(const char *path);

#endif
