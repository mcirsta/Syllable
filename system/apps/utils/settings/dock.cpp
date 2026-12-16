#include <algorithm>
#include <vector>
#include <gui/checkbox.h>
#include <gui/dropdownmenu.h>
#include <gui/frameview.h>
#include <gui/guidefines.h>
#include <storage/directory.h>

#include "page.h"
#include "resources/Settings.h"

#define PLUGINS "/usr/lib/syllable/dock/"

/* In the order of the menu */
static const int g_anPlaces[] = { os::ALIGN_TOP, os::ALIGN_BOTTOM, os::ALIGN_LEFT, os::ALIGN_RIGHT };

/* Where the dock is and what is in it */
class DockPage : public Page
{
public:
	DockPage();

	void AttachedToWindow();
	void DetachedFromWindow();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	/* What the dock says, when it is asked and when the user does something
	   with it. Until then, and without a dock, the controls are off. */
	enum { M_PLACE, M_PLUGINS };

	void ShowPlace( os::Message* pcMessage );
	void ShowPlugins( os::Message* pcMessage );

	os::Event m_cPlace;
	os::Event m_cPlugins;
	os::DropdownMenu* m_pcPlace;
	std::vector<os::String> m_azPlugins;	/* their files */
	std::vector<os::CheckBox*> m_apcPlugins;
};

DockPage::DockPage() : Page( "dock" )
{
	os::VLayoutNode* pcRoot = new os::VLayoutNode( "dock_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "place", MSG_DOCK_PLACE );
	os::HLayoutNode* pcRow = new os::HLayoutNode( "place_node" );
	pcRow->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcPlace = new os::DropdownMenu( os::Rect(), "places" );
	m_pcPlace->AppendItem( MSG_DOCK_TOP );
	m_pcPlace->AppendItem( MSG_DOCK_BOTTOM );
	m_pcPlace->AppendItem( MSG_DOCK_LEFT );
	m_pcPlace->AppendItem( MSG_DOCK_RIGHT );
	m_pcPlace->SetReadOnly( true );
	m_pcPlace->SetEnable( false );
	m_pcPlace->SetTabOrder();
	pcRow->AddChild( m_pcPlace, 0.0f );
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	pcFrame->SetRoot( pcRow );
	pcRoot->AddChild( pcFrame, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );

	/* A plugin is called by the name of its file: to ask it for another one
	   its code would have to be loaded */
	try
	{
		os::Directory cDirectory( PLUGINS );
		os::String zFile;
		while( cDirectory.GetNextEntry( &zFile ) == 1 )
			if( zFile.size() > 3 && zFile.substr( zFile.size() - 3 ) == ".so" )
				m_azPlugins.push_back( zFile );
	} catch( ... )
	{
	}
	std::sort( m_azPlugins.begin(), m_azPlugins.end() );
	pcFrame = new os::FrameView( os::Rect(), "plugins", MSG_DOCK_PLUGINS );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "plugins_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	for( const os::String& zFile : m_azPlugins )
	{
		os::CheckBox* pcBox = new os::CheckBox( os::Rect(), zFile, zFile.substr( 0, zFile.size() - 3 ), NULL );
		pcBox->SetEnable( false );
		pcBox->SetTabOrder();
		pcNode->AddChild( pcBox, 0.0f );
		m_apcPlugins.push_back( pcBox );
	}
	pcNode->AddChild( new os::VLayoutSpacer( "" ) );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 1.0f );
	SetRoot( pcRoot );
}

void DockPage::AttachedToWindow()
{
	Page::AttachedToWindow();
	m_cPlace.SetToRemote( "os/Dock/GetPosition", -1 );
	m_cPlace.SetMonitorEnabled( true, this, M_PLACE );
	m_cPlugins.SetToRemote( "os/Dock/GetPlugins", -1 );
	m_cPlugins.SetMonitorEnabled( true, this, M_PLUGINS );
}

void DockPage::DetachedFromWindow()
{
	m_cPlace.SetMonitorEnabled( false, this );
	m_cPlugins.SetMonitorEnabled( false, this );
	Page::DetachedFromWindow();
}

void DockPage::ShowPlace( os::Message* pcMessage )
{
	int32_t nPlace;

	if( pcMessage->FindInt32( "position", &nPlace ) != 0 )
		return;
	for( uint i = 0; i < sizeof( g_anPlaces ) / sizeof( g_anPlaces[0] ); i++ )
		if( g_anPlaces[i] == nPlace )
			m_pcPlace->SetSelection( i, false );
}

void DockPage::ShowPlugins( os::Message* pcMessage )
{
	for( uint i = 0; i < m_azPlugins.size(); i++ )
	{
		os::String zPath;
		bool bLoaded = false;
		for( int j = 0; pcMessage->FindString( "plugin", &zPath, j ) == 0; j++ )
			bLoaded = bLoaded || zPath == os::String( PLUGINS ) + m_azPlugins[i];
		m_apcPlugins[i]->SetValue( bLoaded );
	}
}

void DockPage::HandleMessage( os::Message* pcMessage )
{
	const int nCode = pcMessage->GetCode();
	bool bValue;

	if( nCode != M_PLACE && nCode != M_PLUGINS )
	{
		Page::HandleMessage( pcMessage );
		return;
	}
	/* There is a dock, or a new one: it is asked */
	if( pcMessage->FindBool( "event_registered", &bValue ) == 0 )
	{
		Undo();
		return;
	}
	/* The dock has ended */
	const bool bDock = pcMessage->FindBool( "event_unregistered", &bValue ) != 0;
	if( nCode == M_PLACE )
	{
		if( bDock )
			ShowPlace( pcMessage );
		m_pcPlace->SetEnable( bDock );
	}
	else
	{
		if( bDock )
			ShowPlugins( pcMessage );
		for( os::CheckBox* pcBox : m_apcPlugins )
			pcBox->SetEnable( bDock );
	}
}

void DockPage::Undo()
{
	Ask( "os/Dock/GetPosition", M_PLACE );
	Ask( "os/Dock/GetPlugins", M_PLUGINS );
}

void DockPage::Default()
{
	m_pcPlace->SetSelection( 0, false );
	for( uint i = 0; i < m_azPlugins.size(); i++ )
		m_apcPlugins[i]->SetValue( m_azPlugins[i] == "Clock.so" );
}

void DockPage::Apply()
{
	os::Message cPlace, cPlugins;

	if( m_pcPlace->IsEnabled() )
	{
		cPlace.AddInt32( "position", g_anPlaces[m_pcPlace->GetSelection()] );
		Tell( "os/Dock/SetPosition", &cPlace );
	}
	if( m_apcPlugins.empty() || !m_apcPlugins[0]->IsEnabled() )
		return;
	for( uint i = 0; i < m_azPlugins.size(); i++ )
		if( m_apcPlugins[i]->GetValue().AsBool() )
			cPlugins.AddString( "plugin", os::String( PLUGINS ) + m_azPlugins[i] );
	Tell( "os/Dock/SetPlugins", &cPlugins );
}

Page* CreateDockPage()
{
	return( new DockPage() );
}
