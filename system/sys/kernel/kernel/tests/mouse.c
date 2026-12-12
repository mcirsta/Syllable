/* The mice that the application server reads: the PS/2 one,
 * /dev/misc/ps2aux, which gives the mouse's own bytes and takes its
 * commands, as the server's ps2mouse driver uses it; and the USB one,
 * /dev/input/usb_mouse, which gives packets of 4 bytes (buttons, x, y,
 * wheel), as its usbmouse driver reads them.
 *
 *   mouse ps2|usb
 *
 * Prints "ready", waits two seconds, in which the mouse is moved and
 * clicked and the driver has to keep what comes, and then reads: a line
 * for each packet with the sum of the moves so far, x to the right and y
 * down, and the buttons. It ends when the buttons are let go after one
 * was down. Runs on the system
 * started from the boot disk (mouse_test), where QEMU's monitor moves the
 * mouse.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#define AUX_ACK		0xfa
#define AUX_SET_SAMPLE	0xf3
#define AUX_ENABLE_DEV	0xf4
#define AUX_RESET_DEFAULTS 0xf6

static int g_nX, g_nY;

static void report( int nButtons )
{
	printf( "x %d y %d buttons %d\n", g_nX, g_nY, nButtons );
	fflush( stdout );
}

/* Sends the mouse its commands, each answered by an acknowledgement */
static int send( int nFile, const unsigned char *pData, int nLen )
{
	int i;

	for ( i = 0; i < nLen; ++i )
	{
		unsigned char nAnswer;

		if ( write( nFile, &pData[i], 1 ) != 1 || read( nFile, &nAnswer, 1 ) != 1 )
		{
			return -1;
		}
		if ( nAnswer != AUX_ACK )
		{
			printf( "the mouse answered %#x to %#x\n", nAnswer, pData[i] );
			return -1;
		}
	}
	return 0;
}

static int ps2( void )
{
	static const unsigned char anInit[] = { AUX_RESET_DEFAULTS, AUX_SET_SAMPLE, 100, AUX_ENABLE_DEV };
	unsigned char anPacket[3];
	int nFile, nHave = 0, nWasDown = 0;

	nFile = open( "/dev/misc/ps2aux", O_RDWR );
	if ( nFile < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	if ( send( nFile, anInit, sizeof( anInit ) ) < 0 )
	{
		printf( "the mouse did not take its commands\n" );
		return 1;
	}
	if ( tcflush( nFile, TCIFLUSH ) < 0 )
	{
		printf( "tcflush: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "ready\n" );
	fflush( stdout );
	sleep( 2 );
	for ( ;; )
	{
		int nButtons;

		if ( read( nFile, &anPacket[nHave], 1 ) != 1 )
		{
			printf( "read: %s\n", strerror( errno ) );
			return 1;
		}
		/* the first byte of a packet always has bit 3 set */
		if ( nHave == 0 && ( anPacket[0] & 0x08 ) == 0 )
		{
			continue;
		}
		if ( ++nHave < 3 )
		{
			continue;
		}
		nHave = 0;
		g_nX += ( anPacket[0] & 0x10 ) ? anPacket[1] - 256 : anPacket[1];
		g_nY -= ( anPacket[0] & 0x20 ) ? anPacket[2] - 256 : anPacket[2];
		nButtons = anPacket[0] & 0x07;
		report( nButtons );
		if ( nButtons != 0 )
		{
			nWasDown = 1;
		}
		else if ( nWasDown )
		{
			return 0;
		}
	}
}

static int usb( void )
{
	signed char anPacket[4];
	int nFile, nWasDown = 0;

	nFile = open( "/dev/input/usb_mouse", O_RDWR );
	if ( nFile < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "ready\n" );
	fflush( stdout );
	sleep( 2 );
	for ( ;; )
	{
		if ( read( nFile, anPacket, 4 ) != 4 )
		{
			printf( "read: %s\n", strerror( errno ) );
			return 1;
		}
		g_nX += anPacket[1];
		g_nY += anPacket[2];
		report( anPacket[0] & 0x07 );
		if ( anPacket[0] & 0x07 )
		{
			nWasDown = 1;
		}
		else if ( nWasDown )
		{
			return 0;
		}
	}
}

int main( int argc, char **argv )
{
	if ( argc == 2 && strcmp( argv[1], "ps2" ) == 0 )
	{
		return ps2();
	}
	if ( argc == 2 && strcmp( argv[1], "usb" ) == 0 )
	{
		return usb();
	}
	fprintf( stderr, "usage: mouse ps2|usb\n" );
	return 2;
}
