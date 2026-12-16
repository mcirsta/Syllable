#include <algorithm>
#include <vector>
#include <stdlib.h>
#include <gui/button.h>
#include <gui/image.h>
#include <gui/stringview.h>
#include <gui/treeview.h>
#include <storage/path.h>
#include <util/resources.h>
#include <util/settings.h>

#include "page.h"
#include "resources/Settings.h"

/* The languages that the system has texts in, by their names. English is in the
   programs themselves. The flags are resources. */
static const struct
{
	const char* pzCode;
	const char* pzName;
} g_asLanguages[] = {
	{ "da", "Dansk" },
	{ "de", "Deutsch" },
	{ "en", "English" },
	{ "es", "Español" },
	{ "fr", "Français" },
	{ "hu", "Magyar" },
	{ "nl", "Nederlands" },
	{ "pl", "Polski" },
	{ "pt-br", "Português/Brasil" },
	{ "sv", "Svenska" },
};
static const int NUM_LANGUAGES = sizeof( g_asLanguages ) / sizeof( g_asLanguages[0] );

/* The languages that the user wants, the first one before the others. A program
   has the first one that it has texts in. */
class LanguagePage : public Page
{
public:
	LanguagePage();

	void AttachedToWindow();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_ACTIVATE, M_DEACTIVATE };

	void ShowLanguages();

	/* The rows of the lists, as numbers in g_asLanguages */
	std::vector<int> m_anAvailable;
	std::vector<int> m_anActive;
	os::TreeView* m_pcAvailable;
	os::TreeView* m_pcActive;
	os::Button* m_pcActivate;
	os::Button* m_pcDeactivate;
};

/* The file that os::Locale reads */
static void SetFile( os::Settings* pcSettings )
{
	os::Path cPath( os::String( getenv( "HOME" ) ) + "/Settings/System" );

	pcSettings->SetPath( &cPath );
	pcSettings->SetFile( "Locale" );
}

LanguagePage::LanguagePage() : Page( "language" )
{
	/* A list with its label above it and its button below it */
	auto MakeList = []( const char* pzName, const os::String& zLabel, os::TreeView** ppcList, const char* pzButton, const os::String& zButton,
						os::Button** ppcButton, int nCode ) {
		os::VLayoutNode* pcNode = new os::VLayoutNode( os::String( pzName ) + "_node" );
		pcNode->AddChild( new os::StringView( os::Rect(), os::String( pzName ) + "_label", zLabel ), 0.0f );
		pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
		*ppcList = new os::TreeView( os::Rect(), pzName, os::ListView::F_RENDER_BORDER | os::ListView::F_NO_HEADER |
									os::ListView::F_NO_AUTO_SORT, 0, os::WID_FULL_UPDATE_ON_RESIZE );
		( *ppcList )->InsertColumn( "", 1 );
		( *ppcList )->SetTabOrder();
		pcNode->AddChild( *ppcList );
		pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
		*ppcButton = new os::Button( os::Rect(), pzButton, zButton, new os::Message( nCode ) );
		( *ppcButton )->SetTabOrder();
		os::HLayoutNode* pcRow = new os::HLayoutNode( os::String( pzButton ) + "_node", 0.0f );
		pcRow->AddChild( new os::HLayoutSpacer( "" ) );
		pcRow->AddChild( *ppcButton, 0.0f );
		pcRow->AddChild( new os::HLayoutSpacer( "" ) );
		pcNode->AddChild( pcRow );
		return( pcNode );
	};

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "language_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::HLayoutNode* pcLists = new os::HLayoutNode( "lists" );
	os::LayoutNode* pcAvailable = MakeList( "available", MSG_LANGUAGE_AVAILABLE, &m_pcAvailable, "activate", MSG_LANGUAGE_ACTIVATE,
											&m_pcActivate, M_ACTIVATE );
	os::LayoutNode* pcActive = MakeList( "active", MSG_LANGUAGE_ACTIVE, &m_pcActive, "deactivate", MSG_LANGUAGE_DEACTIVATE,
											&m_pcDeactivate, M_DEACTIVATE );
	/* The same width, whatever the language of the buttons is */
	const float vWidth = std::max( pcAvailable->GetPreferredSize( false ).x, pcActive->GetPreferredSize( false ).x );
	pcAvailable->ExtendMinSize( os::Point( vWidth, 0.0f ) );
	pcActive->ExtendMinSize( os::Point( vWidth, 0.0f ) );
	pcLists->AddChild( pcAvailable );
	pcLists->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
	pcLists->AddChild( pcActive );
	pcRoot->AddChild( pcLists );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcRoot->AddChild( new os::StringView( os::Rect(), "note", MSG_LANGUAGE_NOTE ), 0.0f );
	SetRoot( pcRoot );
}

