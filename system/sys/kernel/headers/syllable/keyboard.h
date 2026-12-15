#ifndef _SYLLABLE_KEYBOARD_H
#define _SYLLABLE_KEYBOARD_H

/* /dev/keybd (PS/2) and /dev/input/usb_keyboard: a read gives the number
 * of each key that went down, and the number with bit 7 set when it went
 * up; a 0 says nothing. The console has them until a program opens
 * /dev/graphics/framebuffer (<syllable/framebuffer.h>), which can then
 * open them itself.
 *
 * The lights of /dev/keybd, by ioctls without an argument. The kernel's
 * PS/2 driver includes this file too, beside its own names for them. */
#define IOCTL_KBD_LEDRST		0x00	/* Reset & clear all LED's */
#define IOCTL_KBD_NUMLOC		0x01	/* Toggle NumLock LED */
#define IOCTL_KBD_CAPLOC		0x02	/* Toggle CapsLock LED */
#define IOCTL_KBD_SCRLOC		0x03	/* Toggle ScrollLock LED */

#endif
