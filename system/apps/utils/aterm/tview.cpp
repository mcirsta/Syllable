/*
 *  aterm - x-term like terminal emulator for AtheOS
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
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

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>

#include <gui/requesters.h>
#include <gui/scrollbar.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/clipboard.h>
#include <util/message.h>
#include <util/messenger.h>

#include "tview.h"
#include "swindow.h"
#include "messages.h"

#define POINTER1_WIDTH  7
#define POINTER1_HEIGHT 14
#define POINTER2_WIDTH  9
#define POINTER2_HEIGHT 16

static uint8_t g_anMouseImg1[] = {
	0x02, 0x02, 0x02, 0x00, 0x02, 0x02, 0x02,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
	0x02, 0x02, 0x02, 0x00, 0x02, 0x02, 0x02
};

static uint8_t g_anMouseImg2[] = {
	0x03, 0x03, 0x03, 0x03, 0x00, 0x03, 0x03, 0x03, 0x03,
	0x03, 0x02, 0x02, 0x02, 0x03, 0x02, 0x02, 0x02, 0x03,
	0x03, 0x03, 0x03, 0x03, 0x02, 0x03, 0x03, 0x03, 0x03,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x03, 0x02, 0x03, 0x00, 0x00, 0x00,
	0x03, 0x03, 0x03, 0x03, 0x02, 0x03, 0x03, 0x03, 0x03,
	0x03, 0x02, 0x02, 0x02, 0x03, 0x02, 0x02, 0x02, 0x03,
	0x03, 0x03, 0x03, 0x03, 0x00, 0x03, 0x03, 0x03, 0x03,
};


int g_nDefaultAttribs = 0x07;	/* These attributes will be replaced by custom colors. */

#define DEBUG( level, fmt, args... ) do { if ( level < g_nDebugLevel ) printf( fmt, ## args ); } while(0)

const char *g_pzAboutText = "ATerm is a virtual terminal for Syllable.\n" "\n" "Version " VERSION "\n\n" "Copyright (C) 2004 Damien Daneels, Rick Caudill and Henrik Isaksson.\n" "Copyright (C) 1999 - 2001 Kurt Skauen\n\n" "This program is free software; you can redistribute it and/or modify\n" "it under the terms of the GNU General Public License as published by\n" "the Free Software Foundation; either version 2 of the License, or\n" "(at your option) any later version.\n" "\n" "This program is distributed in the hope that it will be useful,\n" "but WITHOUT ANY WARRANTY; without even the implied warranty of\n" "MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n" "GNU General Public License for more details.\n" "\n" "You should have received a copy of the GNU General Public License\n" "along with this program; if not, write to the Free Software\n" "Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA";


/**
 * Get text color
 *
 * Get text color for given attributes. If attribute is equal to attribute mask,
 * this method will returns the user normal text color.
 */
Color32_s TermView::GetAttrFgColor( int nAttrib )
{
	if( ( nAttrib & 0x0f ) == ( g_nDefaultAttribs & 0x0f ) )
	{
		return m_pcSettings->GetNormalTextColor();
	}
	else
	{
		return TermSettings::GetPaletteColor( nAttrib & 0x0f );
	}
}

/**
 * Get background color
 *
 * Get background color for given attributes. If attribute is equal to attribute mask,
 * this method will returns the user normal background color.
 */
Color32_s TermView::GetAttrBgColor( int nAttrib )
{
	if( ( nAttrib & 0xf0 ) == ( g_nDefaultAttribs & 0xf0 ) )
	{
		return m_pcSettings->GetNormalBackgroundColor();
	}
	else
	{
		return TermSettings::GetPaletteColor( ( nAttrib & ATTR_BG_MASK ) >> 4 );
	}
}

/**
 *
 */
TextLine::TextLine( int nLength, int32_t nChar, int nAttrib )
{
	m_nMaxLength = nLength;

	m_pCharMap = new int32_t[m_nMaxLength];
	m_pAttribMap = new int16_t[m_nMaxLength];

	Clear( 0, MAX, nChar, nAttrib );
}

/**
 * Makes the line as long as a wider window needs it
 */
void TextLine::Expand( int nLength )
{
	int nOldLength = m_nMaxLength;

	if( nLength <= nOldLength )
	{
		return;
	}

	int32_t *pCharMap = new int32_t[nLength];
	int16_t *pAttribMap = new int16_t[nLength];

	memcpy( pCharMap, m_pCharMap, nOldLength * sizeof( *pCharMap ) );
	memcpy( pAttribMap, m_pAttribMap, nOldLength * sizeof( *pAttribMap ) );
	delete[]m_pCharMap;
	delete[]m_pAttribMap;
	m_pCharMap = pCharMap;
	m_pAttribMap = pAttribMap;
	m_nMaxLength = nLength;
	Clear( nOldLength, MAX );
}

/**
 *
 */
TextLine::~TextLine()
{
	delete[]m_pCharMap;
	delete[]m_pAttribMap;
}

/**
 *
 */
void TextLine::Clear( int nStart, int nEnd, int32_t nChar, int nAttr )
{
	int i;

	if( nStart < 0 )
	{
		nStart = 0;
	}
	if( nStart >= m_nMaxLength )
	{
		nStart = m_nMaxLength - 1;
	}

	if( nEnd >= m_nMaxLength )
	{
		nEnd = m_nMaxLength - 1;
	}

	if( nEnd < 0 )
	{
		nEnd = 0;
	}

	for( i = nStart; i <= nEnd; ++i )
	{
		m_pCharMap[i] = nChar;
		m_pAttribMap[i] = nAttr;
	}
}

/**
 *
 */
TermView::TermView( const Rect & cFrame, TermSettings * pcSettings, const char *pzTitle, uint32_t nResizeMask, uint32_t nFlags ):View( cFrame, pzTitle, nResizeMask, nFlags )
{
	m_pcSettings = pcSettings;

	m_cCurCharMapSize = IPoint( 0, 0 );
	m_cCsrPos = m_cLastCsrPos = m_cSavedCsrPos = IPoint( 0, 0 );
	m_nSavedAttribs = g_nDefaultAttribs;

	m_nScrollTop = 0;
	m_nScrollBottom = 0;

	m_nCurrentBuffer = 0;
	m_nEscStringSize = 0;

	m_pBuffer = NULL;
	m_pPrevBuffer = NULL;
	m_pabModifiedLines = NULL;

	m_nCurAttrib = g_nDefaultAttribs;

	m_nMaxLineCount = 0;
	m_nTotLineCnt = 0;

	m_nScrollPos = 0;
	m_nBarRows = m_nBarLines = m_nBarPos = -1;
	m_bModified = true;
	m_nCharSet = 0;
	m_bInsertMode = false;
	m_bIsSelecting = false;
	m_bIsSelectingWords = false;
	m_bIsSelRangeValid = false;
	m_bIsSelRangeRect = false;
	m_nLastClickTime = 0;
	m_bAlternateCursorKeys = false;

	Menu *pcMenu = new Menu( Rect( 0, 0, 1, 1 ), "unnamed popup menu", ITEMS_IN_COLUMN );
	pcMenu->AddItem( "About...", new Message( M_MENU_ABOUT ) );
	pcMenu->AddItem( "Settings...", new Message( M_MENU_SETTINGS ) );
	pcMenu->AddItem( new MenuSeparator() );
	pcMenu->AddItem( "Copy", new Message( M_MENU_COPY ), "CTRL+C" );
	pcMenu->AddItem( "Paste", new Message( M_MENU_PASTE ), "CTRL+V" );
	SetContextMenu( pcMenu );
}


/**
 *
 */
TermView::~TermView()
{
}

/**
 *
 */
void TermView::SetScrollWindow( int y1, int y2 )
{
	if( y1 < 0 )
		y1 = 0;
	if( y2 >= m_cCurCharMapSize.y )
		y2 = m_cCurCharMapSize.y - 1;


	m_nScrollTop = y1;
	m_nScrollBottom = y2;
}

/**
 *
 */
TextLine *TermView::GetLineBuf( int y, bool bWidthScroll ) const
{
	int nOffset = ( bWidthScroll ) ? m_nScrollPos : 0;

	if( ( m_cCurCharMapSize.y + nOffset - y - 1 ) < 0 || ( m_cCurCharMapSize.y + nOffset - y - 1 ) >= m_nTotLineCnt )
	{
		return ( NULL );
	}
	return ( m_pBuffer[m_cCurCharMapSize.y + nOffset - y - 1] );
}

/**
 *
 */
TextLine *TermView::GetPrevLineBuf( int y ) const
{
	return ( m_pPrevBuffer[m_cCurCharMapSize.y - y - 1] );
}

/**
 *
 */
void TermView::InvalidateLine( int y )
{
	y += m_nScrollPos;
	if( y >= 0 && y < m_cCurCharMapSize.y )
	{
		m_pabModifiedLines[y] = true;
	}
}

/**
 * Has RefreshDisplay() draw everything, also what did not change
 */
void TermView::InvalidateAll()
{
	for( int y = 0; y < m_cCurCharMapSize.y; ++y )
	{
		GetPrevLineBuf( y )->Clear( 0, TextLine::MAX, -1, 0 );
		m_pabModifiedLines[y] = true;
	}
	m_bModified = true;
}

/**
 *
 */
void TermView::AttachedToWindow( void )
{
	Font *pcFont = GetFont();

	if( NULL != pcFont )
	{
		pcFont->SetProperties( DEFAULT_FONT_FIXED );
		Flush();
	}

	GetFontHeight( &m_sFontHeight );

	m_cCharSize.x = GetStringWidth( "M" );
	m_cCharSize.y = m_sFontHeight.ascender + m_sFontHeight.descender + m_sFontHeight.line_gap + 1;

	GetContextMenu()->SetTargetForItems( this );
	MakeFocus( true );
}

/**
 *
 */
