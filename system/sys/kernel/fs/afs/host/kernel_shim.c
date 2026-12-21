/* The kernel, as far as the afs driver needs it, for a program on the build
 * host: the driver's own sources are built with this file and work on a
 * disk image in a file (see host.h).
 *
 * There is one thread, one volume and one device. A lock that is not free
 * can so never become free, and ends the program. The driver's thread that
 * flushes the journal is run once, when unmounting waits for it to end.
 */
#include <stdarg.h>
#include <kernel/types.h>
#include <kernel/string.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/bcache.h>
#include <kernel/filesystem.h>
#include <kernel/semaphore.h>
#include <kernel/stat.h>
#include <kernel/kdebug.h>
#include <kernel/areas.h>
#include <kernel/time.h>
#include <kernel/pgroups.h>
#include <kernel/device.h>
#include <kernel/ioctl.h>
#include <atheos/threads.h>
#include <posix/errno.h>
#include <posix/fcntl.h>
#include <posix/dirent.h>
#include <posix/ioctl.h>
#include <macros.h>

#include "../afs.h"
#include "host.h"

int vsprintf( char *buf, const char *fmt, va_list args );
int fs_init( const char *pzName, FSOperations_s ** ppsOps );

#define FS_ID 1

static FSOperations_s *g_psOps;
static void *g_pVolume;
static ino_t g_nRootInode;
static int g_nImage = -1;	/* the image, as host_open() gave it */
static const char *g_pzImage;
static int g_nUid;
static int g_nGid;

/*** Messages ***/

int printk( const char *pzFmt, ... )
{
	char zBuffer[1024];
	va_list sArgs;

	va_start( sArgs, pzFmt );
	vsprintf( zBuffer, pzFmt, sArgs );
	va_end( sArgs );
	host_message( zBuffer );
	return( 0 );
}

void panic( const char *pzFmt, ... )
{
	char zBuffer[1024];
	va_list sArgs;

	strcpy( zBuffer, "PANIC: " );
	va_start( sArgs, pzFmt );
	vsprintf( zBuffer + 7, pzFmt, sArgs );
	va_end( sArgs );
	host_message( zBuffer );
	host_exit( 2 );
	for( ;; )
	{
	}
}

void trace_stack( uint32 nEIP, uint32 *pStack )
{
}

/*** Memory ***/

void *kmalloc( size_t nSize, int nFlags )
{
	return( host_alloc( nSize ) );
}

int __kfree( void *pBlock )
{
	host_free( pBlock );
	return( 0 );
}

/* The driver keeps what is in the journal in areas of 128 blocks each, and
 * the journal is 2048 blocks: 16 were not enough for a tree of 2000 files.
 */
#define MAX_AREAS 64
static void *g_apAreas[MAX_AREAS];

area_id create_area( const char *pzName, void **ppAddress, size_t nSize, size_t nMaxSize, flags_t nProtection, flags_t nLockMode )
{
	int i;

	for( i = 0; i < MAX_AREAS; ++i )
	{
		if( g_apAreas[i] == NULL )
		{
			g_apAreas[i] = host_alloc( nMaxSize );
			if( g_apAreas[i] == NULL )
			{
				return( -ENOMEM );
			}
			*ppAddress = g_apAreas[i];
			return( i + 1 );
		}
	}
	return( -ENOMEM );
}

status_t delete_area( area_id hArea )
{
	if( hArea < 1 || hArea > MAX_AREAS || g_apAreas[hArea - 1] == NULL )
	{
		return( -EINVAL );
	}
	host_free( g_apAreas[hArea - 1] );
	g_apAreas[hArea - 1] = NULL;
	return( 0 );
}

/*** Semaphores ***/

typedef struct
{
	bool hs_bUsed;
	bool hs_bRecursive;
	int hs_nCount;
} HostSema_s;

static HostSema_s *g_pasSemas;
static int g_nSemaCount;

sem_id create_semaphore( const char *pzName, int nCount, uint32 nFlags )
{
	int i;

	for( i = 0; i < g_nSemaCount; ++i )
	{
		if( g_pasSemas[i].hs_bUsed == false )
		{
			break;
		}
	}
	if( i == g_nSemaCount )
	{
		int nNewCount = g_nSemaCount + 256;
		HostSema_s *pasNew = host_alloc( nNewCount * sizeof( HostSema_s ) );

		if( pasNew == NULL )
		{
			return( -ENOMEM );
		}
		if( g_pasSemas != NULL )
		{
			memcpy( pasNew, g_pasSemas, g_nSemaCount * sizeof( HostSema_s ) );
			host_free( g_pasSemas );
		}
		g_pasSemas = pasNew;
		g_nSemaCount = nNewCount;
	}
	g_pasSemas[i].hs_bUsed = true;
	g_pasSemas[i].hs_bRecursive = ( nFlags & SEM_RECURSIVE ) != 0;
	g_pasSemas[i].hs_nCount = nCount;
	return( i + 1 );
}

