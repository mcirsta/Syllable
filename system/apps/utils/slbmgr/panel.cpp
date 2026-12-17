
/*
 *  AtheMgr - System Manager for AtheOS
 *  Copyright (C) 2001 John Hall
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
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

#include <time.h>

#include "panel.h"

using namespace os;

ListView* Panel::CreateList( const char* pzName )
{
	return ( new ListView( Rect(), pzName, ListView::F_RENDER_BORDER | ListView::F_NO_AUTO_SORT | ListView::F_NO_SORT ) );
}

void Panel::AddRow( ListView* pcList, const String& cName, uint nColumns )
{
	ListViewStringRow* pcRow = new ListViewStringRow();

	pcRow->AppendString( cName );
	for( uint i = 1; i < nColumns; ++i )
		pcRow->AppendString( "" );
	pcList->InsertRow( pcRow );
}

void Panel::SetCell( ListView* pcList, uint nRow, uint nColumn, const String& cText )
{
	ListViewStringRow* pcRow = static_cast<ListViewStringRow*>( pcList->GetRow( nRow ) );

	if( pcRow->GetString( nColumn ) != cText )
	{
		pcRow->SetString( nColumn, cText );
		pcList->InvalidateRow( nRow, ListView::INV_VISUAL );
	}
}

bigtime_t Panel::Now()
{
	timespec sNow;

	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return ( sNow.tv_sec * 1000000LL + sNow.tv_nsec / 1000 );
}

String Panel::Size( double vBytes )
{
	const double KILOBYTE = 1024.0;
	const double MEGABYTE = 1024.0 * KILOBYTE;
	const double GIGABYTE = 1024.0 * MEGABYTE;

	if( vBytes >= GIGABYTE )
		return ( String().Format( MSG_TAB_SYSINFO_GIGABYTE.c_str(), vBytes / GIGABYTE ) );
	if( vBytes >= MEGABYTE )
		return ( String().Format( MSG_TAB_SYSINFO_MEGABYTE.c_str(), vBytes / MEGABYTE ) );
	if( vBytes >= KILOBYTE )
		return ( String().Format( MSG_TAB_SYSINFO_KILOBYTE.c_str(), vBytes / KILOBYTE ) );
	return ( String().Format( MSG_TAB_SYSINFO_BYTE.c_str(), vBytes ) );
}
