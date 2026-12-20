#include "speech.h"
#include <math.h>
#include <string.h>

#define FRAME_MS 5.0f
#define NOISE_GAIN 0.6f

typedef enum { K_VOWEL, K_NASAL_VOWEL, K_FRIC, K_STOP, K_NASAL, K_LIQUID, K_GLIDE } Kind;

typedef struct {
	char sym;
	Kind kind;
	float f1, f2, f3;
	float dur;          /* ms of the steady part */
	bool voiced;
	float ffc, fbw;     /* noise colour for fricatives and bursts */
	float amp;          /* strength of the noise or of the voice for liquids */
} Phoneme;

static const Phoneme PH[] = {
	{ 'a', K_VOWEL, 750, 1250, 2500, 105, true, 0, 0, 1.0f },
	{ 'e', K_VOWEL, 400, 2100, 2800, 100, true, 0, 0, 1.0f },
	{ 'E', K_VOWEL, 550, 1800, 2600, 100, true, 0, 0, 1.0f },
	{ 'i', K_VOWEL, 280, 2300, 3000, 95, true, 0, 0, 0.95f },
	{ 'o', K_VOWEL, 400, 800, 2500, 105, true, 0, 0, 1.0f },
	{ 'O', K_VOWEL, 550, 900, 2500, 105, true, 0, 0, 1.0f },
	{ 'u', K_VOWEL, 300, 800, 2300, 100, true, 0, 0, 0.95f },
	{ 'y', K_VOWEL, 280, 1700, 2100, 95, true, 0, 0, 0.95f },
	{ '2', K_VOWEL, 400, 1500, 2300, 105, true, 0, 0, 1.0f },
	{ '@', K_VOWEL, 450, 1400, 2400, 70, true, 0, 0, 0.7f },
	{ '9', K_VOWEL, 550, 1500, 2400, 100, true, 0, 0, 1.0f },
	{ '1', K_NASAL_VOWEL, 650, 1000, 2500, 125, true, 0, 0, 1.0f },
	{ '3', K_NASAL_VOWEL, 450, 800, 2500, 125, true, 0, 0, 1.0f },
	{ '5', K_NASAL_VOWEL, 560, 1750, 2500, 125, true, 0, 0, 1.0f },
	{ 's', K_FRIC, 400, 1500, 2500, 95, false, 6500, 2600, 1.0f },
	{ 'z', K_FRIC, 400, 1500, 2500, 80, true, 6300, 2600, 0.8f },
	{ 'S', K_FRIC, 400, 1500, 2500, 100, false, 3000, 1800, 1.0f },
	{ 'f', K_FRIC, 400, 1500, 2500, 90, false, 4800, 6000, 0.45f },
	{ 'v', K_FRIC, 400, 1500, 2500, 75, true, 4800, 6000, 0.35f },
	{ 'R', K_LIQUID, 500, 1400, 2400, 70, true, 1700, 900, 0.55f },
	{ 'l', K_LIQUID, 380, 1500, 2800, 65, true, 0, 0, 0.8f },
	{ 'w', K_GLIDE, 300, 700, 2300, 55, true, 0, 0, 0.85f },
	{ 'j', K_GLIDE, 280, 2200, 3000, 55, true, 0, 0, 0.85f },
	{ 'm', K_NASAL, 250, 1100, 2200, 70, true, 0, 0, 0.6f },
	{ 'n', K_NASAL, 250, 1700, 2600, 70, true, 0, 0, 0.6f },
	{ 'p', K_STOP, 300, 900, 2300, 50, false, 900, 900, 0.8f },
	{ 'b', K_STOP, 300, 900, 2300, 50, true, 900, 900, 0.5f },
	{ 't', K_STOP, 300, 1700, 2900, 50, false, 4500, 3000, 1.0f },
	{ 'd', K_STOP, 300, 1700, 2900, 50, true, 4200, 3000, 0.6f },
	{ 'k', K_STOP, 300, 1800, 2500, 55, false, 2000, 1000, 0.9f },
	{ 'g', K_STOP, 300, 1800, 2500, 55, true, 1900, 1000, 0.6f },
};
#define PH_COUNT ((int)(sizeof(PH) / sizeof(PH[0])))