static HostSema_s *get_sema( sem_id hSema, const char *pzCaller )
{
	if( hSema < 1 || hSema > g_nSemaCount || g_pasSemas[hSema - 1].hs_bUsed == false )
	{
		panic( "%s() called with invalid semaphore %d\n", pzCaller, hSema );
	}
	return( &g_pasSemas[hSema - 1] );
}

status_t delete_semaphore( sem_id hSema )
{
	get_sema( hSema, "delete_semaphore" )->hs_bUsed = false;
	return( 0 );
}

status_t lock_semaphore( sem_id hSema, uint32 nFlags, bigtime_t nTimeOut )
{
	HostSema_s *psSema = get_sema( hSema, "lock_semaphore" );

	if( psSema->hs_nCount <= 0 && psSema->hs_bRecursive == false )
	{
		if( nTimeOut == 0 )
		{
			return( -EWOULDBLOCK );
		}
		panic( "lock_semaphore() semaphore %d is taken, and no other thread can release it\n", hSema );
	}
	psSema->hs_nCount--;
	return( 0 );
}

status_t unlock_semaphore( sem_id hSema )
{
	get_sema( hSema, "unlock_semaphore" )->hs_nCount++;
	return( 0 );
}

/*** Time, identity and the driver's thread ***/

bigtime_t get_real_time( void )
{
	return( host_time() );
}

bigtime_t get_system_time( void )
{
	return( host_time() );
}

uid_t getfsuid( void )
{
	return( g_nUid );
}

gid_t getfsgid( void )
{
	return( g_nGid );
}

typedef uint32 thread_entry( void *pData );

static thread_entry *g_pfThread;
static void *g_pThreadData;
static bool g_bInThread;

thread_id spawn_kernel_thread( const char *const pzName, void *const pfEntry, const int nPri, int nStackSize, void *const pData )
{
	if( g_pfThread != NULL )
	{
		panic( "spawn_kernel_thread() there is a thread already\n" );
	}
	g_pfThread = pfEntry;
	g_pThreadData = pData;
	return( 1 );
}

status_t wakeup_thread( thread_id hThread, bool bWakeupSuspended )
{
	return( 0 );
}

/* The only thread is afs_journal_flusher(), with the volume as its data. It
 * loops until av_bRunJournalFlusher is false, and afs_unmount() then waits
 * here for it to say that it left. That is when it runs, and it leaves at
 * once.
 */
status_t snooze( bigtime_t nTimeout )
{
	if( g_pfThread != NULL && g_bInThread == false && ( ( AfsVolume_s * )g_pThreadData )->av_bRunJournalFlusher == false )
	{
		thread_entry *pfThread = g_pfThread;

		g_pfThread = NULL;
		g_bInThread = true;
		pfThread( g_pThreadData );
		g_bInThread = false;
	}
	return( 0 );
}

/*** The device: the image file ***/

int open( const char *pzName, int nFlags, ... )
{
	if( g_nImage >= 0 )
	{
		panic( "open() the image is open already\n" );
	}
	g_nImage = host_open( pzName, ( nFlags & O_RWMASK ) != O_RDONLY );
	if( g_nImage < 0 )
	{
		return( -ENOENT );
	}
	g_pzImage = pzName;
	return( g_nImage );
}

int close( int nFile )
{
	if( nFile != g_nImage )
	{
		return( -EBADF );
	}
	host_close( g_nImage );
	g_nImage = -1;
	return( 0 );
}

/* The driver asks for the geometry first and, when there is none, for the
 * size of the file.
 */
int ioctl( int nFile, int nCmd, ... )
{
	if( nCmd == IOCTL_GET_DEVICE_PATH )
	{
		va_list sArgs;

		va_start( sArgs, nCmd );
		strcpy( va_arg( sArgs, char * ), g_pzImage );
		va_end( sArgs );
		return( 0 );
	}
	return( -ENOSYS );
}

int fstat( int nFile, struct stat *psStat )
{
	memset( psStat, 0, sizeof( *psStat ) );
	psStat->st_mode = S_IFREG | 0600;
	psStat->st_size = host_size( nFile );
	return( ( psStat->st_size < 0 ) ? -EIO : 0 );
}

ssize_t read_pos( int nFile, off_t nPos, void *pBuffer, size_t nLength )
{
	return( ( host_pread( nFile, pBuffer, nLength, nPos ) < 0 ) ? -EIO : ( ssize_t )nLength );
}

ssize_t write_pos( int nFile, off_t nPos, const void *pBuffer, size_t nLength )
{
	return( ( host_pwrite( nFile, pBuffer, nLength, nPos ) < 0 ) ? -EIO : ( ssize_t )nLength );
}

/*** The block cache ***
 *
 * A block that the driver asked for by address stays in memory until the
 * cache is shut down, and is written when the driver flushes. The data of
 * files does not come this way (maybe_cached_read() and _write()): it goes
 * to the image at once, unless the block is here.
 */