void LanguagePage::AttachedToWindow()
{
	Page::AttachedToWindow();
	m_pcActivate->SetTarget( this );
	m_pcDeactivate->SetTarget( this );
}

/* Shows m_anActive, and the others in the other list */
void LanguagePage::ShowLanguages()
{
	os::Resources cResources( os::this_image() );

	m_anAvailable.clear();
	for( int i = 0; i < NUM_LANGUAGES; i++ )
		if( std::find( m_anActive.begin(), m_anActive.end(), i ) == m_anActive.end() )
			m_anAvailable.push_back( i );
	for( bool bActive : { false, true } )
	{
		os::TreeView* pcList = bActive ? m_pcActive : m_pcAvailable;
		pcList->Clear();
		for( int nLanguage : bActive ? m_anActive : m_anAvailable )
		{
			os::TreeViewStringNode* pcNode = new os::TreeViewStringNode();
			os::ResStream* pcStream = cResources.GetResourceStream( os::String( "flags/" ) + g_asLanguages[nLanguage].pzCode + ".png" );
			os::BitmapImage cFlag( pcStream );
			delete( pcStream );
			pcNode->AppendString( g_asLanguages[nLanguage].pzName );
			pcNode->SetIcon( new os::BitmapImage( cFlag, os::Point( 36, 24 ) ) );
			pcList->InsertNode( pcNode, false );
		}
		pcList->RefreshLayout();
	}
}

void LanguagePage::HandleMessage( os::Message* pcMessage )
{
	int nRow;

	switch( pcMessage->GetCode() )
	{
		case M_ACTIVATE:
			nRow = m_pcAvailable->GetFirstSelected();
			if( nRow >= 0 )
			{
				m_anActive.push_back( m_anAvailable[nRow] );
				ShowLanguages();
			}
			break;
		case M_DEACTIVATE:
			nRow = m_pcActive->GetFirstSelected();
			if( nRow >= 0 )
			{
				m_anActive.erase( m_anActive.begin() + nRow );
				ShowLanguages();
			}
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

void LanguagePage::Undo()
{
	os::Settings cSettings;
	os::String zCode;

	m_anActive.clear();
	SetFile( &cSettings );
	cSettings.Load();
	for( int i = 0; cSettings.FindString( "LANG", &zCode, i ) == 0; i++ )
		for( int j = 0; j < NUM_LANGUAGES; j++ )
			if( zCode == g_asLanguages[j].pzCode )
				m_anActive.push_back( j );
	if( m_anActive.empty() )
		Default();
	else
		ShowLanguages();
}

void LanguagePage::Default()
{
	for( int i = 0; i < NUM_LANGUAGES; i++ )
		if( os::String( "en" ) == g_asLanguages[i].pzCode )
			m_anActive = { i };
	ShowLanguages();
}

void LanguagePage::Apply()
{
	os::Settings cSettings;

	SetFile( &cSettings );
	for( int nLanguage : m_anActive )
		cSettings.AddString( "LANG", g_asLanguages[nLanguage].pzCode );
	cSettings.Save();
	/* Without any it is English, which the page shows then */
	Undo();
}

Page* CreateLanguagePage()
{
	return( new LanguagePage() );
}
