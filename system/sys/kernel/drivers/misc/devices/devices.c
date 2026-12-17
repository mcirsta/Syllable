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
 *
 */

#include <posix/errno.h>

#include <kernel/device.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>

#include <macros.h>

static status_t devs_open( void *pNode, uint32 nFlags, void **ppCookie )
{
	return ( 0 );
}

static status_t devs_close( void *pNode, void *pCookie )
{
	return ( 0 );
}

/** The devices that the drivers have found, a line for each: the type, the
 *  bus and the name, with tabs between them.
 ****************************************************************************/
static int devs_read( void *pNode, void *pCookie, off_t nPos, void *pBuf, size_t nLen )
{
	static const char *const apzTypes[] = {
		[DEVICE_UNKNOWN] = "unknown",
		[DEVICE_SYSTEM] = "system",
		[DEVICE_CONTROLLER] = "controller",
		[DEVICE_VIDEO] = "video",
		[DEVICE_AUDIO] = "audio",
		[DEVICE_NET] = "net",
		[DEVICE_PORT] = "port",
		[DEVICE_INPUT] = "input",
		[DEVICE_DRIVE] = "drive",
		[DEVICE_PROCESSOR] = "processor",
		[DEVICE_STORAGE] = "storage",
		[DEVICE_DOCK] = "dock",
		[DEVICE_CRYPTO] = "crypto",
		[DEVICE_DASP] = "dasp"
	};
	char zLine[MAX_BUSMANAGER_NAME_LENGTH + MAX_DEVICE_NAME_LENGTH + 16];
	DeviceInfo_s sInfo;
	size_t nRead = 0;
	off_t nStart = 0;
	int i;

	for ( i = 0; nRead < nLen && get_device_info( &sInfo, i ) == 0; ++i )
	{
		const char *pzType = ( sInfo.di_eType < sizeof( apzTypes ) / sizeof( apzTypes[0] ) ) ? apzTypes[sInfo.di_eType] : apzTypes[DEVICE_UNKNOWN];
		int nLineLen = sprintf( zLine, "%s\t%s\t%s\n", pzType, sInfo.di_zBus, sInfo.di_zName );

		if ( nPos < nStart + nLineLen )
		{
			int nSkip = nPos - nStart;
			size_t nPart = min( ( size_t )( nLineLen - nSkip ), nLen - nRead );

			memcpy( ( char * )pBuf + nRead, zLine + nSkip, nPart );
			nRead += nPart;
			nPos += nPart;
		}
		nStart += nLineLen;
	}
	return ( nRead );
}

static DeviceOperations_s g_sOperations = {
	.open = devs_open,
	.close = devs_close,
	.read = devs_read
};

status_t device_init( int nDeviceID )
{
	int nError = create_device_node( nDeviceID, -1, "devices", &g_sOperations, NULL );

	return ( ( nError < 0 ) ? nError : 0 );
}

status_t device_uninit( int nDeviceID )
{
	return ( 0 );
}
