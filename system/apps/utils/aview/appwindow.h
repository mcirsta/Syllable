//  AView (C)opyright 2005 Kristian Van Der Vliet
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

#ifndef __F_AVIEW_NG_APPWINDOW_H_
#define __F_AVIEW_NG_APPWINDOW_H_

#include <vector>

#include <gui/window.h>
#include <gui/menu.h>
#include <gui/checkmenu.h>
#include <gui/filerequester.h>
#include <gui/imagebutton.h>
#include <gui/statusbar.h>
#include <gui/toolbar.h>
#include <util/message.h>
#include <util/string.h>

#include "iview.h"

using namespace os;

class AViewWindow : public Window
{
	public:
		AViewWindow( const Rect &cFrame, bool bFitToImage, bool bFitToWindow, const std::vector<String> &cFiles );
		virtual void HandleMessage( Message *pcMessage );
		virtual bool OkToQuit( void );

	private:
		ImageButton *AddButton( ToolBar *pcToolBar, const String &cName, const String &cText, int nMessage, const String &cPicture );
		void ShowFiles( const std::vector<String> &cFiles );
		void ShowFile( size_t nIndex );
		void UpdateNav( void );
		void SetZoom( void );
		void FitWindow( void );

		IView *m_pcIView;
		StatusBar *m_pcStatusBar;
		FileRequester *m_pcLoadRequester;

		CheckMenu *m_pcFitImageItem;
		CheckMenu *m_pcFitWindowItem;
		std::vector<CheckMenu *> m_cZoomItems;

		MenuItem *m_pcPrevItem;
		MenuItem *m_pcNextItem;
		MenuItem *m_pcFirstItem;
		MenuItem *m_pcLastItem;

		ImageButton *m_pcFirstButton;
		ImageButton *m_pcPrevButton;
		ImageButton *m_pcNextButton;
		ImageButton *m_pcLastButton;

		bool m_bFitToImage;
		bool m_bFitToWindow;
		int m_nZoom;

		std::vector<String> m_cFiles;
		size_t m_nCurrent;
};

#define AW_TOOLBAR_HEIGHT		48
#define AW_STATUSBAR_HEIGHT		24
#define AW_MIN_WIDTH			300
#define AW_MIN_HEIGHT			275

#endif		// __F_AVIEW_NG_APPWINDOW_H_
