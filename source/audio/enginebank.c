#include "enginebank.h"
#include <string.h>

#define BANK_VERSION 1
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
	if (memcmp(b, "F3EB", 4) != 0 || rd16(b + 4) != BANK_VERSION)
		return false;
	const int count = rd16(b + 6);
	if (size < HEADER + (size_t)count * ENTRY)
		return false;
	for (int i = 0; i < count; ++i) {
		const uint8_t *e = b + HEADER + i * ENTRY;
		if (rd16(e) != (uint16_t)engineType)
			continue;
		const int bands = rd16(e + 2);
		const uint32_t off = rd32(e + 4);
		if (bands < 1 || bands > F3DS_BANK_BANDS || (size_t)off + 4u * (size_t)bands > size)
			return false;
		bank->blob = b;
		bank->size = size;
		bank->engineType = engineType;
		bank->bands = bands;
		const uint8_t *p = b + off;
		for (int k = 0; k < bands; ++k)
			bank->rpm[k] = rd32(p + 4 * k);
		p += 4 * bands;
		for (int k = 0; k < bands; ++k) {
			if ((size_t)(p - b) + 4 > size)
				return false;
			const uint32_t len = rd32(p);
			p += 4;
			if (len < 8 || len > (size_t)(b + size - p) / 2)
				return false;
			if ((uintptr_t)p % 2 != 0)
				return false;
			bank->pcm[k] = (const int16_t *)p;
			bank->length[k] = len;
			p += (size_t)len * 2;
		}
		for (int k = 1; k < bands; ++k)
			if (bank->rpm[k] <= bank->rpm[k - 1])
				return false;
		return true;
	}
	return false;
}

static inline float loop_at(const F3DSEngineBank *bank, int i, float phase)
{
	const uint32_t n = bank->length[i];
	const int16_t *p = bank->pcm[i];
	uint32_t k = (uint32_t)phase;
	if (k >= n)
		k = n - 1;
	const float a = (float)p[k];
	const float b = (float)p[k + 1 < n ? k + 1 : 0];
	return a + (b - a) * (phase - (float)k);
}

float engine_bank_sample(const F3DSEngineBank *bank, float *phase, float rpm)
{
	if (!bank || bank->bands <= 0 || !phase)
		return 0.0f;
	const int bands = bank->bands;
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
	float t = 0.0f;
	if (bands > 1 && lo + 1 < bands) {
		const float span = (float)bank->rpm[lo + 1] - (float)bank->rpm[lo];
		t = span > 0.0f ? clampf((rpm - (float)bank->rpm[lo]) / span, 0.0f, 1.0f) : 0.0f;
	}

	/* Every band keeps its own position, so a band that is not heard now
	 * is still in step when the RPM comes back to it. */
	for (int i = 0; i < bands; ++i) {
		const float rate = clampf(rpm / (float)bank->rpm[i], 0.25f, 4.0f);
		phase[i] += rate;
		if (phase[i] >= (float)bank->length[i])
			phase[i] -= (float)bank->length[i];
	}
	const float a = loop_at(bank, lo, phase[lo]);
	const float b = bands > 1 ? loop_at(bank, lo + 1 < bands ? lo + 1 : lo, phase[lo + 1 < bands ? lo + 1 : lo]) : a;
	return (a + (b - a) * t) * (1.0f / 32768.0f);
}
