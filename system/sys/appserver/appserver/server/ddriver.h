#ifndef	INTERFACE_DDRIVER_HPP
#define	INTERFACE_DDRIVER_HPP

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

#include <gui/region.h>
#include <gui/guidefines.h>
#include <util/locker.h>

#include "desktop.h"

#include <vector>

class	SrvBitmap;
class	Glyph;
class	MousePtr;
class	SrvSprite;

extern SrvBitmap* g_pcScreenBitmap;

#ifdef SYLLABLE_RENDER_STATS
/* One render packet per dispatch thread. Count destination rectangles,
 * including overlaps, rather than estimating actual writes inside a mask. */
struct RenderStats
{
	int visits, rects;
	long long pixels, copies;
};
extern thread_local RenderStats g_sRenderStats;
#endif

struct BitmapScale
{
    os::IPoint origin;
    uint32_t dx, dy;
};

struct DisplayMemObj
{
	struct DisplayMemObj* pcPrev;
	struct DisplayMemObj* pcNext;
	bool bFree;
	uint32_t nOffset;
	uint32_t nObjStart;
	uint32_t nSize;
};

class DisplayDriver
{
public:
	/* Video driver API */
	
	/* Construction/Destruction */
    DisplayDriver();
    virtual	    ~DisplayDriver();

    virtual area_id  Open() = 0;
    virtual void	 Close() = 0;
 
	/* Screenmodes */
    virtual int	    GetScreenModeCount() = 0;   
    virtual bool    GetScreenModeDesc( int nIndex, os::screen_mode* psMode ) = 0;
    virtual int		SetScreenMode( os::screen_mode sMode ) = 0;
    virtual os::screen_mode GetCurrentScreenMode() = 0;
	virtual int		GetFramebufferOffset();
   
	/* Acceleration */
    virtual void	LockBitmap( SrvBitmap* pcDstBitmap, SrvBitmap* pcSrcBitmap, os::IRect cSrcRect, os::IRect cDstRect );
    virtual void	UnlockBitmap( SrvBitmap* pcDstBitmap, SrvBitmap* pcSrcBitmap, os::IRect cSrcRect, os::IRect cDstRect );
    
    /* A driver can merge its damage notifications for a screen text run. */
    virtual void	BeginGlyphBatch() {}
    virtual void	EndGlyphBatch() {}

    virtual bool	DrawLine( SrvBitmap* psBitMap, const os::IRect& cClipRect,
				  const os::IPoint& cPnt1, const os::IPoint& cPnt2, const os::Color32_s& sColor, int nMode );
    virtual bool	FillRect( SrvBitmap* psBitMap, const os::IRect& cRect, const os::Color32_s& sColor, int nMode );
    virtual bool	BltBitmap( SrvBitmap* pcDstBitMap, SrvBitmap* pcSrcBitMap, os::IRect cSrcRect, os::IRect cDstRect, int nMode, int nAlpha );
    void			StretchBitmap( SrvBitmap* pcDst, SrvBitmap* pcSrc, const os::IRect& cSrcRect, const BitmapScale& scale, const os::IRect& cClip, int nMode );
    
    /* Video overlays */
    virtual bool	CreateVideoOverlay( const os::IPoint& cSize, const os::IRect& cDst, os::color_space eFormat, os::Color32_s sColorKey, area_id *phArea );
    virtual bool	RecreateVideoOverlay( const os::IPoint& cSize, const os::IRect& cDst, os::color_space eFormat, area_id *phArea );
    virtual void	DeleteVideoOverlay( area_id *phArea );

	virtual status_t Control( int nCommand, void* pData, uint32_t nDataSize );
	
	// --------------------------------------------------------------------------------

	/* Internal methods */
	
	/* Lines */
	static bool	ClipLine( const os::IRect& cRect, int* x1, int* y1, int* x2, int* y2 );
	
	/* Memory management */
	void		InitMemory( uint32_t nOffset, uint32_t nSize, uint32_t nMemObjAlign, uint32_t nRowAlign );
	status_t	AllocateMemory( uint32_t nSize, uint32_t* pnOffset );
	SrvBitmap*	AllocateBitmap( int nWidth, int nHeight, os::color_space eColorSpc );
	void		FreeMemory( uint32_t nOffset );
	
	/* Cursor management */
	void		SetCursorBitmap( os::mouse_ptr_mode eMode, const os::IPoint& cHotSpot, const void* pRaster, int nWidth, int nHeight );
    void		MouseOn();
    void		MouseOff();
    void		SetMousePos( os::IPoint cNewPos );
    
    /* Text rendering */
	void 		RenderGlyph( SrvBitmap *pcBitmap, Glyph* pcGlyph,
				 const os::IPoint& cPos, const os::IRect& cClipRect, const os::Color32_s& sFgColor ); 
	void		RenderGlyphBlend( SrvBitmap *pcBitmap, Glyph* pcGlyph,
				 const os::IPoint& cPos, const os::IRect& cClipRect, const os::Color32_s& sFgColor );      
	void		RenderGlyph( SrvBitmap *pcBitmap, Glyph* pcGlyph,
				 const os::IPoint& cPos, const os::IRect& cClipRect, const uint32_t* anPallette );
private:
	void		FillBlit16( uint16_t *pDst, int nMod, int W, int H, uint16_t nColor );
	void		FillBlit32( uint32_t *pDst, int nMod, int W, int H, uint32_t nColor );
	void		FillAlpha16( uint16_t *pDst, int nMod, int W, int H, uint32_t nColor );
	void		FillAlpha32( uint32_t *pDst, int nMod, int W, int H, uint32_t nColor, uint32_t nFlags );
	void		DrawLine16( SrvBitmap * pcBitmap, const os::IRect & cClip, int x1, int y1, int x2, int y2, uint16_t nColor, uint32_t nColor32, int nMode );
	void 		DrawLine32( SrvBitmap * pcBitmap, const os::IRect & cClip, int x1, int y1, int x2, int y2, uint32_t nColor, int nMode );
private:
	virtual void	__VW_reserved1__();
    virtual void	__VW_reserved2__();
    virtual void	__VW_reserved3__();
    virtual void	__VW_reserved4__();
    virtual void	__VW_reserved5__();
    virtual void	__VW_reserved6__();
    virtual void	__VW_reserved7__();
    virtual void	__VW_reserved8__();
    virtual void	__VW_reserved9__();
    
    SrvBitmap*   	m_pcMouseImage;
    SrvSprite*		m_pcMouseSprite;
    os::IPoint		m_cMousePos;
    os::IPoint		m_cCursorHotSpot;
    
    uint8_t*			m_pVideoMem;
    DisplayMemObj*	m_psFirstMemObj;
    uint32_t			m_nMemObjAlign;
    uint32_t			m_nRowAlign;
};

typedef DisplayDriver* gfxdrv_init_func( int nFd );


#endif	//	INTERFACE_DDRIVER_HPP

