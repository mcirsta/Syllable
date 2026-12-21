#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <vector>
#include <gui/admindialog.h>
#include <gui/button.h>
#include <gui/checkbox.h>
#include <gui/frameview.h>
#include <gui/requesters.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <gui/treeview.h>
#include <storage/nodemonitor.h>
#include <util/admin.h>
#include <util/invoker.h>
#include <util/messenger.h>

#include <interfaces.h>

#include "page.h"
#include "resources/Settings.h"

/* The name of the computer, the name servers and the network cards, as 0.6.7's
   Network had them. Changes are kept until Apply, which puts them in force
   through the admin service. The list also shows which address each card has:
   the DHCP client writes a file in STATES when that changes, whose directory is
   watched. */

#define HOST_NAME		"/etc/hostname"
#define DEFAULT_NAME	"syllable"
#define DEFAULT_CARD	"eth0"
/* a link to the other while the name servers are those of the network */
#define NAME_SERVERS	"/etc/resolv.conf"
#define DHCP_SERVERS	"/run/resolv.conf"
#define STATES			"/run/network"

struct Names
{
	os::String zHost;
	bool bAutomatic = true;	/* the rest is as the network says */
	os::String zDomain;
	os::String azServers[2];

	bool operator==( const Names& sOther ) const
	{
		return( zHost == sOther.zHost && bAutomatic == sOther.bAutomatic &&
				( bAutomatic || ( zDomain == sOther.zDomain && azServers[0] == sOther.azServers[0] &&
								  azServers[1] == sOther.azServers[1] ) ) );
	}
};

static bool IsSame( const card_settings& sCard, const card_settings& sOther )
{
	return( memcmp( &sCard, &sOther, sizeof( sCard ) ) == 0 );
}

static os::String GetWord( const char* pzPath )
{
	char zWord[256] = "";
	FILE* psFile = fopen( pzPath, "re" );

	if( psFile != NULL )
	{
		if( fscanf( psFile, "%255s", zWord ) != 1 )
			zWord[0] = '\0';
		fclose( psFile );
	}
	return( zWord );
}

static void ReadServers( const char* pzPath, Names* psNames )
{
	char zLine[512];
	char zKey[16];
	char zValue[256];
	int nServers = 0;
	FILE* psFile = fopen( pzPath, "re" );

	psNames->zDomain = psNames->azServers[0] = psNames->azServers[1] = "";
	while( psFile != NULL && fgets( zLine, sizeof( zLine ), psFile ) != NULL )
	{
		if( sscanf( zLine, "%15s %255s", zKey, zValue ) != 2 )
			continue;
		if( strcmp( zKey, "nameserver" ) == 0 && nServers < 2 )
			psNames->azServers[nServers++] = zValue;
		else if( strcmp( zKey, "search" ) == 0 || strcmp( zKey, "domain" ) == 0 )
			psNames->zDomain = zValue;
	}
	if( psFile != NULL )
		fclose( psFile );
}

/* An address as text, and nothing for none */
static os::String GetText( const in_addr& sAddress )
{
	char zText[INET_ADDRSTRLEN];

	return( sAddress.s_addr == 0 ? os::String() : os::String( inet_ntop( AF_INET, &sAddress, zText, sizeof( zText ) ) ) );
}

static os::String GetText( os::TextView* pcField )
{
	return( pcField->GetBuffer()[0] );
}

static void SetText( os::TextView* pcField, const os::String& zText )
{
	if( GetText( pcField ) != zText )
		pcField->Set( zText.c_str() );
}

static bool IsAddress( const os::String& zText )
{
	in_addr sAddress;

	return( inet_pton( AF_INET, zText.c_str(), &sAddress ) == 1 && sAddress.s_addr != 0 );
}

/* A row with a label and a field. The labels in pcParent are as wide as that
   of the field pzFirst. */
