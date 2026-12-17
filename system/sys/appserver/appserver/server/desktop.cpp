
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
#include <dlfcn.h>
#include <dirent.h>
#include <assert.h>

#include <syllable/areas.h>
#include <syllable/framebuffer.h>

#include <gui/desktop.h>
#include <gui/window.h>

#include <util/message.h>
#include <util/messenger.h>

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "assertw.h"
#include "swindow.h"
#include "sapplication.h"
#include "wndborder.h"
#include "layer.h"
#include "server.h"
#include "config.h"
#include "desktop.h"
#include "bitmap.h"
#include "sprite.h"
#include "inputnode.h"



#include <set>
#include <algorithm>

using namespace os;

#define POINTER_WIDTH 11
#define POINTER_HEIGHT 18


uint8_t g_anMouseImg[] = {
"\377\377\377\377\377\377\377\377\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
  "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\377\377\377\377\246\246\246\377\377\377"
  "\377\377\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
  "\377\377\377\377\2\2\2\377\246\246\246\377\377\377\377\377\0\0\0\0\0\0\0"
  "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\377\377\377\377\14\14\14\377I"
  "II\377\246\246\246\377\377\377\377\377\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
  "\0\0\0\0\0\0\0\377\377\377\377\24\24\24\377]]]\377...\377\246\246\246\377"
  "\377\377\377\377\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\377\377\377\377"
  "\34\34\34\377lll\377\40\40\40\377---\377\246\246\246\377\377\377\377\377"
  "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\377\377\377\377%%%\377\201\201\201\377L"
  "LL\377\40\40\40\377\"\"\"\377\246\246\246\377\377\377\377\377\0\0\0\0\0\0"
  "\0\0\0\0\0\0\377\377\377\377+++\377\215\215\215\377bbb\377%%%\377\24\24\24"
  "\377\24\24\24\377\246\246\246\377\377\377\377\377\0\0\0\0\0\0\0\0\377\377"
  "\377\377%%%\377\207\207\207\377iii\377+++\377\21\21\21\377\7\7\7\377\7\7"
  "\7\377\246\246\246\377\377\377\377\377\0\0\0\0\377\377\377\377\34\34\34\377"
  "www\377___\377\"\"\"\377\15\15\15\377\2\2\2\377\2\2\2\377\2\2\2\377\246\246"
  "\246\377\377\377\377\377\377\377\377\377666\377___\377'''\377999\377555\377"
  "\346\346\346\377\377\377\377\377\377\377\377\377\377\377\377\377\377\377"
  "\377\377\377\377\377\377\14\14\14\377+++\377\314\314\314\377\215\215\215"
  "\377===\377\246\246\246\377\354\354\354\377\0\0\0\0\0\0\0\0\0\0\0\0\377\377"
  "\377\377\7\7\7\377\315\315\315\377\373\373\373\377\324\324\324\377DDD\377"
  "EEE\377\365\365\365\377\0\0\0\0\0\0\0\0\0\0\0\0\377\377\377\377\312\312\312"
  "\377\362\362\362\377\0\0\0\0\375\375\375\377]]]\377---\377\304\304\304\377"
  "\335\335\335\377\0\0\0\0\0\0\0\0\377\377\377\377\363\363\363\377\0\0\0\0"
  "\0\0\0\0\352\352\352\377\267\267\267\377---\377PPP\377\373\373\373\377\0"
  "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\357\357\357\377(("
  "(\377\26\26\26\377\334\334\334\377\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0"
  "\0\0\0\0\0\0\0\0\0\363\363\363\377\223\223\223\377///\377\323\323\323\377"
  "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\356\356"
  "\356\377\375\375\375\377\0\0\0\0\0\0\0\0\0\0\0\0"
};

SrvBitmap *g_pcScreenBitmap = NULL;
int g_nFrameBufferArea = -1;

static int g_nActiveDesktop = -1;
static int g_nPrevDesktop = 1;

