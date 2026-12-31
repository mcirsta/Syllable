/*
 *  The AtheOS application server
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

#include <stdio.h>
#include <signal.h>
#include <syllable/types.h>
#include <float.h>

#include "assertw.h"
#include "thread.h"
#include "monotonic_time.h"
#include "ddriver.h"
#include "server.h"
#include "swindow.h"
#include "layer.h"
#include "sfont.h"
#include "sapplication.h"
#include "wndborder.h"
#include "bitmap.h"
#include "sprite.h"
#include "keyboard.h"
#include "inputnode.h"
#include "windowdecorator.h"
#include "winselect.h"
#include "config.h"
#include "clipboard.h"
#include "event.h"


#include <gui/window.h>
#include <gui/guidefines.h>
#include <util/messenger.h>
#include <util/locker.h>
#include <util/string.h>
#include <appserver/protocol.h>

#include <algorithm>

using namespace os;

SrvWindow *SrvWindow::s_pcLastMouseWindow = NULL;
SrvWindow *SrvWindow::s_pcDragWindow = NULL;
SrvSprite *SrvWindow::s_pcDragSprite = NULL;
Message SrvWindow::s_cDragMessage( 0 );
bool SrvWindow::s_bIsDragging = false;
extern WinSelect *g_pcWinSelector;
#ifdef SYLLABLE_RENDER_STATS
thread_local RenderStats g_sRenderStats;
#endif

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

SrvWindow::SrvWindow( const char *pzTitle, void *pTopView, uint32_t nFlags, uint32_t nDesktopMask, const Rect & cRect, SrvApplication * pcApp, port_id hEventPort ):m_cTitle( pzTitle ), m_cMutex( "swindow_lock" ), m_cAppTarget( hEventPort, -1, -1 )
{
	m_pcApp = pcApp;
	m_hEventPort = hEventPort;

	m_hMsgPort = create_port( "swindow_port", DEFAULT_PORT_SIZE );

	m_pcAppTarget = &m_cAppTarget;

	m_nFlags = nFlags;
	m_bOffscreen = false;
	m_nPendingPaintCounter = 0;
	Rect cBorderFrame = cRect;

	m_pcWndBorder = new WndBorder( this, NULL, "wnd_border", ( nFlags & WND_BACKMOST ) );
	m_pcDecorator = AppServer::GetInstance()->CreateWindowDecorator( m_pcWndBorder, nFlags );
	m_pcWndBorder->SetDecorator( m_pcDecorator );

	m_pcTopView = m_pcWndBorder->GetClient();
	m_pcTopView->SetUserObject( pTopView );

	Rect cBorders = m_pcDecorator->GetBorderSize();

	cBorderFrame.Resize( -cBorders.left, -cBorders.top, cBorders.right, cBorders.bottom );
	m_pcWndBorder->SetFrame( cBorderFrame );
	m_pcDecorator->SetTitle( pzTitle );

	m_pcIcon = NULL;
	m_bMinimized = false;

	if( nDesktopMask == 0 )
	{
		m_nDesktopMask = 1 << get_active_desktop();
	}
	else
	{
		m_nDesktopMask = nDesktopMask;
	}

	for( int i = 0; i < 32; ++i )
	{
		m_asDTState[i].m_cFrame = cRect;
	}

	add_window_to_desktop( this );
	
	/* Register window event */
	if( ( m_nFlags & ( WND_SYSTEM | WND_NO_BORDER | WND_BACKMOST ) ) == 0 )
	{
		m_pcEvent = g_pcEvents->RegisterEvent( BuildEventIDString(), pcApp->GetOwner(), "Get Window information", 
									m_hMsgPort, -1, -1 );
		__assertw( m_pcEvent != NULL );
	} else
		m_pcEvent = NULL;
	
	Run();
}

/** Build an events id string.
 * \par Description:
 * This method returns the id string "os/Window/<Address>" of the window.
 * An event is registered using this id string for each window.
 * \author Arno Klenke
 *****************************************************************************/
os::String SrvWindow::BuildEventIDString()
{
	char zBuffer[30];
	sprintf( zBuffer, "os/Window/0x%x", (uint)this );
	return( zBuffer );
}

/** Post a window event.
 * \par Description:
 * This method posts a window event using the event system. The event includes
 * attributes like title or desktop mask.
 * \author Arno Klenke
 *****************************************************************************/
void SrvWindow::PostEvent( bool bIconChanged )
{
	if( m_pcEvent != NULL )
	{
		os::Message cEvent;
		cEvent.AddString( "application", GetApp()->GetName() );
		cEvent.AddString( "title", m_cTitle );
		cEvent.AddInt64( "desktop_mask", m_nDesktopMask );
		cEvent.AddInt64( "flags", m_nFlags );
		cEvent.AddBool( "visible", m_pcTopView->IsVisible() );
		cEvent.AddBool( "minimized", IsMinimized() );
		if( m_pcIcon != NULL )
		{
			cEvent.AddInt64( "icon_handle", m_pcIcon->GetToken() );
			cEvent.AddIRect( "icon_bounds", m_pcIcon->GetBounds() );
		}
		if( bIconChanged )
		{
			cEvent.AddBool( "icon_changed", bIconChanged );
		}
		g_pcEvents->PostEvent( m_pcEvent, &cEvent );
	}
}

WindowDecorator* SrvWindow::GetDecorator() const
{
	return m_pcDecorator;
}

WndBorder* SrvWindow::GetWndBorder() const
{
	return m_pcWndBorder;
}

void SrvWindow::ReplaceDecorator()
{
	if( m_pcWndBorder == NULL )
	{
		return;
	}
	Rect cFrame = GetFrame();

	m_pcDecorator = AppServer::GetInstance()->CreateWindowDecorator( m_pcWndBorder, m_nFlags );
	m_pcWndBorder->SetDecorator( m_pcDecorator );
	m_pcDecorator->SetTitle( m_cTitle.c_str() );
	if( HasFocus() )
	{
		m_pcDecorator->SetFocusState( true );
	}
	SetFrame( cFrame );
}

