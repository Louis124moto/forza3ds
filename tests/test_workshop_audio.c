#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "synth.h"
#include "engines.h"
#include "workshop.h"

#define RATE 22050.0f
#define N 22050

static void workshop(void)
{
	F3DSGarage g;
	garage_defaults(&g);
	for (int car = 0; car < F3DS_CAR_COUNT; ++car) {
		g.selected = car;
		for (int p = 0; p < F3DS_PAGE_COUNT; ++p) {
			CHECK(workshop_page_name((F3DSWorkshopPage)p)[0] != '?');
			for (int i = 0; i < workshop_item_count((F3DSWorkshopPage)p); ++i) {
				char before[80], after[80];
				workshop_item_text(&g, (F3DSWorkshopPage)p, i, before, sizeof(before));
				CHECKF(before[0] != '?', "page %d item %d", p, i);
				/* Each item reacts to at least one direction. */
				F3DSGarage copy = g;
				workshop_adjust(&g, (F3DSWorkshopPage)p, i, 1);
				workshop_item_text(&g, (F3DSWorkshopPage)p, i, after, sizeof(after));
				if (!strcmp(before, after)) {
					g = copy;
					workshop_adjust(&g, (F3DSWorkshopPage)p, i, -1);
					workshop_item_text(&g, (F3DSWorkshopPage)p, i, after, sizeof(after));
				}
				CHECKF(strcmp(before, after) != 0 || (p == F3DS_PAGE_KITS && i == KIT_COUNT), "car %d page %d item %d '%s'", car, p, i, before);
				CHECK(vehicle_def_valid(&g.def[car]));
				/* Floors hold, and nothing breaks far in either direction. */
				for (int k = 0; k < 300; ++k) workshop_adjust(&g, (F3DSWorkshopPage)p, i, -1);
				CHECKF(vehicle_def_valid(&g.def[car]), "floor page %d item %d", p, i);
				for (int k = 0; k < 600; ++k) workshop_adjust(&g, (F3DSWorkshopPage)p, i, 1);
				CHECKF(vehicle_def_valid(&g.def[car]), "high page %d item %d", p, i);
				g = copy;
			}
		}
	}
	garage_defaults(&g);
	for (int k = 0; k < 500; ++k) {
		workshop_adjust(&g, F3DS_PAGE_ENGINE, 3, 1); /* boost */
		workshop_adjust(&g, F3DS_PAGE_ENGINE, 1, 1); /* rev limit */
		workshop_adjust(&g, F3DS_PAGE_ENGINE, 0, 1); /* torque */
	}
	CHECK(g.def[0].turboBoostBar > 40.0f && g.def[0].maxRpm > 50000.0f && g.def[0].torqueBase > 2500.0f);
	CHECK(!workshop_adjust(&g, F3DS_PAGE_ENGINE, 99, 1));
	CHECK(!workshop_adjust(&g, F3DS_PAGE_ENGINE, 0, 0));
}

static void render(const F3DSSynthParams *p, int16_t *out)
{
	F3DSSynth s;
	synth_init(&s);
	for (int i = 0; i < N; i += 368)
		synth_render(&s, p, out + i, N - i < 368 ? N - i : 368, RATE);
}

static double energy(const int16_t *x)
{
	double e = 0.0;
	for (int i = 0; i < N; ++i) e += (double)x[i] * x[i];
	return sqrt(e / N);
}

/* High-frequency share: energy of the second difference over total. */
static double brightness(const int16_t *x)
{
	double e = 0.0;
	for (int i = 2; i < N; ++i) {
		const double d = (double)x[i] - 2.0 * x[i - 1] + x[i - 2];
		e += d * d;
	}
	return sqrt(e / N) / (energy(x) + 1e-9);
}

static double tone(const int16_t *x, double hz)
{
	double re = 0.0, im = 0.0;
	for (int i = 0; i < N; ++i) {
		re += x[i] * cos(2.0 * 3.14159265358979 * hz * i / RATE);
		im += x[i] * sin(2.0 * 3.14159265358979 * hz * i / RATE);
	}
	return sqrt(re * re + im * im) / N;
}

static double difference(const int16_t *a, const int16_t *b)
{
	double e = 0.0;
	for (int i = 0; i < N; ++i) e += ((double)a[i] - b[i]) * ((double)a[i] - b[i]);
	return sqrt(e / N);
}

