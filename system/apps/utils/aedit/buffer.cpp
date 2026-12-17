// AEdit -:-  (C)opyright 2004 - 2006 Jonas Jarvoll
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

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "buffer.h"
#include "messages.h"
#include "editview.h"
#include "version.h"
#include "appwindow.h"
#include "resources/aedit.h"

// Declare some static variables
int Buffer::iEmptyBufferCounter=0;
std::list<Buffer *> Buffer::pcBufferList;
AEditWindow* Buffer::pcTarget=NULL;

Buffer::Buffer(AEditWindow* pcTar, const char* pFileName, std::string* pcText)
{
	// One more new buffer if no specified filename
	if(pFileName==NULL) 
		iEmptyBufferCounter++;

	// Set target
	pcTarget=pcTar;

	// Create EditView for this buffer
	pcEditView=new EditView(Rect(0,0,0,0), pcTar);
	pcEditView->SetTarget(pcTarget);
	pcEditView->SetMultiLine(true);

    // Get Default defined font
	font_properties fp;
	Font::GetDefaultFont(DEFAULT_FONT_FIXED, &fp);
	Font *f=new Font(fp);
	pcEditView->SetFont(f);

	f->Release();

	// Set buffer if we have a buffer. The first line says how they end
	bDosLineEnds = false;
	if(pcText!=NULL)
	{
		size_t nEnd = pcText->find( '\n' );

		if( nEnd != std::string::npos && nEnd > 0 && (*pcText)[nEnd - 1] == '\r' )
		{
			size_t nTo = 0;

			bDosLineEnds = true;
			for( size_t i = 0; i < pcText->size(); i++ )
			{
				if( (*pcText)[i] != '\r' || (*pcText)[i + 1] != '\n' )
					(*pcText)[nTo++] = (*pcText)[i];
			}
			pcText->resize( nTo );
		}
		pcEditView->Set( pcText->c_str(), true );	// no one is told yet
	}

	pcEditView->SetMessage(new Message(M_EDITOR_INVOKED));
	pcEditView->SetEventMask(TextView::EI_CONTENT_CHANGED | TextView::EI_CURSOR_MOVED);

	// Make sure this EditView has the focus
	pcEditView->MakeFocus();

	// Set filename
	if(pFileName==NULL)
		zFilename="";
	else
		zFilename=pFileName;

	// Reset the change flag
	bContentChanged=false;

	// Since this is a new buffer we need to remember the EmptyBufferNumber
	// This number is used to create a nice name of the buffer
	iEmptyBufferNumber=iEmptyBufferCounter;

	// Add this buffer to list of buffers
	pcBufferList.push_back(this);

	// Make this the current one
	MakeCurrent();
}


Buffer::~Buffer()
{
	std::list<Buffer *>::iterator iter;
	int icounter;

	// Is this buffer the current one?
	if(pcTarget->pcCurrentBuffer==this)
		pcTarget->pcCurrentBuffer=NULL;

	// Remove buffer from list
	for(iter=pcBufferList.begin(), icounter=0; iter!=pcBufferList.end(); iter++, icounter++)
	{
		if(*iter==this)
		{
			// remove tab
			pcTarget->pcMyTabView->DeleteTab(icounter);
			// remove buffer from list
			pcBufferList.erase(iter);
			break;
		}
	}
	
	// Set current buffer
	if(pcTarget->pcMyTabView->GetTabCount()>0)
		SetCurrentTab(pcTarget->pcMyTabView->GetSelection());
	else  // No more open document
	{
		// Set the window title etc.
		pcTarget->SetTitle(AEDIT_RELEASE_STRING);
	}
	
	delete pcEditView;
}

// Get real name of buffer (without a asterix)
std::string &Buffer::GetRealName(void)
{
	static std::string zTitle2;
	static char zTitle[32];

	// Check if a filename already exists
	if(zFilename!="")
		return zFilename;

	// Otherwise we create one (this must be done in a nicer way how??)
	sprintf(zTitle, MSG_BUFFER_UNTITLED.c_str(), iEmptyBufferNumber);
	zTitle2=zTitle;

	return zTitle2;
}