static os::TextView* AddField( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, const char* pzFirst )
{
	os::HLayoutNode* pcRow = new os::HLayoutNode( os::String( pzName ) + "_row", 0.0f );
	os::TextView* pcField = new os::TextView( os::Rect(), pzName, "" );
	const os::String zLabelName = os::String( pzName ) + "_label";

	pcField->SetMinPreferredSize( 16, 1 );
	pcRow->AddChild( new os::StringView( os::Rect(), zLabelName, zLabel ), 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRow->AddChild( pcField );
	pcParent->AddChild( pcRow );
	pcParent->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	if( strcmp( pzName, pzFirst ) != 0 )
		pcParent->SameWidth( ( os::String( pzFirst ) + "_label" ).c_str(), zLabelName.c_str(), NULL );
	return( pcField );
}

/* The window for the settings of one card. Ok sends them to the target, as
   "card" of the message; the page keeps them until Apply. */
class CardWindow : public os::Window
{
public:
	CardWindow( const card_settings& sCard, const os::Messenger& cTarget, int nChanged, int nClosed );
	~CardWindow();

	void HandleMessage( os::Message* pcMessage );

private:
	enum { M_OK = 1, M_CANCEL, M_SWITCH };

	void SetFields();
	void Change();

	card_settings m_sCard;
	os::Messenger m_cTarget;
	int m_nChanged;
	int m_nClosed;

	os::LayoutView* m_pcView;
	os::CheckBox* m_pcUsed;
	os::CheckBox* m_pcDhcp;
	os::TextView* m_pcAddress;
	os::TextView* m_pcMask;
	os::TextView* m_pcGateway;
	os::StringView* m_pcError;
};

CardWindow::CardWindow( const card_settings& sCard, const os::Messenger& cTarget, int nChanged, int nClosed )
	: os::Window( os::Rect( 0, 0, 1, 1 ), "card_wnd", MSG_NETWORK_MODIFY_TITLE + " - " + sCard.c_zName,
				  os::WND_NOT_RESIZABLE | os::WND_NO_DEPTH_BUT | os::WND_NO_ZOOM_BUT ),
	  m_sCard( sCard ), m_cTarget( cTarget )
{
	m_nChanged = nChanged;
	m_nClosed = nClosed;

	m_pcView = new os::LayoutView( GetBounds(), "card", NULL, os::CF_FOLLOW_ALL );
	os::VLayoutNode* pcRoot = new os::VLayoutNode( "card_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 10 ) );
	m_pcUsed = new os::CheckBox( os::Rect(), "used", MSG_NETWORK_ENABLED, new os::Message( M_SWITCH ) );
	m_pcUsed->SetValue( sCard.c_bUsed != 0, false );
	pcRoot->AddChild( m_pcUsed, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );

	os::VLayoutNode* pcSettings = new os::VLayoutNode( "settings" );
	pcSettings->SetBorders( os::Rect( 5, 5, 5, 0 ) );
	m_pcDhcp = new os::CheckBox( os::Rect(), "dhcp", MSG_NETWORK_USE_DHCP, new os::Message( M_SWITCH ) );
	m_pcDhcp->SetValue( sCard.c_bDhcp != 0, false );
	pcSettings->AddChild( m_pcDhcp, 0.0f );
	pcSettings->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	m_pcAddress = AddField( pcSettings, "address", MSG_NETWORK_ADDRESS_LABEL, "address" );
	m_pcMask = AddField( pcSettings, "mask", MSG_NETWORK_MASK_LABEL, "address" );
	m_pcGateway = AddField( pcSettings, "gateway", MSG_NETWORK_GATEWAY_LABEL, "address" );
	m_pcAddress->Set( GetText( sCard.c_sAddress ).c_str() );
	m_pcMask->Set( GetText( sCard.c_sMask ).c_str() );
	m_pcGateway->Set( GetText( sCard.c_sGateway ).c_str() );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "settings_frame", MSG_NETWORK_SETTINGS );
	pcFrame->SetRoot( pcSettings );
	pcRoot->AddChild( pcFrame, 0.0f );
	m_pcError = new os::StringView( os::Rect(), "error", "" );
	pcRoot->AddChild( m_pcError, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 8.0f, 8.0f ) );

	os::HLayoutNode* pcButtons = new os::HLayoutNode( "card_buttons", 0.0f );
	os::Button* pcCancel = new os::Button( os::Rect(), "cancel", MSG_FILETYPES_CANCEL, new os::Message( M_CANCEL ) );
	os::Button* pcOk = new os::Button( os::Rect(), "ok", MSG_FILETYPES_OK, new os::Message( M_OK ) );
	pcButtons->AddChild( new os::HLayoutSpacer( "" ) );
	pcButtons->AddChild( pcCancel, 0.0f );
	pcButtons->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcButtons->AddChild( pcOk, 0.0f );
	pcButtons->SameWidth( "cancel", "ok", NULL );
	pcRoot->AddChild( pcButtons );
	for( os::View* pcControl : std::initializer_list<os::View*>{ m_pcUsed, m_pcDhcp, m_pcAddress, m_pcMask, m_pcGateway, pcOk, pcCancel } )
		pcControl->SetTabOrder( os::NEXT_TAB_ORDER );
	m_pcView->SetRoot( pcRoot );
	AddChild( m_pcView );
	ResizeTo( m_pcView->GetPreferredSize( false ) );
	SetDefaultButton( pcOk );
	SetFocusChild( m_pcUsed );
	SetFields();
}

