/* Forza3DS - the co-driver: decides when to call the next bend and what to
 * say, from the pace notes. Hardware independent. */
#ifndef F3DS_COPILOT_H
#define F3DS_COPILOT_H

#include "pacenotes.h"
#include "speech.h"

#define COPILOT_KEYS 8

typedef struct {
	float key[COPILOT_KEYS];   /* odometer + distance ahead of the bends already called */
	int keys, next;
	float quiet;               /* s before the next call */
} F3DSCopilot;

void copilot_init(F3DSCopilot *c);
/* Words (SPEECH_*) of a note, at most SPEECH_UTTERANCE_MAX. Zero for a bend not worth calling. */
int copilot_words(const F3DSPaceNote *n, bool brake, int *words);
/* Call to make now, if any: the words are written and their count returned.
 * "odometer" is the distance driven (m), "speed" in m/s, "dt" the time since
 * the last call. */
int copilot_update(F3DSCopilot *c, const F3DSPaceNote *notes, int count, float odometer,
	float speed, float dt, int *words);

#endif
