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

#include <kernel/tty.h>
#include <kernel/types.h>
#include <kernel/time.h>
#include <kernel/filesystem.h>
#include <kernel/device.h>
#include <kernel/semaphore.h>
#include <kernel/config.h>
#include <kernel/image.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/dirent.h>
#include <kernel/fcntl.h>
#include <kernel/stat.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <macros.h>

#include <vfs/vfs.h>
#include <inc/global.h>

typedef struct FileNode FileNode_s;
typedef struct SuperInfo SuperInfo_s;

#define	DFS_MAX_NAME_LEN	64

typedef status_t device_init_t ( int nDeviceID );
typedef status_t device_uninit_t ( int nDeviceID );
typedef void device_release_t ( int nDeviceID, int nDeviceHandle, void* pPrivateData );
typedef status_t device_suspend_t ( int nDeviceID, int nDeviceHandle, void* pPrivateData );
typedef status_t device_resume_t ( int nDeviceID, int nDeviceHandle, void* pPrivateData );

static int g_nDeviceID = BUILTIN_DEVICE_ID + 1;
static sem_id g_hMutex;
static sem_id g_hLoadQueue;	/* threads that wait in wait_for_loader() */
static int g_nDriverLookups;	/* between begin_ and end_driver_lookup() */
static bool g_bNoDriverLookups;	/* set by stop_driver_lookups() */

extern bool g_bDisableGFXDrivers;

typedef struct _Device Device_s;
struct _Device
{
	Device_s *d_psNext;
	const DeviceOperations_s *d_psOps;
	int d_nDeviceID;
	bool d_bIsBusmanager;
	atomic_t d_nNodeCount;
	atomic_t d_nOpenCount;
	char d_zPath[512];
	int d_nDriverImage;
	ino_t d_nImgInode;
	int d_nImgDeviceNum;
	time_t d_nMTime;
	FileNode_s *d_psFirstNode;
	thread_id d_hLoader;	/* loads, reloads or unloads the driver; -1 for none */
};


typedef struct _DisabledDevice DisabledDevice_s;
struct _DisabledDevice
{
	DisabledDevice_s *dd_psNext;
	char dd_zPath[PATH_MAX];
	char dd_zBus[MAX_BUSMANAGER_NAME_LENGTH];	
};

typedef struct
{
	uint8 p_nStatus;
	uint8 p_nFirstHead;
	uint16 p_nFirstCyl;
	uint8 p_nType;
	uint8 p_nLastHead;
	uint16 p_nLastCyl;
	uint32 p_nStartLBA;
	uint32 p_nSize;
} PartitionRecord_s;



struct FileNode
{
	FileNode_s *fn_psNextSibling;
	FileNode_s *fn_psNextInDevice;
	FileNode_s *fn_psNextInHash;	/* in g_apsInodeHash, while in the tree */
	FileNode_s *fn_psParent;
	FileNode_s *fn_psFirstChild;
	int fn_nDeviceHandle;
	const DeviceOperations_s *fn_psOps;
	void *fn_pDevNode;
	Tty_s *fn_psTty;		// for a device that is a terminal
	int fn_nSectorSize;	// a disk's, once asked (dfs_sector_size()); -1 for none
	Device_s *fn_psDevice;
	int fn_nInodeNum;
	int fn_nMode;
	int fn_nSize;
	int fn_nLinkCount;
	bool fn_bIsLoaded;	/* TRUE between read_inode(), and write_inode() */
	bool fn_bIsScanned;
	char fn_zName[DFS_MAX_NAME_LEN];
	char *fn_pzSymLinkPath;
	bigtime_t fn_nCTime;
	bigtime_t fn_nLastScanTime;
	thread_id fn_hScanner;	/* loads the drivers of the directory; -1 for none */
};

/* The driver's operations of a node, read once. delete_device_node() and
 * unload_device() set them to NULL with g_hMutex, while reads, writes and
 * the rest use the node without it: a second read could find NULL. The
 * table stays, for an open counts in d_nOpenCount and keeps the driver
 * loaded (dfs_Open()). */
static inline const DeviceOperations_s *dfs_ops( FileNode_s *psNode )
{
	return ( __atomic_load_n( &psNode->fn_psOps, __ATOMIC_RELAXED ) );
}

typedef struct
{
	kdev_t nDevNum;
	FileNode_s *psRootNode;
	FileNode_s *psDevNullNode;
	FileNode_s *psDevZeroNode;
	FileNode_s *psDevTTYNode;
} DevVolume_s;


static Device_s *g_psFirstDevice = NULL;
static DisabledDevice_s *g_psFirstDisabled = NULL;
static DevVolume_s *g_psVolume = NULL;

/* A node's inode number is given once and never again, so that the number
 * that dfs_lookup() returned names no node, rather than a freed one, if
 * the node goes before dfs_read_inode() is called with it. The nodes in
 * the tree are found by number in a hash table. All three are kept with
 * devfs_lock held. */
#define DFS_INODE_HASH	64
static FileNode_s *g_apsInodeHash[DFS_INODE_HASH];
static int g_nNextInodeNum = DEVFS_DEVTTY + 1;

/* Gives a new node its number and puts it in the table. */
static void dfs_hash_node( FileNode_s *psNode )
{
	FileNode_s **ppsBucket;

	psNode->fn_nInodeNum = g_nNextInodeNum++;
	ppsBucket = &g_apsInodeHash[psNode->fn_nInodeNum % DFS_INODE_HASH];
	psNode->fn_psNextInHash = *ppsBucket;
	*ppsBucket = psNode;
}

/* Takes a node that leaves the tree out of the table. */
static void dfs_unhash_node( FileNode_s *psNode )
{
	FileNode_s **ppsTmp;

	for ( ppsTmp = &g_apsInodeHash[psNode->fn_nInodeNum % DFS_INODE_HASH]; NULL != *ppsTmp; ppsTmp = &( *ppsTmp )->fn_psNextInHash )
	{
		if ( *ppsTmp == psNode )
		{
			*ppsTmp = psNode->fn_psNextInHash;
			psNode->fn_psNextInHash = NULL;
			break;
		}
	}
}