CardWindow::~CardWindow()
{
	m_cTarget.SendMessage( m_nClosed );
}

void CardWindow::SetFields()
{
	const bool bUsed = m_pcUsed->GetValue().AsBool();
	const bool bFixed = bUsed && !m_pcDhcp->GetValue().AsBool();

	m_pcDhcp->SetEnable( bUsed );
	for( os::TextView* pcField : { m_pcAddress, m_pcMask, m_pcGateway } )
		pcField->SetEnable( bFixed );
}

void CardWindow::Change()
{
	card_settings sNew = m_sCard;
	os::String zError;

	sNew.c_bUsed = m_pcUsed->GetValue().AsBool();
	if( sNew.c_bUsed )
		sNew.c_bDhcp = m_pcDhcp->GetValue().AsBool();
	if( sNew.c_bUsed && !sNew.c_bDhcp )
	{
		const os::String zGateway = GetText( m_pcGateway );
		int nWrong = 0;

		sNew.c_sGateway.s_addr = 0;
		if( inet_pton( AF_INET, GetText( m_pcAddress ).c_str(), &sNew.c_sAddress ) != 1 )
			nWrong = WRONG_ADDRESS;
		else if( inet_pton( AF_INET, GetText( m_pcMask ).c_str(), &sNew.c_sMask ) != 1 )
			nWrong = WRONG_MASK;
		else if( zGateway != "" && inet_pton( AF_INET, zGateway.c_str(), &sNew.c_sGateway ) != 1 )
			nWrong = WRONG_GATEWAY;
		else
			nWrong = check_card( &sNew );
		if( nWrong == WRONG_ADDRESS )
			zError = MSG_NETWORK_WRONG_ADDRESS;
		else if( nWrong == WRONG_MASK )
			zError = MSG_NETWORK_WRONG_MASK;
		else if( nWrong == WRONG_GATEWAY )
			zError = MSG_NETWORK_WRONG_GATEWAY;
	}
	if( zError != "" )
	{
		/* the window gets the size that the text needs */
		m_pcError->SetString( zError );
		m_pcView->InvalidateLayout();
		ResizeTo( m_pcView->GetPreferredSize( false ) );
		Flush();
		return;
	}
	os::Message cChanged( m_nChanged );
	cChanged.AddData( "card", os::T_RAW, &sNew, sizeof( sNew ) );
	m_cTarget.SendMessage( &cChanged );
	PostMessage( os::M_QUIT );
}