// Get the name of the buffer
// Normal cases it will return the path to the file
// if no file exits it will return "Noname"
std::string &Buffer::GetNameOfBuffer(void)
{
	static std::string s;

	if(bContentChanged)
	{
		s="*";
		s+=GetRealName();
		return s;
	}
	else
		return GetRealName();
}

// Gets the filename of the buffer
// Will delete the path from the name
std::string &Buffer::GetTabNameOfBuffer(void)
{
	std::string s;
	static std::string ret;
	unsigned int i;

	s=GetRealName();
	i=s.find_last_of("/");

	// clear string
	ret.assign("");

	// Add a star if the buffer has bene modifed
	if(bContentChanged)
		ret.assign("*");

	// Append the name of the buffer
	if(i==std::string::npos)
		ret.append(s);
	else
		ret.append(s, i+1, s.size());

	return ret;
}


// Make this buffer the current one
void Buffer::MakeCurrent(void)
{
	pcTarget->pcCurrentBuffer=this;

	// Change appwindow title
	std::string zWindowTitle=AEDIT_RELEASE_STRING;
	zWindowTitle+=" : ";
	zWindowTitle+=GetNameOfBuffer();
	pcTarget->SetTitle(zWindowTitle);
}

// Content or cursor changed
void Buffer::Invoked(int32_t nEvent)
{
	// The content in the TextView has been changed
	if(!bContentChanged && (nEvent & TextView::EI_CONTENT_CHANGED))
		ContentChanged(true);

	// Update cursor location
	if(nEvent & TextView::EI_CURSOR_MOVED)
	{
		int x, y;

		// Get the cursor position in the TextView
		pcEditView->GetCursor(&x, &y);

		// We start counting from 1 and not from 0
		x++;
		y++;

		// And then make the StatusBar update
		pcTarget->SetStatus( MSG_BUFFER_CURSOR.c_str(), x, y );
	}

}

// Returns true if buffer has ben modified and there is a proper filename
// for the buffer
// Content has changed
void Buffer::ContentChanged(bool iContent)
{
	std::list<Buffer *>::iterator iter;
	int icounter;

	bContentChanged=iContent;
	
	// Change name of tab by go through list to find matching buffer
	for(iter=pcBufferList.begin(), icounter=0; iter!=pcBufferList.end(); iter++, icounter++)
	{
		if(*iter==this)
			pcTarget->pcMyTabView->SetTabTitle(icounter, GetTabNameOfBuffer());
	}
	
	// Change name of window if it is the current one
	if(pcTarget->pcCurrentBuffer==this)
		MakeCurrent();

	// Also update the "Save" menu
	pcTarget->UpdateMenuItemStatus();
}

// Tries to save the buffer. Returns FALSE is anything wrong
bool Buffer::Save(void)
{
	return SaveAs( zFilename.c_str() );
}

bool Buffer::SaveAs(const char* pFileName)
{
	FILE* hFile = fopen( pFileName, "w" );

	if( hFile == NULL )
		return false;

	const TextView::buffer_type& cLines = pcEditView->GetBuffer();

	for( size_t i = 0; i < cLines.size(); i++ )
	{
		if( i > 0 )
			fputs( bDosLineEnds ? "\r\n" : "\n", hFile );
		fwrite( cLines[i].c_str(), 1, cLines[i].size(), hFile );
	}

	// What did not fit on the disk is known when all has been written
	bool bError = ferror( hFile );
	int nError = errno;

	if( fclose( hFile ) != 0 && !bError )
	{
		bError = true;
		nError = errno;
	}
	if( bError )
	{
		errno = nError;
		return false;
	}

	// Change the name of the buffer
	zFilename = pFileName;

	ContentChanged(false);
	return true;
}

void Buffer::GotoLine(int32_t iLineNo)
{
	pcEditView->SetCursor(0,(iLineNo>0 ? iLineNo-1 : 0),false);
}

// Make sure TextView has the focus
void Buffer::MakeFocus(void)
{
	pcEditView->MakeFocus();
}

void Buffer :: SetFont( Font* font )
{
	pcEditView->SetFont( font );
}

