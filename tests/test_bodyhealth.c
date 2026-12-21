/* Damage seen and felt: engine power, lamps, glass and smoke follow the bent
 * corners, and a blow between two cars hurts more than one against a wall. */
#include "test.h"
#include <string.h>
#include "damage.h"
#include "catalog.h"
#include "physics.h"

void test_bodyhealth(void)
{
	F3DSVehicleState s;
	memset(&s, 0, sizeof(s));
	CHECK(damage_front(&s) == 0.0f && damage_rear(&s) == 0.0f);
	CHECK(damage_engine(&s) == 1.0f && damage_power(&s) == 1.0f);
	CHECK(damage_headlights(&s) == 1.0f && damage_taillights(&s) == 1.0f);
	CHECK(damage_glass(&s) == 0.0f && damage_smoke_rate(&s) == 0.0f);

	s.damage[0] = 0.3f;
	CHECK(damage_headlights(&s) == 0.5f && damage_taillights(&s) == 1.0f);
	CHECK(damage_power(&s) < 1.0f && damage_glass(&s) > 0.0f);
	s.damage[1] = 0.3f;
	CHECK(damage_headlights(&s) == 0.0f);
	CHECK(damage_engine(&s) < 0.65f && damage_smoke_rate(&s) > 5.0f);

	s.damage[0] = s.damage[1] = 1.0f;
	CHECK(damage_engine(&s) == 0.2f);
	CHECK(damage_power(&s) >= 0.4f && damage_power(&s) < 0.41f);
	CHECK(damage_glass(&s) == 1.0f && damage_smoke_rate(&s) > 27.0f);
	s.damage[2] = s.damage[3] = 0.5f;
	CHECK(damage_taillights(&s) == 0.0f && damage_rear(&s) == 0.5f);

	/* A crushed nose really slows the car. */
	F3DSVehicleDef def;
	catalog_def(0, &def);
	float dist[2];
	for (int hurt = 0; hurt < 2; ++hurt) {
		F3DSVehicleState c;
		F3DSInputState in;
		memset(&c, 0, sizeof(c));
		memset(&in, 0, sizeof(in));
		c.visualModelId = 0;
		physics_place(&def, &c, NULL, fvec3(0.0f, 0.0f, 0.0f), 0.0f);
		if (hurt)
			c.damage[0] = c.damage[1] = 0.6f;
		in.throttle = 1.0f;
		for (int i = 0; i < 360; ++i)
			physics_step(&def, &c, &in, NULL, 1.0f / 60.0f);
		dist[hurt] = c.pos.z;
	}
	CHECK(dist[1] < dist[0] * 0.97f);
	CHECK(F3DS_PAIR_HARSHNESS > 1.0f);
}
