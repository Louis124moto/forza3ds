#include "test.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "enginebank.h"
#include "engines.h"
#include "synth.h"

#define RATE 22050.0f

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

/* A blob with one I4 bank of two constant loops: 1000 at 1000 rpm, 3000 at
 * 2000 rpm. Returns its size. */
static size_t build_const(void)
{
	memset(s_blob, 0, sizeof(s_blob));
	memcpy(s_blob, "F3EB", 4);
	put16(s_blob + 4, 1);
	put16(s_blob + 6, 1);
	put16(s_blob + 8, F3DS_ENGINE_I4);
	put16(s_blob + 10, 2);
	put32(s_blob + 12, 16);
	put32(s_blob + 16, 1000);
	put32(s_blob + 20, 2000);
	size_t at = 24;
	for (int band = 0; band < 2; ++band) {
		put32(s_blob + at, 16);
		int16_t *pcm = (int16_t *)(s_blob + at + 4);
		for (int i = 0; i < 16; ++i)
			pcm[i] = (int16_t)(band ? 3000 : 1000);
		at += 4 + 16 * 2;
	}
	return at;
}

/* A one-band I4 bank holding a sine, for the synthesiser. */
static size_t build_sine(void)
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
	CHECK(b.bands == 2 && b.rpm[0] == 1000 && b.rpm[1] == 2000);
	CHECK(b.length[0] == 16 && b.length[1] == 16);
	CHECK(b.pcm[0][0] == 1000 && b.pcm[1][0] == 3000);
	/* Another engine has no bank here. */
	CHECK(!engine_bank_find(&b, s_blob, size, F3DS_ENGINE_V8));
	/* Broken blobs are refused, never read out of bounds. */
	uint8_t bad[128];
	memcpy(bad, s_blob, sizeof(bad));
	bad[0] = 'X';
	CHECK(!engine_bank_find(&b, bad, sizeof(bad), F3DS_ENGINE_I4));
	CHECK(!engine_bank_find(&b, s_blob, 10, F3DS_ENGINE_I4));
	CHECK(!engine_bank_find(&b, NULL, 0, F3DS_ENGINE_I4));
	memcpy(bad, s_blob, sizeof(bad));
	put16(bad + 10, 0); /* no bands */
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
	float phase[F3DS_BANK_BANDS] = { 0 };
	/* At a band's RPM its own loop is heard, unshifted. */
	CHECK(fabsf(engine_bank_sample(&b, phase, 1000.0f) - 1000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(phase[0] - 1.0f) < 1e-5f);
	/* Halfway, the two loops are mixed halfway. */
	CHECK(fabsf(engine_bank_sample(&b, phase, 1500.0f) - 2000.0f / 32768.0f) < 1e-6f);
	/* Above the last band the last loop holds, played faster. */
	const float top = engine_bank_sample(&b, phase, 10000.0f);
	CHECK(fabsf(top - 3000.0f / 32768.0f) < 1e-6f);
	CHECK(fabsf(phase[1] - 5.25f) < 1e-4f); /* 2000 rpm: +1, then clamped to 4x */
	/* The position wraps inside the loop and stays in range. */
	for (int i = 0; i < 1000; ++i) {
		(void)engine_bank_sample(&b, phase, 2500.0f);
		CHECK(phase[0] >= 0.0f && phase[0] < (float)b.length[0]);
		CHECK(phase[1] >= 0.0f && phase[1] < (float)b.length[1]);
	}
	/* Nonsense RPMs are finite. */
	CHECK(isfinite(engine_bank_sample(&b, phase, -5.0f)));
	CHECK(isfinite(engine_bank_sample(&b, phase, NAN)));
}

static void sampled_voice(void)
{
	const size_t size = build_sine();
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

void test_enginebank(void)
{
	printf("enginebank\n");
	format();
	playback();
	sampled_voice();
}