static const char *const WORD[SPEECH_WORD_COUNT] = {
	"goS", "dRwat", "5", "d2", "tRwa", "katR@", "s5k", "sis",
	"ep5gl@", "s@fERm@", "suvR@", "l3", "Sikan", "atAsj3", "tudRwa", "kup", "fREn",
};

const char *speech_phonemes(int word)
{
	return (unsigned)word < SPEECH_WORD_COUNT ? WORD[word] : "";
}

static const Phoneme *find(char c)
{
	/* 'A' is the nasal "an" of "attention". */
	if (c == 'A')
		c = '1';
	for (int i = 0; i < PH_COUNT; ++i)
		if (PH[i].sym == c)
			return &PH[i];
	return NULL;
}

static float lerpf_(float a, float b, float t) { return a + (b - a) * t; }

typedef struct {
	F3DSSpeech *s;
	F3DSSpeechFrame cur;
	int n;
} Track;

static void frame_lerp(F3DSSpeechFrame *out, const F3DSSpeechFrame *a, const F3DSSpeechFrame *b, float t)
{
	for (int i = 0; i < 3; ++i) {
		out->f[i] = lerpf_(a->f[i], b->f[i], t);
		out->bw[i] = lerpf_(a->bw[i], b->bw[i], t);
	}
	out->av = lerpf_(a->av, b->av, t);
	out->ah = lerpf_(a->ah, b->ah, t);
	out->af = lerpf_(a->af, b->af, t);
	out->ffc = lerpf_(a->ffc, b->ffc, t);
	out->fbw = lerpf_(a->fbw, b->fbw, t);
	out->nasal = lerpf_(a->nasal, b->nasal, t);
	out->f0 = lerpf_(a->f0, b->f0, t);
}

/* Appends "ms" of a target, gliding from the current state in the first "glide" ms. */
static void push(Track *t, const F3DSSpeechFrame *target, float ms, float glide)
{
	const F3DSSpeechFrame start = t->cur;
	int frames = (int)(ms / FRAME_MS + 0.5f);
	if (frames < 1)
		frames = 1;
	for (int k = 0; k < frames && t->n < SPEECH_FRAMES; ++k) {
		const float u = glide > 0.0f ? clampf(((float)k + 1.0f) * FRAME_MS / glide, 0.0f, 1.0f) : 1.0f;
		const float eased = u * u * (3.0f - 2.0f * u);
		frame_lerp(&t->s->frame[t->n], &start, target, eased);
		t->cur = t->s->frame[t->n];
		++t->n;
	}
}

static F3DSSpeechFrame silence(const F3DSSpeechFrame *like)
{
	F3DSSpeechFrame f = *like;
	f.av = f.ah = f.af = 0.0f;
	f.nasal = 0.0f;
	return f;
}

static F3DSSpeechFrame voiced_target(const Phoneme *p, float f0)
{
	F3DSSpeechFrame f;
	memset(&f, 0, sizeof f);
	f.f[0] = p->f1;
	f.f[1] = p->f2;
	f.f[2] = p->f3;
	f.bw[0] = 70.0f + p->f1 * 0.08f;
	f.bw[1] = 90.0f;
	f.bw[2] = 130.0f;
	f.av = 1.0f;
	f.ah = 0.02f;
	f.f0 = f0;
	f.ffc = 3000.0f;
	f.fbw = 2000.0f;
	return f;
}

static F3DSSpeechFrame target_of(const Phoneme *p, float f0)
{
	F3DSSpeechFrame f = voiced_target(p, f0);
	switch (p->kind) {
	case K_VOWEL:
		f.av = p->amp;
		break;
	case K_NASAL_VOWEL:
		f.av = p->amp;
		f.nasal = 1.0f;
		f.bw[0] += 40.0f;
		break;
	case K_FRIC:
		f.av = p->voiced ? 0.35f : 0.0f;
		f.af = p->amp;
		f.ffc = p->ffc;
		f.fbw = p->fbw;
		break;
	case K_NASAL:
		f.av = p->amp;
		f.nasal = 1.0f;
		f.bw[0] = 60.0f;
		break;
	case K_LIQUID:
		f.av = p->amp;
		if (p->ffc > 0.0f) {
			f.af = 0.28f;
			f.ffc = p->ffc;
			f.fbw = p->fbw;
		}
		break;
	case K_GLIDE:
		f.av = p->amp;
		break;
	case K_STOP:
		f.av = 0.0f;
		break;
	}
	return f;
}

