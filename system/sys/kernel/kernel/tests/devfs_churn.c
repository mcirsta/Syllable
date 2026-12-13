/*
 *  devfs_churn - a driver that makes and deletes device nodes, for
 *  devfs_test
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
 */

/* Only the root has this driver, in system/drivers/dev/test/, and only in
 * devfs_test (kernel/tests/devfs.c). When it is loaded it makes the node
 * /dev/test/churn/ctl, which stays, and starts a thread that for 3 seconds
 * makes and deletes the nodes /dev/test/churn/n0 to n3, while the program
 * changes, lists and opens the same directory (kernel/vfs/dev.c). The
 * thread writes its counts to the kernel log, with "devfs_churn: done". */

#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/threads.h>
#include <kernel/time.h>
#include <kernel/stdlib.h>
#include <posix/errno.h>
#include <macros.h>

#define RUN_TIME	3000000	/* in us */
#define NAMES		4

static int g_nDeviceID;
static int g_nNode = -1;

static status_t churn_open( void *pNode, uint32 nFlags, void **ppCookie )
{
	return ( 0 );
}

static status_t churn_close( void *pNode, void *pCookie )
{
	return ( 0 );
}

static DeviceOperations_s g_sOperations = {
	churn_open,
	churn_close,
	NULL,
	NULL,
	NULL
};

static int churn( void *pData )
{
	bigtime_t nEnd = get_system_time() + RUN_TIME;
	char zPath[32];
	int nNodes = 0;
	int nErrors = 0;
	int nNode;
	int i;

	for ( i = 0; get_system_time() < nEnd; i++ )
	{
		sprintf( zPath, "test/churn/n%d", i % NAMES );
		nNode = create_device_node( g_nDeviceID, -1, zPath, &g_sOperations, NULL );
		if ( nNode < 0 )
		{
			if ( nErrors++ < 10 )
			{
				printk( "devfs_churn: create_device_node( %s ): %d\n", zPath, nNode );
			}
			continue;
		}
		if ( delete_device_node( nNode ) < 0 && nErrors++ < 10 )
		{
			printk( "devfs_churn: delete_device_node( %s ) failed\n", zPath );
		}
		nNodes++;
	}
	printk( "devfs_churn: %d nodes made and deleted, %d errors\n", nNodes, nErrors );
	printk( "devfs_churn: done\n" );
	return ( 0 );
}

status_t device_init( int nDeviceID )
{
	thread_id hThread;

	g_nDeviceID = nDeviceID;
	g_nNode = create_device_node( nDeviceID, -1, "test/churn/ctl", &g_sOperations, NULL );
	if ( g_nNode < 0 )
	{
		return ( g_nNode );
	}
	hThread = spawn_kernel_thread( "devfs_churn", churn, 0, 0, NULL );
	if ( hThread < 0 )
	{
		delete_device_node( g_nNode );
		return ( hThread );
	}
	wakeup_thread( hThread, false );
	return ( 0 );
}

status_t device_uninit( int nDeviceID )
{
	if ( g_nNode >= 0 )
	{
		delete_device_node( g_nNode );
	}
	return ( 0 );
}
