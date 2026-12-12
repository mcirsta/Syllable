/*  libatheos.so - the highlevel API library for AtheOS
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#ifndef	GRAPHICS_GFXTYPES_H
#define	GRAPHICS_GFXTYPES_H

#include <syllable/types.h>

namespace os
{
#if 0
}
#endif // Fool Emacs auto-indent

/** Colour datatype
 * \ingroup gui
 * \par Description:
 *	Datatype for colour information, used by many parts of the OS.
 *
 * \sa
 * \author	Kurt Skauen (kurt@atheos.cx), Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/

struct Color32_s
{
    Color32_s() {}
    Color32_s( int r, int g, int b, int a=255 ) {
	red = r; green = g; blue=b; alpha=a;
    }
    Color32_s( uint32_t c ) {
    	red = (uint8_t)(c >> 16);
       	green = (uint8_t)(c >> 8);
       	blue = (uint8_t)(c);
       	alpha = (uint8_t)(c >> 24);
    }
    operator uint32_t() const {
    	return ( ( alpha << 24 ) | ( red << 16 ) | ( green << 8 ) | blue );
    }
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t alpha;
};

typedef Color32_s Color32;

} // end of namespace

#endif	/*	_GFX_TYPES_H	*/