static float word_duration_scale(int kind)
{
	(void)kind;
	return 1.0f;
}

static float build(F3DSSpeech *s, const char *const *seqs, int count)
{
	Track t = { s, { { 500, 1500, 2500 }, { 80, 90, 130 }, 0, 0, 0, 3000, 2000, 0, 115.0f }, 0 };
	float base = 118.0f;
	for (int w = 0; w < count; ++w) {
		const char *seq = seqs[w];
		const int len = (int)strlen(seq);
		if (!len)
			continue;
		const bool last = w == count - 1;
		/* The last vowel of a word is its stress: longer, higher. */
		int stress = -1;
		for (int i = 0; i < len; ++i) {
			const Phoneme *p = find(seq[i]);
			if (p && (p->kind == K_VOWEL || p->kind == K_NASAL_VOWEL) && seq[i] != '@')
				stress = i;
		}
		/* A short pause before each word after the first. */
		if (t.n > 0) {
			F3DSSpeechFrame rest = silence(&t.cur);
			push(&t, &rest, 70.0f, 15.0f);
		} else {
			F3DSSpeechFrame lead = silence(&t.cur);
			push(&t, &lead, 25.0f, 0.0f);
		}
		for (int i = 0; i < len; ++i) {
			const Phoneme *p = find(seq[i]);
			if (!p)
				continue;
			const bool accent = i == stress;
			const float f0 = base * (accent ? (last ? 0.9f : 1.12f) : 1.0f);
			const float scale = word_duration_scale(0) * (accent ? 1.35f : 1.0f);
			if (p->kind == K_STOP) {
				/* Closure, burst, then the breath of a voiceless stop. The formants
				 * head for the vowel that follows. */
				const Phoneme *next = i + 1 < len ? find(seq[i + 1]) : NULL;
				F3DSSpeechFrame closure = voiced_target(next && next->kind != K_STOP ? next : p, f0);
				closure.av = p->voiced ? 0.18f : 0.0f;
				closure.ah = 0.0f;
				push(&t, &closure, p->dur * 0.9f, 25.0f);
				F3DSSpeechFrame burst = closure;
				burst.af = p->amp;
				burst.ffc = p->ffc;
				burst.fbw = p->fbw;
				burst.av = p->voiced ? 0.3f : 0.0f;
				push(&t, &burst, 10.0f, 0.0f);
				if (!p->voiced) {
					F3DSSpeechFrame breath = closure;
					breath.ah = 0.5f;
					breath.af = 0.0f;
					push(&t, &breath, 22.0f, 0.0f);
				}
				continue;
			}
			F3DSSpeechFrame target = target_of(p, f0);
			const float glide = p->kind == K_GLIDE ? 40.0f : 35.0f;
			push(&t, &target, p->dur * scale, glide);
			if (accent && last) {
				/* A fall on the last vowel of the call. */
				F3DSSpeechFrame fall = target;
				fall.f0 = base * 0.78f;
				fall.av *= 0.85f;
				push(&t, &fall, 40.0f, 40.0f);
			}
		}
		base *= 0.985f;
	}
	F3DSSpeechFrame end = silence(&t.cur);
	push(&t, &end, 40.0f, 20.0f);
	s->frames = t.n;
	s->pos = 0.0f;
	return (float)t.n * FRAME_MS / 1000.0f;
}

float speech_say(F3DSSpeech *s, const int *words, int count)
{
	if (!s || !words || count <= 0)
		return 0.0f;
	if (count > SPEECH_UTTERANCE_MAX)
		count = SPEECH_UTTERANCE_MAX;
	const char *seqs[SPEECH_UTTERANCE_MAX];
	for (int i = 0; i < count; ++i)
		seqs[i] = speech_phonemes(words[i]);
	return build(s, seqs, count);
}

float speech_say_phonemes(F3DSSpeech *s, const char *phonemes)
{
	if (!s || !phonemes || !*phonemes)
		return 0.0f;
	return build(s, &phonemes, 1);
}

void speech_init(F3DSSpeech *s)
{
	memset(s, 0, sizeof *s);
	s->rng = 0x9E3779B9u;
}

