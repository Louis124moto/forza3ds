#include "garage.h"
#include "save_io.h"
#include "engines.h"
#include <string.h>

#define GARAGE_MAGIC 0x46334752u /* "F3GR" */
#define GARAGE_VERSION 5u
/* Version 4 has the same records without the engines that are fitted. */
/* Versions 2 and 3 held the first sixteen cars of the catalogue. */
#define GARAGE_V3_CARS 16
/* Version 2 has the same layout; its record of an electric car is a petrol
 * engine's and is dropped. */
/* Version 1 held the first four cars of the catalogue. */
#define GARAGE_V1_CARS 4

/* Only workshop-tunable values are stored; the rest of each definition comes
 * from the catalogue. Every member is 4 bytes wide, so there is no padding. */
typedef struct {
	float brakeForce, brakeBiasFront, handbrakeForce;
	float rideHeight[2], springRate[2], damperCompression[2], damperRebound[2];
	int32_t tireType;
	float tireGrip;
	float frontTorqueShare, diffFrontLock, diffCenterLock, diffRearLock;
	float finalDrive, gearRatios[F3DS_MAX_GEARS];
	int32_t gearCount, manualTransmission;
	float maxRpm, torqueBase, turboBoostBar;
	int32_t induction, intake, exhaust, camshaft, injectors, pistons;
	int32_t paint, rim;
} Record;

typedef struct {
	int32_t selected;
	Record car[F3DS_CAR_COUNT];
	int32_t engine[F3DS_CAR_COUNT]; /* fitted engine + 1; 0 = the car's own */
} File;

typedef struct {
	int32_t selected;
	Record car[F3DS_CAR_COUNT];
} FileV4;

typedef struct {
	int32_t selected;
	Record car[GARAGE_V3_CARS];
} FileV3;

typedef struct {
	int32_t selected;
	Record car[GARAGE_V1_CARS];
} FileV1;

#define COPY_FIELDS(dst, src) do { \
	(dst)->brakeForce = (src)->brakeForce; (dst)->brakeBiasFront = (src)->brakeBiasFront; \
	(dst)->handbrakeForce = (src)->handbrakeForce; \
	memcpy((dst)->rideHeight, (src)->rideHeight, sizeof((dst)->rideHeight)); \
	memcpy((dst)->springRate, (src)->springRate, sizeof((dst)->springRate)); \
	memcpy((dst)->damperCompression, (src)->damperCompression, sizeof((dst)->damperCompression)); \
	memcpy((dst)->damperRebound, (src)->damperRebound, sizeof((dst)->damperRebound)); \
	(dst)->tireGrip = (src)->tireGrip; (dst)->frontTorqueShare = (src)->frontTorqueShare; \
	(dst)->diffFrontLock = (src)->diffFrontLock; (dst)->diffCenterLock = (src)->diffCenterLock; \
	(dst)->diffRearLock = (src)->diffRearLock; (dst)->finalDrive = (src)->finalDrive; \
	memcpy((dst)->gearRatios, (src)->gearRatios, sizeof((dst)->gearRatios)); \
	(dst)->gearCount = (src)->gearCount; (dst)->manualTransmission = (src)->manualTransmission; \
	(dst)->maxRpm = (src)->maxRpm; (dst)->torqueBase = (src)->torqueBase; \
	(dst)->turboBoostBar = (src)->turboBoostBar; \
} while (0)

void garage_restore_car(F3DSGarage *g, int car)
{
	if ((unsigned)car >= F3DS_CAR_COUNT)
		return;
	catalog_def(car, &g->def[car]);
	g->engine[car] = car;
	g->paint[car] = catalog_visual(car)->defaultPaint;
	g->rim[car] = 0;
	memset(g->kit[car], 0, sizeof(g->kit[car]));
	parts_from_def(&g->def[car], g->part[car]);
	parts_apply(&g->def[car], g->part[car]);
}

