#ifndef _SYLLABLE_FRAMEBUFFER_H
#define _SYLLABLE_FRAMEBUFFER_H

/* /dev/graphics/framebuffer: the screen that the boot loader left in a
 * graphics mode, for the application server's frame buffer driver. A
 * device of Syllable's own, as its other graphics devices; Linux's /dev/fb0
 * is not there. The console driver has it: while a program has it open the
 * console draws nothing and has closed the keyboards
 * (<syllable/keyboard.h>), and when it is closed the console takes them
 * back and draws its terminal again. One program at a time can have it
 * open (EBUSY).
 *
 * The mode cannot be changed. To draw, the program, which must be the super
 * user, maps fm_nAddress with create_area() and remap_area()
 * (<syllable/areas.h>). The kernel's console driver includes this file
 * too. */

#include <stdint.h>

/* Pixels of fm_nBpp bits, fm_nPitch bytes a line; a colour's part of a
 * pixel is fm_n*Size bits from bit fm_n*Pos. */
struct fb_mode {
	uint32_t fm_nAddress;		/* physical */
	uint32_t fm_nPitch;
	uint32_t fm_nWidth;
	uint32_t fm_nHeight;
	uint8_t fm_nBpp;
	uint8_t fm_nRedPos;
	uint8_t fm_nRedSize;
	uint8_t fm_nGreenPos;
	uint8_t fm_nGreenSize;
	uint8_t fm_nBluePos;
	uint8_t fm_nBlueSize;
};

/* Syllable's numbers of ioctls: read, the size, the kernel's module 2 */
#define FB_IOCTL_READ(nCmd, nSize) \
	( 0x40000000u | ( ( uint32_t )( nSize ) << 16 ) | ( 0x02u << 10 ) | ( nCmd ) )

/* Fills a struct fb_mode */
#define FB_IOCTL_GET_MODE		FB_IOCTL_READ( 0x110, sizeof( struct fb_mode ) )
/* The name of the application server's driver, "framebuffer", into a
 * buffer of PATH_MAX: IOCTL_GET_APPSERVER_DRIVER, which every graphics
 * device answers */
#define FB_IOCTL_GET_APPSERVER_DRIVER	FB_IOCTL_READ( 0x100, 4096 )

#endif
