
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

#include <kernel/types.h>
#include <kernel/isa_io.h>
#include <kernel/irq.h>
#include <kernel/spinlock.h>
#include <kernel/time.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/ctype.h>
#include <kernel/kdebug.h>
#include <atheos/power.h>
#include <posix/errno.h>

#include <macros.h>

#include <inc/sysbase.h>
#include <inc/scheduler.h>
#include <kernel/areas.h>
#include <inc/intel.h>
#include <inc/swap.h>

typedef struct _DbgCmd DbgCmd_s;

int32 g_nPrintkMax = -1;    /*  printk limit, for printk_max parameter.  -1 = no limit */
atomic_t g_nPrintkCount = ATOMIC_INIT(0);  /* printk counter (actually counts debug_write() calls) */

static int g_nDebugBaudRate = 0;
static int g_nDebugPort = 2;
static uint16_t g_nPortBase = 0x2f8;
static int g_nPortIRQ = 3;
static int g_nIRQHandle = -1;
static bool g_bPlainTextDebug = false;
static bool g_bInitialized = false;

static const uint8_t UART_RX	= 0;	/* In:  Receive buffer (DLAB=0) */
static const uint8_t UART_TX	= 0;	/* Out: Transmit buffer (DLAB=0) */
static const uint8_t UART_DLL	= 0;	/* Out: Divisor Latch Low (DLAB=1) */
static const uint8_t UART_DLM	= 1;	/* Out: Divisor Latch High (DLAB=1) */
static const uint8_t UART_IER	= 1;	/* Out: Interrupt Enable Register */
static const uint8_t UART_IIR	= 2;	/* In:  Interrupt ID Register */
static const uint8_t UART_FCR	= 2;	/* Out: FIFO Control Register */
static const uint8_t UART_EFR	= 2;	/* I/O: Extended Features Register */
				/* (DLAB=1, 16C660 only) */
static const uint8_t UART_LCR	= 3;	/* Out: Line Control Register */
static const uint8_t UART_MCR	= 4;	/* Out: Modem Control Register */
static const uint8_t UART_LSR	= 5;	/* In:  Line Status Register */
static const uint8_t UART_MSR	= 6;	/* In:  Modem Status Register */
static const uint8_t UART_SCR	= 7;	/* I/O: Scratch Register */

/*
 * These are the definitions for the FIFO Control Register
 * (16650 only)
 */
static const uint8_t UART_FCR_ENABLE_FIFO	= 0x01;	/* Enable the FIFO */
static const uint8_t UART_FCR_CLEAR_RCVR	= 0x02;	/* Clear the RCVR FIFO */
static const uint8_t UART_FCR_CLEAR_XMIT	= 0x04;	/* Clear the XMIT FIFO */
static const uint8_t UART_FCR_DMA_SELECT	= 0x08;	/* For DMA applications */
static const uint8_t UART_FCR_TRIGGER_MASK	= 0xC0;	/* Mask for the FIFO trigger range */
static const uint8_t UART_FCR_TRIGGER_1	= 0x00;	/* Mask for trigger set at 1 */
static const uint8_t UART_FCR_TRIGGER_4	= 0x40;	/* Mask for trigger set at 4 */
static const uint8_t UART_FCR_TRIGGER_8	= 0x80;	/* Mask for trigger set at 8 */
static const uint8_t UART_FCR_TRIGGER_14	= 0xC0;	/* Mask for trigger set at 14 */

/* 16650 redefinitions */
static const uint8_t UART_FCR6_R_TRIGGER_8	= 0x00;	/* Mask for receive trigger set at 1 */
static const uint8_t UART_FCR6_R_TRIGGER_16	= 0x40;	/* Mask for receive trigger set at 4 */
static const uint8_t UART_FCR6_R_TRIGGER_24	= 0x80;	/* Mask for receive trigger set at 8 */
static const uint8_t UART_FCR6_R_TRIGGER_28	= 0xC0;	/* Mask for receive trigger set at 14 */
static const uint8_t UART_FCR6_T_TRIGGER_16	= 0x00;	/* Mask for transmit trigger set at 16 */
static const uint8_t UART_FCR6_T_TRIGGER_8	= 0x10;	/* Mask for transmit trigger set at 8 */
static const uint8_t UART_FCR6_T_TRIGGER_24	= 0x20;	/* Mask for transmit trigger set at 24 */
static const uint8_t UART_FCR6_T_TRIGGER_30	= 0x30;	/* Mask for transmit trigger set at 30 */

/* TI 16750 definitions */
static const uint8_t UART_FCR7_64BYTE		= 0x20;	/* Go into 64 byte mode */

/*
 * These are the definitions for the Line Control Register
 * 
 * Note: if the word length is 5 bits (UART_LCR_WLEN5), then setting 
 * UART_LCR_STOP will select 1.5 stop bits, not 2 stop bits.
 */
static const uint8_t UART_LCR_DLAB		= 0x80;	/* Divisor latch access bit */
static const uint8_t UART_LCR_SBC		= 0x40;	/* Set break control */
static const uint8_t UART_LCR_SPAR		= 0x20;	/* Stick parity (?) */
static const uint8_t UART_LCR_EPAR		= 0x10;	/* Even parity select */
static const uint8_t UART_LCR_PARITY		= 0x08;	/* Parity Enable */
static const uint8_t UART_LCR_STOP		= 0x04;	/* Stop bits: 0=1 stop bit, 1= 2 stop bits */
static const uint8_t UART_LCR_WLEN5		= 0x00;	/* Wordlength: 5 bits */
static const uint8_t UART_LCR_WLEN6		= 0x01;	/* Wordlength: 6 bits */
static const uint8_t UART_LCR_WLEN7		= 0x02;	/* Wordlength: 7 bits */
static const uint8_t UART_LCR_WLEN8		= 0x03;	/* Wordlength: 8 bits */

/*
 * These are the definitions for the Line Status Register
 */
