#include <math.h>
#include <appserver/defaults.h>
#include <appserver/protocol.h>
#include <gui/checkbox.h>
#include <gui/frameview.h>
#include <gui/slider.h>
#include <util/application.h>
#include <util/messenger.h>

#include "page.h"
#include "resources/Settings.h"

/* How the pointer follows the mouse, and its buttons */
class MousePage : public Page
{
public:
	MousePage();

	void Undo();
	void Default();
	void Apply();

private:
	void ShowValues( float vSpeed, float vAcceleration, int nDoubleClick, bool bSwap );

	os::Slider* m_pcSpeed;
	os::Slider* m_pcAcceleration;
	os::Slider* m_pcDoubleClick;	/* in milliseconds; the server has microseconds */
	os::CheckBox* m_pcSwap;
};

/* A slider in a frame, with nSteps places */
static os::Slider* AddSlider( os::LayoutNode* pcParent, const char* pzName, const os::String& zLabel, float vMin, float vMax, int nSteps,
								const os::String& zMin, const os::String& zMax, const os::String& zFormat )
{
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "", zLabel );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "" );
	os::Slider* pcSlider = new os::Slider( os::Rect(), pzName, NULL, os::Slider::TICKS_BELOW, 10 );
	const float vStep = ( vMax - vMin ) / ( nSteps - 1 );

	pcSlider->SetMinMax( vMin, vMax );
	pcSlider->SetStepCount( nSteps );
	pcSlider->SetSteps( vStep, vStep * 3 );
	pcSlider->SetLimitLabels( zMin, zMax );
	pcSlider->SetProgStrFormat( zFormat );
	pcSlider->SetTabOrder();
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	pcNode->AddChild( pcSlider, 0.0f );
	pcFrame->SetRoot( pcNode );
	pcParent->AddChild( pcFrame, 0.0f );
	pcParent->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	return( pcSlider );
}

MousePage::MousePage() : Page( "mouse" )
{
	os::VLayoutNode* pcRoot = new os::VLayoutNode( "mouse_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );

	m_pcSpeed = AddSlider( pcRoot, "speed", MSG_MOUSE_SPEED, 0.3f, 3.0f, 28, MSG_KEYBOARD_SLOW, MSG_KEYBOARD_FAST, "%.1f" );
	m_pcAcceleration = AddSlider( pcRoot, "acceleration", MSG_MOUSE_ACCELERATION, 0.0f, 2.0f, 21, "0", "2", "%.1f" );
	m_pcDoubleClick = AddSlider( pcRoot, "doubleclick", MSG_MOUSE_DOUBLECLICK, 100.0f, 1000.0f, 19, MSG_KEYBOARD_SHORT,
								MSG_KEYBOARD_LONG, MSG_KEYBOARD_MILLISECONDS );
	m_pcSwap = new os::CheckBox( os::Rect(), "swap", MSG_MOUSE_SWAP, NULL );
	m_pcSwap->SetTabOrder();
	pcRoot->AddChild( m_pcSwap, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "" ) );
	SetRoot( pcRoot );
}

void MousePage::ShowValues( float vSpeed, float vAcceleration, int nDoubleClick, bool bSwap )
{
	m_pcSpeed->SetValue( vSpeed );
	m_pcAcceleration->SetValue( vAcceleration );
	m_pcDoubleClick->SetValue( nDoubleClick / 1000.0f );
	m_pcSwap->SetValue( bSwap );
}

void MousePage::Undo()
{
	os::Message cReq( os::DR_GET_MOUSE_CFG );
	os::Message cReply;
	float vSpeed = os::DEFAULT_MOUSE_SPEED, vAcceleration = os::DEFAULT_MOUSE_ACCELERATION;
	int32_t nDoubleClick = os::DEFAULT_DOUBLE_CLICK;
	bool bSwap = false;

	os::Messenger( os::Application::GetInstance()->GetServerPort() ).SendMessage( &cReq, &cReply );
	cReply.FindFloat( "speed", &vSpeed );
	cReply.FindFloat( "acceleration", &vAcceleration );
	cReply.FindInt32( "doubleclick", &nDoubleClick );
	cReply.FindBool( "swapbuttons", &bSwap );
	ShowValues( vSpeed, vAcceleration, nDoubleClick, bSwap );
}

void MousePage::Default()
{
	ShowValues( os::DEFAULT_MOUSE_SPEED, os::DEFAULT_MOUSE_ACCELERATION, os::DEFAULT_DOUBLE_CLICK, false );
}

void MousePage::Apply()
{
	os::Message cReq( os::DR_SET_MOUSE_CFG );

	cReq.AddFloat( "speed", m_pcSpeed->GetValue().AsFloat() );
	cReq.AddFloat( "acceleration", m_pcAcceleration->GetValue().AsFloat() );
	cReq.AddInt32( "doubleclick", lrintf( m_pcDoubleClick->GetValue().AsFloat() ) * 1000 );
	cReq.AddBool( "swapbuttons", m_pcSwap->GetValue().AsBool() );
	os::Messenger( os::Application::GetInstance()->GetServerPort() ).SendMessage( &cReq );
}

Page* CreateMousePage()
{
	return( new MousePage() );
}
