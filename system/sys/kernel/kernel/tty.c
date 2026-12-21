/*
 *  The AtheOS kernel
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

/*
 * Terminals (kernel/tty.h). This code was part of the pseudo terminal file
 * system, vfs/pty.c, and is now shared with terminal devices.
 */

#include <kernel/types.h>
#include <kernel/filesystem.h>
#include <kernel/semaphore.h>
#include <kernel/schedule.h>
#include <kernel/irq.h>
#include <kernel/smp.h>
#include <kernel/ctype.h>
#include <kernel/fcntl.h>
#include <kernel/signal.h>
#include <kernel/termios.h>
#include <kernel/pgroups.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <kernel/tty.h>
#include <posix/errno.h>
#include <posix/ioctls.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/smp.h>
#include <vfs/vfs.h>

static const size_t TTY_BUFFER_SIZE = 1024;
#define NUM_SAVED_TABS	16	// saved cursor position before pressing TAB
static const size_t TAB_SIZE = 8;

#define INlToCr		( psTermios->c_iflag & INLCR )
#define IIgnoreCr	( psTermios->c_iflag & IGNCR )
#define ICrToNl		( psTermios->c_iflag & ICRNL )
#define IUcToLc		( psTermios->c_iflag & IUCLC )
#define Echo		( psTermios->c_lflag & ECHO )
#define EchoCtl		( psTermios->c_lflag & ECHOCTL )
#define EchoNl		( psTermios->c_lflag & ECHONL )
#define ICanon		( psTermios->c_lflag & ICANON )
#define ISignals	( psTermios->c_lflag & ISIG )
#define IXonXoff	( psTermios->c_iflag & IXON )

struct Tty
{
	Tty_s *t_psNext;		// all terminals, under g_hCTTYMutex
	const TtyOperations_s *t_psOps;
	void *t_pData;
	kdev_t t_nDevNum;		// the file that programs open
	ino_t t_nInode;

	struct termios t_sTermios;
	struct winsize t_sWinSize;
	int t_nSessionID;
	pid_t t_hPGroupID;		// foreground process group

	sem_id t_hMutex;		// the input queue and the modes
	sem_id t_hInputMutex;		// one tty_input() at a time
	sem_id t_hOutputMutex;		// one tty_write() at a time
	sem_id t_hReadQueue;		// readers waiting for input
	sem_id t_hSpaceQueue;		// tty_input() waiting for space

	SelectRequest_s *t_psFirstReadSelReq;
	SelectRequest_s *t_psFirstSpaceSelReq;

	char *t_pzBuffer;		// the input queue
	uint t_nReadPos;
	uint t_nWritePos;
	int t_nSize;
	int t_nNewLineCount;

	bool t_bLiteralNext;		// lnext key (^V) pressed; next char is literal
	bool t_bStopped;		// stop key (^S) pressed
	bool t_bHangup;

	int t_nCsrPos;			// column of the cursor
	uint8_t t_nCsrPosBeforeTab[NUM_SAVED_TABS];
};

static sem_id g_hCTTYMutex = -1;
static Tty_s *g_psFirstTty = NULL;

/* How tty_queue_char() echoes the character once it has been taken and
 * before the reader is woken. */
enum { TTY_ECHO_NONE = 0, TTY_ECHO_CHAR, TTY_ECHO_NL };

static int tty_output( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags, bool bEchoMode );
static void tty_echo_one_char( Tty_s *psTty, char nChar );

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void tty_notify_select( SelectRequest_s *psReq )
{
	for ( ; NULL != psReq; psReq = psReq->sr_psNext )
	{
		psReq->sr_bReady = true;
		unlock_semaphore( psReq->sr_hSema );
	}
}

static void tty_rem_select( Tty_s *psTty, SelectRequest_s **ppsTmp, SelectRequest_s *psReq )
{
	LOCK( psTty->t_hMutex );
	for ( ; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->sr_psNext ) )
	{
		if ( *ppsTmp == psReq )
		{
			*ppsTmp = psReq->sr_psNext;
			break;
		}
	}
	UNLOCK( psTty->t_hMutex );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

