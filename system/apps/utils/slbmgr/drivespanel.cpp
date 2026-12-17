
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

#include <fcntl.h>
#include <limits.h>
#include <unistd.h>

#include <syllable/filesystem.h>

#include "drivespanel.h"

using namespace os;

DrivesPanel::DrivesPanel( const Rect& cFrame ) : Panel( cFrame )
{
	m_pcList = CreateList( "hd_info" );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_VOLUME.c_str(), 98 );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_TYPE.c_str(), 50 );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_SIZE.c_str(), 72 );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_USED.c_str(), 75 );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_AVAIL.c_str(), 72 );
	m_pcList->InsertColumn( MSG_TAB_DRIVES_PERFREE.c_str(), 80 );

	VLayoutNode* pcRoot = new VLayoutNode( "root" );

	pcRoot->AddChild( m_pcList );
	pcRoot->SetBorders( Rect( 5.0f, 5.0f, 5.0f, 5.0f ), "hd_info", NULL );
	SetRoot( pcRoot );
}

void DrivesPanel::Update()
{
	uint nRow = 0;

	for( int i = 0; i < get_mount_point_count(); ++i )
	{
		char zPath[PATH_MAX];
		fs_info sInfo;

		if( get_mount_point( i, zPath, sizeof( zPath ) ) < 0 )
			continue;

		int nFile = open( zPath, O_RDONLY | O_CLOEXEC );

		if( nFile < 0 )
			continue;

		int nError = get_fs_info( nFile, &sInfo );

		close( nFile );
		// Not the file systems that are no drive, such as /dev
		if( nError < 0 || ( sInfo.fi_flags & FS_IS_BLOCKBASED ) == 0 || sInfo.fi_total_blocks <= 0 )
			continue;

		double vTotal = double( sInfo.fi_total_blocks ) * sInfo.fi_block_size;
		double vFree = double( sInfo.fi_free_blocks ) * sInfo.fi_block_size;

		if( nRow == m_pcList->GetRowCount() )
			AddRow( m_pcList, "", 6 );
		SetCell( m_pcList, nRow, 0, sInfo.fi_volume_name[0] != '\0' ? sInfo.fi_volume_name : zPath );
		SetCell( m_pcList, nRow, 1, sInfo.fi_driver_name );
		SetCell( m_pcList, nRow, 2, Size( vTotal ) );
		SetCell( m_pcList, nRow, 3, Size( vTotal - vFree ) );
		SetCell( m_pcList, nRow, 4, Size( vFree ) );
		SetCell( m_pcList, nRow, 5, String().Format( "%.1f%%", vFree / vTotal * 100.0 ) );
		++nRow;
	}
	while( m_pcList->GetRowCount() > nRow )
		delete m_pcList->RemoveRow( nRow );
}
