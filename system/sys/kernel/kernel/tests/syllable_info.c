/* Syllable's own calls for node monitors, volumes, the system, threads and
 * PCI, from the C library (<syllable/...>). Runs on our own image.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <syllable/filesystem.h>
#include <syllable/msgport.h>
#include <syllable/pci.h>
#include <syllable/sysinfo.h>
#include <syllable/threads.h>

#define WATCHED "/tmp/watched"

/* The next event on the port, or none within half a second */
static void next_event( port_id hPort )
{
	union
	{
		NodeWatchEvent_s sEvent;
		char zBuffer[1024];
	} uMsg;
	uint32_t nCode;

	if ( get_msg_x( hPort, &nCode, &uMsg, sizeof( uMsg ), 500000 ) < 0 )
	{
		printf( "no event: %s\n", errno == ETIME ? "timed out" : strerror( errno ) );
		return;
	}
	printf( "event code ok %d, event %d, data %p, name \"%.*s\", size ok %d\n", nCode == M_NODE_MONITOR, uMsg.sEvent.nw_nEvent,
		uMsg.sEvent.nw_pUserData, uMsg.sEvent.nw_nNameLen, NWE_NAME( &uMsg.sEvent ),
		uMsg.sEvent.nw_nTotalSize == sizeof( NodeWatchEvent_s ) + uMsg.sEvent.nw_nNameLen + uMsg.sEvent.nw_nPathLen );
	if ( uMsg.sEvent.nw_nWhichPath != NWPATH_NONE )
	{
		printf( "  %s path \"%.*s\"\n", uMsg.sEvent.nw_nWhichPath == NWPATH_OLD ? "old" : "new",
			uMsg.sEvent.nw_nPathLen, NWE_PATH( &uMsg.sEvent ) );
	}
}

static void watch( const char *pzPath, port_id hPort, int nFlags, int nData )
{
	int nFile = open( pzPath, O_RDONLY );

	if ( nFile < 0 || watch_node( nFile, hPort, nFlags | NWATCH_FULL_DST_PATH, ( void * )nData ) < 0 )
	{
		printf( "watch %s: %s\n", pzPath, strerror( errno ) );
	}
	close( nFile );
}

/* Sleeps or works for 300 ms. Returns how long this thread ran in that time,
 * *pnActive is how long the processors were in use, and *pnThreads how long
 * all threads ran but those that run when there is nothing to do. */
static bigtime_t measure( int bWork, bigtime_t *pnActive, bigtime_t *pnThreads )
{
	system_info sSystem;
	thread_info sInfo;
	struct timespec sStart, sNow;
	bigtime_t nMine = 0;
	int nSign, i;

	*pnActive = *pnThreads = 0;
	for ( nSign = -1; nSign <= 1; nSign += 2 )
	{
		get_system_info( &sSystem );
		for ( i = 0; i < sSystem.nCPUCount; ++i )
		{
			*pnActive += nSign * sSystem.asCPUInfo[i].nActiveTime;
		}
		memset( &sInfo, 0, sizeof( sInfo ) );
		while ( get_next_thread_info( &sInfo ) == 1 )
		{
			if ( strncmp( sInfo.ti_thread_name, "idle", 4 ) != 0 )
			{
				*pnThreads += nSign * sInfo.ti_real_time;
			}
			if ( sInfo.ti_thread_id == gettid() )
			{
				nMine += nSign * sInfo.ti_real_time;
			}
		}
		if ( nSign > 0 )
		{
			break;
		}
		clock_gettime( CLOCK_MONOTONIC, &sStart );
		do
		{
			if ( !bWork )
			{
				usleep( 300000 );
			}
			clock_gettime( CLOCK_MONOTONIC, &sNow );
		}
		while ( ( sNow.tv_sec - sStart.tv_sec ) * 1000 + ( sNow.tv_nsec - sStart.tv_nsec ) / 1000000 < 300 );
	}
	return ( nMine );
}

static void all_threads( void )
{
	thread_info sInfo;
	system_info sSystem;
	thread_id hLast = 0;
	bigtime_t nMine = 0, nActive = 0, nThreads = 0;
	int nCount = 0, nFound = 0, bInOrder = 1, bRight, bWork, i;

	memset( &sInfo, 0, sizeof( sInfo ) );
	while ( get_next_thread_info( &sInfo ) == 1 )
	{
		bInOrder &= sInfo.ti_thread_id > hLast;
		hLast = sInfo.ti_thread_id;
		nFound += sInfo.ti_thread_id == gettid();
		nCount++;
	}
	get_system_info( &sSystem );
	printf( "all threads: in order %d, this one %d, as many as the system has %d\n", bInOrder, nFound,
		abs( sSystem.nUsedThreads - nCount ) <= 3 );
	sInfo.ti_thread_id = -5;
	printf( "a wrong number: %s\n", get_next_thread_info( &sInfo ) < 0 && errno == EINVAL ? "EINVAL" : "taken" );

	/* The processors are in use for as long as threads run on them, whatever
	 * else the system does meanwhile. The two are not asked for at the same
	 * moment, and the host can stop the machine in between: so one of five
	 * times has to be right. */
	for ( bWork = 1; bWork >= 0; --bWork )
	{
		for ( i = 0, bRight = 0; i < 5 && !bRight; ++i )
		{
			nMine = measure( bWork, &nActive, &nThreads );
			bRight = nActive > nThreads - 60000 && nActive < nThreads + 60000 && ( bWork ? nMine > 150000 : nMine < 60000 );
		}
		printf( "300 ms of %s: the processors' time is the threads' %d\n", bWork ? "work" : "sleep", bRight );
		if ( !bRight )
		{
			printf( "processors %lld us, threads %lld us, this one %lld us\n", ( long long )nActive, ( long long )nThreads, ( long long )nMine );
		}
	}
}

