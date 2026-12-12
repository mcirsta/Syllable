#ifndef _SYLLABLE_PCI_H
#define _SYLLABLE_PCI_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* The devices on the PCI bus, for drivers outside the kernel such as the
 * application server's: a call of Syllable's own, which Linux does not
 * have. */

#ifdef __cplusplus
extern "C" {
#endif

#include <syllable/types.h>

typedef struct {
	int nBus;
	int nDevice;
	int nFunction;
	uint16_t nVendorID;
	uint16_t nDeviceID;
	uint8_t nRevisionID;
	uint8_t nClassApi;
	uint8_t nClassBase;
	uint8_t nClassSub;
	uint8_t nCacheLineSize;
	uint8_t nHeaderType;
	union {
		struct {
			uint32_t nBase0;
			uint32_t nBase1;
			uint32_t nBase2;
			uint32_t nBase3;
			uint32_t nBase4;
			uint32_t nBase5;
			uint8_t nInterruptLine;
			uint8_t nInterruptPin;
			uint8_t nMinDMATime;
			uint8_t nMaxDMALatency;
		} h0;
	} u;
	int nHandle;
} PCI_Info_s;

/* The __index'th device, from 0; fails past the last. */
#ifndef __KERNEL__
status_t get_pci_info(PCI_Info_s *__info, int __index);
#endif

#ifdef __cplusplus
}
#endif

#endif