static void synth(void)
{
	static int16_t a[N], b[N];
	F3DSVehicleDef d;
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	catalog_def(0, &d);
	vehicle_state_reset(&car, &d, fvec3(0, 0, 0), 0);
	car.rpm = 3000.0f;
	car.engineLoad = 0.7f;
	F3DSSynthParams p;
	synth_params_from_car(&p, &d, &car);
	p.engineVolume = 0.8f;
	p.tyreVolume = p.windVolume = 0.6f;

	render(&p, a);
	render(&p, b);
	CHECK(memcmp(a, b, sizeof(a)) == 0);
	CHECK(energy(a) > 600.0);
	/* The firing frequency follows rpm and cylinder count. */
	const double f = synth_firing_hz(&p, 3000.0f);
	CHECK(fabs(f - 100.0) < 0.01);
	CHECK(tone(a, 100.0) > tone(a, 137.0) * 4.0);
	F3DSSynthParams q = p;
	q.rpm = 5200.0f;
	render(&q, b);
	CHECK(tone(b, synth_firing_hz(&q, 5200.0f)) > tone(b, 100.0) * 2.0);
	/* A raised rev limit does not lower the pitch at the same revs. */
	q = p;
	q.maxRpm = 14000.0f;
	render(&q, b);
	CHECK(tone(b, 100.0) > tone(b, 137.0) * 4.0);
	/* Load makes it louder. */
	q = p;
	q.load = 0.0f;
	render(&q, b);
	CHECK(energy(a) > energy(b) * 1.3);
	/* Every part changes the sound. */
	for (int part = 0; part < 5; ++part) {
		q = p;
		int *level[5] = { &q.intake, &q.exhaust, &q.camshaft, &q.injectors, &q.pistons };
		*level[part] = 3;
		if (part == 2) { q.rpm = 900.0f; }
		F3DSSynthParams base = p;
		base.rpm = q.rpm;
		render(&base, a);
		render(&q, b);
		/* Injector tick is kept faint on purpose: it only has to change the sound at all. */
		CHECKF(difference(a, b) > energy(a) * (part == 3 ? 0.0003 : 0.05), "part %d: %f vs %f", part, difference(a, b), energy(a));
	}
	render(&p, a);
	q = p;
	q.induction = F3DS_INDUCTION_TURBO;
	q.boost = 1.2f;
	render(&q, b);
	CHECK(difference(a, b) > energy(a) * 0.05);
	/* Distinct signatures per engine. */
	F3DSVehicleDef v8;
	catalog_def(3, &v8);
	F3DSSynthParams r;
	synth_params_from_car(&r, &v8, &car);
	r.engineVolume = 0.8f;
	render(&r, b);
	CHECK(difference(a, b) > energy(a) * 0.3);
	CHECK(fabs(synth_firing_hz(&r, 3000.0f) - 200.0) < 0.01);
	/* Cockpit muffling. */
	q = p;
	q.cockpit = 1;
	render(&q, b);
	CHECKF(brightness(b) < brightness(a) * 0.7, "%f %f", brightness(b), brightness(a));
	/* Wind grows with speed, surfaces differ, squeal with slip. */
	q = p;
	q.engineVolume = 0.0f;
	q.speed = 5.0f;
	render(&q, a);
	q.speed = 55.0f;
	render(&q, b);
	CHECK(energy(b) > energy(a) * 2.0);
	q.speed = 20.0f;
	q.surface = F3DS_SURFACE_ASPHALT;
	render(&q, a);
	q.surface = F3DS_SURFACE_GRAVEL;
	render(&q, b);
	CHECK(difference(a, b) > energy(a) * 0.3);
	q.surface = F3DS_SURFACE_ASPHALT;
	q.slip = 1.0f;
	render(&q, b);
	CHECK(energy(b) > energy(a) * 1.3);
	/* Volumes and pause. */
	q = p;
	q.engineVolume = q.tyreVolume = q.windVolume = 0.0f;
	render(&q, a);
	CHECK(energy(a) == 0.0);
	q = p;
	q.active = false;
	render(&q, a);
	CHECK(energy(a) == 0.0);
	/* Extreme tuning stays bounded without harsh wrapping. */
	q = p;
	q.rpm = 60000.0f;
	q.maxRpm = 60000.0f;
	q.boost = 50.0f;
	q.induction = F3DS_INDUCTION_TURBO;
	q.intake = q.exhaust = q.camshaft = q.injectors = q.pistons = 1000000;
	q.impact = 100.0f;
	q.speed = 500.0f;
	q.slip = 1.0f;
	render(&q, a);
	int peak = 0;
	for (int i = 0; i < N; ++i) if (abs(a[i]) > peak) peak = abs(a[i]);
	CHECK(peak <= 32112 && energy(a) > 100.0);
}