// Changes the font in the TextView
bool Buffer::_Find(const std::string& zText, bool bCaseSensitive, int nColumn, int nLine)
{
	const TextView::buffer_type& cLines = pcEditView->GetBuffer();

	for( ; nLine < (int)cLines.size(); nLine++ )
	{
		nColumn = EditView::Find( cLines[nLine], zText, bCaseSensitive, nColumn );
		if( nColumn != -1 )
		{
			pcEditView->SetCursor( nColumn, nLine, false, false );
			pcEditView->SetCursor( nColumn + zText.size(), nLine, true );
			return true;
		}
		nColumn = 0;
	}
	return false;
}

bool Buffer::FindFirst(const std::string& zText, bool bCaseSensitive)
{
	return _Find( zText, bCaseSensitive, 0, 0 );
}

bool Buffer::FindNext(const std::string& zText, bool bCaseSensitive)
{
	IPoint cStart, cEnd = pcEditView->GetCursor();

	if( pcEditView->GetSelection( &cStart, &cEnd ) && cEnd < cStart )
		cEnd = cStart;
	return _Find( zText, bCaseSensitive, cEnd.x, cEnd.y );
}

bool Buffer::Replace(const std::string& zFText, const std::string& zRText, bool bCaseSensitive)
{
	IPoint cStart, cEnd;

	if( !pcEditView->GetSelection( &cStart, &cEnd ) || cStart.y != cEnd.y )
		return false;
	if( cEnd < cStart )
		std::swap( cStart, cEnd );

	const String& cLine = pcEditView->GetBuffer()[cStart.y];

	if( cEnd.x - cStart.x != (int)zFText.size() || EditView::Find( cLine, zFText, bCaseSensitive, cStart.x ) != cStart.x )
		return false;

	pcEditView->Delete();
	pcEditView->Insert( zRText.c_str() );
	return true;
}

void SetCurrentTab(int iSel)
{
	std::list<Buffer *>::iterator iter;
	int icounter;

	// If we do not have any more buffers

	// Go throught list to find matching buffer
	for(iter=Buffer::pcBufferList.begin(), icounter=0; iter!=Buffer::pcBufferList.end(); iter++, icounter++)
	{
		if(icounter==iSel)
		{
			(*iter)->MakeCurrent();
			return;	
		}
	}
}

// Returns true if any buffer has modified context and therefor needs to be saved
bool AnyBufferNeedsToBeSaved(void)
{
	std::list<Buffer *>::iterator iter;

	// Go throught list to find matching buffer
	for(iter=Buffer::pcBufferList.begin(); iter!=Buffer::pcBufferList.end(); iter++)
	{
		if((*iter)->NeedToSave())
			return true;
	}

	return false;
}

// Returns true if Save All menu item should be active
// true - if there is modified buffers and those has a real filename (ie. not "untitled");
bool MenuItemSaveAllShallBeActive(void)
{
	std::list<Buffer *>::iterator iter;

	// Go throught list to find matching buffer
	for(iter=Buffer::pcBufferList.begin(); iter!=Buffer::pcBufferList.end(); iter++)
	{
		if((*iter)->NeedToSave() && (*iter)->HasName())
			return true;
	}

	return false;
}

// Save all buffers which has been modified and have a real filename
// returns true if successful
bool SaveAllBuffers(void)
{
	std::list<Buffer *>::iterator iter;
	int icounter;

	// Go throught list to find matching buffer
	for(iter=Buffer::pcBufferList.begin(), icounter=0; iter!=Buffer::pcBufferList.end(); iter++, icounter++)
	{
		if((*iter)->NeedToSave() && (*iter)->HasName() && !(*iter)->Save())
		{
			int nError = errno;

			Buffer::pcTarget->pcMyTabView->SetSelection( icounter, false );
			(*iter)->MakeCurrent();
			errno = nError;
			return false;
		}
	}

	return true;
}

// Returns the buffer with the name
int CheckIfAlreadyOpened(std::string name)
{
	int r=0;

	std::list<Buffer *>::iterator iter;

	// Go throught list to find matching buffer
	for(iter=Buffer::pcBufferList.begin(); iter!=Buffer::pcBufferList.end(); iter++, r++)
	{
		if((*iter)->GetRealName()==name)
			return r;
	}

	// Buffer was not found
	return -1;
}