static const uint8_t UART_LSR_TEMT		= 0x40;	/* Transmitter empty */
static const uint8_t UART_LSR_THRE		= 0x20;	/* Transmit-hold-register empty */
static const uint8_t UART_LSR_BI		= 0x10;	/* Break interrupt indicator */
static const uint8_t UART_LSR_FE		= 0x08;	/* Frame error indicator */
static const uint8_t UART_LSR_PE		= 0x04;	/* Parity error indicator */
static const uint8_t UART_LSR_OE		= 0x02;	/* Overrun error indicator */
static const uint8_t UART_LSR_DR		= 0x01;	/* Receiver data ready */

/*
 * These are the definitions for the Interrupt Identification Register
 */
static const uint8_t UART_IIR_NO_INT		= 0x01;	/* No interrupts pending */
static const uint8_t UART_IIR_ID		= 0x06;	/* Mask for the interrupt ID */

static const uint8_t UART_IIR_MSI		= 0x00;	/* Modem status interrupt */
static const uint8_t UART_IIR_THRI		= 0x02;	/* Transmitter holding register empty */
static const uint8_t UART_IIR_RDI		= 0x04;	/* Receiver data interrupt */
static const uint8_t UART_IIR_RLSI		= 0x06;	/* Receiver line status interrupt */

/*
 * These are the definitions for the Interrupt Enable Register
 */
static const uint8_t UART_IER_MSI		= 0x08;	/* Enable Modem status interrupt */
static const uint8_t UART_IER_RLSI		= 0x04;	/* Enable receiver line status interrupt */
static const uint8_t UART_IER_THRI		= 0x02;	/* Enable Transmitter holding register int. */
static const uint8_t UART_IER_RDI		= 0x01;	/* Enable receiver data interrupt */

/*
 * Sleep mode for ST16650 and TI16750.
 * Note that for 16650, EFR-bit 4 must be selected as well.
 */
static const uint8_t UART_IERX_SLEEP		= 0x10;	/* Enable sleep mode */

/*
 * These are the definitions for the Modem Control Register
 */
static const uint8_t UART_MCR_LOOP		= 0x10;	/* Enable loopback test mode */
static const uint8_t UART_MCR_OUT2		= 0x08;	/* Out2 complement */
static const uint8_t UART_MCR_OUT1		= 0x04;	/* Out1 complement */
static const uint8_t UART_MCR_RTS		= 0x02;	/* RTS complement */
static const uint8_t UART_MCR_DTR		= 0x01;	/* DTR complement */

/*
 * These are the definitions for the Modem Status Register
 */
static const uint8_t UART_MSR_DCD		= 0x80;	/* Data Carrier Detect */
static const uint8_t UART_MSR_RI		= 0x40;	/* Ring Indicator */
static const uint8_t UART_MSR_DSR		= 0x20;	/* Data Set Ready */
static const uint8_t UART_MSR_CTS		= 0x10;	/* Clear to Send */
static const uint8_t UART_MSR_DDCD		= 0x08;	/* Delta DCD */
static const uint8_t UART_MSR_TERI		= 0x04;	/* Trailing edge ring indicator */
static const uint8_t UART_MSR_DDSR		= 0x02;	/* Delta DSR */
static const uint8_t UART_MSR_DCTS		= 0x01;	/* Delta CTS */
static const uint8_t UART_MSR_ANY_DELTA 	= 0x0F;	/* Any of the delta bits! */

/*
 * These are the definitions for the Extended Features Register
 * (StarTech 16C660 only, when DLAB=1)
 */
static const uint8_t UART_EFR_CTS		= 0x80;	/* CTS flow control */
static const uint8_t UART_EFR_RTS		= 0x40;	/* RTS flow control */
static const uint8_t UART_EFR_SCD		= 0x20;	/* Special character detect */
static const uint8_t UART_EFR_ECB		= 0x10;	/* Enhanced control bit */

/*
 * the low four bits control software flow control
 */

#define ser_out( reg, val ) isa_writeb( g_nPortBase + (reg), (val) )
#define ser_in( reg )       isa_readb( g_nPortBase + (reg) )


SPIN_LOCK( g_sDebugSpinLock, "dbg_slock" );

struct _DbgCmd
{
	DbgCmd_s *psNext;
	char zName[256];
	char zDesc[256];
	dbg_fnc *pFunc;
};

static DbgCmd_s *g_psCommands = NULL;

typedef struct
{
	int8 dp_anMagic1[4];
	int dp_nCRC;
	int dp_nPort;
	int dp_nSize;
	char dp_anBuffer[DB_PACKET_SIZE];
} DBPacketHdr_s;

typedef struct
{
	int lb_nBufSize;
	int lb_nCurSize;
	int lb_nInPos;
	int lb_nOutPos;
	sem_id lb_hReadWait;
	uint8 *lb_pBuffer;
} LocalBuffer_s;

static uint8 g_anBuf00[32768];	// Remote printk() output.
static uint8 g_anBuf01[1024];	// Debugger input from remote.
static uint8 g_anBuf02[32768];	// Debugger output from remote.
static uint8 g_anBuf03[1024];
static uint8 g_anBuf04[1024];
static uint8 g_anBuf05[1024];
static uint8 g_anBuf06[1024];
static uint8 g_anBuf07[1024];
static uint8 g_anBuf08[65536];	// Local printk() output.
static uint8 g_anBuf09[1024];	// Local input to debugger.
static uint8 g_anBuf10[32768];	// Local debugger output.
static uint8 g_anBuf11[1024];
static uint8 g_anBuf12[1024];
static uint8 g_anBuf13[1024];
static uint8 g_anBuf14[1024];
static uint8 g_anBuf15[1024];

