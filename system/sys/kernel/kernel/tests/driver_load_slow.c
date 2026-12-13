/*
 *  driver_load_slow - a driver that is slow to start, for driver_load_test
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
 * driver_load_test (kernel/tests/driver_load.c). Its first load fails at
 * once, as a driver that finds no device does, so that devfs then knows
 * the directory while the driver is not loaded. The node it makes is not
 * the driver's (BUILTIN_DEVICE_ID), so it stays and tells the next load
 * that it is not the first. The next load sleeps for a second before it
 * makes the node /dev/test/slow, so that other threads look the node up
 * while the driver is being loaded. The node is made once: a second copy
 * of the driver loaded at the same time would fail to make it. */

#include <kernel/types.h>
#include <kernel/device.h>
#include <kernel/kdebug.h>
#include <kernel/time.h>
#include <posix/errno.h>
#include <macros.h>

static int g_nNode = -1;

static status_t slow_open( void *pNode, uint32 nFlags, void **ppCookie )
{
	return ( 0 );
}

static status_t slow_close( void *pNode, void *pCookie )
{
	return ( 0 );
}

static DeviceOperations_s g_sOperations = {
	slow_open,
	slow_close,
	NULL,
	NULL,
	NULL
};

status_t device_init( int nDeviceID )
{
	if ( create_device_node( BUILTIN_DEVICE_ID, -1, "test/tried", NULL, NULL ) >= 0 )
	{
		return ( -ENODEV );
	}
	snooze( 1000000 );
	g_nNode = create_device_node( nDeviceID, -1, "test/slow", &g_sOperations, NULL );
	kassertw( g_nNode >= 0 );
	return ( g_nNode < 0 ? g_nNode : 0 );
}

status_t device_uninit( int nDeviceID )
{
	if ( g_nNode >= 0 )
	{
		delete_device_node( g_nNode );
	}
	return ( 0 );
}
