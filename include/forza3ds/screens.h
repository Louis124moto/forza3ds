/* Forza3DS - lower screen: menus, driving instruments and map. */
#ifndef F3DS_SCREENS_H
#define F3DS_SCREENS_H

#include "app.h"
#include "canvas.h"

void screens_draw(F3DSCanvas *c, const F3DSApp *app);
/* Shown while the island is generated. */
void screens_draw_loading(F3DSCanvas *c, int seed, int km, int percent, const char *step);

#endif
