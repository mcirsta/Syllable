#include <algorithm>
#include <gui/stringview.h>
#include <util/application.h>
#include <util/keymap.h>
#include <util/message.h>

#include "keymap.h"

KeymapSelector::KeymapSelector( const os::Messenger& cTarget ) : os::LayoutView( os::Rect(), "", NULL ), m_cTarget( cTarget )
{
	os::HLayoutNode* pcRoot = new os::HLayoutNode( "keymap_root" );
	pcRoot->AddChild( new os::StringView( os::Rect(), "keymap_string", "Keymap:" ) );
	pcRoot->AddChild( new os::HLayoutSpacer( "", 5, 5 ) );
	pcRoot->AddChild( m_pcMenu = new os::DropdownMenu( os::Rect(), "" ) );

	os::String zPath;
	os::Application::GetInstance()->GetKeyboardConfig( &zPath, NULL, NULL );
	std::vector<os::String> cNames = os::Keymap().GetKeymapNames();
	std::sort( cNames.begin(), cNames.end() );
	for( uint i = 0; i < cNames.size(); i++ )
	{
		m_pcMenu->AppendItem( cNames[i] );
		if( zPath == os::Keymap::GetKeymapDirectory() + cNames[i] )
			m_pcMenu->SetSelection( i, false );
	}
	m_pcMenu->SetMinPreferredSize( 8 );
	m_pcMenu->SetMaxPreferredSize( 8 );
	m_pcMenu->SetReadOnly( true );
	SetRoot( pcRoot );
	os::View::SetTabOrder( os::NO_TAB_ORDER );
}

/* No larger than it has to be, which puts it in the middle */
os::Point KeymapSelector::GetPreferredSize( bool bLargest ) const
{
	return os::LayoutView::GetPreferredSize( false );
}

void KeymapSelector::AttachedToWindow()
{
	os::LayoutView::AttachedToWindow();
	m_pcMenu->SetTarget( m_cTarget );
	m_pcMenu->SetSelectionMessage( new os::Message( M_SELECT ) );
}

void KeymapSelector::SetTabOrder( int nOrder )
{
	m_pcMenu->SetTabOrder( nOrder );
}

void KeymapSelector::SelectKeymap( const os::String& zKeymap )
{
	for( int i = 0; i < m_pcMenu->GetItemCount(); i++ )
	{
		if( m_pcMenu->GetItem( i ) == zKeymap )
		{
			m_pcMenu->SetSelection( i, true );
			break;
		}
	}
}
