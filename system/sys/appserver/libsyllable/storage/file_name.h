/* libsyllable's own: the names that the user types for files */
#ifndef __F_STORAGE_FILE_NAME_H__
#define __F_STORAGE_FILE_NAME_H__

#include <errno.h>

#include <util/string.h>

/* Whether it can be the name of a file in a directory. Sets errno if not. */
static inline bool is_file_name( const os::String & cName )
{
	if( cName == "" || cName == "." || cName == ".." || cName.find( "/" ) != os::String::npos )
	{
		errno = EINVAL;
		return ( false );
	}
	return ( true );
}

#endif
