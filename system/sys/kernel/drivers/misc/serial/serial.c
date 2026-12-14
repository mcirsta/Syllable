#include <posix/errno.h>
#include <posix/ioctls.h>
#include <posix/termios.h>
#include <posix/fcntl.h>

#include <kernel/string.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/isa_io.h>
#include <kernel/areas.h>
#include <kernel/semaphore.h>
#include <kernel/spinlock.h>
#include <kernel/irq.h>
#include <kernel/threads.h>
#include <kernel/schedule.h>
#include <kernel/tty.h>

#include "serial_reg.h"

#include <macros.h>

static SpinLock_s g_sSPinLock = INIT_SPIN_LOCK( "ser_slock" );

#define RECV_BUF_SIZE 4096

static int g_nIRQHandle;

/*
 * Each port is a terminal (kernel/tty.h). The interrupt puts what arrives
 * into sp_anReceiveBuffer; a thread passes it on to the terminal, which may
 * wait and send signals and so cannot be called from the interrupt.
 * Programs read from the terminal, and what they write comes back from it
 * through ser_tty_write().
 */

typedef struct
{
    Tty_s*	 sp_psTty;
    int	 	 sp_nPortBase;
    int	 	 sp_nBaudRate;
    int	 	 sp_nRecvInPos;
    int	 	 sp_nRecvOutPos;
    int	 	 sp_nRecvSize;	// Number of bytes in sp_anReceiveBuffer
    char	 sp_anReceiveBuffer[RECV_BUF_SIZE];
    int	 	 sp_nDevNode;
    char	 sp_zName[128];
    uint32 	 sp_nMCR;
    int		 sp_nOpenCount;
} SerPort_s;

#define NUM_PORTS 2

static SerPort_s g_asPorts[NUM_PORTS];

static sem_id	 g_hOpenMutex;		// sp_nOpenCount
static sem_id	 g_hRecvWaitQueue;	// the input thread waits here
static sem_id	 g_hStartQueue;		// writers wait here while the stop key holds the output
static thread_id g_hInputThread;
static bool	 g_bRunInputThread;

#define ser_out( port, reg, val ) isa_writeb( (port)->sp_nPortBase + (reg), (val) )
#define ser_in( port, reg )       isa_readb( (port)->sp_nPortBase + (reg) )

