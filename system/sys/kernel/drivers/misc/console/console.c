/*
 *  The Syllable kernel
 *  Console on the screen and the keyboard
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

/*
 * One terminal, /dev/tty1, on the screen that the boot loader left in a
 * graphics mode (get_boot_framebuffer()) and the keyboards. Without such a
 * screen the driver does not start. A program that takes the screen
 * (/dev/graphics/framebuffer) has the keyboards too until it gives it back.
 *
 *   programs --tty_write()--> terminal --con_tty_write()--> teken --> pixels
 *   programs <--tty_read()--- terminal <--tty_input()-- con_key() <-- keys
 *
 * Until the first program opens the terminal the screen shows the kernel's
 * log, which the kernel gives to con_log(). After that the screen is the
 * terminal's, and the log comes back only when the kernel stops with a
 * panic.
 *
 * The keys come as "went down" and "went up" from the threads that read the
 * keyboards, one for each, through a queue, to the thread that turns them
 * into characters. The PS/2 and the USB keyboard driver give the same
 * numbers for the keys. That thread also repeats a key that is held: a keyboard's
 * driver passes on no repeats, and a USB keyboard makes none. It waits for
 * the queue with a time limit while a key is down and without one
 * otherwise, so nothing runs while no key is held.
 *
 * teken (FreeBSD's terminal emulator) keeps the state of the terminal and
 * carries out the escape sequences; it calls back to put a character in a
 * cell, fill or copy cells and move the cursor. The cells are kept in
 * memory too: a copy reads them there, not from the screen, and draws only
 * the cells that change.
 *
 * The console draws in the mode of the boot loader only. The program that
 * has the screen can give it another size on QEMU's standard video card
 * (fb_set_size()), and the console sets the old one again before it draws.
 */

#include <posix/errno.h>
#include <posix/ioctls.h>
#include <posix/termios.h>
#include <posix/fcntl.h>
#include <posix/signal.h>

#include <kernel/types.h>
#include <kernel/string.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/areas.h>
#include <kernel/malloc.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/threads.h>
#include <kernel/schedule.h>
#include <kernel/signal.h>
#include <kernel/multiboot.h>
#include <kernel/tty.h>
#include <kernel/pci.h>
#include <kernel/isa_io.h>
#include <atheos/device.h>

#include <syllable/framebuffer.h>

#include <macros.h>

#include "teken/teken.h"

/* What spleen8x16.h uses of OpenBSD's <dev/wscons/wsconsio.h> */
typedef unsigned char u_char;
struct wsdisplay_font
{
	const char *name;
	int index;
	int firstchar;
	int numchars;
	int encoding;
	unsigned int fontwidth;
	unsigned int fontheight;
	unsigned int stride;
	int bitorder;
	int byteorder;
	void *cookie;
	void *data;
};

#define WSDISPLAY_FONTENC_ISO	0
#define WSDISPLAY_FONTORDER_L2R	1

#include "spleen8x16.h"

#define FONT_WIDTH	8
#define FONT_HEIGHT	16
#define FONT_FIRST	' '

typedef struct
{
	uint8 cc_nChar;		/* a character of the font */
	uint8 cc_nFg;		/* colours, indexes into g_anPalette */
	uint8 cc_nBg;
	uint8 cc_nPad;
} ConCell_s;

static BootFramebuffer_s g_sFb;
static area_id g_hFbArea = -1;
static uint8 *g_pFb;
static ConCell_s *g_pasCells;
static int g_nCols;
static int g_nRows;
static uint32 g_anPalette[16];

static teken_t g_sTeken;
static teken_pos_t g_sCursor;
static bool g_bCursorOn = true;
static char g_anRespond[32];	/* an answer of the terminal, for con_tty_write() to send */
static int g_nRespondLen;

static Tty_s *g_psTty;
static int g_nDevNode;
static sem_id g_hScreenMutex = -1;	/* teken and all of the above */
static sem_id g_hOpenMutex = -1;	/* g_asKeyboards, g_hKeyThread */
static sem_id g_hStartQueue = -1;	/* writers wait here while the stop key holds the output */
static SpinLock_s g_sStartLock = INIT_SPIN_LOCK( "console_start" );

/* Who the screen shows: the kernel's log, or the terminal */
static bool g_bShowLog = true;
static bool g_bPanic = false;
/* /dev/graphics/framebuffer is open: a program draws on the screen, and the
   console only keeps its cells, until the screen is given back or a panic
   takes it. Changed with g_hScreenMutex and g_sLogLock both held. */
static bool g_bScreenTaken = false;
static int g_nFbNode = -1;
/* The screen as it is now: g_sFb, or as the program that has it wants it.
   Changed with g_sLogLock held. */
static struct fb_mode g_sFbMode;
static struct fb_sizes g_sFbSizes;	/* which ones it can have */
static SpinLock_s g_sLogLock = INIT_SPIN_LOCK( "console_log" );

/* QEMU's standard video card, which is also that of Bochs. It has registers
   for the mode, whose number goes into one port and the value into another
   (QEMU's docs/specs/standard-vga.rst). */
#define DISPI_PCI_VENDOR	0x1234
#define DISPI_PCI_DEVICE	0x1111
#define DISPI_PORT_NUMBER	0x1ce
#define DISPI_PORT_VALUE	0x1cf

enum
{
	DISPI_ID,		/* 0xb0c0 and the version */
	DISPI_WIDTH,
	DISPI_HEIGHT,
	DISPI_BPP,
	DISPI_ENABLE,
	DISPI_LINE_WIDTH = 6,	/* pixels */
	DISPI_MEMORY = 10	/* 64 KB each */
};

#define DISPI_ENABLED	0x01
#define DISPI_LINEAR	0x40

/* The keyboards. Each has a thread that reads it into the queue. A program
   that takes the screen (fb_open()) opens the keyboards itself, so their
   threads are ended, which closes them, and started again when it gives the
   screen back. Changed with g_hOpenMutex held. */
typedef struct
{
	const char *kb_pzPath;
	const char *kb_pzThread;
	int kb_nFile;		/* opened by con_open() or the thread, closed by the thread */
	thread_id kb_hThread;
	sem_id kb_hRetry;	/* the thread waits here when the keyboard is gone */
	bool kb_bRun;		/* cleared to end the thread */
	bool kb_bGivenUp;	/* to be started when the screen is given back */
} ConKeyboard_s;

static ConKeyboard_s g_asKeyboards[] = {
	{ "/dev/keybd", "console_kbd", -1, -1, -1 },	/* PS/2 */
	{ "/dev/input/usb_keyboard", "console_usbkbd", -1, -1, -1 },
};

#define NUM_KEYBOARDS	( ( int )( sizeof( g_asKeyboards ) / sizeof( g_asKeyboards[0] ) ) )

