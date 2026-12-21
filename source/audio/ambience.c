#include "ambience.h"
#include <string.h>

static const int COMB_LEN[F3DS_REVERB_COMBS] = { 1031, 1163, 1291, 1427 };
static const int ALLPASS_LEN[F3DS_REVERB_ALLPASS] = { 225, 341 };
#define STEREO_SPREAD 23

/* What each kind of place does to the sound: the share of echo, how long it
 * rings, how dull it is, and how much of the outdoors gets in. */
static const struct { float wet, feedback, damp, outside; } PLACE[F3DS_REVERB_COUNT] = {
	{ 0.00f, 0.50f, 0.50f, 1.00f },  /* open air */
	{ 0.07f, 0.56f, 0.45f, 1.00f },  /* between buildings */
	{ 0.16f, 0.72f, 0.30f, 0.30f },  /* garage */
	{ 0.30f, 0.86f, 0.22f, 0.12f },  /* tunnel */
};

static int16_t s_mulaw[256];
static bool s_mulawReady;

int16_t ambience_mulaw(uint8_t byte)
{
	const int u = ~byte & 0xff;
	const int exponent = (u >> 4) & 7, mantissa = u & 15;
	const int magnitude = (((mantissa << 3) + 132) << exponent) - 132;
	return (int16_t)((u & 0x80) ? -magnitude : magnitude);
}

void ambience_init(F3DSAmbience *a)
{
	if (!s_mulawReady) {
		for (int i = 0; i < 256; ++i)
			s_mulaw[i] = ambience_mulaw((uint8_t)i);
		s_mulawReady = true;
	}
	memset(a, 0, sizeof(*a));
	a->rng = 0x2545f491u;
	a->feedback = PLACE[0].feedback;
	a->dampness = PLACE[0].damp;
	a->tunnelCover = 1.0f;
}

bool ambience_set_loop(F3DSAmbience *a, F3DSAmbLoop which, const uint8_t *file, size_t size)
{
	if ((unsigned)which >= F3DS_AMB_LOOPS)
		return false;
	a->loop[which] = NULL;
	a->length[which] = 0;
	if (!file || size < 13 || memcmp(file, "MUL1", 4) != 0)
		return false;
	const uint32_t rate = (uint32_t)file[4] | (uint32_t)file[5] << 8 | (uint32_t)file[6] << 16 |
		(uint32_t)file[7] << 24;
	const uint32_t samples = (uint32_t)file[8] | (uint32_t)file[9] << 8 | (uint32_t)file[10] << 16 |
		(uint32_t)file[11] << 24;
	if (rate != (uint32_t)F3DS_AMB_RATE || samples < 2048u || samples > size - 12)
		return false;
	a->loop[which] = file + 12;
	a->length[which] = samples;
	a->pos[which] = 0;
	return true;
}

static float noise(F3DSAmbience *a)
{
	a->rng ^= a->rng << 13;
	a->rng ^= a->rng >> 17;
	a->rng ^= a->rng << 5;
	return (float)(int32_t)a->rng * (1.0f / 2147483648.0f);
}

static float step(float *state, float target, float rate)
{
	*state += (target - *state) * rate;
	return *state;
}

/* Left and right gains of a source: -1 is full left, +1 full right. */
static void pan_gains(float pan, float *l, float *r)
{
	const float p = clampf(pan, -1.0f, 1.0f);
	/* Equal power with a little left in the far ear: sound goes round the head. */
	const float angle = (p + 1.0f) * 0.25f * F3DS_PI;
	*l = cosf(angle);
	*r = sinf(angle);
}

static float comb(F3DSReverbLine *line, int i, float in, float feedback, float damp, int len)
{
	float *b = line->buf[i];
	const float out = b[line->combPos[i]];
	line->damp[i] = out * (1.0f - damp) + line->damp[i] * damp;
	b[line->combPos[i]] = in + line->damp[i] * feedback;
	if (++line->combPos[i] >= len)
		line->combPos[i] = 0;
	return out;
}

static float allpass(F3DSReverbLine *line, int i, float in)
{
	float *b = line->all[i];
	const float held = b[line->allPos[i]];
	const float out = held - in;
	b[line->allPos[i]] = in + held * 0.5f;
	if (++line->allPos[i] >= ALLPASS_LEN[i])
		line->allPos[i] = 0;
	return out;
}