#define FOCUS_STACK_SIZE  32

static struct Desktop
{
	SrvWindow *m_pcFirstWindow;
	SrvWindow *m_pcFirstSystemWindow;
	SrvWindow *m_pcActiveWindow;
	SrvWindow *m_apcFocusStack[FOCUS_STACK_SIZE];
	os::Rect m_cMaxWindowFrame;
} g_asDesktops[32];

/* Which of the driver's modes it has started with, or -1 */
static int g_nDefaultMode = -1;

SrvWindow *get_first_window( int nDesktop )
{
	return ( g_asDesktops[nDesktop].m_pcFirstWindow );
}

SrvWindow *get_active_window( bool bIgnoreSystemWindows )
{
	if( bIgnoreSystemWindows == false && g_asDesktops[g_nActiveDesktop].m_pcFirstSystemWindow != NULL )
	{
		return ( g_asDesktops[g_nActiveDesktop].m_pcFirstSystemWindow );
	}
	else
	{
		return ( g_asDesktops[g_nActiveDesktop].m_pcActiveWindow );
	}
}

void set_active_window( SrvWindow * pcWindow, bool bNotifyPrevious )
{
	if( pcWindow != NULL && ( ( pcWindow->GetFlags() & WND_SYSTEM ) || !( pcWindow->GetDesktopMask() & ( 1 << g_nActiveDesktop ) ) ) )
	{
		return;
	}
	if( pcWindow == NULL && g_asDesktops[g_nActiveDesktop].m_pcFirstSystemWindow != NULL )
	{
		if( !bNotifyPrevious )
			g_asDesktops[g_nActiveDesktop].m_pcActiveWindow = NULL;
		return;
	}
	if( ( pcWindow == g_asDesktops[g_nActiveDesktop].m_pcActiveWindow ) && ( pcWindow != NULL )  )
	{
		return;
	}
	SrvWindow *pcPrevious = g_asDesktops[g_nActiveDesktop].m_pcActiveWindow;

	if( pcWindow == NULL )
	{
		g_asDesktops[g_nActiveDesktop].m_pcActiveWindow = g_asDesktops[g_nActiveDesktop].m_apcFocusStack[0];
		memmove( &g_asDesktops[g_nActiveDesktop].m_apcFocusStack[0], &g_asDesktops[g_nActiveDesktop].m_apcFocusStack[1], sizeof( SrvWindow * ) * ( FOCUS_STACK_SIZE - 1 ) );
		g_asDesktops[g_nActiveDesktop].m_apcFocusStack[FOCUS_STACK_SIZE - 1] = NULL;
	}
	else
	{
		memmove( &g_asDesktops[g_nActiveDesktop].m_apcFocusStack[1], &g_asDesktops[g_nActiveDesktop].m_apcFocusStack[0], sizeof( SrvWindow * ) * ( FOCUS_STACK_SIZE - 1 ) );
		g_asDesktops[g_nActiveDesktop].m_apcFocusStack[0] = g_asDesktops[g_nActiveDesktop].m_pcActiveWindow;
		g_asDesktops[g_nActiveDesktop].m_pcActiveWindow = pcWindow;
	}
	if( pcPrevious != g_asDesktops[g_nActiveDesktop].m_pcActiveWindow )
	{
		if( bNotifyPrevious && pcPrevious != NULL )
		{
			pcPrevious->WindowActivated( false );
		}
		if( g_asDesktops[g_nActiveDesktop].m_pcActiveWindow != NULL )
		{
			g_asDesktops[g_nActiveDesktop].m_pcActiveWindow->WindowActivated( true );
		}
	}
	if( pcPrevious != NULL && pcWindow == NULL )
		__assertw( g_asDesktops[g_nActiveDesktop].m_pcActiveWindow != pcPrevious );
}

/* Sets the mode, which all desktops have. When the driver does not have it, as
 * on another machine than the settings were made on, it stays with the one that
 * it has; any mode is better than none. Returns whether it is the wanted one. */