typedef struct _HostBlock HostBlock_s;
struct _HostBlock
{
	HostBlock_s *hb_psNext;
	off_t hb_nBlock;
	size_t hb_nSize;
	bool hb_bDirty;
	cache_callback *hb_pfFunc;
	void *hb_pArg;
	char hb_anData[0];
};

#define HASH_SIZE 4096
static HostBlock_s *g_apsBlocks[HASH_SIZE];

static HostBlock_s *find_block( off_t nBlock )
{
	HostBlock_s *psBlock;

	for( psBlock = g_apsBlocks[nBlock % HASH_SIZE]; psBlock != NULL; psBlock = psBlock->hb_psNext )
	{
		if( psBlock->hb_nBlock == nBlock )
		{
			break;
		}
	}
	return( psBlock );
}

static HostBlock_s *get_block( off_t nBlock, size_t nBlockSize, bool bRead )
{
	HostBlock_s *psBlock = find_block( nBlock );

	if( psBlock != NULL )
	{
		return( psBlock );
	}
	psBlock = host_alloc( sizeof( HostBlock_s ) + nBlockSize );
	if( psBlock == NULL )
	{
		panic( "No memory for block %Ld\n", nBlock );
	}
	psBlock->hb_nBlock = nBlock;
	psBlock->hb_nSize = nBlockSize;
	if( bRead && host_pread( g_nImage, psBlock->hb_anData, nBlockSize, nBlock * nBlockSize ) < 0 )
	{
		host_free( psBlock );
		return( NULL );
	}
	psBlock->hb_psNext = g_apsBlocks[nBlock % HASH_SIZE];
	g_apsBlocks[nBlock % HASH_SIZE] = psBlock;
	return( psBlock );
}

static status_t write_block( HostBlock_s *psBlock )
{
	if( psBlock->hb_bDirty )
	{
		if( host_pwrite( g_nImage, psBlock->hb_anData, psBlock->hb_nSize, psBlock->hb_nBlock * psBlock->hb_nSize ) < 0 )
		{
			return( -EIO );
		}
		psBlock->hb_bDirty = false;
	}
	if( psBlock->hb_pfFunc != NULL )
	{
		cache_callback *pfFunc = psBlock->hb_pfFunc;

		psBlock->hb_pfFunc = NULL;
		pfFunc( psBlock->hb_nBlock, 1, psBlock->hb_pArg );
	}
	return( 0 );
}

status_t setup_device_cache( dev_t nDevice, fs_id nFS, off_t nBlockCount )
{
	return( 0 );
}

status_t flush_cache_block( dev_t nDev, off_t nBlockNum )
{
	HostBlock_s *psBlock = find_block( nBlockNum );

	return( ( psBlock != NULL ) ? write_block( psBlock ) : 0 );
}

status_t flush_device_cache( dev_t nDevice, bool bOnlyLogBlocks )
{
	status_t nError = 0;
	int i;

	for( i = 0; i < HASH_SIZE; ++i )
	{
		HostBlock_s *psBlock;

		for( psBlock = g_apsBlocks[i]; psBlock != NULL; psBlock = psBlock->hb_psNext )
		{
			if( bOnlyLogBlocks == false || psBlock->hb_pfFunc != NULL )
			{
				if( write_block( psBlock ) < 0 )
				{
					nError = -EIO;
				}
			}
		}
	}
	return( nError );
}

/* The image is written as the program runs: no cache of its own to write */
status_t flush_device_write_cache( dev_t nDevice )
{
	return( 0 );
}

status_t flush_cache_blocks( dev_t nDev, off_t nStart, off_t nCount )
{
	status_t nError = 0;
	off_t i;

	for( i = 0; i < nCount; ++i )
	{
		if( flush_cache_block( nDev, nStart + i ) < 0 )
		{
			nError = -EIO;
		}
	}
	return( nError );
}

status_t shutdown_device_cache( dev_t nDevice )
{
	status_t nError = flush_device_cache( nDevice, false );
	int i;

	for( i = 0; i < HASH_SIZE; ++i )
	{
		while( g_apsBlocks[i] != NULL )
		{
			HostBlock_s *psBlock = g_apsBlocks[i];

			g_apsBlocks[i] = psBlock->hb_psNext;
			host_free( psBlock );
		}
	}
	return( nError );
}

void *get_empty_block( dev_t nDev, off_t nBlockNum, size_t nBlockSize )
{
	return( get_block( nBlockNum, nBlockSize, false )->hb_anData );
}

void *get_cache_block( dev_t nDev, off_t nBlockNum, size_t nBlockSize )
{
	HostBlock_s *psBlock = get_block( nBlockNum, nBlockSize, true );

	return( ( psBlock != NULL ) ? psBlock->hb_anData : NULL );
}

void release_cache_block( dev_t nDev, off_t nBlockNum )
{
}

