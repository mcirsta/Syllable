//  AEdit -:-  (C)opyright 2000-2002 Kristian Van Der Vliet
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

#include <strings.h>

#include "editview.h"
#include "messages.h"

#include <util/message.h>

#include <gui/textview.h>
#include "appwindow.h"
#include "resources/aedit.h"

EditView::EditView(const Rect& cFrame, AEditWindow *pcMain) : TextView(cFrame,"edit_view","",CF_FOLLOW_BOTTOM | CF_FOLLOW_TOP |  CF_FOLLOW_LEFT | CF_FOLLOW_RIGHT)//,WID_WILL_DRAW)
{
	pcMainWindow=pcMain;

	// Create a context menu
	pcContextMenu=new Menu(Rect(0,0,10,10),"",ITEMS_IN_COLUMN);
	pcContextMenu->AddItem(MSG_MENU_EDIT_CUT, new Message(M_MENU_EDIT_CUT));
	pcContextMenu->AddItem(MSG_MENU_EDIT_COPY, new Message(M_MENU_EDIT_COPY));
	pcContextMenu->AddItem(MSG_MENU_EDIT_PASTE, new Message(M_MENU_EDIT_PASTE));
	pcContextMenu->AddItem(new MenuSeparator());
	pcContextMenu->AddItem(MSG_MENU_EDIT_SELECT_ALL, new Message(M_MENU_EDIT_SELECT_ALL));
	pcContextMenu->AddItem(new MenuSeparator());
	pcContextMenu->AddItem(MSG_MENU_EDIT_UNDO, new Message(M_MENU_EDIT_UNDO));
	pcContextMenu->AddItem(MSG_MENU_EDIT_REDO, new Message(M_MENU_EDIT_REDO));
}

EditView::~EditView()
{
	delete pcContextMenu;
}

void EditView::AttachedToWindow(void)
{
	TextView::AttachedToWindow();
	pcContextMenu->SetTargetForItems(GetWindow());
}

void EditView::MouseDown(const Point &cPosition, uint32_t nButtons)
{
	if(nButtons == 2)
		pcContextMenu->Open(ConvertToScreen(cPosition));	// Open the menu where the mouse is
	else
		TextView::MouseDown(cPosition, nButtons);
}

// We implement this function to be able to do drag and drop of files
void EditView::MouseUp(const Point& cPosition, uint32_t nButtons, Message* pcData)
{
	if(pcData!=NULL)
		pcMainWindow->DragAndDrop(pcData);
	else
		TextView::MouseUp(cPosition, nButtons, pcData);
}

// The other shortcuts are those of the menu: the TextView leaves them to the window
void EditView::KeyDown(const char* pzString, const char* pzRawString, uint32_t nQualifiers)
{
	if( *pzRawString == VK_TAB && ( nQualifiers & QUAL_CTRL ) && !( nQualifiers & QUAL_ALT ) )
	{
		if( !( nQualifiers & QUAL_REPEAT ) )
			GetWindow()->PostMessage( ( nQualifiers & QUAL_SHIFT ) ? M_MENU_FILE_PREV_TAB : M_MENU_FILE_NEXT_TAB, GetWindow() );
		return;
	}
	TextView::KeyDown(pzString,pzRawString,nQualifiers);
}

int EditView::Find(const std::string& zOriginal, const std::string& zFind, bool bCaseSensitive, int nStartPosition)
{
	if( zFind.empty() )
		return -1;
	if( bCaseSensitive )
	{
		size_t nPosition = zOriginal.find( zFind, nStartPosition );

		return nPosition == std::string::npos ? -1 : nPosition;
	}

	for( size_t i = nStartPosition; i + zFind.size() <= zOriginal.size(); i++ )
	{
		if( strncasecmp( zOriginal.c_str() + i, zFind.c_str(), zFind.size() ) == 0 )
			return i;
	}
	return -1;
}
