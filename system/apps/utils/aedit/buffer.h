// AEdit -:-  (C)opyright 2004 Jonas Jarvoll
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

#ifndef __BUFFER_H_
#define __BUFFER_H_

#include <list>
#include <string>
#include "editview.h"
#include "appwindow.h"

using namespace os;

void SetCurrentTab(int iSel);
bool AnyBufferNeedsToBeSaved(void);
bool MenuItemSaveAllShallBeActive(void);
bool SaveAllBuffers(void);		// false when one could not be: that is then the current one
int CheckIfAlreadyOpened(std::string name);

class Buffer
{
	public:
		Buffer(AEditWindow* pcTar, const char* pFileName, std::string* pcText);	// pcText is changed
		~Buffer();
		EditView* GetEditView(void) {return pcEditView;};
	
		std::string &GetNameOfBuffer(void);
		std::string &GetRealName(void);
		std::string &GetTabNameOfBuffer(void);
		bool NeedToSave(void) {return bContentChanged;};
		bool HasName(void) {return zFilename!="";};
		void MakeCurrent(void);
		void Cut(void) {pcEditView->Cut();};
		void Copy(void) {pcEditView->Copy();};
		void Paste(void) {pcEditView->Paste();};
		void SelectAll(void) {pcEditView->SelectAll(); pcEditView->Invalidate(); pcEditView->Flush(); };
		void Undo(void) {pcEditView->Undo();};
		void Redo(void) {pcEditView->Redo();};
		void Invoked(int32_t nEvent);
		void ContentChanged(bool iContent);
		// false with the reason in errno
		bool Save(void);
		bool SaveAs(const char* pFileName);
		void GotoLine(int32_t iLineNo);
		void MakeFocus(void);
		// What is found is selected; the next one is after the selection
		bool FindFirst(const std::string& zText, bool bCaseSensitive);
		bool FindNext(const std::string& zText, bool bCaseSensitive);
		// Replaces the selection if it is what was looked for
		bool Replace(const std::string& zFText, const std::string& zRText, bool bCaseSensitive);
		void SetFont( Font* font );

		friend void SetCurrentTab(int iSel);
		friend bool AnyBufferNeedsToBeSaved(void);
		friend bool MenuItemSaveAllShallBeActive(void);
		friend bool SaveAllBuffers(void);
		friend int CheckIfAlreadyOpened(std::string name);

	private:

		EditView* pcEditView;

		// Path to where file is stored
		std::string zFilename;
		
		// My new buffer number
		int iEmptyBufferNumber;

		// Set to true if the content in the buffer has changed since last save
		bool bContentChanged;

		// The lines end as in a file of DOS, and will when it is saved
		bool bDosLineEnds;

		bool _Find(const std::string& zText, bool bCaseSensitive, int nColumn, int nLine);

	protected:
		// Counter to keep track of the number of new buffers
		static int iEmptyBufferCounter;
		
		// Keep track of all opened buffer
		static std::list<Buffer *> pcBufferList;

		// For easy reference
		static AEditWindow* pcTarget;
};

#endif