static bool setup_screenmode( const screen_mode & sMode )
{
	std::vector < screen_mode > cModes = { sMode, g_pcDispDrv->GetCurrentScreenMode() };
	screen_mode sOther;
	uint i;

	for( int j = 0; j < g_pcDispDrv->GetScreenModeCount(); ++j )
	{
		if( g_pcDispDrv->GetScreenModeDesc( j, &sOther ) )
		{
			cModes.push_back( sOther );
		}
	}
	for( i = 0; i < cModes.size() && g_pcDispDrv->SetScreenMode( cModes[i] ) != 0; ++i )
	{
		fprintf( stderr, "Error: Failed to set screen mode %dx%d %dbpp\n", cModes[i].m_nWidth, cModes[i].m_nHeight, BitsPerPixel( cModes[i].m_eColorSpace ) );
	}
	if( i == cModes.size() )
	{
		fprintf( stderr, "Error: All screen modes failed. Game over!\n" );
		fprintf( stderr, "Terminating application server...\n" );
		exit( 1 );
	}

	AreaInfo_s sFBAreaInfo;
	const screen_mode sNewMode = g_pcDispDrv->GetCurrentScreenMode();

	get_area_info( g_nFrameBufferArea, &sFBAreaInfo );
	g_pcScreenBitmap->m_nWidth = sNewMode.m_nWidth;
	g_pcScreenBitmap->m_nHeight = sNewMode.m_nHeight;
	g_pcScreenBitmap->m_nBytesPerLine = sNewMode.m_nBytesPerLine;
	g_pcScreenBitmap->m_eColorSpc = sNewMode.m_eColorSpace;
	g_pcScreenBitmap->m_pRaster = ( ( uint8_t * )sFBAreaInfo.pAddress ) + g_pcDispDrv->GetFramebufferOffset();
	g_pcScreenBitmap->m_nVideoMemOffset = g_pcDispDrv->GetFramebufferOffset();
	return ( i == 0 );
}

/* The windows of the desktop after the room for them has changed from cOldRoom
 * to what it is now: a maximized one has the new room, and with bScreen, when
 * the screen has another size, one that is now outside comes in. One without a
 * border places itself. */
static void follow_room( int nDesktop, const Rect & cOldRoom, bool bScreen )
{
	for( SrvWindow * pcWindow = g_asDesktops[nDesktop].m_pcFirstWindow; pcWindow != NULL; pcWindow = pcWindow->m_asDTState[nDesktop].m_pcNextWindow )
	{
		/* One that is on several desktops follows the one that is shown, or the first */
		const uint32_t nMask = pcWindow->GetDesktopMask();

		if( nDesktop != g_nActiveDesktop && ( nMask & ( ( 1U << nDesktop ) - 1 ) || nMask & ( 1U << g_nActiveDesktop ) ) )
		{
			continue;
		}
		if( ( pcWindow->GetFlags() & WND_NO_BORDER ) == 0 )
		{
			pcWindow->GetWndBorder()->FollowRoom( pcWindow->GetAppTarget(), cOldRoom, g_asDesktops[nDesktop].m_cMaxWindowFrame, bScreen );
			if( nDesktop != g_nActiveDesktop )
			{
				for( SrvWindow::DeskTopState_s & sState : pcWindow->m_asDTState )
				{
					sState.m_cFrame = pcWindow->GetFrame();
				}
			}
		}
		if( bScreen )
		{
			pcWindow->ScreenModeChanged( IPoint( g_pcScreenBitmap->m_nWidth, g_pcScreenBitmap->m_nHeight ), g_pcScreenBitmap->m_eColorSpc );
		}
	}
}

