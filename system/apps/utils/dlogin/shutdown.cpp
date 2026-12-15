#include <appserver/protocol.h>
#include <gui/button.h>
#include <gui/layoutview.h>
#include <gui/stringview.h>
#include <util/application.h>
#include <util/messenger.h>

#include "messages.h"
#include "shutdown.h"
#include "resources/dlogin.h"

using namespace os;

ShutdownWindow::ShutdownWindow() : Window( Rect( 0, 0, 300, 90 ), "shut_window", MSG_SHUTDOWNWND_TITLE,
										WND_NO_DEPTH_BUT | WND_NO_ZOOM_BUT | WND_NOT_RESIZABLE )
{
	LayoutView* pcLayoutView = new LayoutView( GetBounds(), "layout", NULL );
	VLayoutNode* pcRoot = new VLayoutNode( "root" );
	pcRoot->SetBorders( Rect( 20, 5, 5, 5 ) );

	Button* pcCancel = new Button( Rect(), "cancel_but", MSG_SHUTDOWNWND_BUTTON_CANCEL, new Message( M_CANCEL ) );
	Button* pcOk = new Button( Rect(), "ok_but", MSG_SHUTDOWNWND_BUTTON_OK, new Message( M_SHUTDOWN ) );
	HLayoutNode* pcButtonNode = new HLayoutNode( "but_node" );
	pcButtonNode->SetVAlignment( ALIGN_CENTER );
	pcButtonNode->SetHAlignment( ALIGN_CENTER );
	pcButtonNode->AddChild( pcCancel );
	pcButtonNode->AddChild( new HLayoutSpacer( "", 10, 10 ) );
	pcButtonNode->AddChild( pcOk );
	pcButtonNode->SameWidth( "cancel_but", "ok_but", NULL );
	pcButtonNode->SameHeight( "cancel_but", "ok_but", NULL );

	m_pcAction = new DropdownMenu( Rect(), "" );
	m_pcAction->SetMinPreferredSize( 20 );
	m_pcAction->SetMaxPreferredSize( 20 );
	m_pcAction->AppendItem( MSG_SHUTDOWNWND_DROPDOWN_SHUTDOWN );
	m_pcAction->AppendItem( MSG_SHUTDOWNWND_DROPDOWN_REBOOT );
	m_pcAction->SetSelection( 0, false );
	m_pcAction->SetReadOnly( true );

	pcRoot->AddChild( new StringView( Rect(), "shut_string", MSG_SHUTDOWNWND_TEXT ) );
	pcRoot->AddChild( m_pcAction );
	pcRoot->AddChild( new VLayoutSpacer( "", 5, 5 ) );
	pcRoot->AddChild( pcButtonNode );
	pcLayoutView->SetRoot( pcRoot );
	AddChild( pcLayoutView );

	m_pcAction->SetTabOrder( NEXT_TAB_ORDER );
	pcCancel->SetTabOrder( NEXT_TAB_ORDER );
	pcOk->SetTabOrder( NEXT_TAB_ORDER );
	SetDefaultButton( pcOk );
	m_pcAction->MakeFocus( true );
}

void ShutdownWindow::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_SHUTDOWN:
		{
			/* The application server does it, as for the dock: 1 turns the
			   system off, 2 starts it again */
			Message cMessage( DR_CLOSE_WINDOWS );
			cMessage.AddInt32( "action", m_pcAction->GetSelection() + 1 );
			Messenger( Application::GetInstance()->GetServerPort() ).SendMessage( &cMessage );
			break;
		}
		case M_CANCEL:
			PostMessage( M_QUIT, this );
			break;
		default:
			Window::HandleMessage( pcMessage );
	}
}