status_t mark_blocks_dirty( dev_t nDev, off_t nBlockNum, count_t nBlockCount )
{
	count_t i;

	for( i = 0; i < nBlockCount; ++i )
	{
		HostBlock_s *psBlock = find_block( nBlockNum + i );

		if( psBlock != NULL )
		{
			psBlock->hb_bDirty = true;
		}
	}
	return( 0 );
}

status_t write_logged_blocks( dev_t nDev, off_t nBlockNum, const void *pBuffer, count_t nCount, size_t nBlockSize, cache_callback *pFunc, void *pArg )
{
	count_t i;

	for( i = 0; i < nCount; ++i )
	{
		HostBlock_s *psBlock = get_block( nBlockNum + i, nBlockSize, false );

		if( psBlock->hb_pfFunc != NULL )
		{
			panic( "write_logged_blocks() block %Ld already has a callback\n", nBlockNum + i );
		}
		memcpy( psBlock->hb_anData, ( const char * )pBuffer + i * nBlockSize, nBlockSize );
		psBlock->hb_bDirty = true;
		psBlock->hb_pfFunc = pFunc;
		psBlock->hb_pArg = pArg;
	}
	return( 0 );
}

status_t cached_read( dev_t nDev, off_t nBlockNum, void *pBuffer, count_t nBlockCount, size_t nBlockSize )
{
	count_t i;

	for( i = 0; i < nBlockCount; ++i )
	{
		HostBlock_s *psBlock = find_block( nBlockNum + i );
		char *pDst = ( char * )pBuffer + i * nBlockSize;

		if( psBlock != NULL )
		{
			memcpy( pDst, psBlock->hb_anData, nBlockSize );
		}
		else if( host_pread( g_nImage, pDst, nBlockSize, ( nBlockNum + i ) * nBlockSize ) < 0 )
		{
			return( -EIO );
		}
	}
	return( 0 );
}

status_t maybe_cached_read( dev_t nDev, off_t nBlockNum, void *pBuffer, count_t nBlockCount, size_t nBlockSize, bool bDirect )
{
	return( cached_read( nDev, nBlockNum, pBuffer, nBlockCount, nBlockSize ) );
}

status_t maybe_cached_write( dev_t nDev, off_t nBlockNum, const void *pBuffer, count_t nBlockCount, size_t nBlockSize, bool bDirect )
{
	count_t i;

	for( i = 0; i < nBlockCount; ++i )
	{
		HostBlock_s *psBlock = find_block( nBlockNum + i );
		const char *pSrc = ( const char * )pBuffer + i * nBlockSize;

		if( psBlock != NULL )
		{
			memcpy( psBlock->hb_anData, pSrc, nBlockSize );
			psBlock->hb_bDirty = true;
		}
		else if( host_pwrite( g_nImage, pSrc, nBlockSize, ( nBlockNum + i ) * nBlockSize ) < 0 )
		{
			return( -EIO );
		}
	}
	return( 0 );
}

ssize_t read_phys_blocks( dev_t nDev, off_t nBlockNum, void *pBuffer, uint_fast32_t nBlockCount, size_t nBlockSize )
{
	return( ( host_pread( g_nImage, pBuffer, nBlockCount * nBlockSize, nBlockNum * nBlockSize ) < 0 ) ? -EIO : 0 );
}

ssize_t write_phys_blocks( dev_t nDev, off_t nBlockNum, const void *pBuffer, uint_fast32_t nBlockCount, size_t nBlockSize )
{
	return( ( host_pwrite( g_nImage, pBuffer, nBlockCount * nBlockSize, nBlockNum * nBlockSize ) < 0 ) ? -EIO : 0 );
}

/*** The inodes in memory ***/

typedef struct _HostNode HostNode_s;
struct _HostNode
{
	HostNode_s *hn_psNext;
	ino_t hn_nInode;
	void *hn_pNode;
	int hn_nCount;
};

static HostNode_s *g_psFirstNode;

int get_vnode( int nDev, ino_t nInode, void **ppNode )
{
	HostNode_s *psNode;
	int nError;

	for( psNode = g_psFirstNode; psNode != NULL; psNode = psNode->hn_psNext )
	{
		if( psNode->hn_nInode == nInode )
		{
			psNode->hn_nCount++;
			*ppNode = psNode->hn_pNode;
			return( 0 );
		}
	}
	if( g_pVolume == NULL )
	{
		panic( "get_vnode() called before the volume is mounted\n" );
	}
	psNode = host_alloc( sizeof( HostNode_s ) );
	if( psNode == NULL )
	{
		return( -ENOMEM );
	}
	nError = g_psOps->read_inode( g_pVolume, nInode, &psNode->hn_pNode );
	if( nError < 0 )
	{
		host_free( psNode );
		return( nError );
	}
	psNode->hn_nInode = nInode;
	psNode->hn_nCount = 1;
	psNode->hn_psNext = g_psFirstNode;
	g_psFirstNode = psNode;
	*ppNode = psNode->hn_pNode;
	return( 0 );
}