/* Changes the mode. False when the driver refused it and the old one is back. */
bool set_screenmode( const screen_mode & sMode )
{
	const IPoint cOldSize( g_pcScreenBitmap->m_nWidth, g_pcScreenBitmap->m_nHeight );
	const color_space eOldSpace = g_pcScreenBitmap->m_eColorSpc;

	SrvSprite::Hide();
	g_pcTopView->FreeBackbuffers();
	const bool bSet = setup_screenmode( sMode );
	const IPoint cSize( g_pcScreenBitmap->m_nWidth, g_pcScreenBitmap->m_nHeight );

	g_pcTopView->SetFrame( Rect( 0, 0, cSize.x - 1, cSize.y - 1 ) );
	if( g_pcScreenBitmap->m_eColorSpc != eOldSpace )
	{
		SrvSprite::ColorSpaceChanged();
	}
	for( int i = 0; i < 32; ++i )
	{
		/* What the dock has at an edge stays its own */
		const Rect cOldRoom = g_asDesktops[i].m_cMaxWindowFrame;

		g_asDesktops[i].m_cMaxWindowFrame.right += cSize.x - cOldSize.x;
		g_asDesktops[i].m_cMaxWindowFrame.bottom += cSize.y - cOldSize.y;
		follow_room( i, cOldRoom, true );
	}
	g_pcTopView->ScreenModeChanged();
	g_pcTopView->Invalidate( true );
	g_pcTopView->SetDirtyRegFlags();
	g_pcTopView->UpdateRegions();
	SrvSprite::Unhide();

	const Point cMousePos = InputNode::GetMousePos();

	InputNode::SetMousePos( Point( floor( cMousePos.x * cSize.x / cOldSize.x ), floor( cMousePos.y * cSize.y / cOldSize.y ) ) );
	return ( bSet );
}

int get_default_screenmode()
{
	return ( g_nDefaultMode );
}


//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void add_window_to_desktop( SrvWindow * pcWindow )
{
	uint32_t nMask = pcWindow->GetDesktopMask();

	for( int i = 0; i < 32; ++i )
	{
		if( nMask & ( 1 << i ) )
		{
			pcWindow->m_asDTState[i].m_pcNextWindow = g_asDesktops[i].m_pcFirstWindow;
			g_asDesktops[i].m_pcFirstWindow = pcWindow;

			if( pcWindow->GetFlags() & WND_SYSTEM )
			{
				pcWindow->m_asDTState[i].m_pcNextSystemWindow = g_asDesktops[i].m_pcFirstSystemWindow;
				g_asDesktops[i].m_pcFirstSystemWindow = pcWindow;
			}

			if( i == g_nActiveDesktop )
			{
				g_pcTopView->AddChild( pcWindow->GetTopView(), true );
			}
		}
	}


}

//----------------------------------------------------------------------------
// NAME:
// DESC:
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void remove_window_from_desktop( SrvWindow * pcWindow )
{
	uint32_t nMask = pcWindow->GetDesktopMask();

	for( int i = 0; i < 32; ++i )
	{
		if( nMask & ( 1 << i ) )
		{
			SrvWindow **ppcTmp;
			bool bFound = false;

			for( ppcTmp = &g_asDesktops[i].m_pcFirstWindow; *ppcTmp != NULL; ppcTmp = &( *ppcTmp )->m_asDTState[i].m_pcNextWindow )
			{
				if( *ppcTmp == pcWindow )
				{
					*ppcTmp = pcWindow->m_asDTState[i].m_pcNextWindow;
					pcWindow->m_asDTState[i].m_pcNextWindow = NULL;
					bFound = true;
					break;
				}
			}
			if( pcWindow->GetFlags() & WND_SYSTEM )
			{
				for( ppcTmp = &g_asDesktops[i].m_pcFirstSystemWindow; *ppcTmp != NULL; ppcTmp = &( *ppcTmp )->m_asDTState[i].m_pcNextSystemWindow )
				{
					if( *ppcTmp == pcWindow )
					{
						*ppcTmp = pcWindow->m_asDTState[i].m_pcNextSystemWindow;
						pcWindow->m_asDTState[i].m_pcNextSystemWindow = NULL;
						break;
					}
				}
			}
			for( int j = 0; j < FOCUS_STACK_SIZE; ++j )
			{
				if( g_asDesktops[i].m_apcFocusStack[j] == pcWindow )
				{
					for( int k = j; k < FOCUS_STACK_SIZE - 1; ++k )
					{
						g_asDesktops[i].m_apcFocusStack[k] = g_asDesktops[i].m_apcFocusStack[k + 1];
					}
					g_asDesktops[i].m_apcFocusStack[FOCUS_STACK_SIZE - 1] = NULL;
					j = j - 1;
				}
			}
			__assertw( bFound );
			if( i == g_nActiveDesktop )
			{
				pcWindow->GetTopView()->RemoveThis(  );
			}
			else
			{
				if( pcWindow == g_asDesktops[i].m_pcActiveWindow )
				{
					g_asDesktops[i].m_pcActiveWindow = NULL;
				}
			}
		}
	}
	if( pcWindow == get_active_window( true ) )
	{
		set_active_window( NULL, false );
	}
	
	if( pcWindow == get_active_window( true ) )
	{
		fprintf( stderr, "Deleted window still active %i %i\n", g_nActiveDesktop, (int)nMask );
		for( int j = 0; j < FOCUS_STACK_SIZE; ++j )
		{
			fprintf( stderr, "%x\n", (uint)g_asDesktops[g_nActiveDesktop].m_apcFocusStack[j] );
		}
	}


}

