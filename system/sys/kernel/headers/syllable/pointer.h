#ifndef _SYLLABLE_POINTER_H
#define _SYLLABLE_POINTER_H

/* /dev/input/pointer: a mouse that says where the pointer is on the
 * screen, not how far it was moved, as the one of Hyper-V does. A read of
 * sizeof( struct pointer_event ) waits for the next event and gives it
 * whole; moves that nobody has read yet become one. */

#include <stdint.h>

#define POINTER_MAX	32767		/* the right and the lower edge */

struct pointer_event {
	uint16_t pe_nX;			/* 0 to POINTER_MAX */
	uint16_t pe_nY;
	int16_t pe_nWheel;		/* steps, positive away from the user */
	uint8_t pe_nButtons;		/* bit 0 left, 1 right, 2 middle */
	uint8_t pe_nReserved;
};

#endif