Tty_s *tty_create( const TtyOperations_s *psOps, void *pData )
{
	Tty_s *psTty;

	psTty = kmalloc( sizeof( Tty_s ), MEMF_KERNEL | MEMF_CLEAR );
	if ( psTty == NULL )
	{
		return ( NULL );
	}
	psTty->t_pzBuffer = kmalloc( TTY_BUFFER_SIZE, MEMF_KERNEL | MEMF_LOCKED );
	if ( psTty->t_pzBuffer == NULL )
	{
		goto error1;
	}
	psTty->t_hMutex = create_semaphore( "tty_mutex", 1, SEM_RECURSIVE );
	if ( psTty->t_hMutex < 0 )
	{
		goto error2;
	}
	psTty->t_hInputMutex = create_semaphore( "tty_input_mutex", 1, SEM_RECURSIVE );
	if ( psTty->t_hInputMutex < 0 )
	{
		goto error3;
	}
	psTty->t_hOutputMutex = create_semaphore( "tty_output_mutex", 1, SEM_RECURSIVE );
	if ( psTty->t_hOutputMutex < 0 )
	{
		goto error4;
	}
	psTty->t_hReadQueue = create_semaphore( "tty_read_queue", 0, 0 );
	if ( psTty->t_hReadQueue < 0 )
	{
		goto error5;
	}
	psTty->t_hSpaceQueue = create_semaphore( "tty_space_queue", 0, 0 );
	if ( psTty->t_hSpaceQueue < 0 )
	{
		goto error6;
	}
	psTty->t_psOps = psOps;
	psTty->t_pData = pData;

	psTty->t_sTermios.c_iflag = BRKINT | IGNPAR | ISTRIP | ICRNL | IXON;
	psTty->t_sTermios.c_oflag = OPOST | ONLCR;
	psTty->t_sTermios.c_cflag = CREAD | HUPCL | CLOCAL;
	psTty->t_sTermios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN | ECHOCTL | ECHOKE;
	psTty->t_sTermios.c_cc[VINTR] = '\x03';	// ^C
	psTty->t_sTermios.c_cc[VQUIT] = '\x1c';	// ^\.
	psTty->t_sTermios.c_cc[VERASE] = '\x08';	// ^H
	psTty->t_sTermios.c_cc[VKILL] = '\x15';	// ^U
	psTty->t_sTermios.c_cc[VEOF] = '\x04';	// ^D
	psTty->t_sTermios.c_cc[VSTART] = '\x11';	// ^Q
	psTty->t_sTermios.c_cc[VSTOP] = '\x13';	// ^S
	psTty->t_sTermios.c_cc[VSUSP] = '\x1a';	// ^Z
	psTty->t_sTermios.c_cc[VREPRINT] = '\x12';	// ^R
	psTty->t_sTermios.c_cc[VWERASE] = '\x17';	// ^W
	psTty->t_sTermios.c_cc[VLNEXT] = '\x16';	// ^V

	psTty->t_sWinSize.ws_row = 25;
	psTty->t_sWinSize.ws_col = 80;
	psTty->t_sWinSize.ws_xpixel = 80 * 8;
	psTty->t_sWinSize.ws_ypixel = 25 * 8;

	psTty->t_hPGroupID = -1;
	psTty->t_nSessionID = -1;

	LOCK( g_hCTTYMutex );
	psTty->t_psNext = g_psFirstTty;
	g_psFirstTty = psTty;
	UNLOCK( g_hCTTYMutex );
	return ( psTty );
      error6:
	delete_semaphore( psTty->t_hReadQueue );
      error5:
	delete_semaphore( psTty->t_hOutputMutex );
      error4:
	delete_semaphore( psTty->t_hInputMutex );
      error3:
	delete_semaphore( psTty->t_hMutex );
      error2:
	kfree( psTty->t_pzBuffer );
      error1:
	kfree( psTty );
	return ( NULL );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void tty_delete( Tty_s *psTty )
{
	Tty_s **ppsTmp;

	LOCK( g_hCTTYMutex );
	for ( ppsTmp = &g_psFirstTty; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->t_psNext ) )
	{
		if ( *ppsTmp == psTty )
		{
			*ppsTmp = psTty->t_psNext;
			break;
		}
	}
	UNLOCK( g_hCTTYMutex );

	delete_semaphore( psTty->t_hMutex );
	delete_semaphore( psTty->t_hInputMutex );
	delete_semaphore( psTty->t_hOutputMutex );
	delete_semaphore( psTty->t_hReadQueue );
	delete_semaphore( psTty->t_hSpaceQueue );
	kfree( psTty->t_pzBuffer );
	kfree( psTty );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Makes psTty the controlling terminal of the session of the calling
 *	process, if the process leads a session that has none, and the
 *	terminal has no session. Called with g_hCTTYMutex held.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int tty_set_ctty( Tty_s *psTty )
{
	Process_s *psProc = CURRENT_PROC;

	if ( psTty->t_nSessionID != -1 || psProc->pr_bIsGroupLeader == false || psProc->pr_psIoContext->ic_psCtrlTTY != NULL )
	{
		return ( -EPERM );
	}
	psProc->pr_psIoContext->ic_psCtrlTTY = get_inode( psTty->t_nDevNum, psTty->t_nInode, false );
	psProc->pr_nOldTTYPgrp = 0;
	psTty->t_nSessionID = psProc->pr_nSession;
	psTty->t_hPGroupID = psProc->pr_hPGroupID;
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	A program opened the file of the terminal. Without O_NOCTTY the
 *	terminal becomes the controlling terminal of the session, where
 *	tty_set_ctty() allows it.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void tty_open( Tty_s *psTty, kdev_t nDevNum, ino_t nInode, int nMode )
{
	LOCK( psTty->t_hMutex );
	LOCK( g_hCTTYMutex );
	psTty->t_nDevNum = nDevNum;
	psTty->t_nInode = nInode;
	if ( ( nMode & O_NOCTTY ) == 0 )
	{
		tty_set_ctty( psTty );
	}
	UNLOCK( g_hCTTYMutex );
	UNLOCK( psTty->t_hMutex );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The device is gone: reads end, and the leader of the session, which
 *	is the shell, gets the signals that Linux sends it.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void tty_hangup( Tty_s *psTty )
{
	int nSession;

	LOCK( psTty->t_hMutex );
	psTty->t_bHangup = true;
	wakeup_sem( psTty->t_hReadQueue, true );
	wakeup_sem( psTty->t_hSpaceQueue, true );
	tty_notify_select( psTty->t_psFirstReadSelReq );
	tty_notify_select( psTty->t_psFirstSpaceSelReq );
	UNLOCK( psTty->t_hMutex );

	LOCK( g_hCTTYMutex );
	nSession = psTty->t_nSessionID;
	UNLOCK( g_hCTTYMutex );
	if ( nSession > 0 )
	{
		sys_kill( nSession, SIGHUP );
		sys_kill( nSession, SIGCONT );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Throws away the input that no program has read yet. Called with
 *	t_hMutex held.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void tty_flush_input( Tty_s *psTty )
{
	psTty->t_nReadPos = 0;
	psTty->t_nWritePos = 0;
	psTty->t_nSize = 0;
	psTty->t_nNewLineCount = 0;
	wakeup_sem( psTty->t_hSpaceQueue, false );
	tty_notify_select( psTty->t_psFirstSpaceSelReq );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int tty_can_read( Tty_s *psTty )
{
	if ( psTty->t_bHangup )
	{
		return ( -EIO );
	}
	if ( 0 == psTty->t_nSize || ( ( psTty->t_sTermios.c_lflag & ICANON ) && 0 == psTty->t_nNewLineCount ) )
	{
		return ( 0 );
	}
	else
	{
		return ( 1 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int tty_read( Tty_s *psTty, char *pzBuf, size_t nLen, int nFlags )
{
	bool bNeedNewLine = false;
	int i;
	int nError;

	if ( 0 == nLen )
	{
		return ( 0 );
	}

	LOCK( psTty->t_hMutex );

	if ( psTty->t_sTermios.c_lflag & ICANON )
	{
		bNeedNewLine = true;
	}
	while ( 0 == psTty->t_nSize || ( bNeedNewLine && 0 == psTty->t_nNewLineCount ) )
	{
		if ( psTty->t_bHangup )
		{
			nError = -EIO;
			goto error;
		}
		if ( nFlags & O_NONBLOCK )
		{
			nError = -EWOULDBLOCK;
			goto error;
		}
		nError = unlock_and_suspend( psTty->t_hReadQueue, psTty->t_hMutex );
		LOCK( psTty->t_hMutex );
		bNeedNewLine = ( psTty->t_sTermios.c_lflag & ICANON ) != 0;
		if ( nError < 0 )
		{
			goto error;
		}
	}
	nError = min( nLen, psTty->t_nSize );
	for ( i = 0; i < nError; ++i )
	{
		struct termios *psTermios = &psTty->t_sTermios;

		if ( bNeedNewLine && psTty->t_pzBuffer[psTty->t_nReadPos] ==
		     psTermios->c_cc[ VEOF ] )
		{
			psTty->t_nNewLineCount--;
			psTty->t_nSize--;
			psTty->t_nReadPos = ( psTty->t_nReadPos + 1 ) & ( TTY_BUFFER_SIZE - 1 );
			nError = i;
			break;
		}
		pzBuf[i] = psTty->t_pzBuffer[psTty->t_nReadPos];
		psTty->t_nReadPos = ( psTty->t_nReadPos + 1 ) & ( TTY_BUFFER_SIZE - 1 );
		if ( pzBuf[i] == '\n' )
		{
			psTty->t_nNewLineCount--;
			if ( bNeedNewLine )
			{
				// a read gets one line
				nError = i + 1;
				break;
			}
		}
	}
	psTty->t_nSize -= nError;

	wakeup_sem( psTty->t_hSpaceQueue, false );
	tty_notify_select( psTty->t_psFirstSpaceSelReq );
      error:
	UNLOCK( psTty->t_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Puts one character into the input queue. Returns 1, or 0 if it is
 *	thrown away: a line can be read when its end is there, so one that
 *	fills the queue before that loses what follows. Its end still has a
 *	place, and the keys that erase or send signals work.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int tty_queue_char( Tty_s *psTty, char nChar, int nFlags, int nEchoMode, char nEchoChar )
{
	struct termios *psTermios = &psTty->t_sTermios;
	int nError;

	LOCK( psTty->t_hMutex );
	if ( ICanon && psTty->t_nNewLineCount == 0 && psTty->t_nSize >= TTY_BUFFER_SIZE - 1 && nChar != '\n' && nChar != psTermios->c_cc[ VEOF ] )
	{
		nError = 0;
		goto error;
	}
	while ( psTty->t_nSize == TTY_BUFFER_SIZE )
	{
		if ( nFlags & O_NONBLOCK )
		{
			nError = -EWOULDBLOCK;
			goto error;
		}
		nError = unlock_and_suspend( psTty->t_hSpaceQueue, psTty->t_hMutex );
		LOCK( psTty->t_hMutex );
		if ( nError < 0 )
		{
			goto error;
		}
	}
	psTty->t_nSize++;

	// EOF acts like newline for purposes of waking up
	if ( nChar == '\n' || ( ICanon && nChar == psTermios->c_cc[ VEOF ] ) )
	{
		psTty->t_nNewLineCount++;
	}
	psTty->t_pzBuffer[psTty->t_nWritePos++] = nChar;
	psTty->t_nWritePos &= ( TTY_BUFFER_SIZE - 1 );

	/* Echo while t_hMutex is held and before the reader is woken, so the
	 * echo reaches the device ahead of the reader, which needs t_hMutex to
	 * take the line: otherwise the echo of a typed line could land after,
	 * or in the middle of, what the program wrote in answer. t_hOutputMutex
	 * is left out on purpose: a writer blocked for the start key or for
	 * space in the queue holds it, and Ctrl+Q and Ctrl+C must still echo. */
	if ( nEchoMode == TTY_ECHO_CHAR )
	{
		tty_echo_one_char( psTty, nEchoChar );
	}
	else if ( nEchoMode == TTY_ECHO_NL && ( Echo || EchoNl ) )
	{
		tty_output( psTty, "\n", 1, O_NONBLOCK, true );
	}

	/* The modes as they are now: looked at before the lock was held, they
	 * could have changed, and a reader that waits for any character was not
	 * woken for this one. */
	if ( !ICanon || psTty->t_nNewLineCount > 0 )
	{
		wakeup_sem( psTty->t_hReadQueue, false );
		tty_notify_select( psTty->t_psFirstReadSelReq );
	}
	nError = 1;
      error:
	UNLOCK( psTty->t_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Sends output to the device, converted as the output modes say.
 *	bEchoMode is true for the echo of input.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int tty_output( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags, bool bEchoMode )
{
	struct termios *psTermios = &psTty->t_sTermios;
	bool bNlToCrNl = false;
	bool bCrToNl = false;
	bool bNoCr = false;		/* Dont output CR       */
	int nBytesWritten = 0;
	int nError;
	int i;

	if ( psTermios->c_oflag & OPOST )
	{
		if ( psTermios->c_oflag & ONLCR )
		{
			bNlToCrNl = true;
		}
		if ( psTermios->c_oflag & OCRNL )
		{
			bCrToNl = true;
		}
		if ( psTermios->c_oflag & ONLRET )
		{
			bNoCr = true;
		}
	}
	for ( i = 0; i < nLen; ++i )
	{
		switch ( pzBuf[i] )
		{
		case '\n':
			if ( bNlToCrNl )
			{
				nError = psTty->t_psOps->to_write( psTty->t_pData, "\r\n", 2, nFlags );
				if ( nError > 0 )
				{
					nError = 1;
				}
			}
			else
			{
				nError = psTty->t_psOps->to_write( psTty->t_pData, "\n", 1, nFlags );
			}
			psTty->t_nCsrPos = 0;
			break;
		case '\r':
			nError = 1;
			if ( bNoCr == false )
			{
				nError = psTty->t_psOps->to_write( psTty->t_pData, ( bCrToNl ) ? "\n" : "\r", 1, nFlags );
				psTty->t_nCsrPos = 0;
			}
			break;
		case 0x08:	/* BACKSPACE */
			if ( bEchoMode && ( psTermios->c_lflag & ICANON ) )
			{
				nError = psTty->t_psOps->to_write( psTty->t_pData, "\x08 \x08", 3, nFlags );
				if ( nError > 0 )
				{
					nError = 1;
				}
			}
			else
			{
				nError = psTty->t_psOps->to_write( psTty->t_pData, &pzBuf[i], 1, nFlags );
			}
			if ( psTty->t_nCsrPos > 0 )
			{
				psTty->t_nCsrPos--;
			}
			break;
		case 0x09:	/* TAB */
			nError = psTty->t_psOps->to_write( psTty->t_pData, &pzBuf[i], 1, nFlags );
			int nSavedIndex = ( psTty->t_nCsrPos / TAB_SIZE );
			if ( nSavedIndex < NUM_SAVED_TABS )
			{
				psTty->t_nCsrPosBeforeTab[ nSavedIndex ] = psTty->t_nCsrPos;
			}
			psTty->t_nCsrPos = ( psTty->t_nCsrPos + TAB_SIZE ) & ~( TAB_SIZE - 1 );
			break;
		default:
			nError = psTty->t_psOps->to_write( psTty->t_pData, &pzBuf[i], 1, nFlags );
			if ( pzBuf[i] >= ' ' && pzBuf[i] != '\x7f' )
			{
				psTty->t_nCsrPos++;
			}
			break;
		}
		kassertw( nError <= 1 );
		if ( nError < 1 )
		{
			if ( nBytesWritten > 0 )
			{
				return ( nBytesWritten );
			}
			else
			{
				return ( nError );
			}
		}
		else
		{
			nBytesWritten++;
		}
	}
	return ( nBytesWritten );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int tty_write( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags )
{
	int nError;

	nError = lock_semaphore( psTty->t_hOutputMutex, 0, INFINITE_TIMEOUT );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = tty_output( psTty, pzBuf, nLen, nFlags, false );
	unlock_semaphore( psTty->t_hOutputMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Takes the last character out of the input queue and off the screen.
 *	Called with t_hMutex held.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void tty_erase_one_char( Tty_s *psTty, char nChar, int nNewPos )
{
	int nNumErased = 0;
	struct termios *psTermios = &psTty->t_sTermios;

	psTty->t_nSize--;
	psTty->t_nWritePos = nNewPos;

	if ( nChar == '\t' )
	{
		int nSavedIndex = ( psTty->t_nCsrPos / TAB_SIZE ) - 1;
		if ( nSavedIndex >= 0 && nSavedIndex < NUM_SAVED_TABS )
		{
			nNumErased = psTty->t_nCsrPos -
				psTty->t_nCsrPosBeforeTab[ nSavedIndex ];
			kassertw( nNumErased > 0 );
			kassertw( nNumErased <= TAB_SIZE );
			if ( nNumErased < 0 || nNumErased > TAB_SIZE )
				nNumErased = 0;
		}
	}
	else if ( nChar < ' ' || nChar == '\x7f' )
	{
		if ( EchoCtl )
			nNumErased = 2;
	}
	else
	{
		nNumErased = 1;
	}
	if ( Echo && nNumErased )
	{
		for ( ; nNumErased; --nNumErased )
			tty_output( psTty, "\x08", 1, O_NONBLOCK, true );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void tty_echo_one_char( Tty_s *psTty, char nChar )
{
	struct termios *psTermios = &psTty->t_sTermios;

	if ( Echo )
	{
		if ( nChar == '\r' && ICrToNl )
		{
			nChar = '\n';
		}
		if ( EchoCtl && ( nChar < ' ' || nChar == '\x7f' ) && nChar != '\n' && nChar != '\t' )
		{
			char buf[2];
			buf[0] = '^';
			buf[1] = ( nChar == '\x7f' ) ? '?' : ( nChar + '@' );
			tty_output( psTty, buf, 2, O_NONBLOCK, true );
		}
		else
		{
			tty_output( psTty, &nChar, 1, O_NONBLOCK, true );
		}
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Sends the signal of a key to the foreground group. What was typed
 *	before it is for nobody then.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void tty_signal_key( Tty_s *psTty, int nSignal )
{
	if ( ( psTty->t_sTermios.c_lflag & NOFLSH ) == 0 )
	{
		LOCK( psTty->t_hMutex );
		tty_flush_input( psTty );
		UNLOCK( psTty->t_hMutex );
	}
	if ( psTty->t_hPGroupID != -1 )
	{
		sys_kill( -psTty->t_hPGroupID, nSignal );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Takes what was typed on the device: edits the line, echoes, sends
 *	the signals of the interrupt keys, and queues the rest for
 *	tty_read().
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int tty_input( Tty_s *psTty, const char *pzBuf, size_t nLen, int nFlags )
{
	struct termios *psTermios = &psTty->t_sTermios;
	int nBytesWritten = 0;
	int nError;
	int i;

	nError = lock_semaphore( psTty->t_hInputMutex, 0, INFINITE_TIMEOUT );
	if ( nError < 0 )
	{
		return ( nError );
	}

	for ( i = 0; i < nLen; ++i )
	{
		char nChar = ( IUcToLc ) ? tolower( pzBuf[i] ) : pzBuf[i];
		if ( nChar == '\n' )
		{
			nError = tty_queue_char( psTty, ( INlToCr ) ? '\r' : '\n', nFlags, TTY_ECHO_NL, '\n' );
			goto noecho;
		}
		else if ( nChar == '\r' )
		{
			if ( !IIgnoreCr )
			{
				nError = tty_queue_char( psTty, ( ICrToNl ) ? '\n' : '\r', nFlags, TTY_ECHO_CHAR, nChar );
			}
			else
			{
				nError = 1;
				tty_echo_one_char( psTty, nChar );
			}
			goto noecho;
		}
		else if ( psTty->t_bLiteralNext )
		{
			psTty->t_bLiteralNext = false;
			goto write_and_echo;
		}
		else if ( nChar == '\0' )
		{
			goto write_and_echo;
		}
		else if ( ISignals && nChar == psTermios->c_cc[ VINTR ] )
		{
			tty_signal_key( psTty, SIGINT );
			nError = 1;
			goto noecho;
		}
		else if ( ISignals && nChar == psTermios->c_cc[ VQUIT ] )
		{
			tty_signal_key( psTty, SIGQUIT );
			nError = 1;
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VERASE ] )
		{
			int nNewPos;
			char nChar;

			LOCK( psTty->t_hMutex );
			nNewPos = ( psTty->t_nWritePos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
			nChar = psTty->t_pzBuffer[nNewPos];
			if ( psTty->t_nSize > 0 && nChar != '\n' )
			{
				tty_erase_one_char( psTty, nChar, nNewPos );
			}
			nError = 1;
			wakeup_sem( psTty->t_hSpaceQueue, false );
			tty_notify_select( psTty->t_psFirstSpaceSelReq );
			UNLOCK( psTty->t_hMutex );
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VKILL ] )
		{
			int nNewPos;
			char nChar;

			LOCK( psTty->t_hMutex );
			nNewPos = ( psTty->t_nWritePos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
			nChar = psTty->t_pzBuffer[nNewPos];
			while ( psTty->t_nSize > 0 && nChar != '\n' )
			{
				tty_erase_one_char( psTty, nChar, nNewPos );
				nNewPos = ( nNewPos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
				nChar = psTty->t_pzBuffer[nNewPos];
			}
			nError = 1;
			wakeup_sem( psTty->t_hSpaceQueue, false );
			tty_notify_select( psTty->t_psFirstSpaceSelReq );
			UNLOCK( psTty->t_hMutex );
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VEOF ] )
		{
			nError = tty_queue_char( psTty, nChar, nFlags, TTY_ECHO_NONE, 0 );
			goto noecho;
		}
		else if ( IXonXoff && nChar == psTermios->c_cc[ VSTART ] )
		{
			psTty->t_bStopped = false;
			if ( psTty->t_psOps->to_start != NULL )
			{
				psTty->t_psOps->to_start( psTty->t_pData );
			}
			nError = 1;
			goto noecho;
		}
		else if ( IXonXoff && nChar == psTermios->c_cc[ VSTOP ] )
		{
			psTty->t_bStopped = true;
			nError = 1;
			goto noecho;
		}
		else if ( ISignals && nChar == psTermios->c_cc[ VSUSP ] )
		{
			tty_signal_key( psTty, SIGTSTP );
			nError = 1;
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VREPRINT ] )
		{
			// first echo the redraw character
			tty_echo_one_char( psTty, nChar );
			// then print a newline
			tty_echo_one_char( psTty, '\n' );
			// now find the position to start printing from
			LOCK( psTty->t_hMutex );
			int nPos = ( psTty->t_nWritePos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
			int nSize = psTty->t_nSize;
			while ( nSize > 0 && psTty->t_pzBuffer[nPos] != '\n' )
			{
				nPos = ( nPos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
				nSize--;
			}
			// skip forward to first character on the line
			nPos = ( nPos + 1 ) & ( TTY_BUFFER_SIZE - 1 );
			// finally, echo each character in the buffer
			while ( nPos != psTty->t_nWritePos )
			{
				tty_echo_one_char( psTty, psTty->t_pzBuffer[nPos] );
				nPos = ( nPos + 1 ) & ( TTY_BUFFER_SIZE - 1 );
			}
			nError = 1;
			UNLOCK( psTty->t_hMutex );
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VWERASE ] )
		{
			int nNewPos;
			char nChar;

			LOCK( psTty->t_hMutex );
			nNewPos = ( psTty->t_nWritePos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
			nChar = psTty->t_pzBuffer[nNewPos];
			// first delete any whitespace after the word
			while ( psTty->t_nSize > 0 && ( nChar == ' ' || nChar == '\t' ) )
			{
				tty_erase_one_char( psTty, nChar, nNewPos );
				nNewPos = ( nNewPos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
				nChar = psTty->t_pzBuffer[nNewPos];
			}
			// now delete the word
			while ( psTty->t_nSize > 0 && nChar != '\n' && nChar != ' ' && nChar != '\t' )
			{
				tty_erase_one_char( psTty, nChar, nNewPos );
				nNewPos = ( nNewPos + TTY_BUFFER_SIZE - 1 ) & ( TTY_BUFFER_SIZE - 1 );
				nChar = psTty->t_pzBuffer[nNewPos];
			}
			nError = 1;
			wakeup_sem( psTty->t_hSpaceQueue, false );
			tty_notify_select( psTty->t_psFirstSpaceSelReq );
			UNLOCK( psTty->t_hMutex );
			goto noecho;
		}
		else if ( ICanon && nChar == psTermios->c_cc[ VLNEXT ] )
		{
			psTty->t_bLiteralNext = true;
			tty_output( psTty, "^\x08", 2, O_NONBLOCK, false );
			nError = 1;
			goto noecho;
		}

	write_and_echo:
		nError = tty_queue_char( psTty, nChar, nFlags, TTY_ECHO_CHAR, nChar );

	noecho:

		kassertw( nError <= 1 );
		if ( nError < 0 )
		{
			if ( nBytesWritten == 0 )
			{
				nBytesWritten = nError;
			}
			break;
		}
		else
		{
			nBytesWritten++;
		}
	}
	unlock_semaphore( psTty->t_hInputMutex );
	return ( nBytesWritten );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	True while the stop key holds the output back. The device must not
 *	show what it was given until to_start() is called.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

bool tty_output_stopped( Tty_s *psTty )
{
	return ( ( psTty->t_sTermios.c_iflag & IXON ) && psTty->t_bStopped );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void tty_add_read_select( Tty_s *psTty, SelectRequest_s *psReq )
{
	LOCK( psTty->t_hMutex );
	psReq->sr_psNext = psTty->t_psFirstReadSelReq;
	psTty->t_psFirstReadSelReq = psReq;
	if ( tty_can_read( psTty ) != 0 )
	{
		tty_notify_select( psTty->t_psFirstReadSelReq );
	}
	UNLOCK( psTty->t_hMutex );
}

void tty_rem_read_select( Tty_s *psTty, SelectRequest_s *psReq )
{
	tty_rem_select( psTty, &psTty->t_psFirstReadSelReq, psReq );
}

void tty_add_space_select( Tty_s *psTty, SelectRequest_s *psReq )
{
	LOCK( psTty->t_hMutex );
	psReq->sr_psNext = psTty->t_psFirstSpaceSelReq;
	psTty->t_psFirstSpaceSelReq = psReq;
	if ( psTty->t_bHangup || psTty->t_nSize < TTY_BUFFER_SIZE )
	{
		tty_notify_select( psTty->t_psFirstSpaceSelReq );
	}
	UNLOCK( psTty->t_hMutex );
}

void tty_rem_space_select( Tty_s *psTty, SelectRequest_s *psReq )
{
	tty_rem_select( psTty, &psTty->t_psFirstSpaceSelReq, psReq );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	True if psTty is the controlling terminal of the calling process.
 *	Called with g_hCTTYMutex held.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static bool tty_is_ctty( Tty_s *psTty, Inode_s *psInode )
{
	return ( psInode != NULL && psInode->i_psVolume->v_nDevNum == psTty->t_nDevNum && psInode->i_nInode == psTty->t_nInode );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	This function is typically called only by the session leader, when
 *	it wants to disassociate itself from its controlling tty.
 *
 *	It performs the following functions:
 *		(1)  Sends a SIGHUP and SIGCONT to the foreground process group
 *		(2)  Clears the tty from being controlling the session
 *		(3)  Clears the controlling tty for all processes in the
 * 		     session group.
 *
 *	The argument bOnExit is set to true if called when a process is
 *	exiting; it is false if called by the ioctl TIOCNOTTY.
 *
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void disassociate_ctty( bool bOnExit )
{
	Process_s *psProc = CURRENT_PROC;
	Thread_s *psTmp;
	thread_id hTmp;
	Tty_s *psTty;
	int nTTYPgrp = -1;
	int nSession = psProc->pr_nSession;
	int nFlg;

	LOCK( g_hCTTYMutex );
	if ( psProc->pr_psIoContext->ic_psCtrlTTY == NULL )
	{
		UNLOCK( g_hCTTYMutex );
		if ( psProc->pr_nOldTTYPgrp != 0 )
		{
			sys_killpg( psProc->pr_nOldTTYPgrp, SIGHUP );
			sys_killpg( psProc->pr_nOldTTYPgrp, SIGCONT );
		}
		return;
	}

	for ( psTty = g_psFirstTty; psTty != NULL; psTty = psTty->t_psNext )
	{
		if ( tty_is_ctty( psTty, psProc->pr_psIoContext->ic_psCtrlTTY ) )
		{
			break;
		}
	}
	if ( psTty == NULL )
	{
		UNLOCK( g_hCTTYMutex );
		printk( "Error: disassociate_ctty() failed to find the terminal\n" );
		return;
	}
	nTTYPgrp = psTty->t_hPGroupID;

	if ( nTTYPgrp > 0 )
	{
		sys_killpg( nTTYPgrp, SIGHUP );
		if ( bOnExit == false )
		{
			sys_killpg( nTTYPgrp, SIGCONT );
		}
	}

	psProc->pr_nOldTTYPgrp = 0;
	psTty->t_nSessionID = -1;	// free for another session
	psTty->t_hPGroupID = -1;

	nFlg = cli();
	sched_lock();
	hTmp = get_next_thread( 0 );
	sched_unlock();
	put_cpu_flags( nFlg );
	while ( hTmp != -1 )
	{
		Inode_s *psPTY = NULL;

		nFlg = cli();
		sched_lock();
		psTmp = get_thread_by_handle( hTmp );
		hTmp = get_next_thread( hTmp );
		if ( psTmp != NULL && psTmp->tr_psProcess->pr_nSession == nSession && psTmp->tr_psProcess->pr_psIoContext != NULL )
		{
			psPTY = psTmp->tr_psProcess->pr_psIoContext->ic_psCtrlTTY;
			psTmp->tr_psProcess->pr_psIoContext->ic_psCtrlTTY = NULL;
		}
		sched_unlock();
		put_cpu_flags( nFlg );

		if ( psPTY != NULL )
		{
			UNLOCK( g_hCTTYMutex );
			put_inode( psPTY );
			LOCK( g_hCTTYMutex );
		}
	}
	UNLOCK( g_hCTTYMutex );
}

void clear_ctty( void )
{
	Process_s *psThisProc = CURRENT_PROC;

	LOCK( g_hCTTYMutex );

	if ( psThisProc->pr_psIoContext->ic_psCtrlTTY != NULL )
	{
		put_inode( psThisProc->pr_psIoContext->ic_psCtrlTTY );
		psThisProc->pr_psIoContext->ic_psCtrlTTY = NULL;
	}
	UNLOCK( g_hCTTYMutex );
}

void clone_ctty( IoContext_s * psDst, IoContext_s * psSrc )
{
	if( g_hCTTYMutex >= 0 )
		LOCK( g_hCTTYMutex );
	psDst->ic_psCtrlTTY = psSrc->ic_psCtrlTTY;
	if ( psDst->ic_psCtrlTTY != NULL )
	{
		atomic_inc( &psDst->ic_psCtrlTTY->i_nCount );
	}
	if( g_hCTTYMutex >= 0 )
		UNLOCK( g_hCTTYMutex );
}

Inode_s *get_ctty( void )
{
	Process_s *psThisProc = CURRENT_PROC;
	Inode_s *psInode;

	LOCK( g_hCTTYMutex );
	psInode = psThisProc->pr_psIoContext->ic_psCtrlTTY;
	if ( psInode != NULL )
	{
		atomic_inc( &psInode->i_nCount );
	}
	UNLOCK( g_hCTTYMutex );
	return ( psInode );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int tty_ioctl( Tty_s *psTty, int nCmd, void *pBuf, bool bFromKernel )
{
	int nError = 0;

	LOCK( psTty->t_hMutex );

	switch ( nCmd )
	{
	case TCSETS:
	case TCSETSW:
	case TCSETSF:
		{
			struct termios sTermios;

			if ( bFromKernel )
			{
				sTermios = *( ( struct termios * )pBuf );
			}
			else
			{
				nError = memcpy_from_user( &sTermios, pBuf, sizeof( sTermios ) );
			}
			if ( nError >= 0 && psTty->t_psOps->to_set_termios != NULL )
			{
				nError = psTty->t_psOps->to_set_termios( psTty->t_pData, &sTermios );
			}
			if ( nError >= 0 )
			{
				psTty->t_sTermios = sTermios;
				if ( nCmd == TCSETSF )
				{
					tty_flush_input( psTty );
				}
			}
			break;
		}
	case TCGETS:
		{
			struct termios *psTermios = pBuf;

			if ( bFromKernel )
			{
				*psTermios = psTty->t_sTermios;
			}
			else
			{
				nError = memcpy_to_user( psTermios, &psTty->t_sTermios, sizeof( psTty->t_sTermios ) );
			}
			break;
		}

	case TCFLSH:	// The argument is the queue, not a pointer; output is not queued here
		{
			int nQueue = ( int )pBuf;

			if ( nQueue == TCIFLUSH || nQueue == TCIOFLUSH )
			{
				tty_flush_input( psTty );
			}
			else if ( nQueue != TCOFLUSH )
			{
				nError = -EINVAL;
			}
			break;
		}
	case TIOCSWINSZ:
		{
			struct winsize sSize;

			if ( bFromKernel )
			{
				sSize = *( ( struct winsize * )pBuf );
			}
			else
			{
				nError = memcpy_from_user( &sSize, pBuf, sizeof( sSize ) );
			}
			if ( nError >= 0 )
			{
				bool bChanged = memcmp( &sSize, &psTty->t_sWinSize, sizeof( sSize ) ) != 0;

				psTty->t_sWinSize = sSize;
				if ( bChanged && -1 != psTty->t_hPGroupID )
				{
					sys_kill( -psTty->t_hPGroupID, SIGWINCH );
				}
			}
			break;
		}
	case TIOCGWINSZ:
		{
			struct winsize *psSize = pBuf;

			if ( bFromKernel )
			{
				*psSize = psTty->t_sWinSize;
			}
			else
			{
				nError = memcpy_to_user( psSize, &psTty->t_sWinSize, sizeof( psTty->t_sWinSize ) );
			}
			break;
		}
	case TIOCSCTTY:	// Make this the controlling terminal of the session
		{
			Process_s *psProc = CURRENT_PROC;

			LOCK( g_hCTTYMutex );
			if ( tty_is_ctty( psTty, psProc->pr_psIoContext->ic_psCtrlTTY ) == false || psProc->pr_nSession != psTty->t_nSessionID )
			{
				nError = tty_set_ctty( psTty );
			}
			UNLOCK( g_hCTTYMutex );
			break;
		}
	case TIOCSPGRP:	// Set foreground process group
		{
			Process_s *psProc = CURRENT_PROC;
			pid_t hPGroup;

			if ( bFromKernel )
			{
				hPGroup = *( ( pid_t * )pBuf );
			}
			else
			{
				nError = memcpy_from_user( &hPGroup, pBuf, sizeof( hPGroup ) );
			}
			if ( nError >= 0 )
			{
				LOCK( g_hCTTYMutex );

				if ( tty_is_ctty( psTty, psProc->pr_psIoContext->ic_psCtrlTTY ) == false || psProc->pr_nSession != psTty->t_nSessionID )
				{
					printk( "tty_ioctl() rejecting TIOCSPGRP. ctrl-tty = %p, proc-session = %d, tty-session = %d\n", psProc->pr_psIoContext->ic_psCtrlTTY, psProc->pr_nSession, psTty->t_nSessionID );
					nError = -ENOTTY;
				}
				UNLOCK( g_hCTTYMutex );
				if ( nError >= 0 )
				{
					psTty->t_hPGroupID = hPGroup;
				}
			}
			break;
		}
	case TIOCGPGRP:	// Get foreground process group
		{
			Process_s *psProc = CURRENT_PROC;

			LOCK( g_hCTTYMutex );
			if ( tty_is_ctty( psTty, psProc->pr_psIoContext->ic_psCtrlTTY ) == false )
			{
				nError = -ENOTTY;
			}
			UNLOCK( g_hCTTYMutex );
			if ( nError >= 0 )
			{
				if ( bFromKernel )
				{
					*( ( pid_t * )pBuf ) = psTty->t_hPGroupID;
				}
				else
				{
					nError = memcpy_to_user( pBuf, &psTty->t_hPGroupID, sizeof( psTty->t_hPGroupID ) );
				}
			}
			break;
		}
	case TIOCNOTTY:
		{
			Process_s *psProc = CURRENT_PROC;

			LOCK( g_hCTTYMutex );

			if ( tty_is_ctty( psTty, psProc->pr_psIoContext->ic_psCtrlTTY ) == false )
			{
				nError = -ENOTTY;
			}
			if ( nError >= 0 )
			{
				if ( psProc->pr_bIsGroupLeader )
				{
					disassociate_ctty( false );
				}
				// disassociate_ctty() has cleared it for the whole session
				if ( psProc->pr_psIoContext->ic_psCtrlTTY != NULL )
				{
					put_inode( psProc->pr_psIoContext->ic_psCtrlTTY );
					psProc->pr_psIoContext->ic_psCtrlTTY = NULL;
				}
			}
			UNLOCK( g_hCTTYMutex );
			break;
		}
	case FIONREAD:
		{
			int nSize;

			if ( psTty->t_sTermios.c_lflag & ICANON )
			{
				nSize = ( psTty->t_nNewLineCount > 0 ) ? psTty->t_nSize : 0;
			}
			else
			{
				nSize = psTty->t_nSize;
			}
			if ( bFromKernel )
			{
				*( ( int * )pBuf ) = nSize;
			}
			else
			{
				nError = memcpy_to_user( pBuf, &nSize, sizeof( nSize ) );
			}
			break;
		}
	default:
		nError = -ENOIOCTLCMD;
		break;
	}
	UNLOCK( psTty->t_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void init_tty( void )
{
	g_hCTTYMutex = create_semaphore( "ctty_mutex", 1, SEM_RECURSIVE );
}
