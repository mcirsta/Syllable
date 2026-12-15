#include <pwd.h>
#include <stdio.h>
#include <gui/frameview.h>

#include "loginimageview.h"
#include "loginview.h"
#include "messages.h"
#include "resources/dlogin.h"

using namespace os;

class LoginIconData : public IconData
{
public:
	String m_zUserName;
	uid_t m_nUser;
};

LoginView::LoginView( const Rect& cRect, Window* pcWindow, AppSettings* pcSettings ) : View( cRect, "login_view" )
{
	m_pcSettings = pcSettings;
	float vWidth = GetBounds().Width();

	m_pcUsers = new IconView( Rect( 1, 2, vWidth - 2, 82 ), "user_iconview", CF_FOLLOW_ALL );
	m_pcUsers->SetMultiSelect( false );
	m_pcUsers->SetTarget( pcWindow );
	m_pcUsers->SetSelChangeMsg( new Message( M_SEL_CHANGED ) );
	/* A click on a user, or the return key, goes on to the password; the
	   arrow keys only select */
	m_pcUsers->SetSingleClick( true );
	m_pcUsers->SetInvokeMsg( new Message( M_USER_CHOSEN ) );
	AddUsers();
	m_pcUsers->SetTabOrder( NEXT_TAB_ORDER );

	FrameView* pcFrameView = new FrameView( Rect( 0, 1, vWidth - 1, 84 ), "frame_view", "", CF_FOLLOW_ALL );
	pcFrameView->AddChild( m_pcUsers );
	AddChild( pcFrameView );

	LayoutView* pcLayoutView = new LayoutView( Rect( 0, 89, vWidth, GetBounds().Height() ), "layout_view", NULL );

	Button* pcLogin = new Button( Rect(), "login_but", MSG_MAINWND_BUTTON_LOGIN, new Message( M_LOGIN ) );
	HLayoutNode* pcPassNode = new HLayoutNode( "pass_node" );
	pcPassNode->AddChild( new HLayoutSpacer( "", 2, 2 ) );
	pcPassNode->AddChild( new StringView( Rect(), "pass_string", MSG_MAINWND_PASSWORD ) );
	pcPassNode->AddChild( new HLayoutSpacer( "", 2, 2 ) );
	pcPassNode->AddChild( m_pcPassword = new TextView( Rect(), "pass_text", "" ) );
	m_pcPassword->SetPasswordMode( true );
	m_pcPassword->SetMaxPreferredSize( 28, 1 );
	m_pcPassword->SetMinPreferredSize( 28, 1 );
	m_pcPassword->SetTabOrder( NEXT_TAB_ORDER );
	pcPassNode->AddChild( new HLayoutSpacer( "", 5, 5 ) );
	pcPassNode->AddChild( pcLogin );
	pcLogin->SetTabOrder( NEXT_TAB_ORDER );
	pcPassNode->AddChild( new HLayoutSpacer( "", 2, 2 ) );

	HLayoutNode* pcKeymapNode = new HLayoutNode( "keymap_node" );
	m_pcKeymapSelector = new KeymapSelector( Messenger( pcWindow ) );
	m_pcKeymapSelector->SetTabOrder( NEXT_TAB_ORDER );
	pcKeymapNode->AddChild( m_pcKeymapSelector );

	Button* pcShutdown = new Button( Rect(), "shut_but", MSG_MAINWND_BUTTON_SHUTDOWN, new Message( M_SHUTDOWN ) );
	HLayoutNode* pcOtherNode = new HLayoutNode( "other_node" );
	pcOtherNode->AddChild( new HLayoutSpacer( "", 2, 2 ) );
	pcOtherNode->AddChild( pcShutdown );
	pcShutdown->SetTabOrder( NEXT_TAB_ORDER );
	pcOtherNode->AddChild( new HLayoutSpacer( "" ) );
	pcOtherNode->AddChild( m_pcTime = new StringView( Rect(), "", "Wed 30 Sep 2026, 00:00" ) );
	pcOtherNode->AddChild( new HLayoutSpacer( "", 2, 2 ) );

	VLayoutNode* pcRoot = new VLayoutNode( "root" );
	pcRoot->AddChild( pcPassNode );
	pcRoot->AddChild( pcKeymapNode );
	pcRoot->AddChild( pcOtherNode );
	pcRoot->SameHeight( "shut_but", "login_but", NULL );
	pcRoot->SameWidth( "shut_but", "login_but", NULL );
	pcLayoutView->SetRoot( pcRoot );
	AddChild( pcLayoutView );

	pcWindow->SetDefaultButton( pcLogin );
	SetTabOrder( NO_TAB_ORDER );
}

