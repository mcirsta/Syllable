#ifndef _SYLLABLE_HV_VIDEO_H
#define _SYLLABLE_HV_VIDEO_H

/* /dev/graphics/hv_video: the screen of a Hyper-V machine, for the
 * application server's driver of the same name. While a program has it open
 * Hyper-V shows the mode that it sets; when it is closed, the one that the
 * boot loader set, for the console. One program at a time can have it open
 * (EBUSY).
 *
 * To draw, the program, which must be the super user, maps hi_nAddress with
 * create_area() and remap_area() (<syllable/areas.h>), sets a mode, and says
 * which part of the screen it has changed. A pixel has 32 bits, blue in the
 * lowest 8, then green and red; the first one is at hi_nAddress. The kernel's
 * driver includes this file too. */

#include <stdint.h>

#define HV_VIDEO_MAX_MODES	64

struct hv_video_mode {
	uint16_t hm_nWidth;
	uint16_t hm_nHeight;
};

struct hv_video_info {
	uint32_t hi_nAddress;		/* physical */
	uint32_t hi_nSize;		/* bytes */
	uint32_t hi_nModes;		/* in hi_asModes; 1 at least */
	uint32_t hi_nDefault;		/* the one that the host proposes */
	struct hv_video_mode hi_asModes[HV_VIDEO_MAX_MODES];
};

/* From hr_nLeft to the pixel before hr_nRight, and so from top to bottom */
struct hv_video_rect {
	int32_t hr_nLeft;
	int32_t hr_nTop;
	int32_t hr_nRight;
	int32_t hr_nBottom;
};

/* Syllable's numbers of ioctls: the direction, the size, the kernel's
 * module 2 */
#define HV_VIDEO_IOCTL(nDir, nCmd, type) \
	( ( nDir ) | ( ( uint32_t )sizeof( type ) << 16 ) | ( 0x02u << 10 ) | ( nCmd ) )

/* Fills a struct hv_video_info */
#define HV_VIDEO_GET_INFO	HV_VIDEO_IOCTL( 0x40000000u, 0x120, struct hv_video_info )
/* Shows one of the modes; a line has 4 * hm_nWidth bytes */
#define HV_VIDEO_SET_MODE	HV_VIDEO_IOCTL( 0x80000000u, 0x121, struct hv_video_mode )
/* The program has drawn there */
#define HV_VIDEO_CHANGED	HV_VIDEO_IOCTL( 0x80000000u, 0x122, struct hv_video_rect )

#endif
