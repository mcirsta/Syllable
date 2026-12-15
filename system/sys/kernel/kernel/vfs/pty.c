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

#include <kernel/types.h>
#include <kernel/time.h>
#include <kernel/filesystem.h>
#include <kernel/semaphore.h>
#include <kernel/schedule.h>
#include <kernel/irq.h>
#include <kernel/smp.h>
#include <kernel/ctype.h>
#include <kernel/dirent.h>
#include <kernel/fcntl.h>
#include <kernel/stat.h>
#include <kernel/signal.h>
#include <kernel/termios.h>
#include <kernel/pgroups.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <kernel/tty.h>
#include <posix/errno.h>
#include <posix/ioctls.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/smp.h>

typedef struct FileNode FileNode_s;
typedef struct SuperInfo SuperInfo_s;

#define PTY_MAX_NAME_LEN	64

static void pty_notify_read_select( FileNode_s *psNode );
static void pty_notify_write_select( FileNode_s *psNode );

enum
{
	PTY_ROOT = 1,
	PTY_SLAVE,
	PTY_MASTER
};

static const size_t PTY_BUFFER_SIZE = 1024;

#define	 IS_MASTER( node )	(NULL != (node)->fn_psParent && PTY_MASTER == (node)->fn_psParent->fn_nInodeNum )
#define	 IS_SLAVE( node )	(NULL != (node)->fn_psParent && PTY_SLAVE == (node)->fn_psParent->fn_nInodeNum )

/*
 * A pseudo terminal is two files: the slave in /dev/pty/slv, which programs
 * use as their terminal, and the master in /dev/pty/mst, which the terminal
 * emulator holds. The terminal itself is a Tty_s (kernel/tty.h) that both
 * nodes point to. What is written to the master is its input. Its output
 * goes into the buffer of the master node, to be read from the master.
 */

struct FileNode
{
	FileNode_s *fn_psNextHash;
	FileNode_s *fn_psNextSibling;
	FileNode_s *fn_psParent;
	FileNode_s *fn_psFirstChild;

	FileNode_s *fn_psPartner;

	int fn_nInodeNum;
	int fn_nMode;
	uid_t fn_nUID;
	gid_t fn_nGID;
	time_t fn_nCTime;
	time_t fn_nMTime;
	time_t fn_nATime;
	int fn_nSize;

	int fn_nOpenCount;

	sem_id fn_hMutex;

	sem_id fn_hReadQueue;
	sem_id fn_hWriteQueue;

	SelectRequest_s *fn_psFirstReadSelReq;
	SelectRequest_s *fn_psFirstWriteSelReq;

	char *fn_pzBuffer;		// master: output of the terminal

	uint fn_nReadPos;
	uint fn_nWritePos;

	Tty_s *fn_psTty;
	char fn_zName[PTY_MAX_NAME_LEN];
	bool fn_bPacketMode;
	bool fn_bReleased;	// true when write_inode() has been called.
};

typedef struct
{
	kdev_t nDevNum;
	FileNode_s *psRootNode;		///<  /dev/pty
	FileNode_s *psMasterNode;	///<  /dev/pty/mst
	FileNode_s *psSlaveNode;	///<  /dev/pty/slv
} PtyVolume_s;

