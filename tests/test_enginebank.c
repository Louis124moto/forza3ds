#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "enginebank.h"
#include "engines.h"
#include "synth.h"

#define RATE 22050.0f
#define PHASES (F3DS_BANK_BANDS * F3DS_BANK_LAYERS)

static uint8_t s_blob[4096] __attribute__((aligned(4)));

static void put16(uint8_t *p, unsigned v)
{
	p[0] = (uint8_t)(v & 0xFF);
	p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put32(uint8_t *p, unsigned v)
{
	put16(p, v & 0xFFFF);
	put16(p + 2, (v >> 16) & 0xFFFF);
}

/* Writes one version-2 entry: two bands, two layers. Band 0 is (1000, 2000),
 * band 1 (3000, 5000), all constant loops of 16 samples. */
static size_t build_const(void)
{
	memset(s_blob, 0, sizeof(s_blob));
	memcpy(s_blob, "F3EB", 4);
	put16(s_blob + 4, 2);
	put16(s_blob + 6, 1);
	put16(s_blob + 8, F3DS_ENGINE_I4);
	s_blob[10] = 2;   /* bands */
	s_blob[11] = 2;   /* layers */
	put32(s_blob + 12, 16);
	put32(s_blob + 16, 1000);
	put32(s_blob + 20, 2000);
	static const int16_t values[2][2] = { { 1000, 2000 }, { 3000, 5000 } };
	size_t at = 24;
	for (int band = 0; band < 2; ++band)
		for (int layer = 0; layer < 2; ++layer) {
			put32(s_blob + at, 16);
			int16_t *pcm = (int16_t *)(s_blob + at + 4);
			for (int i = 0; i < 16; ++i)
				pcm[i] = values[band][layer];
			at += 4 + 16 * 2;
		}
	return at;
}

/* A version-1 blob: one band, one layer, a sine. */
static size_t build_sine_v1(void)
{
	memset(s_blob, 0, sizeof(s_blob));
	memcpy(s_blob, "F3EB", 4);
	put16(s_blob + 4, 1);
	put16(s_blob + 6, 1);
	put16(s_blob + 8, F3DS_ENGINE_I4);
	put16(s_blob + 10, 1);
	put32(s_blob + 12, 16);
	put32(s_blob + 16, 1000);
	put32(s_blob + 20, 64);
	int16_t *pcm = (int16_t *)(s_blob + 24);
	for (int i = 0; i < 64; ++i)
		pcm[i] = (int16_t)(18000.0f * sinf(2.0f * F3DS_PI * (float)i / 64.0f));
	return 24 + 4 + 64 * 2;
}

static void format(void)
{
	const size_t size = build_const();
	F3DSEngineBank b;
	CHECK(engine_bank_find(&b, s_blob, size, F3DS_ENGINE_I4));
	CHECK(b.bands == 2 && b.layers == 2);
	CHECK(b.rpm[0] == 1000 && b.rpm[1] == 2000);
	CHECK(b.length[0][0] == 16 && b.length[1][1] == 16);
	CHECK(b.pcm[0][0][0] == 1000 && b.pcm[1][1][0] == 5000);
	/* The old one-layer format still reads. */
	const size_t old = build_sine_v1();
	CHECK(engine_bank_find(&b, s_blob, old, F3DS_ENGINE_I4));
	CHECK(b.bands == 1 && b.layers == 1 && b.length[0][0] == 64);
	/* Another engine has no bank here. */
	CHECK(!engine_bank_find(&b, s_blob, old, F3DS_ENGINE_V8));
	/* Broken blobs are refused, never read out of bounds. */
	uint8_t bad[128];
	memcpy(bad, s_blob, sizeof(bad));
	bad[0] = 'X';
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	CHECK(!engine_bank_find(&b, s_blob, 10, F3DS_ENGINE_I4));
	CHECK(!engine_bank_find(&b, NULL, 0, F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	bad[10] = 0; /* no bands */
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	bad[11] = 9; /* more layers than the player holds */
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	put16(bad + 6, 99); /* more entries than the blob holds */
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	put32(bad + 16, 5000); /* rpms out of order */
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	put32(bad + 24, 100000); /* loop longer than the blob */
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
}

static void playback(void)
{
	const size_t size = build_const();
	F3DSEngineBank b;
	CHECK(engine_bank_find(&b, s_blob, size, F3DS_ENGINE_I4));
	float phase[PHASES] = { 0 };
	/* At a band's RPM its own loop is heard, at the load's layer. */
	CHECK(fabsf(engine_bank_sample(&b, phase, 1000.0f, 0.0f) - 1000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(engine_bank_sample(&b, phase, 1000.0f, 1.0f) - 2000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(engine_bank_sample(&b, phase, 1000.0f, 0.5f) - 1500.0f / 32768.0f) < 1e-6f);
	/* Halfway between bands, everything is mixed halfway. */
	CHECK(fabsf(engine_bank_sample(&b, phase, 1500.0f, 0.0f) - 2000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(engine_bank_sample(&b, phase, 1500.0f, 0.5f) - 2750.0f / 32768.0f) < 1e-6f);
	/* Above the last band the last loop holds, played faster. */
	CHECK(fabsf(engine_bank_sample(&b, phase, 10000.0f, 0.0f) - 3000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(phase[1 * F3DS_BANK_LAYERS] - 7.0f) < 1e-4f);
	/* The positions wrap inside the loops and stay in range. */
	for (int i = 0; i < 1000; ++i) {
		(void)engine_bank_sample(&b, phase, 2500.0f, 0.3f);
		for (int k = 0; k < PHASES; ++k)
			CHECK(phase[k] >= 0.0f && phase[k] < 16.0f);
	}
	/* Nonsense inputs are finite. */
	CHECK(isfinite(engine_bank_sample(&b, phase, -5.0f, 2.0f)));
	CHECK(isfinite(engine_bank_sample(&b, phase, NAN, -1.0f)));
}

static void sampled_voice(void)
{
	const size_t size = build_sine_v1();
	F3DSEngineBank b;
	CHECK(engine_bank_find(&b, s_blob, size, F3DS_ENGINE_I4));
	F3DSSynth s;
	F3DSSynthParams p;
	memset(&p, 0, sizeof(p));
	p.active = true;
	p.rpm = 1000.0f;
	p.idleRpm = 800.0f;
	p.maxRpm = 8000.0f;
	p.load = 0.8f;
	p.cylinders = 4;
	p.engineType = F3DS_ENGINE_I4;
	p.displacementLitres = 2.0f;
	p.engineVolume = 1.0f;
	p.bank = &b;
	synth_init(&s);
	static int16_t out[22050];
	synth_render(&s, &p, out, 22050, RATE);
	double sum = 0.0;
	int peak = 0;
	for (int i = 11025; i < 22050; ++i) {
		sum += (double)out[i] * out[i];
		peak = abs(out[i]) > peak ? abs(out[i]) : peak;
	}
	const double rms = sqrt(sum / 11025.0) / 32768.0;
	printf("  sampled voice: rms %.4f, peak %.3f\n", rms, (double)peak / 32768.0);
	CHECK(rms > 0.01 && peak < 32767);
	/* Without a bank the same engine is still synthesised. */
	p.bank = NULL;
	synth_init(&s);
	synth_render(&s, &p, out, 22050, RATE);
	double sum2 = 0.0;
	for (int i = 11025; i < 22050; ++i)
		sum2 += (double)out[i] * out[i];
	CHECK(sqrt(sum2 / 11025.0) / 32768.0 > 0.01);
}

/* The bank shipped in data/ must parse for every family and play in range:
 * the generated asset is checked by the same tests as the player. */
static void shipped_bank(void)
{
	FILE *f = fopen("data/eng_banks.bin", "rb");
	CHECK(f != NULL);
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	const long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *blob = malloc((size_t)size);
	CHECK(blob && fread(blob, 1, (size_t)size, f) == (size_t)size);
	fclose(f);
	if (!blob)
		return;
	float phase[PHASES] = { 0 };
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		F3DSEngineBank b;
		CHECKF(engine_bank_find(&b, blob, (size_t)size, t), "engine %d missing", t);
		if (!engine_bank_find(&b, blob, (size_t)size, t))
			continue;
		CHECK(b.bands >= 1 && b.layers == F3DS_BANK_LAYERS);
		for (int i = 0; i < 20000; ++i) {
			const float rpm = 600.0f + 12400.0f * (float)(i % 1000) / 1000.0f;
			const float s = engine_bank_sample(&b, phase, rpm, (float)(i % 100) / 100.0f);
			if (!(s > -1.5f && s < 1.5f)) {
				CHECKF(0, "engine %d out of range: %f", t, s);
				break;
			}
		}
	}
	free(blob);
}

void test_enginebank(void)
{
	printf("enginebank\n");
	format();
	playback();
	sampled_voice();
	shipped_bank();
}