static thread_id g_hKeyThread = -1;	/* takes the keys from the queue */
static bool g_bRunKbdThread;

#define KEY_QUEUE_SIZE	64
static uint8 g_anKeyQueue[KEY_QUEUE_SIZE];
static int g_nKeyQueueIn;
static int g_nKeyQueueOut;
static SpinLock_s g_sKeyQueueLock = INIT_SPIN_LOCK( "console_keys" );
static sem_id g_hKeyQueue = -1;		/* counts the keys in the queue */
static bool g_bForgetKeys;		/* the keys that are down are released elsewhere */

#define REPEAT_DELAY	500000LL	/* a held key repeats after this many microseconds */
#define REPEAT_PERIOD	33000LL		/* and then every so many */

/* The keys by the numbers that the keyboard driver gives (ps2.h): what a
 * key sends by itself and with shift. US layout. */
static char g_anPlain[128];
static char g_anShift[128];

#define KEY_CAPS_LOCK	0x3b
#define KEY_LSHIFT	0x4b
#define KEY_RSHIFT	0x56
#define KEY_LCTRL	0x5c
#define KEY_LALT	0x5d
#define KEY_RALT	0x5f
#define KEY_RCTRL	0x60
#define KEY_TAB		0x26
#define KEY_UP_FLAG	0x80

static const struct
{
	uint8 nKey;
	uint8 nTeken;
} g_asSpecialKeys[] =
{
	{ 0x57, TKEY_UP }, { 0x62, TKEY_DOWN }, { 0x61, TKEY_LEFT }, { 0x63, TKEY_RIGHT },
	{ 0x20, TKEY_HOME }, { 0x35, TKEY_END }, { 0x1f, TKEY_INSERT }, { 0x34, TKEY_DELETE },
	{ 0x21, TKEY_PAGE_UP }, { 0x36, TKEY_PAGE_DOWN },
	{ 0x02, TKEY_F1 }, { 0x03, TKEY_F2 }, { 0x04, TKEY_F3 }, { 0x05, TKEY_F4 },
	{ 0x06, TKEY_F5 }, { 0x07, TKEY_F6 }, { 0x08, TKEY_F7 }, { 0x09, TKEY_F8 },
	{ 0x0a, TKEY_F9 }, { 0x0b, TKEY_F10 }, { 0x0c, TKEY_F11 }, { 0x0d, TKEY_F12 }
};

/*****************************************************************************
 * NAME:
 * DESC:
 *	Draws a cell, the other way round where the cursor is.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void con_draw_cell( int nCol, int nRow )
{
	const ConCell_s *psCell = &g_pasCells[nRow * g_nCols + nCol];
	const uint8 *pGlyph = spleen8x16_data + ( psCell->cc_nChar - FONT_FIRST ) * FONT_HEIGHT;
	uint8 *pLine = g_pFb + nRow * FONT_HEIGHT * g_sFb.bf_nPitch + nCol * FONT_WIDTH * 4;
	uint32 nFg = g_anPalette[psCell->cc_nFg];
	uint32 nBg = g_anPalette[psCell->cc_nBg];
	int x;
	int y;

	if ( g_bScreenTaken && g_bPanic == false )
	{
		return;
	}
	if ( g_bCursorOn && nCol == g_sCursor.tp_col && nRow == g_sCursor.tp_row )
	{
		uint32 nTmp = nFg;

		nFg = nBg;
		nBg = nTmp;
	}
	for ( y = 0; y < FONT_HEIGHT; ++y )
	{
		uint32 *pPixel = ( uint32 * )pLine;
		uint8 nBits = pGlyph[y];

		for ( x = 0; x < FONT_WIDTH; ++x )
		{
			pPixel[x] = ( nBits & ( 0x80 >> x ) ) ? nFg : nBg;
		}
		pLine += g_sFb.bf_nPitch;
	}
}

static void con_draw_all( void )
{
	int nCol;
	int nRow;

	for ( nRow = 0; nRow < g_nRows; ++nRow )
	{
		for ( nCol = 0; nCol < g_nCols; ++nCol )
		{
			con_draw_cell( nCol, nRow );
		}
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The character of the font for a Unicode character. The font has
 *	Latin-1 only: the lines of a box become ASCII, the rest '?'.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static uint8 con_font_char( teken_char_t nChar )
{
	if ( nChar < FONT_FIRST || ( nChar >= 0x7f && nChar < 0xa0 ) )
	{
		return ( ' ' );
	}
	if ( nChar < 0x100 )
	{
		return ( nChar );
	}
	if ( nChar >= 0x2500 && nChar <= 0x257f )
	{
		if ( nChar == 0x2500 || nChar == 0x2501 )
		{
			return ( '-' );
		}
		if ( nChar == 0x2502 || nChar == 0x2503 )
		{
			return ( '|' );
		}
		return ( '+' );
	}
	return ( '?' );
}

static void con_make_cell( ConCell_s *psCell, teken_char_t nChar, const teken_attr_t *psAttr )
{
	uint8 nFg = teken_256to16( psAttr->ta_fgcolor );
	uint8 nBg = teken_256to16( psAttr->ta_bgcolor );

	if ( psAttr->ta_format & TF_BOLD )
	{
		nFg |= TC_LIGHT;
	}
	if ( psAttr->ta_format & TF_REVERSE )
	{
		uint8 nTmp = nFg;

		nFg = nBg;
		nBg = nTmp;
	}
	psCell->cc_nChar = con_font_char( nChar );
	psCell->cc_nFg = nFg;
	psCell->cc_nBg = nBg;
	psCell->cc_nPad = 0;
}

static void con_set_cell( int nCol, int nRow, const ConCell_s *psNew )
{
	ConCell_s *psCell = &g_pasCells[nRow * g_nCols + nCol];

	if ( memcmp( psCell, psNew, sizeof( *psCell ) ) != 0 )
	{
		*psCell = *psNew;
		con_draw_cell( nCol, nRow );
	}
}

/*
 * What teken calls, from teken_input() and so with g_hScreenMutex held
 */

static void con_tf_bell( void *pData )
{
}

static void con_tf_cursor( void *pData, const teken_pos_t *psPos )
{
	teken_pos_t sOld = g_sCursor;

	g_sCursor = *psPos;
	con_draw_cell( sOld.tp_col, sOld.tp_row );
	con_draw_cell( g_sCursor.tp_col, g_sCursor.tp_row );
}

static void con_tf_putchar( void *pData, const teken_pos_t *psPos, teken_char_t nChar, const teken_attr_t *psAttr )
{
	ConCell_s sCell;

	con_make_cell( &sCell, nChar, psAttr );
	con_set_cell( psPos->tp_col, psPos->tp_row, &sCell );
}

