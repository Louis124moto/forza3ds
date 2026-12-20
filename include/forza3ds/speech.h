/* Forza3DS - a small formant speech synthesiser for the co-driver: a few
 * dozen French words and numbers, built from phonemes (glottal source, three
 * formants, noise for the fricatives and the bursts) and played through an
 * intercom filter. Hardware independent: renders signed 16-bit mono samples. */
#ifndef F3DS_SPEECH_H
#define F3DS_SPEECH_H

#include "common.h"

enum {
	SPEECH_GAUCHE = 0, SPEECH_DROITE,
	SPEECH_UN, SPEECH_DEUX, SPEECH_TROIS, SPEECH_QUATRE, SPEECH_CINQ, SPEECH_SIX,
	SPEECH_EPINGLE, SPEECH_SE_FERME, SPEECH_SOUVRE, SPEECH_LONG, SPEECH_CHICANE,
	SPEECH_ATTENTION, SPEECH_TOUT_DROIT, SPEECH_COUPE, SPEECH_FREINE,
	SPEECH_WORD_COUNT
};

#define SPEECH_FRAMES 700       /* 5 ms each: 3.5 s of speech at most */
#define SPEECH_UTTERANCE_MAX 6  /* words */

typedef struct {
	float f[3], bw[3];
	float av, ah, af, ffc, fbw, nasal, f0;
} F3DSSpeechFrame;

typedef struct {
	F3DSSpeechFrame frame[SPEECH_FRAMES];
	int frames;        /* length of the utterance being spoken */
	float pos;         /* frames played so far */
	/* Filters and source. */
	float phase, lpSrc;
	float res[5][2];   /* state of the resonators: three formants, the fixed fourth, the nasal */
	float noiseLow, noiseBand[2];
	float hp, lpOut1, lpOut2, prevY, prevN;
	float coef[5][3];
	int coefAge;
	uint32_t rng;
} F3DSSpeech;

void speech_init(F3DSSpeech *s);
/* Starts saying the words (SPEECH_*), replacing what is being said. Returns the
 * length in seconds, 0 when nothing could be built. */
float speech_say(F3DSSpeech *s, const int *words, int count);
/* The same for a sequence of phonemes written as in speech_phonemes(). */
float speech_say_phonemes(F3DSSpeech *s, const char *phonemes);
bool speech_busy(const F3DSSpeech *s);
/* The phonemes of a word, for tests and tools. */
const char *speech_phonemes(int word);
/* Adds the voice to "out" (mono, signed 16 bit) at the given sample rate. */
void speech_render(F3DSSpeech *s, int16_t *out, int count, float rate, float volume);

#endif
