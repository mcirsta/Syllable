//  AEdit -:-  (C)opyright 2000-2002 Kristian Van Der Vliet
//			   (C)opyright 2004-2006 Jonas Jarvoll	
//
// This is free software; you can redistribute it and/or modify it
// under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful, but
// WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
// See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software
// Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.

#include <gui/font.h>
#include <gui/checkmenu.h>
#include <gui/textview.h>
#include <gui/image.h>

#include <util/application.h>

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>

#include "appwindow.h"
#include "messages.h"
#include "version.h"
#include "icons.h"
#include "resources/aedit.h"
#include "buffer.h"
#include "editview.h"

using namespace os;

AEditWindow::AEditWindow(const Rect& cFrame) : Window(cFrame, "main_window", AEDIT_RELEASE_STRING)
{	
	// Load settings
	cSettings.Load();
	
	// Set up latest path used
	LatestOpenPath=cSettings.GetString("LoadPath", "");
	LatestSavePath=cSettings.GetString("SavePath", "");

	// Make all menus
	_SetupMenus();

	bToolBarShown = bStatusBarShown = true;

	// Create & attach the button bar
	pcToolBar = new ToolBar( Rect(), "button_bar");
	AddChild( pcToolBar );

	// Attach the buttons to the button bar
	pcImageFileNew = new ImageButton( Rect(),  "appwindow_filenew", MSG_MENU_FILE_NEW, new Message( M_BUT_FILE_NEW ), GetStockIcon(STOCK_NEW, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageFileNew, ToolBar::TB_FIXED_WIDTH );

	pcImageFileOpen = new ImageButton( Rect(),  "appwindow_fileopen", MSG_MENU_FILE_OPEN, new Message( M_BUT_FILE_OPEN ), GetStockIcon(STOCK_OPEN, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageFileOpen, ToolBar::TB_FIXED_WIDTH );

	pcImageFileSave = new ImageButton( Rect(),  "appwindow_filesave", MSG_MENU_FILE_SAVE, new Message(M_BUT_FILE_SAVE), GetStockIcon(STOCK_SAVE, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageFileSave, ToolBar::TB_FIXED_WIDTH );

	pcImageEditCut = new ImageButton( Rect(),  "appwindow_editcut", MSG_MENU_EDIT_CUT, new Message(M_BUT_EDIT_CUT), GetStockIcon(STOCK_CUT, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageEditCut, ToolBar::TB_FIXED_WIDTH );

	pcImageEditCopy = new ImageButton( Rect(),  "appwindow_editcopy", MSG_MENU_EDIT_COPY, new Message(M_BUT_EDIT_COPY), GetStockIcon(STOCK_COPY, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );	
	pcToolBar->AddChild( pcImageEditCopy, ToolBar::TB_FIXED_WIDTH );

	pcImageEditPaste = new ImageButton( Rect(),  "appwindow_editpaste", MSG_MENU_EDIT_PASTE, new Message(M_BUT_EDIT_PASTE), GetStockIcon(STOCK_PASTE, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );	
	pcToolBar->AddChild( pcImageEditPaste, ToolBar::TB_FIXED_WIDTH );

	pcImageFindFind = new ImageButton( Rect(),  "appwindow_find", MSG_MENU_FIND_FIND, new Message(M_BUT_FIND_FIND), GetStockIcon(STOCK_SEARCH, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );	
	pcToolBar->AddChild( pcImageFindFind, ToolBar::TB_FIXED_WIDTH );

	pcImageEditUndo = new ImageButton( Rect(),  "appwindow_redo", MSG_MENU_EDIT_REDO, new Message(M_BUT_EDIT_REDO), GetStockIcon(STOCK_REDO, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageEditUndo, ToolBar::TB_FIXED_WIDTH );

	pcImageEditRedo = new ImageButton( Rect(),  "appwindow_undo", MSG_MENU_EDIT_UNDO, new Message(M_BUT_EDIT_UNDO), GetStockIcon(STOCK_UNDO, STOCK_SIZE_TOOLBAR), ImageButton::IB_TEXT_BOTTOM, true, true, true );
	pcToolBar->AddChild( pcImageEditRedo, ToolBar::TB_FIXED_WIDTH );

	// Create & attach TabView
	pcMyTabView = new MyTabView( Rect(), this );
	pcMyTabView->SetMessage( new Message( M_INVOKED_TAB_CHANGED ) );
	AddChild( pcMyTabView );

	// Create the status bar
	pcStatusBar = new StatusBar( Rect(), "appwindow_status_bar" );
	pcStatusBar->AddPanel( "message", "" );
	AddChild( pcStatusBar );

	// Set the window title etc.
	SetTitle( AEDIT_RELEASE_STRING );
	SetSizeLimits( Point( 300, 250 ), Point( 4096, 4096 ) );

	// Set pointers to a well defined value
	pcCurrentBuffer = NULL;
	pcFindDialog = NULL;
	pcReplaceDialog = NULL;
	pcGotoDialog = NULL;
	pcAboutDialog = NULL;
	pcFontRequester = NULL;
	pcCurrentDialog = NULL;

	// Set welcome message
	SetStatus( "%s", MSG_STATUSBAR_WELCOME.c_str() );

	// Update menu items
	UpdateMenuItemStatus();

	// Set an application icon for Dock
	Resources cRes( this_image() );
	ResStream* pcStream = cRes.GetResourceStream( "icon48x48.png" );
	BitmapImage cIcon( pcStream );
	delete pcStream;
	SetIcon( cIcon.LockBitmap() );

	// Set up view
	pcViewToolbar->SetChecked( cSettings.GetBool( "Toolbar", true ) );
	pcViewStatusbar->SetChecked( cSettings.GetBool( "Statusbar", true ) );
	pcViewTabShow->SetChecked( cSettings.GetBool( "ShowTab", false ) );
	pcViewTabHide->SetChecked( cSettings.GetBool( "HideTab", false ) );
	pcViewTabAutomatic->SetChecked( cSettings.GetBool( "AutoTab", true ) );

	_SetTabs();

	// Fix layout by setting the position of the window
	Rect cWinSize = cSettings.GetRect( "WindowPos", Rect( 101, 125, 700, 500 ) );
	ResizeTo( cWinSize.Width(), cWinSize.Height() );
	MoveTo( cWinSize.left, cWinSize.top );
	_Layout();
}

AEditWindow::~AEditWindow()
{
	delete( pcFindDialog );
	delete( pcReplaceDialog );
	delete( pcGotoDialog );
}

void AEditWindow :: FrameSized( const Point& cDelta )
{
	Window::FrameSized( cDelta );
	_Layout();
}

// A requester only hides itself when it is done
static void _CloseRequester( Message* pcMessage )
{
	FileRequester* pcRequester;

	if( pcMessage->FindPointer( "source", (void**)&pcRequester ) == 0 )
		pcRequester->Close();
}

void AEditWindow::HandleMessage(Message* pcMessage)
{
	switch(pcMessage->GetCode())	//Get the message code from the message
	{
		case M_MENU_APP_QUIT:
		{
			OkToQuit();
			break;
		}

		case M_MENU_APP_ABOUT:
		{
			// Create dialog if it doesnt exists
			if( pcAboutDialog == NULL )
				pcAboutDialog=new AboutDialog();

			UpdateMenuItemStatus();

			pcAboutDialog->Raise();

			break;
		}

		case M_MENU_FILE_NEW:
		case M_BUT_FILE_NEW:
		{		
			CreateNewBuffer();
			
			break;
		}

		case M_MENU_FILE_OPEN:
		case M_BUT_FILE_OPEN:
		{
			// Create fileselector
			FileRequester* pcRequester = new FileRequester( FileRequester::LOAD_REQ, new Messenger( this ), LatestOpenPath );
			pcRequester->CenterInWindow( this );
			pcRequester->Show();
			pcRequester->MakeFocus();
			break;
		}

		case M_LOAD_REQUESTED:
		{
			const char* pzFPath;

			_CloseRequester( pcMessage );

			// Open each file that was selected, and remember the path
			for( int n = 0; pcMessage->FindString( "file/path", &pzFPath, n ) == 0; n++ )
			{
				Load( pzFPath );
				LatestOpenPath = pzFPath;
			}

			// Update menu items
			UpdateMenuItemStatus();

			break;
		}

		case M_FILE_REQUESTER_CANCELED:
		{
			_CloseRequester( pcMessage );
			break;
		}

		case M_MENU_FILE_CLOSE:
		{
			if(pcFileClose->IsEnabled())
			{
				// check if closing buffer needs to be saved first
				if(pcCurrentBuffer->NeedToSave())
				{
					pcCloseAlert=new Alert(MSG_ALERT_CLOSE_FILE_TITLE, MSG_ALERT_CLOSE_FILE_BODY, Alert::ALERT_WARNING, MSG_ALERT_CLOSE_FILE_YES.c_str(), MSG_ALERT_CLOSE_FILE_NO.c_str(), MSG_ALERT_CLOSE_FILE_CANCEL.c_str(), NULL);
					pcCloseAlert->CenterInWindow(this);
					pcCloseAlert->Go(new Invoker(new Message(M_INVOKED_CLOSE_ALERT), this));
				}
				else // If the buffer doesnt need to be save just delete the buffer
				{
					SetStatus( MSG_STATUSBAR_CLOSED_FILE.c_str(), pcCurrentBuffer->GetRealName().c_str() );
					delete pcCurrentBuffer;
			   	}

				// Update menu items
				UpdateMenuItemStatus();

			}
			break;
		}

		case M_MENU_FILE_SAVE:
		case M_BUT_FILE_SAVE:
		{
			if(pcFileSave->IsEnabled())
			{
				// A new file has no name yet
				if( !pcCurrentBuffer->HasName() )
					_AskForName( M_SAVE_REQUESTED );
				else if(pcCurrentBuffer->Save())
				{
					SetStatus( MSG_STATUSBAR_SAVED_FILE.c_str(), pcCurrentBuffer->GetRealName().c_str() );
				}
				else
					_SaveFailed();
		
				// Update menu items
				UpdateMenuItemStatus();
				
			}
			break;
		}

		case M_MENU_FILE_SAVE_AS:
		{
			if(pcFileSaveAs->IsEnabled())
				_AskForName( M_SAVE_REQUESTED );
			break;
		}

		case M_SAVE_REQUESTED:
		{
			const char* pzFPath;

			_CloseRequester( pcMessage );

			if(pcMessage->FindString("file/path",&pzFPath) == 0)
			{
				if(pcCurrentBuffer!=NULL)
				{
					if(pcCurrentBuffer->SaveAs(pzFPath))
					{
						SetStatus( MSG_STATUSBAR_SAVED_FILE.c_str(), pcCurrentBuffer->GetRealName().c_str() );
					}
					else
						_SaveFailed();
				}

				// Update menu items
				UpdateMenuItemStatus();

				// Remember path
				LatestSavePath=String(pzFPath);
			}

			break;
		}

		case M_MENU_FILE_SAVE_ALL:
		{
			if( pcFileSaveAll->IsEnabled() && !SaveAllBuffers() )
				_SaveFailed();
			break;
		}
		case M_MENU_FILE_NEXT_TAB:
		{
			if(pcFileNextTab->IsEnabled())
			{
				// Get current selected tab
				int iCurr=pcMyTabView->GetSelection();
	
				// Calc next selection. If we have reach the end of the tab list we start over
				if(iCurr<pcMyTabView->GetTabCount()-1)
					iCurr++;
				else
					iCurr=0;

				// Set new buffer
				pcMyTabView->SetSelection(iCurr);
			}	
			break;
		}

		case M_MENU_FILE_PREV_TAB:
		{
			if(pcFilePrevTab->IsEnabled())
			{
				// Get current selected tab
				int iCurr=pcMyTabView->GetSelection();
	
				// Calc next selection. If we have reach the end of the tab list we start over
				if(iCurr>0)
					iCurr--;
				else
					iCurr=pcMyTabView->GetTabCount()-1;

				// Set new buffer
				pcMyTabView->SetSelection(iCurr);
			}	
			break;
		}

		case M_MENU_EDIT_CUT:
		case M_BUT_EDIT_CUT:
		{
			if(pcEditCut->IsEnabled())
				pcCurrentBuffer->Cut();
			break;
		}

		case M_MENU_EDIT_COPY:
		case M_BUT_EDIT_COPY:
		{
			if(pcEditCopy->IsEnabled())
				pcCurrentBuffer->Copy();
			break;
		}

		case M_MENU_EDIT_PASTE:
		case M_BUT_EDIT_PASTE:
		{
			if(pcEditPaste->IsEnabled())
				pcCurrentBuffer->Paste();
			break;
		}

		case M_MENU_EDIT_SELECT_ALL:
		{
			if(pcEditSelectAll->IsEnabled())
				pcCurrentBuffer->SelectAll();
			break;
		}

		case M_MENU_EDIT_UNDO:
		case M_BUT_EDIT_UNDO:
		{
			if(pcEditUndo->IsEnabled())
				pcCurrentBuffer->Undo();
			break;
		}

		case M_MENU_EDIT_REDO:
		case M_BUT_EDIT_REDO:
		{
			if(pcEditRedo->IsEnabled())
				pcCurrentBuffer->Redo();
			break;
		}

		case M_MENU_VIEW_TOOLBAR:
			_Layout();
			break;
		case M_MENU_VIEW_STATUSBAR:
			_Layout();
			break;
		case M_MENU_VIEW_TABSHOW:
		case M_MENU_VIEW_TABHIDE:
		case M_MENU_VIEW_TABAUTO:
			pcViewTabShow->SetChecked( pcMessage->GetCode() == M_MENU_VIEW_TABSHOW );
			pcViewTabHide->SetChecked( pcMessage->GetCode() == M_MENU_VIEW_TABHIDE );
			pcViewTabAutomatic->SetChecked( pcMessage->GetCode() == M_MENU_VIEW_TABAUTO );
			_SetTabs();
			break;
		case M_MENU_VIEW_SETFONT:
		{
			if( pcFontRequester == NULL )
				pcFontRequester = new FontRequester( new Messenger(this), true);

			pcFontRequester->CenterInWindow( this );
			if( pcFontRequester->IsVisible() )
				pcFontRequester->Show( false );
			pcFontRequester->Show();
			pcFontRequester->MakeFocus();
			break;
		}
		case M_FONT_REQUESTED:
		{
			Font* f = new Font();
			if( pcMessage->FindObject( "font", *f ) == 0 )
			{
				if( pcCurrentBuffer != NULL )
					pcCurrentBuffer->SetFont( f );
			}
			f->Release();
			break;
		}

		case M_MENU_FIND_FIND:
		case M_BUT_FIND_FIND:
		{
			// Create dialog if it doesnt exists
			if( pcFindDialog == NULL)
				pcFindDialog = new FindDialog();

			UpdateMenuItemStatus();

			SetDialog( pcFindDialog );
			break;
		}

		case M_MENU_FIND_REPLACE:
		{
			// Create dialog if it doesnt exists
			if( pcReplaceDialog == NULL)
				pcReplaceDialog = new ReplaceDialog();

			UpdateMenuItemStatus();

 			SetDialog( pcReplaceDialog );
			break;
		}

		case M_MENU_FIND_GOTO:
		{
			// Create dialog if it doesnt exists
			if( pcGotoDialog == NULL )
				pcGotoDialog = new GotoDialog();

			UpdateMenuItemStatus();

			SetDialog( pcGotoDialog );
			break;
		}

		case M_MENU_SETTINGS_SAVE_ON_CLOSE:
		{
			break;
		}
		
		case M_MENU_SETTINGS_SAVE_NOW:
		{
			cSettings.SetBool("SaveOnExit", ((CheckMenu*)pcSettingsSaveOnClose)->IsChecked());
			cSettings.SetRect("WindowPos", GetFrame());

			cSettings.Save();
			break;
		}

		case M_MENU_SETTINGS_RESET:
		{
			Rect cWinSize(100, 125, 100+600, 125+375);
			ResizeTo(cWinSize.Width(),cWinSize.Height());
			MoveTo(cWinSize.left,cWinSize.top);
			cSettings.SetRect("WindowPos", cWinSize);
			((CheckMenu*)pcSettingsSaveOnClose)->SetChecked(true);			
			LatestOpenPath="";
			LatestSavePath="";

			break;
		}
		
		case M_EDITOR_INVOKED:
		{
			int32_t nEvent;
			
			if(pcMessage->FindInt32("events", &nEvent)==0)
			{
				if(pcCurrentBuffer!=NULL)
					pcCurrentBuffer->Invoked(nEvent);
			}

			break;
		}

		case M_INVOKED_TAB_CHANGED:  // User has changed the tab. Update pointer to current buffer
		{
			// The message may come after the last tab was closed
			if( pcMyTabView->GetTabCount() == 0 )
				break;

			// Make this page the current one
			SetCurrentTab( pcMyTabView->GetSelection() );

			// Set cursor position
			pcCurrentBuffer->Invoked(TextView::EI_CURSOR_MOVED);

			// Set focus on this buffer
			pcCurrentBuffer->MakeFocus();

			// Update menu items
			UpdateMenuItemStatus();

			break;
		}

		case M_INVOKED_CLOSE_ALERT:   // The alert created in M_MENU_FILE_CLOSE
		{
			int32_t nSelection;

			if( pcMessage->FindInt32("which", &nSelection) || pcCurrentBuffer == NULL )
				break;
			
			switch(nSelection)	
			{
				case 0:  // User wants to save it
					// Trying to save
					if(!pcCurrentBuffer->Save())
					{
						_AskForName( M_INVOKED_SAVEAS_ALERT );
					}
					else
					{
						// Delete the buffer (in the destructor the new current buffer will be set)
						SetStatus( MSG_STATUSBAR_FILE_CLOSED_AND_SAVED.c_str(), pcCurrentBuffer->GetRealName().c_str() );
						delete pcCurrentBuffer;

						// Update menu items
						UpdateMenuItemStatus();
					}
					break;
				case 1:  // User doesnt want to save it
					{					
						SetStatus( MSG_STATUSBAR_FILE_CLOSED_AND_NOT_SAVED.c_str(), pcCurrentBuffer->GetRealName().c_str() );

						// Delete the buffer (in the destructor the new current buffer will be set)
						delete pcCurrentBuffer;
						// Update menu items
						UpdateMenuItemStatus();
					break;
					}
				default: // User cancels the operation
					break;
			}

			break;
		}

		case M_INVOKED_SAVEAS_ALERT:   // Created in M_INVOKED_CLOSE_ALERT by pcSaveAsRequester
		{
			const char* pzFPath;

			_CloseRequester( pcMessage );

			if(pcMessage->FindString("file/path",&pzFPath) == 0)
			{
				if(pcCurrentBuffer!=NULL)
				{
					if(pcCurrentBuffer->SaveAs(pzFPath))
					{
						SetStatus( MSG_STATUSBAR_FILE_CLOSED_AND_SAVED.c_str(), pcCurrentBuffer->GetRealName().c_str() );
						delete pcCurrentBuffer;

						// Update menu items
						UpdateMenuItemStatus();
					}
					else
						_SaveFailed();
				}
			}

			break;
		}

		case M_INVOKED_QUIT_ALERT: // Check if the user is sure to quit
		{
			int32_t nSelection;

			if(pcMessage->FindInt32("which", &nSelection))
				break;
					
			if(nSelection==0)	
			{
				if(((CheckMenu*)pcSettingsSaveOnClose)->IsChecked())
				{

					cSettings.SetBool("SaveOnExit", true);
					cSettings.SetRect("WindowPos", GetFrame());
					cSettings.SetString("LoadPath", LatestOpenPath);
					cSettings.SetString("SavePath", LatestSavePath);
					cSettings.SetBool("Toolbar", pcViewToolbar->IsChecked() );
					cSettings.SetBool("Statusbar", pcViewStatusbar->IsChecked() );
					cSettings.SetBool("ShowTab", pcViewTabShow->IsChecked() );
					cSettings.SetBool("HideTab", pcViewTabHide->IsChecked() );
					cSettings.SetBool("AutoTab", pcViewTabAutomatic->IsChecked() );
					cSettings.Save();
				}			

				Application::GetInstance()->PostMessage(M_QUIT);
			}
			break;
		}


		default:
		{
			Window::HandleMessage(pcMessage);
			break;
		}
	}
}

bool AEditWindow::OkToQuit(void)
{
	if(AnyBufferNeedsToBeSaved()) // If yes display nice alert
	{
		pcQuitAlert=new Alert(MSG_ALERT_QUIT_TITLE, MSG_ALERT_QUIT_BODY , Alert::ALERT_QUESTION, 0x00, MSG_ALERT_QUIT_YES.c_str(), MSG_ALERT_QUIT_NO.c_str(), NULL);
		pcQuitAlert->CenterInWindow(this);
		pcQuitAlert->Go(new Invoker(new Message(M_INVOKED_QUIT_ALERT), this));
	}
	else  // if not send a message that application can be closed 
	{     // (same message as if the user press "yes" on the above alert)
		Message *msg=new Message(M_INVOKED_QUIT_ALERT);
		msg->AddInt32("which", 0);
		this->PostMessage(msg, this);
	}

	return (false);
}

void AEditWindow::UpdateMenuItemStatus(void)
{
	pcFileClose->SetEnable(pcCurrentBuffer!=NULL);
	pcFileSave->SetEnable(pcCurrentBuffer!=NULL);
	pcFileSaveAs->SetEnable(pcCurrentBuffer!=NULL);
	pcFileSaveAll->SetEnable(MenuItemSaveAllShallBeActive());
	pcEditUndo->SetEnable(pcCurrentBuffer!=NULL);
	pcEditRedo->SetEnable(pcCurrentBuffer!=NULL);
	pcEditCut->SetEnable(pcCurrentBuffer!=NULL);
	pcEditCopy->SetEnable(pcCurrentBuffer!=NULL);
	pcEditPaste->SetEnable(pcCurrentBuffer!=NULL);
	pcEditSelectAll->SetEnable(pcCurrentBuffer!=NULL);

	// Check if the menuitem "save" shall be enabled. It should only be
    // enable if the buffer has been modified since last saved
	if(pcCurrentBuffer!=NULL && !pcCurrentBuffer->NeedToSave())
		pcFileSave->SetEnable(false);

	// Set also enable/disable for the find, replace and goto dialogs
	if(pcFindDialog!=NULL)
		pcFindDialog->SetEnable(pcCurrentBuffer!=NULL);	
	if(pcReplaceDialog!=NULL)
		pcReplaceDialog->SetEnable(pcCurrentBuffer!=NULL);	
	if(pcGotoDialog!=NULL)
		pcGotoDialog->SetEnable(pcCurrentBuffer!=NULL);	

	_SetTabs();

	// Check how many tabs we have. You dont need to switch if you have 0 or 1 tab only
	pcFileNextTab->SetEnable(pcMyTabView->GetTabCount()>1);
	pcFilePrevTab->SetEnable(pcMyTabView->GetTabCount()>1);

	// Check button bar
	pcImageFileSave->SetEnable( pcFileSave->IsEnabled() );
	pcImageEditCopy->SetEnable( pcEditCopy->IsEnabled() );
	pcImageEditCut->SetEnable( pcEditCut->IsEnabled() );
	pcImageEditPaste->SetEnable( pcEditPaste->IsEnabled() );
	pcImageEditUndo->SetEnable( pcEditUndo->IsEnabled() );
	pcImageEditRedo->SetEnable( pcEditRedo->IsEnabled() );
}

void AEditWindow::CreateNewBuffer(void)
{
	// Create the new buffer
	Buffer *buf=new Buffer(this ,NULL ,NULL);

	// Attach new buffer to tabview
	int iSel=pcMyTabView->AppendTab(buf->GetTabNameOfBuffer(), buf->GetEditView());

	// Make this page the current one
	pcMyTabView->SetSelection(iSel, false);

	// Set status bar
	SetStatus( MSG_STATUSBAR_NEW_FILE_CREATED.c_str(), pcCurrentBuffer->GetRealName().c_str() );

	// Update menu items
	UpdateMenuItemStatus();

	// And set focus
	buf->MakeFocus();
}

// Drag and dropping
void AEditWindow::DragAndDrop(Message* pcData)
{
	int i=0;
	const char* pzFPath;
	
	while(pcData->FindString("file/path",&pzFPath, i)==0)
	{
		Load(pzFPath);
		i++;
	}
}



// Private methods
void AEditWindow::Load( const char* pzFileName )
{
	struct stat sFileStat;
	std::string cText;

	// Check if this file is already opened
	int r=CheckIfAlreadyOpened(std::string(pzFileName));

	if(r!=-1)
	{
		// Set the tab	
		pcMyTabView->SetSelection(r);
		return;
	}

	bool bExists = stat( pzFileName, &sFileStat ) == 0;

	if( bExists )
	{
		if( !S_ISREG( sFileStat.st_mode ) )
		{
			_OpenFailed( pzFileName, MSG_ALERT_FILE_OPEN_NO_TEXT.c_str() );
			return;
		}

		FILE* hFile = fopen( pzFileName, "r" );

		if( hFile == NULL )
		{
			_OpenFailed( pzFileName, strerror( errno ) );
			return;
		}

		char zBlock[8192];
		size_t nRead;

		cText.reserve( sFileStat.st_size );
		while( ( nRead = fread( zBlock, 1, sizeof( zBlock ), hFile ) ) > 0 )
			cText.append( zBlock, nRead );

		bool bError = ferror( hFile );
		fclose( hFile );

		// A text has no zero bytes: the rest would be lost when it is saved
		if( bError || cText.find( '\0' ) != std::string::npos )
		{
			_OpenFailed( pzFileName, bError ? strerror( EIO ) : MSG_ALERT_FILE_OPEN_NO_TEXT.c_str() );
			return;
		}
	}
	else if( errno != ENOENT )
	{
		_OpenFailed( pzFileName, strerror( errno ) );
		return;
	}

	// A file that is not there is a new one with this name
	Buffer *buf=new Buffer(this, pzFileName, bExists ? &cText : NULL);

	// Attach new buffer to tabview
	int iSel=pcMyTabView->AppendTab(buf->GetTabNameOfBuffer(), buf->GetEditView());

	// Make this page the current one. Dont send a message as it will screw up the status message
	pcMyTabView->SetSelection(iSel, false);

	// since the file has been loaded we can set the ContentChanged flag to false
	buf->ContentChanged(false);

	// Set status bar
	SetStatus( bExists ? MSG_STATUSBAR_FILE_LOADED_OK.c_str() : MSG_STATUSBAR_NEW_FILE_CREATED.c_str(), pzFileName );

	// Update menu items
	UpdateMenuItemStatus();

	// Make focus
	buf->MakeFocus();
}

// Ask for the name to save the buffer with, which comes in a message nCode
void AEditWindow::_AskForName( uint32_t nCode )
{
	String cPath = pcCurrentBuffer->HasName() ? String( pcCurrentBuffer->GetRealName() ) : LatestSavePath;
	FileRequester* pcRequester = new FileRequester( FileRequester::SAVE_REQ, new Messenger( this ), cPath,
		FileRequester::NODE_FILE, false, new Message( nCode ) );

	pcRequester->CenterInWindow( this );
	pcRequester->Show();
	pcRequester->MakeFocus();
}

void AEditWindow::_SaveFailed()
{
	// Closing the file that could not be written changes it
	String cReason = strerror( errno );
	String cText;

	cText.Format( MSG_ALERT_SAVE_FILE_BODY.c_str(), pcCurrentBuffer->GetRealName().c_str() );
	SetStatus( "%s", cText.c_str() );
	cText += String( "\n" ) + cReason;

	Alert* pcAlert = new Alert( MSG_ALERT_SAVE_FILE_TITLE, cText, Alert::ALERT_WARNING, 0x00, MSG_ALERT_SAVE_FILE_OK.c_str(), NULL );
	pcAlert->CenterInWindow( this );
	pcAlert->Go( new Invoker() );
}

void AEditWindow::_OpenFailed( const char* pzFileName, const char* pzReason )
{
	String cText;

	cText.Format( MSG_STATUSBAR_FILE_UNABLE_TO_OPEN.c_str(), pzFileName );
	SetStatus( "%s", cText.c_str() );
	cText += String( "\n" ) + pzReason;

	Alert* pcAlert = new Alert( MSG_ALERT_FILE_OPEN_TITLE, cText, Alert::ALERT_WARNING, 0x00, MSG_ALERT_FILE_OPEN_OK.c_str(), NULL );
	pcAlert->CenterInWindow( this );
	pcAlert->Go( new Invoker() );
}

// Automatic tabs are there when there is something to choose from
void AEditWindow::_SetTabs()
{
	pcMyTabView->ShowTabs( pcViewTabShow->IsChecked() || ( pcViewTabAutomatic->IsChecked() && pcMyTabView->GetTabCount() > 1 ) );
}

void AEditWindow::SetStatus( const char* pzFormat, ... )
{
	String f;
	va_list sArgList;

	va_start( sArgList, pzFormat );
	f.Format( pzFormat, sArgList );
	va_end( sArgList );

	pcStatusBar->SetText( "message", f );
}

void AEditWindow :: SetDialog( Dialog* dialog )
{
	if( pcCurrentDialog != NULL )
	{
		pcCurrentDialog->Close();
		RemoveChild( pcCurrentDialog );
		pcCurrentDialog	= NULL;
	}

	if( dialog != NULL )
	{
		pcCurrentDialog = dialog;
		AddChild( pcCurrentDialog );
		pcCurrentDialog->Init();
	}

	_Layout();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
//
// P R I V A T E
//
///////////////////////////////////////////////////////////////////////////////////////////////////

void AEditWindow :: _Layout()
{
	Rect cFrame = GetBounds();

	// Before the window is shown none of them is visible, so IsVisible() does not tell
	if( bToolBarShown != pcViewToolbar->IsChecked() )
	{
		bToolBarShown = !bToolBarShown;
		pcToolBar->Show( bToolBarShown );
	}
	if( bStatusBarShown != pcViewStatusbar->IsChecked() )
	{
		bStatusBarShown = !bStatusBarShown;
		pcStatusBar->Show( bStatusBarShown );
	}

	// Set up menu
	Point menu = pcMenuBar->GetPreferredSize( false );
	Rect menu_frame( cFrame.left, cFrame.top, cFrame.right, cFrame.top + menu.y );
	pcMenuBar->SetFrame( menu_frame );

	cFrame.top = menu_frame.bottom + 2;

	// Toolbar
	if( bToolBarShown )
	{
		Point toolbar = pcToolBar->GetPreferredSize( false );
		Rect toolbar_frame( cFrame.left, cFrame.top, cFrame.right, cFrame.top + toolbar.y );
		pcToolBar->SetFrame( toolbar_frame );
		cFrame.top = toolbar_frame.bottom + 2;
	}

	// Statusbar
	if( bStatusBarShown )
	{
		Point statusbar = pcStatusBar->GetPreferredSize( false );
		Rect statusbar_frame( cFrame.left, cFrame.bottom - statusbar.y, cFrame.right, cFrame.bottom );
		pcStatusBar->SetFrame( statusbar_frame );

		cFrame.bottom = statusbar_frame.top;
	}

	// Current dialog
	if( pcCurrentDialog != NULL )
	{
		Point dialog = pcCurrentDialog->GetPreferredSize( false );
		Rect dialog_frame( cFrame.left, cFrame.bottom - dialog.y, cFrame.right, cFrame.bottom );
		pcCurrentDialog->SetFrame( dialog_frame );

		cFrame.bottom = dialog_frame.top;
	}

	// Tabview
	pcMyTabView->SetFrame( cFrame );
}

void AEditWindow::_SetupMenus()
{
	Rect cMenuFrame = GetBounds();
    Rect cMainFrame = cMenuFrame;
    cMenuFrame.bottom = 18;
	pcMenuBar=new Menu(cMenuFrame, "main_menu", ITEMS_IN_ROW, CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT | CF_FOLLOW_TOP);

	// Create the menus
	pcAppMenu=new Menu(Rect(),MSG_MENU_APPLICATION,ITEMS_IN_COLUMN);
	pcAppMenu->AddItem(MSG_MENU_APPLICATION_QUIT,new Message(M_MENU_APP_QUIT), "Ctrl+Q", GetStockIcon(STOCK_EXIT, STOCK_SIZE_MENUITEM));
	pcAppMenu->AddItem(new MenuSeparator());
	pcAppMenu->AddItem(MSG_MENU_APPLICATION_ABOUT,new Message(M_MENU_APP_ABOUT));

	pcFileMenu=new Menu(Rect(),MSG_MENU_FILE,ITEMS_IN_COLUMN);
	pcFileNew=new MenuItem(MSG_MENU_FILE_NEW,new Message(M_MENU_FILE_NEW), "Ctrl+N", GetStockIcon(STOCK_NEW, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFileNew);
	pcFileMenu->AddItem(new MenuSeparator());
	pcFileOpen=new MenuItem(MSG_MENU_FILE_OPEN,new Message(M_MENU_FILE_OPEN), "Ctrl+O", GetStockIcon(STOCK_OPEN, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFileOpen);
	pcFileMenu->AddItem(new MenuSeparator());
	pcFileClose=new MenuItem(MSG_MENU_FILE_CLOSE,new Message(M_MENU_FILE_CLOSE), "Ctrl+W");
	pcFileMenu->AddItem(pcFileClose);
	pcFileSave=new MenuItem(MSG_MENU_FILE_SAVE,new Message(M_MENU_FILE_SAVE), "Ctrl+S", GetStockIcon(STOCK_SAVE, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFileSave);
	pcFileSaveAs=new MenuItem(MSG_MENU_FILE_SAVE_AS,new Message(M_MENU_FILE_SAVE_AS), "", GetStockIcon(STOCK_SAVE_AS, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFileSaveAs);
	pcFileSaveAll=new MenuItem(MSG_MENU_FILE_SAVE_ALL,new Message(M_MENU_FILE_SAVE_ALL), "Ctrl+L");
	pcFileMenu->AddItem(pcFileSaveAll);
	pcFileMenu->AddItem(new MenuSeparator());
	pcFileNextTab=new MenuItem(MSG_MENU_FILE_NEXT_FILE,new Message(M_MENU_FILE_NEXT_TAB), "Ctrl+.", GetStockIcon(STOCK_RIGHT_ARROW, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFileNextTab);
	pcFilePrevTab=new MenuItem(MSG_MENU_FILE_PREVIOUS_FILE,new Message(M_MENU_FILE_PREV_TAB), "Ctrl+,", GetStockIcon(STOCK_LEFT_ARROW, STOCK_SIZE_MENUITEM));
	pcFileMenu->AddItem(pcFilePrevTab);

	pcEditMenu=new Menu(Rect(),MSG_MENU_EDIT,ITEMS_IN_COLUMN);
	pcEditCut=new MenuItem(MSG_MENU_EDIT_CUT,new Message(M_MENU_EDIT_CUT), "Ctrl+X", GetStockIcon(STOCK_CUT, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditCut);
	pcEditCopy=new MenuItem(MSG_MENU_EDIT_COPY,new Message(M_MENU_EDIT_COPY), "Ctrl+C", GetStockIcon(STOCK_COPY, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditCopy);
	pcEditPaste=new MenuItem(MSG_MENU_EDIT_PASTE,new Message(M_MENU_EDIT_PASTE), "Ctrl+V", GetStockIcon(STOCK_PASTE, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditPaste);
	pcEditMenu->AddItem(new MenuSeparator());
	pcEditSelectAll=new MenuItem(MSG_MENU_EDIT_SELECT_ALL,new Message(M_MENU_EDIT_SELECT_ALL), "Ctrl+A", GetStockIcon(STOCK_SELECT_ALL, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditSelectAll);
	pcEditMenu->AddItem(new MenuSeparator());
	pcEditUndo=new MenuItem(MSG_MENU_EDIT_UNDO,new Message(M_MENU_EDIT_UNDO), "Ctrl+Z", GetStockIcon(STOCK_UNDO, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditUndo);
	pcEditRedo=new MenuItem(MSG_MENU_EDIT_REDO,new Message(M_MENU_EDIT_REDO), "", GetStockIcon(STOCK_REDO, STOCK_SIZE_MENUITEM));
	pcEditMenu->AddItem(pcEditRedo);

	// Tab view submenu
	pcTabsMenu = new Menu( Rect(), MSG_MENU_VIEW_TABS, ITEMS_IN_COLUMN );
	pcViewTabShow = new CheckMenu( MSG_MENU_VIEW_SHOW, new Message( M_MENU_VIEW_TABSHOW ) );
	pcViewTabShow->SetChecked( false );
	pcTabsMenu->AddItem( pcViewTabShow );
	pcViewTabHide = new CheckMenu( MSG_MENU_VIEW_HIDE, new Message( M_MENU_VIEW_TABHIDE ) );
	pcViewTabHide->SetChecked( false );
	pcTabsMenu->AddItem( pcViewTabHide );
	pcTabsMenu->AddItem( new MenuSeparator() );
	pcViewTabAutomatic = new CheckMenu( MSG_MENU_VIEW_AUTO, new Message( M_MENU_VIEW_TABAUTO ) );
	pcViewTabAutomatic->SetChecked( true );
	pcTabsMenu->AddItem( pcViewTabAutomatic );

	// Create the view menu
	pcViewMenu = new Menu( Rect(), MSG_MENU_VIEW_VIEW, ITEMS_IN_COLUMN );
	pcViewToolbar = new CheckMenu( MSG_MENU_VIEW_TOOLBAR, new Message( M_MENU_VIEW_TOOLBAR ), "" );
	pcViewToolbar->SetChecked( true );
	pcViewMenu->AddItem( pcViewToolbar );
	pcViewMenu->AddItem( pcTabsMenu );
	pcViewStatusbar = new CheckMenu( MSG_MENU_VIEW_STATUSBAR, new Message( M_MENU_VIEW_STATUSBAR ), "" );
	pcViewStatusbar->SetChecked( true );
	pcViewMenu->AddItem( pcViewStatusbar );
	pcViewMenu->AddItem( new MenuSeparator() );
	pcViewFont = new MenuItem( MSG_MENU_VIEW_SETFONT, new Message( M_MENU_VIEW_SETFONT ), "", GetStockIcon(STOCK_FONT, STOCK_SIZE_MENUITEM) );
	pcViewMenu->AddItem( pcViewFont );

	// Find menu
	pcFindMenu=new Menu(Rect(),MSG_MENU_FIND,ITEMS_IN_COLUMN);
	pcFindMenu->AddItem(MSG_MENU_FIND_FIND,new Message(M_MENU_FIND_FIND), "Ctrl+F", GetStockIcon(STOCK_SEARCH, STOCK_SIZE_MENUITEM));
	pcFindMenu->AddItem(MSG_MENU_FIND_REPLACE,new Message(M_MENU_FIND_REPLACE), "Ctrl+R", GetStockIcon(STOCK_SEARCH_REPLACE, STOCK_SIZE_MENUITEM));
	pcFindMenu->AddItem(new MenuSeparator());
	pcFindMenu->AddItem(MSG_MENU_FIND_GOTO_LINE,new Message(M_MENU_FIND_GOTO), "Ctrl+G", GetStockIcon(STOCK_JUMP_TO, STOCK_SIZE_MENUITEM));

	// Create the Settings menu
	pcSettingsMenu=new Menu(Rect(0,0,1,1),MSG_MENU_SETTINGS,ITEMS_IN_COLUMN);
	pcSettingsSaveOnClose=new CheckMenu(MSG_MENU_SETTINGS_SAVE_ON_CLOSE,new Message(M_MENU_SETTINGS_SAVE_ON_CLOSE), 
							cSettings.GetBool("SaveOnExit", true));
	pcSettingsMenu->AddItem(pcSettingsSaveOnClose);
	pcSettingsMenu->AddItem(new MenuSeparator());
	pcSettingsMenu->AddItem(MSG_MENU_SETTINGS_SAVE_NOW, new Message(M_MENU_SETTINGS_SAVE_NOW));
	pcSettingsMenu->AddItem(MSG_MENU_SETTINGS_RESET, new Message(M_MENU_SETTINGS_RESET));

	// Attach the menus.  Attach the menu bar to the window
	pcMenuBar->AddItem( pcAppMenu );
	pcMenuBar->AddItem( pcFileMenu );
	pcMenuBar->AddItem( pcEditMenu );
	pcMenuBar->AddItem( pcViewMenu );
	pcMenuBar->AddItem( pcFindMenu );
	pcMenuBar->AddItem( pcSettingsMenu );
	AddChild( pcMenuBar );
	pcMenuBar->SetTargetForItems( this );
}