void TermView::ExpandCharMap( IPoint cNewSize )
{
	int nRows = m_cCurCharMapSize.y;
	int i;

	/* One cell more than the line shows, which the drawing looks at */
	for( i = 0; i < m_nTotLineCnt; ++i )
	{
		m_pBuffer[i]->Expand( cNewSize.x + 1 );
	}

	/* Line 0 of the buffer is the last one of the screen */
	if( cNewSize.y < nRows )
	{
		/* First the lines below the cursor go, then those at the top go
		 * out of the window */
		int nLess = nRows - cNewSize.y;
		int nBelow = std::min( nLess, nRows - 1 - m_cCsrPos.y );

		for( i = 0; i < nBelow; ++i )
		{
			delete m_pBuffer[i];
		}
		m_nTotLineCnt -= nBelow;
		memmove( m_pBuffer, m_pBuffer + nBelow, sizeof( *m_pBuffer ) * m_nTotLineCnt );
		m_cCsrPos.y -= nLess - nBelow;
	}
	else if( cNewSize.y > nRows )
	{
		/* First lines come back at the top, then there are new ones */
		int nMore = cNewSize.y - nRows;
		int nBack = std::min( nMore, m_nTotLineCnt - nRows );
		int nNew = nMore - nBack;

		if( m_nTotLineCnt + nNew > m_nMaxLineCount )
		{
			m_nMaxLineCount = m_nTotLineCnt + nNew + 100;

			TextLine **pNewBuf = new TextLine *[m_nMaxLineCount];

			std::copy( m_pBuffer, m_pBuffer + m_nTotLineCnt, pNewBuf );
			delete[]m_pBuffer;
			m_pBuffer = pNewBuf;
		}
		memmove( m_pBuffer + nNew, m_pBuffer, sizeof( *m_pBuffer ) * m_nTotLineCnt );
		for( i = 0; i < nNew; ++i )
		{
			m_pBuffer[i] = new TextLine( cNewSize.x + 1, ' ', m_nCurAttrib );
		}
		m_nTotLineCnt += nNew;
		m_cCsrPos.y += nBack;
	}

	for( i = 0; i < nRows; ++i )
	{
		delete m_pPrevBuffer[i];
	}
	delete[]m_pPrevBuffer;
	m_pPrevBuffer = new TextLine *[cNewSize.y];

	for( i = 0; i < cNewSize.y; ++i )
	{
		m_pPrevBuffer[i] = new TextLine( cNewSize.x + 1, -1, 0 );
	}

	delete[]m_pabModifiedLines;
	m_pabModifiedLines = new bool[cNewSize.y];
	memset( m_pabModifiedLines, true, sizeof( bool ) * cNewSize.y );
	m_bModified = true;
	m_cCurCharMapSize = cNewSize;
}

/**
 * Generic terminal view resizing handler
 *
 * When terminal view is resized, changes are immediatly reflected to the settings structure.
 */
void TermView::FrameSized( const Point & cDelta )
{
	Rect cBounds = GetBounds();

	int nWidth  = std::max( 10,(int)((cBounds.Width() + 1.0f ) / m_cCharSize.x));
	int nHeight = std::max( 1,(int)((cBounds.Height() + 1.0f ) / m_cCharSize.y));
	IPoint cNewSize(nWidth,nHeight);

	if( m_bIsSelRangeValid )
	{
		RemoveSelection();
		m_bIsSelecting = m_bIsSelRangeValid = false;
	}
	m_nScrollPos = 0;
	ExpandCharMap( cNewSize );
	SetCsr( m_cCsrPos.x, m_cCsrPos.y, false );

	/* The program sets its scroll window again */
	m_nScrollTop = 0;
	m_nScrollBottom = cNewSize.y - 1;

	g_pcPty->SetSize( cNewSize, IPoint( int ( cBounds.Width() ) + 1, int ( cBounds.Height() ) + 1 ) );

	RenderMargins();
	RefreshDisplay();

	/* Save new size to settings */
	m_pcSettings->SetSize( cNewSize );
}


/**
 * Copy selection to clipboard
 *
 */
void TermView::Copy()
{
	IPoint cPnt1;
	IPoint cPnt2;
	int nMinX;
	int nMaxX;

	if( m_bIsSelRangeValid == false )
	{
		return;
	}

	SortSelection( &cPnt1, &cPnt2 );

	std::string cBuffer;

	for( int y = cPnt1.y; y <= cPnt2.y; ++y )
	{
		TextLine *pcLineBuf = GetLineBuf( y );

		if( pcLineBuf == NULL )
		{
			continue;
		}
		if( m_bIsSelRangeRect )
		{
			if( cPnt1.x < cPnt2.x )
			{
				nMinX = cPnt1.x;
				nMaxX = cPnt2.x;
			}
			else
			{
				nMinX = cPnt2.x;
				nMaxX = cPnt1.x;
			}
		}
		else
		{
			if( y == cPnt1.y )
			{
				nMinX = cPnt1.x;
			}
			else
			{
				nMinX = 0;
			}
			if( y == cPnt2.y )
			{
				nMaxX = cPnt2.x;
			}
			else
			{
				nMaxX = pcLineBuf->m_nMaxLength - 1;
			}
		}

		if( nMinX < 0 )
		{
			nMinX = 0;
		}
		else if( nMinX >= pcLineBuf->m_nMaxLength )
		{
			nMinX = pcLineBuf->m_nMaxLength - 1;
		}
		if( nMaxX < 0 )
		{
			nMaxX = 0;
		}
		else if( nMaxX >= pcLineBuf->m_nMaxLength )
		{
			nMaxX = pcLineBuf->m_nMaxLength - 1;
		}

		while( nMaxX >= nMinX && isspace( pcLineBuf->m_pCharMap[nMaxX] ) )
		{
			--nMaxX;
		}
		for( int q = nMinX; q < nMaxX + 1; q++ )
		{
			char bfr[8];
			uint nLen = unicode_to_utf8( bfr, pcLineBuf->m_pCharMap[q] );

			cBuffer.append( bfr, nLen );
		}
		if( y != cPnt2.y )
		{
			cBuffer += '\n';
		}
	}
	Clipboard cClipboard;

	cClipboard.Lock();
	cClipboard.Clear();
	Message *pcData = cClipboard.GetData();

	pcData->AddString( "text/plain", cBuffer.c_str() );
	cClipboard.Commit();
	cClipboard.Unlock();

	RemoveSelection();
	m_bModified = true;
	RefreshDisplay();

	m_bIsSelecting = false;
	m_bIsSelRangeValid = false;
}


/**
 * Paste clipboard
 *
 */
void TermView::Paste()
{
	const char *pzBuffer;
	Clipboard cClipboard;

	cClipboard.Lock();
	Message *pcData = cClipboard.GetData();

	/* The text is gone after Unlock() */
	if( pcData != NULL && pcData->FindString( "text/plain", &pzBuffer ) == 0 )
	{
		g_pcPty->Write( pzBuffer, strlen( pzBuffer ) );
	}
	cClipboard.Unlock();
}

/**
 * General message handle
 *
 */
void TermView::HandleMessage( Message * pcMsg )
{
	switch ( pcMsg->GetCode() )
	{
	case M_MENU_ABOUT:
		{
			Alert *about = new Alert( "About ATerm...", g_pzAboutText, Alert::ALERT_INFO,
				WND_MODAL | WND_NOT_RESIZABLE, "That's fine", NULL );

			about->CenterInWindow( GetWindow() );
			about->Go( new Invoker( 0 ) );
		}
		break;
	case M_MENU_SETTINGS:
		{
			SettingsWindow *pcSettings = new SettingsWindow( Rect( 0, 0, 1, 1 ), *m_pcSettings, Messenger( this ),
				"SettingsWindow",
				"Settings...", WND_MODAL | WND_NOT_RESIZABLE );

			pcSettings->CenterInWindow( GetWindow() );
			pcSettings->Show();
			pcSettings->MakeFocus();
		}
		break;
	case M_REFRESH:
		m_pcSettings->Set( pcMsg );
		InvalidateAll();
		RenderMargins();
		RefreshDisplay();
		break;
	case M_MENU_COPY:
		Copy();
		break;
	case M_MENU_PASTE:
		Paste();
		break;
	default:
		View::HandleMessage( pcMsg );
	}
}



/*****************************************************************************
 *
 *   SYNOPSIS
 *
 *   FUNCTION
 *
 *   INPUTS
 *
 *   RESULT
 *
 *   SEE ALSO
 *
 ****************************************************************************/

void TermView::MouseDown( const Point & cPosition, uint32_t nButtons )
{
	int64_t nCurTime;
	Point nNewPosition;

	MakeFocus( true );

	switch ( nButtons )
	{
	case 1:
		if( m_bIsSelRangeValid )
		{
			RemoveSelection();
			m_bModified = true;
		}

		nCurTime = get_milliseconds();

		nNewPosition = cPosition - Point( 0, m_nScrollPos * m_cCharSize.y );

		if( nNewPosition == m_cSelectStart && nCurTime - m_nLastClickTime < 500 )
		{
			/* User is performing a double click */
			m_bIsSelectingWords = true;
			if( m_bIsSelRangeValid == true )
			{
				HighlightSelection();
				m_bModified = true;
			}
		}
		else
		{
			m_bIsSelectingWords = false;
		}
		m_bIsSelecting = true;
		m_bIsSelRangeValid = true;
		m_cSelectStart = nNewPosition;
		m_cSelectEnd = m_cSelectStart;

		m_nLastClickTime = nCurTime;
		RefreshDisplay();
		break;

	default:
		View::MouseDown( cPosition, nButtons );
		break;
	}
}

/*****************************************************************************
 *
 *   SYNOPSIS
 *
 *   FUNCTION
 *
 *   INPUTS
 *
 *   RESULT
 *
 *   SEE ALSO
 *
 ****************************************************************************/

