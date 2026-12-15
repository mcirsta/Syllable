
#include <stdio.h>
#include "swindow.h"
#include "messages.h"
#include <util/application.h>
#include <util/message.h>


/**
 * Show settings window
 *
 * The window will show the provided \a cSettings values.
 * If user choose to apply or save changes, they are sent to \a cTarget as M_REFRESH.
 *
 */
SettingsWindow::SettingsWindow( const Rect & cFrame,
    const TermSettings & cSettings, const Messenger & cTarget,
    const String &cName, const String &cTitle, uint32_t nFlags )
:Window( cFrame, cName, cTitle, nFlags ), m_cTarget( cTarget )
{
    /*
     * a first table : 1 col, 3 rows :
     *    - first row contains colors table
     *    - second row contains ibeam check box
     *    - third row contains buttons
     */
    m_pcLayoutTable =
        new TableView( Rect( 0, 0, 1, 1 ), "LayoutTable", "", 1, 4,
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );

    /*
     * The colors table
     */
    m_pcColorsTable =
        new TableView( Rect( 0, 0, 1, 1 ), "ColorsTable", "", 3, 3,
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );

    m_pcNormalLabel =
        new StringView( Rect( 0, 0, 1, 1 ), "NormalLabel", "Normal text" );
    m_pcSelectedLabel =
        new StringView( Rect( 0, 0, 1, 1 ), "SelectedLabel",
        "Selected text" );
    m_pcTextLabel = new StringView( Rect( 0, 0, 1, 1 ), "TextLabel", "Text" );
    m_pcBackgroundLabel =
        new StringView( Rect( 0, 0, 1, 1 ), "BackgroundLabel", "Background" );
    m_pcNormalLabel->ResizeTo( m_pcNormalLabel->GetPreferredSize( false ) );
    m_pcSelectedLabel->ResizeTo( m_pcSelectedLabel->
        GetPreferredSize( false ) );
    m_pcTextLabel->ResizeTo( m_pcTextLabel->GetPreferredSize( false ) );
    m_pcBackgroundLabel->ResizeTo( m_pcBackgroundLabel->
        GetPreferredSize( false ) );

    m_pcNormalTextList =
        new DropdownMenu( Rect( 0, 0, 1, 1 ), "NormalTextList",
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcNormalBackgroundList =
        new DropdownMenu( Rect( 0, 0, 1, 1 ), "NormalBackgroundList",
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcSelectedTextList =
        new DropdownMenu( Rect( 0, 0, 1, 1 ), "SelectedTextList",
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcSelectedBackgroundList =
        new DropdownMenu( Rect( 0, 0, 1, 1 ), "SelectedBackgroundList",
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );

    m_pcNormalTextList->SetReadOnly( true );
    m_pcNormalBackgroundList->SetReadOnly( true );
    m_pcSelectedTextList->SetReadOnly( true );
    m_pcSelectedBackgroundList->SetReadOnly( true );

    for( int i = 0; i < 16; i++ ) {
        m_pcNormalTextList->AppendItem( Colors[i].name );
        m_pcNormalBackgroundList->AppendItem( Colors[i].name );
        m_pcSelectedTextList->AppendItem( Colors[i].name );
        m_pcSelectedBackgroundList->AppendItem( Colors[i].name );
    }

    m_pcNormalTextList->ResizeTo( m_pcNormalTextList->
        GetPreferredSize( false ) );
    m_pcNormalBackgroundList->ResizeTo( m_pcNormalBackgroundList->
        GetPreferredSize( false ) );
    m_pcSelectedTextList->ResizeTo( m_pcSelectedTextList->
        GetPreferredSize( false ) );
    m_pcSelectedBackgroundList->ResizeTo( m_pcSelectedBackgroundList->
        GetPreferredSize( false ) );

    m_pcColorsTable->SetChild( m_pcNormalLabel, 0, 1 );
    m_pcColorsTable->SetChild( m_pcSelectedLabel, 0, 2 );
    m_pcColorsTable->SetChild( m_pcTextLabel, 1, 0 );
    m_pcColorsTable->SetChild( m_pcBackgroundLabel, 2, 0 );
    m_pcColorsTable->SetChild( m_pcNormalTextList, 1, 1 );
    m_pcColorsTable->SetChild( m_pcNormalBackgroundList, 2, 1 );
    m_pcColorsTable->SetChild( m_pcSelectedTextList, 1, 2 );
    m_pcColorsTable->SetChild( m_pcSelectedBackgroundList, 2, 2 );

    //m_pcColorsTable->ResizeTo( m_pcColorsTable->GetPreferredSize( false ) );

    /*
     * The ibeam checkbox
     */
    m_pcIBeamCheck =
        new CheckBox( Rect( 0, 0, 1, 1 ), "IBeamCheck",
        "White halo around the I-beam cursor", NULL,
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcIBeamCheck->ResizeTo( m_pcIBeamCheck->GetPreferredSize( false ) );

    /*
     * The buttons
     */
    m_pcButtonsTable =
        new TableView( Rect( 0, 0, 1, 1 ), "ButtonsTable", "", 3, 2,
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcApplyButton =
        new Button( Rect( 0, 0, 1, 1 ), "ApplyButton", "Apply and close",
        new Message( M_APPLY ), CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcSaveButton =
        new Button( Rect( 0, 0, 1, 1 ), "SaveButton",
        "Apply, Save as defaults and close", new Message( M_SAVE ),
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcCancelButton =
        new Button( Rect( 0, 0, 1, 1 ), "CancelButton", "Cancel",
        new Message( M_CANCEL ), CF_FOLLOW_LEFT | CF_FOLLOW_TOP );
    m_pcRevertButton =
        new Button( Rect( 0, 0, 1, 1 ), "RevertButton",
        "Revert to factory settings", new Message( M_REVERT ),
        CF_FOLLOW_LEFT | CF_FOLLOW_TOP );

    m_pcApplyButton->ResizeTo( m_pcApplyButton->GetPreferredSize( false ) );
    m_pcSaveButton->ResizeTo( m_pcSaveButton->GetPreferredSize( false ) );
    m_pcCancelButton->ResizeTo( m_pcCancelButton->GetPreferredSize( false ) );
    m_pcRevertButton->ResizeTo( m_pcRevertButton->GetPreferredSize( false ) );

    m_pcButtonsTable->SetChild( m_pcSaveButton, 2, 1 );
    m_pcButtonsTable->SetChild( m_pcApplyButton, 2, 0 );
    m_pcButtonsTable->SetChild( m_pcCancelButton, 1, 0 );
    m_pcButtonsTable->SetChild( m_pcRevertButton, 0, 0 );

    m_pcButtonsTable->ResizeTo( m_pcButtonsTable->GetPreferredSize( false ) );

    /*
     * The notice
     */
    m_pcNoticeLabel =
        new StringView( Rect( 0, 0, 1, 1 ), "NoticeLabel", "Note: "
        "clicking \"Save as defaults\" will also save current terminal size"
        " and position." );

    /*
     * Final layout
     */
    m_pcLayoutTable->SetChild( m_pcColorsTable, 0, 0 );
    m_pcLayoutTable->SetCellAlignment( 0, 0, ALIGN_CENTER, ALIGN_CENTER );
    m_pcLayoutTable->SetCellAlignment( 0, 1, ALIGN_CENTER, ALIGN_CENTER );
    m_pcLayoutTable->SetChild( m_pcIBeamCheck, 0, 1 );
    m_pcLayoutTable->SetChild( m_pcButtonsTable, 0, 2 );
    m_pcLayoutTable->SetChild( m_pcNoticeLabel, 0, 3 );
    m_pcLayoutTable->ResizeTo( m_pcLayoutTable->GetPreferredSize( false ) );

    AddChild( m_pcLayoutTable );
    SetFrame( m_pcLayoutTable->GetFrame() );

    ShowSettings( cSettings );
}


/**
 * Generic message handler
 *
 * When user clicks the save or the apply button, the settings are sent to the
 * terminal, which also saves them in the first case.
 *
 * When user clicks the revert button, no change is made to terminal window
 * until user click save button.
 *
 * Cancel button closes this window, discarding any changes.
 */
void SettingsWindow::HandleMessage( Message * pcMsg )
{
    switch ( pcMsg->GetCode() ) {
    case M_APPLY:
        SendSettings( false );
        PostMessage( M_QUIT );
        break;
    case M_SAVE:
        SendSettings( true );
        PostMessage( M_QUIT );
        break;
    case M_CANCEL:
        PostMessage( M_QUIT );
        break;
    case M_REVERT:
        {
            TermSettings cSettings;

            cSettings.RevertToDefaults();
            ShowSettings( cSettings );
        }
        break;
    default:
        Window::HandleMessage( pcMsg );
    }
}


/**
 * Update controls in the window to reflect settings values
 */
void SettingsWindow::ShowSettings( const TermSettings & cSettings )
{
    m_pcNormalTextList->
        SetSelection( TermSettings::GetPaletteIndex( cSettings.
                GetNormalTextColor() ) );
    m_pcNormalBackgroundList->
        SetSelection( TermSettings::GetPaletteIndex( cSettings.
                GetNormalBackgroundColor() ) );
    m_pcSelectedTextList->
        SetSelection( TermSettings::GetPaletteIndex( cSettings.
                GetSelectedTextColor() ) );
    m_pcSelectedBackgroundList->
        SetSelection( TermSettings::GetPaletteIndex( cSettings.
                GetSelectedBackgroundColor() ) );
    m_pcIBeamCheck->SetValue( cSettings.GetIBeam() );
}


/**
 * Send the state of the controls to the terminal
 */
void SettingsWindow::SendSettings( bool bSave )
{
    Message cMsg( M_REFRESH );

    cMsg.AddColor32( "normal_text",
        TermSettings::GetPaletteColor( m_pcNormalTextList->
            GetSelection() ) );
    cMsg.AddColor32( "normal_background",
        TermSettings::GetPaletteColor( m_pcNormalBackgroundList->
            GetSelection() ) );
    cMsg.AddColor32( "selected_text",
        TermSettings::GetPaletteColor( m_pcSelectedTextList->
            GetSelection() ) );
    cMsg.AddColor32( "selected_background",
        TermSettings::GetPaletteColor( m_pcSelectedBackgroundList->
            GetSelection() ) );
    cMsg.AddBool( "ibeam", m_pcIBeamCheck->GetValue().AsBool() );
    cMsg.AddBool( "save", bSave );
    m_cTarget.SendMessage( &cMsg );
}
