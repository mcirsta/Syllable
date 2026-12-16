/*  Syllable FileBrowser
 *  Copyright (C) 2003 Arno Klenke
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
 
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "application.h"

/* FileBrowser [DIRECTORY]: without one the user's home */
int main( int argc, char *argv[] )
{
	const char *pzHome = getenv( "HOME" );
	os::String zPath = pzHome != NULL ? pzHome : "/";
	struct stat sStat;
	
	if( argc > 1 && stat( argv[1], &sStat ) >= 0 && S_ISDIR( sStat.st_mode ) )
	{
		zPath = argv[1];
		char* pzDirectory = argv[1][0] != '/' ? getcwd( NULL, 0 ) : NULL;
		if( pzDirectory != NULL )
			zPath = os::String( pzDirectory ) + "/" + argv[1];
		free( pzDirectory );
	}

	App* pcApp = new App( zPath );
	pcApp->Run();
	return( 0 );
}
