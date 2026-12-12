#include "enginebank.h"
#include <string.h>

#define BANK_VERSION 2
#define BANK_VERSION_OLD 1
#define HEADER 8
#define ENTRY 8

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool engine_bank_find(F3DSEngineBank *bank, const void *blob, size_t size, int engineType)
{
	if (!bank)
		return false;
	memset(bank, 0, sizeof(*bank));
	if (!blob || size < HEADER)
		return false;
	const uint8_t *b = blob;
	if (memcmp(b, "F3EB", 4) != 0)
		return false;
	const int version = rd16(b + 4);
	if (version != BANK_VERSION && version != BANK_VERSION_OLD)
		return false;
	const int count = rd16(b + 6);
	if (size < HEADER + (size_t)count * ENTRY)
		return false;
	for (int i = 0; i < count; ++i) {
		const uint8_t *e = b + HEADER + i * ENTRY;
		if (rd16(e) != (uint16_t)engineType)
			continue;
		const int bands = version == BANK_VERSION_OLD ? rd16(e + 2) : e[2];
		const int layers = version == BANK_VERSION_OLD ? 1 : e[3];
		const uint32_t off = rd32(e + 4);
		if (bands < 1 || bands > F3DS_BANK_BANDS || layers < 1 || layers > F3DS_BANK_LAYERS ||
		    (size_t)off + 4u * (size_t)bands > size)
			return false;
		bank->blob = b;
		bank->size = size;
		bank->engineType = engineType;
		bank->bands = bands;
		bank->layers = layers;
		const uint8_t *p = b + off;
		for (int k = 0; k < bands; ++k)
			bank->rpm[k] = rd32(p + 4 * k);
		p += 4 * bands;
		for (int k = 0; k < bands; ++k) {
			for (int l = 0; l < layers; ++l) {
				if ((size_t)(p - b) + 4 > size)
					return false;
				const uint32_t len = rd32(p);
				p += 4;
				if (len < 8 || len > (size_t)(b + size - p) / 2 || (uintptr_t)p % 2 != 0)
					return false;
				bank->pcm[k][l] = (const int16_t *)p;
				bank->length[k][l] = len;
				p += (size_t)len * 2;
			}
		}
		for (int k = 1; k < bands; ++k)
			if (bank->rpm[k] <= bank->rpm[k - 1])
				return false;
		return true;
	}
	return false;
}

static inline float loop_at(const F3DSEngineBank *bank, int band, int layer, float phase)
{
	const uint32_t n = bank->length[band][layer];
	const int16_t *p = bank->pcm[band][layer];
	uint32_t k = (uint32_t)phase;
	if (k >= n)
		k = n - 1;
	const float a = (float)p[k];
	const float b = (float)p[k + 1 < n ? k + 1 : 0];
	return a + (b - a) * (phase - (float)k);
}

float engine_bank_sample(const F3DSEngineBank *bank, float *phase, float rpm, float load)
{
	if (!bank || bank->bands <= 0 || bank->layers <= 0 || !phase)
		return 0.0f;
	const int bands = bank->bands, layers = bank->layers;
	if (!(rpm > 0.0f) || !isfinite(rpm))
		rpm = (float)bank->rpm[0];

	/* The two bands around this RPM, and the share of the upper one. The
	 * first and last bands hold the ends. */
	int lo = 0;
	if (rpm >= (float)bank->rpm[bands - 1]) {
		lo = bands > 1 ? bands - 2 : 0;
	} else if (rpm > (float)bank->rpm[0]) {
		while (lo + 1 < bands && rpm >= (float)bank->rpm[lo + 1])
			++lo;
	}
	float tb = 0.0f;
	if (bands > 1 && lo + 1 < bands) {
		const float span = (float)bank->rpm[lo + 1] - (float)bank->rpm[lo];
		tb = span > 0.0f ? clampf((rpm - (float)bank->rpm[lo]) / span, 0.0f, 1.0f) : 0.0f;
	}
	const int hi = lo + 1 < bands ? lo + 1 : lo;
	const float tl = layers > 1 ? clampf(load, 0.0f, 1.0f) : 0.0f;
	const int l1 = layers > 1 ? 1 : 0;

	/* Every band keeps its own position, so a band that is not heard now
	 * is still in step when the RPM comes back to it. */
	for (int i = 0; i < bands; ++i) {
		const float rate = clampf(rpm / (float)bank->rpm[i], 0.25f, 4.0f);
		for (int l = 0; l < layers; ++l) {
			float *ph = &phase[i * F3DS_BANK_LAYERS + l];
			*ph += rate;
			if (*ph >= (float)bank->length[i][l])
				*ph -= (float)bank->length[i][l];
		}
	}
	const float a0 = loop_at(bank, lo, 0, phase[lo * F3DS_BANK_LAYERS]);
	const float a1 = loop_at(bank, lo, l1, phase[lo * F3DS_BANK_LAYERS + l1]);
	const float b0 = loop_at(bank, hi, 0, phase[hi * F3DS_BANK_LAYERS]);
	const float b1 = loop_at(bank, hi, l1, phase[hi * F3DS_BANK_LAYERS + l1]);
	const float low = a0 + (a1 - a0) * tl;
	const float high = b0 + (b1 - b0) * tl;
	return (low + (high - low) * tb) * (1.0f / 32768.0f);
}