void TermView::MouseUp( const Point & cPosition, uint32_t nButtons, Message * pcData )
{
	m_bIsSelecting = false;

	if( pcData == NULL )
	{
		return;
	}
	const char *pzStr;
	int i;

	for( i = 0; pcData->FindString( "file/path", &pzStr, i ) == 0; ++i )
	{

		std::string cBuffer;

		for( int j = 0; pzStr[j] != '\0'; j++ )
		{
			if( pzStr[j] == ' ' )
			{
				cBuffer += '\\';
			}
			cBuffer += pzStr[j];
		}
		cBuffer += ' ';
		g_pcPty->Write( cBuffer.c_str(), cBuffer.size(  ) );
	}
	if( i > 0 )
	{
		GetWindow()->MakeFocus(  );
	}
}


/**
 * Returns position of first letter of the word
 *
 * This procedure returns the position of the first letter of the word
 * relative to position \a pos.
 *
 * If position \a pos is within a word, the function returns the position
 * of the first letter of this word.
 * 
 * If char at position \a pos is a space, the function returns the
 * position of the first letter of the word on the right. In this
 * case, returned value is greater than \a pos.
 *
 */
uint TermView::GetStartBoundary( TextLine * pcLineBuf, uint pos )
{
	uint new_pos = pos;

	if( pcLineBuf == NULL )
	{
		return new_pos;
	}

	if( new_pos >= ( uint )pcLineBuf->m_nMaxLength )
	{
		new_pos = pcLineBuf->m_nMaxLength - 1;
	}

	while( !isspace( pcLineBuf->m_pCharMap[new_pos] ) )
	{
		if( new_pos == 0 )
			break;
		new_pos--;
	}
	while( isspace( pcLineBuf->m_pCharMap[new_pos] ) )
	{
		if( new_pos == ( uint )pcLineBuf->m_nMaxLength - 1 )
			break;
		new_pos++;
	};

	return new_pos;
}


/**
 * Returns position of last letter of the word
 *
 * This procedure returns the position of the last letter of the word
 * relative to position \a pos.
 *
 * If position \a pos is within a word, the function returns the position
 * of the last letter of this word.
 * 
 * If char at position \a pos is a space, the function returns the
 * position of the last letter of the word on the left. In this
 * case, returned value is smaller than \a pos.
 *
 */
uint TermView::GetEndBoundary( TextLine * pcLineBuf, uint pos )
{
	uint new_pos = pos;

	if( pcLineBuf == NULL )
	{
		return new_pos;
	}

	if( new_pos >= ( uint )pcLineBuf->m_nMaxLength )
	{
		new_pos = pcLineBuf->m_nMaxLength - 1;
	}

	while( !isspace( pcLineBuf->m_pCharMap[new_pos] ) )
	{
		if( new_pos == ( uint )pcLineBuf->m_nMaxLength - 1 )
			break;
		new_pos++;
	}
	while( isspace( pcLineBuf->m_pCharMap[new_pos] ) )
	{
		if( new_pos == 0 )
			break;
		new_pos--;
	}

	return new_pos;
}

/**
 * Compute selection positions
 *
 */
void TermView::SortSelection( IPoint * pcPnt1, IPoint * pcPnt2 )
{
	Point cPnt1;
	Point cPnt2;
	IPoint cStart;
	IPoint cEnd;


	if( PixToChar( m_cSelectStart ) < PixToChar( m_cSelectEnd ) )
	{
		cPnt1 = m_cSelectStart;
		cPnt2 = m_cSelectEnd;
		cPnt2.x -= m_cCharSize.x * 0.5f;
		if( cPnt2.x < 0 )
		{
			cPnt2.y -= m_cCharSize.y;
			cPnt2.x = 1000000.0f;
		}
	}
	else
	{
		cPnt1 = m_cSelectEnd;
		cPnt2 = m_cSelectStart;
		cPnt2.x -= m_cCharSize.x * 0.5f;
		if( cPnt2.x < 0 )
		{
			cPnt2.y -= m_cCharSize.y;
			cPnt2.x = 1000000.0f;
		}
	}
	cStart = PixToChar( cPnt1 );
	cEnd = PixToChar( cPnt2 );

	if( m_bIsSelectingWords )
	{
		TextLine *pcLineBuf;

		if( m_bIsSelRangeRect )
		{
			uint y, x;
			uint lastminx, lastmaxx;

			if( cStart.y > cEnd.y )
			{
				y = cStart.y;
				cStart.y = cEnd.y;
				cEnd.y = y;
			}
			if( cStart.x > cEnd.x )
			{
				x = cStart.x;
				cStart.x = cEnd.x;
				cEnd.x = x;
			}

			do
			{
				lastminx = cStart.x;
				lastmaxx = cEnd.x;
				for( y = cStart.y; y <= ( uint )cEnd.y; y++ )
				{
					pcLineBuf = GetLineBuf( y );

					x = GetStartBoundary( pcLineBuf, cStart.x );
					if( x < ( uint )cStart.x )
					{
						cStart.x = x;
					}
					x = GetEndBoundary( pcLineBuf, cEnd.x );
					if( x > ( uint )cEnd.x )
					{
						cEnd.x = x;
					}
				}
			}
			while( ( uint )cStart.x < lastminx || ( uint )cEnd.x > lastmaxx );
		}
		else
		{
			pcLineBuf = GetLineBuf( cStart.y );
			cStart.x = GetStartBoundary( pcLineBuf, cStart.x );

			pcLineBuf = GetLineBuf( cEnd.y );
			cEnd.x = GetEndBoundary( pcLineBuf, cEnd.x );
		}
	}

	*pcPnt1 = cStart;
	*pcPnt2 = cEnd;
}

void TermView::RemoveSelection()
{
	IPoint cPnt1;
	IPoint cPnt2;
	int nMinX;
	int nMaxX;

	SortSelection( &cPnt1, &cPnt2 );

	for( int y = cPnt1.y; y <= cPnt2.y; ++y )
	{
		TextLine *pcLineBuf = GetLineBuf( y );

		if( pcLineBuf == NULL )
		{
			continue;
		}
		if( m_bIsSelRangeRect )
		{
			if( cPnt1.x < cPnt2.x )
			{
				nMinX = cPnt1.x;
				nMaxX = cPnt2.x;
			}
			else
			{
				nMinX = cPnt2.x;
				nMaxX = cPnt1.x;
			}
		}
		else
		{
			if( y == cPnt1.y )
			{
				nMinX = cPnt1.x;
			}
			else
			{
				nMinX = 0;
			}
			if( y == cPnt2.y )
			{
				nMaxX = cPnt2.x;
			}
			else
			{
				nMaxX = pcLineBuf->m_nMaxLength - 1;
			}
		}

		if( nMinX < 0 )
		{
			nMinX = 0;
		}
		else if( nMinX >= pcLineBuf->m_nMaxLength )
		{
			nMinX = pcLineBuf->m_nMaxLength - 1;
		}
		if( nMaxX < 0 )
		{
			nMaxX = 0;
		}
		else if( nMaxX >= pcLineBuf->m_nMaxLength )
		{
			nMaxX = pcLineBuf->m_nMaxLength - 1;
		}

		for( int x = nMinX; x <= nMaxX; ++x )
		{
			pcLineBuf->m_pAttribMap[x] &= ~ATTR_SELECTED;
		}
		InvalidateLine( y );
	}
}

void TermView::HighlightSelection()
{
	IPoint cPnt1;
	IPoint cPnt2;
	int nMinX;
	int nMaxX;

	SortSelection( &cPnt1, &cPnt2 );

	for( int y = cPnt1.y; y <= cPnt2.y; ++y )
	{
		TextLine *pcLineBuf = GetLineBuf( y );

		if( pcLineBuf == NULL )
		{
			continue;
		}
		if( m_bIsSelRangeRect )
		{
			if( cPnt1.x < cPnt2.x )
			{
				nMinX = cPnt1.x;
				nMaxX = cPnt2.x;
			}
			else
			{
				nMinX = cPnt2.x;
				nMaxX = cPnt1.x;
			}
		}
		else
		{
			if( y == cPnt1.y )
			{
				nMinX = cPnt1.x;
			}
			else
			{
				nMinX = 0;
			}
			if( y == cPnt2.y )
			{
				nMaxX = cPnt2.x;
			}
			else
			{
				nMaxX = pcLineBuf->m_nMaxLength - 1;
			}
		}

		if( nMinX < 0 )
		{
			nMinX = 0;
		}
		else if( nMinX >= pcLineBuf->m_nMaxLength )
		{
			nMinX = pcLineBuf->m_nMaxLength - 1;
		}
		if( nMaxX < 0 )
		{
			nMaxX = 0;
		}
		else if( nMaxX >= pcLineBuf->m_nMaxLength )
		{
			nMaxX = pcLineBuf->m_nMaxLength - 1;
		}

		for( int x = nMinX; x <= nMaxX; ++x )
		{
			pcLineBuf->m_pAttribMap[x] |= ATTR_SELECTED;
		}
		InvalidateLine( y );
	}
}

void TermView::MouseMove( const Point & cNewPos, int nCode, uint32_t nButtons, Message * pcData )
{
	if( nCode == MOUSE_ENTERED )
	{
		if( m_pcSettings->GetIBeam() )
		{
			Application::GetInstance()->PushCursor( MPTR_MONO, g_anMouseImg2, POINTER2_WIDTH, POINTER2_HEIGHT, IPoint( POINTER2_WIDTH / 2, POINTER2_HEIGHT / 2 ) );
		}
		else
		{
			Application::GetInstance()->PushCursor( MPTR_MONO, g_anMouseImg1, POINTER1_WIDTH, POINTER1_HEIGHT, IPoint( POINTER1_WIDTH / 2, POINTER1_HEIGHT / 2 ) );
		}
	}
	else if( nCode == MOUSE_EXITED )
	{
		Application::GetInstance()->PopCursor(  );
	}
	if( m_bIsSelecting == false )
	{
		return;
	}
	RemoveSelection();
	if( View::GetQualifiers() & QUAL_ALT )
	{
		m_bIsSelRangeRect = true;
	}
	else
	{
		m_bIsSelRangeRect = false;
	}
	m_cSelectEnd = cNewPos - Point( 0, m_nScrollPos * m_cCharSize.y );
	HighlightSelection();
	m_bModified = true;
	RefreshDisplay();
}

