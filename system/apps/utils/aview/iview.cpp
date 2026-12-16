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

#include <algorithm>
#include <cmath>

#include <gui/guidefines.h>
#include <gui/window.h>

#include "iview.h"
#include "messages.h"

// Draws the picture: in the middle where there is more room than it needs,
// else the part that the view is scrolled to
class IView::Canvas : public View
{
	public:
		Canvas( const Rect &cFrame ) : View( cFrame, "aview_ng_image", CF_FOLLOW_NONE, WID_WILL_DRAW | WID_FULL_UPDATE_ON_RESIZE )
		{
			m_pcImage = NULL;
		}

		void SetImage( Image *pcImage, const Point &cSize )
		{
			m_pcImage = pcImage;
			m_cSize = cSize;
			Invalidate();
		}

		virtual void Paint( const Rect &cUpdateRect )
		{
			SetDrawingMode( DM_COPY );
			FillRect( cUpdateRect, get_default_color( COL_NORMAL ) );
			if( m_pcImage == NULL )
				return;

			Rect cBounds = GetBounds();
			Rect cPicture( 0, 0, m_cSize.x - 1, m_cSize.y - 1 );
			cPicture += Point( std::max( 0.0f, floorf( ( cBounds.Width() + 1 - m_cSize.x ) / 2 ) ),
							   std::max( 0.0f, floorf( ( cBounds.Height() + 1 - m_cSize.y ) / 2 ) ) );
			SetDrawingMode( DM_BLEND );
			m_pcImage->Draw( m_pcImage->GetBounds(), cPicture, this );
		}

	private:
		Image *m_pcImage;
		Point m_cSize;
};

IView::IView( const Rect &cFrame, const String &cName ) : View( cFrame, cName, CF_FOLLOW_ALL )
{
	m_pcImage = NULL;
	m_pcScaled = NULL;
	m_nZoom = 100;
	m_bHScrollBar = m_bVScrollBar = false;

	m_pcCanvas = new Canvas( GetBounds() );
	AddChild( m_pcCanvas );
	m_pcHScrollBar = new ScrollBar( Rect(), "aview_ng_hscroll", NULL, 0, 0, HORIZONTAL, CF_FOLLOW_NONE );
	m_pcHScrollBar->SetScrollTarget( m_pcCanvas );
	m_pcHScrollBar->Hide();
	AddChild( m_pcHScrollBar );
	m_pcVScrollBar = new ScrollBar( Rect(), "aview_ng_vscroll", NULL, 0, 0, VERTICAL, CF_FOLLOW_NONE );
	m_pcVScrollBar->SetScrollTarget( m_pcCanvas );
	m_pcVScrollBar->Hide();
	AddChild( m_pcVScrollBar );
}

IView::~IView()
{
	delete( m_pcScaled );
	delete( m_pcImage );
}

// Shows a picture, which belongs to the view from now on, or none
void IView::SetImage( BitmapImage *pcImage )
{
	m_pcCanvas->SetImage( NULL, Point() );
	// the server may still have to draw them
	Sync();
	delete( m_pcScaled );
	m_pcScaled = NULL;
	delete( m_pcImage );
	m_pcImage = pcImage;
	Update( true );
}

// In percent, or 0 to fit into the view: then it is never larger than it is
void IView::SetZoom( int nZoom )
{
	m_nZoom = nZoom;
	Update( true );
}

// The size of the view without scroll bars for a picture with the zoom that
// it has now
Point IView::GetPictureSize() const
{
	return ScaledSize( m_nZoom / 100.0f );
}

Point IView::ScaledSize( float vScale ) const
{
	if( m_pcImage == NULL )
		return Point( 0, 0 );

	Point cSize = m_pcImage->GetSize();
	return Point( std::max( 1.0f, floorf( cSize.x * vScale + 0.5f ) ), std::max( 1.0f, floorf( cSize.y * vScale + 0.5f ) ) );
}