static void con_tf_fill( void *pData, const teken_rect_t *psRect, teken_char_t nChar, const teken_attr_t *psAttr )
{
	ConCell_s sCell;
	int nCol;
	int nRow;

	con_make_cell( &sCell, nChar, psAttr );
	for ( nRow = psRect->tr_begin.tp_row; nRow < psRect->tr_end.tp_row; ++nRow )
	{
		for ( nCol = psRect->tr_begin.tp_col; nCol < psRect->tr_end.tp_col; ++nCol )
		{
			con_set_cell( nCol, nRow, &sCell );
		}
	}
}

static void con_tf_copy( void *pData, const teken_rect_t *psRect, const teken_pos_t *psPos )
{
	int nWidth = psRect->tr_end.tp_col - psRect->tr_begin.tp_col;
	int nHeight = psRect->tr_end.tp_row - psRect->tr_begin.tp_row;
	int nSrcCol = psRect->tr_begin.tp_col;
	int nSrcRow = psRect->tr_begin.tp_row;
	int x;
	int y;

	/* From the end when the cells move towards it, not to read what was
	   just written */
	if ( psPos->tp_row > nSrcRow || ( psPos->tp_row == nSrcRow && psPos->tp_col > nSrcCol ) )
	{
		for ( y = nHeight - 1; y >= 0; --y )
		{
			for ( x = nWidth - 1; x >= 0; --x )
			{
				con_set_cell( psPos->tp_col + x, psPos->tp_row + y, &g_pasCells[( nSrcRow + y ) * g_nCols + nSrcCol + x] );
			}
		}
	}
	else
	{
		for ( y = 0; y < nHeight; ++y )
		{
			for ( x = 0; x < nWidth; ++x )
			{
				con_set_cell( psPos->tp_col + x, psPos->tp_row + y, &g_pasCells[( nSrcRow + y ) * g_nCols + nSrcCol + x] );
			}
		}
	}
}

static void con_tf_param( void *pData, int nParam, unsigned int nValue )
{
	if ( nParam == TP_SHOWCURSOR )
	{
		g_bCursorOn = nValue != 0;
		con_draw_cell( g_sCursor.tp_col, g_sCursor.tp_row );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The terminal answers a question of a program (where the cursor is,
 *	what it is). The answer is input, which con_tty_write() sends when
 *	it has let go of the screen: the echo of input comes back here.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void con_tf_respond( void *pData, const void *pBuf, size_t nLen )
{
	if ( g_nRespondLen + nLen <= sizeof( g_anRespond ) )
	{
		memcpy( g_anRespond + g_nRespondLen, pBuf, nLen );
		g_nRespondLen += nLen;
	}
}

static const teken_funcs_t g_sTekenFuncs = {
	con_tf_bell,
	con_tf_cursor,
	con_tf_putchar,
	con_tf_fill,
	con_tf_copy,
	NULL,			/* pre_input */
	NULL,			/* post_input */
	con_tf_param,
	con_tf_respond
};

/*****************************************************************************
 * NAME:
 * DESC:
 *	Takes the output of the terminal to the screen. While the stop key
 *	holds the output it waits for the start key, or refuses with
 *	O_NONBLOCK.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int con_tty_write( void *pData, const char *pzBuf, size_t nLen, int nFlags )
{
	char anRespond[sizeof( g_anRespond )];
	int nRespondLen;
	uint32 nFlg;
	int nError;

	if ( g_bPanic )
	{
		/* the screen is the log's for good */
		return ( nLen );
	}
	for ( ;; )
	{
		nFlg = spinlock_disable( &g_sStartLock );
		if ( tty_output_stopped( g_psTty ) == false )
		{
			spinunlock_enable( &g_sStartLock, nFlg );
			break;
		}
		if ( nFlags & O_NONBLOCK )
		{
			spinunlock_enable( &g_sStartLock, nFlg );
			return ( -EWOULDBLOCK );
		}
		nError = spinunlock_and_suspend( g_hStartQueue, &g_sStartLock, nFlg, INFINITE_TIMEOUT );
		if ( nError < 0 )
		{
			/* spinunlock_and_suspend() let go of the lock on every path */
			return ( nError );
		}
	}
	LOCK( g_hScreenMutex );
	teken_input( &g_sTeken, pzBuf, nLen );
	nRespondLen = g_nRespondLen;
	memcpy( anRespond, g_anRespond, nRespondLen );
	g_nRespondLen = 0;
	UNLOCK( g_hScreenMutex );

	if ( nRespondLen > 0 )
	{
		tty_input( g_psTty, anRespond, nRespondLen, O_NONBLOCK );
	}
	return ( nLen );
}

static void con_tty_start( void *pData )
{
	uint32 nFlg;

	nFlg = spinlock_disable( &g_sStartLock );
	wakeup_sem( g_hStartQueue, true );
	spinunlock_enable( &g_sStartLock, nFlg );
}

static const TtyOperations_s g_sTtyOperations = {
	con_tty_write,
	con_tty_start,
	NULL
};

/* The keys that change what others send; only the key thread uses them */
static bool bShift[2];
static bool bCtrl[2];
static bool bAlt[2];
static bool bCapsLock;

static uint16 dispi_read( int nRegister )
{
	outw( nRegister, DISPI_PORT_NUMBER );
	return ( inw( DISPI_PORT_VALUE ) );
}

