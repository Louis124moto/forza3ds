#include "hdstream.h"

void hd_init(F3DSHdStream *s)
{
	s->shown = s->loading = s->failed = -1;
	s->done = 0;
}

bool hd_next(F3DSHdStream *s, int wanted, uint32_t *offset, uint32_t *bytes)
{
	if (wanted < 0)
		return false;
	if (wanted == s->shown) {
		/* Back where the textures already are: drop the other set. */
		s->loading = -1;
		return false;
	}
	if (wanted == s->failed)
		return false;
	if (s->loading != wanted) {
		s->loading = wanted;
		s->failed = -1;
		s->done = 0;
	}
	const uint32_t end = s->done < F3DS_HD_GROUND_BYTES ? F3DS_HD_GROUND_BYTES :
		F3DS_HD_GROUND_BYTES + F3DS_HD_WALLS_BYTES;
	*offset = s->done;
	*bytes = end - s->done < F3DS_HD_CHUNK ? end - s->done : F3DS_HD_CHUNK;
	return true;
}

bool hd_advance(F3DSHdStream *s, uint32_t bytes)
{
	s->done += bytes;
	if (s->loading < 0 || s->done < F3DS_HD_GROUND_BYTES + F3DS_HD_WALLS_BYTES)
		return false;
	s->shown = s->loading;
	s->loading = -1;
	return true;
}

void hd_fail(F3DSHdStream *s)
{
	s->failed = s->loading;
	s->loading = -1;
}