int put_vnode( int nDev, ino_t nInode )
{
	HostNode_s **ppsNode;

	for( ppsNode = &g_psFirstNode; *ppsNode != NULL; ppsNode = &( *ppsNode )->hn_psNext )
	{
		HostNode_s *psNode = *ppsNode;

		if( psNode->hn_nInode == nInode )
		{
			int nError = 0;

			if( --psNode->hn_nCount == 0 )
			{
				*ppsNode = psNode->hn_psNext;
				nError = g_psOps->write_inode( g_pVolume, psNode->hn_pNode );
				host_free( psNode );
			}
			return( nError );
		}
	}
	panic( "put_vnode() inode %Ld is not in memory\n", nInode );
	return( -EINVAL );
}

/* Nothing here removes a file. */
int set_inode_deleted_flag( int nDev, ino_t nInode, bool bIsDeleted )
{
	return( 0 );
}

status_t notify_node_monitors( int nEvent, dev_t nDevice, ino_t nOldDir, ino_t nNewDir, ino_t nNode, const char *pzName, int nNameLen )
{
	return( 0 );
}

/*** What the program calls ***/

const char *afsh_error( int nError )
{
	static char zBuffer[32];

	switch( -nError )
	{
		case ENOENT:
			return( "no such file or directory" );
		case EEXIST:
			return( "it is there already" );
		case ENOTDIR:
			return( "not a directory" );
		case EISDIR:
			return( "is a directory" );
		case ENOSPC:
			return( "no space left on the volume" );
		case ENOMEM:
			return( "out of memory" );
		case EIO:
			return( "reading or writing the image failed" );
		case EINVAL:
			return( "not a valid afs volume, or an invalid argument" );
		case EROFS:
			return( "the volume is read-only" );
		case ENAMETOOLONG:
			return( "name too long" );
	}
	sprintf( zBuffer, "error %d", -nError );
	return( zBuffer );
}

void afsh_owner( int nUid, int nGid )
{
	g_nUid = nUid;
	g_nGid = nGid;
}

static int get_ops( void )
{
	if( g_psOps == NULL && fs_init( "afs", &g_psOps ) != FSDRIVER_API_VERSION )
	{
		return( -EINVAL );
	}
	return( 0 );
}

int afsh_format( const char *pzImage, const char *pzName )
{
	int nError = get_ops();

	if( nError < 0 )
	{
		return( nError );
	}
	return( g_psOps->initialize( pzImage, pzName, NULL, 0 ) );
}

int afsh_mount( const char *pzImage, int bReadOnly )
{
	void *pRoot;
	void *pVolume;
	int nError = get_ops();

	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->mount( FS_ID, pzImage, bReadOnly ? MNTF_READONLY : 0, NULL, 0, &pVolume, &g_nRootInode );
	if( nError < 0 )
	{
		return( nError );
	}
	g_pVolume = pVolume;
	/* the root stays in memory, as in the kernel */
	return( get_vnode( FS_ID, g_nRootInode, &pRoot ) );
}

int afsh_unmount( void )
{
	int nError;

	put_vnode( FS_ID, g_nRootInode );
	if( g_psFirstNode != NULL )
	{
		panic( "afsh_unmount() inode %Ld is still in use\n", g_psFirstNode->hn_nInode );
	}
	nError = g_psOps->unmount( g_pVolume );
	g_pVolume = NULL;
	return( nError );
}

/* Finds the inode of a path. With ppzName the last name of the path is not
 * looked for: the inode is its directory's and the name is given back.
 */
static int walk( const char *pzPath, ino_t *pnInode, const char **ppzName, int *pnNameLen )
{
	ino_t nInode = g_nRootInode;

	for( ;; )
	{
		const char *pzEnd;
		ino_t nDir;
		void *pNode;
		int nError;

		while( *pzPath == '/' )
		{
			pzPath++;
		}
		for( pzEnd = pzPath; *pzEnd != '\0' && *pzEnd != '/'; ++pzEnd )
		{
		}
		if( ppzName != NULL )
		{
			const char *pzRest = pzEnd;

			while( *pzRest == '/' )
			{
				pzRest++;
			}
			if( *pzRest == '\0' )
			{
				if( pzEnd == pzPath )
				{
					return( -EEXIST );	/* the root */
				}
				*ppzName = pzPath;
				*pnNameLen = pzEnd - pzPath;
				break;
			}
		}
		else if( pzEnd == pzPath )
		{
			break;
		}
		nError = get_vnode( FS_ID, nInode, &pNode );
		if( nError < 0 )
		{
			return( nError );
		}
		nDir = nInode;
		nError = g_psOps->locate_inode( g_pVolume, pNode, pzPath, pzEnd - pzPath, &nInode );
		put_vnode( FS_ID, nDir );
		if( nError < 0 )
		{
			return( nError );
		}
		pzPath = pzEnd;
	}
	*pnInode = nInode;
	return( 0 );
}

