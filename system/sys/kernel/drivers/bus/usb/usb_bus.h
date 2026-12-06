/*
 *  The Syllable kernel
 *  USB busmanager
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#ifndef __USB_BUS_H_
#define __USB_BUS_H_

#include <kernel/usb.h>

/* Functions that the files of the busmanager call in each other. */

/* usb.c */
int usb_set_address( USB_device_s* psDevice );
int usb_get_descriptor( USB_device_s* psDevice, uint8 nType, uint8 nIndex, uint8* pBuffer,
							int nSize );
int usb_set_interface( USB_device_s* psDevice, int nIFNum, int nAlternate );
int usb_set_configuration( USB_device_s* psDevice, int nConfig );

/* usb_hub.c */
int usb_reset_device( USB_device_s* dev );

/* libusb.c */
void libusb_add( USB_device_s* psDevice );
void libusb_remove( USB_device_s* psDevice );

#endif