void garage_set_engine(F3DSGarage *g, int car, int engine)
{
	if ((unsigned)car >= F3DS_CAR_COUNT || (unsigned)engine >= F3DS_CAR_COUNT)
		return;
	F3DSVehicleDef nd;
	catalog_def_engine(car, engine, &nd);
	const F3DSVehicleDef *o = &g->def[car];
	nd.brakeForce = o->brakeForce; nd.brakeBiasFront = o->brakeBiasFront; nd.handbrakeForce = o->handbrakeForce;
	memcpy(nd.rideHeight, o->rideHeight, sizeof(nd.rideHeight));
	memcpy(nd.springRate, o->springRate, sizeof(nd.springRate));
	memcpy(nd.damperCompression, o->damperCompression, sizeof(nd.damperCompression));
	memcpy(nd.damperRebound, o->damperRebound, sizeof(nd.damperRebound));
	nd.tireType = o->tireType; nd.tireGrip = o->tireGrip;
	nd.frontTorqueShare = o->frontTorqueShare; nd.diffFrontLock = o->diffFrontLock;
	nd.diffCenterLock = o->diffCenterLock; nd.diffRearLock = o->diffRearLock;
	g->def[car] = nd;
	g->engine[car] = engine;
	/* A new engine comes in stock tune, as before: its own parts. */
	parts_from_def(&g->def[car], g->part[car]);
	parts_apply(&g->def[car], g->part[car]);
}

void garage_defaults(F3DSGarage *g)
{
	memset(g, 0, sizeof(*g));
	for (int i = 0; i < F3DS_CAR_COUNT; ++i)
		garage_restore_car(g, i);
}

/* Applies "count" stored records on top of the catalogue defaults. */
static bool unpack(const Record *records, const int32_t *engines, int count, int32_t selected, F3DSGarage *g,
	bool legacy)
{
	if (selected < 0 || selected >= count)
		return false;
	garage_defaults(g);
	g->selected = selected;
	for (int i = 0; i < count; ++i) {
		const Record *r = &records[i];
		/* A fitted engine first: the record holds its tuning. */
		const int32_t fitted = engines ? engines[i] : 0;
		if (fitted < 0 || fitted > F3DS_CAR_COUNT)
			return false;
		if (fitted > 0)
			garage_set_engine(g, i, fitted - 1);
		F3DSVehicleDef *d = &g->def[i];
		if (legacy && engine_is_electric(d->engineType)) {
			if (r->paint < 0 || r->paint >= F3DS_PAINT_COUNT || r->rim < 0 || r->rim >= F3DS_RIM_COUNT)
				return false;
			g->paint[i] = r->paint;
			g->rim[i] = r->rim;
			continue;
		}
		COPY_FIELDS(d, r);
		d->tireType = (F3DSTireType)r->tireType;
		/* The level fields now hold part indices (an old level maps to the
		 * nearest part), and the old turbo flag the induction part, with
		 * anti-lag above it. */
		int16_t parts[F3DS_SLOT_COUNT];
		parts[F3DS_SLOT_INTAKE] = (int16_t)parts_clamp(F3DS_SLOT_INTAKE, r->intake);
		parts[F3DS_SLOT_EXHAUST] = (int16_t)parts_clamp(F3DS_SLOT_EXHAUST, r->exhaust);
		parts[F3DS_SLOT_CAMSHAFT] = (int16_t)parts_clamp(F3DS_SLOT_CAMSHAFT, r->camshaft);
		parts[F3DS_SLOT_INJECTORS] = (int16_t)parts_clamp(F3DS_SLOT_INJECTORS, r->injectors);
		parts[F3DS_SLOT_PISTONS] = (int16_t)parts_clamp(F3DS_SLOT_PISTONS, r->pistons);
		parts[F3DS_SLOT_INDUCTION] = (int16_t)parts_clamp(F3DS_SLOT_INDUCTION, r->induction & 0xFF);
		parts[F3DS_SLOT_ANTILAG] = (int16_t)((r->induction >> 8) & 1 ? 1 : 0);
		memcpy(g->part[i], parts, sizeof(parts));
		parts_apply(d, parts);
		/* The rim number holds the chassis kits in its upper bits. */
		const int32_t rim = r->rim & 0xFF;
		if (!vehicle_def_valid(d) || r->paint < 0 || r->paint >= F3DS_PAINT_COUNT ||
		    r->rim < 0 || rim >= F3DS_RIM_COUNT)
			return false;
		g->paint[i] = r->paint;
		g->rim[i] = rim;
		kit_unpack((uint32_t)r->rim >> 8, g->kit[i]);
		kit_restore_hidden(d, g->kit[i]);
	}
	return true;
}

static bool valid_payload(const void *p)
{
	const File *f = p;
	F3DSGarage tmp;
	return unpack(f->car, f->engine, F3DS_CAR_COUNT, f->selected, &tmp, false);
}