static float echo(F3DSReverbLine *line, float in, float feedback, float damp, int side)
{
	float sum = 0.0f;
	for (int i = 0; i < F3DS_REVERB_COMBS; ++i) {
		/* The right line is a little longer: the two ears hear different rooms. */
		sum += comb(line, i, in, feedback, damp, COMB_LEN[i] + side * STEREO_SPREAD);
	}
	for (int i = 0; i < F3DS_REVERB_ALLPASS; ++i)
		sum = allpass(line, i, sum);
	return sum * 0.25f;
}

/* The loop sample at a position, -1..1. */
static float read(const F3DSAmbience *a, int which, uint32_t pos)
{
	return (float)s_mulaw[a->loop[which][pos % a->length[which]]] * (1.0f / 32768.0f);
}

void ambience_render(F3DSAmbience *a, const F3DSAmbienceParams *p, const int16_t *car, int16_t *out,
	int count)
{
	const int place = (unsigned)p->reverb < F3DS_REVERB_COUNT ? p->reverb : 0;
	const float volume = clampf(p->volume, 0.0f, 1.0f), rainVolume = clampf(p->rainVolume, 0.0f, 1.0f);
	const float night = clampf(p->night, 0.0f, 1.0f), rain = clampf(p->rain, 0.0f, 1.0f);
	const float city = clampf(p->city, 0.0f, 1.0f), forest = clampf(p->forest, 0.0f, 1.0f);
	const float sea = clampf(p->sea, 0.0f, 1.0f), stream = clampf(p->stream, 0.0f, 1.0f);
	/* The engine has priority; speed covers the quiet things. */
	const float duck = (1.0f - 0.55f * clampf(p->engine, 0.0f, 1.0f)) *
		(1.0f - 0.35f * clampf(p->speed / 40.0f, 0.0f, 1.0f));
	const float cabin = p->cockpit ? 0.7f : 1.0f;
	const float outside = PLACE[place].outside;
	const float wanted[F3DS_AMB_LOOPS] = {
		(1.0f - night) * (0.10f + 0.90f * forest) * (1.0f - 0.8f * city) * (1.0f - rain) * 0.55f,
		night * (0.35f + 0.65f * forest) * (1.0f - 0.9f * city) * (1.0f - 0.7f * rain) * 0.50f,
		sea * sea * 0.95f,
		stream * 0.80f,
	};
	const float panTarget[F3DS_AMB_LOOPS] = { 0.0f, 0.0f, p->seaPan, p->streamPan };
	/* Birds and crickets fill the air; water has a place. */
	const uint32_t spread[F3DS_AMB_LOOPS] = { 3u, 2u, 0u, 0u };
	const float rainLevel = powf(rain, 0.8f) * 0.40f * (place == F3DS_REVERB_TUNNEL ? 0.16f :
		place == F3DS_REVERB_GARAGE ? 0.0f : 1.0f);
	const float humLevel = city * (1.0f - 0.4f * night) * 0.13f * cabin;
	const float roomWet = PLACE[place].wet, roomFeedback = PLACE[place].feedback;
	const float roomDamp = PLACE[place].damp;
	const float masterTarget = p->active ? 1.0f : 0.0f;

	for (int i = 0; i < count; ++i) {
		const float master = step(&a->master, masterTarget, 0.0015f);
		const float cover = step(&a->tunnelCover, outside, 0.0004f);
		float l = 0.0f, r = 0.0f;
		for (int k = 0; k < F3DS_AMB_LOOPS; ++k) {
			const float g = step(&a->gain[k], a->loop[k] ? wanted[k] : 0.0f, 0.0003f);
			const float pan = step(&a->pan[k], panTarget[k], 0.0008f);
			if (!a->loop[k])
				continue;
			const uint32_t at = a->pos[k];
			if (++a->pos[k] >= a->length[k])
				a->pos[k] = 0;
			if (g < 0.0008f)
				continue;
			const float amount = g * volume * duck * cover * cabin;
			if (spread[k]) {
				l += read(a, k, at) * amount;
				r += read(a, k, at + a->length[k] / spread[k]) * amount;
			} else {
				float gl, gr;
				pan_gains(pan, &gl, &gr);
				const float v = read(a, k, at) * amount * 1.25f;
				l += v * gl;
				r += v * gr;
			}
		}
		/* The hum of a town: traffic and machinery, swelling slowly. */
		float sendAmbient = 0.0f;
		if (humLevel > 0.0005f || a->hum > 0.0005f) {
			const float swell = 0.8f + 90.0f * step(&a->humSlow, noise(a), 0.00004f);
			const float base = step(&a->hum, humLevel, 0.0004f);
			a->humPhase += 55.0f / F3DS_AMB_RATE;
			a->humPhase2 += 110.7f / F3DS_AMB_RATE;
			if (a->humPhase > 64.0f) a->humPhase -= 64.0f;
			if (a->humPhase2 > 64.0f) a->humPhase2 -= 64.0f;
			const float tone = 0.25f * sinf(a->humPhase * 2.0f * F3DS_PI) +
				0.12f * sinf(a->humPhase2 * 2.0f * F3DS_PI);
			for (int ch = 0; ch < 2; ++ch) {
				const float n = step(&a->city[ch], noise(a), 0.015f);
				const float v = (n * 0.9f + tone) * base * clampf(swell, 0.45f, 1.15f) * volume * duck;
				if (ch == 0) l += v; else r += v;
			}
		}
		/* Rain: a hiss of drops and a low patter, different in each ear. */
		const float rainNow = step(&a->rainGate[0], rainLevel, 0.0005f);
		if (rainNow > 0.0005f) {
			for (int ch = 0; ch < 2; ++ch) {
				const float n = noise(a);
				a->rainHigh[ch] += 0.45f * (n - a->rainHigh[ch]);
				const float hiss = n - a->rainHigh[ch];
				a->rainLow[ch] += 0.06f * (noise(a) - a->rainLow[ch]);
				float v = (hiss * 0.20f + a->rainLow[ch] * 0.75f) * rainNow * rainVolume * cabin;
				if (p->cockpit) {
					a->dull[ch] += 0.25f * (v - a->dull[ch]);
					v = a->dull[ch] * 1.3f;
				}
				if (ch == 0) l += v; else r += v;
			}
			sendAmbient += (l + r) * 0.1f;
		}

		/* Thunder: a deep rolling, slow filtered noise, wider than the rain. */
		const float thunderNow = step(&a->thunderGate, clampf(p->thunder, 0.0f, 1.0f), 0.004f);
		if (thunderNow > 0.0005f) {
			for (int ch = 0; ch < 2; ++ch) {
				a->thunderLow[ch] += 0.012f * (noise(a) - a->thunderLow[ch]);
				a->thunderRumble[ch] += 0.12f * (a->thunderLow[ch] * 9.0f - a->thunderRumble[ch]);
				float v = a->thunderRumble[ch] * thunderNow * rainVolume * 1.6f * cabin;
				v = clampf(v, -0.9f, 0.9f);
				if (ch == 0) l += v; else r += v;
			}
		}

		const float dry = car ? (float)car[i] * (1.0f / 32768.0f) : 0.0f;
		/* Echo of the car and the rain, not of the birds. */
		step(&a->wet, roomWet, 0.0002f);
		step(&a->feedback, roomFeedback, 0.0002f);
		step(&a->dampness, roomDamp, 0.0002f);
		float wl = 0.0f, wr = 0.0f;
		if (a->wet > 0.002f) {
			const float send = dry * 0.7f + sendAmbient;
			wl = echo(&a->line[0], send, a->feedback, a->dampness, 0) * a->wet * 3.0f;
			wr = echo(&a->line[1], send * 0.97f, a->feedback * 0.995f, a->dampness, 1) * a->wet * 3.0f;
		}
		float left = (dry * 0.95f + l) * master + wl * master;
		float right = (dry * 0.95f + r) * master + wr * master;
		const float peak = 0.8f;
		for (int ch = 0; ch < 2; ++ch) {
			float v = ch == 0 ? left : right;
			const float m = fabsf(v);
			if (m > peak) {
				const float over = (m - peak) / 0.18f;
				const float t = over > 8.0f ? 1.0f : (1.0f - 2.0f / (expf(2.0f * over) + 1.0f));
				v = (v < 0.0f ? -1.0f : 1.0f) * (peak + 0.18f * t);
			}
			out[i * 2 + ch] = (int16_t)(clampf(v, -0.98f, 0.98f) * 32767.0f);
		}
	}
}
