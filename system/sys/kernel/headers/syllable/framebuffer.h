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
 * On QEMU's standard video card, which is also that of Bochs, the program can
 * give the screen another size; on every other card it has the one that the
 * boot loader gave it, which it also has again when the device is closed. To
 * draw, the program, which must be the super user, maps fm_nAddress with
 * create_area() and remap_area() (<syllable/areas.h>); the address is the
 * same for all sizes, and so are the pixels. The kernel's console driver
 * includes this file too. */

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

#define FB_MAX_SIZES	32

struct fb_size {
	uint32_t fs_nWidth;
	uint32_t fs_nHeight;
};

struct fb_sizes {
	uint32_t fs_nCount;		/* in fs_asSizes; 1 at least */
	struct fb_size fs_asSizes[FB_MAX_SIZES];	/* the boot loader's first */
};

/* Syllable's numbers of ioctls: the direction, the size, the kernel's
 * module 2 */
#define FB_IOCTL_READ(nCmd, nSize) \
	( 0x40000000u | ( ( uint32_t )( nSize ) << 16 ) | ( 0x02u << 10 ) | ( nCmd ) )
#define FB_IOCTL_WRITE(nCmd, nSize) \
	( 0x80000000u | ( ( uint32_t )( nSize ) << 16 ) | ( 0x02u << 10 ) | ( nCmd ) )

/* Fills a struct fb_mode with the mode of now */
#define FB_IOCTL_GET_MODE		FB_IOCTL_READ( 0x110, sizeof( struct fb_mode ) )
/* Fills a struct fb_sizes with the sizes that the screen can have */
#define FB_IOCTL_GET_SIZES		FB_IOCTL_READ( 0x111, sizeof( struct fb_sizes ) )
/* Gives the screen the size in a struct fb_size, one of those; the length of
 * a line is then in the mode */
#define FB_IOCTL_SET_SIZE		FB_IOCTL_WRITE( 0x112, sizeof( struct fb_size ) )
/* The name of the application server's driver, "framebuffer", into a
 * buffer of PATH_MAX: IOCTL_GET_APPSERVER_DRIVER, which every graphics
 * device answers */
#define FB_IOCTL_GET_APPSERVER_DRIVER	FB_IOCTL_READ( 0x100, 4096 )

#endif
