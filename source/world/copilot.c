#include "copilot.h"
#include <math.h>
#include <string.h>

void copilot_init(F3DSCopilot *c)
{
	memset(c, 0, sizeof *c);
}

int copilot_words(const F3DSPaceNote *n, bool brake, int *words)
{
	if (!n || !words || n->grade < 1 || n->grade > 5)
		return 0;
	int k = 0;
	if (brake)
		words[k++] = SPEECH_FREINE;
	words[k++] = n->dir == PACE_LEFT ? SPEECH_GAUCHE : SPEECH_DROITE;
	words[k++] = n->grade == 1 ? SPEECH_EPINGLE : SPEECH_UN + (n->grade - 1);
	if (k < SPEECH_UTTERANCE_MAX) {
		if (n->flags & PACE_CHICANE) words[k++] = SPEECH_CHICANE;
		else if (n->flags & PACE_TIGHTENS) words[k++] = SPEECH_SE_FERME;
		else if (n->flags & PACE_OPENS) words[k++] = SPEECH_SOUVRE;
		else if (n->flags & PACE_LONG) words[k++] = SPEECH_LONG;
	}
	return k;
}

static bool called(const F3DSCopilot *c, float key, float tolerance)
{
	for (int i = 0; i < c->keys; ++i)
		if (fabsf(c->key[i] - key) < tolerance)
			return true;
	return false;
}

static void remember(F3DSCopilot *c, float key)
{
	c->key[c->next] = key;
	c->next = (c->next + 1) % COPILOT_KEYS;
	if (c->keys < COPILOT_KEYS)
		++c->keys;
}

int copilot_update(F3DSCopilot *c, const F3DSPaceNote *notes, int count, float odometer,
	float speed, float dt, int *words)
{
	if (c->quiet > 0.0f)
		c->quiet -= dt;
	/* The bend is called about five seconds before it: further when going fast. */
	const float lead = clampf(speed * 5.5f, 70.0f, 260.0f);
	for (int i = 0; i < count; ++i) {
		const F3DSPaceNote *n = &notes[i];
		if (n->dist > lead)
			break;
		const float key = odometer + n->dist;
		if (called(c, key, 30.0f + n->dist * 0.08f))
			continue;
		/* Too late, or not worth it: it is marked as done without a word. */
		if (n->dist < 18.0f || n->grade > 5) {
			remember(c, key);
			continue;
		}
		if (c->quiet > 0.0f)
			return 0;
		const bool brake = n->grade <= 3 && speed > pace_speed(n->radius) * 1.3f && n->dist < speed * 4.5f;
		const int k = copilot_words(n, brake, words);
		if (!k) {
			remember(c, key);
			continue;
		}
		remember(c, key);
		c->quiet = 1.6f + 0.45f * (float)k;
		return k;
	}
	return 0;
}