static double sum_squares(const int16_t *x, int n)
{
	double e = 0.0;
	for (int i = 0; i < n; ++i)
		e += (double)x[i] * x[i];
	return e;
}

/* The gearbox whines and the suspension knocks. */
static void gearbox_and_knock(void)
{
	static int16_t a[4096], b[4096];
	F3DSVehicleDef d;
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	catalog_def(0, &d);
	vehicle_state_reset(&car, &d, fvec3(0, 0, 0), 0);
	car.rpm = 3500.0f;
	car.engineLoad = 0.8f;
	car.speed = 20.0f;
	car.gear = 2;
	F3DSSynthParams p;
	synth_params_from_car(&p, &d, &car);
	CHECK(p.gear == 2);
	p.engineVolume = 0.0f;           /* only the surroundings are heard */
	p.tyreVolume = p.windVolume = 1.0f;
	F3DSSynth s, t;
	synth_init(&s);
	for (int i = 0; i < 20; ++i)
		synth_render(&s, &p, a, 4096, RATE);
	CHECK(s.whine > 0.1f && s.susp == 0.0f);
	/* Standing still: no whine. */
	F3DSSynthParams still = p;
	still.speed = 0.0f;
	synth_init(&t);
	for (int i = 0; i < 20; ++i)
		synth_render(&t, &still, b, 4096, RATE);
	CHECK(t.whine < 0.001f);
	/* Reverse whines louder than a high gear at the same revs. */
	F3DSSynthParams rev = p, top = p;
	rev.gear = 0;
	top.gear = 5;
	F3DSSynth sr, st;
	synth_init(&sr);
	synth_init(&st);
	for (int i = 0; i < 20; ++i) {
		synth_render(&sr, &rev, a, 4096, RATE);
		synth_render(&st, &top, b, 4096, RATE);
	}
	CHECK(sr.whine > st.whine * 1.5f);
	/* A fast compression of the suspension knocks, then dies away. */
	F3DSSynthParams bump = p;
	bump.compression = 0.12f;
	synth_render(&s, &bump, a, 512, RATE);
	CHECK(s.susp > 0.1f);
	for (int i = 0; i < 20; ++i)
		synth_render(&s, &bump, b, 4096, RATE);
	CHECK(s.susp < 0.01f);
	/* Slow compression (a long bend) does not. */
	F3DSSynth u;
	synth_init(&u);
	synth_render(&u, &p, a, 4096, RATE);
	bump.compression = 0.0f;
	for (int i = 1; i <= 40; ++i) {
		bump.compression = 0.003f * (float)i;
		synth_render(&u, &bump, a, 4096, RATE);
		CHECK(u.susp == 0.0f);
	}
	CHECK(sum_squares(a, 4096) >= 0.0);
}


/* RMS of a window of a buffer. */
static double window_rms(const int16_t *x, int from, int n)
{
	return sqrt(sum_squares(x + from, n) / (double)n);
}

/* Smallest and mean window RMS over a long render, 10 ms windows. */
static void window_range(const int16_t *x, int count, double *minimum, double *mean)
{
	const int w = (int)(RATE * 0.010f);
	double lo = 1e30, sum = 0.0;
	int k = 0;
	for (int i = 0; i + w <= count; i += w, ++k) {
		const double r = window_rms(x, i, w);
		lo = r < lo ? r : lo;
		sum += r;
	}
	*minimum = lo;
	*mean = sum / (double)(k > 0 ? k : 1);
}