void CardWindow::HandleMessage( os::Message* pcMessage )
{
	switch( pcMessage->GetCode() )
	{
		case M_OK:
			Change();
			break;
		case M_CANCEL:
			PostMessage( os::M_QUIT );
			break;
		case M_SWITCH:
			SetFields();
			break;
		default:
			os::Window::HandleMessage( pcMessage );
	}
}

class NetworkPage : public Page
{
public:
	NetworkPage();

	void AttachedToWindow();
	void DetachedFromWindow();
	void AllAttached();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();
	void Shown( bool bVisible );

private:
	enum { M_SELECT, M_MODIFY, M_AUTOMATIC, M_CHANGED, M_CLOSED, M_ASKED };

	void ReadInForce();
	void ShowNames( const Names& sNames );
	Names GetNames();
	void SetFields();
	void ShowCards();
	void ShowState();
	void ShowError( const os::String& zText );
	void PutInForce();

	os::Admin m_cAdmin;
	os::NodeMonitor m_cMonitor;
	Names m_sNames;							/* in force */
	std::vector<card_settings> m_asCards;	/* in force */
	std::vector<card_settings> m_asShown;
	bool m_bOpen;							/* the window for a card is */
	bool m_bAsking;							/* the window for the password is open */

	os::TextView* m_pcHost;
	os::CheckBox* m_pcAutomatic;
	os::TextView* m_pcDomain;
	os::TextView* m_apcServers[2];
	os::TreeView* m_pcCards;
	os::Button* m_pcModify;
};

NetworkPage::NetworkPage() : Page( "network" )
{
	m_bOpen = false;
	m_bAsking = false;

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "network_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );

	os::VLayoutNode* pcNames = new os::VLayoutNode( "names" );
	pcNames->SetBorders( os::Rect( 5, 5, 5, 0 ) );
	m_pcHost = AddField( pcNames, "host", MSG_NETWORK_HOST, "host" );
	m_pcAutomatic = new os::CheckBox( os::Rect(), "automatic", MSG_NETWORK_AUTOMATIC, new os::Message( M_AUTOMATIC ) );
	pcNames->AddChild( m_pcAutomatic, 0.0f );
	pcNames->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	m_pcDomain = AddField( pcNames, "domain", MSG_NETWORK_DOMAIN, "host" );
	m_apcServers[0] = AddField( pcNames, "primary", MSG_NETWORK_PRIMARY, "host" );
	m_apcServers[1] = AddField( pcNames, "secondary", MSG_NETWORK_SECONDARY, "host" );
	os::FrameView* pcNamesFrame = new os::FrameView( os::Rect(), "names_frame", MSG_NETWORK_NAMES );
	pcNamesFrame->SetRoot( pcNames );
	pcRoot->AddChild( pcNamesFrame, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 10.0f, 10.0f ) );

	os::VLayoutNode* pcCards = new os::VLayoutNode( "cards_node" );
	pcCards->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcCards = new os::TreeView( os::Rect(), "cards", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_AUTO_SORT |
								  os::ListView::F_NO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
	m_pcCards->InsertColumn( MSG_NETWORK_CARD.c_str(), 90 );
	m_pcCards->InsertColumn( MSG_NETWORK_SETTINGS.c_str(), 120 );
	m_pcCards->InsertColumn( MSG_NETWORK_ADDRESS.c_str(), 180 );
	m_pcCards->SetSelChangeMsg( new os::Message( M_SELECT ) );
	m_pcCards->SetInvokeMsg( new os::Message( M_MODIFY ) );
	pcCards->AddChild( m_pcCards );
	pcCards->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	os::HLayoutNode* pcRow = new os::HLayoutNode( "cards_buttons", 0.0f );
	m_pcModify = new os::Button( os::Rect(), "modify", MSG_NETWORK_MODIFY, new os::Message( M_MODIFY ) );
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	pcRow->AddChild( m_pcModify, 0.0f );
	pcCards->AddChild( pcRow );
	os::FrameView* pcCardsFrame = new os::FrameView( os::Rect(), "cards_frame", MSG_NETWORK_CARDS );
	pcCardsFrame->SetRoot( pcCards );
	pcRoot->AddChild( pcCardsFrame );
	SetRoot( pcRoot );

	for( os::View* pcControl : std::initializer_list<os::View*>{ m_pcHost, m_pcAutomatic, m_pcDomain, m_apcServers[0],
																 m_apcServers[1], m_pcCards, m_pcModify } )
		pcControl->SetTabOrder();
}