//----------------------------------------------------------------------------
// NAME: remove_from_focusstack
// DESC: Removes a window from the focus history, called when window is hidden.
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void remove_from_focusstack( SrvWindow * pcWindow )
{
	uint32_t nMask = pcWindow->GetDesktopMask();

	for( int i = 0; i < 32; ++i )
	{
		if( nMask & ( 1 << i ) )
		{
			for( int j = 0; j < FOCUS_STACK_SIZE; ++j )
			{
				if( g_asDesktops[i].m_apcFocusStack[j] == pcWindow )
				{
					for( int k = j; k < FOCUS_STACK_SIZE - 1; ++k )
					{
						g_asDesktops[i].m_apcFocusStack[k] = g_asDesktops[i].m_apcFocusStack[k + 1];
					}
					g_asDesktops[i].m_apcFocusStack[FOCUS_STACK_SIZE - 1] = NULL;
					j = j - 1;
				}
			}
		}
	}

	if( pcWindow == get_active_window( true ) )
	{
		set_active_window( NULL, false );
	}

}

//----------------------------------------------------------------------------
// NAME: set_desktop
// DESC: Activates the specified desktop. nDesktop: number of desktop to activate; bNotifyActiveWnd: if false, do not activate any windows on new desktop - this is used when moving a window between desktops
// NOTE:
// SEE ALSO:
//----------------------------------------------------------------------------