static void SetBar( ScrollBar *pcBar, bool *pbShown, bool bNeeded, const Rect &cFrame, float vSize, float vRoom, bool bFromStart )
{
	float vMax = bNeeded ? vSize - vRoom : 0;

	if( bNeeded )
		pcBar->SetFrame( cFrame );
	pcBar->SetMinMax( 0, vMax );
	pcBar->SetSteps( 20, std::max( 20.0f, vRoom - 20 ) );
	pcBar->SetProportion( bNeeded ? vRoom / vSize : 1 );
	pcBar->SetValue( bFromStart ? 0.0f : std::min( pcBar->GetValue().AsFloat(), vMax ) );
	if( *pbShown != bNeeded )
	{
		pcBar->Show( bNeeded );
		*pbShown = bNeeded;
	}
}

// Arranges the picture and the scroll bars that it needs
void IView::Update( bool bFromStart )
{
	Rect cBounds = GetBounds();
	Point cRoom( cBounds.Width() + 1, cBounds.Height() + 1 );
	float vScale = m_nZoom / 100.0f;

	if( m_nZoom == 0 && m_pcImage != NULL )
	{
		Point cSize = m_pcImage->GetSize();
		vScale = std::min( 1.0f, std::min( cRoom.x / cSize.x, cRoom.y / cSize.y ) );
	}

	Point cSize = ScaledSize( vScale );
	bool bHBar = m_nZoom != 0 && cSize.x > cRoom.x;
	bool bVBar = m_nZoom != 0 && cSize.y > cRoom.y - ( bHBar ? IV_SCROLL_HEIGHT : 0 );
	if( bVBar )
	{
		cRoom.x -= IV_SCROLL_WIDTH;
		bHBar = cSize.x > cRoom.x;
	}
	if( bHBar )
		cRoom.y -= IV_SCROLL_HEIGHT;

	// A smaller picture is a copy, scaled well. A larger one would need much
	// memory: the server scales the part that is to be seen while it draws.
	Image *pcShown = m_pcImage;
	if( vScale < 1 && m_pcImage != NULL )
	{
		if( m_pcScaled == NULL || m_pcScaled->GetSize() != cSize )
		{
			m_pcCanvas->SetImage( NULL, Point() );
			Sync();
			delete( m_pcScaled );
			m_pcScaled = NULL;
			try
			{
				m_pcScaled = new BitmapImage( *m_pcImage, cSize );
			}
			catch( std::exception & )
			{
				// no memory for it: the server does it, not as well
			}
		}
		if( m_pcScaled != NULL )
			pcShown = m_pcScaled;
	}

	m_pcCanvas->SetFrame( Rect( 0, 0, cRoom.x - 1, cRoom.y - 1 ) );
	SetBar( m_pcHScrollBar, &m_bHScrollBar, bHBar, Rect( 0, cRoom.y, cRoom.x - 1, cRoom.y + IV_SCROLL_HEIGHT - 1 ), cSize.x, cRoom.x, bFromStart );
	SetBar( m_pcVScrollBar, &m_bVScrollBar, bVBar, Rect( cRoom.x, 0, cRoom.x + IV_SCROLL_WIDTH - 1, cRoom.y - 1 ), cSize.y, cRoom.y, bFromStart );
	m_pcCanvas->SetImage( pcShown, cSize );
	Flush();
}

void IView::FrameSized( const Point &cDelta )
{
	Update( false );
}

void IView::Paint( const Rect &cUpdateRect )
{
	FillRect( cUpdateRect, get_default_color( COL_NORMAL ) );
}

void IView::WheelMoved( const Point &cDelta )
{
	m_pcVScrollBar->WheelMoved( cDelta );
}

void IView::KeyDown( const char *pzString, const char *pzRawString, uint32_t nQualifiers )
{
	// Handle a couple of special keys which don't make sense as Shortcuts
	switch( pzRawString[0] )
	{
		case VK_SPACE:
		case VK_RIGHT_ARROW:
		case VK_UP_ARROW:
		{
			GetWindow()->PostMessage( ID_VIEW_NEXT, GetWindow() );
			break;
		}

		case VK_BACKSPACE:
		case VK_LEFT_ARROW:
		case VK_DOWN_ARROW:
		{
			GetWindow()->PostMessage( ID_VIEW_PREV, GetWindow() );
			break;
		}

		default:
			View::KeyDown( pzString, pzRawString, nQualifiers );
	}
}

void IView::WindowActivated( bool bIsActive )
{
	if( bIsActive )
		MakeFocus();
}
