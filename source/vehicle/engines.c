#include "engines.h"

static const F3DSEngineKind s_kind[F3DS_ENGINE_COUNT] = {
	/* Four in line: willing and a little raspy. */
	[F3DS_ENGINE_I4] = { "4 cylindres en ligne", 0.72f, 1.0f, 1.0f, 0.0f,
		{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f },
	/* Flat four: uneven exhaust pulses, a deep grumble. */
	[F3DS_ENGINE_BOXER4] = { "Boxer 4 cylindres", 0.78f, 0.95f, 0.95f, 0.0f,
		{ 0.9f, 1.15f, 0.8f, 0.9f, 0.7f }, 1.6f, 0.0f, 0.55f, 0.0f, 0.15f, 0.0f, 0.0f, 1.0f, 0.85f },
	/* Three cylinders: gruff and busy, light flywheel. */
	[F3DS_ENGINE_I3] = { "3 cylindres", 0.80f, 0.85f, 1.15f, 0.0f,
		{ 1.1f, 0.8f, 1.2f, 0.6f, 0.6f }, 1.5f, 0.0f, 0.0f, 0.30f, 0.10f, 0.0f, 0.0f, 1.0f, 0.95f },
	/* V6: smooth, strong mid-range. */
	[F3DS_ENGINE_V6] = { "V6", 0.84f, 1.05f, 0.95f, 0.0f,
		{ 0.9f, 1.0f, 1.2f, 0.9f, 0.9f }, 1.1f, 0.0f, 0.0f, 0.10f, 0.0f, 0.0f, 0.0f, 1.0f, 0.90f },
	/* Straight six: silky, rising wail. */
	[F3DS_ENGINE_I6] = { "6 cylindres en ligne", 0.80f, 1.10f, 1.0f, 0.0f,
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
};

const F3DSEngineKind *engine_kind(int type)
{
	return &s_kind[(unsigned)type < F3DS_ENGINE_COUNT ? type : F3DS_ENGINE_I4];
}

const char *engine_name(int type) { return engine_kind(type)->name; }

bool engine_is_electric(int type) { return type == F3DS_ENGINE_ELECTRIC; }