void set_desktop( int nDesktop, bool bNotifyActiveWnd )
{
	Layer *pcLayer;
	SrvWindow *pcPrev = NULL;

	if( nDesktop == g_nActiveDesktop )
	{
		return;
	}


//    SrvSprite::Hide();
	std::set < Layer * >cViews;

	if( g_nActiveDesktop != -1 )
	{
		g_nPrevDesktop = g_nActiveDesktop;

		while( ( pcLayer = g_pcTopView->GetTopChild() ) )
		{
			SrvWindow *pcWindow = pcLayer->GetWindow();
			__assertw( pcWindow != NULL );

			Rect cFrame = pcWindow->GetFrame();
			
			pcWindow->DesktopActivated( g_nPrevDesktop, false, IPoint( g_pcScreenBitmap->m_nWidth, g_pcScreenBitmap->m_nHeight ), g_pcScreenBitmap->m_eColorSpc );

			/* Save the old desktop's window list */
			if( pcPrev == NULL )
			{
				g_asDesktops[g_nActiveDesktop].m_pcFirstWindow = pcWindow;
			}
			else
			{
				pcPrev->m_asDTState[g_nActiveDesktop].m_pcNextWindow = pcWindow;
			}
			pcWindow->m_asDTState[g_nActiveDesktop].m_pcNextWindow = NULL;
			
			/* Save each window's position  */
			if( pcWindow->GetFlags() & WND_INDEP_DESKTOP_FRAMES )
			{ /* save frame position only for this desktop */
				pcWindow->m_asDTState[g_nActiveDesktop].m_cFrame = cFrame;
			}
			else
			{  /* save frame position to all desktops */
				for( int i = 0; i < 32; i++ )
				{
					pcWindow->m_asDTState[i].m_cFrame = cFrame;
				}
			}

			pcPrev = pcWindow;
			g_pcTopView->RemoveChild( pcLayer );

			cViews.insert( pcLayer );
		}
	}
	/* deactivate active window of old desktop */
	if( bNotifyActiveWnd && g_asDesktops[g_nActiveDesktop].m_pcActiveWindow != NULL ) { g_asDesktops[g_nActiveDesktop].m_pcActiveWindow->WindowActivated( false ); }
	
	g_nActiveDesktop = nDesktop;

	SrvWindow *pcWindow;

	for( pcWindow = g_asDesktops[nDesktop].m_pcFirstWindow; pcWindow != NULL; pcWindow = pcWindow->m_asDTState[nDesktop].m_pcNextWindow )
	{
		Layer *pcTopWid = pcWindow->GetTopView();

		g_pcTopView->AddChild( pcTopWid, false );
		/* Make sure all windows are unfocused */
		if( pcWindow->GetDecorator() ) pcWindow->GetDecorator()->SetFocusState( false );  /* GetDecorator() could be NULL for bitmap windows? */

		cViews.erase( pcTopWid );

		if( pcWindow->GetFrame() != pcWindow->m_asDTState[nDesktop].m_cFrame )
		{
			pcWindow->SetFrame( pcWindow->m_asDTState[nDesktop].m_cFrame );
			pcTopWid->Invalidate( true );  /* Window needs to be redrawn */
			Messenger *pcTarget = pcWindow->GetAppTarget();

			if( pcTarget != NULL )
			{
				Message cMsg( M_WINDOW_FRAME_CHANGED );

				cMsg.AddRect( "_new_frame", pcWindow->m_asDTState[nDesktop].m_cFrame );
				if( pcTarget->SendMessage( &cMsg ) < 0 )
				{
					fprintf( stderr, "Error: set_desktop() failed to send M_WINDOW_FRAME_CHANGED to %s\n", pcWindow->GetTitle() );
				}
			}
		}
		pcWindow->DesktopActivated( nDesktop, true, IPoint( g_pcScreenBitmap->m_nWidth, g_pcScreenBitmap->m_nHeight ), g_pcScreenBitmap->m_eColorSpc );
	}
	/* Activate the new desktop's active window */
	if( bNotifyActiveWnd ) {
		if( g_asDesktops[nDesktop].m_pcActiveWindow != NULL ) {
			g_asDesktops[nDesktop].m_pcActiveWindow->WindowActivated( true );
		} else {  /* no previously active window; activate the desktop */
			for( pcWindow = g_asDesktops[nDesktop].m_pcFirstWindow; pcWindow != NULL; pcWindow = pcWindow->m_asDTState[nDesktop].m_pcNextWindow )
			{
				if( pcWindow != NULL && pcWindow->GetApp() != NULL && pcWindow->GetApp()->GetName() == "application/syllable-Desktop" ) break;
			}
			if( pcWindow != NULL ) pcWindow->MakeFocus( true );
		}
	}
	
	std::set < Layer * >::iterator i;
	for( i = cViews.begin(); i != cViews.end(  ); ++i )
	{
		( *i )->DeleteRegions();
	}
	SrvWindow::HandleMouseTransaction();
//    SrvSprite::Unhide();
}

int get_active_desktop()
{
	return ( g_nActiveDesktop );
}

