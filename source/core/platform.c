#include "platform.h"
#include <3ds.h>
#include <3ds/allocator/mappable.h>

/* --------------------------------------------------------------- memory -- */

/* The island generator works in the normal heap and the renderer in the
 * linear heap. libctru would give the linear heap at most 32 MiB; this split
 * keeps what the largest island needs in the normal heap and hands the rest to
 * the renderer, so that a console with more memory keeps more sectors. */
#define HEAP_WANTED   (36u << 20)
#define LINEAR_FLOOR  (24u << 20)
#define LINEAR_CEIL   (64u << 20)
#define HEAP_AREA     (OS_HEAP_AREA_END - OS_HEAP_AREA_BEGIN)

extern char *fake_heap_start, *fake_heap_end;
extern u32 __ctru_heap, __ctru_linear_heap, __ctru_heap_size, __ctru_linear_heap_size;

/* Replaces the weak allocator of libctru, called before main(). */
void __system_allocateHeaps(void)
{
	Handle limit = 0;
	if (R_FAILED(svcGetResourceLimit(&limit, CUR_PROCESS_HANDLE)))
		svcBreak(USERBREAK_PANIC);
	s64 most = 0, used = 0;
	ResourceLimitType type = RESLIMIT_COMMIT;
	svcGetResourceLimitLimitValues(&most, limit, &type, 1);
	svcGetResourceLimitCurrentValues(&used, limit, &type, 1);
	svcCloseHandle(limit);
	const u32 remaining = (u32)(most - used) & ~0xFFFu;

	u32 linear = remaining > HEAP_WANTED ? remaining - HEAP_WANTED : 0;
	if (linear < LINEAR_FLOOR)
		linear = LINEAR_FLOOR;
	if (linear > LINEAR_CEIL)
		linear = LINEAR_CEIL;
	/* Very small memory layouts: share what there is. */
	if (linear > remaining / 2 && remaining < HEAP_WANTED + LINEAR_FLOOR)
		linear = (remaining / 2) & ~0xFFFu;
	u32 heap = remaining - linear;
	if (heap > HEAP_AREA) {
		linear += heap - HEAP_AREA;
		heap = HEAP_AREA;
	}
	__ctru_heap_size = heap;
	__ctru_linear_heap_size = linear;
	if (R_FAILED(svcControlMemory(&__ctru_heap, OS_HEAP_AREA_BEGIN, 0, heap, MEMOP_ALLOC,
	    MEMPERM_READ | MEMPERM_WRITE)) ||
	    R_FAILED(svcControlMemory(&__ctru_linear_heap, 0, 0, linear, MEMOP_ALLOC_LINEAR,
	    MEMPERM_READ | MEMPERM_WRITE)))
		svcBreak(USERBREAK_PANIC);
	mappableInit(OS_MAP_AREA_BEGIN, OS_MAP_AREA_END);
	fake_heap_start = (char *)__ctru_heap;
	fake_heap_end = fake_heap_start + heap;
}

/* -------------------------------------------------------------- console -- */

void platform_init(F3DSPlatformInfo *info)
{
	info->isNew3DS = false;
	info->clockBoosted = false;
	info->appCpuTimeSet = false;
	info->appMemType = osGetApplicationMemType();
	info->appMemSizeBytes = osGetMemRegionSize(MEMREGION_APPLICATION);

	if (R_FAILED(APT_CheckNew3DS(&info->isNew3DS)))
		info->isNew3DS = false;
	/* The older consoles have neither the faster clock nor the extra cores:
	 * nothing of that is asked of them. */
	if (!info->isNew3DS)
		return;

	/* 804 MHz ARM11 (LGR2) boost. */
	osSetSpeedupEnable(true);
	info->clockBoosted = true;

	/* Application CPU time limit: 80 percent, required to schedule work
	 * on the extra cores (core 2 / core 3) of the New 3DS. */
	if (R_SUCCEEDED(APT_SetAppCpuTimeLimit(80)))
		info->appCpuTimeSet = true;
}
