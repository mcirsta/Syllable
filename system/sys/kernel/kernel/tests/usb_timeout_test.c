/*
 * For usb_timeout_test: a USB driver that asks each device it is given for
 * its device descriptor again and again, with time limits from 0 to 3 ms,
 * so that many messages end at their limit while the controller driver
 * completes them (drivers/bus/usb/usb.c usb_submit_packet_blocked()). The
 * test gives it a device on a controller of each kind, a keyboard on the
 * UHCI, OHCI and xHCI ones and a USB stick on the EHCI one, and the driver
 * starts a thread for each. A message that its device answers before the
 * cancel takes effect still comes back whole, so the test reads the log
 * for the time limits (usb_timeout_test.cmake). A packet or a buffer that
 * is freed while the controller driver still has it is a use of freed
 * memory, which the Debug kernel's KASAN reports. Then each device must
 * still answer a message with time enough. The last line is
 * "usb_timeout_test: passed" or "usb_timeout_test: N checks failed".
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

#define DEVICES		4
#define RUN_TIME	1000000		/* in us */
#define WAIT_TIME	10000000	/* for the devices, in us */

static int g_nFailed;

#define CHECK( bTrue ) \
	do { if ( !( bTrue ) ) { printk( "usb_timeout_test: line %d: not true: %s\n", __LINE__, #bTrue ); g_nFailed++; } } while ( 0 )

static USB_bus_s *g_psBus;
static USB_driver_s *g_psDriver;
static USB_device_s *g_apsDevices[DEVICES];
static atomic_t g_nDevices = ATOMIC_INIT( 0 );
static atomic_t g_nDone = ATOMIC_INIT( 0 );	/* threads */
static atomic_t g_anAnswered[DEVICES];
static atomic_t g_anFailed[DEVICES];
static bigtime_t g_nEnd;

/* The device descriptor, 18 bytes: its length, or a negative number */
static int get_descriptor( USB_device_s *psDevice, bigtime_t nTimeOut )
{
	uint8 *pBuffer = kmalloc( 18, MEMF_KERNEL );
	int nLength;

	nLength = g_psBus->control_msg( psDevice, usb_rcvctrlpipe( psDevice, 0 ), USB_REQ_GET_DESCRIPTOR, USB_DIR_IN, USB_DT_DEVICE << 8, 0, pBuffer, 18, nTimeOut );
	/* The controller driver must be done with it */
	kfree( pBuffer );
	return ( nLength );
}

static int ask( void *pData )
{
	int nDevice = ( int )pData;
	USB_device_s *psDevice = g_apsDevices[nDevice];
	int nRound = 0;

	while ( get_system_time() < g_nEnd )
	{
		if ( get_descriptor( psDevice, ( nRound * 37 ) % 3000 ) == 18 )
		{
			atomic_inc( &g_anAnswered[nDevice] );
		}
		else
		{
			atomic_inc( &g_anFailed[nDevice] );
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
	int nDevice;

	if ( nInterface != 0 || psDevice->sDeviceDesc.nDeviceClass == USB_CLASS_HUB || psIF->psSetting[0].nInterfaceClass == USB_CLASS_HUB )
	{
		return ( false );
	}
	nDevice = atomic_inc_and_read( &g_nDevices );
	if ( nDevice >= DEVICES )
	{
		return ( false );
	}
	g_apsDevices[nDevice] = psDevice;
	return ( true );
}

static void remove_device( USB_device_s *psDevice, void *pPrivate )
{
}

status_t device_init( int nDeviceID )
{
	bigtime_t nWaitEnd = get_system_time() + WAIT_TIME;
	int nDevices;
	int i;

	g_psBus = get_busmanager( USB_BUS_NAME, USB_BUS_VERSION );
	CHECK( g_psBus != NULL );
	if ( g_psBus == NULL )
	{
		printk( "usb_timeout_test: %d checks failed\n", g_nFailed );
		return ( -ENODEV );
	}
	g_psDriver = kmalloc( sizeof( USB_driver_s ), MEMF_KERNEL | MEMF_CLEAR );
	strcpy( g_psDriver->zName, "usb_timeout_test" );
	g_psDriver->AddDevice = add_device;
	g_psDriver->RemoveDevice = remove_device;
	g_psBus->add_driver_resistant( g_psDriver );

	while ( atomic_read( &g_nDevices ) < DEVICES && get_system_time() < nWaitEnd )
	{
		snooze( 10000 );
	}
	nDevices = atomic_read( &g_nDevices );
	if ( nDevices > DEVICES )
	{
		nDevices = DEVICES;
	}
	CHECK( nDevices == DEVICES );

	g_nEnd = get_system_time() + RUN_TIME;
	for ( i = 0; i < nDevices; i++ )
	{
		thread_id hThread = spawn_kernel_thread( "usb_timeout_test", ask, 0, 0, ( void * )i );

		CHECK( hThread >= 0 );
		wakeup_thread( hThread, false );
	}
	while ( atomic_read( &g_nDone ) < nDevices )
	{
		snooze( 10000 );
	}

	for ( i = 0; i < nDevices; i++ )
	{
		printk( "usb_timeout_test: device %d, on bus %d: %d answers, %d messages without one\n", i, g_apsDevices[i]->psBus->nBusNum, atomic_read( &g_anAnswered[i] ), atomic_read( &g_anFailed[i] ) );
		/* each still answers */
		CHECK( get_descriptor( g_apsDevices[i], 1000000 ) == 18 );
	}
	if ( g_nFailed == 0 )
	{
		printk( "usb_timeout_test: passed\n" );
	}
	else
	{
		printk( "usb_timeout_test: %d checks failed\n", g_nFailed );
	}
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
