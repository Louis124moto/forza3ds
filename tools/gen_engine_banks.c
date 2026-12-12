/* Renders the sampled engine banks of data/eng_banks.bin.
 *
 *     cc -O2 -Iinclude/forza3ds tools/gen_engine_banks.c \
 *        source/audio/synth.c source/vehicle/engines.c -lm -o gen_engine_banks
 *     ./gen_engine_banks data/eng_banks.bin
 *
 * Each engine family gets four seamless loops (one per RPM band), rendered by
 * the same voice the game synthesises, crossfaded end into start and
 * normalised together. Replacing these loops by real recordings later needs
 * no code change: only this tool and the blob are replaced.
 */
#include "synth.h"
#include "engines.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define RATE 22050
#define LOOP 11025        /* 0.5 s at the mixer rate */
#define FADE 2205         /* 0.1 s folded from the tail into the head */
#define SETTLE 11025      /* discarded before the loop: filters and phases settle */
#define TOTAL (SETTLE + LOOP + FADE)
#define BANDS F3DS_BANK_BANDS
#define LAYERS F3DS_BANK_LAYERS

typedef struct {
	int type, cylinders;
	float idle, max;
} Family;

static const Family FAMILY[F3DS_ENGINE_COUNT] = {
	[F3DS_ENGINE_I4] = { F3DS_ENGINE_I4, 4, 800.0f, 7600.0f },
	[F3DS_ENGINE_BOXER4] = { F3DS_ENGINE_BOXER4, 4, 800.0f, 7200.0f },
	[F3DS_ENGINE_I3] = { F3DS_ENGINE_I3, 3, 900.0f, 7000.0f },
	[F3DS_ENGINE_V6] = { F3DS_ENGINE_V6, 6, 750.0f, 7200.0f },
	[F3DS_ENGINE_I6] = { F3DS_ENGINE_I6, 6, 800.0f, 7500.0f },
	[F3DS_ENGINE_V8] = { F3DS_ENGINE_V8, 8, 700.0f, 6800.0f },
	[F3DS_ENGINE_V10] = { F3DS_ENGINE_V10, 10, 800.0f, 8500.0f },
	[F3DS_ENGINE_V12] = { F3DS_ENGINE_V12, 12, 700.0f, 8000.0f },
	[F3DS_ENGINE_ROTARY] = { F3DS_ENGINE_ROTARY, 2, 900.0f, 9000.0f },
	[F3DS_ENGINE_ELECTRIC] = { F3DS_ENGINE_ELECTRIC, 0, 600.0f, 13000.0f },
	[F3DS_ENGINE_DIESEL] = { F3DS_ENGINE_DIESEL, 4, 650.0f, 4800.0f },
	[F3DS_ENGINE_V2] = { F3DS_ENGINE_V2, 2, 900.0f, 5600.0f },
	[F3DS_ENGINE_TWO_STROKE] = { F3DS_ENGINE_TWO_STROKE, 3, 950.0f, 7500.0f },
	[F3DS_ENGINE_W16] = { F3DS_ENGINE_W16, 16, 700.0f, 6800.0f },
};

static int16_t s_loop[F3DS_ENGINE_COUNT][BANDS][LAYERS][LOOP];

static void render_loop(const Family *f, float rpm, float load, int16_t *out)
{
	static int16_t buf[TOTAL];
	F3DSSynth s;
	F3DSSynthParams p;
	synth_init(&s);
	memset(&p, 0, sizeof(p));
	p.active = true;
	p.rpm = rpm;
	p.idleRpm = f->idle;
	p.maxRpm = f->max;
	p.load = load;
	p.cylinders = f->cylinders;
	p.engineType = f->type;
	p.displacementLitres = 2.5f;
	p.engineVolume = 1.0f;
	p.ambienceVolume = 0.0f;
	p.grounded = 1;
	p.surface = F3DS_SURFACE_ASPHALT;
	synth_render(&s, &p, buf, TOTAL, RATE);

	memcpy(out, buf + SETTLE, sizeof(int16_t) * LOOP);
	/* Equal-power fold of the tail into the head: the loop flows into itself. */
	for (int i = 0; i < FADE; ++i) {
		const float th = 0.5f * F3DS_PI * (float)i / (float)FADE;
		const float a = (float)out[i] * cosf(th);
		const float b = (float)buf[SETTLE + LOOP + i] * sinf(th);
		out[i] = (int16_t)(a + b);
	}
}

static void put16(FILE *f, unsigned v)
{
	fputc((int)(v & 0xFF), f);
	fputc((int)((v >> 8) & 0xFF), f);
}

static void put32(FILE *f, unsigned long v)
{
	put16(f, (unsigned)(v & 0xFFFF));
	put16(f, (unsigned)((v >> 16) & 0xFFFF));
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "data/eng_banks.bin";
	int peak = 0;
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		const Family *f = &FAMILY[t];
		for (int b = 0; b < BANDS; ++b) {
			const float share = (float)b / (float)(BANDS - 1);
			for (int l = 0; l < LAYERS; ++l) {
				/* Closed throttle, then open: the player blends them. */
				const float load = l ? 0.9f : 0.15f;
				render_loop(f, f->idle + (f->max - f->idle) * share, load, s_loop[t][b][l]);
				for (int i = 0; i < LOOP; ++i) {
					const int v = abs(s_loop[t][b][l][i]);
					peak = v > peak ? v : peak;
				}
			}
		}
	}
	if (peak <= 0) {
		fprintf(stderr, "gen_engine_banks: the engine voice rendered silence\n");
		return 1;
	}
	const float gain = 0.72f * 32767.0f / (float)peak;

	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		return 1;
	}
	fwrite("F3EB", 1, 4, f);
	put16(f, 2);
	put16(f, F3DS_ENGINE_COUNT);
	unsigned long off = 8 + 8 * F3DS_ENGINE_COUNT;
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		put16(f, (unsigned)FAMILY[t].type);
		fputc(BANDS, f);
		fputc(LAYERS, f);
		put32(f, off);
		off += 4 * BANDS + BANDS * LAYERS * (4 + LOOP * 2 + 2);
	}
	for (int t = 0; t < F3DS_ENGINE_COUNT; ++t) {
		const Family *fam = &FAMILY[t];
		for (int b = 0; b < BANDS; ++b) {
			const float share = (float)b / (float)(BANDS - 1);
			const float rpm = fam->idle + (fam->max - fam->idle) * share;
			put32(f, (unsigned long)(rpm + 0.5f));
		}
		for (int b = 0; b < BANDS; ++b)
			for (int l = 0; l < LAYERS; ++l) {
				put32(f, LOOP);
				for (int i = 0; i < LOOP; ++i)
					put16(f, (unsigned)(int16_t)lrintf((float)s_loop[t][b][l][i] * gain));
				put16(f, 0); /* pad to a 4-byte boundary */
			}
	}
	const int ok = !ferror(f);
	fclose(f);
	if (!ok) {
		fprintf(stderr, "gen_engine_banks: write failed\n");
		return 1;
	}
	printf("gen_engine_banks: %d families x %d bands x %d layers -> %s\n", F3DS_ENGINE_COUNT, BANDS, LAYERS, path);
	return 0;
}
