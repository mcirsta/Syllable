#include <algorithm>
#include <vector>
#include <appserver/defaults.h>
#include <appserver/protocol.h>
#include <gui/checkbox.h>
#include <gui/frameview.h>
#include <gui/listview.h>
#include <storage/directory.h>
#include <storage/fsnode.h>
#include <util/application.h>
#include <util/messenger.h>

#include "page.h"
#include "resources/Settings.h"

#define WALLPAPERS "/usr/share/wallpapers"

/* The name that the desktop has for no picture */
#define NO_PICTURE "None"

/* The picture on the desktop, its icons, and the windows */
class DesktopPage : public Page
{
public:
	DesktopPage();

	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	/* The desktop's answers. Until they come, and without a desktop, its
	   controls are off and no picture is selected. */
	enum { M_PICTURE, M_SINGLE_CLICK, M_SHADOW };

	void ShowPicture( const os::String& zPicture );

	std::vector<os::String> m_azPictures;
	os::ListView* m_pcPictures;
	os::CheckBox* m_pcSingleClick;
	os::CheckBox* m_pcShadow;
	os::CheckBox* m_pcPopup;
};

static os::CheckBox* AddCheckBox( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel )
{
	os::CheckBox* pcBox = new os::CheckBox( os::Rect(), pzName, zLabel, NULL );

	pcBox->SetTabOrder();
	pcParent->AddChild( pcBox, 0.0f );
	return( pcBox );
}

DesktopPage::DesktopPage() : Page( "desktop" )
{
	try
	{
		os::Directory cDirectory( WALLPAPERS );
		os::String zFile;
		while( cDirectory.GetNextEntry( &zFile ) == 1 )
			if( zFile[0] != '.' && os::FSNode( os::String( WALLPAPERS "/" ) + zFile ).IsFile() )
				m_azPictures.push_back( zFile );
	} catch( ... )
	{
	}
	std::sort( m_azPictures.begin(), m_azPictures.end() );
	m_azPictures.insert( m_azPictures.begin(), NO_PICTURE );

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "desktop_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "background", MSG_DESKTOP_BACKGROUND );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "background_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcPictures = new os::ListView( os::Rect(), "pictures", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_HEADER |
									os::ListView::F_NO_AUTO_SORT );
	m_pcPictures->InsertColumn( "", 1 );
	m_pcPictures->SetTabOrder();
	for( const os::String& zPicture : m_azPictures )
	{
		os::ListViewStringRow* pcRow = new os::ListViewStringRow();
		pcRow->AppendString( zPicture == NO_PICTURE ? MSG_DESKTOP_NONE : zPicture );
		m_pcPictures->InsertRow( pcRow, false );
	}
	pcNode->AddChild( m_pcPictures, 1.0f );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 1.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );

	pcFrame = new os::FrameView( os::Rect(), "windows", MSG_DESKTOP_WINDOWS );
	pcNode = new os::VLayoutNode( "windows_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcSingleClick = AddCheckBox( pcNode, "single_click", MSG_DESKTOP_SINGLE_CLICK );
	m_pcSingleClick->SetEnable( false );
	m_pcShadow = AddCheckBox( pcNode, "shadow", MSG_DESKTOP_SHADOW );
	m_pcShadow->SetEnable( false );
	m_pcPopup = AddCheckBox( pcNode, "popup", MSG_DESKTOP_POPUP );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 0.0f );
	SetRoot( pcRoot );
}

void DesktopPage::ShowPicture( const os::String& zPicture )
{
	/* One that is no longer there is not in the list */
	m_pcPictures->ClearSelection();
	for( uint i = 0; i < m_azPictures.size(); i++ )
		if( m_azPictures[i] == zPicture )
		{
			m_pcPictures->Select( i );
			m_pcPictures->MakeVisible( i );
		}
}

void DesktopPage::HandleMessage( os::Message* pcMessage )
{
	os::String zPicture;
	bool bValue;

	switch( pcMessage->GetCode() )
	{
		case M_PICTURE:
			if( pcMessage->FindString( "background_image", &zPicture ) == 0 )
				ShowPicture( zPicture );
			break;
		case M_SINGLE_CLICK:
			if( pcMessage->FindBool( "single_click", &bValue ) == 0 )
			{
				m_pcSingleClick->SetValue( bValue );
				m_pcSingleClick->SetEnable( true );
			}
			break;
		case M_SHADOW:
			if( pcMessage->FindBool( "desktop_font_shadow", &bValue ) == 0 )
			{
				m_pcShadow->SetValue( bValue );
				m_pcShadow->SetEnable( true );
			}
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

void DesktopPage::Undo()
{
	os::Message cReply;
	bool bPopup = false;

	Ask( "os/Desktop/GetBackgroundImage", M_PICTURE );
	Ask( "os/Desktop/GetSingleClickInterface", M_SINGLE_CLICK );
	Ask( "os/Desktop/GetDesktopFontShadow", M_SHADOW );
	os::Messenger( os::Application::GetInstance()->GetServerPort() ).SendMessage( os::DR_GET_APPSERVER_CONFIG, &cReply );
	cReply.FindBool( "popoup_sel_win", &bPopup );
	m_pcPopup->SetValue( bPopup );
}

void DesktopPage::Default()
{
	ShowPicture( os::DEFAULT_WALLPAPER );
	m_pcSingleClick->SetValue( false );
	m_pcShadow->SetValue( true );
	m_pcPopup->SetValue( false );
}

void DesktopPage::Apply()
{
	os::Message cPicture, cSingleClick, cShadow, cWindows( os::DR_SET_APPSERVER_CONFIG );
	const int nPicture = m_pcPictures->GetFirstSelected();

	if( nPicture >= 0 )
	{
		cPicture.AddString( "background_image", m_azPictures[nPicture] );
		Tell( "os/Desktop/SetBackgroundImage", &cPicture );
	}
	if( m_pcSingleClick->IsEnabled() )
	{
		cSingleClick.AddBool( "single_click", m_pcSingleClick->GetValue().AsBool() );
		Tell( "os/Desktop/SetSingleClickInterface", &cSingleClick );
	}
	if( m_pcShadow->IsEnabled() )
	{
		cShadow.AddBool( "desktop_font_shadow", m_pcShadow->GetValue().AsBool() );
		Tell( "os/Desktop/SetDesktopFontShadow", &cShadow );
	}
	cWindows.AddBool( "popoup_sel_win", m_pcPopup->GetValue().AsBool() );
	os::Messenger( os::Application::GetInstance()->GetServerPort() ).SendMessage( &cWindows );
}

Page* CreateDesktopPage()
{
	return( new DesktopPage() );
}