static LocalBuffer_s g_asBuffers[DB_PORT_COUNT] = {
	{sizeof( g_anBuf00 ), 0, 0, 0, -1, g_anBuf00}
	,
	{sizeof( g_anBuf01 ), 0, 0, 0, -1, g_anBuf01}
	,
	{sizeof( g_anBuf02 ), 0, 0, 0, -1, g_anBuf02}
	,
	{sizeof( g_anBuf03 ), 0, 0, 0, -1, g_anBuf03}
	,
	{sizeof( g_anBuf04 ), 0, 0, 0, -1, g_anBuf04}
	,
	{sizeof( g_anBuf05 ), 0, 0, 0, -1, g_anBuf05}
	,
	{sizeof( g_anBuf06 ), 0, 0, 0, -1, g_anBuf06}
	,
	{sizeof( g_anBuf07 ), 0, 0, 0, -1, g_anBuf07}
	,
	{sizeof( g_anBuf08 ), 0, 0, 0, -1, g_anBuf08}
	,
	{sizeof( g_anBuf09 ), 0, 0, 0, -1, g_anBuf09}
	,
	{sizeof( g_anBuf10 ), 0, 0, 0, -1, g_anBuf10}
	,
	{sizeof( g_anBuf11 ), 0, 0, 0, -1, g_anBuf11}
	,
	{sizeof( g_anBuf12 ), 0, 0, 0, -1, g_anBuf12}
	,
	{sizeof( g_anBuf13 ), 0, 0, 0, -1, g_anBuf13}
	,
	{sizeof( g_anBuf14 ), 0, 0, 0, -1, g_anBuf14}
	,
	{sizeof( g_anBuf15 ), 0, 0, 0, -1, g_anBuf15}
};

/*
 * The kernel's log as it is kept in memory: the last sizeof( g_anBuf08 )
 * bytes written to debug port 0, which printk() writes to. When it is full
 * the oldest text gives way. Positions count the bytes written since the
 * start, modulo 2^32. Two readers go on through it, each from its own
 * place: debug_read() of port 8, and Linux's syslog() call, which klogd
 * uses to pass the log to the system log. Each line begins as Linux's do,
 * with a level and the time since the start, "<6>[    1.234567] ", which
 * dmesg needs; the kernel's messages have no levels, so the level is
 * always 6, information. g_sDebugSpinLock guards it.
 */
#define KLOG_PORT	( DB_PORT_COUNT / 2 )
#define KLOG_SIZE	( (uint32)sizeof( g_anBuf08 ) )

static uint32 g_nKLogEnd;	/* bytes written */
static uint32 g_nKLogSyslog;	/* where syslog()'s reading goes on */
static uint32 g_nKLogDebug;	/* where debug_read( KLOG_PORT ) goes on */
static uint32 g_nKLogClear;	/* where reading all of it starts, after a clear */
static bool g_bKLogNewLine = true;	/* the next byte begins a line */

/* the place nPos, or the oldest text kept if that has given way */
static uint32 klog_from( uint32 nPos )
{
	return ( ( g_nKLogEnd - nPos > KLOG_SIZE ) ? g_nKLogEnd - KLOG_SIZE : nPos );
}

static void klog_put( const void *pData, uint32 nLen )
{
	const uint8 *pnData = pData;

	while ( nLen > 0 )
	{
		uint32 nAt = g_nKLogEnd % KLOG_SIZE;
		uint32 nPart = min( nLen, KLOG_SIZE - nAt );

		memcpy( g_anBuf08 + nAt, pnData, nPart );
		g_nKLogEnd += nPart;
		pnData += nPart;
		nLen -= nPart;
	}
}

static void klog_write( const void *pData, int nLen )
{
	const char *pzData = pData;

	while ( nLen > 0 )
	{
		const char *pzEnd;
		int nPart;

		if ( g_bKLogNewLine )
		{
			/* The time is read once, without the timer's sequence lock:
			 * printk() can be called where the timer holds it. A time
			 * read while it changes is off, in this line only. */
			bigtime_t nTime = ( g_sSysBase.ex_nBootTime == 0 ) ? 0 : g_sSysBase.ex_nRealTime - g_sSysBase.ex_nBootTime;
			char zPrefix[32];

			if ( nTime < 0 )
			{
				nTime = 0;
			}
			klog_put( zPrefix, sprintf( zPrefix, "<6>[%5u.%06u] ", ( uint32 )( nTime / 1000000 ), ( uint32 )( nTime % 1000000 ) ) );
			g_bKLogNewLine = false;
		}
		pzEnd = memchr( pzData, '\n', nLen );
		nPart = ( pzEnd != NULL ) ? pzEnd - pzData + 1 : nLen;
		klog_put( pzData, nPart );
		g_bKLogNewLine = ( pzEnd != NULL );
		pzData += nPart;
		nLen -= nPart;
	}
	if ( g_asBuffers[KLOG_PORT].lb_hReadWait >= 0 )
	{
		wakeup_sem( g_asBuffers[KLOG_PORT].lb_hReadWait, true );
	}
}

static void klog_copy( uint32 nPos, void *pDst, uint32 nLen )
{
	uint8 *pnDst = pDst;

	while ( nLen > 0 )
	{
		uint32 nAt = nPos % KLOG_SIZE;
		uint32 nPart = min( nLen, KLOG_SIZE - nAt );

		memcpy( pnDst, g_anBuf08 + nAt, nPart );
		nPos += nPart;
		pnDst += nPart;
		nLen -= nPart;
	}
}

