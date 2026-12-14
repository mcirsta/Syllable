/*
 * For usb_queue_test: a USB driver that sends control messages to one
 * device from several threads at once, so that the controller driver gets a
 * message for an endpoint that already has one. The test gives it a
 * keyboard on the UHCI controller, whose driver takes one message per
 * endpoint at a time and keeps the others waiting until the one before is
 * done (drivers/hcd/usb_uhci/usb-uhci.c uhci_start_waiting_urb()). Each
 * message must come back whole; a message that is refused, as all but one
 * were before the waiting list, fails the test. A thread also cancels its
 * messages with a time limit of 0 to 3 ms now and then, so that waiting
 * messages are cancelled too: a packet the controller driver keeps after
 * that is a use of freed memory, which the Debug kernel's KASAN reports.
 * The last line is "usb_queue_test: passed" or "usb_queue_test: N checks
 * failed".
 */

#include <posix/errno.h>
#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/threads.h>
#include <kernel/malloc.h>
#include <kernel/atomic.h>
#include <kernel/string.h>
#include <kernel/usb.h>
#include <atheos/time.h>
#include <macros.h>

#define THREADS		4
#define RUN_TIME	1000000		/* in us */
#define WAIT_TIME	10000000	/* for the device, in us */
#define TIME_LIMIT	1000000		/* for a message that must be answered, in us */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "usb_queue_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static USB_bus_s *g_psBus;
static USB_driver_s *g_psDriver;
static USB_device_s *g_psDevice;
static atomic_t g_nDevices = ATOMIC_INIT( 0 );
static atomic_t g_nDone = ATOMIC_INIT( 0 );	/* threads */
static atomic_t g_nAnswered = ATOMIC_INIT( 0 );
static atomic_t g_nRefused = ATOMIC_INIT( 0 );	/* with time enough */
static atomic_t g_nCancelled = ATOMIC_INIT( 0 );
static bigtime_t g_nEnd;

/* The device descriptor, 18 bytes: its length, or a negative number */
static int get_descriptor( bigtime_t nTimeOut )
{
	uint8 *pBuffer = kmalloc( 18, MEMF_KERNEL );
	int nLength;

	nLength = g_psBus->control_msg( g_psDevice, usb_rcvctrlpipe( g_psDevice, 0 ), USB_REQ_GET_DESCRIPTOR, USB_DIR_IN, USB_DT_DEVICE << 8, 0, pBuffer, 18, nTimeOut );
	/* The controller driver must be done with it */
	kfree( pBuffer );
	return ( nLength );
}

static int ask( void *pData )
{
	int nThread = ( int )pData;
	int nRound = 0;

	while ( get_system_time() < g_nEnd )
	{
		/* one message in eight is cancelled, likely while it waits */
		if ( ( nRound + nThread ) % 8 == 0 )
		{
			get_descriptor( ( nRound * 37 ) % 3000 );
			atomic_inc( &g_nCancelled );
		}
		else
		{
			bigtime_t nStart = get_system_time();
			int nLength = get_descriptor( TIME_LIMIT );

			if ( nLength == 18 )
			{
				atomic_inc( &g_nAnswered );
			}
			else
			{
				printk( "usb_queue_test: thread %d: %d after %d us\n", nThread, nLength, ( int )( get_system_time() - nStart ) );
				atomic_inc( &g_nRefused );
			}
		}
		nRound++;
	}
	atomic_inc( &g_nDone );
	return ( 0 );
}

/* The newest driver is asked first: a hub is left to the hub driver */
static bool add_device( USB_device_s *psDevice, unsigned int nInterface, void **ppPrivate )
{
	USB_interface_s *psIF = psDevice->psActConfig->psInterface + nInterface;

	if ( nInterface != 0 || psDevice->sDeviceDesc.nDeviceClass == USB_CLASS_HUB || psIF->psSetting[0].nInterfaceClass == USB_CLASS_HUB )
	{
		return ( false );
	}
	if ( atomic_inc_and_read( &g_nDevices ) != 0 )
	{
		return ( false );
	}
	g_psDevice = psDevice;
	return ( true );
}

static void remove_device( USB_device_s *psDevice, void *pPrivate )
{
}

status_t device_init( int nDeviceID )
{
	bigtime_t nWaitEnd = get_system_time() + WAIT_TIME;
	int i;

	g_psBus = get_busmanager( USB_BUS_NAME, USB_BUS_VERSION );
	CHECK( g_psBus != NULL );
	if ( g_psBus == NULL )
	{
		printk( "usb_queue_test: %d checks failed\n", g_nFailed );
		return ( -ENODEV );
	}
	g_psDriver = kmalloc( sizeof( USB_driver_s ), MEMF_KERNEL | MEMF_CLEAR );
	strcpy( g_psDriver->zName, "usb_queue_test" );
	g_psDriver->AddDevice = add_device;
	g_psDriver->RemoveDevice = remove_device;
	g_psBus->add_driver_resistant( g_psDriver );

	while ( atomic_read( &g_nDevices ) == 0 && get_system_time() < nWaitEnd )
	{
		snooze( 10000 );
	}
	CHECK( atomic_read( &g_nDevices ) > 0 );
	if ( atomic_read( &g_nDevices ) == 0 )
	{
		printk( "usb_queue_test: %d checks failed\n", g_nFailed );
		return ( 0 );
	}

	g_nEnd = get_system_time() + RUN_TIME;
	for ( i = 0; i < THREADS; i++ )
	{
		thread_id hThread = spawn_kernel_thread( "usb_queue_test", ask, 0, 0, ( void * )i );

		CHECK( hThread >= 0 );
		wakeup_thread( hThread, false );
	}
	while ( atomic_read( &g_nDone ) < THREADS )
	{
		snooze( 10000 );
	}

	printk( "usb_queue_test: %d answers, %d messages refused, %d cancelled\n", atomic_read( &g_nAnswered ), atomic_read( &g_nRefused ), atomic_read( &g_nCancelled ) );
	CHECK( atomic_read( &g_nRefused ) == 0 );
	CHECK( atomic_read( &g_nAnswered ) > 0 );
	/* it still answers */
	CHECK( get_descriptor( TIME_LIMIT ) == 18 );
	if ( g_nFailed == 0 )
	{
		printk( "usb_queue_test: passed\n" );
	}
	else
	{
		printk( "usb_queue_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