static bool valid_v4(const void *p)
{
	const FileV4 *f = p;
	F3DSGarage tmp;
	return unpack(f->car, NULL, F3DS_CAR_COUNT, f->selected, &tmp, false);
}

static bool valid_v3(const void *p)
{
	const FileV3 *f = p;
	F3DSGarage tmp;
	return unpack(f->car, NULL, GARAGE_V3_CARS, f->selected, &tmp, false);
}

static bool valid_v2(const void *p)
{
	const FileV3 *f = p;
	F3DSGarage tmp;
	return unpack(f->car, NULL, GARAGE_V3_CARS, f->selected, &tmp, true);
}

static bool valid_v1(const void *p)
{
	const FileV1 *f = p;
	F3DSGarage tmp;
	return unpack(f->car, NULL, GARAGE_V1_CARS, f->selected, &tmp, true);
}

bool garage_load(F3DSGarage *g, const char *path)
{
	/* The records are too large for the 3DS main thread stack. */
	static File f;
	if (save_read(path, GARAGE_MAGIC, GARAGE_VERSION, &f, sizeof(f), valid_payload))
		return unpack(f.car, f.engine, F3DS_CAR_COUNT, f.selected, g, false);
	static FileV4 v4;
	if (save_read(path, GARAGE_MAGIC, 4u, &v4, sizeof(v4), valid_v4))
		return unpack(v4.car, NULL, F3DS_CAR_COUNT, v4.selected, g, false);
	FileV3 v3;
	if (save_read(path, GARAGE_MAGIC, 3u, &v3, sizeof(v3), valid_v3))
		return unpack(v3.car, NULL, GARAGE_V3_CARS, v3.selected, g, false);
	if (save_read(path, GARAGE_MAGIC, 2u, &v3, sizeof(v3), valid_v2))
		return unpack(v3.car, NULL, GARAGE_V3_CARS, v3.selected, g, true);
	FileV1 old;
	return save_read(path, GARAGE_MAGIC, 1u, &old, sizeof(old), valid_v1) &&
		unpack(old.car, NULL, GARAGE_V1_CARS, old.selected, g, true);
}

static void pack(const F3DSGarage *g, File *f)
{
	memset(f, 0, sizeof(*f));
	f->selected = g->selected;
	for (int i = 0; i < F3DS_CAR_COUNT; ++i) {
		Record *r = &f->car[i];
		const F3DSVehicleDef *d = &g->def[i];
		COPY_FIELDS(r, d);
		r->tireType = d->tireType;
		r->intake = g->part[i][F3DS_SLOT_INTAKE]; r->exhaust = g->part[i][F3DS_SLOT_EXHAUST];
		r->camshaft = g->part[i][F3DS_SLOT_CAMSHAFT];
		r->injectors = g->part[i][F3DS_SLOT_INJECTORS]; r->pistons = g->part[i][F3DS_SLOT_PISTONS];
		r->induction = g->part[i][F3DS_SLOT_INDUCTION] | (g->part[i][F3DS_SLOT_ANTILAG] ? 0x100 : 0);
		r->paint = g->paint[i];
		r->rim = g->rim[i] | (int32_t)(kit_pack(g->kit[i]) << 8);
		f->engine[i] = g->engine[i] + 1;
	}
}

bool garage_save(const F3DSGarage *g, const char *path)
{
	static File f;
	pack(g, &f);
	return save_write(path, GARAGE_MAGIC, GARAGE_VERSION, &f, sizeof(f), valid_payload);
}

size_t garage_blob_size(void) { return sizeof(File); }

bool garage_blob_read_v3(F3DSGarage *g, const void *blob, size_t size)
{
	if (size < sizeof(FileV3))
		return false;
	static FileV3 f;
	memcpy(&f, blob, sizeof(f));
	return unpack(f.car, NULL, GARAGE_V3_CARS, f.selected, g, false);
}

bool garage_blob_write(const F3DSGarage *g, void *out, size_t size)
{
	if (size < sizeof(File))
		return false;
	static File f;
	pack(g, &f);
	memcpy(out, &f, sizeof(f));
	return true;
}

bool garage_blob_read(F3DSGarage *g, const void *blob, size_t size)
{
	if (size < sizeof(File))
		return false;
	static File f;
	memcpy(&f, blob, sizeof(f));
	return unpack(f.car, f.engine, F3DS_CAR_COUNT, f.selected, g, false);
}