/**
 * Paint event
 *
 * This method is called by appserver when we need to refresh the window
 *
 */
void TermView::Paint( const Rect & cUpdateRect )
{
	int y1 = std::max( 0, ( int )( cUpdateRect.top / m_cCharSize.y ) );
	int y2 = std::min( m_cCurCharMapSize.y - 1, ( int )( cUpdateRect.bottom / m_cCharSize.y ) );

	RenderMargins();
	for( int y = y1; y <= y2; ++y )
	{
		if( m_pabModifiedLines[y] )
		{
			/* Only cUpdateRect has the new state now: RefreshDisplay()
			 * cannot tell what the rest of the line shows */
			GetPrevLineBuf( y )->Clear( 0, TextLine::MAX, -1, 0 );
		}
		RenderLine( y, false );
	}
	Flush();
}

/**
 * Fills what is right of and below the last characters
 */
void TermView::RenderMargins()
{
	Rect cBounds = GetBounds();

	SetFgColor( GetAttrBgColor( g_nDefaultAttribs ) );
	if( m_cCurCharMapSize.x * m_cCharSize.x < cBounds.Width() + 1.0f )
	{
		FillRect( Rect( m_cCurCharMapSize.x * m_cCharSize.x, 0, cBounds.right, cBounds.bottom ) );
	}
	if( m_cCurCharMapSize.y * m_cCharSize.y < cBounds.Height() + 1.0f )
	{
		FillRect( Rect( 0, m_cCurCharMapSize.y * m_cCharSize.y, cBounds.right, cBounds.bottom ) );
	}
}

/**
 * Draw the caret
 *
 * This method draws the caret over the given attribute. Depending
 * on the background color, the caret will be either white or black.
 *
 */
void TermView::RenderCursor( int nAttribs )
{
	Color32_s sBgCol = GetAttrBgColor( nAttribs );

	if( ( sBgCol.red + sBgCol.green + sBgCol.blue ) < 768 / 6 )
	{
		SetFgColor( 255, 255, 255 );
	}
	else
	{
		SetFgColor( 0, 0, 0 );
	}

	int y = m_cCsrPos.y + m_nScrollPos;

	DrawLine( Point( m_cCsrPos.x * m_cCharSize.x, y * m_cCharSize.y ), Point( m_cCsrPos.x * m_cCharSize.x, ( y + 1 ) * m_cCharSize.y - 1 ) );

	DrawLine( Point( m_cCsrPos.x * m_cCharSize.x + 1, y * m_cCharSize.y ), Point( m_cCsrPos.x * m_cCharSize.x + 1, ( y + 1 ) * m_cCharSize.y - 1 ) );
}

/**
 * Clear a line section
 *
 * This method erase a section of a text line on the screen
 *
 */
void TermView::ClearLinePart( TextLine * pcLine, int x1, int x2, int y )
{
	int16_t nLastAttrib = pcLine->m_pAttribMap[x1];
	int nStartX = x1;
	int x;

	for( x = x1; x <= x2; ++x )
	{
		int16_t nNextAttrib = pcLine->m_pAttribMap[x + 1];

		bool bStateChange;

		if( x != x2 )
		{
			if( ( nNextAttrib & ( ATTR_INVERSE | ATTR_SELECTED ) ) != ( nLastAttrib & ( ATTR_INVERSE | ATTR_SELECTED ) ) )
			{
				bStateChange = true;
			}
			else
			{
				bStateChange = ( nLastAttrib & ATTR_INVERSE ) ? ( nNextAttrib & ATTR_FG_MASK ) != ( nLastAttrib & ATTR_FG_MASK ) : ( nNextAttrib & ATTR_BG_MASK ) != ( nLastAttrib & ATTR_BG_MASK );
			}
		}
		else
		{
			bStateChange = true;
		}

		if( bStateChange )
		{
			if( ( nLastAttrib & ATTR_SELECTED ) == 0 )
			{
				SetFgColor( ( nLastAttrib & ATTR_INVERSE ) ? GetAttrFgColor( nLastAttrib ) : GetAttrBgColor( nLastAttrib ) );
			}
			else
			{
				SetFgColor( m_pcSettings->GetSelectedBackgroundColor() );
			}

			FillRect( Rect( nStartX * m_cCharSize.x, y * m_cCharSize.y, ( x + 1 ) * m_cCharSize.x - 1, ( y + 1 ) * m_cCharSize.y - 1 ) );
			nStartX = x + 1;
			nLastAttrib = nNextAttrib;
		}
	}
}

/**
 * Render a section of a text line
 *
 * This method will iterate through characters and do the real drawing
 * of each of them
 *
 */
void TermView::RenderLinePart( TextLine * pcLine, int x1, int x2, int y )
{
	int16_t nLastAttrib;
	int nStartX = x1;
	int x;

	ClearLinePart( pcLine, x1, x2, y );

	if( x1 > 0 )
	{
		x1--;		// Draw one extra character in case there is an overlap.
	}
	nLastAttrib = pcLine->m_pAttribMap[x1];

	for( x = x1; x <= x2; ++x )
	{
		int16_t nNextAttrib = pcLine->m_pAttribMap[x + 1];

		if( nNextAttrib != nLastAttrib || x == x2 )
		{
			if( x >= nStartX )
			{
				if( ( nLastAttrib & ATTR_SELECTED ) == 0 )
				{
					SetFgColor( ( nLastAttrib & ATTR_INVERSE ) ? GetAttrBgColor( nLastAttrib ) : GetAttrFgColor( nLastAttrib ) );

					SetBgColor( ( nLastAttrib & ATTR_INVERSE ) ? GetAttrFgColor( nLastAttrib ) : GetAttrBgColor( nLastAttrib ) );
				}
				else
				{
					SetFgColor( m_pcSettings->GetSelectedTextColor() );
					SetBgColor( m_pcSettings->GetSelectedBackgroundColor() );
				}
				int nStrLen = x - nStartX + 1;
				char zBuffer[nStrLen * 4];

				const int32_t *pzString = &pcLine->m_pCharMap[nStartX];

				{
					int nUTF8Len = 0;

					for( int i = 0; i < nStrLen; ++i )
					{
						int nChLen = unicode_to_utf8( zBuffer + nUTF8Len, pzString[i] );

						nUTF8Len += nChLen;
					}
					nStrLen = nUTF8Len;
				}

				MovePenTo( nStartX * m_cCharSize.x, y * m_cCharSize.y + m_sFontHeight.ascender + m_sFontHeight.line_gap );
				DrawString( zBuffer, nStrLen );

				if( nLastAttrib & ATTR_BOLD )
				{
					MovePenTo( nStartX * m_cCharSize.x + 1, y * m_cCharSize.y + m_sFontHeight.ascender + m_sFontHeight.line_gap );
					SetDrawingMode( DM_OVER );
					DrawString( zBuffer, nStrLen );
					SetDrawingMode( DM_COPY );
				}
				if( nLastAttrib & ATTR_UNDERLINE )
				{
					DrawLine( Point( nStartX * m_cCharSize.x, ( y + 1 ) * m_cCharSize.y - 1 ), Point( ( nStartX + x - nStartX + 1 ) * m_cCharSize.x, ( y + 1 ) * m_cCharSize.y - 1 ) );
				}
			}
			nLastAttrib = nNextAttrib;
			nStartX = x + 1;
		}
	}

}

/**
 * Render a whole line
 *
 * This method calls RenderLinePart to get the real drawing done.
 *
 */
void TermView::RenderLine( int y, bool bOnlyModified )
{
	int x;
	int x1 = 0;
	int nState = 0;
	TextLine *pcLine = GetLineBuf( y, true );
	TextLine *pcPrevLine = GetPrevLineBuf( y );

	if( NULL == pcLine )
	{
		return;
	}

	if( false == bOnlyModified )
	{
		RenderLinePart( pcLine, 0, m_cCurCharMapSize.x - 1, y );
	}
	else
	{
		for( x = 0; x <= m_cCurCharMapSize.x; ++x )
		{
			switch ( nState )
			{
			case 0:
				if( x < m_cCurCharMapSize.x && ( pcLine->m_pCharMap[x] != pcPrevLine->m_pCharMap[x] || pcLine->m_pAttribMap[x] != pcPrevLine->m_pAttribMap[x] ) )
				{
					x1 = x;
					nState = 1;
				}
				break;
			case 1:
				if( x == m_cCurCharMapSize.x || ( pcLine->m_pCharMap[x] == pcPrevLine->m_pCharMap[x] && pcLine->m_pAttribMap[x] == pcPrevLine->m_pAttribMap[x] ) )
				{
					RenderLinePart( pcLine, x1, x - 1, y );
					nState = 0;
				}
				break;
			}
			pcPrevLine->m_pCharMap[x] = pcLine->m_pCharMap[x];
			pcPrevLine->m_pAttribMap[x] = pcLine->m_pAttribMap[x];
		}
	}
	if( y == m_cCsrPos.y + m_nScrollPos )
	{
		RenderCursor( pcLine->m_pAttribMap[m_cCsrPos.x] );
	}
}

/**
 * Draws what has changed since the last time
 *
 * Each change of the text, the cursor, the selection or the scroll position
 * has this follow it. The caller holds the lock of the window.
 */