void NetworkPage::AttachedToWindow()
{
	Page::AttachedToWindow();
	m_cMonitor.SetTo( STATES, NWATCH_DIR, this, GetLooper() );
}

void NetworkPage::DetachedFromWindow()
{
	m_cMonitor.Unset();
	Page::DetachedFromWindow();
}

/* A list has the window as its target once all are attached */
void NetworkPage::AllAttached()
{
	Page::AllAttached();
	m_pcAutomatic->SetTarget( this );
	m_pcCards->SetTarget( this );
	m_pcModify->SetTarget( this );
}

void NetworkPage::ReadInForce()
{
	struct ifaddrs* psFirst = NULL;
	char zLink[4];

	m_sNames.zHost = GetWord( HOST_NAME );
	m_sNames.bAutomatic = readlink( NAME_SERVERS, zLink, sizeof( zLink ) ) > 0;
	ReadServers( NAME_SERVERS, &m_sNames );

	m_asCards.clear();
	getifaddrs( &psFirst );
	for( struct ifaddrs* psCard = psFirst; psCard != NULL; psCard = psCard->ifa_next )
	{
		/* each has one entry for itself, beside those for its addresses; it
		   has no hardware address while the card is off */
		if( ( psCard->ifa_addr != NULL && psCard->ifa_addr->sa_family != AF_PACKET ) || ( psCard->ifa_flags & IFF_LOOPBACK ) )
			continue;
		card_settings sCard;
		read_card( psCard->ifa_name, &sCard );
		m_asCards.push_back( sCard );
	}
	freeifaddrs( psFirst );
}

void NetworkPage::ShowNames( const Names& sNames )
{
	SetText( m_pcHost, sNames.zHost );
	m_pcAutomatic->SetValue( sNames.bAutomatic, false );
	SetText( m_pcDomain, sNames.zDomain );
	SetText( m_apcServers[0], sNames.azServers[0] );
	SetText( m_apcServers[1], sNames.azServers[1] );
	SetFields();
}

Names NetworkPage::GetNames()
{
	Names sNames;

	sNames.zHost = GetText( m_pcHost );
	sNames.bAutomatic = m_pcAutomatic->GetValue().AsBool();
	sNames.zDomain = GetText( m_pcDomain );
	sNames.azServers[0] = GetText( m_apcServers[0] );
	sNames.azServers[1] = GetText( m_apcServers[1] );
	return( sNames );
}

void NetworkPage::SetFields()
{
	const bool bOwn = !m_pcAutomatic->GetValue().AsBool();

	for( os::TextView* pcField : { m_pcDomain, m_apcServers[0], m_apcServers[1] } )
		pcField->SetEnable( bOwn );
	m_pcModify->SetEnable( m_pcCards->GetFirstSelected() >= 0 );
}

/* Fills the list, with the same line selected */
void NetworkPage::ShowCards()
{
	int nRow = m_pcCards->GetFirstSelected();

	m_pcCards->Clear();
	for( const card_settings& sCard : m_asShown )
	{
		os::TreeViewStringNode* pcNode = new os::TreeViewStringNode();
		pcNode->AppendString( sCard.c_zName );
		pcNode->AppendString( !sCard.c_bUsed ? os::String( MSG_NETWORK_DISABLED ) :
							  sCard.c_bDhcp ? os::String( "DHCP" ) : GetText( sCard.c_sAddress ) );
		pcNode->AppendString( "" );
		m_pcCards->InsertNode( pcNode, false );
	}
	m_pcCards->RefreshLayout();
	if( nRow < 0 || nRow >= (int)m_asShown.size() )
		nRow = 0;
	if( !m_asShown.empty() )
		m_pcCards->Select( nRow );
	ShowState();
	SetFields();
}