bool speech_busy(const F3DSSpeech *s)
{
	return s->pos < (float)s->frames;
}

static float noise(F3DSSpeech *s)
{
	s->rng = s->rng * 1664525u + 1013904223u;
	return (float)(int32_t)s->rng * (1.0f / 2147483648.0f);
}

static void set_resonator(float c[3], float freq, float bw, float rate)
{
	if (freq > rate * 0.45f)
		freq = rate * 0.45f;
	const float r = expf(-F3DS_PI * bw / rate);
	c[2] = -r * r;
	c[1] = 2.0f * r * cosf(2.0f * F3DS_PI * freq / rate);
	c[0] = 1.0f - c[1] - c[2];
}

static float run(float c[3], float st[2], float x)
{
	const float y = c[0] * x + c[1] * st[0] + c[2] * st[1];
	st[1] = st[0];
	st[0] = y;
	return y;
}

void speech_render(F3DSSpeech *s, int16_t *out, int count, float rate, float volume)
{
	if (!speech_busy(s) || volume <= 0.0f) {
		if (s->pos < (float)s->frames)
			s->pos += (float)count / rate * 1000.0f / FRAME_MS;
		return;
	}
	const float framePerSample = 1000.0f / FRAME_MS / rate;
	for (int i = 0; i < count && s->pos < (float)s->frames; ++i) {
		const int a = (int)s->pos;
		const int b = a + 1 < s->frames ? a + 1 : a;
		const float u = s->pos - (float)a;
		F3DSSpeechFrame f;
		frame_lerp(&f, &s->frame[a], &s->frame[b], u);
		if (s->coefAge-- <= 0) {
			s->coefAge = (int)(rate / 1000.0f);
			for (int k = 0; k < 3; ++k)
				set_resonator(s->coef[k], f.f[k], f.bw[k], rate);
			set_resonator(s->coef[3], 3600.0f, 250.0f, rate);
			set_resonator(s->coef[4], 270.0f, 120.0f, rate);
		}
		/* Glottal source: a sawtooth softened by a one-pole filter. */
		const float f0 = f.f0 * (1.0f + 0.012f * noise(s));
		s->phase += f0 / rate;
		if (s->phase >= 1.0f)
			s->phase -= 1.0f;
		const float saw = 1.0f - 2.0f * s->phase;
		/* The open phase of the glottis: the pulse is strongest near its closing. */
		const float pulse = saw * saw * saw * 0.6f + saw * 0.4f;
		s->lpSrc += 0.35f * (pulse - s->lpSrc);
		const float breath = noise(s);
		const float src = s->lpSrc * f.av + breath * f.ah * 0.5f;
		float y = run(s->coef[0], s->res[0], src);
		y = run(s->coef[1], s->res[1], y);
		y = run(s->coef[2], s->res[2], y);
		y = run(s->coef[3], s->res[3], y);
		y += f.nasal * 1.3f * run(s->coef[4], s->res[4], src);
		/* Radiation at the lips lifts the highs by 6 dB per octave. */
		const float lips = y - 0.92f * s->prevY;
		s->prevY = y;
		y = lips * 1.1f;
		/* Frication: noise through a band-pass at its colour. */
		if (f.af > 0.001f) {
			float c[3];
			set_resonator(c, f.ffc, f.fbw, rate);
			const float raw = noise(s);
			const float n = (raw - s->prevN) * 0.7f;
			s->prevN = raw;
			const float band = c[0] * n + c[1] * s->noiseBand[0] + c[2] * s->noiseBand[1];
			s->noiseBand[1] = s->noiseBand[0];
			s->noiseBand[0] = band;
			y += band * f.af * NOISE_GAIN * 0.9f;
		}
		/* The intercom: no lows, no highs, a little drive. */
		s->hp += 0.045f * (y - s->hp);
		float v = y - s->hp;
		s->lpOut1 += 0.75f * (v - s->lpOut1);
		s->lpOut2 += 0.75f * (s->lpOut1 - s->lpOut2);
		v = s->lpOut2 * 3.2f;
		v = v / (1.0f + fabsf(v));
		const float mixed = (float)out[i] + v * 15000.0f * volume;
		out[i] = (int16_t)clampf(mixed, -32767.0f, 32767.0f);
		s->pos += framePerSample;
	}
}