/* waits, with g_sDebugSpinLock held, until there is text past *pnPos */
static int klog_wait( uint32 *pnPos, int *pnFlg )
{
	while ( ( *pnPos = klog_from( *pnPos ) ) == g_nKLogEnd )
	{
		status_t nError;

		nError = spinunlock_and_suspend( g_asBuffers[KLOG_PORT].lb_hReadWait, &g_sDebugSpinLock, *pnFlg, INFINITE_TIMEOUT );
		*pnFlg = spinlock_disable( &g_sDebugSpinLock );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	return ( 0 );
}

static void write_buffer( LocalBuffer_s * psBuffer, const void *pData, int nLen )
{
	if ( nLen > psBuffer->lb_nBufSize - psBuffer->lb_nCurSize )
	{
		nLen = psBuffer->lb_nBufSize - psBuffer->lb_nCurSize;
	}
	if ( nLen > 0 )
	{
		if ( psBuffer->lb_nInPos + nLen > psBuffer->lb_nBufSize )
		{
			int l1 = psBuffer->lb_nBufSize - psBuffer->lb_nInPos;
			int l2 = nLen - l1;

			memcpy( psBuffer->lb_pBuffer + psBuffer->lb_nInPos, pData, l1 );
			memcpy( psBuffer->lb_pBuffer, ( ( const uint8 * )pData ) + l1, l2 );
			psBuffer->lb_nInPos = l2;
		}
		else
		{
			memcpy( psBuffer->lb_pBuffer + psBuffer->lb_nInPos, pData, nLen );
			psBuffer->lb_nInPos += nLen;
		}
		psBuffer->lb_nCurSize += nLen;
	}
	if( psBuffer->lb_hReadWait >= 0 )
		wakeup_sem( psBuffer->lb_hReadWait, true );
}

static int read_buffer( LocalBuffer_s * psBuffer, void *pData, int nLen, int* pnFlg )
{
	int nReadLen;
again:
	nReadLen = nLen;
	if ( nReadLen > psBuffer->lb_nCurSize )
	{
		nReadLen = psBuffer->lb_nCurSize;
	}
	if ( nReadLen > 0 )
	{
		if ( psBuffer->lb_nOutPos + nReadLen > psBuffer->lb_nBufSize )
		{
			int l1 = psBuffer->lb_nBufSize - psBuffer->lb_nOutPos;
			int l2 = nReadLen - l1;

			memcpy( pData, psBuffer->lb_pBuffer + psBuffer->lb_nOutPos, l1 );
			memcpy( ( ( uint8 * )pData ) + l1, psBuffer->lb_pBuffer, l2 );
			psBuffer->lb_nOutPos = l2;
		}
		else
		{
			memcpy( pData, psBuffer->lb_pBuffer + psBuffer->lb_nOutPos, nReadLen );
			psBuffer->lb_nOutPos += nReadLen;
		}
		psBuffer->lb_nCurSize -= nReadLen;
	}
	else
	{
		if( psBuffer->lb_hReadWait >= 0 )
		{
			status_t nError;
			nError = spinunlock_and_suspend( psBuffer->lb_hReadWait, &g_sDebugSpinLock, 
								*pnFlg, INFINITE_TIMEOUT );
			*pnFlg = spinlock_disable( &g_sDebugSpinLock );
			if( nError < 0 )
				return( nError );
			goto again;
		}
	}
	return ( nReadLen );
}

static void add_buffer( DBPacketHdr_s * psHdr )
{
	write_buffer( &g_asBuffers[psHdr->dp_nPort], psHdr->dp_anBuffer, psHdr->dp_nSize );
}

static int read_serial( char *pBuffer, int nSize )
{
	int i;

	for ( i = 0; i < nSize && ( ser_in( UART_LSR ) & 0x01 ); ++i )
	{
		pBuffer[i] = ser_in( UART_RX );
	}
	return ( i );
}

static void write_serial( const char *pBuffer, int nSize, bool bTransCRLF )
{
	int i;

	if ( g_nDebugBaudRate == 0 )
	{
		return;
	}

	for ( i = 0; i < nSize; ++i )
	{
		while ( ( ser_in( UART_LSR ) & 0x40 ) == 0 )

	      /*** EMPTY ***/ ;
		ser_out( UART_TX, pBuffer[i] );
		if ( bTransCRLF && pBuffer[i] == '\n' )
		{
			while ( ( ser_in( UART_LSR ) & 0x40 ) == 0 )

		  /*** EMPTY ***/ ;
			ser_out( UART_TX, '\r' );
		}
	}
}


static int write_packet( int nPort, const char *pBuffer, int nSize )
{
	DBPacketHdr_s sHdr;
	int nCRC = 0;
	int i;

	if ( nSize > DB_PACKET_SIZE )
	{
		nSize = DB_PACKET_SIZE;
	}

	for ( i = 0; i < nSize; ++i )
	{
		nCRC += pBuffer[i];
	}

	sHdr.dp_anMagic1[0] = 0xde;
	sHdr.dp_anMagic1[1] = 0xad;
	sHdr.dp_anMagic1[2] = 0xba;
	sHdr.dp_anMagic1[3] = 0xbe;

	sHdr.dp_nCRC = nCRC;
	sHdr.dp_nPort = nPort;
	sHdr.dp_nSize = nSize;

	memcpy( sHdr.dp_anBuffer, pBuffer, nSize );

	if ( nPort < DB_PORT_COUNT / 2 )
	{
		if ( g_nDebugBaudRate > 0 )
		{
			if ( g_bPlainTextDebug )
			{
				write_serial( pBuffer, nSize, true );
			}
			else
			{
				write_serial( ( char * )&sHdr, sizeof( sHdr ) - DB_PACKET_SIZE + nSize, false );
			}
		}
		sHdr.dp_nPort = nPort + DB_PORT_COUNT / 2;
	}
	else
	{
		sHdr.dp_nPort = nPort - DB_PORT_COUNT / 2;
	}
	if ( sHdr.dp_nPort == KLOG_PORT )
	{
		klog_write( pBuffer, nSize );
	}
	else
	{
		write_buffer( &g_asBuffers[sHdr.dp_nPort], pBuffer, nSize );
	}
//    add_buffer( &sHdr );

	return ( nSize );
}

void debug_write( const char *pBuffer, int nSize )
{
	if( g_nPrintkMax >= 0 && atomic_read( &g_nPrintkCount ) >= g_nPrintkMax ) return;  /* printk limit reached */
	atomic_inc( &g_nPrintkCount );
	
	int nFlg = spinlock_disable( &g_sDebugSpinLock );

	dbcon_write( pBuffer, nSize );

	while ( nSize > 0 )
	{
		int nCurSize = min( nSize, DB_PACKET_SIZE );

		write_packet( 0, pBuffer, nCurSize );
		nSize -= nCurSize;
		pBuffer += nCurSize;
	}
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
}

/** Gives the kernel's log to the driver that has the screen
 * \param pfWrite what to call with each piece of the log, starting with
 *	   the end of what was written so far; NULL to stop
 *****************************************************************************/
void set_debug_screen( dbcon_screen_fn *pfWrite )
{
	int nFlg = spinlock_disable( &g_sDebugSpinLock );

	dbcon_set_screen( pfWrite );
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
}

int sys_debug_write( int nPort, const char *pBuffer, int nSize )
{
	int nError = nSize;
	int nFlg = spinlock_disable( &g_sDebugSpinLock );

	while ( nSize > 0 )
	{
		int nCurSize = min( nSize, DB_PACKET_SIZE );

		write_packet( nPort, pBuffer, nCurSize );
		nSize -= nCurSize;
		pBuffer += nCurSize;
	}
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
	return ( nError );
}

int sys_debug_read( int nPort, char *pBuffer, int nSize )
{
	int nBytesRead = 0;
	int nFlg;

	if ( nPort < 0 || nPort >= DB_PORT_COUNT )
	{
		return ( -EINVAL );
	}

	nFlg = spinlock_disable( &g_sDebugSpinLock );

	if ( nPort == KLOG_PORT )
	{
		nBytesRead = klog_wait( &g_nKLogDebug, &nFlg );
		if ( nBytesRead >= 0 )
		{
			nBytesRead = min( ( uint32 )max( nSize, 0 ), g_nKLogEnd - g_nKLogDebug );
			klog_copy( g_nKLogDebug, pBuffer, nBytesRead );
			g_nKLogDebug += nBytesRead;
		}
	}
	else
	{
		nBytesRead = read_buffer( &g_asBuffers[nPort], pBuffer, nSize, &nFlg );
	}
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
	return ( nBytesRead );
}

/* the types of syslog(), as Linux numbers them */
enum
{
	SYSLOG_ACTION_CLOSE,
	SYSLOG_ACTION_OPEN,
	SYSLOG_ACTION_READ,
	SYSLOG_ACTION_READ_ALL,
	SYSLOG_ACTION_READ_CLEAR,
	SYSLOG_ACTION_CLEAR,
	SYSLOG_ACTION_CONSOLE_OFF,
	SYSLOG_ACTION_CONSOLE_ON,
	SYSLOG_ACTION_CONSOLE_LEVEL,
	SYSLOG_ACTION_SIZE_UNREAD,
	SYSLOG_ACTION_SIZE_BUFFER
};

/**
 * syslog(), Linux's call for the kernel's log, as klogctl() makes it: READ
 * waits for text past where it last read and takes it; READ_ALL gives the
 * newest that fits, from the last CLEAR on, and leaves it. The kernel's
 * messages have no levels and the screen shows the log until the shell
 * starts, so the three CONSOLE types change nothing. Only the super user
 * may do more than READ_ALL and SIZE_BUFFER, as on Linux when dmesg is not
 * restricted.
 */
int sys_syslog( int nType, char *pBuffer, int nLen )
{
	Process_s *psProc = CURRENT_PROC;
	uint32 nPos = 0;
	uint32 nCount;
	char *pzCopy;
	int nError = 0;
	int nFlg;

	if ( nType > SYSLOG_ACTION_OPEN && nType != SYSLOG_ACTION_READ_ALL && nType != SYSLOG_ACTION_SIZE_BUFFER &&
	     psProc->pr_nEUID != 0 && g_sSysBase.ex_bSingleUserMode == false )
	{
		return ( -EPERM );
	}
	switch ( nType )
	{
	case SYSLOG_ACTION_CLOSE:
	case SYSLOG_ACTION_OPEN:
	case SYSLOG_ACTION_CONSOLE_OFF:
	case SYSLOG_ACTION_CONSOLE_ON:
		return ( 0 );
	case SYSLOG_ACTION_CONSOLE_LEVEL:
		return ( ( nLen < 1 || nLen > 8 ) ? -EINVAL : 0 );
	case SYSLOG_ACTION_SIZE_BUFFER:
		return ( KLOG_SIZE );
	case SYSLOG_ACTION_SIZE_UNREAD:
		nFlg = spinlock_disable( &g_sDebugSpinLock );
		nCount = g_nKLogEnd - klog_from( g_nKLogSyslog );
		spinunlock_enable( &g_sDebugSpinLock, nFlg );
		return ( nCount );
	case SYSLOG_ACTION_CLEAR:
		nFlg = spinlock_disable( &g_sDebugSpinLock );
		g_nKLogClear = g_nKLogEnd;
		spinunlock_enable( &g_sDebugSpinLock, nFlg );
		return ( 0 );
	case SYSLOG_ACTION_READ:
	case SYSLOG_ACTION_READ_ALL:
	case SYSLOG_ACTION_READ_CLEAR:
		break;
	default:
		return ( -EINVAL );
	}

	if ( pBuffer == NULL || nLen < 0 )
	{
		return ( -EINVAL );
	}
	if ( nLen == 0 )
	{
		return ( 0 );
	}
	nCount = min( ( uint32 )nLen, KLOG_SIZE );
	pzCopy = kmalloc( nCount, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if ( pzCopy == NULL )
	{
		return ( -ENOMEM );
	}
	nFlg = spinlock_disable( &g_sDebugSpinLock );
	if ( nType == SYSLOG_ACTION_READ )
	{
		nError = klog_wait( &g_nKLogSyslog, &nFlg );
		if ( nError >= 0 )
		{
			nPos = g_nKLogSyslog;
			nCount = min( nCount, g_nKLogEnd - nPos );
			g_nKLogSyslog += nCount;
		}
	}
	else
	{
		nCount = min( nCount, g_nKLogEnd - klog_from( g_nKLogClear ) );
		nPos = g_nKLogEnd - nCount;	/* the newest that fits */
		if ( nType == SYSLOG_ACTION_READ_CLEAR )
		{
			g_nKLogClear = g_nKLogEnd;
		}
	}
	if ( nError >= 0 )
	{
		klog_copy( nPos, pzCopy, nCount );
	}
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
	if ( nError >= 0 )
	{
		nError = ( memcpy_to_user( pBuffer, pzCopy, nCount ) < 0 ) ? -EFAULT : ( int )nCount;
	}
	kfree( pzCopy );
	return ( nError );
}

static void receive_serial_data( void )
{
	static DBPacketHdr_s psHdr;
	static int nState = 0;
	static char anBuffer[16];
	static int nCurPos = 0;
	static int nCRC = 0;
	uint8 nChar;
	int nFlg = spinlock_disable( &g_sDebugSpinLock );

	if ( g_bPlainTextDebug )
	{
		while ( read_serial( (char*)&nChar, 1 ) == 1 )
		{
			// Convert telnet <CR><NUL> to <CR><LF>
			if ( nChar == '\0' )
			{
				nChar = '\n';
			}
			write_serial( (char*)&nChar, 1, false );
			write_buffer( &g_asBuffers[1], &nChar, 1 );
		}
	}
	else
	{
		while ( read_serial( (char*)&nChar, 1 ) == 1 )
		{
			switch ( nState )
			{
			case 0:
				if ( nChar == 0xde )
					nState = 1;
				break;
			case 1:
				if ( nChar == 0xad )
				{
					nState = 2;
				}
				else
				{
					nState = 0;
				}
				break;
			case 2:
				if ( nChar == 0xba )
				{
					nState = 3;
				}
				else
				{
					nState = 0;
				}
				break;
			case 3:
				if ( nChar == 0xbe )
				{
					nState = 4;
					nCurPos = 0;
				}
				else
				{
					nState = 0;
				}
				break;
			case 4:
				anBuffer[nCurPos++] = nChar;
				if ( nCurPos >= 4 )
				{
					psHdr.dp_nCRC = *( ( int * )( anBuffer ) );
					nCurPos = 0;
					nState = 5;
				}
				break;
			case 5:
				anBuffer[nCurPos++] = nChar;
				if ( nCurPos >= 4 )
				{
					psHdr.dp_nPort = *( ( int * )( anBuffer ) );
					nCurPos = 0;

					if ( psHdr.dp_nPort >= 0 && psHdr.dp_nPort <= DB_PORT_COUNT / 2 )
					{
						nState = 6;
					}
					else
					{
						nState = 0;	// Invalid port number
					}
				}
				break;
			case 6:
				anBuffer[nCurPos++] = nChar;
				if ( nCurPos >= 4 )
				{
					psHdr.dp_nSize = *( ( int * )( anBuffer ) );
					nCurPos = 0;
					nCRC = 0;

					if ( psHdr.dp_nSize > 0 && psHdr.dp_nSize <= DB_PACKET_SIZE )
					{
						nState = 7;
					}
					else
					{
						nState = 0;	// Invalid packet size
					}
				}
				break;
			case 7:
				psHdr.dp_anBuffer[nCurPos++] = nChar;
				if ( nCurPos <= psHdr.dp_nSize )
				{
					nCRC += ( char )nChar;
				}

				if ( nCurPos >= psHdr.dp_nSize )
				{
					if ( psHdr.dp_nCRC == nCRC )
					{
						nState = 0;
						add_buffer( &psHdr );
					}
					else
					{
						nState = 0;	// Wrong CRC number.
					}
					nCurPos = 0;
				}
				break;
			case 8:
				if ( ( nCurPos == 0 && nChar == 0xde ) || ( nCurPos == 1 && nChar == 0xad ) || ( nCurPos == 2 && nChar == 0xbe ) || ( nCurPos == 3 && nChar == 0xef ) || 1 )
				{
					if ( nCurPos == 3 )
					{
						add_buffer( &psHdr );

						nState = 0;
					}
					nCurPos++;
				}
				else
				{
					nState = 0;
				}
				break;
			}
		}
	}
	spinunlock_enable( &g_sDebugSpinLock, nFlg );
}

static int com2_irq( int nIrqNum, void *pData, SysCallRegs_s * psRegs )
{
	ser_in( UART_LSR );	// Line status (LSR)
	ser_in( UART_IIR );	// Check interrupt type (IIR)
	ser_in( UART_MSR );	// Check modem status (MSR)

	receive_serial_data();
	return ( 0 );
}

int register_debug_cmd( const char *pzName, const char *pzDesc, dbg_fnc *pFunc )
{
	DbgCmd_s *psCmd;

	psCmd = kmalloc( sizeof( DbgCmd_s ), MEMF_KERNEL | MEMF_OKTOFAIL );

	if ( NULL == psCmd )
	{
		printk( "PANIC : register_debug_cmd() out of memory\n" );
		return ( -ENOMEM );
	}

	strcpy( psCmd->zName, pzName );
	strcpy( psCmd->zDesc, pzDesc );
	psCmd->pFunc = pFunc;

	psCmd->psNext = g_psCommands;
	g_psCommands = psCmd;
	return ( 0 );
}

static dbg_fnc *find_command( const char *pzName )
{
	DbgCmd_s *psCmd;

	for ( psCmd = g_psCommands; NULL != psCmd; psCmd = psCmd->psNext )
	{
		if ( strcmp( pzName, psCmd->zName ) == 0 )
		{
			return ( psCmd->pFunc );
		}
	}
	return ( NULL );
}



static void parse_command( char *pzBuffer )
{
	static char *argv[256];
	int argc = 0;
	int nStart = 0;
	int i;

	for ( i = 0; pzBuffer[i] != '\0'; ++i )
	{
		if ( isspace( pzBuffer[i] ) )
		{
			pzBuffer[i] = '\0';
			argv[argc++] = &pzBuffer[nStart];
			if ( argc >= 255 )
			{
				break;
			}
			while ( isspace( pzBuffer[i] ) )
				i++;
			nStart = i + 1;
		}
	}
	if ( i > 0 )
	{
		argv[argc++] = &pzBuffer[nStart];
	}

	if ( argc > 0 )
	{
		dbg_fnc *pFunc = find_command( argv[0] );

		if ( NULL != pFunc )
		{
			pFunc( argc, argv );
		}
		else
		{
			dbprintf( DBP_DEBUGGER, "Error: unknown command '%s'\n", argv[0] );
		}
	}
}

static void dbg_help( int argc, char **argv )
{
	DbgCmd_s *psCmd;

	for ( psCmd = g_psCommands; NULL != psCmd; psCmd = psCmd->psNext )
	{
		dbprintf( DBP_DEBUGGER, "%-30s - %s\n", psCmd->zName, psCmd->zDesc );
	}
}

static void dbg_echo( int argc, char **argv )
{
	int i;

	for ( i = 0; i < argc; ++i )
	{
		dbprintf( DBP_DEBUGGER, "%s\n", argv[i] );
	}
}

static void dbg_toggle_plain_text( int argc, char **argv )
{
	g_bPlainTextDebug = !g_bPlainTextDebug;
	dbprintf( DBP_DEBUGGER, "Plain-text debugging is no %s\n", ( g_bPlainTextDebug ) ? "enabled" : "disabled" );
}

static char *get_suff( int *pnSize )
{
	if ( *pnSize > 1024 * 1024 )
	{
		*pnSize /= 1024 * 1024;
		return ( "Mb" );
	}
	else if ( *pnSize > 1024 )
	{
		*pnSize /= 1024;
		return ( "Kb" );
	}
	else
	{
		return ( "bytes" );
	}
}

static void dbg_dump_mem( int argc, char **argv )
{
	SwapInfo_s sSwapInfo;
	int vFreeRAM = ( atomic_read( &g_sSysBase.ex_nFreePageCount ) * PAGE_SIZE );
	int vKMem = atomic_read( &g_sSysBase.ex_nKernelMemSize );
	int vKMemPages = ( atomic_read( &g_sSysBase.ex_nKernelMemPages ) * PAGE_SIZE );
	int vTotSwap;
	int vFreeSwap;

	const char *pzRamSuff;
	const char *pzTSwpSuff;
	const char *pzFSwpSuff;
	const char *pzKMemSuff;
	const char *pzKMemPagesSuff;

	get_swap_info( &sSwapInfo );

	vTotSwap = sSwapInfo.si_nTotSize;
	vFreeSwap = sSwapInfo.si_nFreeSize;

	pzTSwpSuff = get_suff( &vTotSwap );
	pzFSwpSuff = get_suff( &vFreeSwap );
	pzKMemSuff = get_suff( &vKMem );
	pzKMemPagesSuff = get_suff( &vKMemPages );

	pzRamSuff = get_suff( &vFreeRAM );
	dbprintf( DBP_DEBUGGER, "Free RAM: %d%s Tot SWP: %d%s Free SWP: %d%s PGIN: %d PGOUT: %d\n", vFreeRAM, pzRamSuff, vTotSwap, pzTSwpSuff, vFreeSwap, pzFSwpSuff, sSwapInfo.si_nPageIn, sSwapInfo.si_nPageOut );
	dbprintf( DBP_DEBUGGER, "Kernel MEM: %d%s Alloc KMem: %d%s\n", vKMem, pzKMemSuff, vKMemPages, pzKMemPagesSuff );
}

static void dbg_reboot( int argc, char **argv )
{
	dbprintf( DBP_DEBUGGER, "Rebooting...\n" );
	reboot();
}

static void dbg_reset( int argc, char **argv )
{
	dbprintf( DBP_DEBUGGER, "Reset...\n" );
	hard_reset();
}

/** The kernel debugger after a panic: with the other processors stopped
 *  and interrupts off, no thread runs, so this reads the serial port
 *  itself and runs each line's command. A command may wait for a lock that
 *  a stopped processor holds. Only the plain-text protocol is read; without
 *  it, or without a debug port, the processor halts.
 *****************************************************************************/
void debug_panic_loop( void )
{
	static char zLine[256];
	int nLen = 0;

	/* a stopped processor may have held it */
	spinlock_init( &g_sDebugSpinLock, "dbg_slock" );
	if ( g_nDebugPort == 0 || !g_bPlainTextDebug )
	{
		for ( ;; )
			__asm__ volatile ( "hlt" );
	}
	dbprintf( DBP_DEBUGGER, "dbg>" );
	for ( ;; )
	{
		char nChar;

		if ( read_serial( &nChar, 1 ) != 1 )
		{
			__asm__ volatile ( "pause" );
			continue;
		}
		/* telnet's <CR><NUL> */
		if ( nChar == '\0' )
			nChar = '\n';
		if ( nChar == 0x08 )
		{
			if ( nLen > 0 )
				nLen--;
			continue;
		}
		write_serial( &nChar, 1, false );
		if ( nChar == '\r' || nChar == '\n' )
		{
			if ( nLen > 0 )
			{
				zLine[nLen] = '\0';
				parse_command( zLine );
				nLen = 0;
			}
			dbprintf( DBP_DEBUGGER, "dbg>" );
		}
		else if ( nLen < ( int )sizeof( zLine ) - 1 )
		{
			zLine[nLen++] = nChar;
		}
	}
}

static int debugger_thread( void *pData )
{
	static char pzBuffer[4096];
	int nTotSize = 0;

	dbprintf( DBP_DEBUGGER, "dbg>" );
	for ( ;; )
	{
		int nSize;

		nSize = sys_debug_read( 1, &pzBuffer[nTotSize], 4096 - nTotSize );

		if ( nSize > 0 )
		{
			int i;

			for ( i = nTotSize; i < nTotSize + nSize; ++i )
			{
				if ( pzBuffer[i] == 0x08 )
				{
					if ( i == 0 )
					{
						memmove( pzBuffer, pzBuffer + 1, nTotSize + nSize - 1 );
						i -= 1;
						nSize -= 1;
						continue;
					}
					else
					{
						memmove( pzBuffer + i - 1, pzBuffer + i + 1, nTotSize + nSize - i - 1 );

						i -= 2;
						nSize -= 2;
						continue;
					}
				}
				if ( pzBuffer[i] == '\r' || pzBuffer[i] == '\n' )
				{
					pzBuffer[i] = '\0';

					parse_command( pzBuffer );
					dbprintf( DBP_DEBUGGER, "dbg>" );

					// handle <CR><LF>
					if ( i + 1 < nTotSize + nSize && ( pzBuffer[i+1] == '\n' ) )
					{
						i++;
					}

					memmove( pzBuffer, pzBuffer + i + 1, nTotSize + nSize - i - 1 );
					nTotSize -= i + 1;
					i = -1;
				}
			}
			nTotSize += nSize;
		}
		snooze( 10000 );
	}
	return( 0 );
}

void set_debug_port_params( int nBaudRate, int nPort, bool bPlainTextDebug )
{
	uint32 nFlg = spinlock_disable( &g_sDebugSpinLock );

	if ( nBaudRate == 0 || nPort != g_nDebugPort )
	{
		if ( g_nIRQHandle != -1 )
		{
			ser_out( UART_IER, 0 );	// receive irq disabled
			release_irq( g_nPortIRQ, g_nIRQHandle );
			g_nIRQHandle = -1;
		}
	}
	if ( nPort == 1 )
	{
		g_nPortBase = 0x3f8;
		g_nPortIRQ = 4;
	}
	else
	{
		g_nPortBase = 0x2f8;
		g_nPortIRQ = 3;
	}

	if ( nBaudRate > 0 )
	{
		uint nDivisor = 115200 / nBaudRate;

		if ( g_bInitialized && g_nIRQHandle == -1 )
		{
			g_nIRQHandle = request_irq( g_nPortIRQ, com2_irq, NULL, 0, "com2_device", NULL );
			ser_out( UART_IER, UART_IER_RDI );	// receive irq enabled
		}

		ser_out( UART_LCR, UART_LCR_DLAB | UART_LCR_WLEN8 );	// Set UART_LCR_DLAB to enable baud rate divisors

		ser_out( UART_DLL, nDivisor & 0xff );	// Baud rate divisor LSB
		ser_out( UART_DLM, nDivisor >> 8 );	// Baud rate divisor MSB

		ser_out( UART_LCR, UART_LCR_WLEN8 );	// Clr UART_LCR_DLAB to disable baud rate divisors


		// Enable FIFO, IRQ when 8 bytes received
		ser_out( UART_FCR, UART_FCR_ENABLE_FIFO | UART_FCR6_R_TRIGGER_24 );
		ser_out( UART_IER, 0 );	// disable irq

		ser_out( UART_MCR, UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT1 | UART_MCR_OUT2 );

		// Clear interrupt registers
		ser_in( UART_LSR );	// Line status (LSR)
		ser_in( UART_RX );
		ser_in( UART_IIR );	// Check interrupt type (IIR)
		ser_in( UART_MSR );	// Check modem status (MSR)
	}
	g_nDebugPort = nPort;
	g_nDebugBaudRate = nBaudRate;
	g_bPlainTextDebug = bPlainTextDebug;

	spinunlock_enable( &g_sDebugSpinLock, nFlg );
}

static void dbg_port( int argc, char **argv )
{
	if ( argc == 1 )
	{
		dbprintf( DBP_DEBUGGER, "Current debug serial port: %d\n", g_nDebugPort );
	}
	else if ( argc == 2 )
	{
		int nPort = atol( argv[1] );

		if ( nPort == 1 || nPort == 2 )
		{
			dbprintf( DBP_DEBUGGER, "Set serial port to: %d\n", nPort );
			if ( nPort != g_nDebugPort )
			{
				set_debug_port_params( g_nDebugBaudRate, nPort, g_bPlainTextDebug );
			}
			else
			{
				dbprintf( DBP_DEBUGGER, "Error: Invalid port number %d\n", nPort );
			}
		}
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Invalid argument count\n" );
	}
}

static void dbg_speed( int argc, char **argv )
{
	if ( argc == 1 )
	{
		dbprintf( DBP_DEBUGGER, "Current debug baudrate: %d\n", g_nDebugBaudRate );
	}
	else if ( argc == 2 )
	{
		int nBaudRate = atol( argv[1] );

		dbprintf( DBP_DEBUGGER, "Set serial baudrate: %d\n", nBaudRate );
		if ( nBaudRate != g_nDebugBaudRate )
		{
			set_debug_port_params( nBaudRate, g_nDebugPort, g_bPlainTextDebug );
		}
	}
	else
	{
		dbprintf( DBP_DEBUGGER, "Invalid argument count\n" );
	}
}

void init_debugger_locks()
{
	for( int i = 0; i < DB_PORT_COUNT; i++ )
		g_asBuffers[i].lb_hReadWait = create_semaphore( "debug_read_wait", 0, 0 );
}

void init_debugger( int nBaudRate, int nPort )
{
	thread_id hThread = spawn_kernel_thread( "debugger", debugger_thread, 200, 0, NULL );

	g_bInitialized = true;

	if ( g_nDebugBaudRate > 0 )
	{
		g_nIRQHandle = request_irq( g_nPortIRQ, com2_irq, NULL, 0, "com2_device", NULL );
		ser_out( UART_IER, UART_IER_RDI );	// receive irq enabled
	}


	register_debug_cmd( "help", "print this list", dbg_help );
	register_debug_cmd( "dbport", "set/get the debug serial port", dbg_port );
	register_debug_cmd( "dbspeed", "set/get the debug serial baudrate", dbg_speed );
	register_debug_cmd( "mem", "print information about memory usage", dbg_dump_mem );
	register_debug_cmd( "toggle_plain", "Toggle between plain ascii and packet based serial output", dbg_toggle_plain_text );
	register_debug_cmd( "echo", "print all it's arguments to the debug terminal", dbg_echo );
	register_debug_cmd( "reboot", "Shut down the computer", dbg_reboot );
	register_debug_cmd( "reset", "Shut down the computer without flushing the disk-cache", dbg_reset );

	wakeup_thread( hThread, false );
}