/* The super user and the people; the users in between are the system's own */
void LoginView::AddUsers()
{
	struct passwd* psUser;

	setpwent();
	while( ( psUser = getpwent() ) != NULL )
	{
		if( psUser->pw_uid != 0 && ( psUser->pw_uid < 1000 || psUser->pw_uid >= 65534 ) )
			continue;
		LoginIconData* pcData = new LoginIconData();
		pcData->m_zUserName = psUser->pw_name;
		pcData->m_nUser = psUser->pw_uid;
		uint nIcon = m_pcUsers->AddIcon( LoadPicture( "images/default.png" ), pcData );
		m_pcUsers->AddIconString( nIcon, psUser->pw_gecos[0] != '\0' ? psUser->pw_gecos : psUser->pw_name );
	}
	endpwent();
	m_pcUsers->Layout();
}

void LoginView::SelectFirstUser()
{
	String zLast = m_pcSettings->GetActiveUser();
	int nSelected = -1;

	for( uint i = 0; i < m_pcUsers->GetIconCount(); i++ )
	{
		LoginIconData* pcData = static_cast<LoginIconData*>( m_pcUsers->GetIconData( i ) );
		if( pcData->m_zUserName == zLast )
		{
			nSelected = i;
			break;
		}
		if( nSelected < 0 && pcData->m_nUser != 0 )
			nSelected = i;
	}
	if( nSelected < 0 )
	{
		m_pcUsers->MakeFocus( true );
		return;
	}
	m_pcUsers->SetIconSelected( nSelected, true );
	m_pcUsers->ScrollToIcon( nSelected );
	UserSelected();
	FocusPassword();
}

int LoginView::GetSelected()
{
	for( uint i = 0; i < m_pcUsers->GetIconCount(); i++ )
	{
		if( m_pcUsers->GetIconSelected( i ) )
			return( i );
	}
	return( -1 );
}

void LoginView::UserSelected()
{
	int nIcon = GetSelected();

	if( nIcon < 0 )
		return;
	String zKeymap = m_pcSettings->FindKeymapForUser( static_cast<LoginIconData*>( m_pcUsers->GetIconData( nIcon ) )->m_zUserName );
	if( zKeymap != "" )
		m_pcKeymapSelector->SelectKeymap( zKeymap );
}

bool LoginView::GetUserNameAndPass( String* pzName, String* pzPassword )
{
	int nIcon = GetSelected();

	if( nIcon < 0 )
		return( false );
	*pzName = static_cast<LoginIconData*>( m_pcUsers->GetIconData( nIcon ) )->m_zUserName;
	*pzPassword = m_pcPassword->GetBuffer()[0];
	return( true );
}

void LoginView::SetTime( time_t nTime )
{
	char zTime[64];

	strftime( zTime, sizeof( zTime ), "%a %d %b %Y, %H:%M", localtime( &nTime ) );
	m_pcTime->SetString( zTime );
}

void LoginView::ClearPassword()
{
	m_pcPassword->Clear();
}

void LoginView::FocusPassword()
{
	m_pcPassword->MakeFocus( true );
}