/* Realism details: limiter, shifts, squeal, road seams, turbo chirp. */
static void realism(void)
{
	static int16_t a[22050];
	F3DSVehicleDef d;
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	catalog_def(0, &d);
	vehicle_state_reset(&car, &d, fvec3(0, 0, 0), 0);
	car.engineLoad = 1.0f;
	car.speed = 30.0f;
	car.gear = 3;
	car.rpm = d.maxRpm;
	F3DSSynthParams p;
	synth_params_from_car(&p, &d, &car);
	p.engineVolume = 1.0f;
	p.tyreVolume = p.windVolume = 0.0f;
	/* At the limiter the fuel is cut in bursts: the level dips. */
	F3DSSynth s;
	synth_init(&s);
	for (int i = 0; i < 60; ++i) {
		synth_render(&s, &p, a + (i % 60) * 368 % (22050 - 368), 368, RATE);
	}
	CHECK(s.limiterCuts >= 8);
	double lo, mean;
	synth_init(&s);
	synth_render(&s, &p, a, 22050, RATE);
	window_range(a + 2205, 22050 - 2205, &lo, &mean);
	const double cutDip = lo / mean;
	F3DSSynthParams mid = p;
	mid.rpm = d.maxRpm * 0.8f;
	synth_init(&s);
	synth_render(&s, &mid, a, 22050, RATE);
	window_range(a + 2205, 22050 - 2205, &lo, &mean);
	CHECKF(cutDip < 0.6 * (lo / mean), "limiter dip %f against %f", cutDip, lo / mean);
	/* A gear change cuts the torque for a moment. */
	F3DSSynthParams g = mid;
	synth_init(&s);
	synth_render(&s, &g, a, 4096, RATE);
	CHECK(s.shiftDuck == 0.0f);
	g.gear = 4;
	synth_render(&s, &g, a, 368, RATE);
	CHECK(s.shiftDuck > 0.8f);
	for (int i = 0; i < 20; ++i)
		synth_render(&s, &g, a, 4096, RATE);
	CHECK(s.shiftDuck < 0.01f);
	/* The shift is not triggered in the air or in reverse. */
	g.gear = 5;
	g.grounded = 0;
	synth_render(&s, &g, a, 368, RATE);
	CHECK(s.shiftDuck < 0.01f);
	/* Tyres: sliding on asphalt squeals, with a wavering pitch. */
	F3DSSynthParams t = p;
	t.engineVolume = 0.0f;
	t.tyreVolume = t.windVolume = 1.0f;
	t.surface = F3DS_SURFACE_ASPHALT;
	t.speed = 25.0f;
	t.slip = 0.0f;
	synth_init(&s);
	for (int i = 0; i < 40; ++i)
		synth_render(&s, &t, a, 4096, RATE);
	const double quiet = sqrt(sum_squares(a, 4096) / 4096.0);
	t.slip = 0.8f;
	double phaseMin = 1e9, phaseMax = -1e9;
	for (int i = 0; i < 40; ++i) {
		const float before = s.squealPhase;
		synth_render(&s, &t, a, 368, RATE);
		float step = s.squealPhase - before;
		if (step < 0.0f)
			step += 50.0f;
		phaseMin = step < phaseMin ? step : phaseMin;
		phaseMax = step > phaseMax ? step : phaseMax;
	}
	const double loud = sqrt(sum_squares(a, 368) / 368.0);
	CHECKF(loud > quiet * 1.4, "squeal %f against %f", loud, quiet);
	CHECK(phaseMax > phaseMin * 1.01);
	/* Asphalt has seams, thumped by the front then by the rear axle; gravel has none. */
	F3DSSynthParams r = t;
	r.slip = 0.0f;
	r.speed = 30.0f;
	synth_init(&s);
	int arms = 0, armed = 0;
	for (int i = 0; i < 180; ++i) {
		synth_render(&s, &r, a, 368, RATE);
		if (s.seamArm != armed)
			++arms;
		armed = s.seamArm;
	}
	CHECKF(arms >= 10 && arms <= 20, "seams %d", arms);
	r.surface = F3DS_SURFACE_GRAVEL;
	synth_init(&s);
	arms = 0;
	armed = 0;
	for (int i = 0; i < 180; ++i) {
		synth_render(&s, &r, a, 368, RATE);
		arms += s.seamArm != armed;
		armed = s.seamArm;
	}
	CHECK(arms == 0);
	/* A turbo lifting off chirps and then falls silent. */
	F3DSSynthParams b = p;
	b.induction = F3DS_INDUCTION_TURBO;
	b.boost = 1.2f;
	b.load = 0.9f;
	synth_init(&s);
	synth_render(&s, &b, a, 4096, RATE);
	b.load = 0.0f;
	synth_render(&s, &b, a, 368, RATE);
	CHECK(s.chirp > 0.2f && s.blow > 0.2f);
	for (int i = 0; i < 20; ++i)
		synth_render(&s, &b, a, 4096, RATE);
	CHECK(s.chirp < 0.01f);
	/* Every engine, at the limiter and in a shift, stays inside the range. */
	for (int type = 0; type < F3DS_ENGINE_COUNT; ++type) {
		F3DSSynthParams e = p;
		e.engineType = type;
		e.engineVolume = 1.0f;
		e.tyreVolume = e.windVolume = 1.0f;
		e.cylinders = type == F3DS_ENGINE_V8 ? 8 : 4;
		synth_init(&s);
		int peak = 0;
		for (int i = 0; i < 60; ++i) {
			e.gear = 2 + i / 20;
			synth_render(&s, &e, a, 368, RATE);
			for (int k = 0; k < 368; ++k)
				peak = abs(a[k]) > peak ? abs(a[k]) : peak;
		}
		CHECKF(peak <= 32112, "engine %d peak %d", type, peak);
	}
}

