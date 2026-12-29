/* Forza3DS - Citro3D renderer for the top screen (3DS only). */
#ifndef F3DS_RENDERER_H
#define F3DS_RENDERER_H

#include "app.h"

typedef struct {
	float cpuMs, gpuMs;      /* last frame, from citro3d */
	int draws;
	uint32_t vertices;
	float cmdBufUsage;       /* 0..1 */
} F3DSRenderStats;

/* Builds textures and fixed geometry and starts the sector builder. Returns
 * false on allocation or GPU failure. */
bool renderer_init(bool newModel);
void renderer_exit(void);
/* Stops using the island: call before it is freed or regenerated. */
void renderer_wait_idle(void);
/* Waits for the frame slot of the chosen limit (30 or 60) and draws. */
void renderer_render(const F3DSView *view, int fpsLimit);
/* Saves the picture just drawn on the top screen as a BMP. Between two frames. */
bool renderer_capture(const char *path);
/* True when the tree models were read: trees can then be drawn one by one. */
bool renderer_trees_ready(void);
void renderer_stats(F3DSRenderStats *out);

#endif
