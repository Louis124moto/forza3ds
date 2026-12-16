/* Forza3DS - built-in car catalogue: identity, visual data and physical data
 * are kept in separate structures. All the cars are fictional. */
#ifndef F3DS_CATALOG_H
#define F3DS_CATALOG_H

#include "vehicle.h"

#define F3DS_CAR_COUNT 32
#define F3DS_PAINT_COUNT 16
#define F3DS_RIM_COUNT 4

typedef enum {
	F3DS_BODY_COUPE = 0,
	F3DS_BODY_HATCH,
	F3DS_BODY_MUSCLE,
	F3DS_BODY_KEI,
	F3DS_BODY_SUPERCAR,
	F3DS_BODY_ROADSTER,
	F3DS_BODY_SUV,
	F3DS_BODY_PICKUP,
	F3DS_BODY_SEDAN,
	F3DS_BODY_WAGON,
	F3DS_BODY_GT,
	F3DS_BODY_BUGGY,
	F3DS_BODY_VAN,
	F3DS_BODY_CLASSIC,
	F3DS_BODY_STYLE_COUNT
} F3DSBodyStyle;

/* Body details. */
#define F3DS_TRIM_LIP         (1u << 0)  /* small boot lip spoiler */
#define F3DS_TRIM_WING        (1u << 1)  /* tall rear wing on stands */
#define F3DS_TRIM_ROOF_RACK   (1u << 2)
#define F3DS_TRIM_SPARE       (1u << 3)  /* spare wheel on the tailgate */
#define F3DS_TRIM_ROLL_BAR    (1u << 4)
#define F3DS_TRIM_FLARES      (1u << 5)  /* wheel arch extensions */
#define F3DS_TRIM_STRIPES     (1u << 6)  /* two stripes along the bonnet */
#define F3DS_TRIM_SCOOP       (1u << 7)  /* bonnet air scoop */
#define F3DS_TRIM_ROUND_LIGHTS (1u << 8)
#define F3DS_TRIM_TWO_TONE    (1u << 9)  /* dark lower body */
#define F3DS_TRIM_LIGHT_POD   (1u << 10) /* auxiliary lamps */

/* Visual description only. Car local frame: +Z forward, +X left, +Y up. */
typedef struct {
	float halfWidth, halfLength;
	float floorY, beltY, roofY;
	float cabinFront, cabinRear, roofFront, roofRear; /* z positions */
	float wheelHalfWidth;
	float seatX, eyeY, eyeZ;                          /* fixed cockpit eye */
	float noseDrop, tailDrop; /* bonnet and boot fall towards the ends, m */
	int style;                /* F3DSBodyStyle */
	unsigned trim;            /* F3DS_TRIM_* */
	int defaultPaint;
} F3DSCarVisual;

typedef struct {
	const char *name;
	const char *summary;
} F3DSCarInfo;

/* Where a wheel is drawn (visual only: the simulation keeps the stock car's
 * wheelbase and track). x is the distance of the wheel centre from the middle
 * of the car, z its position along the car (front positive). */
typedef struct { float x, z, radius, halfWidth; } F3DSWheelSpot;
/* Per axle (0 front, 1 rear) values of an imported body. */
typedef struct { float x[2], z[2], radius, halfWidth; } F3DSWheelTune;

const F3DSCarInfo *catalog_info(int car);
const F3DSCarVisual *catalog_visual(int car);
void catalog_def(int car, F3DSVehicleDef *out);

/* Engines can be swapped: the stock engine of every car is available for any
 * other, so an engine is named by the index of the car it comes from. */
typedef struct {
	int type, cylinders;
	float litres, boost, mass, peakKw, maxRpm, torque;
} F3DSEngineInfo;
void catalog_engine_info(int engine, F3DSEngineInfo *out);
void catalog_engine_label(int engine, char *out, int size);
/* The car with that engine in place of its own: weight, distribution, power,
 * voice and gearbox kind follow the engine; body, brakes and suspension stay. */
void catalog_def_engine(int car, int engine, F3DSVehicleDef *out);
/* Open cars have no roof panel nor side glass. */
bool catalog_open_top(const F3DSCarVisual *v);

/* Wheel to draw for a car; the stock body and every imported body go through
 * here so that wheels follow the workshop's placement. */
void catalog_wheel(int car, const F3DSVehicleDef *def, int axle, F3DSWheelSpot *out);

/* An imported body replaces the visual data of a catalogue car (the
 * mechanics stay). While one is set, catalog_visual() returns the imported
 * dimensions and catalog_wheel() the tuned wheels. */
void catalog_set_custom(int car, const F3DSCarVisual *vis, const F3DSWheelTune *tune);
void catalog_clear_custom(int car);
bool catalog_is_custom(int car);
const F3DSWheelTune *catalog_custom_wheels(int car);
/* Visual data of an imported body of known bounds (car frame) on top of the
 * stock car's, and its wheels from the base car's unless "tune" says more. */
void catalog_custom_visual(int car, const float lo[3], const float hi[3], const float box[3],
	F3DSCarVisual *out);
void catalog_default_wheels(int car, F3DSWheelTune *out);

/* The "paint" number of a car holds more than the colour: bits 0-7 the colour,
 * 8-9 the finish, 10-11 the body kit, 12-14 the vinyl, 15-17 its colour. */
#define F3DS_FINISH_COUNT 4   /* gloss, matte, metallic, pearl */
#define F3DS_BODYKIT_COUNT 4  /* stock, sport, race, extreme */
#define F3DS_VINYL_COUNT 6    /* none, centre stripes, twin lines, side stripe, race number, bonnet and roof */
#define F3DS_VINYL_COLORS 8
#define F3DS_PAINT_MASK 0x3FFFFu
int paint_base(int paint);
int paint_finish(int paint);
int paint_bodykit(int paint);
int paint_vinyl(int paint);
int paint_vinyl_color(int paint);
int paint_pack(int base, int finish, int bodykit, int vinyl, int vinylColor);
bool paint_valid(int paint);
const char *look_finish_name(int finish);
const char *look_bodykit_name(int level);
const char *look_vinyl_name(int vinyl);
const char *look_vinyl_color_name(int color);
void look_vinyl_color(int color, float rgb[3]);
/* Money of changing the look from one paint number to another: each part that
 * changes is paid, the old one resold at half price. The colour itself is
 * paid apart (career_paint_price). */
int look_swap_cost(int from, int to);

const char *catalog_paint_name(int paint);
void catalog_paint_color(int paint, float rgb[3]);
const char *catalog_rim_name(int rim);
void catalog_rim_color(int rim, float rgb[3]);

#endif