/* The node in the tree with the number, or NULL. */
static FileNode_s *dfs_find_inode( ino_t nInodeNum )
{
	FileNode_s *psNode;

	for ( psNode = g_apsInodeHash[nInodeNum % DFS_INODE_HASH]; NULL != psNode; psNode = psNode->fn_psNextInHash )
	{
		if ( psNode->fn_nInodeNum == nInodeNum )
		{
			break;
		}
	}
	return ( psNode );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static FileNode_s *dfs_create_node( FileNode_s *psParent, const char *pzName, int nNameLen, int nMode )
{
	FileNode_s *psNewNode;

	if ( nNameLen < 1 || nNameLen >= DFS_MAX_NAME_LEN )
	{
		return ( NULL );
	}

	if ( ( psNewNode = kmalloc( sizeof( FileNode_s ), MEMF_KERNEL | MEMF_CLEAR ) ) )
	{
		memcpy( psNewNode->fn_zName, pzName, nNameLen );
		psNewNode->fn_zName[nNameLen] = 0;

		psNewNode->fn_nMode = nMode;


		psNewNode->fn_psNextSibling = psParent->fn_psFirstChild;
		psParent->fn_psFirstChild = psNewNode;
		psNewNode->fn_psParent = psParent;
		psNewNode->fn_nLinkCount = 1;
		psNewNode->fn_hScanner = -1;

		dfs_hash_node( psNewNode );

		return ( psNewNode );
	}
	return ( NULL );
}

/* A driver is loaded, reloaded or unloaded by one thread at a time, which
 * calls into it with no lock held: the driver's own calls back into devfs,
 * such as create_device_node(), take devfs_lock. While a thread does so,
 * the device's d_hLoader names it, and while a thread loads the drivers of
 * a directory (scan_driver_dir()), the directory's fn_hScanner does.
 * Another thread that wants the same driver or directory, or opens a node
 * of the driver, waits until the first is done; the thread itself does not
 * wait, as when a driver's device_init() looks up its own directory.
 *
 * wait_for_loader() is called with devfs_lock held, which it lets go while
 * it waits. It returns 1 when no thread has *phLoader, so that the caller
 * may take it, 0 when the caller has it itself, and -EINTR when a signal
 * ended the wait.
 */
static int wait_for_loader( thread_id *phLoader )
{
	thread_id hThread = get_thread_id( NULL );
	int nError;

	while ( *phLoader != -1 )
	{
		if ( *phLoader == hThread )
		{
			return ( 0 );
		}
		nError = unlock_and_suspend( g_hLoadQueue, g_hMutex );
		LOCK( g_hMutex );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	return ( 1 );
}

/* Gives up *phLoader and lets the threads that wait for it go on. Called
 * with devfs_lock held. */
static void end_loading( thread_id *phLoader )
{
	*phLoader = -1;
	wakeup_sem( g_hLoadQueue, true );
}

/* Devfs looks for drivers on the disk, and loads them, only between
 * begin_driver_lookup() and end_driver_lookup(). The first returns false
 * when there is no disk to look on: before the root file system is mounted,
 * and once the system shuts down. */
static bool begin_driver_lookup( void )
{
	bool bBegun = false;

	LOCK( g_hMutex );
	if ( g_bRootFSMounted && g_bNoDriverLookups == false )
	{
		g_nDriverLookups++;
		bBegun = true;
	}
	UNLOCK( g_hMutex );
	return ( bBegun );
}

static void end_driver_lookup( void )
{
	LOCK( g_hMutex );
	g_nDriverLookups--;
	UNLOCK( g_hMutex );
}

/**
 * Lets no thread look for drivers on the disk from now on, and waits up to
 * 10 s for those that do. Called at shutdown before the file systems are
 * unmounted: kernel threads still run then, and may open a device.
 */
void stop_driver_lookups( void )
{
	int nLeft;
	int i;

	for ( i = 0; i <= 1000; ++i )
	{
		LOCK( g_hMutex );
		g_bNoDriverLookups = true;
		nLeft = g_nDriverLookups;
		UNLOCK( g_hMutex );
		if ( nLeft == 0 )
		{
			return;
		}
		snooze( 10000 );
	}
	printk( "Warning: %d threads still look for drivers\n", nLeft );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void unload_device( Device_s *psDevice )
{
	int nError;
	device_uninit_t *pUninitFunc;
	
	/* Tell the code in devices.c to release the registered devices of this driver */
	release_devices( psDevice->d_nDeviceID );
	
	nError = get_symbol_address( psDevice->d_nDriverImage, "device_uninit", -1, ( void ** )&pUninitFunc );

	if ( nError >= 0 )
	{
		pUninitFunc( psDevice->d_nDeviceID );
	}
	else
	{
		printk( "Error: unload_device() device %s does not export device_uninit()\n", psDevice->d_zPath );
	}

	LOCK( g_hMutex );
	while ( psDevice->d_psFirstNode != NULL )
	{
		FileNode_s *psNode = psDevice->d_psFirstNode;
		FileNode_s **ppsTmp;

		psDevice->d_psFirstNode = psNode->fn_psNextInDevice;

		if ( psNode->fn_nLinkCount > 0 )
		{
			for ( ppsTmp = &psNode->fn_psParent->fn_psFirstChild; NULL != *ppsTmp; ppsTmp = &( *ppsTmp )->fn_psNextSibling )
			{
				if ( *ppsTmp == psNode )
				{
					*ppsTmp = psNode->fn_psNextSibling;
					break;
				}
			}

			psNode->fn_psParent = NULL;
			psNode->fn_nLinkCount--;
			__atomic_store_n( &psNode->fn_psOps, NULL, __ATOMIC_RELAXED );
			psNode->fn_psTty = NULL;
			dfs_unhash_node( psNode );

			kassertw( 0 == psNode->fn_nLinkCount );

			if ( psNode->fn_bIsLoaded == false )
			{
				printk( "unload_device() : Delete node <%s>\n", psNode->fn_zName );
				if ( NULL != psNode->fn_pzSymLinkPath )
				{
					kfree( psNode->fn_pzSymLinkPath );
				}
				kfree( psNode );
			}
		}
	}
	UNLOCK( g_hMutex );
	unload_kernel_driver( psDevice->d_nDriverImage );
	psDevice->d_nDriverImage = -1;
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Appends the nodes path relative to /dev/ in pzPath.
 * NOTE:
 *	pzPath should end with a / when passed inn, and will end
 *	with a / when returned.
 * SEE ALSO:
 ****************************************************************************/

static void get_node_path( FileNode_s *psNode, char *pzPath )
{
	FileNode_s *psTmp;
	int nPathLen = strlen( pzPath );

	for ( psTmp = psNode; psTmp->fn_psParent != NULL; psTmp = psTmp->fn_psParent )
	{
		nPathLen += strlen( psTmp->fn_zName ) + 1;
	}

	pzPath[nPathLen] = '\0';

	for ( psTmp = psNode; psTmp->fn_psParent != NULL; psTmp = psTmp->fn_psParent )
	{
		int nLen = strlen( psTmp->fn_zName );

		nPathLen -= nLen + 1;
		memcpy( pzPath + nPathLen, psTmp->fn_zName, nLen );
		pzPath[nPathLen + nLen] = '/';
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static Device_s *find_device_by_path( const char *pzPath )
{
	Device_s *psDevice;

	for ( psDevice = g_psFirstDevice; psDevice != NULL; psDevice = psDevice->d_psNext )
	{
		if ( strcmp( psDevice->d_zPath, pzPath ) == 0 )
		{
			return ( psDevice );
		}
	}
	return ( NULL );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static Device_s *find_device_by_id( int nDeviceID )
{
	Device_s *psDevice;

	for ( psDevice = g_psFirstDevice; psDevice != NULL; psDevice = psDevice->d_psNext )
	{
		if ( psDevice->d_nDeviceID == nDeviceID )
		{
			return ( psDevice );
		}
	}
	return ( NULL );
}


//****************************************************************************/
/** Called by release_devices() (devices.c) to call the device_release function.
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void do_release_device( int nDeviceID, int nDeviceHandle, void* pPrivateData )
{
	Device_s* psDevice = find_device_by_id( nDeviceID );
	if( psDevice == NULL || ( psDevice->d_nDeviceID != nDeviceID ) )
	{
		printk( "Error: do_release_device() called with invalid id\n" );
		return;
	}
	device_release_t *pReleaseFunc;
	
	int nError = get_symbol_address( psDevice->d_nDriverImage, "device_release", -1, ( void ** )&pReleaseFunc );

	if ( nError >= 0 )
	{
		pReleaseFunc( psDevice->d_nDeviceID, nDeviceHandle, pPrivateData );
	}
}

//****************************************************************************/
/** Called by suspend_devices() (devices.c) to call the device_suspend function.
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
status_t do_suspend_device( int nDeviceID, int nDeviceHandle, void* pPrivateData )
{
	Device_s* psDevice = find_device_by_id( nDeviceID );
	if( psDevice == NULL || ( psDevice->d_nDeviceID != nDeviceID ) )
	{
		printk( "Error: do_suspend_device() called with invalid id\n" );
		return( -EINVAL );
	}
	device_suspend_t *pSuspendFunc;
	
	int nError = get_symbol_address( psDevice->d_nDriverImage, "device_suspend", -1, ( void ** )&pSuspendFunc );

	if ( nError >= 0 )
	{
		nError = pSuspendFunc( psDevice->d_nDeviceID, nDeviceHandle, pPrivateData );
	} else
		nError = 0;
	
	return( nError );
}


//****************************************************************************/
/** Called by resume_devices() (devices.c) to call the device_resume function.
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
status_t do_resume_device( int nDeviceID, int nDeviceHandle, void* pPrivateData )
{
	Device_s* psDevice = find_device_by_id( nDeviceID );
	if( psDevice == NULL || ( psDevice->d_nDeviceID != nDeviceID ) )
	{
		printk( "Error: do_resume_device() called with invalid id\n" );
		return( -EINVAL );
	}
	device_resume_t *pResumeFunc;
	
	int nError = get_symbol_address( psDevice->d_nDriverImage, "device_resume", -1, ( void ** )&pResumeFunc );

	if ( nError >= 0 )
	{
		nError = pResumeFunc( psDevice->d_nDeviceID, nDeviceHandle, pPrivateData );
	} else
		nError = 0;
	
	return( nError );
}


/** Marks a device as a busmanager. This will avoid that it is reloaded and
 * at shutdown its device_uninit() is called to save its settings.
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void set_device_as_busmanager( int nDeviceID )
{
	Device_s* psDevice = find_device_by_id( nDeviceID );
	if( psDevice == NULL )
	{
		printk( "Error: set_device_as_busmanager() called with invalid id\n" );
		return;
	}
	psDevice->d_bIsBusmanager = true;
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* Loads the device's driver, or loads it again if its file has changed
 * and it is not in use. Called by the thread that has d_hLoader. */
static int do_load_device( Device_s *psDevice )
{
	device_init_t *pInitFunc;
	struct stat sStat;
	
	int nError;
	DisabledDevice_s *psDisabled;

	/* Look if the device is disabled */
	LOCK( g_hMutex );
	psDisabled = g_psFirstDisabled;
	while ( psDisabled )
	{
		if ( strcmp( psDevice->d_zPath, psDisabled->dd_zPath ) == 0 )
		{
			/* Do not load it */
			printk( "Device %s on bus %s is disabled\n", psDevice->d_zPath, psDisabled->dd_zBus );
			UNLOCK( g_hMutex );
			return ( -1 );
		}
		psDisabled = psDisabled->dd_psNext;
	}
	UNLOCK( g_hMutex );

	if ( g_bRootFSMounted )
	{
		nError = stat( psDevice->d_zPath, &sStat );

		if ( nError < 0 )
		{
			printk( "Error: load_device() failed to stat driver image %s\n", psDevice->d_zPath );
			goto error1;
		}
		if ( atomic_read( &psDevice->d_nOpenCount ) > 0 )
		{
			nError = 0;
			goto error1;
		}
		if ( psDevice->d_nDriverImage >= 0 )
		{
			/* A driver that was loaded before the root file system was
			   mounted came from the boot loader, which read it from this
			   path. It is kept, and the file is remembered. */
			if ( psDevice->d_nImgDeviceNum == -1 )
			{
				psDevice->d_nImgDeviceNum = sStat.st_dev;
				psDevice->d_nImgInode = sStat.st_ino;
				psDevice->d_nMTime = sStat.st_mtime;
				nError = 0;
				goto error1;
			}

			/* Do not reload the driver if it has not been changed */
			if ( psDevice->d_nImgDeviceNum == sStat.st_dev && psDevice->d_nImgInode == sStat.st_ino && psDevice->d_nMTime == sStat.st_mtime )
			{
				nError = 0;
				goto error1;
			}
			
			/* Do not reload busmanagers */
			if( psDevice->d_bIsBusmanager )
			{
				psDevice->d_nImgDeviceNum = sStat.st_dev;
				psDevice->d_nImgInode = sStat.st_ino;
				psDevice->d_nMTime = sStat.st_mtime;
				//printk( "Warning: The busmanager is not reloaded until the next reboot\n" );
				nError = 0;
				goto error1;
			}
			
			unload_device( psDevice );
		}
	}

	psDevice->d_nDriverImage = load_kernel_driver( psDevice->d_zPath );

	if ( psDevice->d_nDriverImage < 0 )
	{
		nError = psDevice->d_nDriverImage;
		printk( "Error: load_device() failed to load image %s\n", psDevice->d_zPath );
		goto error1;
	}

	nError = get_symbol_address( psDevice->d_nDriverImage, "device_init", -1, ( void ** )&pInitFunc );

	if ( nError < 0 )
	{
		printk( "Error: load_device() device %s does not export device_init()\n", psDevice->d_zPath );
		goto error2;
	}

	if ( g_bRootFSMounted )
	{
		psDevice->d_nImgInode = sStat.st_ino;
		psDevice->d_nImgDeviceNum = sStat.st_dev;
		psDevice->d_nMTime = sStat.st_mtime;
	}
	else
	{
		psDevice->d_nImgInode = -1;
		psDevice->d_nImgDeviceNum = -1;
		psDevice->d_nMTime = -1;
	}

	nError = pInitFunc( psDevice->d_nDeviceID );

	if ( nError < 0 )
	{
		printk( "Error: device %s failed to initialize itself\n", psDevice->d_zPath );
		goto error2;
	}
	return ( 1 );
      error2:
	unload_kernel_driver( psDevice->d_nDriverImage );
	psDevice->d_nDriverImage = -1;
      error1:
	return ( nError );
}

static int load_device( Device_s *psDevice )
{
	int nError;

	LOCK( g_hMutex );
	nError = wait_for_loader( &psDevice->d_hLoader );
	if ( nError > 0 )
	{
		psDevice->d_hLoader = get_thread_id( NULL );
		UNLOCK( g_hMutex );
		nError = do_load_device( psDevice );
		LOCK( g_hMutex );
		end_loading( &psDevice->d_hLoader );
	}
	UNLOCK( g_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* pzPath is the directory's path in a buffer of nPathSize bytes. */
static void scan_driver_dir( FileNode_s *psParentNode, char *pzPath, int nPathSize )
{
	int nDir;
	struct kernel_dirent sDirEnt;
	int nPathLen = strlen( pzPath );
	int nError;
	bigtime_t nCurTime;

	/* a thread that comes while another scans the directory waits for it */
	LOCK( g_hMutex );
	if ( wait_for_loader( &psParentNode->fn_hScanner ) <= 0 )
	{
		UNLOCK( g_hMutex );
		return;
	}
	nCurTime = get_system_time();

	if ( psParentNode->fn_bIsScanned && nCurTime < psParentNode->fn_nLastScanTime + 1000000 )
	{
		UNLOCK( g_hMutex );
		return;
	}
	psParentNode->fn_bIsScanned = true;
	psParentNode->fn_nLastScanTime = nCurTime;
	psParentNode->fn_hScanner = get_thread_id( NULL );
	UNLOCK( g_hMutex );

	if ( pzPath[nPathLen - 1] == '/' )
	{
		nPathLen--;
		pzPath[nPathLen] = '\0';
	}

	nDir = open( pzPath, O_RDONLY );

	if ( nDir < 0 )
	{
		goto out;
	}

	strcat( pzPath, "/" );
	nPathLen++;

	/* the rest is left out when the system shuts down */
	while ( g_bNoDriverLookups == false && getdents( nDir, &sDirEnt, 1 ) == 1 )
	{
		struct stat sStat;

		if ( strcmp( sDirEnt.d_name, "." ) == 0 || strcmp( sDirEnt.d_name, ".." ) == 0 )
		{
			continue;
		}
		if( strcmp( sDirEnt.d_name, "graphics" ) == 0 && g_bDisableGFXDrivers == true )
			continue;
		/* room for the name, and for the '/' after it when the entry is
		   a directory that is scanned later */
		if ( nPathLen + strlen( sDirEnt.d_name ) + 2 > nPathSize )
		{
			printk( "Error: scan_driver_dir() name too long: %s%s\n", pzPath, sDirEnt.d_name );
			continue;
		}
		strcat( pzPath, sDirEnt.d_name );
		nError = stat( pzPath, &sStat );
		if ( nError < 0 )
		{
			printk( "Error: scan_driver_dir() failed to stat %s\n", pzPath );
			pzPath[nPathLen] = '\0';	// Remove leaf name
			continue;
		}
		if ( S_ISDIR( sStat.st_mode ) )
		{
			FileNode_s *psTmp;

			LOCK( g_hMutex );
			for ( psTmp = psParentNode->fn_psFirstChild; psTmp != NULL; psTmp = psTmp->fn_psNextSibling )
			{
				if ( strcmp( psTmp->fn_zName, sDirEnt.d_name ) == 0 )
				{
					break;
				}
			}
			if ( psTmp == NULL )
			{
				dfs_create_node( psParentNode, sDirEnt.d_name, strlen( sDirEnt.d_name ), S_IFDIR | 0755 );
			}
			UNLOCK( g_hMutex );
		}
		else
		{
			Device_s *psDevice;

			LOCK( g_hMutex );
			psDevice = find_device_by_path( pzPath );
			if ( psDevice == NULL )
			{
				psDevice = kmalloc( sizeof( Device_s ), MEMF_KERNEL | MEMF_CLEAR );
				if ( psDevice == NULL )
				{
					UNLOCK( g_hMutex );
					printk( "Error: scan_driver_dir() no memory for device entry\n" );
					break;
				}

				strcpy( psDevice->d_zPath, pzPath );
				psDevice->d_psOps = NULL;
				psDevice->d_nDeviceID = g_nDeviceID++;
				atomic_set( &psDevice->d_nNodeCount, 0 );
				atomic_set( &psDevice->d_nOpenCount, 0 );
				psDevice->d_nDriverImage = -1;
				psDevice->d_nImgInode = sStat.st_ino;
				psDevice->d_nImgDeviceNum = sStat.st_dev;
				psDevice->d_nMTime = sStat.st_mtime;
				psDevice->d_psFirstNode = NULL;
				psDevice->d_hLoader = -1;

				psDevice->d_psNext = g_psFirstDevice;
				g_psFirstDevice = psDevice;
			}
			UNLOCK( g_hMutex );
			load_device( psDevice );
		}
		pzPath[nPathLen] = '\0';	// Remove leaf name
	}
	close( nDir );
      out:
	LOCK( g_hMutex );
	/* the pause before the next scan counts from the end of this one: a
	   scan that took longer than the pause was started again at once */
	psParentNode->fn_nLastScanTime = get_system_time();
	end_loading( &psParentNode->fn_hScanner );
	UNLOCK( g_hMutex );
}

void init_boot_device( const char *pzPath )
{
	Device_s *psDevice = kmalloc( sizeof( Device_s ), MEMF_KERNEL | MEMF_CLEAR );

	if ( psDevice == NULL )
	{
		printk( "Error: init_boot_device() no memory for device entry\n" );
		return;
	}

	strcpy( psDevice->d_zPath, pzPath );
	psDevice->d_psOps = NULL;
	psDevice->d_nDeviceID = g_nDeviceID++;
	atomic_set( &psDevice->d_nNodeCount, 0 );
	atomic_set( &psDevice->d_nOpenCount, 0 );
	psDevice->d_nDriverImage = -1;
	psDevice->d_nImgInode = -1;
	psDevice->d_nImgDeviceNum = -1;
	psDevice->d_nMTime = -1;
	psDevice->d_psFirstNode = NULL;
	psDevice->d_hLoader = -1;

	LOCK( g_hMutex );
	psDevice->d_psNext = g_psFirstDevice;
	g_psFirstDevice = psDevice;
	UNLOCK( g_hMutex );

	load_device( psDevice );
}


/* The child of psParent named pzName, or NULL. Called with devfs_lock
 * held. */
static FileNode_s *dfs_find_child( FileNode_s *psParent, const char *pzName, int nNameLen )
{
	FileNode_s *psNode;

	for ( psNode = psParent->fn_psFirstChild; NULL != psNode; psNode = psNode->fn_psNextSibling )
	{
		if ( strlen( psNode->fn_zName ) == nNameLen && strncmp( psNode->fn_zName, pzName, nNameLen ) == 0 )
		{
			break;
		}
	}
	return ( psNode );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_mount( kdev_t nDevNum, const char *pzDevPath, uint32 nFlags, const void *pArgs, int nArgLen, void **ppVolData, ino_t *pnRootIno )
{
	DevVolume_s *psVolume = kmalloc( sizeof( DevVolume_s ), MEMF_KERNEL | MEMF_CLEAR );
	FileNode_s *psRootNode;

	if ( ( psRootNode = kmalloc( sizeof( FileNode_s ), MEMF_KERNEL | MEMF_CLEAR ) ) )
	{
		psRootNode->fn_zName[0] = '\0';
		psRootNode->fn_nLinkCount = 1;
		psRootNode->fn_hScanner = -1;

		psRootNode->fn_nMode = S_IFDIR | 0755;
		psRootNode->fn_nInodeNum = DEVFS_ROOT;

		psRootNode->fn_psNextSibling = NULL;
		psRootNode->fn_psParent = NULL;

		psVolume->psRootNode = psRootNode;
		psVolume->nDevNum = nDevNum;

		psVolume->psDevNullNode = dfs_create_node( psRootNode, "null", 4, S_IFCHR | S_IRUGO | S_IWUGO );
		dfs_unhash_node( psVolume->psDevNullNode );
		psVolume->psDevNullNode->fn_nInodeNum = DEVFS_DEVNULL;

		psVolume->psDevZeroNode = dfs_create_node( psRootNode, "zero", 4, S_IFCHR | S_IRUGO | S_IWUGO );
		dfs_unhash_node( psVolume->psDevZeroNode );
		psVolume->psDevZeroNode->fn_nInodeNum = DEVFS_DEVZERO;

		psVolume->psDevTTYNode = dfs_create_node( psRootNode, "tty", 4, S_IFCHR | S_IRUGO | S_IWUGO );
		dfs_unhash_node( psVolume->psDevTTYNode );
		psVolume->psDevTTYNode->fn_nInodeNum = DEVFS_DEVTTY;

		g_psVolume = psVolume;

		*pnRootIno = DEVFS_ROOT;
		*ppVolData = psVolume;

		return ( true );
	}
	return ( false );
}

/* Whether the driver of a device is in use, or loaded from its file as the
 * file is now, so that its directory need not be scanned for it. A driver
 * that a thread is loading is neither: the scan waits for that thread. */
static bool device_is_current( Device_s *psDevice )
{
	struct stat sStat;
	bool bCurrent = false;

	if ( stat( psDevice->d_zPath, &sStat ) < 0 )
	{
		return ( false );
	}
	LOCK( g_hMutex );
	if ( psDevice->d_hLoader == -1 )
	{
		if ( atomic_read( &psDevice->d_nOpenCount ) > 0 )
		{
			bCurrent = true;
		}
		else if ( psDevice->d_nDriverImage >= 0 && psDevice->d_nImgDeviceNum == sStat.st_dev && psDevice->d_nImgInode == sStat.st_ino
			&& psDevice->d_nMTime == sStat.st_mtime )
		{
			bCurrent = true;
		}
	}
	UNLOCK( g_hMutex );
	return ( bCurrent );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_lookup( void *pVolume, void *pParent, const char *pzName, int nNameLen, ino_t *pnResInode )
{
	FileNode_s *psParentNode = pParent;
	FileNode_s *psNode;
	Device_s *psDevice = NULL;
	char zPath[256];
	int nPathLen;

	*pnResInode = 0;
	if ( nNameLen == 2 && '.' == pzName[0] && '.' == pzName[1] )
	{
		LOCK( g_hMutex );
		if ( NULL != psParentNode->fn_psParent )
		{
			*pnResInode = psParentNode->fn_psParent->fn_nInodeNum;
		}
		UNLOCK( g_hMutex );
		if ( 0 == *pnResInode )
		{
			return ( -ENOENT );
		}
	}

	if ( begin_driver_lookup() )
	{
		sys_get_system_path( zPath, 256 );

		nPathLen = strlen( zPath );

		if ( '/' != zPath[nPathLen - 1] )
		{
			zPath[nPathLen] = '/';
			zPath[nPathLen + 1] = '\0';
		}
		
		strcat( zPath, "system/drivers/dev/" );

		/* Look if we already have a driver for this device */
		LOCK( g_hMutex );
		psNode = dfs_find_child( psParentNode, pzName, nNameLen );
		if ( psNode != NULL )
		{
			psDevice = psNode->fn_psDevice;
		}
		get_node_path( psParentNode, zPath );
		UNLOCK( g_hMutex );
		if ( psDevice == NULL || device_is_current( psDevice ) == false )
		{
			scan_driver_dir( psParentNode, zPath, sizeof( zPath ) );
		}
		end_driver_lookup();
	}

	LOCK( g_hMutex );
	psNode = dfs_find_child( psParentNode, pzName, nNameLen );
	if ( psNode != NULL )
	{
		*pnResInode = psNode->fn_nInodeNum;
	}
	UNLOCK( g_hMutex );
	if ( 0L != *pnResInode )
	{
		return ( 0 );
	}
	else
	{
		return ( -ENOENT );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/*
 * Disks: their drivers read and write whole sectors only, where Linux, and
 * so the programs we run, can read and write a disk device at any position
 * and any length. A read or a write that does not start and end on a
 * sector is done here: the sectors at its ends go through a buffer of
 * sector size, a write reading them first and putting them back merged;
 * the whole sectors between go to the driver as they are. The first such
 * read or write asks the driver for its sector size, once for each device,
 * and a device that has none, a terminal among them, is given everything as
 * it comes. A merged sector is not written as one
 * step with the read before it: two programs writing parts of one sector at
 * once can lose one of the writes.
 */
static int dfs_sector_size( FileNode_s *psNode, const DeviceOperations_s *psOps, void *pCookie )
{
	device_geometry sGeo;
	FileNode_s *psTop;

	if ( psNode->fn_nSectorSize != 0 )
	{
		return ( ( psNode->fn_nSectorSize > 0 ) ? psNode->fn_nSectorSize : 0 );
	}
	psNode->fn_nSectorSize = -1;
	if ( psNode->fn_psTty != NULL || psOps == NULL || psOps->ioctl == NULL )
	{
		return ( 0 );
	}
	/* Only disks have sectors, and every disk driver puts its nodes
	 * under /dev/disk: other drivers are not asked, as some log a
	 * question they do not know. */
	for ( psTop = psNode; psTop->fn_psParent != NULL && psTop->fn_psParent->fn_psParent != NULL; psTop = psTop->fn_psParent )
		;
	if ( psTop->fn_psParent == NULL || strcmp( psTop->fn_zName, "disk" ) != 0 )
	{
		return ( 0 );
	}
	if ( psOps->ioctl( psNode->fn_pDevNode, pCookie, IOCTL_GET_DEVICE_GEOMETRY, &sGeo, true ) < 0 )
	{
		return ( 0 );
	}
	if ( sGeo.bytes_per_sector < 2 || sGeo.bytes_per_sector > 4096 || ( sGeo.bytes_per_sector & ( sGeo.bytes_per_sector - 1 ) ) != 0 )
	{
		return ( 0 );
	}
	psNode->fn_nSectorSize = sGeo.bytes_per_sector;
	return ( sGeo.bytes_per_sector );
}

static int dfs_partial_read( FileNode_s *psNode, const DeviceOperations_s *psOps, void *pCookie, int nSector, off_t nPos, void *pBuf, size_t nLen )
{
	uint8 *pnSector;
	size_t nDone = 0;
	int nError = 0;

	pnSector = kmalloc( nSector, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if ( pnSector == NULL )
	{
		return ( -ENOMEM );
	}
	while ( nDone < nLen )
	{
		off_t nOffset = nPos & ( nSector - 1 );
		size_t nNow;
		int nGot;

		if ( nOffset == 0 && nLen - nDone >= nSector )
		{
			/* the whole sectors in the middle */
			nNow = ( nLen - nDone ) & ~( size_t )( nSector - 1 );
			nGot = psOps->read( psNode->fn_pDevNode, pCookie, nPos, ( uint8 * )pBuf + nDone, nNow );
			if ( nGot < 0 )
			{
				nError = nGot;
				break;
			}
			nDone += nGot;
			nPos += nGot;
			if ( nGot != nNow )
			{
				break;
			}
			continue;
		}
		nNow = nSector - nOffset;
		if ( nNow > nLen - nDone )
		{
			nNow = nLen - nDone;
		}
		nGot = psOps->read( psNode->fn_pDevNode, pCookie, nPos - nOffset, pnSector, nSector );
		if ( nGot < 0 )
		{
			nError = nGot;
			break;
		}
		if ( nGot <= nOffset )
		{
			break;	/* the end of the device */
		}
		if ( nNow > nGot - nOffset )
		{
			nNow = nGot - nOffset;
		}
		memcpy( ( uint8 * )pBuf + nDone, pnSector + nOffset, nNow );
		nDone += nNow;
		nPos += nNow;
		if ( nGot != nSector )
		{
			break;
		}
	}
	kfree( pnSector );
	return ( nDone > 0 ? nDone : nError );
}

static int dfs_partial_write( FileNode_s *psNode, const DeviceOperations_s *psOps, void *pCookie, int nSector, off_t nPos, const void *pBuf, size_t nLen )
{
	uint8 *pnSector;
	size_t nDone = 0;
	int nError = 0;

	if ( psOps->read == NULL )
	{
		return ( -EINVAL );
	}
	pnSector = kmalloc( nSector, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if ( pnSector == NULL )
	{
		return ( -ENOMEM );
	}
	while ( nDone < nLen )
	{
		off_t nOffset = nPos & ( nSector - 1 );
		size_t nNow;
		int nGot;

		if ( nOffset == 0 && nLen - nDone >= nSector )
		{
			nNow = ( nLen - nDone ) & ~( size_t )( nSector - 1 );
			nGot = psOps->write( psNode->fn_pDevNode, pCookie, nPos, ( const uint8 * )pBuf + nDone, nNow );
			if ( nGot < 0 )
			{
				nError = nGot;
				break;
			}
			nDone += nGot;
			nPos += nGot;
			if ( nGot != nNow )
			{
				break;
			}
			continue;
		}
		nNow = nSector - nOffset;
		if ( nNow > nLen - nDone )
		{
			nNow = nLen - nDone;
		}
		nGot = psOps->read( psNode->fn_pDevNode, pCookie, nPos - nOffset, pnSector, nSector );
		if ( nGot < 0 )
		{
			nError = nGot;
			break;
		}
		if ( nGot != nSector )
		{
			nError = -ENOSPC;	/* past the end of the device */
			break;
		}
		memcpy( pnSector + nOffset, ( const uint8 * )pBuf + nDone, nNow );
		nGot = psOps->write( psNode->fn_pDevNode, pCookie, nPos - nOffset, pnSector, nSector );
		if ( nGot < 0 )
		{
			nError = nGot;
			break;
		}
		if ( nGot != nSector )
		{
			break;
		}
		nDone += nNow;
		nPos += nNow;
	}
	kfree( pnSector );
	return ( nDone > 0 ? nDone : nError );
}

static size_t dfs_vector_length( const struct iovec *psVector, size_t nCount )
{
	size_t nLen = 0;
	size_t i;

	for ( i = 0; i < nCount; ++i )
	{
		nLen += psVector[i].iov_len;
	}
	return ( nLen );
}

static int dfs_write( void *pVolume, void *pNode, void *pCookie, off_t nPos, const void *pBuf, size_t nLen );

/*
 * A vector that is not of whole sectors and holds at most 64 KiB, as C's
 * stdio reads and writes (a part of the program's buffer and one of its
 * own): the sectors it touches go through one buffer in one read of the
 * driver, and for a write one write after it, where buffer by buffer each
 * end of each buffer would be a read of its own. Returns -ENOEXEC for a
 * vector this does not take.
 */
#define DFS_VECTOR_BOUNCE	( 64 * 1024 )

static int dfs_vector_partial( FileNode_s *psNode, const DeviceOperations_s *psOps, void *pCookie, int nSector, off_t nPos, const struct iovec *psVector, size_t nCount, bool bWrite )
{
	size_t nLen = dfs_vector_length( psVector, nCount );
	off_t nStart = nPos & ~( off_t )( nSector - 1 );
	size_t nSpan = ( ( nPos + nLen + nSector - 1 ) & ~( off_t )( nSector - 1 ) ) - nStart;
	size_t nOffset = nPos - nStart;
	size_t nDone = 0;
	uint8 *pnBuf;
	size_t i;
	int nGot;

	if ( nLen == 0 || nSpan > DFS_VECTOR_BOUNCE || psOps->read == NULL )
	{
		return ( -ENOEXEC );
	}
	pnBuf = kmalloc( nSpan, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if ( pnBuf == NULL )
	{
		return ( -ENOEXEC );
	}
	nGot = psOps->read( psNode->fn_pDevNode, pCookie, nStart, pnBuf, nSpan );
	if ( nGot < 0 || ( bWrite && nGot != nSpan ) )
	{
		kfree( pnBuf );
		return ( nGot < 0 ? nGot : -ENOSPC );
	}
	if ( !bWrite )
	{
		/* a read stops at the end of the device */
		size_t nHave = nGot > nOffset ? nGot - nOffset : 0;

		for ( i = 0; i < nCount && nDone < nHave; ++i )
		{
			size_t nNow = psVector[i].iov_len;

			if ( nNow > nHave - nDone )
			{
				nNow = nHave - nDone;
			}
			memcpy( psVector[i].iov_base, pnBuf + nOffset + nDone, nNow );
			nDone += nNow;
		}
		kfree( pnBuf );
		return ( nDone );
	}
	for ( i = 0; i < nCount; ++i )
	{
		memcpy( pnBuf + nOffset + nDone, psVector[i].iov_base, psVector[i].iov_len );
		nDone += psVector[i].iov_len;
	}
	nGot = psOps->write( psNode->fn_pDevNode, pCookie, nStart, pnBuf, nSpan );
	kfree( pnBuf );
	if ( nGot < 0 )
	{
		return ( nGot );
	}
	return ( nGot == nSpan ? nLen : -EIO );
}

/* the sector size, if the read or write of nLen at nPos is not of whole sectors of a disk */
static int dfs_unaligned( FileNode_s *psNode, const DeviceOperations_s *psOps, void *pCookie, off_t nPos, size_t nLen )
{
	int nSector;

	if ( ( ( nPos | nLen ) & 511 ) == 0 )
	{
		return ( 0 );	/* whole sectors of every size a disk of ours has */
	}
	nSector = dfs_sector_size( psNode, psOps, pCookie );
	if ( nSector == 0 || ( ( nPos | nLen ) & ( nSector - 1 ) ) == 0 )
	{
		return ( 0 );
	}
	return ( nSector );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_read( void *pVolume, void *pNode, void *pCookie, off_t nPos, void *pBuf, size_t nLen )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;

	if ( psNode->fn_nInodeNum == DEVFS_DEVNULL )
	{
		return ( 0 );
	}
	else if ( psNode->fn_nInodeNum == DEVFS_DEVZERO )
	{
		memset( pBuf, 0, nLen );
		return ( nLen );
	}
	else if ( psOps != NULL && psOps->read != NULL )
	{
		int nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, nLen );

		if ( nSector != 0 )
		{
			return ( dfs_partial_read( psNode, psOps, pCookie, nSector, nPos, pBuf, nLen ) );
		}
		nError = psOps->read( psNode->fn_pDevNode, pCookie, nPos, pBuf, nLen );
	}
	return ( nError );
}

static int dfs_readv( void *pVolume, void *pNode, void *pCookie, off_t nPos, const struct iovec *psVector, size_t nCount )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;
	int nSector = 0;

	if ( psNode->fn_nInodeNum == DEVFS_DEVNULL )
	{
		return ( 0 );
	}
	else if ( psNode->fn_nInodeNum == DEVFS_DEVZERO )
	{
		int nLen = 0;
		int i;

		for ( i = 0; i < nCount; ++i )
		{
			memset( psVector[i].iov_base, 0, psVector[i].iov_len );
			nLen += psVector[i].iov_len;
		}
		return ( nLen );
	}
	else if ( psOps != NULL && psOps->readv != NULL && ( nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, dfs_vector_length( psVector, nCount ) ) ) == 0 )
	{
		nError = psOps->readv( psNode->fn_pDevNode, pCookie, nPos, psVector, nCount );
	}
	else if ( psOps != NULL && psOps->read != NULL &&
		  ( nSector != 0 || ( nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, dfs_vector_length( psVector, nCount ) ) ) != 0 ) &&
		  ( nError = dfs_vector_partial( psNode, psOps, pCookie, nSector, nPos, psVector, nCount, false ) ) != -ENOEXEC )
	{
		/* done in one buffer */
	}
	else if ( psOps != NULL && psOps->read != NULL )
	{
		nError = 0;
		/* The driver has no readv, or the vector is not of whole sectors:
		 * read the buffers one by one */
		size_t i;

		for ( i = 0; i < nCount; ++i )
		{
			int nCurSize = dfs_read( pVolume, pNode, pCookie, nPos + nError, psVector[i].iov_base, psVector[i].iov_len );

			if ( nCurSize < 0 )
			{
				if ( nError == 0 )
				{
					nError = nCurSize;
				}
				break;
			}
			nError += nCurSize;
			if ( nCurSize != psVector[i].iov_len )
			{
				break;
			}
			/* a device that gave something is not waited for again */
			if ( nError > 0 && psOps->add_select_req != NULL )
			{
				break;
			}
		}
	}
	else
	{
		nError = -ENOSYS;
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_write( void *pVolume, void *pNode, void *pCookie, off_t nPos, const void *pBuf, size_t nLen )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;

	if ( psNode->fn_nInodeNum == DEVFS_DEVNULL || psNode->fn_nInodeNum == DEVFS_DEVZERO )
	{
		return ( nLen );
	}
	else if ( psOps != NULL && psOps->write != NULL )
	{
		int nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, nLen );

		if ( nSector != 0 )
		{
			return ( dfs_partial_write( psNode, psOps, pCookie, nSector, nPos, pBuf, nLen ) );
		}
		nError = psOps->write( psNode->fn_pDevNode, pCookie, nPos, pBuf, nLen );
	}
	else
	{
		nError = -ENOSYS;
	}
	return ( nError );
}

static int dfs_writev( void *pVolume, void *pNode, void *pCookie, off_t nPos, const struct iovec *psVector, size_t nCount )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;
	int nSector = 0;

	if ( psNode->fn_nInodeNum == DEVFS_DEVNULL || psNode->fn_nInodeNum == DEVFS_DEVZERO )
	{
		int nLen = 0;
		int i;

		for ( i = 0; i < nCount; ++i )
		{
			nLen += psVector[i].iov_len;
		}
		return ( nLen );
	}
	else if ( psOps != NULL && psOps->writev != NULL && ( nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, dfs_vector_length( psVector, nCount ) ) ) == 0 )
	{
		nError = psOps->writev( psNode->fn_pDevNode, pCookie, nPos, psVector, nCount );
	}
	else if ( psOps != NULL && psOps->write != NULL &&
		  ( nSector != 0 || ( nSector = dfs_unaligned( psNode, psOps, pCookie, nPos, dfs_vector_length( psVector, nCount ) ) ) != 0 ) &&
		  ( nError = dfs_vector_partial( psNode, psOps, pCookie, nSector, nPos, psVector, nCount, true ) ) != -ENOEXEC )
	{
		/* done in one buffer */
	}
	else if ( psOps != NULL && psOps->write != NULL )
	{
		nError = 0;
		/* The driver has no writev, or the vector is not of whole sectors:
		 * write the buffers one by one */
		size_t i;

		for ( i = 0; i < nCount; ++i )
		{
			int nCurSize = dfs_write( pVolume, pNode, pCookie, nPos + nError, psVector[i].iov_base, psVector[i].iov_len );

			if ( nCurSize < 0 )
			{
				if ( nError == 0 )
				{
					nError = nCurSize;
				}
				break;
			}
			nError += nCurSize;
			if ( nCurSize != psVector[i].iov_len )
			{
				break;
			}
		}
	}
	else
	{
		nError = -ENOSYS;
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_ioctl( void *pVolume, void *pNode, void *pCookie, int nCmd, void *pBuf, bool bFromKernel )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = -ENOTTY;

	switch ( nCmd )
	{
	case IOCTL_GET_DEVICE_PATH:
		{
			FileNode_s *psTmp;
			int nNameLen = 4;
			char zPath[PATH_MAX];

			strcpy( zPath, "/dev" );

			LOCK( g_hMutex );
			for ( psTmp = psNode; psTmp->fn_psParent != NULL; psTmp = psTmp->fn_psParent )
			{
				nNameLen += strlen( psTmp->fn_zName ) + 1;
			}
			if ( nNameLen >= PATH_MAX )
			{
				nError = -ENAMETOOLONG;
				UNLOCK( g_hMutex );
				break;
			}
			nError = nNameLen;
			zPath[nNameLen] = '\0';

			for ( psTmp = psNode; psTmp->fn_psParent != NULL; psTmp = psTmp->fn_psParent )
			{
				int nLen = strlen( psTmp->fn_zName );

				nNameLen -= nLen;
				memcpy( zPath + nNameLen, psTmp->fn_zName, nLen );
				zPath[--nNameLen] = '/';
			}
			UNLOCK( g_hMutex );
			if ( bFromKernel )
			{
				memcpy( pBuf, zPath, nError + 1 );
			}
			else
			{
				if ( memcpy_to_user( pBuf, zPath, nError + 1 ) < 0 )
				{
					nError = -EFAULT;
				}
			}
			break;
		}
	case IOCTL_GET_DEVICE_HANDLE:
		{
			if ( psNode->fn_nDeviceHandle < 0 )
			{
				nError = -EFAULT;
			}
			else
			{
				memcpy_to_user( pBuf, &psNode->fn_nDeviceHandle, sizeof( int ) );
				nError = 0;
			}
			break;
		}
	default:
		if ( psOps != NULL && psOps->ioctl != NULL )
		{
			nError = psOps->ioctl( psNode->fn_pDevNode, pCookie, nCmd, pBuf, bFromKernel );
		}
		break;
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int dfs_read_dir( void *pVolume, void *pNode, void *pCookie, int nPos, struct kernel_dirent *psFileInfo, size_t nBufSize )
{
	FileNode_s *psParentNode = pNode;
	FileNode_s *psNode;
	int nCurPos = nPos;
	int nFound = 0;

	LOCK( g_hMutex );
	for ( psNode = psParentNode->fn_psFirstChild; NULL != psNode; psNode = psNode->fn_psNextSibling )
	{
		if ( nCurPos == 0 )
		{
			strcpy( psFileInfo->d_name, psNode->fn_zName );
			psFileInfo->d_namlen = strlen( psFileInfo->d_name );
			psFileInfo->d_ino = psNode->fn_nInodeNum;
			nFound = 1;
			break;
		}
		nCurPos--;
	}
	UNLOCK( g_hMutex );
	return ( nFound );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/* What is written to a device has reached its driver when the write
 * returns: there is nothing kept here to write. */
static int dfs_fsync( void *pVolume, void *pNode )
{
	return ( 0 );
}

static int dfs_rstat( void *pVolume, void *pNode, struct stat *psStat )
{
	DevVolume_s *psVolume = pVolume;
	FileNode_s *psNode = pNode;

	psStat->st_ino = psNode->fn_nInodeNum;
	psStat->st_dev = psVolume->nDevNum;
	psStat->st_size = psNode->fn_nSize;
	psStat->st_mode = psNode->fn_nMode;
	psStat->st_nlink = psNode->fn_nLinkCount;
	psStat->st_atime = 0;
	psStat->st_mtime = 0;
	psStat->st_ctime = 0;
	psStat->st_uid = 0;
	psStat->st_gid = 0;

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_open( void *pVolume, void *pNode, int nMode, void **ppCookie )
{
	FileNode_s *psNode = pNode;
	Device_s *psDevice = psNode->fn_psDevice;
	const DeviceOperations_s *psOps;
	int nError = 0;

	/* The open is counted before the driver is called, so that no other
	 * thread loads the driver again meanwhile (do_load_device()); an open
	 * that comes while another thread loads or unloads the driver waits. */
	LOCK( g_hMutex );
	if ( psDevice != NULL )
	{
		nError = wait_for_loader( &psDevice->d_hLoader );
	}
	psOps = psNode->fn_psOps;
	/* Every open of a driver's node counts, whether the driver has an open
	 * or not, and dfs_Close() takes it back: also for a node deleted
	 * meanwhile, which cannot be opened any more. */
	if ( nError >= 0 && psDevice != NULL )
	{
		if ( psOps == NULL )
		{
			nError = -ENOENT;	/* its name went with it */
		}
		else
		{
			atomic_inc( &psDevice->d_nOpenCount );
		}
	}
	UNLOCK( g_hMutex );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = 0;

	if ( psOps != NULL && psOps->open != NULL )
	{
		nError = psOps->open( psNode->fn_pDevNode, nMode, ppCookie );
		if ( nError < 0 && psDevice != NULL )
		{
			atomic_dec( &psDevice->d_nOpenCount );
		}
		if ( nError >= 0 && psNode->fn_psTty != NULL )
		{
			// A device becomes a controlling terminal only when asked to (TIOCSCTTY)
			tty_open( psNode->fn_psTty, ( ( DevVolume_s * )pVolume )->nDevNum, psNode->fn_nInodeNum, nMode | O_NOCTTY );
		}
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_Close( void *pVolume, void *pNode, void *pCookie )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;

	if ( psOps != NULL && psOps->close != NULL )
	{
		nError = psOps->close( psNode->fn_pDevNode, pCookie );
	}
	if ( psNode->fn_psDevice != NULL )
	{
		atomic_dec( &psNode->fn_psDevice->d_nOpenCount );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_read_inode( void *pVolume, ino_t nInodeNum, void **ppNode )
{
	DevVolume_s *psVolume = pVolume;
	FileNode_s *psNode;

	/* Found and marked as loaded at once: delete_device_node() frees a
	   node that is not loaded. */
	LOCK( g_hMutex );
	switch ( nInodeNum )
	{
	case DEVFS_ROOT:
		psNode = psVolume->psRootNode;
		break;
	case DEVFS_DEVNULL:
		psNode = psVolume->psDevNullNode;
		break;
	case DEVFS_DEVZERO:
		psNode = psVolume->psDevZeroNode;
		break;
	case DEVFS_DEVTTY:
		psNode = psVolume->psDevTTYNode;
		break;
	default:
		/* NULL for a node that went after dfs_lookup() found it */
		psNode = dfs_find_inode( nInodeNum );
		break;
	}
	if ( NULL != psNode )
	{
		kassertw( false == psNode->fn_bIsLoaded );
		psNode->fn_bIsLoaded = true;
	}
	UNLOCK( g_hMutex );

	if ( NULL != psNode )
	{
		if ( begin_driver_lookup() )
		{
			char zPath[256];
			int nPathLen;
			Device_s *psDevice;

			sys_get_system_path( zPath, 256 );

			nPathLen = strlen( zPath );

			if ( '/' != zPath[nPathLen - 1] )
			{
				zPath[nPathLen] = '/';
				zPath[nPathLen + 1] = '\0';
			}
			
			strcat( zPath, "system/drivers/dev/" );
			LOCK( g_hMutex );
			get_node_path( psNode, zPath );
			psDevice = psNode->fn_psDevice;
			UNLOCK( g_hMutex );
			/* Check if already loaded */
			if ( psDevice == NULL || device_is_current( psDevice ) == false )
			{
				scan_driver_dir( psNode, zPath, sizeof( zPath ) );
			}
			end_driver_lookup();
		}

		*ppNode = psNode;
		return ( 0 );
	}
	else
	{
		*ppNode = NULL;
		return ( -ENOENT );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_write_inode( void *pVolData, void *pNode )
{
	FileNode_s *psNode = pNode;

	/* with the lock, so that this or delete_device_node() frees the node,
	   not both */
	LOCK( g_hMutex );
	psNode->fn_bIsLoaded = false;

	if ( 0 == psNode->fn_nLinkCount )
	{
		printk( "dfs_write_inode() : Deleting node <%s>\n", psNode->fn_zName );

		if ( NULL != psNode->fn_pzSymLinkPath )
		{
			kfree( psNode->fn_pzSymLinkPath );
		}
		kfree( psNode );
	}
	UNLOCK( g_hMutex );
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_mkdir( void *pVolume, void *pParent, const char *pzName, int nNameLen, int nPerms )
{
	FileNode_s *psParentNode = pParent;
	int nError = 0;

	LOCK( g_hMutex );
	if ( dfs_find_child( psParentNode, pzName, nNameLen ) != NULL )
	{
		nError = -EEXIST;
	}
	else if ( dfs_create_node( psParentNode, pzName, nNameLen, S_IFDIR | 0755 ) == NULL )
	{
		nError = -1;
	}
	UNLOCK( g_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_rmdir( void *pVolData, void *pParentNode, const char *pzName, int nNameLen )
{
	FileNode_s *psParent = pParentNode;
	FileNode_s *psNode = NULL;
	FileNode_s **ppsTmp;
	int nError = -ENOENT;

	LOCK( g_hMutex );
	for ( ppsTmp = &psParent->fn_psFirstChild; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->fn_psNextSibling ) )
	{
		if ( strlen( ( *ppsTmp )->fn_zName ) == nNameLen && strncmp( ( *ppsTmp )->fn_zName, pzName, nNameLen ) == 0 )
		{
			psNode = *ppsTmp;
			if ( psNode->fn_psFirstChild != NULL || S_ISDIR( psNode->fn_nMode ) == false )
			{
				psNode = NULL;
				break;
			}

			*ppsTmp = psNode->fn_psNextSibling;
			nError = 0;
			break;
		}
	}

	if ( NULL != psNode )
	{
		psNode->fn_psParent = NULL;
		psNode->fn_nLinkCount--;
		dfs_unhash_node( psNode );

		kassertw( 0 == psNode->fn_nLinkCount );

		if ( false == psNode->fn_bIsLoaded )
		{
			printk( "dfs_rmdir() : Delete node <%s>\n", pzName );
			if ( NULL != psNode->fn_pzSymLinkPath )
			{
				kfree( psNode->fn_pzSymLinkPath );
			}
			kfree( psNode );
		}
	}
	UNLOCK( g_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_unlink( void *pVolData, void *pParentNode, const char *pzName, int nNameLen )
{
	return ( -ENOSYS );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/
static int dfs_symlink( void *pVolume, void *pParentNode, const char *pzName, int nNameLen, const char *pzNewPath )
{
	FileNode_s *psParent = pParentNode;
	FileNode_s *psNode;
	char *pzLinkPath;
	int nError = 0;

	/* the node is seen once it is made: it has its path by then */
	pzLinkPath = kmalloc( strlen( pzNewPath ) + 1, MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( NULL == pzLinkPath )
	{
		return ( -ENOMEM );
	}
	strcpy( pzLinkPath, pzNewPath );

	LOCK( g_hMutex );
	if ( dfs_find_child( psParent, pzName, nNameLen ) != NULL )
	{
		nError = -EEXIST;
	}
	else if ( ( psNode = dfs_create_node( psParent, pzName, nNameLen, S_IFLNK | S_IRWXUGO ) ) != NULL )
	{
		psNode->fn_pzSymLinkPath = pzLinkPath;
		pzLinkPath = NULL;
	}
	else
	{
		nError = -ENOMEM;
	}
	UNLOCK( g_hMutex );
	if ( NULL != pzLinkPath )
	{
		kfree( pzLinkPath );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int dfs_readlink( void *pVolume, void *pNode, char *pzBuf, size_t nBufSize )
{
	FileNode_s *psNode = pNode;

	if ( NULL != psNode->fn_pzSymLinkPath )
	{
		strncpy( pzBuf, psNode->fn_pzSymLinkPath, nBufSize );
		pzBuf[nBufSize - 1] = '\0';
		return ( strlen( pzBuf ) );
	}
	else
	{
		return ( -EINVAL );
	}
}

/**
 * \par Description:
 * Passes through the add select request message to the underlying device
 * driver, if supported.  If the underlying device driver does not support
 * adding select requests, then the select request signalled as completed and
 * discarded.
 */
int dfs_add_select_req( void *pVolume, void *pNode, void *pCookie, SelectRequest_s *psRequest )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;

	kerndbg( KERN_DEBUG, "dfs_add_select_req( 0x%8.8lX, 0x%8.8lX, 0x%8.8lX, 0x%8.8lX )\n", ( uint32 )pVolume, ( uint32 )pNode, ( uint32 )pCookie, ( uint32 )psRequest );

	if ( psNode->fn_nInodeNum == DEVFS_DEVNULL || psNode->fn_nInodeNum == DEVFS_DEVZERO || psOps == NULL || psOps->add_select_req == NULL )
	{
		kerndbg( KERN_DEBUG, "dfs_add_select_req(): Handling add_select_req internally.\n" );

    /**
     * Assume reads/writes will always be successful on special devices or
     * those that don't support add_select_req.
     */
		if ( psRequest->sr_nMode == SELECT_READ || psRequest->sr_nMode == SELECT_WRITE )
		{
			psRequest->sr_bReady = true;
			unlock_semaphore( psRequest->sr_hSema );
		}
	}
	else
	{
		kerndbg( KERN_DEBUG, "dfs_add_select_req(): Passing add_select_req to node.\n" );

		nError = psOps->add_select_req( psNode->fn_pDevNode, pCookie, psRequest );
	}

	return ( nError );
}

/**
 * \par Description:
 * Pass through remove select request messages to the underlying driver
 * where supported.
 */
int dfs_rem_select_req( void *pVolume, void *pNode, void *pCookie, SelectRequest_s *psRequest )
{
	FileNode_s *psNode = pNode;
	const DeviceOperations_s *psOps = dfs_ops( psNode );
	int nError = 0;

	kerndbg( KERN_INFO, "dfs_rem_select_req( 0x%8.8lX, 0x%8.8lX, 0x%8.8lX, 0x%8.8lX )\n", ( uint32 )pVolume, ( uint32 )pNode, ( uint32 )pCookie, ( uint32 )psRequest );

	if ( psNode->fn_nInodeNum != DEVFS_DEVNULL && psNode->fn_nInodeNum != DEVFS_DEVZERO && psOps != NULL && psOps->rem_select_req != NULL )
	{
		kerndbg( KERN_DEBUG, "dfs_rem_select_req(): Passing rem_select_req to node.\n" );

		nError = psOps->rem_select_req( psNode->fn_pDevNode, pCookie, psRequest );
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static FSOperations_s g_sOperations = {
	NULL,			// op_probe
	dfs_mount,		// op_mount
	NULL,			// op_unmount
	dfs_read_inode,
	dfs_write_inode,
	dfs_lookup,		/* Lookup             */
	NULL,			/* access             */
	NULL,			/* create,            */
	dfs_mkdir,		/* mkdir              */
	NULL,			/* mknod              */
	dfs_symlink,		/* symlink            */
	NULL,			/* link               */
	NULL,			/* rename             */
	dfs_unlink,		/* unlink             */
	dfs_rmdir,		/* rmdir              */
	dfs_readlink,		/* readlink           */
	NULL,			/* ppendir            */
	NULL,			/* closedir           */
	NULL,			/* RewindDir          */
	dfs_read_dir,		/* ReadDir            */
	dfs_open,		/* open               */
	dfs_Close,		/* close              */
	NULL,			/* FreeCookie         */
	dfs_read,		/* Read               */
	dfs_write,		/* Write              */
	dfs_readv,		/* op_readv           */
	dfs_writev,		/* op_writev          */
	dfs_ioctl,		/* ioctl              */
	NULL,			/* setflags           */
	dfs_rstat,
	NULL,			/* wstat              */
	dfs_fsync,		/* fsync              */
	NULL,			/* initialize         */
	NULL,			/* sync               */
	NULL,			/* rfsstat            */
	NULL,			/* wfsstat            */
	NULL,			/* isatty             */
	dfs_add_select_req,	/* add_select_req     */
	dfs_rem_select_req,	/* rem_select_req     */
	NULL,			/* open_attrdir       */
	NULL,			/* close_attrdir      */
	NULL,			/* rewind_attrdir     */
	NULL,			/* read_attrdir       */
	NULL,			/* remove_attr        */
	NULL,			/* rename_attr        */
	NULL,			/* stat_attr          */
	NULL,			/* write_attr         */
	NULL,			/* read_attr          */
	NULL,			/* open_indexdir      */
	NULL,			/* close_indexdir     */
	NULL,			/* rewind_indexdir    */
	NULL,			/* read_indexdir      */
	NULL,			/* create_index       */
	NULL,			/* remove_index       */
	NULL,			/* rename_index       */
	NULL,			/* stat_index         */
	NULL,			/* get_file_blocks    */
	NULL			/* truncate           */
};


/** Disable one device driver.
 * \ingroup DriverAPI
 * \par Description:
 *	Disables one device driver. The driver will be loaded again if 
 *  enable_devices_on_bus() is called. You need to be sure that the
 *  busmanager enables the device driver again if new devices are
 *  detected. This is true for PCI, USB and ACPI devices.
 *
 * \param nDeviceID
 *	Device id of the driver passed by device_init().
 * \param pzBus
 *  Busmanager name.
 * \return
 * \sa enable_devices_on_bus, enable_all_devices()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void disable_device_on_bus( int nDeviceID, const char* pzBus )
{
	Device_s *psDevice;
	DisabledDevice_s *psDisabled;

	if ( nDeviceID == BUILTIN_DEVICE_ID || pzBus == NULL )
		return;
	psDevice = find_device_by_id( nDeviceID );

	if ( psDevice == NULL )
		return;

	/* Look if the device is already disabled */
	LOCK( g_hMutex );
	psDisabled = g_psFirstDisabled;
	while ( psDisabled )
	{
		if ( strcmp( psDevice->d_zPath, psDisabled->dd_zPath ) == 0 )
		{
			UNLOCK( g_hMutex );
			return;
		}
		psDisabled = psDisabled->dd_psNext;
	}

	/* Add */
	psDisabled = kmalloc( sizeof( DisabledDevice_s ), MEMF_KERNEL | MEMF_CLEAR );
	strncpy( psDisabled->dd_zPath, psDevice->d_zPath, PATH_MAX );
	strncpy( psDisabled->dd_zBus, pzBus, MAX_BUSMANAGER_NAME_LENGTH );
	psDisabled->dd_psNext = g_psFirstDisabled;
	g_psFirstDisabled = psDisabled;

	printk( "Disabling device %s on bus %s\n", psDisabled->dd_zPath, pzBus );
	UNLOCK( g_hMutex );
}





/** Disable one PCI device driver.
 * \ingroup DriverAPI
 * \par Description:
 *	Disables one PCI device driver.
 * WARNING: This function will be removed in the futurue.
 *
 * \param nDeviceID
 *	Device id of the driver passed by device_init().
 * \return
 * \sa disable_device_on_bus()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void disable_device( int nDeviceID )
{
	return( disable_device_on_bus( nDeviceID, "pci" ) );
}

/** Enable all device drivers for devices on a specific bus.
 * \ingroup DriverAPI
 * \par Description:
 *	Enables all drivers which have been disabled 
 *  by calling disable_device_on_bus() with the same bus name.
 *
 * \return
 * \sa disable_device_on_bus()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void enable_devices_on_bus( const char* pzBus )
{
	/* Delete list */
	DisabledDevice_s **psDisabled = &g_psFirstDisabled;

	LOCK( g_hMutex );
	while ( *psDisabled )
	{
		DisabledDevice_s *psDevice = *psDisabled;		
		if( strncmp( psDevice->dd_zBus, pzBus, MAX_BUSMANAGER_NAME_LENGTH ) == 0 )
		{
			printk( "Reenabling device %s\n", psDevice->dd_zPath );
			*psDisabled = psDevice->dd_psNext;
			kfree( psDevice );
		}
		else
		{
			psDisabled = &psDevice->dd_psNext;
		}
	}
	UNLOCK( g_hMutex );

	kerndbg( KERN_DEBUG, "Enabled devices on bus %s\n", pzBus );
}


/** Enable all device drivers.
 * \ingroup DriverAPI
 * \par Description:
 *	Enables all drivers which have been disabled 
 *  by calling disable_device_on_bus().
 *
 * \return
 * \sa disable_device_on_bus()
 * \author	Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void enable_all_devices( void )
{
	/* Delete list */
	DisabledDevice_s *psDisabled;

	LOCK( g_hMutex );
	psDisabled = g_psFirstDisabled;
	while ( psDisabled )
	{
		DisabledDevice_s *psPrev = psDisabled;

		psDisabled = psDisabled->dd_psNext;
		kfree( psPrev );
	}
	g_psFirstDisabled = NULL;
	UNLOCK( g_hMutex );

	printk( "Enabling all devices\n" );
}

static int locate_parent_Node( const char *pzPath, bool bCreateDirs, const char **ppzName, int *pnNameLen, FileNode_s **ppsRes )
{
	FileNode_s *psParent = g_psVolume->psRootNode;
	const char *pzStart = pzPath;
	int nError;
	int i;

	for ( i = 0; pzPath[i] != '\0'; ++i )
	{
		if ( pzPath[i] == '/' )
		{
			FileNode_s *psTmp;
			int nLen;

			nLen = &pzPath[i] - pzStart;

			if ( nLen == 0 )
			{
				continue;
			}

			for ( psTmp = psParent->fn_psFirstChild; psTmp != NULL; psTmp = psTmp->fn_psNextSibling )
			{
				if ( strlen( psTmp->fn_zName ) == nLen && strncmp( psTmp->fn_zName, pzStart, nLen ) == 0 )
				{
					break;
				}
			}
			if ( psTmp != NULL && S_ISDIR( psTmp->fn_nMode ) == false )
			{
				printk( "Error: create_device_node() node %s already exists\n", pzPath );
				nError = -EEXIST;
				goto error1;
			}
			if ( psTmp == NULL )
			{
				if ( bCreateDirs )
				{
					psTmp = dfs_create_node( psParent, pzStart, nLen, S_IFDIR | 0755 );
					if ( psTmp == NULL )
					{
						printk( "Error: create_device_node() no memory for directory node %s\n", pzPath );
						nError = -ENOMEM;
						goto error1;
					}
				}
				else
				{
					nError = -ENOENT;
					goto error1;
				}
			}
			psParent = psTmp;
			pzStart = pzPath + i + 1;
		}
	}
	*pnNameLen = &pzPath[i] - pzStart;
	*ppzName = pzStart;
	*ppsRes = psParent;
	return ( 0 );
      error1:
	return ( nError );

}

static int link_device_node( const char *pzPath, FileNode_s *psNode )
{
	FileNode_s *psParent;
	const char *pzName;
	int nLen;
	FileNode_s *psTmp;
	int nError;

	nError = locate_parent_Node( pzPath, true, &pzName, &nLen, &psParent );

	if ( nError < 0 )
	{
		goto error1;
	}
	for ( psTmp = psParent->fn_psFirstChild; psTmp != NULL; psTmp = psTmp->fn_psNextSibling )
	{
		if ( strlen( psTmp->fn_zName ) == nLen && strncmp( psTmp->fn_zName, pzName, nLen ) == 0 )
		{
			printk( "Error: create_device_node() node %s already exists\n", pzName );
			nError = -EEXIST;
			goto error1;
		}
	}


	memcpy( psNode->fn_zName, pzName, nLen );
	psNode->fn_zName[nLen] = 0;

	psNode->fn_psNextSibling = psParent->fn_psFirstChild;
	psParent->fn_psFirstChild = psNode;
	psNode->fn_psParent = psParent;
	psNode->fn_nLinkCount = 1;
	return ( 0 );
      error1:
	return ( nError );

}

/* Who may open a device: the super user, as on Linux, as a disk or the
 * keyboard gives away everything. The exceptions are for all: random
 * numbers, sound, and to read it the list of the devices.
 */
static int get_device_mode( const char *pzPath )
{
	static const char *const apzForAll[] = { "random", "urandom", "audio/", "sound/" };
	int i;

	for ( i = 0; i < sizeof( apzForAll ) / sizeof( apzForAll[0] ); ++i )
	{
		if ( strncmp( pzPath, apzForAll[i], strlen( apzForAll[i] ) ) == 0 )
		{
			return ( S_IRUGO | S_IWUGO );
		}
	}
	if ( strcmp( pzPath, "devices" ) == 0 )
	{
		return ( S_IRUGO );
	}
	return ( S_IRUSR | S_IWUSR );
}

/** Publish a device node inside the /dev/ directory
 * \ingroup DriverAPI
 * \par Description:
 *	Device drivers can call this function to publish their device nodes
 *	inside the /dev/ directory. AtheOS has a very flexible and dynamic
 *	system for managing device nodes. A device driver can create, rename
 *	and delete nodes inside the /dev/ directory at any time.
 *	Normally a device driver will call create_device_node() during
 *	initialization and delete_device_node() when being deinitialized, but
 *	it can also create and delete nodes at other points if it for example
 *	controls some form of removable device that might be added or removed
 *	after the device driver has been loaded.
 *
 * \par Note:
 *
 * \param nDeviceID
 *	This is the unique device ID passed to the driver in the "device_init()"
 *	funcion.
 *
 * \param nDeviceHandle
 *  The device handle for your device. You can probably
 *  ask the bus manager to get it. If you do not have a handle then you can also
 *  pass -1.
 *
 * \param pzPath
 *	The path is relative to /dev/ and can specify directories in addition
 *	to the node name. For example "disk/scsi/hda/raw" will create a device
 *	node name "raw" inside /dev/disk/scsi/hda/". The path should not have
 *	any leading or trailing slashes.
 *
 * \param psOps
 *	Pointer to a DeviceOperations_s structure containing a list of
 *	function pointers that will be called by the kernel on behalf
 *	of the user of the device. Functions like read(), write(), ioctl(),
 *	etc. will be mapped more or less directly into calls into the
 *	device driver through these function pointers.
 *
 * \param pNodeCookie
 *	This is just a void pointer that the kernel will be associating with
 *	the device node and that will be passed back to the driver when
 *	calling functions in psOps (it will be passed to the psOps functions
 *	as the pNode parameter). This can be used by the driver to associate some
 *	private data with the device node.
 *
 * \return
 *	create_device_node() returns a handle that can later be used to rename
 *	the node with rename_device_node() or to delete the node with
 *	delete_device_node(). If the node is not deleted before the driver
 *	is unloaded it will be deleted automatically by the kernel.
 *
 * \sa delete_device_node(), rename_device_node()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int create_device_node( int nDeviceID, int nDeviceHandle, const char *pzPath, const DeviceOperations_s * psOps, void *pNodeCookie )
{
	Device_s *psDevice;
	FileNode_s *psTmp;
	int nError;

//    int               i;

	if ( nDeviceID != BUILTIN_DEVICE_ID )
	{
		psDevice = find_device_by_id( nDeviceID );
		if ( psDevice == NULL )
		{
			printk( "create_device_node() can't find device %d\n", nDeviceID );
			return ( -EINVAL );
		}
	}
	else
	{
		psDevice = NULL;
	}

	LOCK( g_hMutex );

	psTmp = kmalloc( sizeof( FileNode_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );
	if ( psTmp == NULL )
	{
		printk( "Error: create_device_node() no memory for device node %s\n", pzPath );
		nError = -ENOMEM;
		goto error1;
	}
	nError = link_device_node( pzPath, psTmp );
	if ( nError < 0 )
	{
		goto error2;
	}
	psTmp->fn_nMode = S_IFCHR | get_device_mode( pzPath );
	dfs_hash_node( psTmp );
	psTmp->fn_hScanner = -1;

	psTmp->fn_nDeviceHandle = nDeviceHandle;
	psTmp->fn_psOps = psOps;
	psTmp->fn_pDevNode = pNodeCookie;

	if ( psDevice != NULL )
	{
		psTmp->fn_psDevice = psDevice;
		psTmp->fn_psNextInDevice = psDevice->d_psFirstNode;
		psDevice->d_psFirstNode = psTmp;
	}
	UNLOCK( g_hMutex );
	return ( ( int )psTmp );
      error2:
	kfree( psTmp );
      error1:
	UNLOCK( g_hMutex );
	return ( nError );
}

static int unlink_device_node( FileNode_s *psNode )
{
	FileNode_s *psParent = psNode->fn_psParent;
	FileNode_s **ppsTmp;
	int nError = -ENOENT;

	for ( ppsTmp = &psParent->fn_psFirstChild; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->fn_psNextSibling ) )
	{
		if ( *ppsTmp == psNode )
		{
			*ppsTmp = psNode->fn_psNextSibling;
			psNode->fn_psNextSibling = NULL;
			psNode->fn_psParent = NULL;
			nError = 0;
			break;
		}
	}
	return ( nError );
}

/** Remove a device node from the /dev/ directory.
 * \ingroup DriverAPI
 * \par Description:
 *	Delete a node previously created with create_device_node().
 *	The device node will be removed from the /dev/ directory and
 *	the DeviceOperations_s structure and the cookie passed to
 *	create_device_node() can now be destroyed by the driver.
 * \param nHandle
 *	A device-node handle returned by a previous call to create_device_node()
 * \return
 *	0 on success, a negative error code on failure
 * \sa create_device_node(), rename_device_node()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int delete_device_node( int nHandle )
{
	FileNode_s *psNode = ( FileNode_s * )nHandle;
	Device_s *psDevice = psNode->fn_psDevice;
	int nError = -ENOENT;

	LOCK( g_hMutex );

	nError = unlink_device_node( psNode );
	dfs_unhash_node( psNode );
	if ( psDevice != NULL )
	{
		FileNode_s **ppsTmp;

		for ( ppsTmp = &psDevice->d_psFirstNode; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->fn_psNextInDevice ) )
		{
			if ( *ppsTmp == psNode )
			{
				*ppsTmp = psNode->fn_psNextInDevice;
				break;
			}
		}
	}
	psNode->fn_nLinkCount--;
	__atomic_store_n( &psNode->fn_psOps, NULL, __ATOMIC_RELAXED );
	psNode->fn_psTty = NULL;

	kassertw( 0 == psNode->fn_nLinkCount );

	if ( psNode->fn_bIsLoaded == false )
	{
		printk( "delete_device_node() : Delete node <%s>\n", psNode->fn_zName );
		if ( NULL != psNode->fn_pzSymLinkPath )
		{
			kfree( psNode->fn_pzSymLinkPath );
		}
		kfree( psNode );
	}
	UNLOCK( g_hMutex );
	return ( nError );
}

/** Make a device node a terminal.
 * \ingroup DriverAPI
 * \par Description:
 *	Tells the device file system that the node is a terminal
 *	(kernel/tty.h), so that it can be the controlling terminal of a
 *	session. The driver still passes read, write, ioctl and select
 *	on to the terminal itself.
 *
 * \param nHandle
 *	A device-node handle returned by a previous call to create_device_node()
 * \param psTty
 *	The terminal, from tty_create(). It must outlive the node.
 * \return
 *	0
 * \sa create_device_node(), tty_create()
 *****************************************************************************/

int set_device_node_tty( int nHandle, Tty_s *psTty )
{
	FileNode_s *psNode = ( FileNode_s * )nHandle;

	LOCK( g_hMutex );
	psNode->fn_psTty = psTty;
	UNLOCK( g_hMutex );
	return ( 0 );
}

/** Rename and/or move a device node.
 * \ingroup DriverAPI
 * \par Description:
 *	A device driver can rename and/or move a device node inside the /dev/
 *	hierarchy. The new path should be relative to /dev/ and have the same
 *	format as the path passed to create_device_node().
 *
 * \param nHandle
 *	A device-node handle returned by a previous call to create_device_node()
 * \param pzNewPath
 *	The new device-node path.
 * \return
 * \sa create_device_node(), delete_device_node()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int rename_device_node( int nHandle, const char *pzNewPath )
{
	FileNode_s *psNode = ( FileNode_s * )nHandle;
	FileNode_s *psOldParent = psNode->fn_psParent;
	FileNode_s *psNewParent;
	FileNode_s *psTmp;
	const char *pzNewName;
	int nNameLen;
	int nError;

	LOCK( g_hMutex );
	nError = locate_parent_Node( pzNewPath, true, &pzNewName, &nNameLen, &psNewParent );
	if ( nError < 0 )
	{
		goto error;
	}

	if ( psNewParent != psOldParent || ( strlen( psNode->fn_zName ) == nNameLen && strncmp( psNode->fn_zName, pzNewName, nNameLen ) == 0 ) )
	{
		for ( psTmp = psNewParent->fn_psFirstChild; psTmp != NULL; psTmp = psTmp->fn_psNextSibling )
		{
			if ( strlen( psTmp->fn_zName ) == nNameLen && strncmp( psTmp->fn_zName, pzNewName, nNameLen ) == 0 )
			{
				printk( "Warning: rename_device_node() node %s already exists\n", pzNewPath );
				nError = -EEXIST;
				goto error;
			}
		}
	}

	if ( psNewParent != psOldParent )
	{
		unlink_device_node( psNode );
		psNode->fn_psNextSibling = psNewParent->fn_psFirstChild;
		psNewParent->fn_psFirstChild = psNode;
		psNode->fn_psParent = psNewParent;
	}

	memcpy( psNode->fn_zName, pzNewName, nNameLen );
	psNode->fn_zName[nNameLen] = '\0';

	UNLOCK( g_hMutex );
	return ( 0 );
      error:
	UNLOCK( g_hMutex );
	return ( nError );
}

/** Decode a hard-disk partition table.
 * \ingroup DriverAPI
 * \par Description:
 *	decode_disk_partitions() can be called by block-device drivers to
 *	decode a disk's partition table. It will return both primary
 *	partitions and logical partitions within the extended partition if
 *	one exists. The extended partition itself will not be returned.
 *
 *	The caller must provide the device geometry and a callback that
 *	will be called to read the primary partition table and any existing
 *	nested extended partition tables.
 *
 *	The partition table is validated and the function will fail if
 *	it is found invalid. Checks performed include overlapping partitions,
 *	partitions ending outside the disk and the primary table containing
 *	more than one extended partition.
 *
 * \par Note:
 *	Primary partitions are numbered 0-3 based on their position inside
 *	the primary table. Logical partition are numbered from 4 and up.
 *	This might leave "holes" in the returned array of partitions.
 *	The returned count only indicates the highest used partition number
 *	and the caller must check each returned partition and filter out
 *	partitions where the type field is '0'.
 * \param psDiskGeom
 *	Pointer to a device_geometry structure describing the disk's geometry.
 * \param pasPartitions
 *	Pointer to an array of partition descriptors that will be filled in.
 * \param nMaxPartitions
 *	Number of entries allocated for pasPartitions. Maximum nMaxPartitions
 *	number of partitions will be returned. If the function returns exactly
 *	nMaxPartitions it might have overflowed and the call should be repeated
 *	with a larger buffer.
 * \param pCookie
 *	Pointer private to the caller that will be passed back to the pfReadCallback
 *	call-back function.
 * \param pfReadCallback
 *	Pointer to a function that will be called to read in partition tables.
 * 
 * \return
 *	A positive maximum partition count on success or a negative error
 *	code on failure.
 * \sa create_device_node(), delete_device_node()
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


int decode_disk_partitions( device_geometry *psDiskGeom, Partition_s * pasPartitions, int nMaxPartitions, void *pCookie, disk_read_op *pfReadCallback )
{
	char anBuffer[512];
	PartitionRecord_s *pasTable = ( PartitionRecord_s * ) ( anBuffer + 0x1be );
	int i;
	int nCount = 0;
	int nRealCount = 0;
	off_t nDiskSize = psDiskGeom->sector_count * psDiskGeom->bytes_per_sector;
	off_t nTablePos = 0;
	off_t nExtStart = 0;
	off_t nFirstExtended = 0;
	int nNumExtended;
	int nNumActive;
	int nError;

      repeat:
	if ( pfReadCallback( pCookie, nTablePos, anBuffer, 512 ) != 512 )
	{
		printk( "Error: decode_disk_partitions() failed to read MBR\n" );
		nError = 0;	//-EINVAL;
		goto error;
	}
	if ( *( ( uint16 * )( anBuffer + 0x1fe ) ) != 0xaa55 )
	{
		printk( "Error: decode_disk_partitions() Invalid partition table signature %04x\n", *( ( uint16 * )( anBuffer + 0x1fe ) ) );
		nError = 0;	//-EINVAL;
		goto error;
	}

	nNumActive = 0;
	nNumExtended = 0;

	for ( i = 0; i < 4; ++i )
	{
		if ( pasTable[i].p_nStatus & 0x80 )
		{
			nNumActive++;
		}
		if ( pasTable[i].p_nType == 0x05 || pasTable[i].p_nType == 0x0f || pasTable[i].p_nType == 0x85 )
		{
			nNumExtended++;
		}
		if ( nNumActive > 1 )
		{
			printk( "Warning: decode_disk_partitions() more than one active partition\n" );
		}
		if ( nNumExtended > 1 )
		{
			printk( "Error: decode_disk_partitions() more than one extended partition\n" );
			nError = -EINVAL;
			goto error;
		}
	}
	for ( i = 0; i < 4; ++i )
	{
		int j;

		if ( nCount >= nMaxPartitions )
		{
			break;
		}
		if ( pasTable[i].p_nType == 0 )
		{
			continue;
		}
		if ( pasTable[i].p_nType == 0x05 || pasTable[i].p_nType == 0x0f || pasTable[i].p_nType == 0x85 )
		{
			nExtStart = ( ( uint64 )pasTable[i].p_nStartLBA ) * ( ( uint64 )psDiskGeom->bytes_per_sector );	// + nTablePos;
			if ( nFirstExtended == 0 )
			{
				memset( &pasPartitions[nCount], 0, sizeof( pasPartitions[nCount] ) );
				nCount++;
			}
			continue;
		}

		pasPartitions[nCount].p_nType = pasTable[i].p_nType;
		pasPartitions[nCount].p_nStatus = pasTable[i].p_nStatus;
		pasPartitions[nCount].p_nStart = ( ( uint64 )pasTable[i].p_nStartLBA ) * ( ( uint64 )psDiskGeom->bytes_per_sector ) + nTablePos;
		pasPartitions[nCount].p_nSize = ( ( uint64 )pasTable[i].p_nSize ) * ( ( uint64 )psDiskGeom->bytes_per_sector );

		if ( pasPartitions[nCount].p_nStart + pasPartitions[nCount].p_nSize > nDiskSize )
		{
			printk( "Error: Partition %d extends outside the disk/extended partition\n", nCount );
			nError = -EINVAL;
			goto error;
		}

		for ( j = 0; j < nCount; ++j )
		{
			if ( pasPartitions[nCount].p_nType == 0 )
			{
				continue;
			}
			if ( pasPartitions[j].p_nStart + pasPartitions[j].p_nSize > pasPartitions[nCount].p_nStart && pasPartitions[j].p_nStart < pasPartitions[nCount].p_nStart + pasPartitions[nCount].p_nSize )
			{
				printk( "Error: decode_disk_partitions() partition %d overlaps partition %d\n", j, nCount );
				nError = -EINVAL;
				goto error;
			}
			if ( ( pasPartitions[nCount].p_nStatus & 0x80 ) != 0 && ( pasPartitions[j].p_nStatus & 0x80 ) != 0 )
			{
				printk( "Error: decode_disk_partitions() more than one active partition\n" );
				nError = -EINVAL;
				goto error;
			}
			if ( pasPartitions[nCount].p_nType == 0x05 && pasPartitions[j].p_nType == 0x05 )
			{
				printk( "Error: decode_disk_partitions() more than one extended partition\n" );
				nError = -EINVAL;
				goto error;
			}
		}
		nCount++;
		nRealCount++;
	}
	if ( nExtStart != 0 )
	{
		nTablePos = nFirstExtended + nExtStart;
		if ( nFirstExtended == 0 )
		{
			nFirstExtended = nExtStart;
		}
		nExtStart = 0;
		if ( nCount < 4 )
		{
			while ( nCount & 0x03 )
			{
				memset( &pasPartitions[nCount++], 0, sizeof( Partition_s ) );
			}
		}
		goto repeat;
	}
	return ( nCount );
      error:
	if ( nCount < 4 || nRealCount == 0 )
	{
		return ( nError );
	}
	else
	{
		return ( nCount & ~3 );
	}
}

/** Save configuration of the devfs (called by config.c)
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void write_dev_fs_config( void )
{
	int nSize = 0;
	DisabledDevice_s *psDevice;

	/* Calculate size of disabled devices list */
	LOCK( g_hMutex );
	psDevice = g_psFirstDisabled;
	while ( psDevice )
	{
		nSize += strlen( psDevice->dd_zPath ) + strlen( psDevice->dd_zBus ) + 2, psDevice = psDevice->dd_psNext;
	}
	/* Write header */
	write_kernel_config_entry_header( "<DISABLED_DEVICES>", nSize );

	psDevice = g_psFirstDisabled;
	/* Write entries. The list stays: drivers are still loaded while the system shuts down */
	while ( psDevice )
	{
		const char *pzBreak = "\n";

		write_kernel_config_entry_data( (uint8*)&psDevice->dd_zPath[0], strlen( psDevice->dd_zPath ) );
		write_kernel_config_entry_data( ( uint8 * )pzBreak, 1 );
		write_kernel_config_entry_data( (uint8*)&psDevice->dd_zBus[0], strlen( psDevice->dd_zBus ) );
		write_kernel_config_entry_data( ( uint8 * )pzBreak, 1 );

		psDevice = psDevice->dd_psNext;
	}
	
	UNLOCK( g_hMutex );
	/* Call the device_uninit() functions of the busmanagers to save their config */
	Device_s* psDev;
	for ( psDev = g_psFirstDevice; psDev != NULL; psDev = psDev->d_psNext )
	{
		if ( psDev->d_bIsBusmanager == true )
		{
			printk( "Save config of %s\n", psDev->d_zPath );
			device_uninit_t *pUninitFunc;

			if ( get_symbol_address( psDev->d_nDriverImage, "device_uninit", -1, ( void ** )&pUninitFunc ) >= 0 )
			{
				pUninitFunc( psDev->d_nDeviceID );
			}
		}
	}
	
}


/** Load configuration of the devfs ( called by config.c )
 * \author Arno Klenke (arno_klenke@yahoo.de)
 *****************************************************************************/
void load_dev_fs_config( void )
{
	uint8 *pBuffer;
	size_t nSize;
	char zTemp[2][PATH_MAX];
	int nEntry = 0;
	int nTempPtr = 0;
	uint8 *pPtr;

	if ( read_kernel_config_entry( "<DISABLED_DEVICES>", &pBuffer, &nSize ) != 0 )
	{
		return;
	}

	/* Parse config */
	pPtr = pBuffer;
	while ( nSize > 0 )
	{
		if ( *pPtr == '\n' )
		{
			zTemp[nEntry % 2][nTempPtr] = 0;
			nTempPtr = 0;
			if( ( nEntry % 2 ) == 1 )
			{
				nTempPtr = 0;				
				/* Check entry */
				if( zTemp[0][0] == '/' && zTemp[1][0] != '/' )
				{
					/* Add */
					DisabledDevice_s *psDevice = kmalloc( sizeof( DisabledDevice_s ), MEMF_KERNEL | MEMF_CLEAR );

					psDevice->dd_psNext = g_psFirstDisabled;
					strncpy( psDevice->dd_zPath, zTemp[0], PATH_MAX );
					strncpy( psDevice->dd_zBus, zTemp[1], MAX_BUSMANAGER_NAME_LENGTH );					
					g_psFirstDisabled = psDevice;
				}
				else
				{
					printk( "List of disabled devices is corrupted\n" );
					enable_all_devices();
					kfree( pBuffer );
					return;
				}
			}
			nEntry++;
		}
		else
		{
			zTemp[nEntry % 2][nTempPtr++] = *pPtr;
		}
		pPtr++;
		nSize--;
	}

	kfree( pBuffer );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

bool init_dev_fs( void )
{
	g_hMutex = create_semaphore( "devfs_lock", 1, 0 );
	kassertw( g_hMutex >= 0 );
	g_hLoadQueue = create_semaphore( "devfs_load_queue", 0, 0 );
	kassertw( g_hLoadQueue >= 0 );
	register_file_system( "_device_fs", &g_sOperations, FSDRIVER_API_VERSION );

	load_dev_fs_config();

	return ( true );
}

