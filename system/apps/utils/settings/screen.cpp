#include <algorithm>
#include <vector>
#include <gui/desktop.h>
#include <gui/dropdownmenu.h>
#include <gui/frameview.h>
#include <gui/requesters.h>
#include <gui/stringview.h>
#include <util/application.h>
#include <util/invoker.h>
#include <util/messenger.h>

#include "page.h"
#include "resources/Settings.h"

/* The resolution of the screen, the same one on all desktops. A new one is only
   shown at first. When the user does not say in time that it can be seen, the
   old one comes back; only then it is in the settings. */
class ScreenPage : public Page
{
public:
	ScreenPage();

	void DetachedFromWindow();
	void HandleMessage( os::Message* pcMessage );
	void TimerTick( int nID );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_ANSWER };
	enum { TIMER_ANSWER };
	static const bigtime_t TIME_TO_ANSWER = 15000000;

	void Select( const os::screen_mode& sMode );
	void EndTrial( bool bKeep );

	std::vector<os::screen_mode> m_asModes;	/* as in the menu */
	os::screen_mode m_sDefault;
	os::DropdownMenu* m_pcResolution;
	bool m_bTrial;
	os::screen_mode m_sOld;					/* before the trial */
	os::Messenger m_cQuestion;				/* its window, which may be gone */
};

static bool SameResolution( const os::screen_mode& sMode, const os::screen_mode& sOther )
{
	return( sMode.m_nWidth == sOther.m_nWidth && sMode.m_nHeight == sOther.m_nHeight );
}

ScreenPage::ScreenPage() : Page( "screen" )
{
	os::Application* pcApp = os::Application::GetInstance();
	int nDefault;
	const int nCount = pcApp->GetScreenModeCount( &nDefault );

	m_bTrial = false;
	m_sDefault = os::Desktop().GetScreenMode();
	const os::color_space eSpace = m_sDefault.m_eColorSpace;
	for( int i = 0; i < nCount; i++ )
	{
		os::screen_mode sMode;
		if( pcApp->GetScreenModeInfo( i, &sMode ) != 0 || sMode.m_eColorSpace != eSpace )
			continue;
		if( i == nDefault )
			m_sDefault = sMode;
		if( std::none_of( m_asModes.begin(), m_asModes.end(),
						  [&]( const os::screen_mode& sOther ) { return( SameResolution( sMode, sOther ) ); } ) )
			m_asModes.push_back( sMode );
	}
	std::sort( m_asModes.begin(), m_asModes.end(), []( const os::screen_mode& sMode, const os::screen_mode& sOther ) {
		return( sMode.m_nWidth != sOther.m_nWidth ? sMode.m_nWidth < sOther.m_nWidth : sMode.m_nHeight < sOther.m_nHeight );
	} );

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "screen_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "resolution", MSG_SCREEN_RESOLUTION );
	os::HLayoutNode* pcRow = new os::HLayoutNode( "resolution_node" );
	pcRow->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcResolution = new os::DropdownMenu( os::Rect(), "resolutions" );
	for( const os::screen_mode& sMode : m_asModes )
		m_pcResolution->AppendItem( os::String().Format( "%d x %d", sMode.m_nWidth, sMode.m_nHeight ) );
	m_pcResolution->SetReadOnly( true );
	m_pcResolution->SetEnable( m_asModes.size() > 1 );
	m_pcResolution->SetTabOrder();
	pcRow->AddChild( m_pcResolution, 0.0f );
	if( m_asModes.size() < 2 )
	{
		pcRow->AddChild( new os::HLayoutSpacer( "", 10.0f, 10.0f ) );
		pcRow->AddChild( new os::StringView( os::Rect(), "only", MSG_SCREEN_ONLY ), 0.0f );
	}
	pcRow->AddChild( new os::HLayoutSpacer( "" ) );
	pcFrame->SetRoot( pcRow );
	pcRoot->AddChild( pcFrame, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "" ) );
	SetRoot( pcRoot );
}

/* The window is closed */
void ScreenPage::DetachedFromWindow()
{
	EndTrial( false );
	Page::DetachedFromWindow();
}

void ScreenPage::Select( const os::screen_mode& sMode )
{
	for( uint i = 0; i < m_asModes.size(); i++ )
		if( SameResolution( m_asModes[i], sMode ) )
			m_pcResolution->SetSelection( i, false );
}

void ScreenPage::Undo()
{
	Select( os::Desktop().GetScreenMode() );
}

void ScreenPage::Default()
{
	Select( m_sDefault );
}

void ScreenPage::Apply()
{
	const int nMode = m_pcResolution->GetSelection();

	m_sOld = os::Desktop().GetScreenMode();
	if( m_bTrial || nMode < 0 || SameResolution( m_asModes[nMode], m_sOld ) )
		return;
	if( !os::Desktop().SetScreenMode( &m_asModes[nMode], false ) )
	{
		Undo();
		os::Alert* pcAlert = new os::Alert( MSG_SCREEN, MSG_SCREEN_REFUSED, os::Alert::ALERT_WARNING, 0, MSG_SCREEN_OK.c_str(), NULL );
		pcAlert->Go( new os::Invoker() );
		return;
	}
	m_bTrial = true;
	os::Alert* pcQuestion = new os::Alert( MSG_SCREEN_CONFIRM, MSG_SCREEN_CONFIRM_TEXT, os::Alert::ALERT_QUESTION,
										os::WND_NOT_RESIZABLE | os::WND_NO_ZOOM_BUT | os::WND_NO_DEPTH_BUT | os::WND_NO_CLOSE_BUT,
										MSG_SCREEN_YES.c_str(), MSG_SCREEN_NO.c_str(), NULL );
	m_cQuestion = os::Messenger( pcQuestion );
	pcQuestion->Go( new os::Invoker( new os::Message( M_ANSWER ), this ) );
	GetLooper()->AddTimer( this, TIMER_ANSWER, TIME_TO_ANSWER );
}

void ScreenPage::EndTrial( bool bKeep )
{
	if( !m_bTrial )
		return;
	m_bTrial = false;
	GetLooper()->RemoveTimer( this, TIMER_ANSWER );
	m_cQuestion.SendMessage( os::M_QUIT );
	if( bKeep )
		m_sOld = os::Desktop().GetScreenMode();
	os::Desktop().SetScreenMode( &m_sOld, bKeep );
	Undo();
}

void ScreenPage::TimerTick( int nID )
{
	EndTrial( false );
}

void ScreenPage::HandleMessage( os::Message* pcMessage )
{
	int32_t nButton;

	if( pcMessage->GetCode() == M_ANSWER && pcMessage->FindInt32( "which", &nButton ) == 0 )
		EndTrial( nButton == 0 );
	else
		Page::HandleMessage( pcMessage );
}

Page* CreateScreenPage()
{
	return( new ScreenPage() );
}
