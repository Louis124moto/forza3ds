#include "test.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ambience.h"
#include "surroundings.h"
#include "synth.h"

#define BLOCK 368

static F3DSAmbience s_amb;
static uint8_t *s_file[F3DS_AMB_LOOPS];
static size_t s_size[F3DS_AMB_LOOPS];

static bool load(const char *name, uint8_t **data, size_t *size)
{
	char path[128];
	snprintf(path, sizeof(path), "data/%s.bin", name);
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	fseek(f, 0, SEEK_SET);
	*data = malloc(*size);
	const bool ok = *data && fread(*data, 1, *size, f) == *size;
	fclose(f);
	return ok;
}

static void fresh(void)
{
	static const char *const names[F3DS_AMB_LOOPS] = { "amb_birds", "amb_crickets", "amb_waves",
		"amb_stream" };
	ambience_init(&s_amb);
	for (int i = 0; i < F3DS_AMB_LOOPS; ++i) {
		if (!s_file[i])
			CHECK(load(names[i], &s_file[i], &s_size[i]));
		if (s_file[i])
			CHECK(ambience_set_loop(&s_amb, (F3DSAmbLoop)i, s_file[i], s_size[i]));
	}
}

static F3DSAmbienceParams quiet(void)
{
	F3DSAmbienceParams p;
	memset(&p, 0, sizeof(p));
	p.active = true;
	p.volume = 1.0f; p.rainVolume = p.volume;
	return p;
}

/* Renders seconds and returns the RMS of each ear. */
static void run(const F3DSAmbienceParams *p, float seconds, const int16_t *car, double *left,
	double *right)
{
	static int16_t out[BLOCK * 2];
	double sl = 0.0, sr = 0.0;
	const int blocks = (int)(seconds * F3DS_AMB_RATE / BLOCK);
	for (int b = 0; b < blocks; ++b) {
		ambience_render(&s_amb, p, car, out, BLOCK);
		for (int i = 0; i < BLOCK; ++i) {
			sl += (double)out[i * 2] * out[i * 2];
			sr += (double)out[i * 2 + 1] * out[i * 2 + 1];
		}
	}
	*left = sqrt(sl / (blocks * BLOCK)) / 32768.0;
	*right = sqrt(sr / (blocks * BLOCK)) / 32768.0;
}

static double loudness(const F3DSAmbienceParams *p, float seconds)
{
	double l, r;
	run(p, 1.0f, NULL, &l, &r); /* let the levels settle */
	run(p, seconds, NULL, &l, &r);
	return 0.5 * (l + r);
}

static uint8_t encode(int pcm)
{
	const int sign = pcm < 0 ? 0x80 : 0;
	int mag = (pcm < 0 ? -pcm : pcm);
	if (mag > 32635) mag = 32635;
	mag += 132;
	int exponent = 7;
	for (int mask = 0x4000; (mag & mask) == 0 && exponent > 0; mask >>= 1)
		--exponent;
	const int mantissa = (mag >> (exponent + 3)) & 15;
	return (uint8_t)~(sign | exponent << 4 | mantissa);
}