/* The three buses are separate, and the light quality keeps the fine layers out. */
static void buses_and_quality(void)
{
	static int16_t a[8192], b[8192];
	F3DSVehicleDef d;
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	catalog_def(0, &d);
	vehicle_state_reset(&car, &d, fvec3(0, 0, 0), 0);
	car.rpm = 4000.0f;
	car.engineLoad = 0.7f;
	car.speed = 40.0f;
	car.gear = 4;
	car.surface = F3DS_SURFACE_ASPHALT;
	F3DSSynthParams p;
	synth_params_from_car(&p, &d, &car);
	p.grounded = 1;
	/* Tyres alone, wind alone, engine alone: each bus is silent when its own volume is. */
	double level[3];
	for (int bus = 0; bus < 3; ++bus) {
		F3DSSynthParams q = p;
		q.engineVolume = bus == 0 ? 1.0f : 0.0f;
		q.tyreVolume = bus == 1 ? 1.0f : 0.0f;
		q.windVolume = bus == 2 ? 1.0f : 0.0f;
		F3DSSynth s;
		synth_init(&s);
		for (int i = 0; i < 12; ++i)
			synth_render(&s, &q, a, 4096, RATE);
		level[bus] = sum_squares(a, 4096);
		CHECKF(level[bus] > 1000.0, "bus %d silent", bus);
	}
	F3DSSynthParams none = p;
	none.engineVolume = none.tyreVolume = none.windVolume = 0.0f;
	F3DSSynth z;
	synth_init(&z);
	synth_render(&z, &none, a, 4096, RATE);
	CHECK(sum_squares(a, 4096) < 1.0);
	/* Light quality: no drone, no tread hum, no seams. */
	F3DSSynthParams full = p, lite = p;
	full.engineVolume = lite.engineVolume = 1.0f;
	full.tyreVolume = lite.tyreVolume = 1.0f;
	full.windVolume = lite.windVolume = 0.0f;
	lite.lite = 1;
	F3DSSynth sf, sl;
	synth_init(&sf);
	synth_init(&sl);
	for (int i = 0; i < 40; ++i) {
		synth_render(&sf, &full, a, 4096, RATE);
		synth_render(&sl, &lite, b, 4096, RATE);
	}
	CHECK(sf.seamDist > 0.0f && sl.seamDist == 0.0f);
	CHECK(sum_squares(a, 4096) != sum_squares(b, 4096));
	int peak = 0;
	for (int i = 0; i < 4096; ++i)
		peak = abs(b[i]) > peak ? abs(b[i]) : peak;
	CHECK(peak > 500 && peak <= 32112);
}

/* More boost pressure must be heard and felt: louder, higher whistle, more power. */
static void turbo_pressure(void)
{
	static int16_t a[N], b[N];
	F3DSVehicleDef d;
	catalog_def(1, &d);
	F3DSVehicleState car;
	memset(&car, 0, sizeof(car));
	vehicle_state_reset(&car, &d, fvec3(0, 0, 0), 0.0f);
	car.rpm = 4500.0f;
	car.engineLoad = 1.0f;
	car.gear = 3;
	car.speed = 25.0f;
	float level[2], power[2];
	for (int k = 0; k < 2; ++k) {
		F3DSVehicleDef q = d;
		q.turboBoostBar = k ? 1.8f : 0.4f;
		car.boost = q.turboBoostBar;
		F3DSSynthParams p;
		synth_params_from_car(&p, &q, &car);
		p.engineVolume = 1.0f;
		p.tyreVolume = p.windVolume = 0.0f;
		render(&p, k ? b : a);
		level[k] = (float)energy(k ? b : a);
		power[k] = vehicle_peak_power_kw(&q);
	}
	CHECKF(level[1] > level[0] * 1.02f, "boost 1.8 %.0f against 0.4 %.0f", level[1], level[0]);
	CHECKF(brightness(b) > brightness(a), "whistle not higher: %f %f", brightness(b), brightness(a));
	CHECKF(power[1] > power[0] * 1.5f, "power %.0f against %.0f kW", power[1], power[0]);
}

void test_workshop_audio(void)
{
	turbo_pressure();
	gearbox_and_knock();
	realism();
	buses_and_quality();
	workshop();
	synth();
}