void TermView::RefreshDisplay()
{
	IPoint cCsrPos( m_cCsrPos.x, m_cCsrPos.y + m_nScrollPos );

	if( !m_bModified || NULL == m_pBuffer )
	{
		return;
	}

	if( m_cLastCsrPos != cCsrPos )
	{
		// Force rendering of char below old csr
		if( m_cLastCsrPos.x >= 0 && m_cLastCsrPos.x < m_cCurCharMapSize.x && m_cLastCsrPos.y >= 0 && m_cLastCsrPos.y < m_cCurCharMapSize.y )
		{
			GetPrevLineBuf( m_cLastCsrPos.y )->m_pCharMap[m_cLastCsrPos.x] = -1;
			m_pabModifiedLines[m_cLastCsrPos.y] = true;
		}
		InvalidateLine( m_cCsrPos.y );
		m_cLastCsrPos = cCsrPos;
	}

	for( int y = 0; y < m_cCurCharMapSize.y; ++y )
	{
		if( m_pabModifiedLines[y] )
		{
			RenderLine( y, true );
			m_pabModifiedLines[y] = false;
		}
	}
	UpdateScrollBar();
	Flush();
	m_bModified = false;
}

/**
 * Shows the number of lines and the scroll position in the scroll bar
 */
void TermView::UpdateScrollBar()
{
	int nRows = m_cCurCharMapSize.y;
	int nPos = m_nTotLineCnt - m_nScrollPos - nRows;

	if( nRows != m_nBarRows || m_nTotLineCnt != m_nBarLines )
	{
		g_pcScrollBar->SetSteps( 2, nRows - 1 );
		g_pcScrollBar->SetProportion( float ( nRows ) / float ( m_nTotLineCnt ) );
		g_pcScrollBar->SetMinMax( 0, m_nTotLineCnt - nRows );
	}
	else if( nPos == m_nBarPos )
	{
		return;
	}
	g_pcScrollBar->SetValue( float ( nPos ), false );
	m_nBarRows = nRows;
	m_nBarLines = m_nTotLineCnt;
	m_nBarPos = nPos;
}


/**
 *
 */
void TermView::Scroll( int nDeltaY, int y1, int y2 )
{
	int y;

	if( nDeltaY < 0 )
	{
		int nSteps = -nDeltaY;

		if( 0 == m_nCurrentBuffer && 0 == y1 && y2 == m_cCurCharMapSize.y - 1 )
		{
			if( m_nTotLineCnt + nSteps > m_nMaxLineCount )
			{
				if( m_nTotLineCnt < 1500 )
				{
					m_nMaxLineCount = m_nTotLineCnt + nSteps + 100;

					TextLine **pNewBuf = new TextLine *[m_nMaxLineCount];

					memcpy( pNewBuf + nSteps, m_pBuffer, sizeof( *m_pBuffer ) * m_nTotLineCnt );

					delete[]m_pBuffer;
					m_pBuffer = pNewBuf;

					m_nTotLineCnt += nSteps;
				}
				else
				{
					int i;

					for( i = m_nTotLineCnt; i < m_nMaxLineCount; ++i )
					{
						m_pBuffer[i] = new TextLine( m_cCurCharMapSize.x + 1, ' ', m_nCurAttrib );
					}
					m_nTotLineCnt = m_nMaxLineCount;

					for( i = 0; i < nSteps; ++i )
					{
						TextLine *pcTmp = m_pBuffer[m_nMaxLineCount - 1];

						memmove( m_pBuffer + 1, m_pBuffer, sizeof( *m_pBuffer ) * ( m_nMaxLineCount - 1 ) );
						m_pBuffer[0] = pcTmp;
						pcTmp->Clear( 0, TextLine::MAX, ' ', m_nCurAttrib );
					}
					nSteps = 0;	// Dont alloc any new lines
				}
			}
			else
			{
				memmove( m_pBuffer + nSteps, m_pBuffer, sizeof( *m_pBuffer ) * m_nTotLineCnt );

				m_nTotLineCnt += nSteps;
			}

			int i;

			for( i = 0; i < nSteps; ++i )
			{
				m_pBuffer[i] = new TextLine( m_cCurCharMapSize.x + 1, ' ', m_nCurAttrib );
			}
		}
		else
		{
			// Scroll region

			if( y2 >= y1 )
			{
				int nBottomOffset = m_cCurCharMapSize.y - y2 - 1;
				int i;

				for( i = 0; i < nSteps; ++i )
				{
					TextLine *pcTmp = GetLineBuf( y1 );

					memmove( m_pBuffer + 1 + nBottomOffset, m_pBuffer + nBottomOffset, sizeof( *m_pBuffer ) * ( y2 - y1 ) );
					/*m_pBuffer[ y1 ] */ m_pBuffer[m_cCurCharMapSize.y - y2 -
						1] = pcTmp;
					pcTmp->Clear( 0, TextLine::MAX, ' ', m_nCurAttrib );
				}
			}
		}

		for( y = y1; y <= y2; ++y )
		{
			InvalidateLine( y );
		}
		m_bModified = true;
	}
	else
	{
		int nSteps = nDeltaY;

		if( y2 >= y1 )
		{
			int nBottomOffset = m_cCurCharMapSize.y - y2 - 1;
			int i;

			for( i = 0; i < nSteps; ++i )
			{
				TextLine *pcTmp = GetLineBuf( y2, false );

				memmove( m_pBuffer + nBottomOffset, m_pBuffer + nBottomOffset + 1, sizeof( *m_pBuffer ) * ( y2 - y1 ) );
				m_pBuffer[m_cCurCharMapSize.y - y1 - 1] = pcTmp;
				pcTmp->Clear( 0, TextLine::MAX, ' ', m_nCurAttrib );
			}
			for( y = y1; y <= y2; ++y )
			{
				InvalidateLine( y );
			}
		}
		m_bModified = true;
	}
	m_cCsrPos.y += nDeltaY;
	if( m_bIsSelRangeValid )
	{
		m_cSelectStart.y += nDeltaY * m_cCharSize.y;
		m_cSelectEnd.y += nDeltaY * m_cCharSize.y;
	}
}

/**
 *
 */
void TermView::MoveCsr( int x, int y, bool bScroll )
{
	SetCsr( m_cCsrPos.x + x, m_cCsrPos.y + y, bScroll );
}

/**
 *
 */
void TermView::SetCsr( int x, int y, bool bScroll )
{
	int nOldY = m_cCsrPos.y;

	InvalidateLine( m_cCsrPos.y );
	m_cCsrPos.x = x;
	m_cCsrPos.y = y;
	InvalidateLine( m_cCsrPos.y );

	/* Only a cursor that leaves the scroll window moves the lines in it */
	if( bScroll )
	{
		if( nOldY <= m_nScrollBottom && m_cCsrPos.y > m_nScrollBottom )
		{
			Scroll( m_nScrollBottom - m_cCsrPos.y, m_nScrollTop, m_nScrollBottom );
		}
		if( nOldY >= m_nScrollTop && m_cCsrPos.y < m_nScrollTop )
		{
			Scroll( m_nScrollTop - m_cCsrPos.y, m_nScrollTop, m_nScrollBottom );
		}
	}
	if( m_cCsrPos.x < 0 )
		m_cCsrPos.x = 0;
	if( m_cCsrPos.x >= m_cCurCharMapSize.x )
		m_cCsrPos.x = m_cCurCharMapSize.x - 1;

	if( m_cCsrPos.y < 0 )
		m_cCsrPos.y = 0;
	if( m_cCsrPos.y >= m_cCurCharMapSize.y )
		m_cCsrPos.y = m_cCurCharMapSize.y - 1;

	m_bModified = true;
}

/**
 * The line drawing characters, which have the codes of letters.
 */
static int32_t GetGraphicsChar( int32_t nChar )
{
	switch ( nChar )
	{
	case 'j':	/* corners */
		return ( 0x2518 );
	case 'k':
		return ( 0x2510 );
	case 'l':
		return ( 0x250c );
	case 'm':
		return ( 0x2514 );
	case 'n':	/* crossings */
		return ( 0x253c );
	case 't':
		return ( 0x251c );
	case 'u':
		return ( 0x2524 );
	case 'v':
		return ( 0x2534 );
	case 'w':
		return ( 0x252c );
	case 'q':	/* lines */
		return ( 0x2500 );
	case 'x':
		return ( 0x2502 );
	case 'a':	/* checkerboard */
		return ( 0x2592 );
	case 'f':	/* degree, plus or minus, middle dot */
		return ( 0xb0 );
	case 'g':
		return ( 0xb1 );
	case '~':
		return ( 0xb7 );
	}
	return ( nChar );
}

/**
 *
 */
