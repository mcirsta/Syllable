#include <appserver/defaults.h>
#include <gui/colorselector.h>
#include <gui/dropdownmenu.h>
#include <gui/frameview.h>
#include <util/application.h>

#include "page.h"
#include "resources/Settings.h"

/* The colours of windows and controls */
class AppearancePage : public Page
{
public:
	AppearancePage();

	void AttachedToWindow();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_ITEM, M_COLOR };

	os::Color32_s m_asColors[os::COL_COUNT];
	os::DropdownMenu* m_pcItems;
	os::ColorSelector* m_pcColor;
};

AppearancePage::AppearancePage() : Page( "appearance" )
{
	/* In the order of default_color_t */
	const os::String azItems[] = { MSG_COLOR_NORMAL, MSG_COLOR_SHINE, MSG_COLOR_SHADOW, MSG_COLOR_SEL_WND_BORDER,
		MSG_COLOR_NORMAL_WND_BORDER, MSG_COLOR_MENU_TEXT, MSG_COLOR_SEL_MENU_TEXT, MSG_COLOR_MENU_BACKGROUND,
		MSG_COLOR_SEL_MENU_BACKGROUND, MSG_COLOR_SCROLLBAR_BG, MSG_COLOR_SCROLLBAR_KNOB, MSG_COLOR_LISTVIEW_TAB,
		MSG_COLOR_LISTVIEW_TAB_TEXT, MSG_COLOR_ICON_TEXT, MSG_COLOR_ICON_SELECTED, MSG_COLOR_ICON_BG, MSG_COLOR_FOCUS };
	static_assert( sizeof( azItems ) / sizeof( azItems[0] ) == os::COL_COUNT, "a colour without a name" );

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "appearance_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "colors", MSG_COLOR_COLORS );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "colors_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcItems = new os::DropdownMenu( os::Rect(), "items" );
	for( const os::String& zItem : azItems )
		m_pcItems->AppendItem( zItem );
	m_pcItems->SetReadOnly( true );
	m_pcItems->SetTabOrder();
	pcNode->AddChild( m_pcItems, 0.0f );
	pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	m_pcColor = new os::ColorSelector( os::Rect( 0, 0, 299, 199 ), "color", new os::Message( M_COLOR ) );
	pcNode->AddChild( m_pcColor, 1.0f );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 1.0f );
	SetRoot( pcRoot );
	m_pcItems->SetSelection( 0, false );
}

void AppearancePage::AttachedToWindow()
{
	Page::AttachedToWindow();
	m_pcItems->SetTarget( this );
	m_pcItems->SetSelectionMessage( new os::Message( M_ITEM ) );
	m_pcColor->SetTarget( this );
}

void AppearancePage::HandleMessage( os::Message* pcMessage )
{
	const int nItem = m_pcItems->GetSelection();

	switch( pcMessage->GetCode() )
	{
		case M_ITEM:
			m_pcColor->SetValue( m_asColors[nItem], false );
			break;
		case M_COLOR:
			m_asColors[nItem] = m_pcColor->GetValue().AsColor32();
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

void AppearancePage::Undo()
{
	for( int i = 0; i < os::COL_COUNT; i++ )
		m_asColors[i] = os::get_default_color( os::default_color_t( i ) );
	m_pcColor->SetValue( m_asColors[m_pcItems->GetSelection()], false );
}

void AppearancePage::Default()
{
	const os::Color32_s asDefault[os::COL_COUNT] = { DEFAULT_COLORS };

	for( int i = 0; i < os::COL_COUNT; i++ )
		m_asColors[i] = asDefault[i];
	m_pcColor->SetValue( m_asColors[m_pcItems->GetSelection()], false );
}

void AppearancePage::Apply()
{
	for( int i = 0; i < os::COL_COUNT; i++ )
		os::set_default_color( os::default_color_t( i ), m_asColors[i] );
	os::Application::GetInstance()->CommitColorConfig();

	os::Message cMsg;
	Tell( "os/Desktop/Refresh", &cMsg );
}

Page* CreateAppearancePage()
{
	return( new AppearancePage() );
}
