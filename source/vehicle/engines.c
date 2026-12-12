#include "engines.h"

static const F3DSEngineKind s_kind[F3DS_ENGINE_COUNT] = {
	/* Four in line: willing and a little raspy. */
	[F3DS_ENGINE_I4] = { "4 cyl. en ligne", 0.72f, 1.0f, 1.0f, 0.0f,
		{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
	/* Flat four: uneven exhaust pulses, a deep grumble. */
	[F3DS_ENGINE_BOXER4] = { "Boxer 4 cyl.", 0.78f, 0.95f, 0.95f, 0.0f,
		{ 0.9f, 1.15f, 0.8f, 0.9f, 0.7f }, 1.6f, 0.0f, 0.55f, 0.0f, 0.15f, 0.0f, 0.0f, 1.0f, 0.85f },
	/* Three cylinders: gruff and busy, light flywheel. */
	[F3DS_ENGINE_I3] = { "3 cylindres", 0.80f, 0.85f, 1.15f, 0.0f,
		{ 1.1f, 0.8f, 1.2f, 0.6f, 0.6f }, 1.5f, 0.0f, 0.0f, 0.30f, 0.10f, 0.0f, 0.0f, 1.0f, 0.95f },
	/* V6: smooth, strong mid-range. */
	[F3DS_ENGINE_V6] = { "V6", 0.84f, 1.05f, 0.95f, 0.0f,
		{ 0.9f, 1.0f, 1.2f, 0.9f, 0.9f }, 1.1f, 0.0f, 0.0f, 0.10f, 0.0f, 0.0f, 0.0f, 1.0f, 0.90f },
	/* Straight six: silky, rising wail. */
	[F3DS_ENGINE_I6] = { "6 cyl. en ligne", 0.80f, 1.10f, 1.0f, 0.0f,
		{ 0.8f, 1.0f, 1.3f, 0.8f, 1.0f }, 0.7f, 0.0f, 0.0f, 0.20f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
	/* Cross-plane V8: deep, round, burbling. */
	[F3DS_ENGINE_V8] = { "V8", 0.90f, 0.95f, 0.85f, 0.0f,
		{ 0.8f, 1.1f, 0.8f, 0.6f, 0.5f }, 1.5f, 1.0f, 0.0f, 0.05f, 0.85f, 0.0f, 0.0f, 1.0f, 0.80f },
	/* V10: high and tearing. */
	[F3DS_ENGINE_V10] = { "V10", 0.70f, 1.35f, 1.20f, 0.0f,
		{ 0.7f, 1.0f, 1.0f, 1.2f, 1.1f }, 0.5f, 0.0f, 0.0f, 0.45f, 0.30f, 0.0f, 0.0f, 1.0f, 1.15f },
	/* V12: smooth turbine scream. */
	[F3DS_ENGINE_V12] = { "V12", 0.72f, 1.30f, 1.15f, 0.0f,
		{ 0.6f, 0.9f, 1.0f, 1.3f, 1.2f }, 0.4f, 0.0f, 0.0f, 0.25f, 0.20f, 0.0f, 0.0f, 1.0f, 1.20f },
	/* Rotary: little torque down low, a buzz up to a very high rev. */
	[F3DS_ENGINE_ROTARY] = { "Rotatif 2 rotors", 0.52f, 1.45f, 1.45f, 0.0f,
		{ 0.5f, 1.3f, 1.4f, 1.0f, 0.9f }, 0.0f, 0.0f, 0.0f, 0.85f, 0.55f, 0.0f, 0.0f, 2.0f, 1.25f },
	/* Electric: full torque from a standstill, then it fades away. */
	[F3DS_ENGINE_ELECTRIC] = { "Moteur électrique", 1.0f, 1.0f, 3.0f, 0.34f,
		{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f }, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f },
	/* Diesel: low revs, a lot of torque, a knock at every stroke. */
	[F3DS_ENGINE_DIESEL] = { "Diesel", 0.92f, 0.90f, 0.70f, 0.0f,
		{ 1.2f, 0.9f, 0.7f, 0.4f, 0.3f }, 1.4f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.80f },
	/* V-twin: strong uneven thump, one bank after the other. */
	[F3DS_ENGINE_V2] = { "V2", 0.86f, 0.90f, 1.20f, 0.0f,
		{ 1.2f, 0.9f, 0.6f, 0.5f, 0.4f }, 1.8f, 0.8f, 0.0f, 0.10f, 0.45f, 0.0f, 0.0f, 1.0f, 0.85f },
	/* Two stroke: a pulse every turn, bright and busy. */
	[F3DS_ENGINE_TWO_STROKE] = { "2 temps", 0.62f, 0.80f, 1.30f, 0.0f,
		{ 1.3f, 1.0f, 0.8f, 0.5f, 0.4f }, 1.2f, 0.0f, 0.0f, 0.50f, 0.25f, 0.0f, 0.0f, 2.0f, 1.10f },
	/* W16: four banks of four, silky and enormous. */
	[F3DS_ENGINE_W16] = { "W16", 0.80f, 1.25f, 1.10f, 0.0f,
		{ 0.7f, 0.9f, 1.0f, 1.2f, 1.3f }, 0.3f, 0.0f, 0.0f, 0.20f, 0.10f, 0.0f, 0.0f, 1.0f, 1.15f },
};

const F3DSEngineKind *engine_kind(int type)
{
	return &s_kind[(unsigned)type < F3DS_ENGINE_COUNT ? type : F3DS_ENGINE_I4];
}

const char *engine_name(int type) { return engine_kind(type)->name; }

bool engine_is_electric(int type) { return type == F3DS_ENGINE_ELECTRIC; }

int engine_firing(int type, int cylinders, float angle[ENGINE_PULSES_MAX], uint8_t bank[ENGINE_PULSES_MAX])
{
	if (engine_is_electric(type))
		return 0;
	const F3DSEngineKind *k = engine_kind(type);
	int n = (int)((float)(cylinders > 0 ? cylinders : 4) * k->pitch + 0.5f);
	n = n < 1 ? 1 : n > ENGINE_PULSES_MAX ? ENGINE_PULSES_MAX : n;
	for (int i = 0; i < n; ++i) {
		angle[i] = (float)i / (float)n;
		bank[i] = 0;
	}
	switch (type) {
	case F3DS_ENGINE_V6: {
		/* Odd-fire V6: 90 and 150 degrees apart, banks alternating. */
		static const float a[6] = { 0.0f, 90.0f, 240.0f, 330.0f, 480.0f, 570.0f };
		for (int i = 0; i < 6 && n == 6; ++i) {
			angle[i] = a[i] / 720.0f;
			bank[i] = (uint8_t)(i & 1);
		}
		break;
	}
	case F3DS_ENGINE_V8: {
		/* Cross-plane crank: two pulses in a row from the same bank give the burble. */
		static const uint8_t b[8] = { 0, 1, 1, 0, 1, 0, 0, 1 };
		for (int i = 0; i < 8 && n == 8; ++i)
			bank[i] = b[i];
		break;
	}
	case F3DS_ENGINE_BOXER4:
		/* Unequal headers: the banks fire in pairs, a rumble. */
		for (int i = 0; i < n; ++i)
			bank[i] = (uint8_t)((i >> 1) & 1);
		break;
	case F3DS_ENGINE_V2: {
		/* V-twin: two blows 315 degrees apart, one per bank. */
		static const float a[2] = { 0.0f, 315.0f };
		for (int i = 0; i < 2 && n == 2; ++i) {
			angle[i] = a[i] / 720.0f;
			bank[i] = (uint8_t)i;
		}
		break;
	}
	case F3DS_ENGINE_W16:
		/* Four banks of four, taken as alternating here. */
		for (int i = 0; i < n; ++i)
			bank[i] = (uint8_t)(i & 1);
		break;
	case F3DS_ENGINE_V10:
	case F3DS_ENGINE_V12:
		for (int i = 0; i < n; ++i)
			bank[i] = (uint8_t)(i & 1);
		break;
	default:
		break;
	}
	return n;
}
