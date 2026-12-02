/* Forza3DS - NDSP output for the synthesiser (3DS only). */
#ifndef F3DS_ENGINE_AUDIO_H
#define F3DS_ENGINE_AUDIO_H

#include "ambience.h"
#include "synth.h"

/* False when the DSP cannot be started (usually a missing dspfirm.cdc). */
bool engine_audio_init(void);
/* The car and its surroundings, as of now. */
void engine_audio_set(const F3DSSynthParams *p, const F3DSAmbienceParams *a);
void engine_audio_pause(bool paused);
void engine_audio_exit(void);

#endif
