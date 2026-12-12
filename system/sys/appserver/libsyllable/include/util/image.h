/*  libsyllable.so - the highlevel API library for Syllable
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

#ifndef __F_UTIL_IMAGE_H__
#define __F_UTIL_IMAGE_H__

/* GCC gives each executable and each library one of its own. */
extern "C" void *__dso_handle __attribute__(( visibility( "hidden" ) ));

namespace os
{
#if 0 // Fool Emacs auto-indent
}
#endif

/** The executable or library the caller is in.
 * \ingroup util
 * \par Description:
 *	Any address inside an image names it: this one is the image's own
 *	__dso_handle. It is static, so that each image has its own copy.
 *	Pass it to os::Resources or open_image_file() to reach the image's
 *	resources. It took the place of Syllable's get_image_id().
 *****************************************************************************/
static inline const void *this_image()
{
	return ( &__dso_handle );
}

/** Opens the file of an image for reading.
 * \ingroup util
 * \par Description:
 *	pImage is any address inside the image, such as this_image() gives;
 *	NULL is the program. The file is found with dladdr(). Returns the
 *	file descriptor, or -1 with errno set.
 *****************************************************************************/
int open_image_file( const void *pImage );

}

#endif // __F_UTIL_IMAGE_H__