static void dispi_write( int nRegister, uint16 nValue )
{
	outw( nRegister, DISPI_PORT_NUMBER );
	outw( nValue, DISPI_PORT_VALUE );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Gives the screen a size, one of g_sFbSizes, with which it is black.
 *	Nothing happens when it has that size, so the card is asked only when
 *	it is the one that fb_find_sizes() knows.
 * NOTE:
 *	g_sLogLock is held.
 * SEE ALSO:
 ****************************************************************************/

static void fb_set_size( uint32 nWidth, uint32 nHeight, uint32 nPitch )
{
	if ( nWidth == g_sFbMode.fm_nWidth && nHeight == g_sFbMode.fm_nHeight )
	{
		return;
	}
	dispi_write( DISPI_ENABLE, 0 );
	dispi_write( DISPI_WIDTH, nWidth );
	dispi_write( DISPI_HEIGHT, nHeight );
	dispi_write( DISPI_BPP, g_sFb.bf_nBpp );
	dispi_write( DISPI_ENABLE, DISPI_ENABLED | DISPI_LINEAR );
	dispi_write( DISPI_LINE_WIDTH, nPitch / 4 );
	g_sFbMode.fm_nWidth = nWidth;
	g_sFbMode.fm_nHeight = nHeight;
	g_sFbMode.fm_nPitch = nPitch;
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The kernel's log, for as long as the screen shows it: from the
 *	start of the driver to the first open of the terminal, and again
 *	from a panic on.
 * NOTE:
 *	The kernel calls this with its log locked and interrupts off; a
 *	printk() from here would not return. After a panic the terminal
 *	is not asked: a thread may be stopped in the middle of writing to
 *	it, and what the log shows matters more than what that leaves.
 * SEE ALSO:
 ****************************************************************************/

static void con_log( const char *pData, int nSize, bool bPanic )
{
	uint32 nFlg = spinlock_disable( &g_sLogLock );
	int i;

	if ( bPanic && g_bPanic == false )
	{
		static const char zStart[] = "\030\033[0m\033[?25l\r\n\033[1;37;41m";

		g_bPanic = true;
		g_bShowLog = true;
		if ( g_bScreenTaken )
		{
			fb_set_size( g_sFb.bf_nWidth, g_sFb.bf_nHeight, g_sFb.bf_nPitch );
			con_draw_all();
		}
		teken_input( &g_sTeken, zStart, sizeof( zStart ) - 1 );
	}
	if ( g_bShowLog )
	{
		for ( i = 0; i < nSize; ++i )
		{
			if ( pData[i] == '\n' )
			{
				teken_input( &g_sTeken, "\r\n", 2 );
			}
			else if ( pData[i] != '\r' && pData[i] != '\033' )
			{
				teken_input( &g_sTeken, &pData[i], 1 );
			}
		}
		g_nRespondLen = 0;
	}
	spinunlock_enable( &g_sLogLock, nFlg );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	A key went down or up. Returns true for the keys that change what
 *	others send, which send nothing themselves.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static bool con_modifier_key( uint8 nKey, bool bDown )
{
	switch ( nKey )
	{
	case KEY_LSHIFT:
		bShift[0] = bDown;
		return ( true );
	case KEY_RSHIFT:
		bShift[1] = bDown;
		return ( true );
	case KEY_LCTRL:
		bCtrl[0] = bDown;
		return ( true );
	case KEY_RCTRL:
		bCtrl[1] = bDown;
		return ( true );
	case KEY_LALT:
		bAlt[0] = bDown;
		return ( true );
	case KEY_RALT:
		bAlt[1] = bDown;
		return ( true );
	case KEY_CAPS_LOCK:
		if ( bDown )
		{
			bCapsLock = !bCapsLock;
		}
		return ( true );
	}
	return ( false );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Sends what a key stands for to the terminal: when it goes down,
 *	and again for each repeat.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void con_key( uint8 nKey )
{
	char anBuf[16];
	int nLen = 0;
	int nTeken = -1;
	char nChar;
	int i;

	if ( nKey == KEY_TAB && ( bShift[0] || bShift[1] ) )
	{
		nTeken = TKEY_BTAB;
	}
	for ( i = 0; i < sizeof( g_asSpecialKeys ) / sizeof( g_asSpecialKeys[0] ); ++i )
	{
		if ( g_asSpecialKeys[i].nKey == nKey )
		{
			nTeken = g_asSpecialKeys[i].nTeken;
		}
	}
	if ( nTeken >= 0 )
	{
		const char *pzSequence;

		/* The sequence depends on the mode the terminal is in */
		LOCK( g_hScreenMutex );
		pzSequence = teken_get_sequence( &g_sTeken, nTeken );
		UNLOCK( g_hScreenMutex );
		if ( pzSequence != NULL )
		{
			tty_input( g_psTty, pzSequence, strlen( pzSequence ), O_NONBLOCK );
		}
		return;
	}
	nChar = g_anPlain[nKey];
	if ( nChar == 0 )
	{
		return;
	}
	if ( bCtrl[0] || bCtrl[1] )
	{
		if ( nChar >= 'a' && nChar <= 'z' )
		{
			nChar -= 'a' - 1;
		}
		else if ( nChar == ' ' || nChar == '2' )
		{
			nChar = 0;
		}
		else if ( nChar >= '[' && nChar <= ']' )
		{
			nChar -= '@';
		}
		else if ( nChar == '6' )
		{
			nChar = 0x1e;
		}
		else if ( nChar == '-' )
		{
			nChar = 0x1f;
		}
		else if ( nChar == '/' )
		{
			nChar = 0x7f;
		}
	}
	else
	{
		bool bUpper = bShift[0] || bShift[1];

		if ( bCapsLock && nChar >= 'a' && nChar <= 'z' )
		{
			bUpper = !bUpper;
		}
		if ( bUpper )
		{
			nChar = g_anShift[nKey];
		}
	}
	if ( bAlt[0] || bAlt[1] )
	{
		anBuf[nLen++] = 0x1b;
	}
	anBuf[nLen++] = nChar;
	  // What does not fit into the input queue of the terminal is lost
	tty_input( g_psTty, anBuf, nLen, O_NONBLOCK );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The thread that takes the keys from the queue, and repeats the last
 *	key that went down for as long as it stays down.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int con_key_thread( void *pData )
{
	uint8 nHeldKey = 0;
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	while ( g_bRunKbdThread )
	{
		int nError = lock_semaphore( g_hKeyQueue, 0, nTimeOut );
		uint32 nFlg;
		uint8 nCode;
		uint8 nKey;

		if ( nError == -ETIME )
		{
			con_key( nHeldKey );
			nTimeOut = REPEAT_PERIOD;
			continue;
		}
		if ( nError < 0 )
		{
			if ( nError == -EINTR )
			{
				continue;
			}
			break;
		}
		nFlg = spinlock_disable( &g_sKeyQueueLock );
		if ( g_nKeyQueueOut == g_nKeyQueueIn )
		{
			/* woken to end, or with the last key taken from the queue to
			   forget those that are down: the program that has the
			   keyboards gets their releases */
			bool bForget = g_bForgetKeys;

			g_bForgetKeys = false;
			spinunlock_enable( &g_sKeyQueueLock, nFlg );
			if ( bForget )
			{
				bShift[0] = bShift[1] = false;
				bCtrl[0] = bCtrl[1] = false;
				bAlt[0] = bAlt[1] = false;
				nHeldKey = 0;
				nTimeOut = INFINITE_TIMEOUT;
			}
			continue;
		}
		nCode = g_anKeyQueue[g_nKeyQueueOut++ % KEY_QUEUE_SIZE];
		spinunlock_enable( &g_sKeyQueueLock, nFlg );

		nKey = nCode & ~KEY_UP_FLAG;
		if ( con_modifier_key( nKey, ( nCode & KEY_UP_FLAG ) == 0 ) )
		{
			continue;
		}
		if ( nCode & KEY_UP_FLAG )
		{
			if ( nKey == nHeldKey )
			{
				nHeldKey = 0;
				nTimeOut = INFINITE_TIMEOUT;
			}
		}
		else
		{
			con_key( nKey );
			nHeldKey = nKey;
			nTimeOut = REPEAT_DELAY;
		}
	}
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The thread that reads one keyboard into the queue. What does not
 *	fit is lost.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int con_kbd_thread( void *pData )
{
	ConKeyboard_s *psKeyboard = pData;

	while ( __atomic_load_n( &psKeyboard->kb_bRun, __ATOMIC_ACQUIRE ) )
	{
		uint8 anCodes[16];
		int nBytes = -ENOENT;
		int i;

		if ( psKeyboard->kb_nFile < 0 )
		{
			psKeyboard->kb_nFile = open( psKeyboard->kb_pzPath, O_RDONLY );
		}
		if ( psKeyboard->kb_nFile >= 0 )
		{
			nBytes = read( psKeyboard->kb_nFile, anCodes, sizeof( anCodes ) );
		}
		if ( nBytes == -EINTR )
		{
			continue;
		}
		if ( nBytes < 0 )
		{
			/* It is gone. The next open of the terminal has the thread
			   look for it again. */
			if ( psKeyboard->kb_nFile >= 0 )
			{
				printk( "console: reading %s failed (error %d)\n", psKeyboard->kb_pzPath, nBytes );
				close( psKeyboard->kb_nFile );
				psKeyboard->kb_nFile = -1;
			}
			lock_semaphore( psKeyboard->kb_hRetry, 0, INFINITE_TIMEOUT );
			continue;
		}
		for ( i = 0; i < nBytes; ++i )
		{
			uint32 nFlg;
			bool bQueued = false;

			if ( anCodes[i] == 0 )
			{
				continue;
			}
			nFlg = spinlock_disable( &g_sKeyQueueLock );
			if ( g_nKeyQueueIn - g_nKeyQueueOut < KEY_QUEUE_SIZE )
			{
				g_anKeyQueue[g_nKeyQueueIn++ % KEY_QUEUE_SIZE] = anCodes[i];
				bQueued = true;
			}
			spinunlock_enable( &g_sKeyQueueLock, nFlg );
			if ( bQueued )
			{
				unlock_semaphore( g_hKeyQueue );
			}
		}
	}
	if ( psKeyboard->kb_nFile >= 0 )
	{
		close( psKeyboard->kb_nFile );
		psKeyboard->kb_nFile = -1;
	}
	return ( 0 );
}

/* Starts the thread of a keyboard. Without a file, the thread opens the
   keyboard itself. */
static void con_start_keyboard( ConKeyboard_s *psKeyboard )
{
	reset_semaphore( psKeyboard->kb_hRetry, 0 );
	__atomic_store_n( &psKeyboard->kb_bRun, true, __ATOMIC_RELEASE );
	psKeyboard->kb_hThread = spawn_kernel_thread( psKeyboard->kb_pzThread, con_kbd_thread, NORMAL_PRIORITY, 0, psKeyboard );
	if ( psKeyboard->kb_hThread >= 0 )
	{
		wakeup_thread( psKeyboard->kb_hThread, false );
	}
}

/* Ends the thread of a keyboard, which closes the keyboard, and waits for
   it. */
static void con_stop_keyboard( ConKeyboard_s *psKeyboard )
{
	if ( psKeyboard->kb_hThread >= 0 )
	{
		__atomic_store_n( &psKeyboard->kb_bRun, false, __ATOMIC_RELEASE );
		/* If opening failed, the reader may still be entering its retry
		 * wait. Leave a wakeup for that case as well. */
		unlock_semaphore( psKeyboard->kb_hRetry );
		/* A signal ends the thread's wait for a key. It ends this
		   wait too: the thread must be gone before the driver is. */
		sys_kill( psKeyboard->kb_hThread, SIGTERM );
		wait_for_thread( psKeyboard->kb_hThread );
		psKeyboard->kb_hThread = -1;
	}
	if ( psKeyboard->kb_nFile >= 0 )
	{
		/* its thread could not be started */
		close( psKeyboard->kb_nFile );
		psKeyboard->kb_nFile = -1;
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	An open takes the keyboards that are there and not taken yet, and
 *	starts the threads for them: a keyboard's driver need not be there
 *	when this one starts. Without a keyboard the terminal still shows
 *	its output, and the next open tries again.
 * NOTE:
 *	A keyboard is opened here and not by its thread, so that no thread
 *	is started for a keyboard that is not there.
 * SEE ALSO:
 ****************************************************************************/

static status_t con_open( void *pNode, uint32 nFlags, void **pCookie )
{
	int nKeyboards = 0;
	uint32 nFlg;
	int i;

	*pCookie = ( void * )nFlags;

	/* from here on the screen is the terminal's, below what the log left */
	nFlg = spinlock_disable( &g_sLogLock );
	if ( g_bPanic == false )
	{
		g_bShowLog = false;
	}
	spinunlock_enable( &g_sLogLock, nFlg );

	LOCK( g_hOpenMutex );
	if ( g_hKeyThread < 0 )
	{
		g_bRunKbdThread = true;
		g_hKeyThread = spawn_kernel_thread( "console_keys", con_key_thread, NORMAL_PRIORITY, 0, NULL );
		if ( g_hKeyThread >= 0 )
		{
			wakeup_thread( g_hKeyThread, false );
		}
		else
		{
			printk( "console: no thread for the keys (error %d)\n", g_hKeyThread );
		}
	}
	for ( i = 0; g_hKeyThread >= 0 && i < NUM_KEYBOARDS; ++i )
	{
		ConKeyboard_s *psKeyboard = &g_asKeyboards[i];

		if ( g_bScreenTaken )
		{
			/* The program that has the screen has the keyboards too.
			   They are the terminal's when it gives them back. */
			psKeyboard->kb_bGivenUp = true;
			continue;
		}
		if ( psKeyboard->kb_hThread >= 0 )
		{
			if ( psKeyboard->kb_nFile < 0 )
			{
				unlock_semaphore( psKeyboard->kb_hRetry );
			}
		}
		else
		{
			if ( psKeyboard->kb_nFile < 0 )
			{
				psKeyboard->kb_nFile = open( psKeyboard->kb_pzPath, O_RDONLY );
			}
			if ( psKeyboard->kb_nFile >= 0 )
			{
				con_start_keyboard( psKeyboard );
			}
		}
		if ( psKeyboard->kb_hThread >= 0 )
		{
			++nKeyboards;
		}
	}
	if ( nKeyboards == 0 && g_bScreenTaken == false )
	{
		printk( "console: no keyboard\n" );
	}
	UNLOCK( g_hOpenMutex );
	return ( 0 );
}

static status_t con_close( void *pNode, void *pCookie )
{
	return ( 0 );
}

static status_t con_ioctl( void *pNode, void *pCookie, uint32 nCommand, void *pArgs, bool bFromKernel )
{
	int nError = tty_ioctl( g_psTty, nCommand, pArgs, bFromKernel );

	return ( ( nError == -ENOIOCTLCMD ) ? -EINVAL : nError );
}

static int con_read( void *pNode, void *pCookie, off_t nPosition, void *pBuffer, size_t nSize )
{
	return ( tty_read( g_psTty, pBuffer, nSize, ( uint32 )pCookie ) );
}

static int con_write( void *pNode, void *pCookie, off_t nPosition, const void *pBuffer, size_t nSize )
{
	return ( tty_write( g_psTty, pBuffer, nSize, ( uint32 )pCookie ) );
}

static int con_add_select_req( void *pNode, void *pCookie, SelectRequest_s *psRequest )
{
	if ( psRequest->sr_nMode == SELECT_READ )
	{
		tty_add_read_select( g_psTty, psRequest );
	}
	else if ( psRequest->sr_nMode == SELECT_WRITE )
	{
		psRequest->sr_bReady = true;
		unlock_semaphore( psRequest->sr_hSema );
	}
	return ( 0 );
}

static int con_rem_select_req( void *pNode, void *pCookie, SelectRequest_s *psRequest )
{
	if ( psRequest->sr_nMode == SELECT_READ )
	{
		tty_rem_read_select( g_psTty, psRequest );
	}
	return ( 0 );
}

static DeviceOperations_s g_sOperations = {
	con_open,
	con_close,
	con_ioctl,
	con_read,
	con_write,
	NULL,			/* readv */
	NULL,			/* writev */
	con_add_select_req,
	con_rem_select_req
};

/*****************************************************************************
 * /dev/graphics/framebuffer (<syllable/framebuffer.h>): the screen for one
 * program, such as the application server, which draws on it itself.
 ****************************************************************************/

_Static_assert( FB_IOCTL_GET_APPSERVER_DRIVER == IOCTL_GET_APPSERVER_DRIVER, "the ioctl's number in <syllable/framebuffer.h>" );
_Static_assert( FB_IOCTL_GET_MODE == MK_IOCTLR( IOCTL_MOD_KERNEL, 0x110, sizeof( struct fb_mode ) ), "the ioctl's number in <syllable/framebuffer.h>" );
_Static_assert( FB_IOCTL_SET_SIZE == MK_IOCTLW( IOCTL_MOD_KERNEL, 0x112, sizeof( struct fb_size ) ), "the ioctl's number in <syllable/framebuffer.h>" );

/* Takes the screen from the console or gives it back, which sets the boot
   loader's size and draws every cell again. That is a whole screen of
   pixels, so it is drawn with interrupts on: g_hScreenMutex keeps the
   terminal's writers out, and the log draws only a few cells, as it may at
   any time. */
static void con_take_screen( bool bTake )
{
	uint32 nFlg;

	LOCK( g_hScreenMutex );
	nFlg = spinlock_disable( &g_sLogLock );
	g_bScreenTaken = bTake;
	if ( bTake == false )
	{
		fb_set_size( g_sFb.bf_nWidth, g_sFb.bf_nHeight, g_sFb.bf_nPitch );
	}
	spinunlock_enable( &g_sLogLock, nFlg );
	if ( bTake == false )
	{
		con_draw_all();
	}
	UNLOCK( g_hScreenMutex );
}

/* Ends the keyboards' threads, so that the program that takes the screen
   can open the keyboards. The keys that they have read still go to the
   terminal. */
static void con_give_up_keyboards( void )
{
	uint32 nFlg;
	int i;

	for ( i = 0; i < NUM_KEYBOARDS; ++i )
	{
		ConKeyboard_s *psKeyboard = &g_asKeyboards[i];

		if ( psKeyboard->kb_hThread >= 0 )
		{
			con_stop_keyboard( psKeyboard );
			psKeyboard->kb_bGivenUp = true;
		}
	}
	nFlg = spinlock_disable( &g_sKeyQueueLock );
	g_bForgetKeys = true;
	spinunlock_enable( &g_sKeyQueueLock, nFlg );
	unlock_semaphore( g_hKeyQueue );
}

/* The program's end may close the device when it has no root directory any
   more, so the keyboards are opened by their threads, which have the
   kernel's. */
static void con_take_back_keyboards( void )
{
	int i;

	for ( i = 0; i < NUM_KEYBOARDS; ++i )
	{
		if ( g_asKeyboards[i].kb_bGivenUp )
		{
			g_asKeyboards[i].kb_bGivenUp = false;
			con_start_keyboard( &g_asKeyboards[i] );
		}
	}
}

/* Which sizes the screen can have: only the boot loader's, or with QEMU's
   standard card the usual ones for which it has the memory. Looked for when
   a program takes the screen: the PCI bus's driver may start after this
   one. */
static void fb_find_sizes( void )
{
	static const struct fb_size asSizes[] = {
		{640, 480}, {800, 600}, {1024, 768}, {1152, 864}, {1280, 720}, {1280, 800}, {1280, 1024}, {1360, 768},
		{1440, 900}, {1600, 900}, {1600, 1200}, {1680, 1050}, {1920, 1080}, {1920, 1200}, {2560, 1440}, {2560, 1600}
	};
	PCI_bus_s *psPci = get_busmanager( PCI_BUS_NAME, PCI_BUS_VERSION );
	PCI_Info_s sInfo;
	uint32 nMemory = 0;
	int i;

	g_sFbSizes.fs_nCount = 1;
	g_sFbSizes.fs_asSizes[0].fs_nWidth = g_sFb.bf_nWidth;
	g_sFbSizes.fs_asSizes[0].fs_nHeight = g_sFb.bf_nHeight;
	for ( i = 0; psPci != NULL && psPci->get_pci_info( &sInfo, i ) == 0; ++i )
	{
		if ( sInfo.nVendorID == DISPI_PCI_VENDOR && sInfo.nDeviceID == DISPI_PCI_DEVICE
			&& ( sInfo.u.h0.nBase0 & PCI_ADDRESS_MEMORY_32_MASK ) == g_sFb.bf_nAddress && ( dispi_read( DISPI_ID ) & 0xfff0 ) == 0xb0c0 )
		{
			nMemory = dispi_read( DISPI_MEMORY ) * 64 * 1024;
			extend_boot_framebuffer( g_sFb.bf_nAddress, nMemory );
		}
	}
	for ( i = 0; i < sizeof( asSizes ) / sizeof( asSizes[0] ); ++i )
	{
		if ( asSizes[i].fs_nWidth * asSizes[i].fs_nHeight * 4 <= nMemory
			&& ( asSizes[i].fs_nWidth != g_sFb.bf_nWidth || asSizes[i].fs_nHeight != g_sFb.bf_nHeight ) )
		{
			g_sFbSizes.fs_asSizes[g_sFbSizes.fs_nCount++] = asSizes[i];
		}
	}
}

static status_t fb_open( void *pNode, uint32 nFlags, void **pCookie )
{
	status_t nError = 0;

	LOCK( g_hOpenMutex );
	if ( g_bScreenTaken )
	{
		nError = -EBUSY;
	}
	else
	{
		con_give_up_keyboards();
		con_take_screen( true );
		fb_find_sizes();
	}
	UNLOCK( g_hOpenMutex );
	return ( nError );
}

static status_t fb_close( void *pNode, void *pCookie )
{
	LOCK( g_hOpenMutex );
	con_take_screen( false );
	con_take_back_keyboards();
	UNLOCK( g_hOpenMutex );
	return ( 0 );
}

static status_t fb_choose_size( const struct fb_size *psSize )
{
	uint32 nFlg;
	uint32 i;

	for ( i = 0; i < g_sFbSizes.fs_nCount; ++i )
	{
		if ( g_sFbSizes.fs_asSizes[i].fs_nWidth == psSize->fs_nWidth && g_sFbSizes.fs_asSizes[i].fs_nHeight == psSize->fs_nHeight )
		{
			break;
		}
	}
	if ( i == g_sFbSizes.fs_nCount )
	{
		return ( -EINVAL );
	}
	nFlg = spinlock_disable( &g_sLogLock );
	if ( g_bPanic == false )
	{
		fb_set_size( psSize->fs_nWidth, psSize->fs_nHeight, ( i == 0 ) ? g_sFb.bf_nPitch : psSize->fs_nWidth * 4 );
	}
	spinunlock_enable( &g_sLogLock, nFlg );
	return ( 0 );
}

static status_t fb_ioctl( void *pNode, void *pCookie, uint32 nCommand, void *pArgs, bool bFromKernel )
{
	static const char zDriver[] = "framebuffer";
	struct fb_size sSize;

	if ( bFromKernel )
	{
		return ( -EINVAL );
	}
	switch ( nCommand )
	{
	case FB_IOCTL_GET_MODE:
		return ( ( memcpy_to_user( pArgs, &g_sFbMode, sizeof( g_sFbMode ) ) < 0 ) ? -EFAULT : 0 );
	case FB_IOCTL_GET_SIZES:
		return ( ( memcpy_to_user( pArgs, &g_sFbSizes, sizeof( g_sFbSizes ) ) < 0 ) ? -EFAULT : 0 );
	case FB_IOCTL_SET_SIZE:
		if ( memcpy_from_user( &sSize, pArgs, sizeof( sSize ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( fb_choose_size( &sSize ) );
	case FB_IOCTL_GET_APPSERVER_DRIVER:
		return ( ( memcpy_to_user( pArgs, zDriver, sizeof( zDriver ) ) < 0 ) ? -EFAULT : 0 );
	default:
		return ( -EINVAL );
	}
}

static DeviceOperations_s g_sFbOperations = {
	fb_open,
	fb_close,
	fb_ioctl,
	NULL,			/* read */
	NULL,			/* write */
};

static void con_set_keys( int nFirst, const char *pzPlain, const char *pzShift )
{
	int i;

	for ( i = 0; pzPlain[i] != '\0'; ++i )
	{
		g_anPlain[nFirst + i] = pzPlain[i];
		g_anShift[nFirst + i] = pzShift[i];
	}
}

/* A colour of nSize bits from bit nPos of a pixel */
static uint32 con_colour_part( int nValue, int nPos, int nSize )
{
	return ( ( nSize >= 8 ) ? nValue << ( nSize - 8 ) : nValue >> ( 8 - nSize ) ) << nPos;
}

static void con_free( void )
{
	int i;

	set_debug_screen( NULL );
	if ( g_psTty != NULL )
	{
		tty_delete( g_psTty );
		g_psTty = NULL;
	}
	if ( g_hFbArea >= 0 )
	{
		delete_area( g_hFbArea );
		g_hFbArea = -1;
	}
	if ( g_pasCells != NULL )
	{
		kfree( g_pasCells );
		g_pasCells = NULL;
	}
	if ( g_hScreenMutex >= 0 )
	{
		delete_semaphore( g_hScreenMutex );
		g_hScreenMutex = -1;
	}
	if ( g_hOpenMutex >= 0 )
	{
		delete_semaphore( g_hOpenMutex );
		g_hOpenMutex = -1;
	}
	if ( g_hStartQueue >= 0 )
	{
		delete_semaphore( g_hStartQueue );
		g_hStartQueue = -1;
	}
	if ( g_hKeyQueue >= 0 )
	{
		delete_semaphore( g_hKeyQueue );
		g_hKeyQueue = -1;
	}
	for ( i = 0; i < NUM_KEYBOARDS; ++i )
	{
		if ( g_asKeyboards[i].kb_hRetry >= 0 )
		{
			delete_semaphore( g_asKeyboards[i].kb_hRetry );
			g_asKeyboards[i].kb_hRetry = -1;
		}
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_init( int nDeviceID )
{
	/* black, red, green, yellow, blue, magenta, cyan, white; then the
	   light ones */
	static const uint32 anColours[16] = {
		0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xaaaaaa,
		0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff
	};
	const ConCell_s sBlank = {' ', TC_WHITE, TC_BLACK, 0 };
	struct winsize sWinSize;
	teken_pos_t sSize;
	size_t nFbSize;
	int nHandle;
	int nError;
	int i;

	nError = get_boot_framebuffer( &g_sFb );
	if ( nError < 0 )
	{
		return ( nError );
	}
	g_nCols = g_sFb.bf_nWidth / FONT_WIDTH;
	g_nRows = g_sFb.bf_nHeight / FONT_HEIGHT;
	if ( g_sFb.bf_nBpp != 32 || g_nCols < 1 || g_nRows < 1 )
	{
		printk( "console: cannot use a screen of %dx%d with %d bits a pixel\n", ( int )g_sFb.bf_nWidth, ( int )g_sFb.bf_nHeight, g_sFb.bf_nBpp );
		return ( -ENODEV );
	}
	g_sFbMode.fm_nAddress = g_sFb.bf_nAddress;
	g_sFbMode.fm_nPitch = g_sFb.bf_nPitch;
	g_sFbMode.fm_nWidth = g_sFb.bf_nWidth;
	g_sFbMode.fm_nHeight = g_sFb.bf_nHeight;
	g_sFbMode.fm_nBpp = g_sFb.bf_nBpp;
	g_sFbMode.fm_nRedPos = g_sFb.bf_nRedPos;
	g_sFbMode.fm_nRedSize = g_sFb.bf_nRedSize;
	g_sFbMode.fm_nGreenPos = g_sFb.bf_nGreenPos;
	g_sFbMode.fm_nGreenSize = g_sFb.bf_nGreenSize;
	g_sFbMode.fm_nBluePos = g_sFb.bf_nBluePos;
	g_sFbMode.fm_nBlueSize = g_sFb.bf_nBlueSize;
	for ( i = 0; i < 16; ++i )
	{
		g_anPalette[i] = con_colour_part( ( anColours[i] >> 16 ) & 0xff, g_sFb.bf_nRedPos, g_sFb.bf_nRedSize )
			| con_colour_part( ( anColours[i] >> 8 ) & 0xff, g_sFb.bf_nGreenPos, g_sFb.bf_nGreenSize )
			| con_colour_part( anColours[i] & 0xff, g_sFb.bf_nBluePos, g_sFb.bf_nBlueSize );
	}
	con_set_keys( 0x11, "`1234567890-=", "~!@#$%^&*()_+" );
	con_set_keys( 0x27, "qwertyuiop[]\\", "QWERTYUIOP{}|" );
	con_set_keys( 0x3c, "asdfghjkl;'\r", "ASDFGHJKL:\"\r" );
	con_set_keys( 0x4c, "zxcvbnm,./", "ZXCVBNM<>?" );
	con_set_keys( 0x01, "\x1b", "\x1b" );
	con_set_keys( 0x1e, "\x7f", "\x7f" );	/* backspace: the erase character that init sets */
	con_set_keys( KEY_TAB, "\t", "\t" );
	con_set_keys( 0x5e, " ", " " );
	/* The keypad, as with Num Lock on */
	con_set_keys( 0x23, "/*-", "/*-" );
	con_set_keys( 0x37, "789+", "789+" );
	con_set_keys( 0x48, "456", "456" );
	con_set_keys( 0x58, "123\r", "123\r" );
	con_set_keys( 0x64, "0.", "0." );

	nError = -ENOMEM;
	g_pasCells = kmalloc( g_nCols * g_nRows * sizeof( ConCell_s ), MEMF_KERNEL );
	if ( g_pasCells == NULL )
	{
		goto error;
	}
	uint32 nOffset = g_sFb.bf_nAddress & ~PAGE_MASK;
	uint64 nBytes = ( uint64 )g_sFb.bf_nPitch * g_sFb.bf_nHeight;
	if ( g_sFb.bf_nPitch < ( uint64 )g_sFb.bf_nWidth * 4 ||
	     nBytes > ( 1ULL << 32 ) - g_sFb.bf_nAddress || nBytes + nOffset > PAGE_MASK )
	{
		nError = -EINVAL;
		goto error;
	}
	nFbSize = ( nOffset + nBytes + PAGE_SIZE - 1 ) & PAGE_MASK;
	g_hFbArea = create_area( "console_fb", ( void ** )&g_pFb, nFbSize, nFbSize, AREA_ANY_ADDRESS | AREA_KERNEL | AREA_WRCOMB, AREA_NO_LOCK );
	if ( g_hFbArea < 0 )
	{
		nError = g_hFbArea;
		goto error;
	}
	nError = remap_area( g_hFbArea, ( void * )( g_sFb.bf_nAddress & PAGE_MASK ) );
	if ( nError < 0 )
	{
		goto error;
	}
	g_pFb += nOffset;
	g_hScreenMutex = create_semaphore( "console_screen", 1, 0 );
	g_hOpenMutex = create_semaphore( "console_open", 1, 0 );
	g_hStartQueue = create_semaphore( "console_start_queue", 0, 0 );
	g_hKeyQueue = create_semaphore( "console_key_queue", 0, 0 );
	if ( g_hScreenMutex < 0 || g_hOpenMutex < 0 || g_hStartQueue < 0 || g_hKeyQueue < 0 )
	{
		nError = -ENOMEM;
		goto error;
	}
	for ( i = 0; i < NUM_KEYBOARDS; ++i )
	{
		g_asKeyboards[i].kb_hRetry = create_semaphore( "console_kbd_retry", 0, 0 );
		if ( g_asKeyboards[i].kb_hRetry < 0 )
		{
			nError = g_asKeyboards[i].kb_hRetry;
			goto error;
		}
	}
	g_psTty = tty_create( &g_sTtyOperations, NULL );
	if ( g_psTty == NULL )
	{
		nError = -ENOMEM;
		goto error;
	}
	for ( i = 0; i < g_nCols * g_nRows; ++i )
	{
		g_pasCells[i] = sBlank;
	}
	memset( g_pFb, 0, g_sFb.bf_nPitch * g_sFb.bf_nHeight );

	sSize.tp_col = g_nCols;
	sSize.tp_row = g_nRows;
	teken_init( &g_sTeken, &g_sTekenFuncs, NULL );
	teken_set_winsize( &g_sTeken, &sSize );
	con_draw_cell( 0, 0 );

	memset( &sWinSize, 0, sizeof( sWinSize ) );
	sWinSize.ws_col = g_nCols;
	sWinSize.ws_row = g_nRows;
	sWinSize.ws_xpixel = g_sFb.bf_nWidth;
	sWinSize.ws_ypixel = g_sFb.bf_nHeight;
	tty_ioctl( g_psTty, TIOCSWINSZ, &sWinSize, true );

	nHandle = register_device( "", "system" );
	claim_device( nDeviceID, nHandle, "Console", DEVICE_PORT );
	g_nDevNode = create_device_node( nDeviceID, nHandle, "tty1", &g_sOperations, NULL );
	if ( g_nDevNode < 0 )
	{
		nError = g_nDevNode;
		printk( "console: failed to create the device node tty1\n" );
		release_device( nHandle );
		goto error;
	}
	set_device_node_tty( g_nDevNode, g_psTty );
	g_nFbNode = create_device_node( nDeviceID, nHandle, "graphics/framebuffer", &g_sFbOperations, NULL );
	if ( g_nFbNode < 0 )
	{
		printk( "console: failed to create the device node graphics/framebuffer\n" );
	}
	set_debug_screen( con_log );
	printk( "console: %d columns by %d lines on a screen of %dx%d\n", g_nCols, g_nRows, ( int )g_sFb.bf_nWidth, ( int )g_sFb.bf_nHeight );
	return ( 0 );
error:
	con_free();
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_uninit( int nDeviceID )
{
	int i;

	g_bRunKbdThread = false;
	for ( i = 0; i < NUM_KEYBOARDS; ++i )
	{
		con_stop_keyboard( &g_asKeyboards[i] );
	}
	if ( g_hKeyThread >= 0 )
	{
		unlock_semaphore( g_hKeyQueue );
		wait_for_thread( g_hKeyThread );
		g_hKeyThread = -1;
	}
	con_free();
	return ( 0 );
}
