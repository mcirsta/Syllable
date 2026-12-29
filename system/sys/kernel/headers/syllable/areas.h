#ifndef _SYLLABLE_AREAS_H
#define _SYLLABLE_AREAS_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* Areas: Syllable's own calls, which Linux does not have. An area is a
 * named range of pages that other processes can map too (clone_area()),
 * with a grant from its owner; the application server shares bitmaps so. Like every call
 * in the C library, they return -1 and set errno when they fail. */

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <syllable/types.h>

typedef struct {
	char zName[OS_NAME_LENGTH];
	area_id hAreaID;
	size_t nSize;
	int nLock;
	uint32_t nProtection;
	proc_id hProcess;
	uint32_t nAllocSize;
	void *pAddress;
} AreaInfo_s;

/* how the pages are kept in memory */
#define AREA_NO_LOCK		0
#define AREA_LAZY_LOCK		1
#define AREA_FULL_LOCK		2
#define AREA_CONTIGUOUS		3

/* protection */
#define AREA_NONE		0x00000000
#define AREA_READ		0x00000001
#define AREA_WRITE		0x00000002
#define AREA_EXEC		0x00000004
#define AREA_FULL_ACCESS	(AREA_READ | AREA_WRITE | AREA_EXEC)
#define AREA_WRCOMB		0x00000010

/* where: *__address is used as this says */
#define AREA_ANY_ADDRESS	0x00000000
#define AREA_EXACT_ADDRESS	0x00000100
#define AREA_BASE_ADDRESS	0x00000200
#define AREA_CLONE_ADDRESS	0x00000300
#define AREA_ADDR_SPEC_MASK	0x00000f00
#define AREA_TOP_DOWN		0x00001000

/* __address, if not NULL, is where to put the area and gets where it is. */
#ifndef __KERNEL__
area_id create_area(const char *__name, void **__address, size_t __size, flags_t __protection, flags_t __lock);
area_id clone_area(const char *__name, void **__address, flags_t __protection, flags_t __lock, area_id __source);
/* Set the access allowed on future clones by this process (getpid).
 * Pass AREA_READ and optionally AREA_WRITE and AREA_EXEC. A clone
 * carries no right to grant it again. Grants end at exec or exit. */
status_t grant_area(area_id __area, proc_id __pid, flags_t __access);
status_t delete_area(area_id __area);
#endif
/* Maps the area onto physical memory, for drivers' frame buffers */
#ifndef __KERNEL__
status_t remap_area(area_id __area, void *__physical);
status_t get_area_info(area_id __area, AreaInfo_s *__info);
#endif

#ifdef __cplusplus
}
#endif

#endif