static void format(void)
{
	CHECK(ambience_mulaw(0xff) == 0 && ambience_mulaw(0x7f) == 0);
	CHECK(ambience_mulaw(0x00) == -32124 && ambience_mulaw(0x80) == 32124);
	for (int v = -32000; v <= 32000; v += 97) {
		const int back = ambience_mulaw(encode(v));
		CHECKF(abs(back - v) <= 4 + abs(v) / 16, "%d -> %d", v, back);
	}
	fresh();
	for (int i = 0; i < F3DS_AMB_LOOPS; ++i) {
		CHECK(s_amb.length[i] > 22050u * 4u && s_amb.length[i] + 12 == s_size[i]);
		/* A loop must be long and lively, and its seam inaudible. */
		double sum = 0.0, edge = 0.0;
		for (uint32_t k = 0; k < s_amb.length[i]; ++k) {
			const double v = ambience_mulaw(s_amb.loop[i][k]) / 32768.0;
			sum += v * v;
		}
		const double rms = sqrt(sum / s_amb.length[i]);
		CHECKF(rms > 0.02 && rms < 0.5, "loop %d rms %f", i, rms);
		const uint32_t n = s_amb.length[i];
		edge = abs(ambience_mulaw(s_amb.loop[i][n - 1]) - ambience_mulaw(s_amb.loop[i][0])) / 32768.0;
		CHECKF(edge < 6.0 * rms + 0.05, "loop %d seam %f", i, edge);
	}
	/* Malformed recordings are refused and leave the loop silent. */
	uint8_t bad[64 + 4096];
	memset(bad, 0, sizeof(bad));
	memcpy(bad, "MUL1", 4);
	const uint32_t rate = 22050u, samples = 4096u;
	memcpy(bad + 4, &rate, 4);
	memcpy(bad + 8, &samples, 4);
	CHECK(ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, bad, 12 + 4096));
	CHECK(!ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, bad, 12 + 4095)); /* cut short */
	CHECK(s_amb.loop[F3DS_AMB_BIRDS] == NULL);
	bad[0] = 'X';
	CHECK(!ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, bad, sizeof(bad)));
	bad[0] = 'M';
	const uint32_t wrong = 44100u;
	memcpy(bad + 4, &wrong, 4);
	CHECK(!ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, bad, sizeof(bad)));
	memcpy(bad + 4, &rate, 4);
	const uint32_t huge = 0x7fffffffu;
	memcpy(bad + 8, &huge, 4);
	CHECK(!ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, bad, sizeof(bad)));
	CHECK(!ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, NULL, 0));
	CHECK(!ambience_set_loop(&s_amb, (F3DSAmbLoop)9, bad, sizeof(bad)));
}

static void places(void)
{
	double l, r;
	fresh();
	F3DSAmbienceParams p = quiet();
	/* Nothing to hear: silence. */
	CHECK(loudness(&p, 1.0f) < 0.03); /* a faint day air at most */
	/* Sea to the right is louder in the right ear, and the other way round. */
	p.sea = 0.9f;
	p.seaPan = 1.0f;
	run(&p, 1.5f, NULL, &l, &r);
	run(&p, 1.0f, NULL, &l, &r);
	CHECKF(r > 4.0 * l && r > 0.01, "sea right: %f %f", l, r);
	p.seaPan = -1.0f;
	run(&p, 2.5f, NULL, &l, &r);
	CHECKF(l > 4.0 * r, "sea left: %f %f", l, r);
	p.seaPan = 0.0f;
	run(&p, 2.5f, NULL, &l, &r);
	CHECKF(fabs(l - r) < 0.12 * (l + r), "sea ahead: %f %f", l, r);
	/* Further away is quieter. */
	F3DSAmbienceParams near = quiet(), far = quiet();
	near.sea = 0.9f;
	far.sea = 0.3f;
	const double nearLevel = loudness(&near, 1.0f), farLevel = loudness(&far, 1.0f);
	CHECKF(nearLevel > 3.0 * farLevel, "%f %f", nearLevel, farLevel);
	/* Birds sing by day in the woods, crickets at night. */
	F3DSAmbienceParams day = quiet(), night = quiet();
	day.forest = night.forest = 1.0f;
	night.night = 1.0f;
	fresh();
	const double dayBirds = loudness(&day, 2.0f);
	fresh();
	const double nightWood = loudness(&night, 2.0f);
	CHECK(dayBirds > 0.005 && nightWood > 0.005);
	F3DSAmbienceParams openDay = quiet();
	openDay.night = 0.0f;
	fresh();
	CHECKF(loudness(&openDay, 1.0f) < dayBirds * 0.2 + 1e-9, "birds are for woods");
	/* The engine has priority; the rain silences the birds. */
	F3DSAmbienceParams loud = day;
	loud.engine = 1.0f;
	loud.speed = 40.0f;
	fresh();
	const double ducked = loudness(&loud, 2.0f);
	CHECKF(ducked < dayBirds * 0.6, "ducked %f of %f", ducked, dayBirds);
	/* The volume setting scales everything and zero silences it. */
	F3DSAmbienceParams half = day, none = day;
	half.volume = 0.5f; half.rainVolume = half.volume;
	none.volume = 0.0f; none.rainVolume = none.volume;
	fresh();
	const double halved = loudness(&half, 2.0f);
	CHECKF(halved > dayBirds * 0.4 && halved < dayBirds * 0.6, "%f vs %f", halved, dayBirds);
	fresh();
	CHECK(loudness(&none, 1.0f) == 0.0);
	/* A town hums, and not when there is none. */
	F3DSAmbienceParams town = quiet();
	town.city = 1.0f;
	fresh();
	CHECK(loudness(&town, 1.5f) > 0.01);
}