int afsh_mkdir( const char *pzPath, int nMode )
{
	const char *pzName;
	int nNameLen;
	ino_t nParent;
	void *pParent;
	int nError = walk( pzPath, &nParent, &pzName, &nNameLen );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nParent, &pParent );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->mkdir( g_pVolume, pParent, pzName, nNameLen, nMode );
	put_vnode( FS_ID, nParent );
	return( nError );
}

int afsh_symlink( const char *pzPath, const char *pzTarget )
{
	const char *pzName;
	int nNameLen;
	ino_t nParent;
	void *pParent;
	int nError = walk( pzPath, &nParent, &pzName, &nNameLen );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nParent, &pParent );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->symlink( g_pVolume, pParent, pzName, nNameLen, pzTarget );
	put_vnode( FS_ID, nParent );
	return( nError );
}

/* The open file, and the open directory. */
typedef struct
{
	bool ho_bOpen;
	ino_t ho_nInode;
	void *ho_pNode;
	void *ho_pCookie;
	off_t ho_nPos;
} HostOpen_s;

static HostOpen_s g_sFile;
static HostOpen_s g_sDir;

static int open_node( HostOpen_s *psOpen, const char *pzPath, int nMode )
{
	int nError;

	if( psOpen->ho_bOpen )
	{
		return( -EBUSY );
	}
	nError = walk( pzPath, &psOpen->ho_nInode, NULL, NULL );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, psOpen->ho_nInode, &psOpen->ho_pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->open( g_pVolume, psOpen->ho_pNode, nMode, &psOpen->ho_pCookie );
	if( nError < 0 )
	{
		put_vnode( FS_ID, psOpen->ho_nInode );
		return( nError );
	}
	psOpen->ho_nPos = 0;
	psOpen->ho_bOpen = true;
	return( 0 );
}

static int close_node( HostOpen_s *psOpen )
{
	int nError;

	if( psOpen->ho_bOpen == false )
	{
		return( -EBADF );
	}
	nError = g_psOps->close( g_pVolume, psOpen->ho_pNode, psOpen->ho_pCookie );
	put_vnode( FS_ID, psOpen->ho_nInode );
	psOpen->ho_bOpen = false;
	return( nError );
}

int afsh_create( const char *pzPath, int nMode )
{
	const char *pzName;
	int nNameLen;
	ino_t nParent;
	void *pParent;
	int nError;

	if( g_sFile.ho_bOpen )
	{
		return( -EBUSY );
	}
	nError = walk( pzPath, &nParent, &pzName, &nNameLen );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nParent, &pParent );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->create( g_pVolume, pParent, pzName, nNameLen, O_WRONLY | O_CREAT | O_EXCL, nMode, &g_sFile.ho_nInode, &g_sFile.ho_pCookie );
	put_vnode( FS_ID, nParent );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, g_sFile.ho_nInode, &g_sFile.ho_pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	g_sFile.ho_nPos = 0;
	g_sFile.ho_bOpen = true;
	return( 0 );
}

int afsh_open( const char *pzPath )
{
	return( open_node( &g_sFile, pzPath, O_RDONLY ) );
}

int afsh_write( const void *pBuffer, unsigned nSize )
{
	int nError;

	if( g_sFile.ho_bOpen == false )
	{
		return( -EBADF );
	}
	nError = g_psOps->write( g_pVolume, g_sFile.ho_pNode, g_sFile.ho_pCookie, g_sFile.ho_nPos, pBuffer, nSize );
	if( nError >= 0 && nError != nSize )
	{
		nError = -ENOSPC;
	}
	if( nError >= 0 )
	{
		g_sFile.ho_nPos += nSize;
	}
	return( nError );
}

int afsh_read( void *pBuffer, unsigned nSize )
{
	int nError;

	if( g_sFile.ho_bOpen == false )
	{
		return( -EBADF );
	}
	nError = g_psOps->read( g_pVolume, g_sFile.ho_pNode, g_sFile.ho_pCookie, g_sFile.ho_nPos, pBuffer, nSize );
	if( nError > 0 )
	{
		g_sFile.ho_nPos += nError;
	}
	return( nError );
}

int afsh_close( void )
{
	return( close_node( &g_sFile ) );
}

int afsh_opendir( const char *pzPath )
{
	return( open_node( &g_sDir, pzPath, O_RDONLY ) );
}

int afsh_readdir( char *pzName, unsigned nSize )
{
	struct kernel_dirent sEntry;
	int nError;

	if( g_sDir.ho_bOpen == false )
	{
		return( -EBADF );
	}
	for( ;; )
	{
		nError = g_psOps->readdir( g_pVolume, g_sDir.ho_pNode, g_sDir.ho_pCookie, g_sDir.ho_nPos, &sEntry, sizeof( sEntry ) );
		if( nError <= 0 )
		{
			return( nError );
		}
		g_sDir.ho_nPos++;
		if( strcmp( sEntry.d_name, "." ) != 0 && strcmp( sEntry.d_name, ".." ) != 0 )
		{
			break;
		}
	}
	if( sEntry.d_namlen >= nSize )
	{
		return( -ENAMETOOLONG );
	}
	memcpy( pzName, sEntry.d_name, sEntry.d_namlen );
	pzName[sEntry.d_namlen] = '\0';
	return( 1 );
}

