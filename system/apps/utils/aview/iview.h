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

#ifndef __F_AVIEW_NG_IVIEW_H_
#define __F_AVIEW_NG_IVIEW_H_

#include <gui/view.h>
#include <gui/image.h>
#include <gui/scrollbar.h>

using namespace os;

// A picture, with scroll bars when it does not fit
class IView : public View
{
	public:
		IView( const Rect &cFrame, const String &cName );
		~IView();
		virtual void FrameSized( const Point &cDelta );
		virtual void Paint( const Rect &cUpdateRect );
		virtual void WheelMoved( const Point &cDelta );
		virtual void KeyDown( const char *pzString, const char *pzRawString, uint32_t nQualifiers );
		virtual void WindowActivated( bool bIsActive );

		void SetImage( BitmapImage *pcImage );
		void SetZoom( int nZoom );
		Point GetPictureSize() const;

	private:
		class Canvas;

		Point ScaledSize( float vScale ) const;
		void Update( bool bFromStart );

		BitmapImage *m_pcImage;
		BitmapImage *m_pcScaled;
		int m_nZoom;

		Canvas *m_pcCanvas;
		ScrollBar *m_pcHScrollBar;
		ScrollBar *m_pcVScrollBar;
		bool m_bHScrollBar;		// whether they are shown
		bool m_bVScrollBar;
};

#define IV_SCROLL_WIDTH		14
#define IV_SCROLL_HEIGHT	14

#endif		// __F_AVIEW_NG_IVIEW_H_