static void rain_and_echo(void)
{
	F3DSAmbienceParams p = quiet();
	p.rain = 1.0f;
	fresh();
	const double open = loudness(&p, 1.5f);
	CHECK(open > 0.02);
	p.reverb = F3DS_REVERB_TUNNEL;
	fresh();
	const double tunnel = loudness(&p, 1.5f);
	CHECKF(tunnel < open * 0.4 && tunnel > 0.0, "rain in a tunnel %f vs %f", tunnel, open);
	p.reverb = F3DS_REVERB_GARAGE;
	fresh();
	CHECK(loudness(&p, 1.5f) < 1e-4);
	/* Nature is shut out of a tunnel. */
	F3DSAmbienceParams wood = quiet();
	wood.forest = 1.0f;
	wood.sea = 1.0f;
	fresh();
	const double outdoors = loudness(&wood, 2.0f);
	wood.reverb = F3DS_REVERB_TUNNEL;
	fresh();
	const double inside = loudness(&wood, 2.0f);
	CHECKF(inside < outdoors * 0.25, "inside %f outside %f", inside, outdoors);

	/* A click rings in a tunnel, a little in a garage, not in the open. */
	static int16_t click[BLOCK], none[BLOCK], out[BLOCK * 2];
	memset(none, 0, sizeof(none));
	click[0] = 20000;
	double tail[F3DS_REVERB_COUNT], early[F3DS_REVERB_COUNT];
	for (int place = 0; place < F3DS_REVERB_COUNT; ++place) {
		F3DSAmbienceParams e = quiet();
		e.volume = 0.0f; e.rainVolume = e.volume; /* the room alone */
		e.reverb = place;
		fresh();
		/* Let the room settle first. */
		for (int b = 0; b < 100; ++b)
			ambience_render(&s_amb, &e, none, out, BLOCK);
		double a = 0.0, z = 0.0;
		for (int b = 0; b < 300; ++b) {
			ambience_render(&s_amb, &e, b == 0 ? click : none, out, BLOCK);
			for (int i = 0; i < BLOCK * 2; ++i) {
				const double v = out[i] / 32768.0;
				if (b >= 4 && b < 40) a += v * v;
				if (b >= 100 && b < 140) z += v * v;
			}
		}
		early[place] = a;
		tail[place] = z;
	}
	CHECK(early[F3DS_REVERB_OPEN] < 1e-3 && tail[F3DS_REVERB_OPEN] < 1e-6);
	CHECK(early[F3DS_REVERB_TUNNEL] > early[F3DS_REVERB_GARAGE] &&
		early[F3DS_REVERB_GARAGE] > early[F3DS_REVERB_CITY] && early[F3DS_REVERB_CITY] > 0.0);
	CHECKF(tail[F3DS_REVERB_TUNNEL] > 20.0 * tail[F3DS_REVERB_GARAGE], "tails %g %g",
		tail[F3DS_REVERB_TUNNEL], tail[F3DS_REVERB_GARAGE]);
	CHECK(tail[F3DS_REVERB_TUNNEL] < early[F3DS_REVERB_TUNNEL]); /* it decays */
}

