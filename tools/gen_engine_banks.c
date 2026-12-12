/* Renders the sampled engine banks of data/eng_banks.bin.
 *
 *     cc -O2 -Itests -Iinclude/forza3ds tools/gen_engine_banks.c \
 *        source/audio/synth.c source/audio/enginebank.c source/vehicle/engines.c \
 *        -lm -o gen_engine_banks
 *     ./gen_engine_banks data/eng_banks.bin
 *
 * Each engine family gets four RPM bands, each with two load layers (closed
 * and open throttle), rendered by the same voice the game synthesises. A loop
 * holds a whole number of firing cycles and starts on a cycle boundary, so
 * bands stay in phase when the player crossfades them; its end is folded into
 * its start and the family is normalised together.
 *
 * Replacing these loops by real recordings later needs no code change: only
 * this tool and the blob are replaced.
 */
#include "synth.h"
#include "engines.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define RATE 22050
#define BANDS F3DS_BANK_BANDS
#define LAYERS F3DS_BANK_LAYERS
#define LOOP_MAX 13000
#define TOTAL_MAX 26000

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

static int16_t s_loop[F3DS_ENGINE_COUNT][BANDS][LAYERS][LOOP_MAX];
static int s_len[F3DS_ENGINE_COUNT][BANDS];

/* How many samples one firing cycle lasts at this RPM. */
static float firing_cycle(const Family *f, float rpm)
{
	const F3DSEngineKind *kind = engine_kind(f->type);
	const float hz = engine_is_electric(f->type) ? rpm * 6.0f / 60.0f
		: rpm * (float)(f->cylinders > 0 ? f->cylinders : 4) * kind->pitch / 120.0f;
	return RATE / fmaxf(hz, 20.0f);
}

/* Renders one loop of about half a second and returns its length. */
static int render_loop(const Family *f, float rpm, float load, int16_t *out)
{
	static int16_t buf[TOTAL_MAX];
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

	const float cycle = firing_cycle(f, rpm);
	int loopCycles = (int)(0.5f * (float)RATE / cycle + 0.5f);
	if (loopCycles < 1)
		loopCycles = 1;
	int loop = (int)(cycle * (float)loopCycles + 0.5f);
	if (loop > LOOP_MAX) { loop = LOOP_MAX; loopCycles = (int)((float)loop / cycle); }
	if (loop < 512) { loop = 512; loopCycles = 1; }
	int settleCycles = (int)(0.5f * (float)RATE / cycle + 0.5f);
	if (settleCycles < 1)
		settleCycles = 1;
	int settle = (int)(cycle * (float)settleCycles + 0.5f);
	int fade = loop / 4;
	if (fade > 2205)
		fade = 2205;
	while (settle + loop + fade > TOTAL_MAX && settleCycles > 1) {
		--settleCycles;
		settle = (int)(cycle * (float)settleCycles + 0.5f);
	}
	synth_render(&s, &p, buf, settle + loop + fade, RATE);

	memcpy(out, buf + settle, sizeof(int16_t) * (size_t)loop);
	/* Equal-power fold of the tail into the head: the loop flows into itself. */
	for (int i = 0; i < fade; ++i) {
		const float th = 0.5f * F3DS_PI * (float)i / (float)fade;
		const float a = (float)out[i] * cosf(th);
		const float b = (float)buf[settle + loop + i] * sinf(th);
		out[i] = (int16_t)(a + b);
	}
	return loop;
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
			const float rpm = f->idle + (f->max - f->idle) * share;
			for (int l = 0; l < LAYERS; ++l) {
				/* Closed throttle, then open: the player blends them. */
				const int len = render_loop(f, rpm, l ? 0.9f : 0.15f, s_loop[t][b][l]);
				if (l == 0)
					s_len[t][b] = len;
				else if (len != s_len[t][b])
					fprintf(stderr, "gen_engine_banks: layers of different lengths\n");
				for (int i = 0; i < len; ++i) {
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
		unsigned long bankSize = 4 * BANDS;
		for (int b = 0; b < BANDS; ++b)
			bankSize += (unsigned long)LAYERS * (4 + (unsigned long)s_len[t][b] * 2);
		off += bankSize;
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
				put32(f, (unsigned long)s_len[t][b]);
				for (int i = 0; i < s_len[t][b]; ++i)
					put16(f, (unsigned)(int16_t)lrintf((float)s_loop[t][b][l][i] * gain));
			}
	}
	const int ok = !ferror(f);
	fclose(f);
	if (!ok) {
		fprintf(stderr, "gen_engine_banks: write failed\n");
		return 1;
	}
	printf("gen_engine_banks: %d families x %d bands x %d layers -> %s\n",
		F3DS_ENGINE_COUNT, BANDS, LAYERS, path);
	return 0;
}
