/* Forza3DS - sampled engine sound banks.
 *
 * One bank holds a few seamless loops of an engine, one per RPM band. Playback
 * picks the two bands around the current RPM, crossfades them and shifts each
 * loop's rate with the RPM, so a small set of samples covers the whole range.
 * The loops are plain signed 16-bit mono at the mixer rate; they are made
 * offline (tools/gen_engine_banks.c) from the engine voice, and can later be
 * replaced by real recordings without touching the player.
 *
 * File format, little endian:
 *   0  char magic[4] "F3EB"
 *   4  u16 version (1)
 *   6  u16 count
 *   8  count entries: u16 engineType, u16 bands, u32 offset
 *   at offset: u32 rpm[bands], then bands times { u32 length; i16 pcm[length] }
 * The blob is read-only: a bank only points inside it.
 */
#ifndef F3DS_ENGINEBANK_H
#define F3DS_ENGINEBANK_H

#include "common.h"

#define F3DS_BANK_BANDS 4

typedef struct {
	const uint8_t *blob;
	size_t size;
	int engineType;
	int bands;
	uint32_t rpm[F3DS_BANK_BANDS];
	const int16_t *pcm[F3DS_BANK_BANDS];
	uint32_t length[F3DS_BANK_BANDS];
} F3DSEngineBank;

/* Finds the bank of an engine type in a blob. False when the blob is not a
 * bank, is truncated, or holds no bank for that type. */
bool engine_bank_find(F3DSEngineBank *bank, const void *blob, size_t size, int engineType);

/* One sample at "rpm", in -1..1. "phase" is the player's per-band position,
 * zeroed when the bank is first used; the player advances it. */
float engine_bank_sample(const F3DSEngineBank *bank, float *phase, float rpm);

#endif