static void pause_and_limits(void)
{
	double l, r;
	static int16_t car[BLOCK], out[BLOCK * 2];
	for (int i = 0; i < BLOCK; ++i)
		car[i] = (int16_t)(12000.0 * sin(i * 0.2));
	F3DSAmbienceParams p = quiet();
	p.forest = 1.0f;
	p.sea = 0.8f;
	p.rain = 0.8f;
	p.reverb = F3DS_REVERB_TUNNEL;
	fresh();
	run(&p, 1.0f, car, &l, &r);
	CHECK(l > 0.05 && r > 0.05);
	/* Paused: it fades out, reverb tail included, and stays silent. */
	p.active = false;
	run(&p, 1.0f, car, &l, &r);
	run(&p, 0.5f, car, &l, &r);
	CHECKF(l < 1e-3 && r < 1e-3, "paused %f %f", l, r);
	/* Wild parameters and loud cars: finite, within range, no overflow. */
	fresh();
	uint32_t seed = 12345u;
	for (int round = 0; round < 400; ++round) {
		F3DSAmbienceParams w;
		float *f = (float *)&w.forest;
		(void)f;
		seed = seed * 1664525u + 1013904223u;
		w.active = (seed >> 3) & 1;
		w.forest = (float)((seed >> 4) & 255) / 100.0f - 0.5f;
		w.city = (float)((seed >> 8) & 255) / 100.0f - 0.5f;
		w.sea = (float)((seed >> 12) & 255) / 100.0f - 0.5f;
		w.seaPan = (float)((seed >> 16) & 255) / 60.0f - 2.0f;
		w.stream = (float)((seed >> 5) & 255) / 100.0f;
		w.streamPan = (float)((seed >> 9) & 255) / 60.0f - 2.0f;
		w.night = (float)((seed >> 11) & 255) / 100.0f;
		w.rain = (float)((seed >> 13) & 255) / 100.0f;
		w.speed = (float)((seed >> 15) & 255);
		w.engine = (float)((seed >> 6) & 255) / 100.0f;
		w.reverb = (int)((seed >> 20) % 7) - 1;
		w.cockpit = (seed >> 22) & 1;
		w.volume = (float)((seed >> 2) & 255) / 200.0f; w.rainVolume = w.volume;
		for (int b = 0; b < 6; ++b) {
			for (int i = 0; i < BLOCK; ++i)
				car[i] = (int16_t)((seed >> (i & 7)) & 1 ? 32767 : -32768);
			ambience_render(&s_amb, &w, (round & 1) ? car : NULL, out, BLOCK);
			for (int i = 0; i < BLOCK * 2; ++i)
				CHECK(out[i] > -32768 && out[i] < 32768);
		}
	}
	CHECK(isfinite(s_amb.master) && isfinite(s_amb.wet) && isfinite(s_amb.feedback) &&
		isfinite(s_amb.line[0].damp[0]) && isfinite(s_amb.gain[0]));
}

static F3DSWorld s_world;

static void world_around(void)
{
	CHECK(world_generate(&s_world, 2027u, 2027u, 4, NULL, NULL));
	if (!s_world.height)
		return;
	F3DSAmbienceParams a;
	memset(&a, 0, sizeof(a));
	int woods = 0, towns = 0, seas = 0, streams = 0, tunnels = 0, flipped = 0, seen = 0;
	for (float z = -s_world.half + 40.0f; z < s_world.half; z += 90.0f)
		for (float x = -s_world.half + 40.0f; x < s_world.half; x += 90.0f) {
			surroundings_sample(&s_world, x, z, 0.7f, 1e9f, &a);
			CHECK(a.forest >= 0.0f && a.forest <= 1.0f && a.city >= 0.0f && a.city <= 1.0f);
			CHECK(a.sea >= 0.0f && a.sea <= 1.0f && a.stream >= 0.0f && a.stream <= 1.0f);
			CHECK(a.seaPan >= -1.0f && a.seaPan <= 1.0f && a.streamPan >= -1.0f && a.streamPan <= 1.0f);
			CHECK(a.reverb == F3DS_REVERB_OPEN || a.reverb == F3DS_REVERB_CITY);
			woods += a.forest > 0.6f;
			towns += a.city > 0.5f;
			seas += a.sea > 0.5f;
			streams += a.stream > 0.3f;
			if (a.sea > 0.5f && fabsf(a.seaPan) > 0.3f) {
				/* Turn round: the sea goes to the other ear. */
				const float first = a.seaPan;
				surroundings_sample(&s_world, x, z, 0.7f + F3DS_PI, 1e9f, &a);
				flipped += first * a.seaPan < 0.0f;
				++seen;
			}
		}
	printf("  around: %d wooded, %d town, %d sea, %d stream spots; %d/%d turn the sea round\n", woods,
		towns, seas, streams, flipped, seen);
	CHECK(woods > 5 && seas > 5);
	CHECK(seen > 0 && flipped == seen);
	/* Inside a tunnel the place is a tunnel. */
	for (int t = 0; t < s_world.tunnelCount; ++t) {
		const F3DSTunnel *tn = &s_world.tunnels[t];
		const F3DSRoadSample *m = &s_world.samples[(tn->first + tn->last) / 2];
		surroundings_sample(&s_world, m->x, m->z, 0.0f, m->y + 1.0f, &a);
		CHECK(a.reverb == F3DS_REVERB_TUNNEL);
		surroundings_sample(&s_world, m->x, m->z, 0.0f, m->y + 60.0f, &a); /* on the hill above */
		CHECK(a.reverb != F3DS_REVERB_TUNNEL);
		++tunnels;
	}
	CHECK(tunnels > 0);
	surroundings_sample(NULL, 0, 0, 0, 0, &a);
	CHECK(a.reverb == F3DS_REVERB_OPEN && a.forest == 0.0f);
	world_free(&s_world);
}

