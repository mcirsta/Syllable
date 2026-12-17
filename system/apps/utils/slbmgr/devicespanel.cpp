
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

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <util/message.h>

#include "devicespanel.h"

using namespace os;

enum
{
	ID_REFRESH = 1
};

DevicesPanel::DevicesPanel( const Rect& cFrame ) : Panel( cFrame )
{
	m_pcRefresh = new Button( Rect(), "refresh_but", MSG_TAB_DEVICES_BUTTON_REFRESH, new Message( ID_REFRESH ), CF_FOLLOW_NONE );
	m_pcList = new TreeView( Rect(), "devices_list", ListView::F_RENDER_BORDER | ListView::F_NO_AUTO_SORT | ListView::F_NO_SORT );
	m_pcList->InsertColumn( MSG_TAB_DEVICES_DEVICE.c_str(), 300 );
	m_pcList->SetTabOrder();
	m_pcRefresh->SetTabOrder();

	VLayoutNode* pcRoot = new VLayoutNode( "root" );

	pcRoot->AddChild( m_pcList, 1.0f );
	pcRoot->AddChild( m_pcRefresh, 0.0f );
	pcRoot->SetBorders( Rect( 10.0f, 10.0f, 10.0f, 10.0f ), "devices_list", NULL );
	pcRoot->SetBorders( Rect( 10.0f, 5.0f, 10.0f, 5.0f ), "refresh_but", NULL );
	SetRoot( pcRoot );
}

void DevicesPanel::AllAttached()
{
	m_pcRefresh->SetTarget( this );
}

void DevicesPanel::HandleMessage( Message* pcMessage )
{
	if( pcMessage->GetCode() == ID_REFRESH )
		_Refresh();
	else
		Panel::HandleMessage( pcMessage );
}

// The devices seldom change: they are read when the page first comes up, and for the button
void DevicesPanel::Update()
{
	if( m_pcList->GetRowCount() == 0 )
		_Refresh();
}

void DevicesPanel::_AddNode( const String& cName, uint nIndent )
{
	TreeViewStringNode* pcNode = new TreeViewStringNode();

	pcNode->AppendString( cName );
	pcNode->SetIndent( nIndent );
	m_pcList->InsertNode( pcNode );
}

void DevicesPanel::_Refresh()
{
	// The kernel's names of the groups; what is in none of them comes first
	const struct
	{
		const char* pzType;
		String cName;
	} asGroups[] = {
		{ "", MSG_TAB_DEVICES_TREE_UNSUPPORTED },
		{ "system", MSG_TAB_DEVICES_TREE_SYSTEMDEVICES },
		{ "controller", MSG_TAB_DEVICES_TREE_CONTROLLERS },
		{ "video", MSG_TAB_DEVICES_TREE_VIDEODEVICES },
		{ "audio", MSG_TAB_DEVICES_TREE_AUDIODEVICES },
		{ "net", MSG_TAB_DEVICES_TREE_NETWORDDEVICES },
		{ "port", MSG_TAB_DEVICES_TREE_PORTS },
		{ "input", MSG_TAB_DEVICES_TREE_INPUTDEVICES },
		{ "drive", MSG_TAB_DEVICES_TREE_DRIVES },
		{ "processor", MSG_TAB_DEVICES_TREE_PROCESSORS },
	};
	const uint nGroupCount = sizeof( asGroups ) / sizeof( asGroups[0] );
	std::vector<String> acDevices[nGroupCount];
	char zLine[1024];
	char zHost[256] = "";
	FILE* pFile = fopen( "/dev/devices", "re" );

	// A line has the type, the bus and the name
	while( pFile != NULL && fgets( zLine, sizeof( zLine ), pFile ) != NULL )
	{
		char* pzName = strrchr( zLine, '\t' );

		if( pzName == NULL )
			continue;
		pzName[strcspn( pzName, "\n" )] = '\0';
		zLine[strcspn( zLine, "\t" )] = '\0';

		uint nGroup = nGroupCount;

		while( --nGroup > 0 && strcmp( asGroups[nGroup].pzType, zLine ) != 0 )
			;
		acDevices[nGroup].push_back( pzName + 1 );
	}
	if( pFile != NULL )
		fclose( pFile );

	gethostname( zHost, sizeof( zHost ) - 1 );
	m_pcList->Clear();
	_AddNode( MSG_TAB_DEVICES_TREE_COMPUTER + " - " + zHost, 1 );
	for( uint i = 0; i < nGroupCount; ++i )
	{
		if( !acDevices[i].empty() )
			_AddNode( asGroups[i].cName, 2 );
		for( const String& cName : acDevices[i] )
			_AddNode( cName, 3 );
	}
}
