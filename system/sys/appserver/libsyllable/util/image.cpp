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

#include <dlfcn.h>
#include <stddef.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/auxv.h>
#include <util/image.h>

/* The program's path is the one it was started by (AT_EXECFN), which the
 * C library gives dladdr() too. */
int os::open_image_file( const void *pImage )
{
	const char *pzPath = NULL;
	Dl_info sInfo;

	if( pImage == NULL )
	{
		pzPath = ( const char * )getauxval( AT_EXECFN );
	}
	else if( dladdr( pImage, &sInfo ) != 0 )
	{
		pzPath = sInfo.dli_fname;
	}
	if( pzPath == NULL )
	{
		errno = ENOENT;
		return ( -1 );
	}
	return ( open( pzPath, O_RDONLY | O_CLOEXEC ) );
}