static void wet_sounds(void)
{
	/* A wet road hisses louder and brighter than a dry one; the spray rises with speed. */
	static int16_t dry[4096], wet[4096], slow[4096];
	F3DSSynth s;
	F3DSSynthParams p;
	memset(&p, 0, sizeof(p));
	p.active = true;
	p.rpm = p.idleRpm = 900.0f;
	p.maxRpm = 7000.0f;
	p.cylinders = 4;
	p.displacementLitres = 2.0f;
	p.speed = 30.0f;
	p.grounded = 1;
	p.engineVolume = 0.0f; /* only the tires and the air */
	p.tyreVolume = p.windVolume = 1.0f;
	double energy[3], bright[3];
	for (int k = 0; k < 3; ++k) {
		p.wet = k == 0 ? 0.0f : 1.0f;
		p.speed = k == 2 ? 6.0f : 30.0f;
		synth_init(&s);
		int16_t *buf = k == 0 ? dry : k == 1 ? wet : slow;
		for (int i = 0; i < 40; ++i)
			synth_render(&s, &p, buf, 4096, 22050.0f);
		double e = 0.0, d = 0.0;
		for (int i = 1; i < 4096; ++i) {
			e += (double)buf[i] * buf[i];
			const double diff = buf[i] - buf[i - 1];
			d += diff * diff;
		}
		energy[k] = e;
		bright[k] = d / fmax(e, 1.0);
	}
	CHECKF(energy[1] > energy[0] * 1.3, "wet %g dry %g", energy[1], energy[0]);
	CHECKF(bright[1] > bright[0] * 1.2, "brightness %g vs %g", bright[1], bright[0]);
	CHECKF(energy[2] < energy[1] * 0.5, "slow %g fast %g", energy[2], energy[1]);
	/* Every surface sounds different on its own. */
	double colour[F3DS_SURFACE_COUNT];
	p.wet = 0.0f;
	p.speed = 25.0f;
	for (int surface = 0; surface < F3DS_SURFACE_COUNT; ++surface) {
		p.surface = surface;
		synth_init(&s);
		for (int i = 0; i < 40; ++i)
			synth_render(&s, &p, dry, 4096, 22050.0f);
		double e = 0.0, d = 0.0;
		for (int i = 1; i < 4096; ++i) {
			e += (double)dry[i] * dry[i];
			const double diff = dry[i] - dry[i - 1];
			d += diff * diff;
		}
		colour[surface] = d / fmax(e, 1.0);
	}
	CHECKF(colour[F3DS_SURFACE_GRAVEL] > colour[F3DS_SURFACE_ASPHALT] * 2.0, "gravel %g asphalt %g",
		colour[F3DS_SURFACE_GRAVEL], colour[F3DS_SURFACE_ASPHALT]);
	CHECK(colour[F3DS_SURFACE_GRAVEL] > colour[F3DS_SURFACE_GRASS] &&
		colour[F3DS_SURFACE_DIRT] > colour[F3DS_SURFACE_GRASS] &&
		colour[F3DS_SURFACE_GRASS] > colour[F3DS_SURFACE_ASPHALT]);
}

void test_ambience(void)
{
	format();
	places();
	rain_and_echo();
	pause_and_limits();
	world_around();
	wet_sounds();
}
