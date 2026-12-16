#include <vector>
#include <appserver/defaults.h>
#include <gui/checkbox.h>
#include <gui/dropdownmenu.h>
#include <gui/font.h>
#include <gui/frameview.h>
#include <gui/spinner.h>
#include <gui/stringview.h>

#include "page.h"
#include "resources/Settings.h"

static const int NUM_FONTS = sizeof( os::DEFAULT_FONTS ) / sizeof( os::DEFAULT_FONTS[0] );

/* The fonts that programs and windows have if they do not choose one */
class FontPage : public Page
{
public:
	FontPage();

	void AttachedToWindow();
	void HandleMessage( os::Message* pcMessage );
	void Undo();
	void Default();
	void Apply();

private:
	enum { M_CHANGED };

	void ShowValues();
	void ReadRow( int nRow );

	/* One for each row: the normal font, the bold, the fixed, that of the
	   windows' titles and that of tool windows' */
	os::font_properties m_asFonts[NUM_FONTS];
	os::DropdownMenu* m_apcMenus[NUM_FONTS];
	os::Spinner* m_apcSizes[NUM_FONTS];
	/* All fonts that there are, as in the menus */
	std::vector<os::font_properties> m_asAll;
	os::CheckBox* m_pcSmooth;
	os::StringView* m_pcExample;
};

FontPage::FontPage() : Page( "font" )
{
	const os::String azLabels[NUM_FONTS] = { MSG_FONT_NORMAL, MSG_FONT_BOLD, MSG_FONT_FIXED, MSG_FONT_WINDOW, MSG_FONT_TOOLWINDOW };

	for( int i = 0; i < os::Font::GetFamilyCount(); i++ )
	{
		char zFamily[FONT_FAMILY_LENGTH + 1];
		if( os::Font::GetFamilyInfo( i, zFamily ) != 0 )
			continue;
		for( int j = 0; j < os::Font::GetStyleCount( zFamily ); j++ )
		{
			char zStyle[FONT_STYLE_LENGTH + 1];
			if( os::Font::GetStyleInfo( zFamily, j, zStyle ) == 0 )
				m_asAll.push_back( os::font_properties( zFamily, zStyle ) );
		}
	}

	os::VLayoutNode* pcRoot = new os::VLayoutNode( "font_root" );
	pcRoot->SetBorders( os::Rect( 10, 10, 10, 5 ) );
	os::FrameView* pcFrame = new os::FrameView( os::Rect(), "fonts", MSG_FONT_FONTS );
	os::VLayoutNode* pcNode = new os::VLayoutNode( "fonts_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	for( int i = 0; i < NUM_FONTS; i++ )
	{
		os::HLayoutNode* pcRow = new os::HLayoutNode( "font_row", 0.0f );
		pcRow->AddChild( new os::StringView( os::Rect(), os::String( "label" ) + char( '0' + i ), azLabels[i] ), 0.0f );
		pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
		m_apcMenus[i] = new os::DropdownMenu( os::Rect(), "menu" );
		for( const os::font_properties& sFont : m_asAll )
			m_apcMenus[i]->AppendItem( sFont.m_cFamily + " " + sFont.m_cStyle );
		m_apcMenus[i]->SetReadOnly( true );
		m_apcMenus[i]->SetTabOrder();
		pcRow->AddChild( m_apcMenus[i], 1.0f );
		pcRow->AddChild( new os::HLayoutSpacer( "", 5.0f, 5.0f ) );
		m_apcSizes[i] = new os::Spinner( os::Rect(), "size", 8.0, new os::Message( M_CHANGED ) );
		m_apcSizes[i]->SetMinMax( 5.0, 30.0 );
		m_apcSizes[i]->SetStep( 0.5 );
		m_apcSizes[i]->SetFormat( "%.1f" );
		m_apcSizes[i]->SetMinPreferredSize( 5 );
		m_apcSizes[i]->SetMaxPreferredSize( 5 );
		m_apcSizes[i]->SetTabOrder();
		pcRow->AddChild( m_apcSizes[i], 0.0f );
		pcNode->AddChild( pcRow );
		pcNode->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );
	}
	pcNode->SameWidth( "label0", "label1", "label2", "label3", "label4", NULL );
	m_pcSmooth = new os::CheckBox( os::Rect(), "smooth", MSG_FONT_SMOOTH, new os::Message( M_CHANGED ) );
	m_pcSmooth->SetTabOrder();
	pcNode->AddChild( m_pcSmooth, 0.0f );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 0.0f );
	pcRoot->AddChild( new os::VLayoutSpacer( "", 5.0f, 5.0f ) );

	pcFrame = new os::FrameView( os::Rect(), "example_frame", MSG_FONT_EXAMPLE );
	pcNode = new os::VLayoutNode( "example_node" );
	pcNode->SetBorders( os::Rect( 5, 5, 5, 5 ) );
	m_pcExample = new os::StringView( os::Rect(), "example", MSG_FONT_EXAMPLE_TEXT, os::ALIGN_CENTER );
	pcNode->AddChild( m_pcExample, 1.0f );
	pcFrame->SetRoot( pcNode );
	pcRoot->AddChild( pcFrame, 1.0f );
	SetRoot( pcRoot );
}

