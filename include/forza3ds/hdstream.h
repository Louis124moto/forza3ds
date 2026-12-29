/* Forza3DS - which high definition ground and facade textures to read from
 * the SD card: one set per kind of region, read a piece per frame into a spare
 * set and shown when complete. Hardware independent. */
#ifndef F3DS_HDSTREAM_H
#define F3DS_HDSTREAM_H

#include "common.h"

#define F3DS_HD_GROUND_BYTES 2795520u   /* 1024 x 1024 RGB565, 6 levels */
#define F3DS_HD_WALLS_BYTES 696320u     /* 1024 x 256 RGB5A1, 4 levels */
#define F3DS_HD_CHUNK 32768u            /* read per frame: a few ms from the card */

typedef struct {
	int shown, loading, failed;    /* region kinds; -1 none */
	uint32_t done;                 /* bytes of "loading" read so far */
} F3DSHdStream;

void hd_init(F3DSHdStream *s);
/* The next piece to read for the region kind "wanted": bytes [offset,
 * offset + bytes) of its set, ground first. False when there is nothing to do.
 * A piece never crosses from the ground into the facades. */
bool hd_next(F3DSHdStream *s, int wanted, uint32_t *offset, uint32_t *bytes);
/* The piece was read. True when the set is complete and should be shown. */
bool hd_advance(F3DSHdStream *s, uint32_t bytes);
/* The read failed: the region is not asked for again until another one was. */
void hd_fail(F3DSHdStream *s);

#endif
