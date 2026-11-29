/* Forza3DS - console bring-up: memory split and the New 3DS features.
 *  - New 3DS: 804 MHz clock (osSetSpeedupEnable) and application CPU time on
 *    the extra cores, used by the sector builder.
 *  - Old 3DS / 2DS: the game runs with the same features and settings, without
 *    the clock, cores and memory these consoles do not have. */
#ifndef F3DS_PLATFORM_H
#define F3DS_PLATFORM_H

#include "common.h"

typedef struct {
	bool isNew3DS;
	bool clockBoosted;      /* 804 MHz speedup enabled */
	bool appCpuTimeSet;     /* APT CPU time limit accepted */
	u32 appMemType;         /* 0-5 Old 3DS, 6-8 New 3DS */
	u32 appMemSizeBytes;    /* APPLICATION region size */
} F3DSPlatformInfo;

void platform_init(F3DSPlatformInfo *info);

#endif
