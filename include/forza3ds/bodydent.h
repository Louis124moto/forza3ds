/* Forza3DS - visible bodywork damage. Hardware independent. */
#ifndef F3DS_BODYDENT_H
#define F3DS_BODYDENT_H

#include "meshbuild.h"
#include "vehicle.h"

/* Records a hit at a body frame point; "push" is the direction the obstacle
 * moves the metal. Speeds below a few m/s leave no mark. */
void dent_add(F3DSVehicleState *s, float x, float z, float pushX, float pushZ, float speed);

/* Copies "count" vertices of the body and crumples them around the dents. */
void dent_apply(F3DSVertex *dst, const F3DSVertex *src, uint32_t count, const F3DSDent *dent, int n);

/* Largest dent depth, m: 0 for an unharmed body. */
float dent_worst(const F3DSVehicleState *s);

#endif
