#ifndef _SYLLABLE_SYSINFO_H
#define _SYLLABLE_SYSINFO_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* What the kernel tells of the machine and of itself: a call of Syllable's
 * own, which Linux does not have. */

#ifdef __cplusplus
extern "C" {
#endif

#include <syllable/types.h>

#define MAX_CPU_COUNT	16

enum {
	CPU_FEATURE_NONE = 0x00,
	CPU_FEATURE_MMX = 0x01,
	CPU_FEATURE_MMX2 = 0x02,
	CPU_FEATURE_3DNOW = 0x04,
	CPU_FEATURE_3DNOWEX = 0x08,
	CPU_FEATURE_SSE = 0x10,
	CPU_FEATURE_SSE2 = 0x20,
	CPU_FEATURE_APIC = 0x40,
	CPU_FEATURE_FXSAVE = 0x80
};

typedef struct {
	uint64_t nCoreSpeed;
	uint64_t nBusSpeed;
	bigtime_t nActiveTime;
} CPUInfo_s;

/* the form of system_info below */
enum { SYS_INFO_VERSION = 4 };

typedef struct {
	int64_t nKernelVersion;
	char zKernelName[OS_NAME_LENGTH];
	char zKernelBuildDate[OS_NAME_LENGTH];
	char zKernelBuildTime[OS_NAME_LENGTH];
	char zKernelCpuArch[OS_NAME_LENGTH];
	char zKernelSystem[OS_NAME_LENGTH];
	char zKernelBootParams[4096];
	bigtime_t nBootTime;		/* microseconds since 1970 */
	int nCPUCount;
	int nCPUType;			/* CPU_FEATURE_* */
	CPUInfo_s asCPUInfo[MAX_CPU_COUNT];
	int nMaxPages;			/* of physical memory */
	int nFreePages;
	int nCommitedPages;
	int nKernelMemSize;
	int nPageFaults;
	int nUsedSemaphores;
	int nUsedPorts;
	int nUsedThreads;
	int nUsedProcesses;
	int nLoadedImageCount;
	int nImageInstanceCount;
	int nOpenFileCount;
	int nAllocatedInodes;
	int nLoadedInodes;
	int nUsedInodes;
	int nBlockCacheSize;
	int nDirtyCacheSize;
	int nLockedCacheBlocks;
} system_info;

#ifndef __KERNEL__
status_t get_system_info(system_info *__info);
#endif

#ifdef __cplusplus
}
#endif

#endif