int afsh_closedir( void )
{
	return( close_node( &g_sDir ) );
}

int afsh_stat( const char *pzPath, struct afsh_stat *psStat )
{
	struct stat sStat;
	ino_t nInode;
	void *pNode;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->rstat( g_pVolume, pNode, &sStat );
	put_vnode( FS_ID, nInode );
	if( nError >= 0 )
	{
		psStat->nMode = sStat.st_mode;
		psStat->nUid = sStat.st_uid;
		psStat->nGid = sStat.st_gid;
		psStat->nSize = sStat.st_size;
		psStat->nMTime = sStat.st_mtime;
	}
	return( nError );
}

int afsh_set( const char *pzPath, int nMode, long long nMTime )
{
	struct stat sStat;
	ino_t nInode;
	void *pNode;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	memset( &sStat, 0, sizeof( sStat ) );
	sStat.st_mode = nMode;
	sStat.st_mtime = nMTime;
	nError = g_psOps->wstat( g_pVolume, pNode, &sStat, WSTAT_MODE | WSTAT_MTIME );
	put_vnode( FS_ID, nInode );
	return( nError );
}

int afsh_readlink( const char *pzPath, char *pzBuffer, unsigned nSize )
{
	ino_t nInode;
	void *pNode;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->readlink( g_pVolume, pNode, pzBuffer, nSize - 1 );
	put_vnode( FS_ID, nInode );
	if( nError >= 0 )
	{
		pzBuffer[nError] = '\0';
	}
	return( nError );
}

/*** Attributes ***/

int afsh_set_attr( const char *pzPath, const char *pzName, const void *pValue, unsigned nSize )
{
	ino_t nInode;
	void *pNode;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->write_attr( g_pVolume, pNode, pzName, strlen( pzName ), O_TRUNC, ATTR_TYPE_NONE, pValue, 0, nSize );
	put_vnode( FS_ID, nInode );
	return( ( nError < 0 ) ? nError : 0 );
}

int afsh_list_attrs( const char *pzPath, char *pzNames, unsigned nSize )
{
	struct kernel_dirent sEntry;
	ino_t nInode;
	void *pNode;
	void *pCookie;
	int nNamesSize = 0;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->open_attrdir( g_pVolume, pNode, &pCookie );
	if( nError >= 0 )
	{
		while( ( nError = g_psOps->read_attrdir( g_pVolume, pNode, pCookie, &sEntry, sizeof( sEntry ) ) ) > 0 )
		{
			if( nNamesSize + sEntry.d_namlen + 1 > nSize )
			{
				nError = -E2BIG;
				break;
			}
			memcpy( pzNames + nNamesSize, sEntry.d_name, sEntry.d_namlen + 1 );
			nNamesSize += sEntry.d_namlen + 1;
		}
		g_psOps->close_attrdir( g_pVolume, pNode, pCookie );
	}
	put_vnode( FS_ID, nInode );
	return( ( nError < 0 ) ? nError : nNamesSize );
}

int afsh_get_attr( const char *pzPath, const char *pzName, void *pValue, unsigned nSize )
{
	struct attr_info sInfo;
	ino_t nInode;
	void *pNode;
	int nError = walk( pzPath, &nInode, NULL, NULL );

	if( nError < 0 )
	{
		return( nError );
	}
	nError = get_vnode( FS_ID, nInode, &pNode );
	if( nError < 0 )
	{
		return( nError );
	}
	nError = g_psOps->stat_attr( g_pVolume, pNode, pzName, strlen( pzName ), &sInfo );
	if( nError >= 0 )
	{
		nError = ( sInfo.ai_size > nSize ) ? -E2BIG : g_psOps->read_attr( g_pVolume, pNode, pzName, strlen( pzName ), sInfo.ai_type, pValue, 0, sInfo.ai_size );
	}
	put_vnode( FS_ID, nInode );
	return( nError );
}

/*** What a volume can be given afterwards, for fsck.afs -r ***/

static char g_zAttrNames[65536];

/* One file: its name into the inode when that has none, and with bIndexes
 * the values of its attributes into their indexes. pzName is NULL for the
 * root.
 */
