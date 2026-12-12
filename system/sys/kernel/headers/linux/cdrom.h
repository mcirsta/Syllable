/*
 * Our own kernel headers: what programs written for Linux include as
 * <linux/...>. A header is here only when the kernel has what it names,
 * and holds only that. The set grows with the kernel.
 *
 * CD-ROM drives. Of Linux's calls for them, the drivers answer one: open
 * the tray. Playing audio, the table of contents and raw packets are still
 * Syllable's own calls, in <atheos/cdrom.h>.
 */
#ifndef _LINUX_CDROM_H
#define _LINUX_CDROM_H

#define CDROMEJECT	0x5309	/* open the tray */

#endif
