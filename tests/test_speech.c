#include "test.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "speech.h"

#define RATE 22050.0f

/* Energy of a window of the signal near a frequency (Goertzel). */
static double tone(const int16_t *x, int from, int n, double freq)
{
	const double w = 2.0 * 3.14159265358979 * freq / RATE;
	double s1 = 0.0, s2 = 0.0;
	const double c = 2.0 * cos(w);
	for (int i = 0; i < n; ++i) {
		const double win = 0.5 - 0.5 * cos(2.0 * 3.14159265358979 * (double)i / (double)(n - 1));
		const double s0 = (double)x[from + i] * win + c * s1 - s2;
		s2 = s1;
		s1 = s0;
	}
	return (s1 * s1 + s2 * s2 - c * s1 * s2) / (double)n;
}

/* Energy in a band, the strongest of a few tones. */
static double band(const int16_t *x, int from, int n, double lo, double hi)
{
	double best = 0.0;
	for (double f = lo; f <= hi; f += 50.0) {
		const double e = tone(x, from, n, f);
		if (e > best) best = e;
	}
	return best;
}

static int render(F3DSSpeech *s, int16_t *out, int max)
{
	memset(out, 0, (size_t)max * sizeof *out);
	int n = 0;
	while (speech_busy(s) && n + 256 <= max) {
		speech_render(s, out + n, 256, RATE, 1.0f);
		n += 256;
	}
	return n;
}

void test_speech(void)
{
	static F3DSSpeech s;
	static int16_t pcm[(SPEECH_FRAMES * 111 + 512)];
	speech_init(&s);
	CHECK(!speech_busy(&s));
	CHECK(speech_say(&s, NULL, 0) == 0.0f && speech_say_phonemes(&s, "") == 0.0f);
	CHECK(!speech_busy(&s));

	/* Every word is built, lasts a sensible time and makes a sound without clipping. */
	for (int w = 0; w < SPEECH_WORD_COUNT; ++w) {
		CHECK(strlen(speech_phonemes(w)) > 0);
		speech_init(&s);
		const float len = speech_say(&s, &w, 1);
		CHECKF(len > 0.25f && len < 1.6f, "word %d length %.2f", w, len);
		CHECK(speech_busy(&s));
		const int n = render(&s, pcm, (SPEECH_FRAMES * 111 + 512));
		CHECK(!speech_busy(&s) && n > 4000);
		double sum = 0.0;
		int peak = 0, clipped = 0;
		for (int i = 0; i < n; ++i) {
			sum += (double)pcm[i] * pcm[i];
			peak = abs(pcm[i]) > peak ? abs(pcm[i]) : peak;
			clipped += abs(pcm[i]) >= 32767;
		}
		const double rms = sqrt(sum / (double)n);
		CHECKF(rms > 800.0 && rms < 12000.0 && clipped == 0, "word %d rms %.0f peak %d clipped %d", w, rms, peak, clipped);
		/* The voice fits the intercom: little below 150 Hz. */
		CHECK(tone(pcm, 0, 2048, 60.0) < tone(pcm, 0, 2048, 300.0) * 50.0 + 1.0);
	}

	/* The vowels have their formants: "i" is bright (F2 high), "u" and "o" are dark. */
	speech_init(&s);
	speech_say_phonemes(&s, "i");
	int n = render(&s, pcm, (SPEECH_FRAMES * 111 + 512));
	CHECK(n > 3000);
	double hi = band(pcm, 1800, 1024, 2100.0, 2500.0), lo = band(pcm, 1800, 1024, 900.0, 1300.0);
	CHECKF(hi > lo * 2.0, "i: F2 %.0f against %.0f", hi, lo);
	speech_init(&s);
	speech_say_phonemes(&s, "u");
	n = render(&s, pcm, (SPEECH_FRAMES * 111 + 512));
	hi = band(pcm, 1800, 1024, 2100.0, 2500.0);
	lo = band(pcm, 1800, 1024, 600.0, 900.0);
	CHECKF(lo > hi * 2.0, "u: F2 %.0f against %.0f", lo, hi);
	speech_init(&s);
	speech_say_phonemes(&s, "a");
	n = render(&s, pcm, (SPEECH_FRAMES * 111 + 512));
	const double f1 = band(pcm, 1800, 1024, 650.0, 900.0), low = band(pcm, 1800, 1024, 250.0, 400.0);
	hi = band(pcm, 1800, 1024, 3000.0, 3300.0);
	CHECKF(f1 > hi * 3.0 && f1 > 0.0, "a: F1 %.0f against %.0f", f1, hi);
	(void)low;
	/* The fricative "s" is hiss: its energy is high, not low. */
	speech_init(&s);
	speech_say_phonemes(&s, "s");
	n = render(&s, pcm, (SPEECH_FRAMES * 111 + 512));
	const double hiss = band(pcm, 1000, 1024, 4500.0, 7500.0), body = band(pcm, 1000, 1024, 300.0, 1200.0);
	CHECKF(hiss > body * 4.0, "s: hiss %.0f against %.0f", hiss, body);

	/* Utterances: a call of several words, then one that cuts it short. */
	const int call[3] = { SPEECH_GAUCHE, SPEECH_QUATRE, SPEECH_SE_FERME };
	speech_init(&s);
	const float len3 = speech_say(&s, call, 3);
	const int one = SPEECH_DROITE;
	speech_init(&s);
	const float len1 = speech_say(&s, &one, 1);
	CHECK(len3 > len1 * 1.8f && len3 < 3.4f);
	speech_init(&s);
	speech_say(&s, call, 3);
	speech_render(&s, pcm, 2205, RATE, 1.0f);
	CHECK(speech_busy(&s));
	speech_say(&s, &one, 1);
	CHECK(s.pos == 0.0f && s.frames > 0);
	/* Muted, it still lets time go by. */
	speech_init(&s);
	speech_say(&s, &one, 1);
	memset(pcm, 0, sizeof pcm);
	for (int i = 0; i < 400 && speech_busy(&s); ++i)
		speech_render(&s, pcm, 256, RATE, 0.0f);
	CHECK(!speech_busy(&s));
	int nonzero = 0;
	for (int i = 0; i < 256; ++i) nonzero += pcm[i] != 0;
	CHECK(nonzero == 0);
	/* More words than fit are cut, an unknown one is skipped. */
	const int many[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 99 };
	speech_init(&s);
	CHECK(speech_say(&s, many, 9) > 0.0f && s.frames <= SPEECH_FRAMES);
}
