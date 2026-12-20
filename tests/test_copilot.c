#include "test.h"
#include <string.h>
#include "copilot.h"

static F3DSPaceNote note(int dir, int grade, int flags, float dist, float radius)
{
	F3DSPaceNote n;
	memset(&n, 0, sizeof n);
	n.dir = (uint8_t)dir;
	n.grade = (uint8_t)grade;
	n.flags = (uint8_t)flags;
	n.dist = dist;
	n.radius = radius;
	n.length = 40.0f;
	return n;
}

void test_copilot(void)
{
	int w[SPEECH_UTTERANCE_MAX];
	/* The words of a call. */
	F3DSPaceNote n = note(PACE_LEFT, 4, 0, 100.0f, 70.0f);
	CHECK(copilot_words(&n, false, w) == 2 && w[0] == SPEECH_GAUCHE && w[1] == SPEECH_QUATRE);
	n = note(PACE_RIGHT, 1, PACE_TIGHTENS, 100.0f, 12.0f);
	CHECK(copilot_words(&n, false, w) == 3 && w[0] == SPEECH_DROITE && w[1] == SPEECH_EPINGLE && w[2] == SPEECH_SE_FERME);
	CHECK(copilot_words(&n, true, w) == 4 && w[0] == SPEECH_FREINE && w[1] == SPEECH_DROITE);
	n = note(PACE_LEFT, 3, PACE_CHICANE | PACE_LONG, 100.0f, 40.0f);
	CHECK(copilot_words(&n, false, w) == 3 && w[2] == SPEECH_CHICANE);
	n = note(PACE_LEFT, 5, PACE_OPENS, 100.0f, 120.0f);
	CHECK(copilot_words(&n, false, w) == 3 && w[1] == SPEECH_CINQ && w[2] == SPEECH_SOUVRE);
	n = note(PACE_LEFT, 6, 0, 100.0f, 200.0f);
	CHECK(copilot_words(&n, false, w) == 0 && copilot_words(NULL, false, w) == 0);
	for (int g = 1; g <= 5; ++g) {
		n = note(PACE_LEFT, g, PACE_LONG, 100.0f, 50.0f);
		const int k = copilot_words(&n, true, w);
		CHECK(k > 0 && k <= SPEECH_UTTERANCE_MAX);
		for (int i = 0; i < k; ++i)
			CHECK(w[i] >= 0 && w[i] < SPEECH_WORD_COUNT);
	}

	/* A bend is called once, when it comes within about five seconds. */
	F3DSCopilot c;
	copilot_init(&c);
	F3DSPaceNote list[2];
	list[0] = note(PACE_RIGHT, 3, 0, 400.0f, 45.0f);
	CHECK(copilot_update(&c, list, 1, 0.0f, 30.0f, 0.25f, w) == 0);   /* 400 m: too far */
	list[0].dist = 160.0f;
	int k = copilot_update(&c, list, 1, 240.0f, 30.0f, 0.25f, w);       /* 165 m lead at 30 m/s */
	CHECK(k >= 2 && w[0] != SPEECH_FREINE && w[1] == SPEECH_TROIS);
	list[0].dist = 150.0f;
	CHECK(copilot_update(&c, list, 1, 250.0f, 30.0f, 0.25f, w) == 0);   /* same bend, 10 m later */
	/* Odometer drift of a few metres between scans does not make it a new bend. */
	list[0].dist = 120.0f;
	CHECK(copilot_update(&c, list, 1, 284.0f, 30.0f, 3.0f, w) == 0);

	/* A second bend waits for the first call to be over. */
	list[1] = note(PACE_LEFT, 2, 0, 130.0f, 25.0f);
	list[0] = note(PACE_RIGHT, 3, 0, 20.0f, 45.0f);
	copilot_init(&c);
	k = copilot_update(&c, &list[1], 1, 0.0f, 25.0f, 0.25f, w);
	CHECK(k >= 2);
	F3DSPaceNote second = note(PACE_RIGHT, 4, 0, 125.0f, 80.0f);
	CHECK(copilot_update(&c, &second, 1, 60.0f, 25.0f, 0.25f, w) == 0);  /* quiet for now */
	CHECK(copilot_update(&c, &second, 1, 60.0f, 25.0f, 3.0f, w) >= 2);

	/* Braking is called for a tight bend taken too fast, and not for a slow car. */
	copilot_init(&c);
	F3DSPaceNote tight = note(PACE_LEFT, 2, 0, 100.0f, 22.0f);
	k = copilot_update(&c, &tight, 1, 0.0f, 40.0f, 0.25f, w);
	CHECK(k == 3 && w[0] == SPEECH_FREINE);
	copilot_init(&c);
	k = copilot_update(&c, &tight, 1, 0.0f, 10.0f, 0.25f, w);
	CHECK(k == 0 || w[0] != SPEECH_FREINE);
	tight.dist = 60.0f;
	k = copilot_update(&c, &tight, 1, 0.0f, 10.0f, 0.25f, w);
	CHECK(k == 2 && w[0] == SPEECH_GAUCHE);

	/* A bend that is too close, or too gentle, is skipped for good. */
	copilot_init(&c);
	F3DSPaceNote close = note(PACE_LEFT, 3, 0, 10.0f, 40.0f);
	CHECK(copilot_update(&c, &close, 1, 0.0f, 20.0f, 0.25f, w) == 0);
	close.dist = 9.0f;
	CHECK(copilot_update(&c, &close, 1, 1.0f, 20.0f, 0.25f, w) == 0 && c.keys == 1);

	/* The memory of called bends is bounded. */
	copilot_init(&c);
	for (int i = 0; i < 20; ++i) {
		F3DSPaceNote far = note(PACE_LEFT, 3, 0, 100.0f, 40.0f);
		copilot_update(&c, &far, 1, (float)i * 500.0f, 20.0f, 5.0f, w);
	}
	CHECK(c.keys == COPILOT_KEYS);
}