typedef struct
{
	int nFlags;
} PtyFileCookie_s;


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static FileNode_s *pty_create_node( FileNode_s *psParent, const char *pzName, int nNameLen, int nMode )
{
	FileNode_s *psNode;

	if ( nNameLen < 1 || nNameLen >= PTY_MAX_NAME_LEN )
	{
		return ( NULL );
	}

	psNode = kmalloc( sizeof( FileNode_s ), MEMF_KERNEL | MEMF_CLEAR );
	if ( psNode == NULL )
	{
		return ( NULL );
	}
	psNode->fn_hMutex = create_semaphore( "pty_node_mutex", 1, SEM_RECURSIVE );
	if ( psNode->fn_hMutex < 0 )
	{
		goto error1;
	}
	psNode->fn_hReadQueue = create_semaphore( "pty_read_queue", 0, 0 );
	if ( psNode->fn_hReadQueue < 0 )
	{
		goto error2;
	}
	psNode->fn_hWriteQueue = create_semaphore( "pty_write_queue", 0, 0 );
	if ( psNode->fn_hWriteQueue < 0 )
	{
		goto error4;
	}

	memcpy( psNode->fn_zName, pzName, nNameLen );
	psNode->fn_zName[nNameLen] = 0;
	psNode->fn_nMode = nMode;

	psNode->fn_psNextSibling = psParent->fn_psFirstChild;
	psParent->fn_psFirstChild = psNode;
	psNode->fn_psParent = psParent;
	psNode->fn_nInodeNum = ( int )psNode;
	psNode->fn_nCTime = get_real_time() / 1000000;
	psNode->fn_nMTime = psNode->fn_nCTime;
	psNode->fn_nATime = psNode->fn_nCTime;
	return ( psNode );
      error4:
	delete_semaphore( psNode->fn_hReadQueue );
      error2:
	delete_semaphore( psNode->fn_hMutex );
      error1:
	kfree( psNode );
	return ( NULL );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void pty_delete_node( FileNode_s *psNode )
{
	FileNode_s *psParent = psNode->fn_psParent;
	FileNode_s **ppsTmp;

	if ( NULL == psParent )
	{
		printk( "iiik, sombody tried to delete /dev/pty !!!\n" );
		return;
	}

	for ( ppsTmp = &psParent->fn_psFirstChild; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->fn_psNextSibling ) )
	{
		if ( *ppsTmp == psNode )
		{
			*ppsTmp = psNode->fn_psNextSibling;
			break;
		}
	}
	delete_semaphore( psNode->fn_hMutex );
	delete_semaphore( psNode->fn_hReadQueue );
	delete_semaphore( psNode->fn_hWriteQueue );

	kfree( psNode );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_mount( kdev_t nDevNum, const char *pzDevPath, uint32 nFlags, const void *pArgs, int nArgLen, void **ppVolData, ino_t *pnRootIno )
{
	PtyVolume_s *psVolume = kmalloc( sizeof( PtyVolume_s ), MEMF_KERNEL | MEMF_CLEAR );
	FileNode_s *psRootNode;
	FileNode_s *psMasterNode;
	FileNode_s *psSlaveNode;

	if ( ( psRootNode = kmalloc( sizeof( FileNode_s ), MEMF_KERNEL | MEMF_CLEAR ) ) )
	{
		*ppVolData = psVolume;

		psRootNode->fn_zName[0] = '\0';

		psRootNode->fn_nMode = S_IFDIR | 0755;
		psRootNode->fn_nInodeNum = PTY_ROOT;

		psRootNode->fn_psNextSibling = NULL;
		psRootNode->fn_psParent = NULL;
		psRootNode->fn_hMutex = create_semaphore( "pty_root", 1, SEM_RECURSIVE );

		psVolume->nDevNum = nDevNum;

		psMasterNode = pty_create_node( psRootNode, "mst", 3, S_IFDIR | S_IRWXUGO );
		psMasterNode->fn_nInodeNum = PTY_MASTER;

		psSlaveNode = pty_create_node( psRootNode, "slv", 3, S_IFDIR | 0755 );
		psSlaveNode->fn_nInodeNum = PTY_SLAVE;

		psVolume->psRootNode = psRootNode;
		psVolume->psMasterNode = psMasterNode;
		psVolume->psSlaveNode = psSlaveNode;

		*pnRootIno = psRootNode->fn_nInodeNum;

		return ( 0 );
	}
	return ( -ENOMEM );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static FileNode_s *pty_find_child_node( FileNode_s *psParentNode, const char *pzName, int nNameLen )
{
	FileNode_s *psNewNode;

	for ( psNewNode = psParentNode->fn_psFirstChild; NULL != psNewNode; psNewNode = psNewNode->fn_psNextSibling )
	{
		if ( strlen( psNewNode->fn_zName ) == nNameLen && strncmp( psNewNode->fn_zName, pzName, nNameLen ) == 0 )
		{
			return ( psNewNode );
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

static int pty_lookup( void *pVolume, void *pParent, const char *pzName, int nNameLen, ino_t *pnResInode )
{
	FileNode_s *psParentNode = pParent;
	FileNode_s *psNewNode;

	*pnResInode = 0;

	if ( nNameLen == 2 && '.' == pzName[0] && '.' == pzName[1] )
	{
		if ( NULL != psParentNode->fn_psParent )
		{
			*pnResInode = psParentNode->fn_psParent->fn_nInodeNum;
			return ( 0 );
		}
		else
		{
			return ( -ENOENT );
		}
	}

	LOCK( psParentNode->fn_hMutex );
	for ( psNewNode = psParentNode->fn_psFirstChild; NULL != psNewNode; psNewNode = psNewNode->fn_psNextSibling )
	{
		if ( strlen( psNewNode->fn_zName ) == nNameLen && strncmp( psNewNode->fn_zName, pzName, nNameLen ) == 0 )
		{
			*pnResInode = psNewNode->fn_nInodeNum;
			break;
		}
	}
	UNLOCK( psParentNode->fn_hMutex );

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

static int pty_can_read( FileNode_s *psMaster )
{
	if ( NULL == psMaster->fn_psPartner || 0 == psMaster->fn_psPartner->fn_nOpenCount )
	{
		return ( -EIO );
	}

	if ( 0 == psMaster->fn_nSize || tty_output_stopped( psMaster->fn_psTty ) )
	{
		return ( 0 );
	}
	else
	{
		return ( 1 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_can_write( FileNode_s *psMaster, size_t nSize )
{
	if ( 0 == psMaster->fn_nOpenCount )
	{
		return ( -EIO );
	}

	if ( nSize > ( PTY_BUFFER_SIZE - psMaster->fn_nSize ) )
	{
		return ( 0 );
	}
	else
	{
		return ( 1 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Reads the output of the terminal from the buffer of the master.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_do_read( FileNode_s *psNode, char *pzBuf, size_t nLen, int nFlags )
{
	int i;
	int nError;

	if ( 0 == nLen )
	{
		return ( 0 );
	}

	LOCK( psNode->fn_hMutex );

	while ( 0 == psNode->fn_nSize || tty_output_stopped( psNode->fn_psTty ) )
	{
		if ( NULL == psNode->fn_psPartner || 0 == psNode->fn_psPartner->fn_nOpenCount )
		{
			nError = -EIO;
			goto error;
		}
		if ( nFlags & O_NONBLOCK )
		{
			nError = -EWOULDBLOCK;
			goto error;
		}
		nError = unlock_and_suspend( psNode->fn_hReadQueue, psNode->fn_hMutex );
		LOCK( psNode->fn_hMutex );
		if ( nError < 0 )
		{
			goto error;
		}
	}
	if ( psNode->fn_bPacketMode )
	{
		if ( nLen > 0 )
		{
			pzBuf[0] = TIOCPKT_DATA;
			pzBuf++;
			nLen--;
		}
	}
	nError = min( nLen, psNode->fn_nSize );
	for ( i = 0; i < nError; ++i )
	{
		pzBuf[i] = psNode->fn_pzBuffer[psNode->fn_nReadPos];
		psNode->fn_nReadPos = ( psNode->fn_nReadPos + 1 ) & ( PTY_BUFFER_SIZE - 1 );
	}
	psNode->fn_nSize -= nError;

	wakeup_sem( psNode->fn_hWriteQueue, false );
	pty_notify_write_select( psNode );

	if ( psNode->fn_bPacketMode )
	{
		nError++;	// Count the extra packet byte
	}
      error:
	UNLOCK( psNode->fn_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_read( void *pVolume, void *pNode, void *pCookie, off_t nPos, void *pBuf, size_t nLen )
{
	PtyFileCookie_s *psCookie = pCookie;
	FileNode_s *psNode = pNode;

	if ( NULL == psNode->fn_psTty )
	{
		return ( -EINVAL );
	}
	if ( IS_SLAVE( psNode ) )
	{
		return ( tty_read( psNode->fn_psTty, pBuf, nLen, psCookie->nFlags ) );
	}
	return ( pty_do_read( psNode, pBuf, nLen, psCookie->nFlags ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Takes the output of the terminal into the buffer of the master.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_output( void *pData, const char *pzBuf, size_t nLen, int nFlags )
{
	FileNode_s *psNode = pData;
	int nBytesWritten = 0;
	int nBytesToWrite = nLen;
	int nError;

	LOCK( psNode->fn_hMutex );
	while ( nBytesToWrite > 0 )
	{
		int nCurLen;

		while ( psNode->fn_nSize == PTY_BUFFER_SIZE )
		{
			// return an error when writing to closed master
			if ( 0 == psNode->fn_nOpenCount )
			{
				nError = -EIO;
				goto error;
			}
			if ( nFlags & O_NONBLOCK )
			{
				nError = -EWOULDBLOCK;
				goto error;
			}
			nError = unlock_and_suspend( psNode->fn_hWriteQueue, psNode->fn_hMutex );
			LOCK( psNode->fn_hMutex );
			if ( nError < 0 )
			{
				goto error;
			}
		}

		// return an error when writing to closed master
		if ( 0 == psNode->fn_nOpenCount )
		{
			nError = -EIO;
			goto error;
		}

		nCurLen = PTY_BUFFER_SIZE - psNode->fn_nSize;
		if ( nCurLen > nBytesToWrite )
		{
			nCurLen = nBytesToWrite;
		}
		psNode->fn_nSize += nCurLen;
		nBytesToWrite -= nCurLen;

		while ( nCurLen > 0 )
		{
			psNode->fn_pzBuffer[psNode->fn_nWritePos++] = pzBuf[nBytesWritten++];
			psNode->fn_nWritePos &= ( PTY_BUFFER_SIZE - 1 );
			nCurLen--;
		}
		wakeup_sem( psNode->fn_hReadQueue, false );
		pty_notify_read_select( psNode );
	}
	UNLOCK( psNode->fn_hMutex );
	return ( nBytesWritten );
      error:
	UNLOCK( psNode->fn_hMutex );
	return ( ( nBytesWritten == 0 ) ? nError : nBytesWritten );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	The start key was pressed: the master can be read again.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void pty_start( void *pData )
{
	FileNode_s *psNode = pData;

	wakeup_sem( psNode->fn_hReadQueue, false );
	pty_notify_read_select( psNode );
}

static const TtyOperations_s g_sTtyOperations = {
	pty_output,
	pty_start,
	NULL			/* to_set_termios */
};

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_write( void *pVolume, void *pNode, void *pCookie, off_t nPos, const void *pBuf, size_t nLen )
{
	PtyFileCookie_s *psCookie = pCookie;
	FileNode_s *psNode = pNode;
	size_t nMost;

	if ( NULL == psNode || NULL == psNode->fn_psTty )
	{
		return ( -EINVAL );
	}
	if ( IS_SLAVE( psNode ) )
	{
		return ( tty_write( psNode->fn_psTty, pBuf, nLen, psCookie->nFlags ) );
	}
	if ( psCookie->nFlags & O_NONBLOCK )
	{
		// The echo does not wait for space. Who can write the rest later
		// has no more taken now than the echo has space for, with up to
		// two characters for one.
		LOCK( psNode->fn_hMutex );
		nMost = ( PTY_BUFFER_SIZE - psNode->fn_nSize ) / 2;
		UNLOCK( psNode->fn_hMutex );
		nLen = min( nLen, max( nMost, 1 ) );
	}
	return ( tty_input( psNode->fn_psTty, pBuf, nLen, psCookie->nFlags ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int pty_read_dir( void *pVolume, void *pNode, void *pCookie, int nPos, struct kernel_dirent *psFileInfo, size_t nBufSize )
{
	FileNode_s *psParentNode = pNode;
	FileNode_s *psNode;
	int nCurPos = nPos;

	LOCK( psParentNode->fn_hMutex );
	for ( psNode = psParentNode->fn_psFirstChild; NULL != psNode; psNode = psNode->fn_psNextSibling )
	{
		if ( nCurPos == 0 )
		{
			strcpy( psFileInfo->d_name, psNode->fn_zName );
			psFileInfo->d_namlen = strlen( psFileInfo->d_name );
			psFileInfo->d_ino = psNode->fn_nInodeNum;
			UNLOCK( psParentNode->fn_hMutex );
			return ( 1 );
		}
		nCurPos--;
	}
	UNLOCK( psParentNode->fn_hMutex );
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_rstat( void *pVolume, void *pNode, struct stat *psStat )
{
	PtyVolume_s *psVolume = pVolume;
	FileNode_s *psNode = pNode;

	psStat->st_dev = psVolume->nDevNum;
	psStat->st_ino = psNode->fn_nInodeNum;
	psStat->st_size = psNode->fn_nSize;
	psStat->st_mode = psNode->fn_nMode;
	psStat->st_atime = psNode->fn_nATime;
	psStat->st_mtime = psNode->fn_nMTime;
	psStat->st_ctime = psNode->fn_nCTime;
	psStat->st_uid = psNode->fn_nUID;
	psStat->st_gid = psNode->fn_nGID;

	return ( 0 );
}

static int pty_wstat( void *pVolume, void *pNode, const struct stat *psStat, uint32 nMask )
{
	FileNode_s *psNode = pNode;
	int nError = 0;

	LOCK( psNode->fn_hMutex );
	if ( nMask & WSTAT_MODE )
	{
		psNode->fn_nMode = ( psNode->fn_nMode & S_IFMT ) | ( psStat->st_mode & ~S_IFMT );
	}

	if ( nMask & WSTAT_ATIME )
	{
		psNode->fn_nATime = psStat->st_atime;
	}
	if ( nMask & WSTAT_MTIME )
	{
		psNode->fn_nMTime = psStat->st_mtime;
	}
	if ( nMask & WSTAT_UID )
	{
		psNode->fn_nUID = psStat->st_uid;
	}
	if ( nMask & WSTAT_GID )
	{
		psNode->fn_nGID = psStat->st_gid;
	}
	UNLOCK( psNode->fn_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_open( void *pVolData, void *pNode, int nMode, void **ppCookie )
{
	PtyVolume_s *psVolume = pVolData;
	FileNode_s *psNode = pNode;
	PtyFileCookie_s *psCookie;

	if ( NULL != psNode->fn_psParent && PTY_MASTER == psNode->fn_psParent->fn_nInodeNum )
	{
		return ( -ENOENT );
	}

	psCookie = kmalloc( sizeof( PtyFileCookie_s ), MEMF_KERNEL | MEMF_CLEAR );

	if ( NULL == psCookie )
	{
		return ( -ENOMEM );
	}

	*ppCookie = psCookie;
	psCookie->nFlags = nMode;

	psNode->fn_nOpenCount++;

	if ( IS_SLAVE( psNode ) == false )
	{
		return ( 0 );
	}
	if ( NULL == psNode->fn_psTty )
	{
		panic( "pty_open() PTY slave node has no terminal!\n" );
		return ( -EINVAL );
	}
	tty_open( psNode->fn_psTty, psVolume->nDevNum, psNode->fn_nInodeNum, nMode );
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_close( void *pVolData, void *pNode, void *pCookie )
{
	FileNode_s *psNode = pNode;
	PtyFileCookie_s *psCookie = pCookie;
	bool bLastClose;

	kassertw( NULL != psCookie );

	LOCK( psNode->fn_hMutex );
	psNode->fn_nOpenCount--;
	bLastClose = ( 0 == psNode->fn_nOpenCount );
	if ( bLastClose && IS_SLAVE( psNode ) )
	{
		// who reads the master learns that no program is left
		wakeup_sem( psNode->fn_psPartner->fn_hReadQueue, true );
		pty_notify_read_select( psNode->fn_psPartner );
	}
	if ( bLastClose && IS_MASTER( psNode ) )
	{
		// who writes to the terminal learns that it is gone
		wakeup_sem( psNode->fn_hWriteQueue, true );
		pty_notify_write_select( psNode );
	}
	UNLOCK( psNode->fn_hMutex );

	if ( bLastClose && IS_MASTER( psNode ) )
	{
		tty_hangup( psNode->fn_psTty );
	}

	if ( NULL != psCookie )
	{
		kfree( psCookie );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_read_inode( void *pVolume, ino_t nInodeNum, void **ppNode )
{
	PtyVolume_s *psVolume = pVolume;
	FileNode_s *psNode;

	switch ( nInodeNum )
	{
	case PTY_ROOT:
		psNode = psVolume->psRootNode;
		break;
	case PTY_MASTER:
		psNode = psVolume->psMasterNode;
		break;
	case PTY_SLAVE:
		psNode = psVolume->psSlaveNode;
		break;
	default:
		psNode = ( FileNode_s * )( ( int )nInodeNum );
		if ( psNode->fn_nInodeNum != ( int )psNode )
		{
			printk( "pty_read_inode() invalid inode %Lx\n", nInodeNum );
			psNode = NULL;
		}
		break;
	}

	if ( NULL != psNode )
	{
		psNode->fn_bReleased = false;	// allow slave to be reopened
		*ppNode = psNode;
		return ( 0 );
	}
	else
	{
		*ppNode = NULL;
		return ( -EINVAL );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_write_inode( void *pVolume, void *pNode )
{
	FileNode_s *psNode = pNode;


	if ( psNode->fn_psParent->fn_nInodeNum == PTY_MASTER || psNode->fn_psParent->fn_nInodeNum == PTY_SLAVE )
	{
		FileNode_s *psParent = psNode->fn_psParent;
		FileNode_s *psPartner = psNode->fn_psPartner;

		LOCK( psParent->fn_hMutex );
		if ( psNode->fn_bReleased )
		{
			UNLOCK( psParent->fn_hMutex );
			printk( "PANIC : pty_write_inode() inode %s written twice!\n", psNode->fn_zName );
			return ( 0 );
		}

		if ( psPartner->fn_bReleased )
		{
			kfree( ( IS_MASTER( psNode ) ) ? psNode->fn_pzBuffer : psPartner->fn_pzBuffer );
			tty_delete( psNode->fn_psTty );

			pty_delete_node( psNode );
			pty_delete_node( psPartner );
		}
		else
		{
			psNode->fn_bReleased = true;
		}
		UNLOCK( psParent->fn_hMutex );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_create( void *pVolume, void *pParentNode, const char *pzName, int nNameLen, int nMode, int nPerms, ino_t *pnInodeNum, void **ppCookie )
{
	PtyVolume_s *psVolume = pVolume;
	FileNode_s *psParentNode = pParentNode;
	PtyFileCookie_s *psCookie;
	FileNode_s *psMasterNode;
	FileNode_s *psSlaveNode;
	int nError;

	if ( PTY_MASTER != psParentNode->fn_nInodeNum )
	{
		printk( "ERROR : Attempt to create pty node in slave directory!\n" );
		return ( -EINVAL );
	}
	LOCK( psParentNode->fn_hMutex );

	psMasterNode = pty_find_child_node( psParentNode, pzName, nNameLen );

	if ( psMasterNode != NULL )
	{
		UNLOCK( psParentNode->fn_hMutex );
		return ( -EEXIST );
	}
	psCookie = kmalloc( sizeof( PtyFileCookie_s ), MEMF_KERNEL | MEMF_CLEAR );
	if ( psCookie == NULL )
	{
		UNLOCK( psParentNode->fn_hMutex );
		return ( -ENOMEM );
	}
	psCookie->nFlags = nMode;

	psMasterNode = pty_create_node( psParentNode, pzName, nNameLen, S_IFCHR | S_IRUSR | S_IWUSR );
	if ( psMasterNode == NULL )
	{
		nError = -ENOMEM;
		goto error1;
	}
	psSlaveNode = pty_create_node( psVolume->psSlaveNode, pzName, nNameLen, S_IFCHR | S_IRUSR | S_IWUSR );
	if ( psSlaveNode == NULL )
	{
		nError = -ENOMEM;
		goto error2;
	}
	psMasterNode->fn_nUID = getfsuid();
	psMasterNode->fn_nGID = getfsgid();
	psSlaveNode->fn_nUID = psMasterNode->fn_nUID;
	psSlaveNode->fn_nGID = psMasterNode->fn_nGID;

	psMasterNode->fn_pzBuffer = kmalloc( PTY_BUFFER_SIZE, MEMF_KERNEL | MEMF_LOCKED );

	if ( psMasterNode->fn_pzBuffer == NULL )
	{
		nError = -ENOMEM;
		goto error3;
	}

	psMasterNode->fn_psTty = tty_create( &g_sTtyOperations, psMasterNode );
	psSlaveNode->fn_psTty = psMasterNode->fn_psTty;

	if ( psMasterNode->fn_psTty == NULL )
	{
		nError = -ENOMEM;
		goto error4;
	}

	psMasterNode->fn_psPartner = psSlaveNode;
	psSlaveNode->fn_psPartner = psMasterNode;
	psMasterNode->fn_nOpenCount = 1;

	UNLOCK( psParentNode->fn_hMutex );

	*pnInodeNum = psMasterNode->fn_nInodeNum;
	*ppCookie = psCookie;
	return ( 0 );
      error4:
	kfree( psMasterNode->fn_pzBuffer );
      error3:
	pty_delete_node( psSlaveNode );
      error2:
	pty_delete_node( psMasterNode );
      error1:
	kfree( psCookie );
	UNLOCK( psParentNode->fn_hMutex );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_ioctl( void *pVolData, void *pNode, void *pCookie, int nCmd, void *pBuf, bool bFromKernel )
{
	FileNode_s *psNode = pNode;
	PtyFileCookie_s *psCookie = pCookie;
	int nError = 0;

	if ( NULL == psNode->fn_psTty )
	{
		return ( -EINVAL );
	}

	if ( nCmd == FIONBIO )
	{
		int nArg;

		if ( bFromKernel )
		{
			nArg = *( ( int * )pBuf );
		}
		else
		{
			nError = memcpy_from_user( &nArg, pBuf, sizeof( nArg ) );
		}
		if ( nError >= 0 )
		{
			if ( nArg == false )
			{
				psCookie->nFlags &= ~O_NONBLOCK;
			}
			else
			{
				psCookie->nFlags |= O_NONBLOCK;
			}
		}
		return ( nError );
	}
	if ( nCmd == TIOCPKT )
	{
		int nArg;

		if ( IS_MASTER( psNode ) == false )
		{
			return ( -ENOTTY );
		}

		if ( bFromKernel )
		{
			nArg = *( ( int * )pBuf );
		}
		else
		{
			nError = memcpy_from_user( &nArg, pBuf, sizeof( nArg ) );
		}
		if ( nError >= 0 )
		{
			psNode->fn_bPacketMode = ( nArg != false );
		}
		return ( nError );
	}
	if ( nCmd == FIONREAD && IS_MASTER( psNode ) )
	{
		int nSize = psNode->fn_nSize;

		if ( bFromKernel )
		{
			*( ( int * )pBuf ) = nSize;
		}
		else
		{
			nError = memcpy_to_user( pBuf, &nSize, sizeof( nSize ) );
		}
		return ( nError );
	}

	nError = tty_ioctl( psNode->fn_psTty, nCmd, pBuf, bFromKernel );
	if ( nError == -ENOIOCTLCMD )
	{
		printk( "pty_ioctl() Unknown command %d\n", nCmd );
		nError = -EINVAL;
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_set_flags( void *pVolume, void *pNode, void *pCookie, uint32 nFlags )
{
	PtyFileCookie_s *psCookie = pCookie;

	kassertw( NULL != psCookie );
	psCookie->nFlags = nFlags & O_NONBLOCK;
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_isatty( void *pVolData, void *pNode )
{
	FileNode_s *psNode = pNode;

	kassertw( NULL != psNode );

	if ( psNode->fn_psParent == NULL )
	{
		return ( 0 );
	}
	switch ( psNode->fn_psParent->fn_nInodeNum )
	{
	case PTY_SLAVE:
	case PTY_MASTER:
		return ( 1 );
	default:
		return ( 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void pty_notify_read_select( FileNode_s *psNode )
{
	SelectRequest_s *psReq;

	for ( psReq = psNode->fn_psFirstReadSelReq; NULL != psReq; psReq = psReq->sr_psNext )
	{
		psReq->sr_bReady = true;
		unlock_semaphore( psReq->sr_hSema );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void pty_notify_write_select( FileNode_s *psNode )
{
	SelectRequest_s *psReq;

	for ( psReq = psNode->fn_psFirstWriteSelReq; NULL != psReq; psReq = psReq->sr_psNext )
	{
		psReq->sr_bReady = true;
		unlock_semaphore( psReq->sr_hSema );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Reading the slave waits for input of the terminal, and writing to
 *	the master for space in its input queue; both are the terminal's.
 *	Reading the master waits for output in the master's buffer, and
 *	writing to the slave for space in that buffer.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_add_select_req( void *pVolume, void *pNode, void *pCookie, SelectRequest_s *psReq )
{
	FileNode_s *psNode = pNode;
	FileNode_s *psMaster = ( IS_SLAVE( psNode ) ) ? psNode->fn_psPartner : psNode;

	if ( NULL == psNode->fn_psTty )
	{
		return ( 0 );
	}

	switch ( psReq->sr_nMode )
	{
	case SELECT_READ:
		if ( IS_SLAVE( psNode ) )
		{
			tty_add_read_select( psNode->fn_psTty, psReq );
			break;
		}
		LOCK( psMaster->fn_hMutex );
		psReq->sr_psNext = psMaster->fn_psFirstReadSelReq;
		psMaster->fn_psFirstReadSelReq = psReq;
		if ( pty_can_read( psMaster ) != 0 )
		{
			pty_notify_read_select( psMaster );
		}
		UNLOCK( psMaster->fn_hMutex );
		break;

	case SELECT_WRITE:
		if ( IS_MASTER( psNode ) )
		{
			tty_add_space_select( psNode->fn_psTty, psReq );
			break;
		}
		LOCK( psMaster->fn_hMutex );
		psReq->sr_psNext = psMaster->fn_psFirstWriteSelReq;
		psMaster->fn_psFirstWriteSelReq = psReq;
		if ( pty_can_write( psMaster, 1 ) != 0 )
		{
			pty_notify_write_select( psMaster );
		}
		UNLOCK( psMaster->fn_hMutex );
		break;

	case SELECT_EXCEPT:
		break;

	default:
		kerndbg( KERN_DEBUG, "pty_add_select_req(): unknown mode %d\n", psReq->sr_nMode );
		break;
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int pty_rem_select_req( void *pVolume, void *pNode, void *pCookie, SelectRequest_s *psReq )
{
	FileNode_s *psNode = pNode;
	FileNode_s *psMaster = ( IS_SLAVE( psNode ) ) ? psNode->fn_psPartner : psNode;
	SelectRequest_s **ppsTmp = NULL;

	if ( NULL == psNode->fn_psTty )
	{
		return ( 0 );
	}

	switch ( psReq->sr_nMode )
	{
	case SELECT_READ:
		if ( IS_SLAVE( psNode ) )
		{
			tty_rem_read_select( psNode->fn_psTty, psReq );
			return ( 0 );
		}
		ppsTmp = &psMaster->fn_psFirstReadSelReq;
		break;

	case SELECT_WRITE:
		if ( IS_MASTER( psNode ) )
		{
			tty_rem_space_select( psNode->fn_psTty, psReq );
			return ( 0 );
		}
		ppsTmp = &psMaster->fn_psFirstWriteSelReq;
		break;

	case SELECT_EXCEPT:
		break;

	default:
		kerndbg( KERN_DEBUG, "pty_rem_select_req(): unknown mode %d\n", psReq->sr_nMode );
		break;
	}

	if ( NULL != ppsTmp )
	{
		LOCK( psMaster->fn_hMutex );
		for ( ; NULL != *ppsTmp; ppsTmp = &( ( *ppsTmp )->sr_psNext ) )
		{
			if ( *ppsTmp == psReq )
			{
				*ppsTmp = psReq->sr_psNext;
				break;
			}
		}
		UNLOCK( psMaster->fn_hMutex );
	}

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static FSOperations_s g_sOperations = {
	NULL,			// op_probe
	pty_mount,		// op_mount
	NULL,			// op_unmount
	pty_read_inode,
	pty_write_inode,
	pty_lookup,		/* Lookup       */
	NULL,			/* access       */
	pty_create,		/* create       */
	NULL,			/* mkdir        */
	NULL,			/* mknod        */
	NULL,			/* symlink      */
	NULL,			/* link         */
	NULL,			/* rename       */
	NULL,			/* unlink       */
	NULL,			/* rmdir        */
	NULL,			/* readlink     */
	NULL,			/* ppendir      */
	NULL,			/* closedir     */
	NULL,			/* RewindDir    */
	pty_read_dir,		/* ReadDir      */
	pty_open,
	pty_close,
	NULL,			/* FreeCookie   */
	pty_read,		// op_read
	pty_write,		// op_write
	NULL,			// op_readv
	NULL,			// op_writev
	pty_ioctl,		/* ioctl        */
	pty_set_flags,		/* setflags     */
	pty_rstat,
	pty_wstat,		/* wstat        */
	NULL,			/* fsync        */
	NULL,			/* initialize   */
	NULL,			/* sync         */
	NULL,			/* rfsstat      */
	NULL,			/* wfsstat      */
	pty_isatty,		/* isatty       */
	pty_add_select_req,	/* add_select_req     */
	pty_rem_select_req,	/* rem_select_req     */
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

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void init_pty( void )
{
	init_tty();
	register_file_system( "_pty_device_", &g_sOperations, FSDRIVER_API_VERSION );
}