/* Shows the address that each card has now, or how it gets on with that, and
   the name servers of the network */
void NetworkPage::ShowState()
{
	struct ifaddrs* psFirst = NULL;

	getifaddrs( &psFirst );
	for( size_t i = 0; i < m_asShown.size(); i++ )
	{
		const char* pzCard = m_asShown[i].c_zName;
		os::TreeViewStringNode* pcNode = static_cast<os::TreeViewStringNode*>( m_pcCards->GetRow( i ) );
		os::String zState;

		for( struct ifaddrs* psCard = psFirst; psCard != NULL; psCard = psCard->ifa_next )
			if( strcmp( psCard->ifa_name, pzCard ) == 0 && psCard->ifa_addr != NULL && psCard->ifa_addr->sa_family == AF_INET )
				zState = GetText( reinterpret_cast<struct sockaddr_in*>( psCard->ifa_addr )->sin_addr );
		if( zState == "" )
		{
			const os::String zWord = GetWord( ( os::String( STATES "/" ) + pzCard ).c_str() );

			if( zWord == "asking" )
				zState = MSG_NETWORK_ASKING;
			else if( zWord == "silent" )
				zState = MSG_NETWORK_SILENT;
		}
		if( pcNode->GetString( 2 ) != zState )
		{
			pcNode->SetString( 2, zState );
			m_pcCards->InvalidateRow( i, os::ListView::INV_VISUAL );
		}
	}
	freeifaddrs( psFirst );

	if( m_pcAutomatic->GetValue().AsBool() )
	{
		Names sNames;
		ReadServers( DHCP_SERVERS, &sNames );
		SetText( m_pcDomain, sNames.zDomain );
		SetText( m_apcServers[0], sNames.azServers[0] );
		SetText( m_apcServers[1], sNames.azServers[1] );
	}
	Flush();
}

void NetworkPage::Shown( bool bVisible )
{
	if( bVisible )
		ShowState();
}

void NetworkPage::Undo()
{
	ReadInForce();
	m_asShown = m_asCards;
	ShowNames( m_sNames );
	ShowCards();
}

void NetworkPage::Default()
{
	Names sNames;

	sNames.zHost = DEFAULT_NAME;
	ShowNames( sNames );
	for( card_settings& sCard : m_asShown )
	{
		sCard.c_bUsed = strcmp( sCard.c_zName, DEFAULT_CARD ) == 0;
		sCard.c_bDhcp = true;
		sCard.c_sAddress.s_addr = sCard.c_sMask.s_addr = sCard.c_sGateway.s_addr = 0;
	}
	ShowCards();
}

void NetworkPage::ShowError( const os::String& zText )
{
	os::Alert* pcAlert = new os::Alert( MSG_NETWORK, zText, os::Alert::ALERT_WARNING, 0, MSG_FILETYPES_OK.c_str(), NULL );
	pcAlert->Go( new os::Invoker() );
}

void NetworkPage::Apply()
{
	const Names sNames = GetNames();
	bool bChanged = !( sNames == m_sNames );

	for( size_t i = 0; i < m_asShown.size(); i++ )
		bChanged = bChanged || !IsSame( m_asShown[i], m_asCards[i] );
	if( !bChanged || m_bAsking )
		return;
	if( !sNames.bAutomatic )
	{
		/* one is enough */
		if( !IsAddress( sNames.azServers[0] ) && ( sNames.azServers[0] != "" || sNames.azServers[1] == "" ) )
		{
			ShowError( MSG_NETWORK_WRONG_PRIMARY );
			return;
		}
		if( sNames.azServers[1] != "" && !IsAddress( sNames.azServers[1] ) )
		{
			ShowError( MSG_NETWORK_WRONG_SECONDARY );
			return;
		}
	}
	if( !m_cAdmin.HasProof() )
	{
		os::AdminDialog* pcDialog = new os::AdminDialog( m_cAdmin, os::Messenger( this, GetLooper() ), new os::Message( M_ASKED ) );
		m_bAsking = true;
		pcDialog->Show();
		pcDialog->MakeFocus();
		return;
	}
	PutInForce();
}