void TermView::PutChar( int32_t nChar )
{
	switch ( nChar )
	{
	case 0x07:	/* BELL */
		return;
	case 0x08:	/* BACKSPACE    */
		MoveCsr( -1, 0, false );
		return;
	case '\n':
		MoveCsr( 0, 1, true );
		return;
	case '\r':
		SetCsr( 0, m_cCsrPos.y, true );
		return;
	case '\t':
		SetCsr( ( m_cCsrPos.x / 8 + 1 ) * 8, m_cCsrPos.y, false );
		return;
	case 14:
		m_nCharSet = 1;
		return;
	case 15:
		m_nCharSet = 0;
		return;
	}
	if( nChar >= 0 && nChar < 32 )
	{
		DEBUG( 2, "Unknown control code %d\n", nChar );
		return;
	}
	if( m_nCharSet == 1 )
	{
		nChar = GetGraphicsChar( nChar );
	}

	if( m_cCsrPos.x >= m_cCurCharMapSize.x )
	{
		SetCsr( 0, m_cCsrPos.y + 1, true );
	}

	if( m_cCsrPos.x < 0 || m_cCsrPos.x >= m_cCurCharMapSize.x || m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}
	TextLine *pcLineBuf = GetLineBuf( m_cCsrPos.y );

	if( m_bInsertMode && m_cCsrPos.x < pcLineBuf->m_nMaxLength - 1 )
	{
		memmove( pcLineBuf->m_pCharMap + m_cCsrPos.x + 1, pcLineBuf->m_pCharMap + m_cCsrPos.x, ( pcLineBuf->m_nMaxLength - m_cCsrPos.x - 1 ) * sizeof( int32_t ) );
		memmove( pcLineBuf->m_pAttribMap + m_cCsrPos.x + 1, pcLineBuf->m_pAttribMap + m_cCsrPos.x, ( pcLineBuf->m_nMaxLength - m_cCsrPos.x - 1 ) * sizeof( int16_t ) );
	}
	pcLineBuf->m_pCharMap[m_cCsrPos.x] = nChar;
	pcLineBuf->m_pAttribMap[m_cCsrPos.x] = m_nCurAttrib;
	InvalidateLine( m_cCsrPos.y );
	m_cCsrPos.x++;
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseToEndOfLine()
{
	int i;

	if( m_cCsrPos.x < 0 || m_cCsrPos.x >= m_cCurCharMapSize.x || m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}
	for( i = ( m_cCsrPos.x >= 0 ) ? m_cCsrPos.x : 0; i < m_cCurCharMapSize.x; ++i )
	{
		GetLineBuf( m_cCsrPos.y )->m_pCharMap[i] = ' ';
		GetLineBuf( m_cCsrPos.y )->m_pAttribMap[i] = m_nCurAttrib;
	}
	InvalidateLine( m_cCsrPos.y );
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseToCursor()
{
	int i;

	if( m_cCsrPos.x < 0 || m_cCsrPos.x >= m_cCurCharMapSize.x || m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	for( i = 0; i < m_cCsrPos.x; ++i )
	{
		GetLineBuf( m_cCsrPos.y )->m_pCharMap[i] = ' ';
		GetLineBuf( m_cCsrPos.y )->m_pAttribMap[i] = m_nCurAttrib;
	}
	InvalidateLine( m_cCsrPos.y );
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseLine()
{
	int i;

	if( m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	for( i = 0; i < m_cCurCharMapSize.x; ++i )
	{
		GetLineBuf( m_cCsrPos.y )->m_pCharMap[i] = ' ';
		GetLineBuf( m_cCsrPos.y )->m_pAttribMap[i] = m_nCurAttrib;
	}
	InvalidateLine( m_cCsrPos.y );
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseFromTopToCursor()
{
	int i;

	if( m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	for( i = 0; i < m_cCsrPos.y; ++i )
	{
		GetLineBuf( i )->Clear( 0, m_cCurCharMapSize.x, ' ', m_nCurAttrib );
		InvalidateLine( i );
	}
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseToBottom()
{
	int i;

	if( m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	for( i = m_cCsrPos.y + 1; i < m_cCurCharMapSize.y; ++i )
	{
		GetLineBuf( i )->Clear( 0, m_cCurCharMapSize.x, ' ', m_nCurAttrib );
		InvalidateLine( i );
	}
	m_bModified = true;
}

/**
 *
 */
void TermView::EraseScreen()
{
	int i;

	for( i = 0; i < m_cCurCharMapSize.y; ++i )
	{
		GetLineBuf( i )->Clear( 0, m_cCurCharMapSize.x, ' ', m_nCurAttrib );
		InvalidateLine( i );
	}
	m_bModified = true;
}

/**
 *
 */
void TermView::DeleteChars( int count )
{
	if( count == 0 )
	{
		return;
	}

	if( m_cCsrPos.x < 0 || m_cCsrPos.x >= m_cCurCharMapSize.x || m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	if( count + m_cCsrPos.x > m_cCurCharMapSize.x )
	{
		count = m_cCurCharMapSize.x - m_cCsrPos.x;
	}

	int len = ( m_cCurCharMapSize.x - m_cCsrPos.x ) - count;

	if( len > 0 )
	{
		memmove( &GetLineBuf( m_cCsrPos.y )->m_pCharMap[m_cCsrPos.x], &GetLineBuf( m_cCsrPos.y )->m_pCharMap[m_cCsrPos.x + count], len * sizeof( int32_t ) );

		memmove( &GetLineBuf( m_cCsrPos.y )->m_pAttribMap[m_cCsrPos.x], &GetLineBuf( m_cCsrPos.y )->m_pAttribMap[m_cCsrPos.x + count], len * sizeof( int16_t ) );

	}

	GetLineBuf( m_cCsrPos.y )->Clear( m_cCurCharMapSize.x - count, TextLine::MAX, ' ', m_nCurAttrib );

/*    memset( &GetLineBuf( m_cCsrPos.y )->m_pCharMap[m_cCurCharMapSize.x -
                count], ' ', count * sizeof( int32_t ) );

    int i;

    for( i = 0; i < count; ++i ) {
        GetLineBuf( m_cCsrPos.y )->m_pAttribMap[( m_cCurCharMapSize.x -
                    count ) + i] = m_nCurAttrib;
    }*/

	InvalidateLine( m_cCsrPos.y );
	m_bModified = true;
}

/**
 *
 */
void TermView::InsertChars( int count )
{
	if( count == 0 )
	{
		return;
	}

	if( m_cCsrPos.x < 0 || m_cCsrPos.x >= m_cCurCharMapSize.x || m_cCsrPos.y < 0 || m_cCsrPos.y >= m_cCurCharMapSize.y )
	{
		return;
	}

	if( count + m_cCsrPos.x > m_cCurCharMapSize.x )
	{
		count = m_cCurCharMapSize.x - m_cCsrPos.x;
	}

	int len = ( m_cCurCharMapSize.x - m_cCsrPos.x ) - count;

	if( len > 0 )
	{
		memmove( &GetLineBuf( m_cCsrPos.y )->m_pCharMap[m_cCsrPos.x + count], &GetLineBuf( m_cCsrPos.y )->m_pCharMap[m_cCsrPos.x], len * sizeof( int32_t ) );

		memmove( &GetLineBuf( m_cCsrPos.y )->m_pAttribMap[m_cCsrPos.x + count], &GetLineBuf( m_cCsrPos.y )->m_pAttribMap[m_cCsrPos.x], len * sizeof( int16_t ) );

	}

	GetLineBuf( m_cCsrPos.y )->Clear( m_cCsrPos.x, m_cCsrPos.x + count - 1, ' ', m_nCurAttrib );

	InvalidateLine( m_cCsrPos.y );
	m_bModified = true;
}

/**
 * Inserts lines at the cursor, or deletes them if nCount is negative. Those
 * below it in the scroll window move, the cursor does not.
 */
void TermView::ScrollLines( int nCount )
{
	int y = m_cCsrPos.y;
	int nMax = m_nScrollBottom - y + 1;

	if( y >= m_nScrollTop && y <= m_nScrollBottom )
	{
		Scroll( std::max( -nMax, std::min( nCount, nMax ) ), y, m_nScrollBottom );
		m_cCsrPos.y = y;
	}
}

/**
 * The state that a new terminal has
 */
void TermView::Reset()
{
	m_nCurAttrib = g_nDefaultAttribs;
	m_nCharSet = 0;
	m_nCurrentBuffer = 0;
	m_bInsertMode = false;
	m_bAlternateCursorKeys = false;
	SetScrollWindow( 0, 1000000 );
	EraseScreen();
	SetCsr( 0, 0, false );
}

/**
 *
 */
void TermView::InvalideEsc()
{
	for( int i = 0; i < m_nEscStringSize; ++i )
	{
		if( m_zEscString[i] == 0x1b )
			m_zEscString[i] = '?';
	}
	m_zEscString[m_nEscStringSize] = 0;
	DEBUG( 1, "Unrecognized escape sequens \"<ESC>%s\"\n", &m_zEscString[1] );
}

/**
 *
 */
void TermView::PrintEscStr()
{
	char zStr[514];

	if( g_nDebugLevel < 4 || m_nEscStringSize == 0 )
	{
		return;
	}

	int i;

	for( i = 1; i < m_nEscStringSize; ++i )
	{
		if( m_zEscString[i] == 0x1b )
		{
			zStr[i - 1] = '?';
		}
		else
		{
			zStr[i - 1] = m_zEscString[i];
		}
	}
	zStr[i - 1] = '\0';

	printf( "\"<ESC>%s\"\n", zStr );
}

/**
 *
 */
void TermView::ParseBraceEsc()
{
	int argv[16];
	int argc = 0;
	int nNumber = 0;
	char nFinal = m_zEscString[m_nEscStringSize - 1];
	bool bPrivate = '?' == m_zEscString[2];
	int nStart = bPrivate ? 3 : 2;
	int i;

	for( i = nStart; i < m_nEscStringSize - 1; ++i )
	{
		if( isdigit( m_zEscString[i] ) )
		{
			nNumber = std::min( nNumber * 10 + m_zEscString[i] - '0', 9999 );
		}
		else if( ';' == m_zEscString[i] )
		{
			if( argc < 15 )
			{
				argv[argc++] = nNumber;
			}
			nNumber = 0;
		}
		else
		{
			InvalideEsc();
			m_nEscStringSize = 0;
			return;
		}
	}
	if( i > nStart )
	{
		argv[argc++] = nNumber;
	}

	/* For most of them no number, and 0, is 1 */
	int nDefault = ( argc > 0 && argv[0] > 0 ) ? argv[0] : 1;

	if( bPrivate )
	{
		if( nFinal == 'h' || nFinal == 'l' )
		{
			SetPrivateModes( argc, argv, nFinal == 'h' );
		}
		else
		{
			InvalideEsc();
			m_nEscStringSize = 0;
		}
		return;
	}

	switch ( nFinal )
	{
	case 'A':	// Move csr Up, no scroll.
		MoveCsr( 0, -nDefault, false );
		break;
	case 'B':	// Move csr Down, no scroll.
		MoveCsr( 0, nDefault, false );
		break;
	case 'C':	// Move csr Right n columns.
		MoveCsr( nDefault, 0, false );
		break;
	case 'D':	// Move csr Left n columns.
		MoveCsr( -nDefault, 0, false );
		break;
	case 'E':	// CR and down, no scroll.
		SetCsr( 0, m_cCsrPos.y + nDefault, false );
		break;
	case 'F':	// CR and up, no scroll.
		SetCsr( 0, m_cCsrPos.y - nDefault, false );
		break;
	case 'G':	// Move to column c.
	case '`':
		SetCsr( nDefault - 1, m_cCsrPos.y, false );
		break;
	case 'H':	// Move to row r, column c.
	case 'f':
		SetCsr( argc > 1 ? argv[1] - 1 : 0, nDefault - 1, false );
		break;
	case 'I':	// Tab
		PutChar( '\t' );
		break;
	case 'd':	// Move to row
		SetCsr( m_cCsrPos.x, nDefault - 1, false );
		break;
	case 'J':
		switch ( argc > 0 ? argv[0] : 0 )
		{
		case 0:
			EraseToEndOfLine();
			EraseToBottom();
			break;
		case 1:
			EraseFromTopToCursor();
			EraseToCursor();
			break;
		case 2:
			EraseScreen();
			break;
		}
		break;
	case 'K':
		switch ( argc > 0 ? argv[0] : 0 )
		{
		case 0:
			EraseToEndOfLine();
			break;
		case 1:
			EraseToCursor();
			break;
		case 2:
			EraseLine();
			break;
		}
		break;
	case 'L':	// Inserts a blank line at cursor.
		ScrollLines( nDefault );
		break;
	case 'M':
		ScrollLines( -nDefault );
		break;
	case 'P':
		DeleteChars( nDefault );
		break;
	case '@':
		InsertChars( nDefault );
		break;
	case 'm':	// Set display characteristics
		SetAttributes( argc, argv );
		break;
	case 'h':	// Insert mode
	case 'l':	// Replace mode
		if( nDefault == 4 )
		{
			m_bInsertMode = nFinal == 'h';
		}
		break;
	case 'r':	// Define scrolling region
		if( argc < 2 || argv[0] >= argv[1] )
			SetScrollWindow( 0, 1000000 );
		else
			SetScrollWindow( argv[0] - 1, argv[1] - 1 );
		break;
	default:
		InvalideEsc();
		m_nEscStringSize = 0;
		break;
	}
}

/**
 * The modes of "<ESC>[?1h"
 */
void TermView::SetPrivateModes( int nCount, const int *pnModes, bool bSet )
{
	for( int i = 0; i < nCount; ++i )
	{
		switch ( pnModes[i] )
		{
		case 1:
			m_bAlternateCursorKeys = bSet;
			break;
		case 5:
			m_nCurAttrib = bSet ? m_nCurAttrib | ATTR_INVERSE : m_nCurAttrib & ~ATTR_INVERSE;
			break;
		case 47:
			DEBUG( 2, "Buffer %d enabled\n", bSet );
			m_nCurrentBuffer = bSet;
			break;
		default:
			DEBUG( 1, "Unknown private mode %d\n", pnModes[i] );
			break;
		}
	}
}

/**
 * Colors and style of the characters that follow
 */
void TermView::SetAttributes( int nCount, const int *pnCodes )
{
	/* Where the palette has the bright colors, in the order of the codes */
	static const int anBright[] = { 0x8, 0xc, 0xa, 0xe, 0x9, 0xd, 0xb, 0xf };
	static const int nReset = 0;

	if( nCount == 0 )
	{
		pnCodes = &nReset;
		nCount = 1;
	}
	for( int i = 0; i < nCount; ++i )
	{
		int nCode = pnCodes[i];

		switch ( nCode )
		{
		case 0:
			m_nCurAttrib = g_nDefaultAttribs;
			break;
		case 1:
			m_nCurAttrib |= ATTR_BOLD;
			break;
		case 2:
			m_nCurAttrib |= ATTR_DIM;
			break;
		case 4:
			m_nCurAttrib |= ATTR_UNDERLINE;
			break;
		case 5:
			m_nCurAttrib |= ATTR_BLINK;
			break;
		case 7:
			m_nCurAttrib |= ATTR_INVERSE;
			break;
		case 8:
			m_nCurAttrib |= ATTR_INVISIBLE;
			break;
		case 22:
			m_nCurAttrib &= ~( ATTR_BOLD | ATTR_DIM );
			break;
		case 24:
			m_nCurAttrib &= ~ATTR_UNDERLINE;
			break;
		case 25:
			m_nCurAttrib &= ~ATTR_BLINK;
			break;
		case 27:
			m_nCurAttrib &= ~ATTR_INVERSE;
			break;
		case 28:
			m_nCurAttrib &= ~ATTR_INVISIBLE;
			break;
		case 38:	// One of 256 colors, or any: there are 16
		case 48:
			i += ( i + 1 < nCount && pnCodes[i + 1] == 2 ) ? 4 : 2;
			break;
		case 39:
			m_nCurAttrib = ( m_nCurAttrib & ~ATTR_FG_MASK ) | ( g_nDefaultAttribs & ATTR_FG_MASK );
			break;
		case 49:
			m_nCurAttrib = ( m_nCurAttrib & ~ATTR_BG_MASK ) | ( g_nDefaultAttribs & ATTR_BG_MASK );
			break;
		default:
			if( nCode >= 30 && nCode <= 37 )
			{
				m_nCurAttrib = ( m_nCurAttrib & ~ATTR_FG_MASK ) | ( nCode - 30 );
			}
			else if( nCode >= 40 && nCode <= 47 )
			{
				m_nCurAttrib = ( m_nCurAttrib & ~ATTR_BG_MASK ) | ( ( nCode - 40 ) << 4 );
			}
			else if( nCode >= 90 && nCode <= 97 )
			{
				m_nCurAttrib = ( m_nCurAttrib & ~ATTR_FG_MASK ) | anBright[nCode - 90];
			}
			else if( nCode >= 100 && nCode <= 107 )
			{
				m_nCurAttrib = ( m_nCurAttrib & ~ATTR_BG_MASK ) | ( anBright[nCode - 100] << 4 );
			}
			break;
		}
	}
}

/**
 * Takes the title from "<ESC>]0;title"
 */
void TermView::SetWindowTitle()
{
	const char *pzTitle = &m_zEscString[4];

	if( ( m_zEscString[2] == '0' || m_zEscString[2] == '2' ) && m_zEscString[3] == ';' && m_cTitle != pzTitle )
	{
		m_cTitle = pzTitle;
		GetWindow()->SetTitle( m_cTitle );
	}
}

/**
 *
 */
void TermView::AddEscCode( char nChar )
{
	static const int nMaxSize = sizeof( m_zEscString ) - 1;
	bool bString = m_nEscStringSize > 1 && strchr( "]PX^_", m_zEscString[1] ) != NULL;

	if( '\x1b' == nChar && !bString )
	{
		m_nEscStringSize = 0;	// The one before was not finished
	}
	if( m_nEscStringSize == nMaxSize )
	{
		// Too long: only its end counts now
		m_zEscString[nMaxSize - 2] = m_zEscString[nMaxSize - 1];
		m_nEscStringSize--;
	}
	m_zEscString[m_nEscStringSize] = nChar;
	m_nEscStringSize++;

	if( 1 == m_nEscStringSize )
	{
		return;
	}

	if( 2 == m_nEscStringSize )
	{
		switch ( nChar )
		{
		case '[':	// These go on
		case ']':
		case 'P':
		case 'X':
		case '^':
		case '_':
		case '(':
		case ')':
		case '*':
		case '+':
		case '#':
		case '%':
		case ' ':
			return;
		case 'c':	// Resets terminal.
			Reset();
			break;
		case 'D':	// Down, scroll in region.
			MoveCsr( 0, 1, true );
			break;
		case 'E':	// CR and cursor down (with scroll)
			SetCsr( 0, m_cCsrPos.y + 1, true );
			break;
		case 'M':	// Up, scroll in region (see later).
			MoveCsr( 0, -1, true );
			break;
		case '7':	// Save position and attributes.
			m_cSavedCsrPos = m_cCsrPos;
			m_nSavedAttribs = m_nCurAttrib;
			break;
		case '8':	// Restore position and attributes.
			SetCsr( m_cSavedCsrPos.x, m_cSavedCsrPos.y, false );
			m_nCurAttrib = m_nSavedAttribs;
			break;
		case '<':
		case '=':	// The modes of the key pad
		case '>':
			break;

		default:
			InvalideEsc();
			m_nEscStringSize = 0;
		}
	}
	else if( bString )
	{
		// Up to BEL or <ESC>\.
		if( nChar == 7 )
		{
			m_zEscString[m_nEscStringSize - 1] = '\0';
		}
		else if( nChar == '\\' && m_zEscString[m_nEscStringSize - 2] == '\x1b' )
		{
			m_zEscString[m_nEscStringSize - 2] = '\0';
		}
		else
		{
			return;
		}
		if( m_zEscString[1] == ']' )
		{
			SetWindowTitle();
		}
	}
	else if( m_zEscString[1] == '[' )
	{
		if( nChar < 0x40 )
		{
			return;
		}
		ParseBraceEsc();
	}
	else if( m_zEscString[1] == '(' )
	{
		m_nCharSet = ( nChar == '0' ) ? 1 : 0;	// Line Drawing; the others are not known
	}
	PrintEscStr();
	m_nEscStringSize = 0;
}

/**
 *
 */
void TermView::Write( const char *pBuffer, int nSize )
{
	int i = 0;

	m_cOutput.append( pBuffer, nSize );
	nSize = m_cOutput.size();
	while( i < nSize )
	{
		const char *pzChar = m_cOutput.data() + i;

		DEBUG( 6, "%03d '%c'\n", *pzChar, ( *pzChar < 32 ) ? '.' : *pzChar );
		if( m_nEscStringSize > 0 || '\x1b' == *pzChar )
		{
			AddEscCode( *pzChar );
			i++;
		}
		else
		{
			int nCharLen = utf8_char_length( *pzChar );

			if( i + nCharLen > nSize )
			{
				break;
			}
			PutChar( utf8_to_unicode( pzChar ) );
			i += nCharLen;
		}
	}
	m_cOutput.erase( 0, i );
}

/**
 *
 */
void TermView::ScrollBack( int nPos )
{
	int nMax = m_nTotLineCnt - m_cCurCharMapSize.y;
	int nScrollPos = std::max( 0, std::min( nMax - nPos, nMax ) );

	if( nScrollPos != m_nScrollPos )
	{
		m_nScrollPos = nScrollPos;
		memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
		m_bModified = true;
		RefreshDisplay();
	}
}

/**
 *
 */
void TermView::KeyDown( const char *pzString, const char *pzRawString, uint32_t nQualifiers )
{
	int nChar;

	if( nQualifiers & QUAL_DEADKEY ) {
		return;
	}

	if( ( nQualifiers & QUAL_SHIFT ) && pzRawString[0] == VK_INSERT )
	{
		Paste();
		return;
	}

	nChar = utf8_to_unicode( pzString );

	if( nQualifiers & QUAL_CTRL )
	{
		bool bExpandSel = false;

		/* A double click selects a word, also if the mouse does not move */
		if( m_bIsSelRangeValid && ( m_bIsSelectingWords || m_cSelectStart != m_cSelectEnd ) )
		{
			uint32_t nButtons;

			GetMouse( NULL, &nButtons );
			if( nButtons & 0x01 )
			{
				bExpandSel = true;
			}

			if( pzRawString[0] == 'c' ) {
				Copy();
				return;
			}
		}
		switch ( pzRawString[0] )
		{
		case 0:
			break;
		case 'v':
			Paste();
			break;
		case VK_UP_ARROW:
			if( m_nScrollPos < m_nTotLineCnt - m_cCurCharMapSize.y )
			{
				m_nScrollPos++;
				memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
				if( bExpandSel )
				{
					RemoveSelection();
					m_cSelectEnd.y -= m_cCharSize.y;
					if( nQualifiers & QUAL_ALT )
					{
						m_bIsSelRangeRect = true;
					}
					else
					{
						m_bIsSelRangeRect = false;
					}
					HighlightSelection();
				}
				m_bModified = true;
			}
			break;
		case VK_DOWN_ARROW:
			if( m_nScrollPos > 0 )
			{
				m_nScrollPos--;
				memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
				if( bExpandSel )
				{
					RemoveSelection();
					m_cSelectEnd.y += m_cCharSize.y;
					if( nQualifiers & QUAL_ALT )
					{
						m_bIsSelRangeRect = true;
					}
					else
					{
						m_bIsSelRangeRect = false;
					}
					HighlightSelection();
				}
				m_bModified = true;
			}
			break;
		case VK_PAGE_UP:
			if( bExpandSel )
			{
				RemoveSelection();
			}
			if( m_nScrollPos + m_cCurCharMapSize.y < m_nTotLineCnt - m_cCurCharMapSize.y - 1 )
			{
				m_nScrollPos += m_cCurCharMapSize.y;
				if( bExpandSel )
				{
					m_cSelectEnd.y -= m_cCurCharMapSize.y * m_cCharSize.y;
				}
			}
			else
			{
				if( bExpandSel )
				{
					m_cSelectEnd.y += ( m_nScrollPos - ( m_nTotLineCnt - m_cCurCharMapSize.y ) ) * m_cCharSize.y;
				}
				m_nScrollPos = m_nTotLineCnt - m_cCurCharMapSize.y;
			}
			memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
			if( bExpandSel )
			{
				if( nQualifiers & QUAL_ALT )
				{
					m_bIsSelRangeRect = true;
				}
				else
				{
					m_bIsSelRangeRect = false;
				}
				HighlightSelection();
			}
			m_bModified = true;
			break;
		case VK_PAGE_DOWN:
			if( bExpandSel )
			{
				RemoveSelection();
			}
			if( m_nScrollPos > m_cCurCharMapSize.y )
			{
				if( bExpandSel )
				{
					m_cSelectEnd.y += m_cCurCharMapSize.y * m_cCharSize.y;
				}
				m_nScrollPos -= m_cCurCharMapSize.y;
			}
			else
			{
				if( bExpandSel )
				{
					m_cSelectEnd.y += m_nScrollPos * m_cCharSize.y;
				}
				m_nScrollPos = 0;
			}
			memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
			if( bExpandSel )
			{
				if( nQualifiers & QUAL_ALT )
				{
					m_bIsSelRangeRect = true;
				}
				else
				{
					m_bIsSelRangeRect = false;
				}
				HighlightSelection();
			}

			m_bModified = true;
			break;
		case VK_HOME:
			if( bExpandSel )
			{
				RemoveSelection();
				m_cSelectEnd.y += ( m_nScrollPos - ( m_nTotLineCnt - m_cCurCharMapSize.y ) ) * m_cCharSize.y;
				if( nQualifiers & QUAL_ALT )
				{
					m_bIsSelRangeRect = true;
				}
				else
				{
					m_bIsSelRangeRect = false;
				}
				HighlightSelection();
			}
			m_nScrollPos = m_nTotLineCnt - m_cCurCharMapSize.y;
			memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
			m_bModified = true;
			break;
		case VK_END:
			if( bExpandSel )
			{
				RemoveSelection();
				m_cSelectEnd.y += m_nScrollPos * m_cCharSize.y;
				if( nQualifiers & QUAL_ALT )
				{
					m_bIsSelRangeRect = true;
				}
				else
				{
					m_bIsSelRangeRect = false;
				}
				HighlightSelection();
			}

			m_nScrollPos = 0;
			memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
			m_bModified = true;
			break;
		case VK_INSERT:
			Copy();
			break;
		case VK_RIGHT_ARROW:
			break;
		case VK_LEFT_ARROW:
			break;
		default:
			g_pcPty->Write( pzString, utf8_char_length( pzString[0] ) );
			break;
		}
	}
	else
	{
		if( 0 != nChar && 0 != m_nScrollPos )
		{
			m_nScrollPos = 0;
			memset( m_pabModifiedLines, true, sizeof( m_pabModifiedLines[0] ) * m_cCurCharMapSize.y );
			m_bModified = true;
		}

		switch ( nChar )
		{
		case 0:
			break;
		case VK_UP_ARROW:
			if( m_bAlternateCursorKeys )
			{
				g_pcPty->Write( "\x1bOA", 3 );
			}
			else
			{
				g_pcPty->Write( "\x1b[A", 3 );
			}
			break;
		case VK_DOWN_ARROW:
			if( m_bAlternateCursorKeys )
			{
				g_pcPty->Write( "\x1bOB", 3 );
			}
			else
			{
				g_pcPty->Write( "\x1b[B", 3 );
			}
			break;
		case VK_RIGHT_ARROW:
			if( m_bAlternateCursorKeys )
			{
				g_pcPty->Write( "\x1bOC", 3 );
			}
			else
			{
				g_pcPty->Write( "\x1b[C", 3 );
			}
			break;
		case VK_LEFT_ARROW:
			if( m_bAlternateCursorKeys )
			{
				g_pcPty->Write( "\x1bOD", 3 );
			}
			else
			{
				g_pcPty->Write( "\x1b[D", 3 );
			}
			break;
		case VK_END:
			g_pcPty->Write( "\x05", 1 );
			break;
		case VK_PAGE_UP:
			g_pcPty->Write( "\x1b[5~", 4 );
			break;
		case VK_PAGE_DOWN:
			g_pcPty->Write( "\x1b[6~", 4 );
			break;
		case VK_DELETE:
			g_pcPty->Write( "\x1b[3~", 4 );
			break;
		case VK_BACKSPACE:
			g_pcPty->Write( "\x08", 1 );
			break;
		case VK_ENTER:
			g_pcPty->Write( "\r", 1 );
			break;
		case VK_INSERT:
			g_pcPty->Write( "\x1b[2~", 4 );
			break;
		case VK_FUNCTION_KEY:
			{
				Message *pcMsg = GetLooper()->GetCurrentMessage();
				int32_t nKeyCode;

				if( pcMsg == NULL || pcMsg->FindInt32( "_raw_key", &nKeyCode ) != 0 )
				{
					return;
				}

				switch ( nKeyCode )
				{
				case 2:	// F1
					g_pcPty->Write( "\x1b[11~", 5 );
					break;
				case 3:	// F2
					g_pcPty->Write( "\x1b[12~", 5 );
					break;
				case 4:	// F3
					g_pcPty->Write( "\x1b[13~", 5 );
					break;
				case 5:	// F4
					g_pcPty->Write( "\x1b[14~", 5 );
					break;
				case 6:	// F5
					g_pcPty->Write( "\x1b[15~", 5 );
					break;
				case 7:	// F6
					g_pcPty->Write( "\x1b[17~", 5 );
					break;
				case 8:	// F7
					g_pcPty->Write( "\x1b[18~", 5 );
					break;
				case 9:	// F8
					g_pcPty->Write( "\x1b[19~", 5 );
					break;
				case 10:	// F9
					g_pcPty->Write( "\x1b[20~", 5 );
					break;
				case 11:	// F10
					g_pcPty->Write( "\x1b[21~", 5 );
					break;
				case 12:	// F11
					g_pcPty->Write( "\x1b[23~", 5 );
					break;
				case 13:	// F12
					g_pcPty->Write( "\x1b[24~", 5 );
					break;


				}
				break;
			}
		default:
			g_pcPty->Write( pzString, utf8_char_length( pzString[0] ) );
			break;
		}
	}

	RefreshDisplay();
}