void FontPage::AttachedToWindow()
{
	Page::AttachedToWindow();
	for( int i = 0; i < NUM_FONTS; i++ )
	{
		os::Message cMsg( M_CHANGED );
		cMsg.AddInt32( "row", i );
		m_apcMenus[i]->SetTarget( this );
		m_apcMenus[i]->SetSelectionMessage( new os::Message( cMsg ) );
		m_apcSizes[i]->SetTarget( this );
		m_apcSizes[i]->SetMessage( new os::Message( cMsg ) );
	}
	m_pcSmooth->SetTarget( this );
}

/* Takes over what the controls of a row show, and shows the example with it */
void FontPage::ReadRow( int nRow )
{
	const int nFont = m_apcMenus[nRow]->GetSelection();

	if( nFont >= 0 )
	{
		m_asFonts[nRow].m_cFamily = m_asAll[nFont].m_cFamily;
		m_asFonts[nRow].m_cStyle = m_asAll[nFont].m_cStyle;
	}
	m_asFonts[nRow].m_vSize = m_apcSizes[nRow]->GetValue().AsFloat();
	if( m_pcSmooth->GetValue().AsBool() )
		m_asFonts[nRow].m_nFlags |= os::FPF_SMOOTHED;
	else
		m_asFonts[nRow].m_nFlags &= ~os::FPF_SMOOTHED;

	os::Font* pcFont = new os::Font( m_asFonts[nRow] );
	m_pcExample->SetFont( pcFont );
	pcFont->Release();
	m_pcExample->Invalidate();
	m_pcExample->Flush();
}

void FontPage::HandleMessage( os::Message* pcMessage )
{
	int32_t nRow = 0;

	switch( pcMessage->GetCode() )
	{
		case M_CHANGED:
			pcMessage->FindInt32( "row", &nRow );
			ReadRow( nRow );
			break;
		default:
			Page::HandleMessage( pcMessage );
	}
}

void FontPage::ShowValues()
{
	m_pcSmooth->SetValue( ( m_asFonts[0].m_nFlags & os::FPF_SMOOTHED ) != 0, false );
	for( int i = 0; i < NUM_FONTS; i++ )
	{
		uint j = 0;
		while( j < m_asAll.size() && ( m_asAll[j].m_cFamily != m_asFonts[i].m_cFamily || m_asAll[j].m_cStyle != m_asFonts[i].m_cStyle ) )
			j++;
		if( j == m_asAll.size() )
		{
			/* One that is no longer there stays until another is chosen */
			m_asAll.push_back( m_asFonts[i] );
			for( os::DropdownMenu* pcMenu : m_apcMenus )
				pcMenu->AppendItem( m_asFonts[i].m_cFamily + " " + m_asFonts[i].m_cStyle );
		}
		m_apcMenus[i]->SetSelection( j, false );
		m_apcSizes[i]->SetValue( m_asFonts[i].m_vSize, false );
	}
	ReadRow( 0 );
}

void FontPage::Undo()
{
	for( int i = 0; i < NUM_FONTS; i++ )
		os::Font::GetDefaultFont( os::DEFAULT_FONTS[i].pzName, &m_asFonts[i] );
	ShowValues();
}

void FontPage::Default()
{
	for( int i = 0; i < NUM_FONTS; i++ )
		m_asFonts[i] = os::font_properties( os::DEFAULT_FONTS[i].pzFamily, os::DEFAULT_FONTS[i].pzStyle, os::DEFAULT_FONTS[i].nFlags,
											os::DEFAULT_FONTS[i].vSize );
	ShowValues();
}

void FontPage::Apply()
{
	for( int i = 0; i < NUM_FONTS; i++ )
	{
		ReadRow( i );
		os::Font::SetDefaultFont( os::DEFAULT_FONTS[i].pzName, m_asFonts[i] );
	}
}

Page* CreateFontPage()
{
	return( new FontPage() );
}