void SrvWindow::NotifyWindowFontChanged( bool bToolWindow )
{
	if( m_pcDecorator == NULL )
	{
		return;
	}
	Rect cFrame = GetFrame();

	m_pcDecorator->FontChanged();
	SetFrame( cFrame );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

SrvWindow::SrvWindow( SrvApplication * pcApp, SrvBitmap * pcBitmap ):m_cMutex( "swindow_lock" )
{
	m_pcApp = pcApp;
	m_hEventPort = -1;
	m_hMsgPort = -1;

	m_pcAppTarget = NULL;
	m_nFlags = WND_NO_BORDER;
	m_bOffscreen = true;
	m_nPendingPaintCounter = 0;
	m_nDesktopMask = ~0;

	m_pcIcon = NULL;
	m_bMinimized = false;

	m_pcTopView = new Layer( NULL, NULL, "bitmap_layer", Rect( 0, 0, pcBitmap->m_nWidth - 1, pcBitmap->m_nHeight - 1 ), 0, NULL );
	m_pcTopView->SetWindow( this );
	m_pcWndBorder = NULL;
	m_pcDecorator = NULL;

	/* The bitmap may be closed before its drawing window. */
	pcBitmap->AddRef();
	SetBitmap( pcBitmap );
	m_pcEvent = NULL;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

SrvWindow::~SrvWindow()
{
	/* Unregister window event */
	if( m_pcEvent != NULL )
		g_pcEvents->UnregisterEvent( BuildEventIDString(), m_pcApp->GetOwner(), m_hMsgPort );
	
	/* Tell the window selector to remove this window from the list */
	if( g_pcWinSelector != NULL )
		g_pcWinSelector->RemoveWindow( this );
	
	if( this == s_pcLastMouseWindow )
	{
		s_pcLastMouseWindow = NULL;
	}
	if( this == s_pcDragWindow )
	{
		s_pcDragWindow = NULL;
	}

	if( NULL != m_pcWndBorder )
	{
		Layer *pcParent = m_pcWndBorder->GetParent();

		remove_window_from_desktop( this );
		if( pcParent != NULL )
		{
			pcParent->UpdateRegions();
		}
		delete m_pcWndBorder;
		
		__assertw( get_active_window( true ) != this );
	}
	else
	{
		SrvBitmap *pcBitmap = m_pcTopView->GetBitmap();
		delete m_pcTopView;
		pcBitmap->Release();
	}
	m_pcTopView = NULL;

	if( m_hMsgPort != -1 )
	{
		delete_port( m_hMsgPort );
	}
	
	delete m_pcDecorator;

	/* Release icon */	
	if( m_pcIcon )
	{
		m_pcIcon->Release();
		m_pcIcon = NULL;
	}
}

bool SrvWindow::HasFocus() const
{
	return ( this == get_active_window( true ) );
}

void SrvWindow::DesktopActivated( int nNewDesktop, bool bActivated, const IPoint cNewRes, color_space eColorSpace )
{
	if( m_pcAppTarget != NULL )
	{
		Message cMsg( M_DESKTOP_ACTIVATED );

		cMsg.AddInt32( "_new_desktop", nNewDesktop );
		cMsg.AddBool( "_activated", bActivated );
		cMsg.AddIPoint( "_new_resolution", cNewRes );
		cMsg.AddInt32( "_new_color_space", eColorSpace );
		if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
		{
			fprintf( stderr, "Error: SrvWindow::DesktopActivated() failed to send message to target %s\n", m_cTitle.c_str() );
		}
	}
}

void SrvWindow::ScreenModeChanged( const IPoint cNewRes, color_space eColorSpace )
{
	if( m_pcAppTarget != NULL )
	{
		Message cMsg( M_SCREENMODE_CHANGED );

		cMsg.AddIPoint( "_new_resolution", cNewRes );
		cMsg.AddInt32( "_new_color_space", eColorSpace );
		if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
		{
			fprintf( stderr, "Error: SrvWindow::ScreenModeChanged() failed to send message to target %s\n", m_cTitle.c_str() );
		}
	}
}

/* The program is not told anything more. The other threads look at the target
 * with the gate locked. It is deleted with the window: the fonts of the views
 * have it too, until the views are gone. */
void SrvWindow::ForgetApp()
{
	g_cLayerGate.Close();
	m_pcAppTarget = NULL;
	g_cLayerGate.Open();
}

void SrvWindow::PostUsrMessage( Message * pcMsg )
{
	if( m_pcAppTarget != NULL )
	{
		m_pcAppTarget->SendMessage( pcMsg );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::SetFrame( const Rect & cFrame )
{
	if( NULL != m_pcWndBorder )
	{
		Rect cBorders = m_pcDecorator->GetBorderSize();

		m_pcWndBorder->SetFrame( Rect( cFrame.left - cBorders.left, cFrame.top - cBorders.top, cFrame.right + cBorders.right, cFrame.bottom + cBorders.bottom ) );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

Rect SrvWindow::GetFrame( bool bClient ) const
{
	Rect cRect;

	if( NULL != m_pcWndBorder )
	{
		cRect = m_pcWndBorder->GetFrame();
		if( bClient )
		{
			Rect cBorders = m_pcDecorator->GetBorderSize();

			cRect.Resize( cBorders.left, cBorders.top, -cBorders.right, -cBorders.bottom );
		}
	}
	else
	{			// Bitmap window
		cRect = m_pcTopView->GetFrame();
	}
	return ( cRect );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

Layer *SrvWindow::GetTopView() const
{
	return ( m_pcWndBorder );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

uint32_t SrvWindow::GetDesktopMask() const
{
	return ( m_nDesktopMask );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::SetDesktopMask( uint32_t nMask )
{
	remove_window_from_desktop( this );
	m_nDesktopMask = nMask;
	add_window_to_desktop( this );
	PostEvent();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::Quit()
{
	if( m_hMsgPort != -1 )
	{
		send_msg( m_hMsgPort, M_QUIT, NULL, 0 );
	}
	else
	{
		SrvApplication *pcApp = GetApp();

		__assertw( NULL != pcApp );
		AR_DeleteWindow_s sReq;

		sReq.pcWindow = this;
		send_msg( pcApp->GetReqPort(), AR_DELETE_WINDOW, &sReq, sizeof( sReq ) );
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

status_t SrvWindow::Lock()
{
	return ( m_cMutex.Lock() );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

status_t SrvWindow::Unlock()
{
	return ( m_cMutex.Unlock() );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool SrvWindow::IsLocked( void )
{
	return ( m_cMutex.IsLocked() );
}


bool SrvWindow::HasPendingSizeEvents( Layer * pcLayer )
{
	return ( m_pcWndBorder != NULL && pcLayer != m_pcWndBorder && m_pcWndBorder->HasPendingSizeEvents() );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::Show( bool bShow )
{
	if( m_pcWndBorder != NULL )
	{
		m_pcWndBorder->Show( bShow );
	}

	PostEvent();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::MakeFocus( bool bFocus )
{
	if( IsMinimized() )
	{
		/* Show window */
		Lock();
		SetMinimized( false );
		Show( true );
		Unlock();
	}

	if( bFocus )
	{
		set_active_window( this );
	}
	else
	{
		set_active_window( NULL );
	}
}


void SrvWindow::WindowActivated( bool bFocus )
{
	if( m_pcApp != NULL )
	{
		if( m_pcAppTarget != NULL )
		{
			Message cMsg( M_WINDOW_ACTIVATED );

			cMsg.AddBool( "_is_active", bFocus );
			cMsg.AddPoint( "_scr_pos", InputNode::GetMousePos() );
			if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
			{
				fprintf( stderr, "Error: SrvWindow::WindowActivated() failed to send message to target %s\n", m_cTitle.c_str() );
			}
		}
		if( m_pcWndBorder != NULL )
		{
			m_pcDecorator->SetFocusState( bFocus );
			g_pcTopView->RedrawLayer( m_pcWndBorder, m_pcWndBorder, false );
		}
	}
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------


/* A client can draw in its views, never the border or another window.
 * The layer gate protects the lookup and the use of the view. */
Layer *SrvWindow::FindView( int hView ) const
{
	Layer *pcView = FindLayer( hView );
	return pcView != NULL && pcView->GetWindow() == this && pcView != m_pcWndBorder ? pcView : NULL;
}

void SrvWindow::R_Render( WR_Render_s * psPkt )
{
	/* Keep only one run of like changes, never beyond this packet. The
	 * next drawing command must see the final clip and pixel positions. */
	Layer *pcRoot = NULL;
	uint32_t nPending = DRC_PING;
	bool needsUpdate = false;
	IRect cMoves;
#ifdef SYLLABLE_RENDER_STATS
	int nRegions = 0, nDamage = 0, nCloses = 0;
	g_sRenderStats = {};
#endif
	auto closeGate = [&]() {
#ifdef SYLLABLE_RENDER_STATS
		++nCloses;
#endif
		g_cLayerGate.Close();
	};

	auto finish = [&]( bool bExclusive = false ) {
		if( pcRoot == NULL )
			return;
		if( !bExclusive )
		{
			g_cLayerGate.Unlock();
			closeGate();
		}
		if( nPending == DRC_INVALIDATE_VIEW )
		{
			/* Invalidate() accumulates damage without changing geometry.
			 * Keep paint ordering, including transparent children. */
			pcRoot->UpdateIfNeeded();
#ifdef SYLLABLE_RENDER_STATS
			++nDamage;
#endif
		}
		else
		{
			if( pcRoot->m_pcBitmap == g_pcScreenBitmap )
				SrvSprite::Hide();
			pcRoot->UpdateRegions( false );
			SrvWindow::HandleMouseTransaction();
			if( pcRoot->m_pcBitmap == g_pcScreenBitmap )
				SrvSprite::Unhide();
#ifdef SYLLABLE_RENDER_STATS
			++nRegions;
#endif
		}
		pcRoot = NULL;
		if( !bExclusive )
		{
			g_cLayerGate.Open();
			g_cLayerGate.Lock();
		}
	};

	g_cLayerGate.Lock();
	Layer *pcView = NULL;
	uint nBufPos = 0;
	
	for( int i = 0; i < psPkt->nCount; ++i )
	{
		GRndHeader_s *psHdr = ( GRndHeader_s * ) & psPkt->aBuffer[nBufPos];

		nBufPos += psHdr->nSize;
		if( nBufPos > RENDER_BUFFER_SIZE )
		{
			fprintf( stderr, "Error: SrvWindow::R_Render() invalid message size %d\n", psHdr->nSize );
			break;
		}
		
		/* Only this window's dispatch thread can delete its views. Reuse
		 * the checked target for consecutive commands in this packet. */
		if( pcView == NULL || ( uint32_t )pcView->GetHandle() != psHdr->hViewToken )
		{
			pcView = FindView( psHdr->hViewToken );
			if( pcView == NULL )
			{
				finish();
				continue;
			}
		}

		/* What moves, shows or shapes the window itself changes the list of
		 * the windows and marks its neighbours */
		bool bDesktopChanges = m_pcWndBorder != NULL && pcView == m_pcTopView
			&& ( psHdr->nCmd == DRC_SET_FRAME || psHdr->nCmd == DRC_SHOW_VIEW || psHdr->nCmd == DRC_SET_SHAPE_REGION );

		uint32_t nChange = psHdr->nCmd;
		if( nChange == DRC_INVALIDATE_RECT )
			nChange = DRC_INVALIDATE_VIEW;
		if( pcRoot != NULL && ( nChange != nPending || bDesktopChanges ) )
			finish();
		Layer *pcChanged = NULL;

		if( bDesktopChanges )
		{
			g_cLayerGate.Unlock();
			closeGate();
		}
	
		switch ( psHdr->nCmd )
		{
		case DRC_BEGIN_UPDATE:
			pcView->BeginUpdate();
			break;
		case DRC_END_UPDATE:
			pcView->EndUpdate();
			break;
		case DRC_SET_FLAGS:
			{
				GRndSetFlags_s *psMsg = static_cast < GRndSetFlags_s * >( psHdr );				
				pcView->m_nFlags = psMsg->nFlags;
				Layer *pcParent = pcView->GetParent();

				if( pcParent != NULL )
				{
					pcChanged = pcParent;
					pcParent->SetDirtyRegFlags();
				}
				break;
			}
		case DRC_LINE32:
			{
				GRndLine32_s *psMsg = ( GRndLine32_s * ) psHdr;

				pcView->DrawLine( psMsg->sToPos );
				break;
			}
		case DRC_FILL_RECT32:
			{
				GRndFillRect32_s *psMsg = ( GRndFillRect32_s * ) psHdr;

				pcView->FillRect( psMsg->sRect, psMsg->sColor );
				break;
			}
		case DRC_COPY_RECT:
			{
				g_cLayerGate.Unlock();
				closeGate();
				pcView->CopyRect( ( GRndCopyRect_s * ) psHdr );
				g_cLayerGate.Open();
				g_cLayerGate.Lock();
			}
			break;
		case DRC_DRAW_BITMAP:
			{
				GRndDrawBitmap_s *psReq = ( GRndDrawBitmap_s * ) psHdr;

				SrvBitmap *pcBitmap = m_pcApp->GetBitmap( psReq->hBitmapToken );

				if( NULL != pcBitmap )
				{
					pcView->DrawBitMap( pcBitmap, psReq->cSrcRect, psReq->cDstRect );
				}
			}
			break;
		case DRC_SET_COLOR32:
			{
				GRndSetColor32_s *psMsg = ( GRndSetColor32_s * ) psHdr;

				switch ( psMsg->nWhichPen )
				{
				case PEN_HIGH:
					pcView->SetFgColor( psMsg->sColor );
					break;
				case PEN_LOW:
					pcView->SetBgColor( psMsg->sColor );
					break;
				case PEN_ERASE:
					pcView->SetEraseColor( psMsg->sColor );
					break;
				}
				break;
			}
		case DRC_SET_PEN_POS:
			{
				GRndSetPenPos_s *psMsg = ( GRndSetPenPos_s * ) psHdr;

				if( psMsg->bRelative )
				{
					pcView->MovePenBy( Point( psMsg->sPosition ) );
				}
				else
				{
					pcView->MovePenTo( Point( psMsg->sPosition ) );
				}
				break;
			}
		case DRC_SET_FONT:
			{
				GRndSetFont_s *psMsg = ( GRndSetFont_s * ) psHdr;

				g_cLayerGate.Unlock();
				closeGate();
				FontNode *pcFont = m_pcApp->GetFont( psMsg->hFontID );

				pcView->SetFont( pcFont );
				if( pcFont != NULL )
				{
					pcFont->Release();
				}
				g_cLayerGate.Open();
				g_cLayerGate.Lock();
				break;
			}
		case DRC_DRAW_STRING:
			{
				GRndDrawString_s *psMsg = ( GRndDrawString_s * ) psHdr;

				pcView->DrawString( psMsg->zString, psMsg->nLength );
				break;
			}
		case DRC_DRAW_TEXT:
			{
				GRndDrawText_s *psMsg = ( GRndDrawText_s * ) psHdr;

				pcView->DrawText( psMsg->cPos, psMsg->zString, psMsg->nLength, psMsg->nFlags );
				break;
			}
		case DRC_DRAW_SELECTED_TEXT:
			{
				GRndDrawSelectedText_s *psMsg = ( GRndDrawSelectedText_s * ) psHdr;

				pcView->DrawText( psMsg->cPos, psMsg->zString, psMsg->nLength, psMsg->nFlags, psMsg->cSel1, psMsg->cSel2, psMsg->nMode );
				break;
			}
		case DRC_GET_SELECTION:
			{
				GRndGetSelection_s *psMsg = ( GRndGetSelection_s * ) psHdr;

				String cSelection;
				pcView->GetSelection( cSelection );

				Message cClipData;
				cClipData.AddString( "text/plain", cSelection.c_str() );

				int nSize = cClipData.GetFlattenedSize();
				uint8_t *pBuffer = new uint8_t[nSize];
				cClipData.Flatten( pBuffer, nSize );

				SrvClipboard::SetData( psMsg->m_zName, pBuffer, 0, nSize, nSize );
				delete[] pBuffer;

				break;
			}			
		case DRC_SET_FRAME:
			{
				GRndSetFrame_s *psMsg = static_cast < GRndSetFrame_s * >( psHdr );

				if( m_pcWndBorder != NULL && pcView == m_pcTopView )
				{
					Layer *pcParent = m_pcWndBorder->GetParent();

					if( pcParent != NULL )
					{	/* Window is attached to desktop */
						SetFrame( psMsg->cFrame );
						pcChanged = pcParent;
					}
					else
					{	/* Window is not yet attached to desktop. In this case, change the saved positions for each desktop */
						if( GetFlags() & WND_INDEP_DESKTOP_FRAMES )
						{	/* set only for active desktop */
							if( get_active_desktop() != -1 )
							{
								m_asDTState[get_active_desktop()].m_cFrame = psMsg->cFrame;
							}
							else { fprintf( stderr, "Attempt to SetFrame when g_nActiveDesktop == -1!?" ); }
						}
						else
						{	/* set for all desktops */
							for( int i = 0; i < 32; i++ )
							{
								m_asDTState[i].m_cFrame = psMsg->cFrame;
							}
						}
					}
				}
				else
				{
					Layer *pcParent = pcView->GetParent();

					if( pcParent != NULL )
					{
						Rect cFrame = psMsg->cFrame + pcParent->GetScrollOffset();
						/* MoveChilds copies within the same bitmap. Never let
						 * one sibling overwrite another's source pixels. The
						 * bounding box may flush early but costs no allocation. */
						IRect cArea = pcView->GetIFrame() | IRect( cFrame );
						if( pcRoot != NULL && ( pcRoot != pcParent || cMoves.DoIntersect( cArea ) ) )
							finish();
						if( pcRoot == NULL )
							cMoves = cArea;
						else
							cMoves |= cArea;
						pcView->SetFrame( cFrame );
						pcChanged = pcParent;
					}
				}
				break;
			}
		case DRC_SHOW_VIEW:
			{
				GRndShowView_s *psMsg = static_cast < GRndShowView_s * >( psHdr );

				if( m_pcWndBorder != NULL && pcView == m_pcTopView )
				{
					m_pcWndBorder->Show( psMsg->bVisible );
					if( psMsg->bVisible )
					{
						m_pcWndBorder->MoveToFront();
					}
					else
					{
						remove_from_focusstack( this );
					}
					
					PostEvent();

					Layer *pcParent = m_pcWndBorder->GetParent();

					if( pcParent != NULL )
					{	// Cant show not attached to a desktop
						pcChanged = pcParent;
					}
				}
				else
				{
					Layer *pcParent = pcView->GetParent();

					if( pcParent != NULL )
					{
						pcView->Show( psMsg->bVisible );
						pcChanged = pcParent;
					}
					
				}
				break;
			}

		case DRC_SCROLL_VIEW:
			{
				GRndScrollView_s *psMsg = static_cast < GRndScrollView_s * >( psHdr );

				g_cLayerGate.Unlock();
				closeGate();
				if( pcView->m_pcBitmap == g_pcScreenBitmap )
					SrvSprite::Hide( static_cast < IRect > ( pcView->ConvertToRoot( pcView->GetBounds() ) ) );
				pcView->ScrollBy( psMsg->cDelta );
				if( pcView->m_pcBitmap == g_pcScreenBitmap )
					SrvSprite::Unhide();
				g_cLayerGate.Open();
				g_cLayerGate.Lock();
				break;
			}
		case DRC_SET_DRAWING_MODE:
			pcView->SetDrawingMode( static_cast < GRndSetDrawingMode_s * >( psHdr )->nDrawingMode );
			break;
		case DRC_INVALIDATE_RECT:
			{
				IRect cRect( static_cast < GRndInvalidateRect_s * >( psHdr )->m_cRect );
				cRect += pcView->m_cIScrollOffset;

				if( pcView->m_nFlags & WID_TRANSPARENT )
				{
					/* Update parent layers for transparent layers */					
					Layer* pcNonTransparent = pcView->GetNonTransparentParent( cRect );
					if( pcNonTransparent == NULL )
					{
						fprintf( stderr, "Error: Layer::GetNonTransparentParent() returned NULL\n" );
						break;
					}
					pcNonTransparent->Invalidate( cRect, true );
					pcChanged = pcNonTransparent;
				}
				else
				{
					pcView->Invalidate( cRect, static_cast<GRndInvalidateRect_s*>(psHdr)->m_bRecurse );
					pcChanged = pcView;
				}
				break;
			}
		case DRC_INVALIDATE_VIEW:
			if( pcView->m_nFlags & WID_TRANSPARENT )
			{
				/* Update parent layers for transparent layers */
				os::IRect cDummy;
				Layer* pcNonTransparent = pcView->GetNonTransparentParent( cDummy );
				if( pcNonTransparent == NULL )
				{
					fprintf( stderr, "Error: Layer::GetNonTransparentParent() returned NULL\n" );
					break;
				}
				pcNonTransparent->Invalidate( true );
				pcChanged = pcNonTransparent;
				
			}
			else
			{
				pcView->Invalidate( static_cast < GRndInvalidateView_s * >( psHdr )->m_bRecurse );
				pcChanged = pcView;
			}
			break;
		case DRC_SET_DRAW_REGION:
		case DRC_SET_SHAPE_REGION:
			{
				GRndRegion_s *psMsg = static_cast < GRndRegion_s * >( psHdr );
				IRect *pasRects = reinterpret_cast < IRect * >( psMsg + 1 );
				Region *pcReg = NULL;

				if( psMsg->m_nClipCount >= 0 )
				{
					pcReg = new Region;
					for( int i = 0; i < psMsg->m_nClipCount; ++i )
					{
						pcReg->AddRect( pasRects[i] );
					}
				}
				if( psHdr->nCmd == DRC_SET_DRAW_REGION )
				{
					pcView->SetDrawRegion( pcReg );
					pcChanged = pcView;
				}
				else
				{
					Layer *pcParent;

					if( m_pcWndBorder != NULL && pcView == m_pcTopView )
					{
						pcParent = m_pcWndBorder->GetParent();
						m_pcWndBorder->SetShapeRegion( pcReg );
					}
					else
					{
						pcParent = pcView->GetParent();
						pcView->SetShapeRegion( pcReg );
					}
					pcChanged = pcParent;
				}
				break;
			}
		}
		
		if( pcChanged != NULL )
		{
			/* Equal depth does not mean equal parent. Cover both
			 * branches when the packet touches several subtrees. */
			if( pcRoot == NULL )
				pcRoot = pcChanged;
			else if( pcRoot != pcChanged )
			{
				while( pcRoot->GetLevel() > pcChanged->GetLevel() )
					pcRoot = pcRoot->GetParent();
				while( pcChanged->GetLevel() > pcRoot->GetLevel() )
					pcChanged = pcChanged->GetParent();
				while( pcRoot != pcChanged )
				{
					pcRoot = pcRoot->GetParent();
					pcChanged = pcChanged->GetParent();
				}
			}
			nPending = nChange;
		}
		if( bDesktopChanges )
		{
			finish( true );
			g_cLayerGate.Open();
			g_cLayerGate.Lock();
		}

		if( !m_pcWndBorder )
			continue;

		/* State changes have no pixels to present. Direct draws are
		 * complete here unless the window selector needs its preview.
		 * Leave layout, scrolling and paint completion on the full path. */
		switch( nChange )
		{
		case DRC_SET_COLOR32:
		case DRC_SET_PEN_POS:
		case DRC_SET_FONT:
		case DRC_SET_DRAWING_MODE:
		case DRC_GET_SELECTION:
			continue;
		case DRC_LINE32:
		case DRC_FILL_RECT32:
		case DRC_DRAW_BITMAP:
		case DRC_DRAW_STRING:
		case DRC_DRAW_TEXT:
		case DRC_DRAW_SELECTED_TEXT:
			if( !m_pcWndBorder->m_pcBackbuffer && !g_pcWinSelector )
				continue;
			break;
		}
		needsUpdate = true;
		if( m_pcWndBorder->m_pcBackbuffer )
			pcView->m_bNeedsRedraw = true;
	}
	
	finish();
#ifdef SYLLABLE_RENDER_STATS
	bool buffered = m_pcWndBorder && m_pcWndBorder->m_pcBackbuffer;
#endif
	g_cLayerGate.Unlock();

#ifdef SYLLABLE_RENDER_STATS
	const bigtime_t start = monotonic_time();
#endif
	if( needsUpdate )
	{
		closeGate();
		
		if( m_nPendingPaintCounter == 0 )
		{
			g_pcTopView->UpdateIfNeeded();
			if( g_pcWinSelector != NULL )
				g_pcWinSelector->UpdateWindow( this );
		}
		
		g_cLayerGate.Open();
	}
	
#ifdef SYLLABLE_RENDER_STATS
	if( m_pcWndBorder && psPkt->nCount )
		fprintf( stderr, "present commands=%d buffered=%d visits=%d rects=%d pixels=%lld copies=%lld closes=%d finish_us=%lld\n",
		         psPkt->nCount, buffered, g_sRenderStats.visits,
		         g_sRenderStats.rects, g_sRenderStats.pixels, g_sRenderStats.copies, nCloses,
		         (long long)( monotonic_time() - start ) );
	if( nRegions || nDamage )
		fprintf( stderr, "render commands=%d regions=%d damage=%d gate_closes=%d\n",
			psPkt->nCount, nRegions, nDamage, nCloses );
#endif
	if( psPkt->hReply != -1 )
	{
		send_msg( psPkt->hReply, 0, NULL, 0 );
	}
}

/** Send a keyboard event
 * \par		Description:
 *		Sends a keyboard event (key up or key down) to the active
 *		window.
 * \param	nKeyCode The raw key code (as delivered by the keyboard driver)
 * \param	nQualifiers Qualifiers eg. QUAL_SHIFT, QUAL_CTRL etc.
 * \param	pzConvString UTF-8 encoded character as specified in the keymap.
 * \param	pzRawString Like pzConvString, but no regard taken to qualifiers.
 * \author Kurt Skauen
 *****************************************************************************/
void SrvWindow::SendKbdEvent( int nKeyCode, uint32_t nQualifiers, const char *pzConvString, const char *pzRawString )
{
	g_cLayerGate.Lock();
	SrvWindow *pcWnd = get_active_window( false );

	if( pcWnd != NULL )
	{
		Message cMsg( ( nKeyCode & 0x80 ) ? M_KEY_UP : M_KEY_DOWN );

		cMsg.AddPointer( "_widget", pcWnd->m_pcTopView->GetUserObject() );
		cMsg.AddInt32( "_raw_key", nKeyCode );
		cMsg.AddInt32( "_qualifiers", nQualifiers );
		cMsg.AddString( "_string", pzConvString );
		cMsg.AddString( "_raw_string", pzRawString );

		pcWnd->PostUsrMessage( &cMsg );
	}
	g_cLayerGate.Unlock();
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::MouseMoved( Message * pcEvent, int nTransit )
{
	__assertw( NULL != m_pcWndBorder );
	__assertw( NULL != m_pcTopView );


	if( ( m_nFlags & WND_SYSTEM ) == 0 )
	{
		Point cNewPos;

		pcEvent->FindPoint( "_scr_pos", &cNewPos );
		if( m_pcWndBorder->MouseMoved( m_pcAppTarget, cNewPos - m_pcWndBorder->GetLeftTop(), nTransit ) )
		{
			return;
		}
	}

	Message cMsg( *pcEvent );

	cMsg.AddPointer( "_widget", m_pcTopView->GetUserObject() );
	cMsg.AddInt32( "_transit", nTransit );

	if( s_bIsDragging )
	{
		cMsg.AddMessage( "_drag_message", &s_cDragMessage );
	}
	if( m_pcAppTarget != NULL )
	{
		if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
		{
			fprintf( stderr, "Error: SrvWindow::MouseMoved() failed to send message to %s\n", m_cTitle.c_str() );
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::MouseDown( Message * pcEvent )
{
	Point cPos;

	__assertw( NULL != m_pcWndBorder );
	__assertw( NULL != m_pcTopView );

	pcEvent->FindPoint( "_scr_pos", &cPos );

	if( m_pcTopView->GetFrame().DoIntersect( cPos - m_pcWndBorder->GetLeftTop(  ) ) == false && ( m_nFlags & WND_SYSTEM ) == 0 )
	{
		int32_t nButton;

		pcEvent->FindInt32( "_button", &nButton );
		if( m_pcWndBorder->MouseDown( m_pcAppTarget, cPos - m_pcWndBorder->GetLeftTop(), nButton ) )
		{
			s_pcDragWindow = this;
			return;
		}
	}

	Message cMsg( *pcEvent );

	cMsg.AddPointer( "_widget", m_pcTopView->GetUserObject() );

	if( m_pcAppTarget != NULL )
	{
		if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
		{
			fprintf( stderr, "Error: SrvWindow::MouseDown() failed to send message to %s\n", m_cTitle.c_str() );
		}
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::MouseUp( Message * pcEvent, bool bSendDragMsg )
{
	__assertw( NULL != m_pcWndBorder );
	__assertw( NULL != m_pcTopView );

	Message cMsg( *pcEvent );

	cMsg.AddPointer( "_widget", m_pcTopView->GetUserObject() );
	if( bSendDragMsg && s_bIsDragging )
	{
		cMsg.AddMessage( "_drag_message", &s_cDragMessage );
	}
	if( m_pcAppTarget != NULL )
	{
		if( m_pcAppTarget->SendMessage( &cMsg ) < 0 )
		{
			fprintf( stderr, "Error: SrvWindow::MouseUp() failed to send message to %s\n", m_cTitle.c_str() );
		}
	}
}


void SrvWindow::HandleMouseMoved( const Point & cMousePos, Message * pcEvent )
{
	SrvWindow *pcActiveWindow = get_active_window( false );
	SrvWindow *pcMouseWnd = NULL;
	
	if( s_pcDragWindow != NULL )
	{
		s_pcDragWindow->m_pcWndBorder->MouseMoved( s_pcDragWindow->m_pcAppTarget, cMousePos - s_pcDragWindow->m_pcWndBorder->GetLeftTop(), MOUSE_INSIDE );
		return;
	}

	
	Layer *pcView = g_pcTopView->GetChildAt( cMousePos );

	if( pcView != NULL )
	{
		pcMouseWnd = pcView->GetWindow();
	}
	else
	{
		pcMouseWnd = NULL;
	}
	if( s_pcLastMouseWindow != pcMouseWnd )
	{
		if( s_pcLastMouseWindow != NULL )
		{
			// Give the window a chance to deliver a MOUSE_EXITED to it's views
			s_pcLastMouseWindow->MouseMoved( pcEvent, MOUSE_EXITED );
			if( s_pcLastMouseWindow == pcActiveWindow )
				pcActiveWindow = NULL;		
		}
		if( pcMouseWnd != NULL )
		{
			pcMouseWnd->MouseMoved( pcEvent, MOUSE_ENTERED );
			if( pcMouseWnd == pcActiveWindow )
				pcActiveWindow = NULL;
		}
		s_pcLastMouseWindow = pcMouseWnd;
	}
	else
	{
		if( pcMouseWnd != NULL )
		{
			pcMouseWnd->MouseMoved( pcEvent, MOUSE_INSIDE );
			if( pcMouseWnd == pcActiveWindow )
				pcActiveWindow = NULL;
		}
	}
	if( pcActiveWindow != NULL )
		pcActiveWindow->MouseMoved( pcEvent, MOUSE_OUTSIDE );
}

void SrvWindow::HandleMouseDown( const Point & cMousePos, int nButton, Message * pcEvent )
{
	SrvWindow *pcActiveWindow = NULL;
	SrvWindow *pcMouseWnd = NULL;


	if( s_pcLastMouseWindow && ( s_pcLastMouseWindow->GetFlags() & WND_SYSTEM ) == 0 )
		pcMouseWnd = s_pcLastMouseWindow;


	if( pcMouseWnd != NULL )
	{
		bigtime_t nCurTime;

		if( pcEvent->FindInt64( "_timestamp", &nCurTime ) != 0 )
		{
			fprintf( stderr, "Error: SrvWindow::HandleInputEvent() M_MOUSE_DOWN message has no _timestamp field\n" );
			nCurTime = monotonic_time();
		}
		pcMouseWnd->MakeFocus( true );

		int32_t nQualifiers;

		if( pcEvent->FindInt32( "_qualifiers", &nQualifiers ) != 0 )
		{
			fprintf( stderr, "Error: SrvWindow::HandleInputEvent() M_MOUSE_DOWN message has no _qualifiers field\n" );
			nQualifiers = GetQualifiers();
		}

		AppserverConfig *pcConfig = AppserverConfig::GetInstance();

		/* Popup the window, if the 'popup active window' pref is set, or on doubleclick or ctrl+click on the window frame */
		if( pcConfig->GetPopoupSelectedWindows() || ( pcMouseWnd->m_pcTopView->GetFrame(  ).DoIntersect( cMousePos - pcMouseWnd->m_pcWndBorder->GetFrame(  ).LeftTop(  ) ) == false && ( (nQualifiers & QUAL_CTRL) || (pcMouseWnd->m_nLastHitTime + pcConfig->GetDoubleClickTime(  ) > nCurTime) ) ) )
		{
			pcMouseWnd->m_pcWndBorder->MoveToFront();
			pcMouseWnd->m_pcWndBorder->GetParent()->UpdateRegions( false );
			SrvWindow::HandleMouseTransaction();
		}
		pcMouseWnd->m_nLastHitTime = nCurTime;
	}
	
	
	pcActiveWindow = get_active_window( false );

	if( pcActiveWindow != NULL && pcMouseWnd != pcActiveWindow )
	{
		pcActiveWindow->MouseDown( pcEvent );
	}
	
	if( pcMouseWnd != NULL )
	{
		pcMouseWnd->MouseDown( pcEvent );
	}
}

void SrvWindow::HandleMouseUp( const Point & cMousePos, int nButton, Message * pcEvent )
{
	if( s_pcDragWindow != NULL )
	{
		Point cPos;
		int32_t nButton;

		pcEvent->FindPoint( "_scr_pos", &cPos );
		pcEvent->FindInt32( "_button", &nButton );
		s_pcDragWindow->m_pcWndBorder->MouseUp( s_pcDragWindow->m_pcAppTarget, cPos - s_pcDragWindow->m_pcWndBorder->GetLeftTop(), nButton );
		s_pcDragWindow = NULL;
		return;
	}

	SrvWindow *pcActiveWindow = get_active_window( false );
	SrvWindow *pcActiveAppWindow = get_active_window( true );	
	SrvWindow *pcMouseWnd = NULL;

	if( s_pcLastMouseWindow && ( s_pcLastMouseWindow->GetFlags() & WND_SYSTEM ) == 0 )
		pcMouseWnd = s_pcLastMouseWindow;

	if( pcActiveWindow == pcActiveAppWindow )
		pcActiveAppWindow = NULL;

	if( pcActiveWindow != NULL && pcMouseWnd != pcActiveWindow )
	{
		pcActiveWindow->MouseUp( pcEvent, false );
	}
	if( pcActiveAppWindow != NULL && pcMouseWnd != pcActiveAppWindow )
	{
		pcActiveAppWindow->MouseUp( pcEvent, false );
	}
	if( pcMouseWnd != NULL )
	{
		pcMouseWnd->MouseUp( pcEvent, true );
	}
	
	if( s_bIsDragging )
	{
		SrvSprite::Hide();
		delete s_pcDragSprite;

		s_cDragMessage.MakeEmpty();
		s_bIsDragging = false;
		SrvSprite::Unhide();
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::HandleInputEvent( Message * pcEvent )
{
	g_cLayerGate.Close();
	Point cMousePos;

	pcEvent->FindPoint( "_scr_pos", &cMousePos );

	if( pcEvent->GetCode() == M_MOUSE_MOVED )
	{
		HandleMouseMoved( cMousePos, pcEvent );
	}
	else if( pcEvent->GetCode() == M_MOUSE_DOWN )
	{
		int32_t nButton;

		if( pcEvent->FindInt32( "_button", &nButton ) != 0 )
		{
			fprintf( stderr, "Error: SrvWindow::HandleInputEvent() M_MOUSE_DOWN message has no _button field\n" );
		}
		HandleMouseDown( cMousePos, nButton, pcEvent );
	}
	else if( pcEvent->GetCode() == M_MOUSE_UP )
	{
		int32_t nButton;

		if( pcEvent->FindInt32( "_button", &nButton ) != 0 )
		{
			fprintf( stderr, "Error: SrvWindow::HandleInputEvent() M_MOUSE_UP message has no _button field\n" );
		}
		HandleMouseUp( cMousePos, nButton, pcEvent );
	}
	else if( pcEvent->GetCode() == M_WHEEL_MOVED )
	{
		if( s_pcLastMouseWindow != NULL && s_pcLastMouseWindow->m_pcAppTarget != NULL )
		{
			Message cMsg( *pcEvent );

			cMsg.AddPointer( "_widget", s_pcLastMouseWindow->m_pcTopView->GetUserObject() );
			if( s_pcLastMouseWindow->m_pcAppTarget->SendMessage( &cMsg ) < 0 )
			{
				fprintf( stderr, "Error: SrvWindow::HandleInputEvent() failed to send M_WHEEL_MOVED event to %s\n", s_pcLastMouseWindow->m_cTitle.c_str() );
			}
		}
	}
	else
	{
		SrvWindow *pcWnd = get_active_window( false );

		if( pcWnd != NULL && pcWnd->m_pcAppTarget != NULL )
		{
			Message cMsg( *pcEvent );

			cMsg.AddPointer( "_widget", pcWnd->m_pcTopView->GetUserObject() );
			if( pcWnd->m_pcAppTarget->SendMessage( &cMsg ) < 0 )
			{
				fprintf( stderr, "Error: SrvWindow::HandleInputEvent() failed to send event %d to %s\n", pcEvent->GetCode(), pcWnd->m_cTitle.c_str(  ) );
			}
		}
	}
	g_cLayerGate.Open();
}

void SrvWindow::HandleMouseTransaction()
{
	Point cMousePos = InputNode::GetMousePos();
	Layer *pcView = g_pcTopView->GetChildAt( cMousePos );
	SrvWindow *pcWnd = ( pcView != NULL ) ? pcView->GetWindow() : NULL;

	if( pcWnd != s_pcLastMouseWindow )
	{
		InputNode::RepeatMousePos();
	}
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool SrvWindow::DispatchMessage( Message * pcReq )
{
	switch ( pcReq->GetCode() )
	{
	case WR_CREATE_VIEW:
		{
			Layer *pcParent;
			int32_t hParentView = -1;

			pcReq->FindInt32( "parent_view", &hParentView );

			g_cLayerGate.Close();
			pcParent = FindView( hParentView );

			if( pcParent != NULL )
			{
				const char *pzName;
				Rect cFrame;
				uint32_t nFlags = 0;
				void *pUserObject;
				int nHideCount = 0;

				pcReq->FindString( "name", &pzName );
				pcReq->FindInt( "flags", &nFlags );
				pcReq->FindPointer( "user_object", &pUserObject );
				pcReq->FindRect( "frame", &cFrame );


				pcReq->FindInt( "hide_count", &nHideCount );

				Layer *pcView = new Layer( this, pcParent, pzName, cFrame, nFlags, pUserObject );

				pcReq->FindColor32( "fg_color", &pcView->m_sFgColor );
				pcReq->FindColor32( "bg_color", &pcView->m_sBgColor );
				pcReq->FindColor32( "er_color", &pcView->m_sEraseColor );
				pcReq->FindPoint( "scroll_offset", &pcView->m_cScrollOffset );
				pcView->m_cIScrollOffset = static_cast < IPoint > ( pcView->m_cScrollOffset );

				pcView->m_nHideCount += nHideCount;

				Message cReply;

				cReply.AddInt32( "handle", pcView->GetHandle() );
				cReply.AddInt32( "error", 0 );

				pcReq->SendReply( &cReply );
				pcParent->UpdateRegions();
				SrvWindow::HandleMouseTransaction();
			}
			else
			{
				fprintf( stderr, "Error: Attempt to create view with invalid parent %d\n", hParentView );
				Message cReply;

				cReply.AddInt32( "error", -EINVAL );
				pcReq->SendReply( &cReply );
			}
			g_cLayerGate.Open();
			break;
		}
	case WR_DELETE_VIEW:
		{
			Layer *pcView;
			int hView = -1;

			pcReq->FindInt( "handle", &hView );
			g_cLayerGate.Close();
			SrvSprite::Hide();
			if( m_pcTopView->GetHandle() != hView )
			{
				pcView = FindView( hView );
				if( pcView != NULL )
				{
					Layer *pcParent = pcView->GetParent();

					pcView->RemoveThis();

					delete pcView;

					if( pcParent != NULL )
					{
						pcParent->UpdateRegions( true );
					}
					SrvWindow::HandleMouseTransaction();
				}
				else
				{
					fprintf( stderr, "Error : Attempt to delete invalid view %d\n", hView );
				}
			}
			else
			{
				m_pcTopView->SetUserObject( NULL );
			}
			SrvSprite::Unhide();
			g_cLayerGate.Open();
			break;
		}
	case WR_SET_TITLE:
		{
			const char *pzTitle;

			if( pcReq->FindString( "title", &pzTitle ) < 0 )
			{
				fprintf( stderr, "Error: WR_SET_TITLE message have no 'title' field\n" );
				break;
			}
			g_cLayerGate.Close();
			m_cTitle = pzTitle;
			if( m_pcDecorator != NULL )
			{
				m_pcDecorator->SetTitle( m_cTitle.c_str() );
				g_pcTopView->RedrawLayer( m_pcWndBorder, m_pcWndBorder, false );
			}
			name_thread( String ().Format( "W:%.62s", pzTitle ).c_str(  ) );

			g_cLayerGate.Open();
			
			/* Send event */
			PostEvent();
			break;
		}
	case WR_SET_FLAGS:
		{
			if( m_pcWndBorder != NULL )
			{
				int32_t nFlags = m_nFlags;

				pcReq->FindInt32( "flags", &nFlags );

				g_cLayerGate.Close();

				m_nFlags = nFlags;
				Rect cFrame = GetFrame();

				m_pcWndBorder->SetFlags( nFlags );
				SetFrame( cFrame );
				if( cFrame != GetFrame() )
				{
					SrvSprite::Hide();
					g_pcTopView->UpdateRegions( false );
					SrvWindow::HandleMouseTransaction();
					SrvSprite::Unhide();
				}
				else
				{
					m_pcWndBorder->UpdateIfNeeded();
				}
				g_cLayerGate.Open();
			}
			break;
		}
	case WR_SET_SIZE_LIMITS:
		{
			if( m_pcWndBorder != NULL )
			{
				Point cMinSize( 0.0f, 0.0f );
				Point cMaxSize( FLT_MAX, FLT_MAX );

				pcReq->FindPoint( "min_size", &cMinSize );
				pcReq->FindPoint( "max_size", &cMaxSize );
				m_pcWndBorder->SetSizeLimits( cMinSize, cMaxSize );
			}
			break;
		}
	case WR_SET_ALIGNMENT:
		{
			if( m_pcWndBorder != NULL )
			{
				IPoint cSize( 1, 1 );
				IPoint cSizeOff( 0, 0 );
				IPoint cPos( 1, 1 );
				IPoint cPosOff( 0, 0 );

				pcReq->FindIPoint( "size", &cSize );
				pcReq->FindIPoint( "size_off", &cSizeOff );
				pcReq->FindIPoint( "pos", &cPos );
				pcReq->FindIPoint( "pos_off", &cPosOff );
				if( cSize.x < 1 )
					cSize.x = 1;
				if( cSize.y < 1 )
					cSize.y = 1;
				if( cPos.x < 1 )
					cPos.x = 1;
				if( cPos.y < 1 )
					cPos.y = 1;

				m_pcWndBorder->SetAlignment( cSize, cSizeOff, cPos, cPosOff );
			}
			break;
		}
	case WR_MAKE_FOCUS:
		{
			bool bFocus = true;

			if( pcReq->FindBool( "focus", &bFocus ) < 0 )
			{
				fprintf( stderr, "Error: WR_MAKE_FOCUS message have no 'focus' field\n" );
				break;
			}
			g_cLayerGate.Close();
			MakeFocus( bFocus );
			if( GetTopView()->GetParent() )
			{
				GetTopView()->GetParent()->UpdateRegions( false );
				SrvWindow::HandleMouseTransaction();
			}
			g_cLayerGate.Open();
			break;
		}
	case WR_TOGGLE_VIEW_DEPTH:
		{
			Layer *pcView;
			int hView = -1;

			pcReq->FindInt( "view", &hView );

			g_cLayerGate.Close();
			pcView = FindView( hView );

			if( pcView != NULL )
			{
				Layer *pcParent = pcView->GetParent();

				if( pcParent != NULL )
				{
					if( m_pcWndBorder != NULL && pcView == m_pcTopView )
					{
						pcView = m_pcWndBorder;
						pcView->ToggleDepth();
						pcParent->UpdateRegions( false );
					}
				}
			}
			SrvWindow::HandleMouseTransaction();
			g_cLayerGate.Open();

			Message cReply;

			pcReq->SendReply( &cReply );
			break;
		}
	case WR_BEGIN_DRAG:
		{
			SrvBitmap *pcBitmap = NULL;
			int hBitmap = -1;
			Rect cBounds( 0, 0, 0, 0 );
			Point cHotSpot( 0, 0 );

			if( pcReq->FindInt( "bitmap", &hBitmap ) < 0 )
			{
				fprintf( stderr, "No 'bitmap' field in WR_BEGIN_DRAG message\n" );
				break;
			}
			if( pcReq->FindPoint( "hot_spot", &cHotSpot ) < 0 )
			{
				fprintf( stderr, "No 'hot_spot' field in WR_BEGIN_DRAG message\n" );
				break;
			}

			if( hBitmap == -1 && pcReq->FindRect( "bounds", &cBounds ) < 0 )
				break;

			g_cLayerGate.Close();
			if( hBitmap != -1 )
			{
				pcBitmap = m_pcApp->GetBitmap( hBitmap );
				if( pcBitmap == NULL )
				{
					g_cLayerGate.Open();
					Message cReply;
					cReply.AddInt32( "error", -EINVAL );
					pcReq->SendReply( &cReply );
					break;
				}
			}
			if( s_bIsDragging == false )
			{
				s_pcDragSprite = new SrvSprite( static_cast < IRect > ( cBounds ), static_cast < IPoint > ( InputNode::GetMousePos() ), static_cast < IPoint > ( cHotSpot ), g_pcTopView->GetBitmap(  ), pcBitmap );
				pcReq->FindMessage( "data", &s_cDragMessage );
				s_cDragMessage.AddPoint( "_hot_spot", cHotSpot );
				s_bIsDragging = true;
			}
			g_cLayerGate.Open();
			Message cReply;

			pcReq->SendReply( &cReply );
			break;
		}
	case WR_GET_MOUSE:
		{
			Message cReply;

			cReply.AddPoint( "position", InputNode::GetMousePos() );
			cReply.AddInt32( "buttons", InputNode::GetMouseButtons() );
			pcReq->SendReply( &cReply );
			break;
		}
	case WR_SET_MOUSE_POS:
		{
			Point cPos;

			if( pcReq->FindPoint( "position", &cPos ) == 0 )
			{
				InputNode::SetMousePos( cPos );
			}
			break;
		}
	case WR_SET_ICON:
		{
			int hHandle = -1;
			bool bChanged = false;
			if( pcReq->FindInt( "handle", &hHandle ) == 0 )
			{
				g_cLayerGate.Close();
				SrvBitmap *pcBitmap = hHandle == -1 ? NULL : m_pcApp->GetBitmap( hHandle );
				if( hHandle == -1 || ( pcBitmap != NULL && ( pcBitmap->m_nFlags & Bitmap::SHARE_FRAMEBUFFER ) ) )
				{
					if( pcBitmap != NULL )
						pcBitmap->AddRef();
					if( m_pcIcon != NULL )
						m_pcIcon->Release();
					m_pcIcon = pcBitmap;
					bChanged = true;
				}
				g_cLayerGate.Open();
			}
			if( bChanged )
				PostEvent( true );
			if( pcReq->IsSourceWaiting() )
			{
				Message cReply( M_REPLY );
				cReply.AddInt32( "error", bChanged ? 0 : -EINVAL );
				pcReq->SendReply( &cReply );
			}
			break;
		}
	case WR_GET_ICON:
		{
			/* Publish only the Dock-sized image, never the application's
			 * raster. This window holds a reference even after the client
			 * has deleted the bitmap. */
			Message cReply;
			if( m_pcEvent != NULL && m_pcIcon != NULL && m_pcIcon->m_nWidth > 0 && m_pcIcon->m_nHeight > 0 &&
				( m_pcIcon->m_eColorSpc == CS_RGB32 || m_pcIcon->m_eColorSpc == CS_RGBA32 ) )
			{
				uint32_t anIcon[24][24];
				for( int y = 0; y < 24; ++y )
				{
					int nRow = ( int64_t )y * m_pcIcon->m_nHeight / 24;
					const uint32_t *pRow = ( const uint32_t * )( m_pcIcon->m_pRaster + nRow * m_pcIcon->m_nBytesPerLine );
					for( int x = 0; x < 24; ++x )
						anIcon[y][x] = pRow[( int64_t )x * m_pcIcon->m_nWidth / 24];
				}
				cReply.AddData( "pixels", T_RAW, anIcon, sizeof( anIcon ) );
			}
			pcReq->SendReply( &cReply );
			break;
		}
	case WR_ACTIVATE:
		{
			g_cLayerGate.Close();
			if( ( GetTopView()->IsVisible() || ( GetTopView()->m_nHideCount == 1 && IsMinimized() ) )
				&& !GetTopView()->IsBackdrop() && GetTopView()->GetParent() )
				{
					MakeFocus( true );
					GetTopView()->MoveToFront();
					GetTopView()->GetParent()->UpdateRegions( false );

					SrvWindow::HandleMouseTransaction();
				}
			g_cLayerGate.Open();
			break;
		}
	case WR_MINIMIZE:
		{
			g_cLayerGate.Close();
			if( GetTopView()->IsVisible() && !IsMinimized()
				&& !GetTopView()->IsBackdrop() && GetTopView()->GetParent() )
				{
					SetMinimized( true );
					Show( false );
					remove_from_focusstack( this );
					GetTopView()->GetParent()->UpdateRegions( false );
					SrvWindow::HandleMouseTransaction();
				}
			g_cLayerGate.Open();
			break;
		}
	case AR_CLOSE_WINDOW:
		{
			ForgetApp();
			if( pcReq->IsSourceWaiting() )
				pcReq->SendReply( M_REPLY );
			return( false );
		}
	}
	return ( true );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

bool SrvWindow::DispatchMessage( const void *psMsg, int nCode )
{
	bool bDoLoop = true;

	switch ( nCode )
	{
	case WR_CREATE_VIEW:
	case WR_DELETE_VIEW:
	case WR_SET_TITLE:
	case WR_SET_FLAGS:
	case WR_SET_SIZE_LIMITS:
	case WR_SET_ALIGNMENT:
	case WR_MAKE_FOCUS:
	case WR_TOGGLE_VIEW_DEPTH:
	case WR_BEGIN_DRAG:
	case WR_GET_MOUSE:
	case WR_SET_MOUSE_POS:
	case WR_SET_ICON:
	case WR_GET_ICON:
	case WR_ACTIVATE:
	case WR_MINIMIZE:
	case AR_CLOSE_WINDOW:
		{
			try
			{
				Message cReq( psMsg );

				bDoLoop = DispatchMessage( &cReq );
			}
			catch( ... )
			{
				fprintf( stderr, "Error: DispatchMessage() catched exception while unflatting message\n" );
			}
			break;
		}
	case WR_RENDER:
		R_Render( ( WR_Render_s * ) psMsg );
		break;
	case WR_PAINT_FINISHED:
		{
			/* Called by libsyllable after it has processed one paint message. We will update
			our window if the pending paint counter goes 0 */
			
			
			m_nPendingPaintCounter--;
			if( m_nPendingPaintCounter < 0 )
			{
				fprintf( stderr, "Error: SrvWindow::DispatchMessage() invalid paint counter\n" );
				m_nPendingPaintCounter = 0;
			}
			if( m_nPendingPaintCounter == 0 )
			{
				g_cLayerGate.Close();
				g_pcTopView->UpdateIfNeeded();
				if( g_pcWinSelector != NULL )
					g_pcWinSelector->UpdateWindow( this );
				g_cLayerGate.Open();
			}
			break;
		}
	case WR_WND_MOVE_REPLY:
		if( m_pcWndBorder != NULL )
		{
			m_pcWndBorder->WndMoveReply( m_pcAppTarget );
		}
		break;
	case WR_GET_PEN_POSITION:
		{
			const WR_GetPenPosition_s *psReq = static_cast < const WR_GetPenPosition_s * >( psMsg );
			WR_GetPenPositionReply_s sReply = {};

			g_cLayerGate.Lock();
			Layer *pcView = FindView( psReq->m_hViewHandle );

			if( pcView != NULL )
			{
				sReply.m_cPos = pcView->GetPenPosition();
			}
			else
			{
				fprintf( stderr, "Error: SrvWindow::DispatchMessage() request for pen position in invalid view %08x\n", psReq->m_hViewHandle );
			}
			g_cLayerGate.Unlock();
			send_msg( psReq->m_hReply, 0, &sReply, sizeof( sReply ) );
			break;
		}
	case M_QUIT:
		{
			bDoLoop = false;
			ForgetApp();
			break;
		}
	
	default:
		fprintf( stderr, "Warning : SrvWindow::DispatchMessage() Unknown command %d\n", nCode );
		break;
	}
	return ( bDoLoop );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::Loop( void )
{
	char* pMsg = new char[8192];
	size_t nSize, nOldSize = 8192;
	bool bDoLoop = true;

	while( bDoLoop )
	{
		uint32_t nCode;

		nSize = std::max( (int)get_msg_size( m_hMsgPort ), 8192 );
		if( nSize != nOldSize )
		{
			delete[]pMsg;
			pMsg = new char[nSize];
		}
		nOldSize = nSize;

		if( get_msg( m_hMsgPort, &nCode, pMsg, nSize ) >= 0 )
			bDoLoop = DispatchMessage( pMsg, nCode );
	}
	delete[]pMsg;
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::Entry( void *pData )
{
	SrvWindow *pcWindow = ( SrvWindow * ) pData;

	signal( SIGINT, SIG_IGN );
	signal( SIGQUIT, SIG_IGN );
	signal( SIGTERM, SIG_IGN );

	pcWindow->Loop();

	SrvApplication *pcApp = pcWindow->GetApp();

	__assertw( NULL != pcApp );

	AR_DeleteWindow_s sReq;

	sReq.pcWindow = pcWindow;

	send_msg( pcApp->GetReqPort(), AR_DELETE_WINDOW, &sReq, sizeof( sReq ) );
}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void SrvWindow::Run()
{
	start_thread( String ().Format( "W:%.62s", m_cTitle.c_str(  ) ).c_str(  ), DISPLAY_PRIORITY, Entry, this );
}