int main( void )
{
	static system_info sSystem;
	static fs_info sFs;
	thread_info sThread;
	PCI_Info_s sPci;
	char zPath[256];
	struct rusage sUsage;
	uint32_t nWaits;
	int nCount, nDir, nFile, nMonitor, i;
	int bHostBridge = 0;
	port_id hPort;
	struct stat sStat;

	/* the system */
	if ( get_system_info( &sSystem ) < 0 )
	{
		printf( "get_system_info: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "system \"%s\", %s processor, memory %d, boot time %d\n", sSystem.zKernelSystem, sSystem.nCPUCount >= 1 ? "a" : "no",
		sSystem.nMaxPages > 1000 && sSystem.nFreePages > 0 && sSystem.nFreePages < sSystem.nMaxPages, sSystem.nBootTime > 0 );

	/* the volumes */
	nCount = get_mount_point_count();
	for ( i = 0; i < nCount; ++i )
	{
		if ( get_mount_point( i, zPath, sizeof( zPath ) ) < 0 )
		{
			printf( "get_mount_point(%d): %s\n", i, strerror( errno ) );
			return 1;
		}
		if ( strcmp( zPath, "/tmp" ) == 0 )
		{
			printf( "/tmp is mounted\n" );
		}
	}
	nDir = open( "/tmp", O_RDONLY | O_DIRECTORY );
	if ( nDir < 0 || get_fs_info( nDir, &sFs ) < 0 )
	{
		printf( "get_fs_info: %s\n", strerror( errno ) );
		return 1;
	}
	fstat( nDir, &sStat );
	printf( "/tmp: driver \"%s\", same device %d, block size %d\n", sFs.fi_driver_name, sFs.fi_dev == ( int )sStat.st_dev, sFs.fi_block_size > 0 );
	memset( zPath, 'x', sizeof( zPath ) );
	i = get_directory_path( nDir, zPath, sizeof( zPath ) );
	printf( "get_directory_path: %d \"%s\"\n", i, zPath );
	close( nDir );

	/* a node monitor on a directory */
	hPort = create_port( "node monitor", DEFAULT_PORT_SIZE );
	if ( mkdir( WATCHED, 0755 ) != 0 || ( nDir = open( WATCHED, O_RDONLY | O_DIRECTORY ) ) < 0 )
	{
		printf( "mkdir: %s\n", strerror( errno ) );
		return 1;
	}
	nMonitor = watch_node( nDir, hPort, NWATCH_DIR | NWATCH_NAME, ( void * )0x1234 );
	if ( nMonitor < 0 )
	{
		printf( "watch_node: %s\n", strerror( errno ) );
		return 1;
	}
	close( nDir );
	nFile = open( WATCHED "/new", O_WRONLY | O_CREAT, 0644 );
	close( nFile );
	next_event( hPort );
	rename( WATCHED "/new", WATCHED "/renamed" );
	next_event( hPort );
	unlink( WATCHED "/renamed" );
	next_event( hPort );
	printf( "delete_node_monitor %d\n", delete_node_monitor( nMonitor ) );
	nFile = open( WATCHED "/after", O_WRONLY | O_CREAT, 0644 );
	close( nFile );
	next_event( hPort );
	unlink( WATCHED "/after" );

	/* with the path of the other directory: the one that a file leaves is
	   told where it went, the one that it comes to where it was, and the
	   file's own monitor where it is */
	mkdir( WATCHED "/from", 0755 );
	mkdir( WATCHED "/to", 0755 );
	close( open( WATCHED "/from/file", O_WRONLY | O_CREAT, 0644 ) );
	watch( WATCHED "/from", hPort, NWATCH_DIR, 1 );
	watch( WATCHED "/to", hPort, NWATCH_DIR, 2 );
	watch( WATCHED "/from/file", hPort, NWATCH_NAME, 3 );
	rename( WATCHED "/from/file", WATCHED "/to/moved" );
	for ( i = 0; i < 3; ++i )
	{
		next_event( hPort );
	}
	unlink( WATCHED "/to/moved" );
	rmdir( WATCHED "/from" );
	rmdir( WATCHED "/to" );
	rmdir( WATCHED );
	delete_port( hPort );

	/* this thread */
	if ( get_thread_info( gettid(), &sThread ) < 0 )
	{
		printf( "get_thread_info: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "thread is mine %d, running %d\n", sThread.ti_thread_id == gettid(), sThread.ti_state == TS_RUN );
	/* each wait is counted, and getrusage() has the same count */
	nWaits = sThread.ti_waits;
	for ( i = 0; i < 5; ++i )
	{
		usleep( 2000 );
	}
	get_thread_info( gettid(), &sThread );
	getrusage( RUSAGE_SELF, &sUsage );
	nWaits = sThread.ti_waits - nWaits;
	printf( "waits counted %d, the same in getrusage %d\n", nWaits >= 5 && nWaits < 50, sUsage.ru_nvcsw == sThread.ti_waits );
	if ( get_thread_info( 99999, &sThread ) < 0 )
	{
		printf( "no such thread: %s\n", errno == ESRCH ? "ESRCH" : strerror( errno ) );
	}

	/* all threads, in the order of their numbers; this one works meanwhile,
	   and its time is counted while it runs */
	all_threads();

	/* the PCI devices: QEMU's machine has Intel's host bridge */
	for ( i = 0; get_pci_info( &sPci, i ) >= 0; ++i )
	{
		if ( sPci.nVendorID == 0x8086 && sPci.nClassBase == 6 && sPci.nClassSub == 0 )
		{
			bHostBridge = 1;
		}
	}
	printf( "PCI devices %d, host bridge %d\n", i > 2, bHostBridge );
	return 0;
}
