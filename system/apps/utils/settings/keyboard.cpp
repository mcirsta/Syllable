#include <math.h>
#include <string.h>
#include <algorithm>
#include <vector>
#include <appserver/defaults.h>
#include <gui/frameview.h>
#include <gui/listview.h>
#include <gui/slider.h>
#include <gui/stringview.h>
#include <gui/textview.h>
#include <util/application.h>
#include <util/keymap.h>

#include "page.h"
#include "resources/Settings.h"

/* The keymap, and how fast a key that is held down comes again */
class KeyboardPage : public Page
{
public:
	KeyboardPage();

	void Undo();
	void Default();
	void Apply();

private:
	void ShowValues( const os::String& zKeymap, int nDelay, int nRepeat );

	std::vector<os::String> m_azKeymaps;
	os::ListView* m_pcKeymaps;
	os::Slider* m_pcDelay;
	os::Slider* m_pcRepeat;
};

/* A slider from nMin to nMax in steps of nStep, with its name above it */
static os::Slider* AddSlider( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, int nMin, int nMax, int nStep,
								const os::String& zMin, const os::String& zMax )
{
	os::Slider* pcSlider = new os::Slider( os::Rect(), pzName, NULL, os::Slider::TICKS_BELOW, 10 );
	pcSlider->SetMinMax( nMin, nMax );
	pcSlider->SetStepCount( ( nMax - nMin ) / nStep + 1 );
	pcSlider->SetSteps( nStep, nStep * 2 );
	pcSlider->SetLimitLabels( zMin, zMax );
	pcSlider->SetProgStrFormat( MSG_KEYBOARD_MILLISECONDS );
	pcSlider->SetTabOrder();
	pcParent->AddChild( new os::StringView( os::Rect(), "", zLabel ), 0.0f );
	pcParent->AddChild( pcSlider, 0.0f );
	return( pcSlider );
}

KeyboardPage::KeyboardPage() : Page( "keyboard" )
{
	os::VLayoutNode* pcRoot = new os::VLayoutNode( "keyboard_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );

	/* The keymaps and a place to try the one in force */
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "keymap", MSG_KEYBOARD_KEYMAP );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "keymap_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcKeymaps = new os::ListView( os::Rect(), "keymaps", os::ListView::F_RENDER_BORDER | os::ListView::F_NO_HEADER |
									os::ListView::F_NO_AUTO_SORT );
	m_pcKeymaps->InsertColumn( "", 1 );
	m_pcKeymaps->SetTabOrder();
	try
	{
		m_azKeymaps = os::Keymap::GetKeymapNames();
	} catch( ... )
	{
	}
	std::sort( m_azKeymaps.begin(), m_azKeymaps.end() );
	for( const os::String& zKeymap : m_azKeymaps )
	{
		os::ListViewStringRow* pcRow = new os::ListViewStringRow();
		pcRow->AppendString( zKeymap );
		m_pcKeymaps->InsertRow( pcRow, false );
	}
	pcNode->AddChild( m_pcKeymaps, 1.0f );
	pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	pcNode->AddChild( new os::StringView( os::Rect(), "", MSG_KEYBOARD_TEST ), 0.0f );
	os::TextView* pcTest = new os::TextView( os::Rect(), "test", "" );
	pcTest->SetMinPreferredSize( 20, 1 );
	pcTest->SetTabOrder( os::NEXT_TAB_ORDER );
	pcNode->AddChild( pcTest, 0.0f );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 1.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );

	pcFrame = new os::FrameView( os::Rect(), "repeat", MSG_KEYBOARD_REPEAT );
	pcNode = new os::VLayoutNode( "repeat_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcDelay = AddSlider( pcNode, "delay", MSG_KEYBOARD_DELAY, 100, 1000, 50, MSG_KEYBOARD_SHORT, MSG_KEYBOARD_LONG );
	m_pcRepeat = AddSlider( pcNode, "interval", MSG_KEYBOARD_INTERVAL, 10, 200, 10, MSG_KEYBOARD_FAST, MSG_KEYBOARD_SLOW );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 0.0f );
	SetRoot( pcRoot );
}

void KeyboardPage::ShowValues( const os::String& zKeymap, int nDelay, int nRepeat )
{
	/* One that is no longer there is not in the list */
	m_pcKeymaps->ClearSelection();
	for( uint i = 0; i < m_azKeymaps.size(); i++ )
		if( m_azKeymaps[i] == zKeymap )
		{
			m_pcKeymaps->Select( i );
			m_pcKeymaps->MakeVisible( i );
		}
	m_pcDelay->SetValue( float( nDelay ) );
	m_pcRepeat->SetValue( float( nRepeat ) );
}

void KeyboardPage::Undo()
{
	os::String zPath;
	int nDelay = os::DEFAULT_KEY_DELAY, nRepeat = os::DEFAULT_KEY_REPEAT;

	os::Application::GetInstance()->GetKeyboardConfig( &zPath, &nDelay, &nRepeat );
	const char* pzSlash = strrchr( zPath.c_str(), '/' );
	ShowValues( pzSlash != NULL ? pzSlash + 1 : zPath.c_str(), nDelay, nRepeat );
}

void KeyboardPage::Default()
{
	ShowValues( os::DEFAULT_KEYMAP, os::DEFAULT_KEY_DELAY, os::DEFAULT_KEY_REPEAT );
}

void KeyboardPage::Apply()
{
	const int nKeymap = m_pcKeymaps->GetFirstSelected();

	if( nKeymap >= 0 )
		os::Application::GetInstance()->SetKeymap( m_azKeymaps[nKeymap].c_str() );
	os::Application::GetInstance()->SetKeyboardTimings( lrintf( m_pcDelay->GetValue().AsFloat() ),
														lrintf( m_pcRepeat->GetValue().AsFloat() ) );
}

Page* CreateKeyboardPage()
{
	return( new KeyboardPage() );
}
