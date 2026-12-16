#include "page.h"

void Page::Ask( const char* pzEvent, int nCode )
{
	os::Event cEvent;
	os::Message cMsg;

	if( cEvent.SetToRemote( pzEvent ) == 0 )
		cEvent.PostEvent( &cMsg, this, nCode );
}

void Page::Tell( const char* pzEvent, os::Message* pcMessage )
{
	os::Event cEvent;

	if( cEvent.SetToRemote( pzEvent ) == 0 )
		cEvent.PostEvent( pcMessage );
}