int get_prev_desktop()
{
	return ( g_nPrevDesktop );
}

os::Rect get_desktop_max_window_frame( int nDesktop )
{
	if( nDesktop == os::Desktop::ACTIVE_DESKTOP )
		nDesktop = g_nActiveDesktop;
	__assertw( nDesktop >= 0 && nDesktop < 32 );
	return ( g_asDesktops[nDesktop].m_cMaxWindowFrame );
}

void set_desktop_max_window_frame( int nDesktop, os::Rect cFrame )
{
	if( nDesktop == os::Desktop::ACTIVE_DESKTOP )
		nDesktop = g_nActiveDesktop;
	__assertw( nDesktop >= 0 && nDesktop < 32 );
	const Rect cOldRoom = g_asDesktops[nDesktop].m_cMaxWindowFrame;

	if( cFrame == cOldRoom )
		return;
	g_asDesktops[nDesktop].m_cMaxWindowFrame = cFrame;
	follow_room( nDesktop, cOldRoom, false );
	if( nDesktop == g_nActiveDesktop )
	{
		SrvSprite::Hide();
		g_pcTopView->UpdateRegions( false );
		SrvSprite::Unhide();
	}
}

/* Takes the driver that the open graphics device nFd names, which keeps the
 * device open. False when it cannot be used; the device is closed then. */
static bool start_gfx_driver( int nFd, const char *pzDevPath )
{
	char zAppserverDriverPath[PATH_MAX] = "/usr/lib/appserver/video/";
	char zDriverPath[PATH_MAX];

	memset( zDriverPath, 0, PATH_MAX );

	/* every graphics device answers it; <syllable/framebuffer.h>
	 * names it for the frame buffer */
	if( ioctl( nFd, FB_IOCTL_GET_APPSERVER_DRIVER, &zDriverPath[0] ) != 0 )
	{
		fprintf( stderr, "Error: Failed to get the AppServer driver for %s\n", pzDevPath );
		close( nFd );
		return ( false );
	}
	strcat( zAppserverDriverPath, zDriverPath );

	fprintf( stderr, "Using AppServer driver %s\n", zDriverPath );

	/* Open the appserver driver */
	void *pLib = dlopen( zAppserverDriverPath, RTLD_NOW );

	if( pLib == NULL )
	{
		fprintf( stderr, "Error: Failed to load graphics driver %s: %s\n", zAppserverDriverPath, dlerror() );
		close( nFd );
		return ( false );
	}

	/* Get graphics driver init symbol */
	gfxdrv_init_func *pInitFunc = ( gfxdrv_init_func * )dlsym( pLib, "init_gfx_driver" );

	if( pInitFunc == NULL )
	{
		fprintf( stderr, "Error: Graphics driver %s does not export entry point init_gfx_driver()\n", zDriverPath );
		dlclose( pLib );
		close( nFd );
		return ( false );
	}
	/* Try to initialize the driver. The device stays open while
	 * its driver is used; a driver that fails goes with it. */
	DisplayDriver *pcDriver = NULL;

	try
	{
		pcDriver = pInitFunc( nFd );

		if( pcDriver != NULL )
		{
			g_nFrameBufferArea = pcDriver->Open();
			if( g_nFrameBufferArea >= 0 )
			{
				fprintf( stderr, "Using graphics driver %s\n", zDriverPath );
				g_pcDispDrv = pcDriver;
				return ( true );
			}
		}
	}
	catch( ... )
	{
	}
	delete pcDriver;
	dlclose( pLib );
	close( nFd );
	return ( false );
}

