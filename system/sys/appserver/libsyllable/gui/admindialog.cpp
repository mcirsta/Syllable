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
 */

#include <errno.h>
#include <string.h>
#include <gui/admindialog.h>
#include <gui/button.h>
#include <gui/layoutview.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <util/application.h>
#include <util/catalog.h>
#include <util/locale.h>

#include "catalogs/libsyllable.h"

using namespace os;

enum { M_PROVE = 1, M_CANCEL };

class AdminDialog::Private
{
public:
	Private( const Admin& cAdmin, const Messenger& cTarget, Message* pcDone ) : m_cAdmin( cAdmin ), m_cTarget( cTarget )
	{
		m_pcDone = pcDone;
		m_bProven = false;
		m_pcCatalog = Application::GetInstance()->GetApplicationLocale()->GetLocalizedSystemCatalog( "libsyllable.catalog" );
		m_pcPassword = NULL;
		m_pcError = NULL;
		m_pcProve = NULL;
	}

	~Private()
	{
		m_pcDone->AddBool( "proven", m_bProven );
		m_cTarget.SendMessage( m_pcDone );
		delete m_pcDone;
		if( m_pcCatalog )
			m_pcCatalog->Release();
	}

	String GetString( int nID, const char* pzDefault )
	{
		return( m_pcCatalog ? m_pcCatalog->GetString( nID, pzDefault ) : String( pzDefault ) );
	}

	void Layout( Window* pcWindow )
	{
		bool bAdmin = Admin::IsAdministrator();
		LayoutView* pcView = new LayoutView( pcWindow->GetBounds(), "admin_dialog", NULL, CF_FOLLOW_ALL );
		VLayoutNode* pcRoot = new VLayoutNode( "root" );
		HLayoutNode* pcButtons = new HLayoutNode( "buttons" );

		pcRoot->SetBorders( Rect( 10, 10, 10, 10 ) );
		pcRoot->AddChild( new StringView( Rect(), "text", bAdmin ?
			GetString( ID_MSG_ADMIN_TEXT, "To make this change, type your password." ) :
			GetString( ID_MSG_ADMIN_NOT_ADMIN, "Only an administrator may make this change." ) ) );
		pcRoot->AddChild( new VLayoutSpacer( "", 8, 8 ) );
		if( bAdmin )
		{
			HLayoutNode* pcLine = new HLayoutNode( "password", 0.0f );

			pcLine->AddChild( new StringView( Rect(), "label", GetString( ID_MSG_ADMIN_PASSWORD, "Password:" ) ), 0.0f );
			pcLine->AddChild( new HLayoutSpacer( "", 5, 5 ) );
			pcLine->AddChild( m_pcPassword = new TextView( Rect(), "password", "" ) );
			m_pcPassword->SetPasswordMode( true );
			m_pcPassword->SetMinPreferredSize( 20, 1 );
			pcRoot->AddChild( pcLine );
			pcRoot->AddChild( m_pcError = new StringView( Rect(), "error", "" ) );
			m_pcError->SetMinPreferredSize( 30 );
			pcRoot->AddChild( new VLayoutSpacer( "", 8, 8 ) );
		}
		pcButtons->AddChild( new HLayoutSpacer( "" ) );
		if( bAdmin )
		{
			pcButtons->AddChild( new Button( Rect(), "cancel", GetString( ID_MSG_ADMIN_CANCEL, "_Cancel" ), new Message( M_CANCEL ) ), 0.0f );
			pcButtons->AddChild( new HLayoutSpacer( "", 5, 5 ) );
			pcButtons->AddChild( m_pcProve = new Button( Rect(), "ok", GetString( ID_MSG_ADMIN_OK, "_OK" ), new Message( M_PROVE ) ), 0.0f );
			pcButtons->SameWidth( "cancel", "ok", NULL );
		}
		else
		{
			pcButtons->AddChild( m_pcProve = new Button( Rect(), "close", GetString( ID_MSG_ADMIN_CLOSE, "_Close" ), new Message( M_CANCEL ) ), 0.0f );
		}
		pcRoot->AddChild( pcButtons );
		pcView->SetRoot( pcRoot );
		pcWindow->AddChild( pcView );
		pcWindow->ResizeTo( pcView->GetPreferredSize( false ) );
		if( m_pcPassword )
		{
			m_pcPassword->SetTabOrder( NEXT_TAB_ORDER );
			pcWindow->SetFocusChild( m_pcPassword );
		}
		m_pcProve->SetTabOrder( NEXT_TAB_ORDER );
		pcWindow->SetDefaultButton( m_pcProve );
	}

	/* The service answers a wrong password after a while: the window waits
	   with its button off. Returns whether the proof was accepted. An Enter
	   typed while it waits finds the field empty. */
	bool Prove( Window* pcWindow )
	{
		String cPassword = m_pcPassword->GetBuffer()[0];

		if( cPassword.empty() )
			return( false );
		m_pcProve->SetEnable( false );
		m_pcError->SetString( "" );
		pcWindow->Flush();
		int nResult = m_cAdmin.Prove( cPassword );
		int nError = errno;

		m_pcPassword->Set( "" );
		m_pcProve->SetEnable( true );
		if( nResult == 0 )
		{
			m_bProven = true;
			return( true );
		}
		if( nError == EACCES )
			m_pcError->SetString( GetString( ID_MSG_ADMIN_WRONG, "The password is wrong." ) );
		else if( nError == EPERM )
			m_pcError->SetString( GetString( ID_MSG_ADMIN_NOT_ADMIN, "Only an administrator may make this change." ) );
		else
		{
			String cText;

			cText.Format( GetString( ID_MSG_ADMIN_FAILED, "The admin service cannot be reached: %s" ).c_str(), strerror( nError ) );
			m_pcError->SetString( cText );
		}
		pcWindow->SetFocusChild( m_pcPassword );
		return( false );
	}

	Admin m_cAdmin;
	Messenger m_cTarget;
	Message* m_pcDone;
	bool m_bProven;
	Catalog* m_pcCatalog;
	TextView* m_pcPassword;
	StringView* m_pcError;
	Button* m_pcProve;
};

/** Makes the dialog, which is shown with Show().
 * \param cAdmin the connection to the service, which the dialog proves
 *	the user with.
 * \param cTarget the handler that gets pcDone.
 * \param pcDone the message that is sent when the dialog closes, with the
 *	boolean "proven": whether the user has proven who they are. The
 *	dialog takes it over.
 *****************************************************************************/
AdminDialog::AdminDialog( const Admin& cAdmin, const Messenger& cTarget, Message* pcDone )
	: Window( Rect( 0, 0, 1, 1 ), "admin_dialog", "", WND_MODAL | WND_NOT_RESIZABLE | WND_NO_DEPTH_BUT | WND_NO_ZOOM_BUT )
{
	m = new Private( cAdmin, cTarget, pcDone );
	SetTitle( m->GetString( ID_MSG_ADMIN_TITLE, "Administrator" ) );
	m->Layout( this );
	CenterInScreen();
}

AdminDialog::~AdminDialog()
{
	delete m;
}

void AdminDialog::HandleMessage( Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
	case M_PROVE:
		if( m->Prove( this ) )
		{
			PostMessage( M_QUIT );
		}
		break;
	case M_CANCEL:
		PostMessage( M_QUIT );
		break;
	default:
		Window::HandleMessage( pcMessage );
		break;
	}
}