/* The admin service does what differs. After a failure the page still shows
   what the user wants. */
void NetworkPage::PutInForce()
{
	const Names sNames = GetNames();
	Names sServers = sNames;
	bool bName = false;		/* what failed is a name */
	int nError = 0;

	sServers.zHost = m_sNames.zHost;
	if( sNames.zHost != m_sNames.zHost && m_cAdmin.SetHostName( sNames.zHost ) < 0 )
	{
		nError = errno;
		bName = true;
	}
	if( nError == 0 && !( sServers == m_sNames ) &&
		( sNames.bAutomatic ? m_cAdmin.SetNameServers( "", "" ) :
		  m_cAdmin.SetNameServers( sNames.azServers[0] + " " + sNames.azServers[1], sNames.zDomain ) ) < 0 )
	{
		nError = errno;
		bName = true;
	}
	for( size_t i = 0; nError == 0 && i < m_asShown.size(); i++ )
	{
		const card_settings& sCard = m_asShown[i];

		if( IsSame( sCard, m_asCards[i] ) )
			continue;
		if( ( sCard.c_bDhcp ? m_cAdmin.SetNetworkCard( sCard.c_zName, sCard.c_bUsed ) :
			  m_cAdmin.SetNetworkCard( sCard.c_zName, sCard.c_bUsed, GetText( sCard.c_sAddress ), GetText( sCard.c_sMask ),
									   GetText( sCard.c_sGateway ) ) ) < 0 )
			nError = errno;
	}
	if( nError == 0 )
	{
		Undo();
		return;
	}
	ReadInForce();
	ShowState();
	/* the service has lost the proof, when it has been started anew */
	if( nError == EACCES && !m_cAdmin.HasProof() )
		Apply();
	else if( nError == EINVAL && bName )
		ShowError( MSG_NETWORK_WRONG_NAME );
	else
		ShowError( os::String().Format( MSG_DATETIME_FAILED.c_str(), strerror( nError ) ) );
}

void NetworkPage::HandleMessage( os::Message* pcMessage )
{
	const int nRow = m_pcCards->GetFirstSelected();
	const void* pCard;
	size_t nSize;

	switch( pcMessage->GetCode() )
	{
		case os::M_NODE_MONITOR:
			ShowState();
			break;
		case M_SELECT:
			SetFields();
			break;
		case M_AUTOMATIC:
			ShowState();
			SetFields();
			break;
		case M_MODIFY:
			if( !m_bOpen && nRow >= 0 && nRow < (int)m_asShown.size() )
			{
				CardWindow* pcWindow = new CardWindow( m_asShown[nRow], os::Messenger( this, GetLooper() ), M_CHANGED, M_CLOSED );
				m_bOpen = true;
				pcWindow->CenterInWindow( GetWindow() );
				pcWindow->Show();
				pcWindow->MakeFocus();
			}
			break;
		case M_CHANGED:
			if( pcMessage->FindData( "card", os::T_RAW, &pCard, &nSize ) == 0 && nSize == sizeof( card_settings ) )
			{
				card_settings sNew;
				memcpy( &sNew, pCard, sizeof( sNew ) );
				for( card_settings& sCard : m_asShown )
					if( strcmp( sCard.c_zName, sNew.c_zName ) == 0 )
						sCard = sNew;
				ShowCards();
			}
			break;
		case M_CLOSED:
			m_bOpen = false;
			break;
		case M_ASKED:
		{
			bool bProven = false;

			m_bAsking = false;
			if( pcMessage->FindBool( "proven", &bProven ) == 0 && bProven )
				PutInForce();
			break;
		}
		default:
			Page::HandleMessage( pcMessage );
	}
}

Page* CreateNetworkPage()
{
	return( new NetworkPage() );
}