/*****************************************************************************
 * NAME:
 * DESC:
 *	Works out the speed and the line control register for the control
 *	modes. Returns an error for a speed the port does not have.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_decode_line( const struct termios* psTermios, int* pnBaudRate, uint8* pnLCR )
{
    switch( psTermios->c_cflag & CBAUD )
    {
	case B0:	*pnBaudRate = 0;	break;
	case B50:	*pnBaudRate = 50;	break;
	case B75:	*pnBaudRate = 75;	break;
	case B110:	*pnBaudRate = 110;	break;
	case B134:	*pnBaudRate = 134;	break;
	case B150:	*pnBaudRate = 150;	break;
	case B200:	*pnBaudRate = 200;	break;
	case B300:	*pnBaudRate = 300;	break;
	case B600:	*pnBaudRate = 600;	break;
	case B1200:	*pnBaudRate = 1200;	break;
	case B1800:	*pnBaudRate = 1800;	break;
	case B2400:	*pnBaudRate = 2400;	break;
	case B4800:	*pnBaudRate = 4800;	break;
	case B9600:	*pnBaudRate = 9600;	break;
	case B19200:	*pnBaudRate = 19200;	break;
	case B38400:	*pnBaudRate = 38400;	break;
	case B57600:	*pnBaudRate = 57600;	break;
	case B115200:	*pnBaudRate = 115200;	break;
	default:
	    printk( "serial: invalid baudrate %08x\n", psTermios->c_cflag & CBAUD );
	    return( -EINVAL );
    }
    switch( psTermios->c_cflag & CSIZE )
    {
	case CS5:	*pnLCR = UART_LCR_WLEN5;	break;
	case CS6:	*pnLCR = UART_LCR_WLEN6;	break;
	case CS7:	*pnLCR = UART_LCR_WLEN7;	break;
	default:	*pnLCR = UART_LCR_WLEN8;	break;
    }
    if ( psTermios->c_cflag & CSTOPB ) {
	*pnLCR |= UART_LCR_STOP;
    }
    if ( psTermios->c_cflag & PARENB ) {
	*pnLCR |= UART_LCR_PARITY;
	if ( ( psTermios->c_cflag & PARODD ) == 0 ) {
	    *pnLCR |= UART_LCR_EPAR;
	}
    }
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The terminal's modes are about to change. The port is programmed
 *	only while it is open: until then it may be the kernel's debug port.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_set_termios( void* pData, const struct termios* psTermios )
{
    SerPort_s* psPort = pData;
    int	       nBaudRate;
    uint8      nLCR;
    uint32     nFlg;
    int	       nError;

    nError = ser_decode_line( psTermios, &nBaudRate, &nLCR );
    if ( nError < 0 ) {
	return( nError );
    }
    psPort->sp_nBaudRate = nBaudRate;
    if ( psPort->sp_nOpenCount == 0 ) {
	return( 0 );
    }
    nFlg = spinlock_disable( &g_sSPinLock );
    if ( nBaudRate > 0 ) {
	uint nDivisor = 115200 / nBaudRate;
	ser_out( psPort, UART_LCR, UART_LCR_DLAB | nLCR ); // Set UART_LCR_DLAB to enable baud rate divisors
	ser_out( psPort, UART_DLL, nDivisor & 0xff ); // Baud rate divisor LSB
	ser_out( psPort, UART_DLM, nDivisor >> 8  ); // Baud rate divisor MSB
    }
    ser_out( psPort, UART_LCR, nLCR ); // Clr UART_LCR_DLAB to disable baud rate divisors
    spinunlock_enable( &g_sSPinLock, nFlg );
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The port can be open more than once. The cookie of an open file is
 *	its flags.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t ser_open( void* pNode, uint32 nFlags, void **pCookie )
{
    SerPort_s*	   psPort = pNode;
    struct termios sTermios;
    uint32	   nFlg;

    *pCookie = (void*)nFlags;

    LOCK( g_hOpenMutex );
    if ( psPort->sp_nOpenCount++ > 0 ) {
	UNLOCK( g_hOpenMutex );
	return( 0 );
    }
    psPort->sp_nMCR = 0x0f;

      // Nothing that arrived while the port was closed
    nFlg = spinlock_disable( &g_sSPinLock );
    psPort->sp_nRecvInPos  = 0;
    psPort->sp_nRecvOutPos = 0;
    psPort->sp_nRecvSize   = 0;
    spinunlock_enable( &g_sSPinLock, nFlg );
    tty_ioctl( psPort->sp_psTty, TCFLSH, (void*)TCIFLUSH, true );

      // Speed and character format
    tty_ioctl( psPort->sp_psTty, TCGETA, &sTermios, true );
    ser_set_termios( psPort, &sTermios );

    nFlg = spinlock_disable( &g_sSPinLock );

    ser_out( psPort, UART_FCR, 0 ); // No FIFO
    ser_out( psPort, UART_IER, UART_IER_RDI ); // receive irq enabled

    ser_out( psPort, UART_MCR, psPort->sp_nMCR );

      // Clear interrupt registers
    ser_in( psPort, UART_LSR );  // Line status (LSR)
    ser_in( psPort, UART_RX );
    ser_in( psPort, UART_IIR );  // Check interrupt type (IIR)
    ser_in( psPort, UART_MSR );  // Check modem status (MSR)

    spinunlock_enable( &g_sSPinLock, nFlg );
    UNLOCK( g_hOpenMutex );
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The last close puts the modes back to what they are for a port
 *	that nobody has set up: no editing, no echo, no signals.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void ser_reset_termios( SerPort_s* psPort )
{
    struct termios sTermios;

    tty_ioctl( psPort->sp_psTty, TCGETA, &sTermios, true );
    sTermios.c_iflag = 0;
    sTermios.c_oflag = 0;
    sTermios.c_lflag = 0;
    sTermios.c_cflag = B1200 | CS7 | CSTOPB | CREAD | CLOCAL;
    tty_ioctl( psPort->sp_psTty, TCSETA, &sTermios, true );
}

static status_t ser_close( void* pNode, void* pCookie )
{
    SerPort_s* psPort = pNode;
    uint32     nFlg;

    LOCK( g_hOpenMutex );
    if ( --psPort->sp_nOpenCount == 0 ) {
	nFlg = spinlock_disable( &g_sSPinLock );
	ser_out( psPort, UART_IER, 0 );
	spinunlock_enable( &g_sSPinLock, nFlg );
	ser_reset_termios( psPort );
    }
    UNLOCK( g_hOpenMutex );
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * 	get_lsr_info - get line status register info
 * DESC:
 *	Let user call ioctl() to get info when the UART physically
 * 	is emptied.  On bus types like RS485, the transmitter must
 * 	release the bus after transmitting. This must be done when
 * 	the transmit shift register is empty, not be done when the
 * 	transmit holding register is empty.  This functionality
 * 	allows an RS485 driver to be written in user space. 
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int get_lsr_info( SerPort_s* psPort, uint32* value, bool bFromKernel )
{
    uint8  status;
    uint32 result;
    uint32 flags;

    flags = spinlock_disable( &g_sSPinLock );
    status = ser_in( psPort, UART_LSR );
    spinunlock_enable( &g_sSPinLock, flags );
    result = ((status & UART_LSR_TEMT) ? TIOCSER_TEMT : 0);

    if ( bFromKernel ) {
	*value = result;
	return( 0 );
    } else {
	return( memcpy_to_user( value, &result, sizeof(uint32) ) );
    }
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int set_modem_info( SerPort_s* psPort, int cmd, uint32* value, bool bFromKernel )
{
    int error;
    unsigned int arg;
    unsigned long flags;

    if ( bFromKernel ) {
	arg = *value;
	error = 0;
    } else {
	error = memcpy_from_user( &arg, value, sizeof(uint32) );
    }
    if (error)
	return error;
  
    switch (cmd) {
	case TIOCMBIS: 
	    if (arg & TIOCM_RTS)
		psPort->sp_nMCR |= UART_MCR_RTS;
	    if (arg & TIOCM_DTR)
		psPort->sp_nMCR |= UART_MCR_DTR;
#ifdef TIOCM_OUT1
	    if (arg & TIOCM_OUT1)
		psPort->sp_nMCR |= UART_MCR_OUT1;
	    if (arg & TIOCM_OUT2)
		psPort->sp_nMCR |= UART_MCR_OUT2;
#endif
	    break;
	case TIOCMBIC:
	    if (arg & TIOCM_RTS)
		psPort->sp_nMCR &= ~UART_MCR_RTS;
	    if (arg & TIOCM_DTR)
		psPort->sp_nMCR &= ~UART_MCR_DTR;
#ifdef TIOCM_OUT1
	    if (arg & TIOCM_OUT1)
		psPort->sp_nMCR &= ~UART_MCR_OUT1;
	    if (arg & TIOCM_OUT2)
		psPort->sp_nMCR &= ~UART_MCR_OUT2;
#endif
	    break;
	case TIOCMSET:
	    psPort->sp_nMCR = ((psPort->sp_nMCR & ~(UART_MCR_RTS |
#ifdef TIOCM_OUT1
						    UART_MCR_OUT1 |UART_MCR_OUT2 |
#endif
						    UART_MCR_DTR)) | ((arg & TIOCM_RTS) ? UART_MCR_RTS : 0)
#ifdef TIOCM_OUT1
			       | ((arg & TIOCM_OUT1) ? UART_MCR_OUT1 : 0)
			       | ((arg & TIOCM_OUT2) ? UART_MCR_OUT2 : 0)
#endif
			       | ((arg & TIOCM_DTR) ? UART_MCR_DTR : 0));
	    break;
	default:
	    return -EINVAL;
    }
    flags = spinlock_disable( &g_sSPinLock );
    ser_out( psPort, UART_MCR, psPort->sp_nMCR );
    spinunlock_enable( &g_sSPinLock, flags );
    return 0;
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int get_modem_info( SerPort_s* psPort, uint32* value, bool bFromKernel )
{
    uint8 control, status;
    uint32 result;
    uint32 flags;

    control = psPort->sp_nMCR;

    flags = spinlock_disable( &g_sSPinLock );
    status = ser_in( psPort, UART_MSR );
    spinunlock_enable( &g_sSPinLock, flags );
  
    result =  ((control & UART_MCR_RTS) ? TIOCM_RTS : 0)
	| ((control & UART_MCR_DTR) ? TIOCM_DTR : 0)
#ifdef TIOCM_OUT1
	| ((control & UART_MCR_OUT1) ? TIOCM_OUT1 : 0)
	| ((control & UART_MCR_OUT2) ? TIOCM_OUT2 : 0)
#endif
	| ((status  & UART_MSR_DCD) ? TIOCM_CAR : 0)
	| ((status  & UART_MSR_RI) ? TIOCM_RNG : 0)
	| ((status  & UART_MSR_DSR) ? TIOCM_DSR : 0)
	| ((status  & UART_MSR_CTS) ? TIOCM_CTS : 0);

    if ( bFromKernel ) {
	*value = result;
	return( 0 );
    } else {
	return( memcpy_to_user( value, &result, sizeof(uint32) ) );
    }
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static status_t ser_ioctl( void* pNode, void* pCookie, uint32 nCommand, void* pArgs, bool bFromKernel )
{
    SerPort_s* psPort = pNode;
    int	       nError;

    nError = tty_ioctl( psPort->sp_psTty, nCommand, pArgs, bFromKernel );
    if ( nError != -ENOIOCTLCMD ) {
	return( nError );
    }

    switch( nCommand )
    {
	case TIOCMGET:
	    return( get_modem_info( psPort, pArgs, bFromKernel ) );
	case TIOCMBIS:
	case TIOCMBIC:
	case TIOCMSET:
	    return( set_modem_info( psPort, nCommand, pArgs, bFromKernel ) );
	case TIOCSERGETLSR: /* Get line status register */
	    return( get_lsr_info( psPort, (uint32*)pArgs, bFromKernel ) );
	default:
	    printk( "ser_ioctl() invalid command %ld\n", nCommand );
	    return( -EINVAL );
    }
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int  ser_read( void* pNode, void* pCookie, off_t nPosition, void* pBuffer, size_t nSize )
{
    SerPort_s* psPort = pNode;

    return( tty_read( psPort->sp_psTty, pBuffer, nSize, (uint32)pCookie ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int  ser_write( void* pNode, void* pCookie, off_t nPosition, const void* pBuffer, size_t nSize )
{
    SerPort_s* psPort = pNode;

    return( tty_write( psPort->sp_psTty, pBuffer, nSize, (uint32)pCookie ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Output is sent as it comes, so a write never has to wait for space.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_add_select_req( void* pNode, void* pCookie, SelectRequest_s* psRequest )
{
    SerPort_s* psPort = pNode;

    if ( psRequest->sr_nMode == SELECT_READ ) {
	tty_add_read_select( psPort->sp_psTty, psRequest );
    } else if ( psRequest->sr_nMode == SELECT_WRITE ) {
	psRequest->sr_bReady = true;
	unlock_semaphore( psRequest->sr_hSema );
    }
    return( 0 );
}

static int ser_rem_select_req( void* pNode, void* pCookie, SelectRequest_s* psRequest )
{
    SerPort_s* psPort = pNode;

    if ( psRequest->sr_nMode == SELECT_READ ) {
	tty_rem_read_select( psPort->sp_psTty, psRequest );
    }
    return( 0 );
}

DeviceOperations_s g_sOperations = {
    ser_open,
    ser_close,
    ser_ioctl,
    ser_read,
    ser_write,
    NULL,	/* readv */
    NULL,	/* writev */
    ser_add_select_req,
    ser_rem_select_req
};

/*****************************************************************************
 * NAME:
 * DESC:
 *	Sends the output of the terminal. While the stop key holds the
 *	output it waits for the start key, or refuses with O_NONBLOCK.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_tty_write( void* pData, const char* pzBuf, size_t nLen, int nFlags )
{
    SerPort_s* psPort = pData;
    uint32     nFlg;
    int	       nError;
    int	       i;

again:
    nFlg = spinlock_disable( &g_sSPinLock );

    if ( tty_output_stopped( psPort->sp_psTty ) ) {
	if ( nFlags & O_NONBLOCK ) {
	    nError = -EWOULDBLOCK;
	} else {
	    nError = spinunlock_and_suspend( g_hStartQueue, &g_sSPinLock, nFlg, INFINITE_TIMEOUT );
	}
	if ( nError < 0 ) {
	    /* spinunlock_and_suspend() let go of the lock on every path */
	    return( nError );
	}
	goto again;
    }
    for ( i = 0 ; i < nLen ; ++i ) {
	while( (ser_in( psPort, UART_LSR ) & 0x40) == 0 )
	      /*** EMPTY ***/;
	ser_out( psPort, UART_TX, pzBuf[i] );
    }
    spinunlock_enable( &g_sSPinLock, nFlg );
    return( nLen );
}

static void ser_tty_start( void* pData )
{
    uint32 nFlg;

    nFlg = spinlock_disable( &g_sSPinLock );
    wakeup_sem( g_hStartQueue, true );
    spinunlock_enable( &g_sSPinLock, nFlg );
}

static const TtyOperations_s g_sTtyOperations = {
    ser_tty_write,
    ser_tty_start,
    ser_set_termios
};

/*****************************************************************************
 * NAME:
 * DESC:
 *	The thread that takes what the interrupt received to the terminals.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_input_thread( void* pData )
{
    while ( g_bRunInputThread ) {
	SerPort_s* psPort = NULL;
	char	   anBuffer[64];
	int	   nBytes = 0;
	uint32	   nFlg;
	int	   i;

	nFlg = spinlock_disable( &g_sSPinLock );
	for ( i = 0 ; i < NUM_PORTS ; ++i ) {
	    if ( g_asPorts[i].sp_nRecvSize > 0 ) {
		psPort = &g_asPorts[i];
		break;
	    }
	}
	if ( psPort == NULL ) {
	    int nError = spinunlock_and_suspend( g_hRecvWaitQueue, &g_sSPinLock, nFlg, INFINITE_TIMEOUT );
	    if ( nError < 0 && nError != -EINTR ) {
		/* spinunlock_and_suspend() let go of the lock on every path */
		break;
	    }
	    continue;
	}
	while( psPort->sp_nRecvSize > 0 && nBytes < sizeof( anBuffer ) ) {
	    anBuffer[nBytes++] = psPort->sp_anReceiveBuffer[psPort->sp_nRecvOutPos++ % RECV_BUF_SIZE ];
	    psPort->sp_nRecvSize--;
	}
	spinunlock_enable( &g_sSPinLock, nFlg );

	  // What does not fit into the input queue of the terminal is lost
	tty_input( psPort->sp_psTty, anBuffer, nBytes, O_NONBLOCK );
    }
    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Called from the interrupt, with g_sSPinLock held.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void ser_receive_data( SerPort_s* psPort )
{
    bool bWakeup = false;
    while ( ser_in( psPort, UART_LSR ) & 0x01 ) {
	char nChar = ser_in( psPort, UART_RX );

	if ( psPort->sp_nRecvSize < RECV_BUF_SIZE ) {
	    psPort->sp_anReceiveBuffer[psPort->sp_nRecvInPos++ % RECV_BUF_SIZE ] = nChar;
	    psPort->sp_nRecvSize++;
	    bWakeup = true;
	}
    }
    if ( bWakeup ) {
	wakeup_sem( g_hRecvWaitQueue, false );
    }
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int ser_irq( int nIrqNum, void* pData, SysCallRegs_s* psRegs )
{
    SerPort_s* psPort = pData;

    if ( psPort != &g_asPorts[0] ) {
	printk( "ser_irq(): Bad port\n" );
    }
    spinlock( &g_sSPinLock );
    ser_in( psPort, UART_LSR );  // Line status (LSR)
    ser_in( psPort, UART_IIR );  // Check interrupt type (IIR)
    ser_in( psPort, UART_MSR );  // Check modem status (MSR)

    ser_receive_data( psPort );
    spinunlock( &g_sSPinLock );

    return( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

status_t device_init( int nDeviceID )
{
    int nError;
    int nHandle;
    int i;
    printk( "Serial device: device_init() called\n" );

    strcpy( g_asPorts[0].sp_zName, "com0" );
    g_asPorts[0].sp_nPortBase = 0x3f8;

    strcpy( g_asPorts[1].sp_zName, "com1" );
    g_asPorts[1].sp_nPortBase = 0x2f8;

    g_hOpenMutex     = create_semaphore( "ser_open_mutex", 1, 0 );
    g_hRecvWaitQueue = create_semaphore( "ser_recv_queue", 0, 0 );
    g_hStartQueue    = create_semaphore( "ser_start_queue", 0, 0 );

    for ( i = 0 ; i < NUM_PORTS ; ++i ) {
	g_asPorts[i].sp_nOpenCount = 0;
	g_asPorts[i].sp_psTty = tty_create( &g_sTtyOperations, &g_asPorts[i] );
	if ( g_asPorts[i].sp_psTty == NULL ) {
	    nError = -ENOMEM;
	    goto error1;
	}
	ser_reset_termios( &g_asPorts[i] );
    }

    g_bRunInputThread = true;
    g_hInputThread = spawn_kernel_thread( "ser_input", ser_input_thread, NORMAL_PRIORITY, 0, NULL );
    if ( g_hInputThread < 0 ) {
	nError = g_hInputThread;
	goto error1;
    }
    wakeup_thread( g_hInputThread, false );

    g_nIRQHandle = request_irq( 4, ser_irq, NULL, 0, "ser_device", &g_asPorts[0] );

    if ( g_nIRQHandle < 0 ) {
	printk( "Serial device failed to install IRQ handler\n" );
	nError = g_nIRQHandle;
	goto error2;
    }

  	nHandle = register_device( "", "system" );
  	claim_device( nDeviceID, nHandle, "Serial port 1", DEVICE_PORT );
    g_asPorts[0].sp_nDevNode = create_device_node( nDeviceID, nHandle, "misc/com/1", &g_sOperations, &g_asPorts[0] );
    if ( g_asPorts[0].sp_nDevNode < 0 ) {
	nError = g_asPorts[0].sp_nDevNode;
	printk( "Error: Serial device failet to create device node misc/com/1\n" );
	goto error3;
    }
    set_device_node_tty( g_asPorts[0].sp_nDevNode, g_asPorts[0].sp_psTty );

    nHandle = register_device( "", "system" );
  	claim_device( nDeviceID, nHandle, "Serial port 2", DEVICE_PORT );
    g_asPorts[1].sp_nDevNode = create_device_node( nDeviceID, nHandle, "misc/com/2", &g_sOperations, &g_asPorts[1] );
    if ( g_asPorts[1].sp_nDevNode < 0 ) {
	nError = g_asPorts[1].sp_nDevNode;
	printk( "Error: Serial device failet to create device node misc/com/2\n" );
	goto error4;
    }
    set_device_node_tty( g_asPorts[1].sp_nDevNode, g_asPorts[1].sp_psTty );

    return( 0 );
error4:
    delete_device_node( g_asPorts[0].sp_nDevNode );
error3:
    release_irq( 4, g_nIRQHandle );
error2:
    g_bRunInputThread = false;
    delete_semaphore( g_hRecvWaitQueue );	// ends the wait of the thread
    g_hRecvWaitQueue = -1;
      // A signal ends the wait too: the thread must be gone before the driver is
    while ( sys_wait_for_thread( g_hInputThread ) == -EINTR );
error1:
    for ( i = 0 ; i < NUM_PORTS ; ++i ) {
	if ( g_asPorts[i].sp_psTty != NULL ) {
	    tty_delete( g_asPorts[i].sp_psTty );
	    g_asPorts[i].sp_psTty = NULL;
	}
    }
    delete_semaphore( g_hOpenMutex );
    if ( g_hRecvWaitQueue >= 0 ) {
	delete_semaphore( g_hRecvWaitQueue );
    }
    delete_semaphore( g_hStartQueue );
    return( nError );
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

    printk( "Serial device: device_uninit() called\n" );
    release_irq( 4, g_nIRQHandle );

    g_bRunInputThread = false;
    delete_semaphore( g_hRecvWaitQueue );	// ends the wait of the thread
    while ( sys_wait_for_thread( g_hInputThread ) == -EINTR );

    for ( i = 0 ; i < NUM_PORTS ; ++i ) {
	tty_delete( g_asPorts[i].sp_psTty );
	g_asPorts[i].sp_psTty = NULL;
    }
    delete_semaphore( g_hOpenMutex );
    delete_semaphore( g_hStartQueue );
    return( 0 );
}