static int fill_file( ino_t nInode, const char *pzName, int nNameLen, int bIndexes, bool *pbDir, long long *pnNames, long long *pnValues )
{
	AfsVolume_s *psVolume = g_pVolume;
	AfsVNode_s *psVnode;
	AfsInode_s *psInode;
	char anValue[B_MAX_KEY_SIZE];
	int nNamesSize = 0;
	bool bName;
	int nError;

	nError = get_vnode( FS_ID, nInode, ( void ** )&psVnode );
	if( nError < 0 )
	{
		return( nError );
	}
	psInode = psVnode->vn_psInode;
	*pbDir = S_ISDIR( psInode->ai_nMode );
	bName = pzName != NULL && afs_get_inode_name( psVolume, psInode, anValue, sizeof( anValue ) ) == -ENOENT;
	if( bIndexes )
	{
		struct kernel_dirent sEntry;
		void *pCookie;

		nError = afs_open_attrdir( psVolume, psVnode, &pCookie );
		if( nError >= 0 )
		{
			while( ( nError = afs_read_attrdir( psVolume, psVnode, pCookie, &sEntry, sizeof( sEntry ) ) ) > 0 )
			{
				if( nNamesSize + sEntry.d_namlen + 1 > sizeof( g_zAttrNames ) )
				{
					nError = -E2BIG;
					break;
				}
				memcpy( g_zAttrNames + nNamesSize, sEntry.d_name, sEntry.d_namlen + 1 );
				nNamesSize += sEntry.d_namlen + 1;
			}
			afs_close_attrdir( psVolume, psVnode, pCookie );
		}
	}
	if( nError >= 0 && ( bName || nNamesSize != 0 ) )
	{
		nError = afs_begin_transaction( psVolume );
		if( nError >= 0 )
		{
			int nPos;

			AFS_LOCK( psVnode );
			if( bName )
			{
				afs_set_inode_name( psVolume, psInode, pzName, nNameLen );
				if( afs_get_inode_name( psVolume, psInode, anValue, sizeof( anValue ) ) >= 0 )
				{
					( *pnNames )++;
				}
			}
			for( nPos = 0; nPos < nNamesSize && nError >= 0; nPos += strlen( g_zAttrNames + nPos ) + 1 )
			{
				const int nLen = strlen( g_zAttrNames + nPos );
				int nType;
				int nSize = afs_get_attr_value( psVolume, psInode, g_zAttrNames + nPos, nLen, &nType, anValue, sizeof( anValue ) );

				if( nSize >= 0 )
				{
					nError = afs_index_update( psVolume, psInode, g_zAttrNames + nPos, nLen, nType, anValue, nSize, true );
					if( nError > 0 )
					{
						( *pnValues )++;
					}
				}
			}
			if( bName )
			{
				afs_do_write_inode( psVolume, psInode );
			}
			AFS_UNLOCK( psVnode );
			afs_end_transaction( psVolume, true );
		}
	}
	put_vnode( FS_ID, nInode );
	return( ( nError < 0 ) ? nError : 0 );
}

static int fill_dir( ino_t nDir, int nDepth, int bIndexes, long long *pnNames, long long *pnValues )
{
	struct kernel_dirent *psEntry;
	void *pDir;
	void *pCookie;
	int nPos = 0;
	int nError;

	if( nDepth > 256 )
	{
		return( -ELOOP );
	}
	psEntry = host_alloc( sizeof( *psEntry ) );
	if( psEntry == NULL )
	{
		return( -ENOMEM );
	}
	nError = get_vnode( FS_ID, nDir, &pDir );
	if( nError < 0 )
	{
		host_free( psEntry );
		return( nError );
	}
	nError = g_psOps->open( g_pVolume, pDir, O_RDONLY, &pCookie );
	if( nError >= 0 )
	{
		while( ( nError = g_psOps->readdir( g_pVolume, pDir, pCookie, nPos, psEntry, sizeof( *psEntry ) ) ) > 0 )
		{
			ino_t nInode;
			bool bDir;

			nPos++;
			if( strcmp( psEntry->d_name, "." ) == 0 || strcmp( psEntry->d_name, ".." ) == 0 )
			{
				continue;
			}
			nError = g_psOps->locate_inode( g_pVolume, pDir, psEntry->d_name, psEntry->d_namlen, &nInode );
			if( nError >= 0 )
			{
				nError = fill_file( nInode, psEntry->d_name, psEntry->d_namlen, bIndexes, &bDir, pnNames, pnValues );
			}
			if( nError >= 0 && bDir )
			{
				nError = fill_dir( nInode, nDepth + 1, bIndexes, pnNames, pnValues );
			}
			if( nError < 0 )
			{
				break;
			}
		}
		g_psOps->close( g_pVolume, pDir, pCookie );
	}
	put_vnode( FS_ID, nDir );
	host_free( psEntry );
	return( nError );
}

int afsh_fill( int bIndexes, long long *pnNames, long long *pnValues )
{
	bool bDir;
	int nError;

	*pnNames = 0;
	*pnValues = 0;
	nError = fill_file( g_nRootInode, NULL, 0, bIndexes, &bDir, pnNames, pnValues );
	if( nError >= 0 )
	{
		nError = fill_dir( g_nRootInode, 0, bIndexes, pnNames, pnValues );
	}
	return( nError );
}