bool init_desktops()
{
	g_pcScreenBitmap = new SrvBitmap( 0, 0, CS_RGB32, NULL, 0 );
	g_pcScreenBitmap->m_bVideoMem = true;
	g_pcScreenBitmap->m_nFlags = Bitmap::NO_ALPHA_CHANNEL;

	fprintf( stderr, "Initialise graphics driver...\n" );

	/* The console's device is the screen that the boot loader left. It stays
	 * open whichever driver is used, which keeps the console from the screen
	 * and the keyboards; its own driver is only for when there is no other. */
	static const char zScreen[] = "framebuffer";
	static const char zScreenPath[] = "/dev/graphics/framebuffer";
	int nScreen = open( zScreenPath, O_RDWR );

	if( nScreen < 0 )
	{
		fprintf( stderr, "Failed to open %s: %s\n", zScreenPath, strerror( errno ) );
	}

	/* Iterate through the graphics driver nodes in /dev/graphics */
	DIR *pKernelDriverDir = opendir( "/dev/graphics" );

	if( pKernelDriverDir != NULL )
	{
		struct dirent *psEntry;

		while( g_pcDispDrv == NULL && ( psEntry = readdir( pKernelDriverDir ) ) != NULL )
		{
			if( strcmp( psEntry->d_name, "." ) == 0 || strcmp( psEntry->d_name, ".." ) == 0 || strcmp( psEntry->d_name, zScreen ) == 0 )
			{
				continue;
			}

			/* Build complete path */
			char zDevPath[PATH_MAX] = "/dev/graphics/";

			strcat( zDevPath, psEntry->d_name );

			/* Try to open the node */
			int nFd = open( zDevPath, O_RDWR );

			if( nFd < 0 )
			{
				fprintf( stderr, "Error: Failed to open graphics driver node %s\n", zDevPath );
				continue;
			}
			start_gfx_driver( nFd, zDevPath );
		}
		closedir( pKernelDriverDir );
	}
	if( g_pcDispDrv == NULL && nScreen >= 0 )
	{
		start_gfx_driver( nScreen, zScreenPath );
	}

	/* The VESA driver, which set modes through the BIOS in real mode,
	 * is gone with the real-mode calls: a screen needs a driver. */
	if( g_pcDispDrv == NULL )
	{
		fprintf( stderr, "Error: no graphics driver for any device in /dev/graphics\n" );
		exit( 1 );
	}

	AreaInfo_s sFBAreaInfo;
	get_area_info( g_nFrameBufferArea, &sFBAreaInfo );

	g_pcScreenBitmap->m_pcDriver = g_pcDispDrv;
	g_pcScreenBitmap->m_hArea = g_nFrameBufferArea;
	g_pcScreenBitmap->m_pRaster = ( uint8_t * )sFBAreaInfo.pAddress;

	/* Without a resolution in the settings it is the driver's own */
	const IPoint cResolution = AppserverConfig::GetInstance()->GetResolution();

	screen_mode sMode = g_pcDispDrv->GetCurrentScreenMode();
	screen_mode sOther;

	for( int i = 0; i < g_pcDispDrv->GetScreenModeCount(); ++i )
	{
		if( g_pcDispDrv->GetScreenModeDesc( i, &sOther ) && sOther.m_nWidth == sMode.m_nWidth && sOther.m_nHeight == sMode.m_nHeight && sOther.m_eColorSpace == sMode.m_eColorSpace )
		{
			g_nDefaultMode = i;
		}
	}
	if( cResolution.x > 0 )
	{
		sMode.m_nWidth = cResolution.x;
		sMode.m_nHeight = cResolution.y;
	}
	setup_screenmode( sMode );
	for( auto & sDesktop : g_asDesktops )
	{
		sDesktop.m_cMaxWindowFrame = Rect( 0, 0, g_pcScreenBitmap->m_nWidth - 1, g_pcScreenBitmap->m_nHeight - 1 );
	}

	g_nActiveDesktop = 0;
	g_pcTopView = new TopLayer( g_pcScreenBitmap );

	g_pcDispDrv->SetCursorBitmap( MPTR_RGB32, IPoint( 0, 0 ), g_anMouseImg, POINTER_WIDTH, POINTER_HEIGHT );
	g_pcDispDrv->MouseOn();
	return ( 0 );
}
