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
#include <kernel/device.h>
#include <kernel/time.h>
#include <kernel/semaphore.h>
#include <kernel/seqlock.h>
#include <kernel/kdebug.h>
#include <kernel/areas.h>
#include <kernel/smp.h>
#include <kernel/dirent.h>
#include <kernel/fcntl.h>
#include <kernel/mman.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <posix/errno.h>
#include <posix/unistd.h>
#include <posix/utime.h>
#include <posix/limits.h>
#include <posix/select.h>
#include <macros.h>

#include <vfs/vfs.h>
#include <inc/scheduler.h>
#include <inc/sysbase.h>
#include <inc/areas.h>

static const int O_OPEN_CONTROL_FLAGS = (O_CREAT|O_EXCL|O_NOCTTY|O_TRUNC|O_DIRECTORY|O_NOTRAVERSE);

static int lookup_parent_inode( Inode_s *psParent, const char *pzPath, const char **ppzName, int *pnNameLen, Inode_s **ppsResInode );

void init_flock( void );

static IoContext_s *g_psKernelIoContext;

static bool g_bFixMode = false;

IoContext_s *get_current_iocxt( bool bKernel )
{
	return ( ( bKernel ) ? g_psKernelIoContext : CURRENT_PROC->pr_psIoContext );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_rstat( Inode_s *psInode, struct stat *psStat, bool bKernel )
{
	int nError = -EACCES;

	LOCK_INODE_RO( psInode );
	if ( NULL != psInode->i_psOperations->rstat )
	{
		memset( psStat, 0, sizeof( struct stat ) );
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->rstat( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psStat );
	}
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

typedef struct
{
	mode_t nMode;
	uid_t nUID;
	gid_t nGID;
} FileMode_s;

/* The modes and the owners in the inodes. They are read for each directory of
 * each path, and written when a file is first used and when they change.
 */
static SEQ_LOCK( g_sModeLock, "inode_modes" );

/*
 * The mode and the owner of a file. The file system is asked once, and again
 * after cfs_wstat() changed them: asking it locks the volume, which costs
 * more than all the rest of a check. Is the answer older than a change that
 * was made meanwhile, i_nModeChanges tells, and it is not kept.
 */
static int get_mode( Inode_s *psInode, FileMode_s *psMode )
{
	struct stat sStat;
	uint32 nChanges;
	uint32 nSeq;
	uint32 nFlg;
	bool bKnown;
	int nError;

	do
	{
		nSeq = read_seqbegin( &g_sModeLock );
		bKnown = psInode->i_bModeKnown;
		nChanges = psInode->i_nModeChanges;
		psMode->nMode = psInode->i_nMode;
		psMode->nUID = psInode->i_nUID;
		psMode->nGID = psInode->i_nGID;
	} while ( read_seqretry( &g_sModeLock, nSeq ) );

	if ( bKnown )
	{
		return ( 0 );
	}
	nError = cfs_rstat( psInode, &sStat, true );
	if ( nError < 0 )
	{
		return ( nError );
	}
	psMode->nMode = sStat.st_mode;
	psMode->nUID = sStat.st_uid;
	psMode->nGID = sStat.st_gid;

	if ( psInode->i_psVolume->v_bModesChange == false )
	{
		nFlg = write_seqlock_disable( &g_sModeLock );
		if ( psInode->i_nModeChanges == nChanges )
		{
			psInode->i_nMode = psMode->nMode;
			psInode->i_nUID = psMode->nUID;
			psInode->i_nGID = psMode->nGID;
			psInode->i_bModeKnown = true;
			psInode->i_bAllMaySearch = S_ISDIR( psMode->nMode ) && ( psMode->nMode & 0111 ) == 0111;
		}
		write_sequnlock_enable( &g_sModeLock, nFlg );
	}
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_wstat( Inode_s *psInode, struct stat *psStat, int nMask )
{
	int nError = -EACCES;

	LOCK_INODE_RO( psInode );
	if ( NULL != psInode->i_psOperations->wstat )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->wstat( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psStat, nMask );
	}
	UNLOCK_INODE_RO( psInode );
	/* also after an error: the file system may have done a part of it */
	if ( nMask & ( WSTAT_MODE | WSTAT_UID | WSTAT_GID ) )
	{
		uint32 nFlg = write_seqlock_disable( &g_sModeLock );

		psInode->i_nModeChanges++;
		psInode->i_bModeKnown = false;
		psInode->i_bAllMaySearch = false;
		write_sequnlock_enable( &g_sModeLock, nFlg );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_readlink( Inode_s *psInode, char *pzBuffer, int nBufLen )
{
	int nError = -EACCES;

	LOCK_INODE_RO( psInode );
	if ( psInode->i_psOperations->readlink != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->readlink( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, pzBuffer, nBufLen );
	}
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_locate_inode( Inode_s *psParent, const char *pzName, int nNameLen, Inode_s **ppsRes, bool bFollowMount )
{
	IoContext_s *psCtx = get_current_iocxt( false );
	ino_t nInodeNum;
	int nError;

	if ( 2 == nNameLen && ( '.' == pzName[0] && '.' == pzName[1] ) && psParent->i_nInode == psParent->i_psVolume->v_nRootInode )
	{
		if ( psParent != psCtx->ic_psRootDir )
		{
			psParent = psParent->i_psVolume->v_psMountPoint;
		}
		else
		{
			atomic_inc( &psParent->i_nCount );
			*ppsRes = psParent;
			return ( 0 );
		}
	}

	LOCK_INODE_RO( psParent );

	if ( NULL == psParent->i_psOperations->locate_inode )
	{
		nError = -EACCES;
		goto error;
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psParent->i_psOperations->locate_inode( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nNameLen, &nInodeNum );
	if ( nError >= 0 )
	{
		/* the file system's error: devfs gives -ENOENT for a node that
		   went after locate_inode() found it */
		*ppsRes = do_get_inode( psParent->i_psVolume->v_nDevNum, nInodeNum, bFollowMount, true, &nError );
	}
      error:
	UNLOCK_INODE_RO( psParent );
	return ( nError );
}

/**
 * Tells whether the caller may do to a file what nMode says, of MAY_READ,
 * MAY_WRITE, and MAY_RUN, which for a directory is MAY_SEARCH. The answer
 * comes from the mode of the file and its owner and group, as on Linux; the
 * super user may do everything but run a file that nobody may run.
 * \param bEffective check as the ids that file operations use, not as the
 *     real ids.
 */
int check_access( Inode_s *psInode, int nMode, bool bEffective )
{
	Process_s *psProc = CURRENT_PROC;
	uid_t nUID = ( bEffective ) ? psProc->pr_nFSUID : psProc->pr_nUID;
	gid_t nGID = ( bEffective ) ? psProc->pr_nFSGID : psProc->pr_nGID;
	bool bRoot = nUID == 0 || g_sSysBase.ex_bSingleUserMode;
	FileMode_s sMode;
	int nBits;
	int nError;
	int i;

	if ( bRoot && ( nMode & MAY_RUN ) == 0 )
	{
		return ( 0 );
	}
	nError = get_mode( psInode, &sMode );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( bRoot )
	{
		return ( ( S_ISDIR( sMode.nMode ) || ( sMode.nMode & 0111 ) != 0 ) ? 0 : -EACCES );
	}
	nBits = sMode.nMode & 7;
	if ( nUID == sMode.nUID )
	{
		nBits = ( sMode.nMode >> 6 ) & 7;
	}
	else if ( nGID == sMode.nGID )
	{
		nBits = ( sMode.nMode >> 3 ) & 7;
	}
	else
	{
		for ( i = 0; i < psProc->pr_nNumGroups; ++i )
		{
			if ( psProc->pr_anGroups[i] == sMode.nGID )
			{
				nBits = ( sMode.nMode >> 3 ) & 7;
				break;
			}
		}
	}
	return ( ( ( nBits & nMode ) == nMode ) ? 0 : -EACCES );
}

/* search_dir() for a directory that not everyone may search, or whose mode is
 * not known yet.
 */
static int check_search( Inode_s *psDir )
{
	FileMode_s sMode;
	int nError;

	if ( psDir->i_psVolume->v_bModesChange && is_root( true ) )
	{
		return ( 0 );	/* without asking a server for the mode */
	}
	nError = check_access( psDir, MAY_SEARCH, true );
	if ( nError == -EACCES && get_mode( psDir, &sMode ) >= 0 && S_ISDIR( sMode.nMode ) == false )
	{
		nError = -ENOTDIR;
	}
	return ( nError );
}

/*
 * The inode of pzName in the directory psParent, for a caller that may
 * search it. Most directories are open to everyone, so that it does not
 * matter who the caller is; this is done for each directory of each path.
 */
static int search_dir( Inode_s *psParent, const char *pzName, int nNameLen, Inode_s **ppsRes, bool bFollowMount )
{
	if ( psParent->i_bAllMaySearch == false )
	{
		int nError = check_search( psParent );

		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	return ( cfs_locate_inode( psParent, pzName, nNameLen, ppsRes, bFollowMount ) );
}

/*
 * Whether the caller may add pzName to the directory psDir. A name that is
 * there already gives -EEXIST also where the caller may add none, as on
 * Linux: mkdir -p depends on it.
 */
static int check_create( Inode_s *psDir, const char *pzName, int nNameLen )
{
	Inode_s *psInode;
	int nError = ( is_root( true ) ) ? 0 : check_access( psDir, MAY_WRITE | MAY_SEARCH, true );

	if ( nError == -EACCES && search_dir( psDir, pzName, nNameLen, &psInode, false ) >= 0 )
	{
		put_inode( psInode );
		nError = -EEXIST;
	}
	return ( nError );
}

/*
 * Whether the caller may take pzName out of the directory psDir, or put
 * another file in its place. In a directory with the sticky bit, such as
 * /tmp, only the owner of the file or of the directory may.
 * \param psNewDir the directory that the file moves to, or NULL: a directory
 *     that moves to another one gets a new "..", so it has to be writable.
 */
static int check_remove( Inode_s *psDir, const char *pzName, int nNameLen, Inode_s *psNewDir )
{
	uid_t nUID = CURRENT_PROC->pr_nFSUID;
	FileMode_s sDirMode;
	FileMode_s sMode;
	Inode_s *psInode;
	int nAllowed;
	int nError;

	if ( is_root( true ) )
	{
		return ( 0 );
	}
	nAllowed = check_access( psDir, MAY_WRITE | MAY_SEARCH, true );
	nError = get_mode( psDir, &sDirMode );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( nAllowed >= 0 && ( sDirMode.nMode & S_ISVTX ) == 0 && ( psNewDir == NULL || psNewDir == psDir ) )
	{
		return ( 0 );	/* whatever the name stands for */
	}
	/* a name that is not there gives ENOENT before anything else */
	nError = search_dir( psDir, pzName, nNameLen, &psInode, false );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = ( nAllowed < 0 ) ? nAllowed : get_mode( psInode, &sMode );
	if ( nError >= 0 && ( sDirMode.nMode & S_ISVTX ) && nUID != sMode.nUID && nUID != sDirMode.nUID )
	{
		nError = -EPERM;
	}
	if ( nError >= 0 && psNewDir != NULL && psNewDir != psDir && S_ISDIR( sMode.nMode ) )
	{
		nError = check_access( psInode, MAY_WRITE, true );
	}
	put_inode( psInode );
	return ( nError );
}

/*
 * Whether the caller may give a file other times: its owner may, and who
 * may write it may set them to now.
 */
static int check_set_times( Inode_s *psInode, bool bNow )
{
	FileMode_s sMode;
	int nError;

	if ( is_root( true ) )
	{
		return ( 0 );
	}
	nError = get_mode( psInode, &sMode );
	if ( nError < 0 || CURRENT_PROC->pr_nFSUID == sMode.nUID )
	{
		return ( nError );
	}
	return ( bNow ? check_access( psInode, MAY_WRITE, true ) : -EPERM );
}

/** Whether the caller may run the file that the kernel has open as nFile */
int check_run( int nFile )
{
	File_s *psFile = get_fd( true, nFile );
	int nError;

	if ( psFile == NULL )
	{
		return ( -EBADF );
	}
	nError = check_access( psFile->f_psInode, MAY_RUN, true );
	put_fd( psFile );
	return ( nError );
}

/** check_access() for the file at pzPath */
int check_path( const char *pzPath, int nMode )
{
	Inode_s *psInode;
	int nError = get_named_inode( NULL, pzPath, &psInode, true, true );

	if ( nError >= 0 )
	{
		nError = check_access( psInode, nMode, true );
		put_inode( psInode );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_create( Inode_s *psParent, const char *pzName, int nNameLen, int nFlags, int nPerms, File_s *psFile )
{
	int nError = check_create( psParent, pzName, nNameLen );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = -EACCES;

	LOCK_INODE_RO( psParent );

	if ( psParent->i_psOperations->create != NULL )
	{
		ino_t nInodeNum;

		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psParent->i_psOperations->create( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nNameLen, nFlags, nPerms & ~CURRENT_THREAD->tr_nUMask, &nInodeNum, &psFile->f_pFSCookie );
		if ( nError >= 0 )
		{
			psFile->f_psInode = get_inode( psParent->i_psVolume->v_nDevNum, nInodeNum, true );
			psFile->f_nType = FDT_FILE;
			add_file_to_inode( psFile->f_psInode, psFile );
		}
	}
	UNLOCK_INODE_RO( psParent );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_symlink( Inode_s *psParent, const char *pzName, int nNameLen, const char *pzNewPath )
{
	int nError = check_create( psParent, pzName, nNameLen );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = -EPERM;

	LOCK_INODE_RO( psParent );

	if ( psParent->i_psOperations->symlink != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psParent->i_psOperations->symlink( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nNameLen, pzNewPath );
	}
	else
	{
		printk( "Error: File system %p dont support symlinks\n", psParent->i_psOperations );
	}
	UNLOCK_INODE_RO( psParent );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_ioctl( File_s *psFile, int nCmd, void *pBuffer, bool bFromKernel )
{
	Inode_s *psInode = psFile->f_psInode;
	int nError = -ENOTTY;

	if ( psFile->f_nType == FDT_INDEX_DIR || psFile->f_nType == FDT_ATTR_DIR )
	{
		return ( -EINVAL );
	}

	kassertw( NULL != psInode );

	LOCK_INODE_RO( psInode );

	if ( psInode->i_psOperations->ioctl != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->ioctl( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, nCmd, pBuffer, bFromKernel );
	}
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/**
 * \par Description:
 * Adds a select request to a currently open file.
 * 
 * The file's inode is locked in this function and is unlocked by a matching
 * call to cfs_rem_select_request().
 */
static int cfs_add_select_request( File_s *psFile, SelectRequest_s *psReq )
{
	int nError;
	Inode_s *psInode;

	kassertw( NULL != psFile );
	kassertw( NULL != psFile->f_psInode );

	if ( psFile == NULL || psReq == NULL )
		return -EINVAL;

	psInode = psFile->f_psInode;
	if ( psInode == NULL || psInode->i_psVolume == NULL )
		return -EINVAL;

	LOCK_INODE_RO( psInode );

	if ( NULL != psInode->i_psOperations->add_select_req )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->add_select_req( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, psReq );
	}
	else
	{
		if ( psReq->sr_nMode != SELECT_EXCEPT )
		{
			psReq->sr_bReady = true;
			UNLOCK( psReq->sr_hSema );
		}
//    printk( "Error: File system %x doesn't support add_select_req\n",
//            psInode->i_psOperations );
		nError = 0;
	}

    /**
     * We unlock the inode later when the select request is removed
     * (see cfs_rem_select_req) unless an error occurs or the request
     * was not queued.
     */
	if ( nError < 0 || psInode->i_psOperations->add_select_req == NULL )
	{
		UNLOCK_INODE_RO( psInode );
	}

	return ( nError );
}

/**
 * \par Description:
 * Removes a select request from a currently open file.
 * 
 * The file's inode is unlocked in this function -- it was locked by a matching
 * call to cfs_add_select_request().
 */
static int cfs_rem_select_request( File_s *psFile, SelectRequest_s *psReq )
{
	int nError = 0;
	Inode_s *psInode;

	kassertw( NULL != psFile );
	kassertw( NULL != psFile->f_psInode );

	psInode = psFile->f_psInode;

	if ( psInode->i_psOperations->rem_select_req != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->rem_select_req( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, psReq );

		UNLOCK_INODE_RO( psInode );
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int cfs_truncate( Inode_s *psInode, off_t nLength )
{
	int nError = -ENOSYS;

	LOCK_INODE_RO( psInode );
	if ( NULL != psInode->i_psOperations->truncate )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->truncate( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, nLength );
	}
	UNLOCK_INODE_RO( psInode );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int follow_sym_link( Inode_s **ppsParent, Inode_s **ppsInode, struct stat *psStat )
{
	Thread_s *psThread = CURRENT_THREAD;
	Inode_s *psInode = *ppsInode;
	int nError = 0;
	char *pzLinkBuffer = NULL;
	int nNestCount = 0;
	struct stat sStatBuf;

	if ( psThread->tr_nSymLinkDepth > 5 )
	{
		return ( -ELOOP );
	}

	if ( psStat == NULL )
	{
		psStat = &sStatBuf;
		nError = cfs_rstat( psInode, psStat, true );
		if ( nError < 0 )
		{
			return ( 0 );	// FIXME: Should be nError, fix when all FS's support rstat()
		}
	}
//    atomic_inc( &psParent->i_nCount );
	psThread->tr_nSymLinkDepth++;
	while ( S_ISLNK( psStat->st_mode ) )
	{
		Inode_s *psNewParent;
		Inode_s *psNewInode;
		const char *pzName;
		int nNameLen;

		if ( nNestCount++ > MAXSYMLINKS )
		{
			nError = -ELOOP;
			break;
		}
		if ( pzLinkBuffer == NULL )
		{
			pzLinkBuffer = kmalloc( PATH_MAX, MEMF_KERNEL );
			if ( pzLinkBuffer == NULL )
			{
				nError = -ENOMEM;
				break;
			}
		}
		nError = cfs_readlink( psInode, pzLinkBuffer, PATH_MAX );
		if ( nError == PATH_MAX )
		{
			nError = -ENAMETOOLONG;
			break;
		}
		if ( nError < 0 )
		{
			break;
		}
		pzLinkBuffer[nError] = '\0';

		nError = lookup_parent_inode( *ppsParent, pzLinkBuffer, &pzName, &nNameLen, &psNewParent );

		if ( nError < 0 )
		{
			break;
		}
		if ( 0 != nNameLen && !( 1 == nNameLen && '.' == pzName[0] ) )
		{
			nError = search_dir( psNewParent, pzName, nNameLen, &psNewInode, true );
			if ( nError < 0 )
			{
				put_inode( psNewParent );
				break;
			}
		}
		else
		{
			atomic_inc( &psNewParent->i_nCount );
			psNewInode = psNewParent;
		}
		put_inode( *ppsParent );
		put_inode( psInode );
		*ppsParent = psNewParent;
		psInode = psNewInode;

		nError = cfs_rstat( psInode, psStat, true );
		if ( nError < 0 )
		{
			nError = 0;	// FIXME: Should be removed when all FS's support rstat()
			break;
		}
	}
	psThread->tr_nSymLinkDepth--;

//    put_inode( psParent );

	if ( pzLinkBuffer != NULL )
	{
		kfree( pzLinkBuffer );
	}
	*ppsInode = psInode;
	return ( nError );
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int lookup_parent_inode( Inode_s *psParent, const char *pzPath, const char **ppzName, int *pnNameLen, Inode_s **ppsResInode )
{
	IoContext_s *psCtx = get_current_iocxt( false );
	Inode_s *psInode;
	const char *pzCurName;
	int nError = 0;
	int nLen = 0;
	int i;
	char c;

	*ppsResInode = NULL;

	LOCK( psCtx->ic_hLock );
	if ( pzPath[0] == '/' )
	{
		psParent = psCtx->ic_psRootDir;
		pzPath++;
	}
	else
	{
		if ( psParent == NULL )
		{
			psParent = psCtx->ic_psCurDir;
		}
	}

	if ( NULL != psParent )
	{
		atomic_inc( &psParent->i_nCount );
	}
	else
	{
		printk( "Error: Could not find CWD on %s\n", pzPath );
		nError = -EINVAL;
		UNLOCK( psCtx->ic_hLock );
		goto error;
	}
	UNLOCK( psCtx->ic_hLock );

	pzCurName = pzPath;

	if ( nError >= 0 )
	{
		psInode = psParent;	/*      In case the path only contain a file name       */

		for ( i = 0, nLen = 0; ( c = pzPath[i] ); ++i )
		{
			if ( '/' == c )
			{
				if ( 0 != nLen )
				{
					int j;

					/* Slashes that end the path belong to the last name,
					 * which is left to the caller. */
					for ( j = i + 1; pzPath[j] == '/'; ++j )
						/* EMPTY */ ;
					if ( pzPath[j] == 0 )
					{
						break;
					}

					nError = search_dir( psParent, pzCurName, nLen, &psInode, true );

					if ( 0 == nError )
					{
						nError = follow_sym_link( &psParent, &psInode, NULL );
						if ( nError < 0 )
						{
							put_inode( psInode );
						}
					}
					put_inode( psParent );

					if ( nError < 0 )
					{
						psInode = NULL;
						break;
					}
					nLen = 0;
					psParent = psInode;
					pzCurName = &pzPath[i + 1];
				}
				else
				{
					psInode = psParent;
					pzCurName = &pzPath[i + 1];
				}
			}
			else
			{
				nLen++;
			}
		}
	}
	*ppsResInode = psInode;
	*ppzName = pzCurName;
	*pnNameLen = nLen;
      error:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int get_named_inode( Inode_s *psRoot, const char *pzName, Inode_s **ppsResInode, bool bFollowMount, bool bFollowSymlink )
{
	Inode_s *psInode = NULL;
	Inode_s *psParent;
	struct stat sStat;
	bool bMustBeDir;
	int nLen;
	int nError;

	*ppsResInode = NULL;

	/* Check for an empty name */
	if ( pzName[0] == '\0' )
	{
		nError = -ENOENT;
		goto error1;
	}

	nError = lookup_parent_inode( psRoot, pzName, &pzName, &nLen, &psParent );

	if ( 0 != nError )
	{
		goto error1;
	}
	if ( 0 != nLen && !( 1 == nLen && '.' == pzName[0] ) )
	{
		nError = search_dir( psParent, pzName, nLen, &psInode, bFollowMount );

		if ( nError < 0 )
		{
			goto error2;
		}
	}
	else
	{
		atomic_inc( &psParent->i_nCount );
		psInode = psParent;
	}

	/* A slash after the name asks for a directory, behind a link too */
	bMustBeDir = ( nLen > 0 && pzName[nLen] == '/' );

	if ( bFollowSymlink || bMustBeDir )
	{
		nError = follow_sym_link( &psParent, &psInode, NULL );
		if ( nError < 0 )
		{
			goto error3;
		}

	}
	if ( bMustBeDir && cfs_rstat( psInode, &sStat, true ) >= 0 && S_ISDIR( sStat.st_mode ) == false )
	{
		nError = -ENOTDIR;
		goto error3;
	}
	put_inode( psParent );

	*ppsResInode = psInode;
	return ( 0 );
      error3:
	put_inode( psInode );
      error2:
	put_inode( psParent );
      error1:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

File_s *alloc_fd( void )
{
	File_s *psFile;

	psFile = kmalloc( sizeof( File_s ), MEMF_KERNEL | MEMF_CLEAR );

	if ( psFile != NULL )
	{
		atomic_inc( &g_sSysBase.ex_nOpenFileCount );
	}
	return ( psFile );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void free_fd( File_s *psFile )
{
	if ( psFile == NULL )
	{
		printk( "Error: free_fd() called with NULL pointer!\n" );
		return;
	}
	atomic_dec( &g_sSysBase.ex_nOpenFileCount );
	kfree( psFile );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

File_s *get_fd( bool bKernel, int nFile )
{
	IoContext_s *psCtx = get_current_iocxt( bKernel );
	File_s *psFile = NULL;

	LOCK( psCtx->ic_hLock );

	if ( nFile >= 0 && nFile < psCtx->ic_nCount && psCtx->ic_apsFiles[nFile] != NULL )
	{
		psFile = psCtx->ic_apsFiles[nFile];
		atomic_inc( &psFile->f_nRefCount );
	}
	UNLOCK( psCtx->ic_hLock );

	return ( psFile );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int put_fd( File_s *psFile )
{
	Inode_s *psInode = psFile->f_psInode;

	if ( !atomic_dec_and_test( &psFile->f_nRefCount ) )
	{
		return ( 0 );
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );

	LOCK_INODE_RO( psInode );
	switch ( psFile->f_nType )
	{
	case FDT_INDEX_DIR:
		if ( psInode->i_psOperations->close_indexdir != NULL )
		{
			psInode->i_psOperations->close_indexdir( psInode->i_psVolume->v_pFSData, psFile->f_pFSCookie );
		}
		break;
	case FDT_ATTR_DIR:
		if ( psInode->i_psOperations->close_attrdir != NULL )
		{
			psInode->i_psOperations->close_attrdir( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie );
		}
		break;
	default:
		if ( psInode->i_psOperations->close != NULL )
		{
			psInode->i_psOperations->close( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie );
		}
		break;
	}
	remove_file_from_inode( psInode, psFile );
	UNLOCK_INODE_RO( psInode );
	put_inode( psInode );
	free_fd( psFile );

	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int remove_fd( bool bKernel, int nFile )
{
	IoContext_s *psCtx = get_current_iocxt( bKernel );
	File_s *psFile = NULL;

	if ( NULL == psCtx )
	{
		panic( "remove_fd() psCtx == NULL. bKernel == %d\n", bKernel );
		return ( -EINVAL );
	}

	LOCK( psCtx->ic_hLock );

	if ( nFile >= 0 && nFile < psCtx->ic_nCount && psCtx->ic_apsFiles[nFile] != NULL )
	{
		psFile = psCtx->ic_apsFiles[nFile];
		psCtx->ic_apsFiles[nFile] = NULL;
		SETBIT( psCtx->ic_panAlloc, nFile, false );
	}

	UNLOCK( psCtx->ic_hLock );

	if ( NULL != psFile && psFile->f_psInode != NULL )
	{
		if( psFile->f_psInode->i_psFirstLock != NULL )
			unlock_inode_record( psFile->f_psInode, 0, MAX_FILE_OFFSET );
		return ( put_fd( psFile ) );
	}
	else
	{
		return ( 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int new_fd( bool bKernel, int nNewFile, int nBase, File_s *psFile, bool bCloseOnExec )
{
	IoContext_s *psCtx = get_current_iocxt( bKernel );
	File_s *psOldFile = NULL;
	int nError;

	if ( NULL == psCtx )
	{
		panic( "new_fd() psCtx == NULL. bKernel == %d\n", bKernel );
		return ( -EINVAL );
	}

	LOCK( psCtx->ic_hLock );

	if ( nNewFile >= 0 )
	{
		if ( nNewFile >= psCtx->ic_nCount )
		{
			nError = -EBADF;
			goto error;
		}
		psOldFile = psCtx->ic_apsFiles[nNewFile];
	}
	else
	{
		int i;
		bool bFirst = true;

		for ( i = nBase / 32; i < psCtx->ic_nCount / 32; ++i )
		{
			if ( psCtx->ic_panAlloc[i] != ~0 )
			{
				int j = ( bFirst ) ? ( nBase % 32 ) : 0;

				bFirst = false;

				for ( ; j < 32; ++j )
				{
					if ( GETBIT( psCtx->ic_panAlloc, i * 32 + j ) == false )
					{
						nNewFile = i * 32 + j;
						break;
					}
				}
				if ( nNewFile < 0 )
				{
					printk( "PANIC: new_fd() aliens allocates file descriptors.\n" );
				}
				break;
			}
		}
	}
	if ( nNewFile < 0 )
	{
		nError = -EMFILE;
		goto error;
	}
	kassertw( nNewFile >= 0 && nNewFile < psCtx->ic_nCount );

	SETBIT( psCtx->ic_panAlloc, nNewFile, true );
	SETBIT( psCtx->ic_panCloseOnExec, nNewFile, bCloseOnExec );

	psCtx->ic_apsFiles[nNewFile] = psFile;

	atomic_inc( &psFile->f_nRefCount );
	nError = nNewFile;

      error:
	UNLOCK( psCtx->ic_hLock );

	if ( NULL != psOldFile )
	{
		put_fd( psOldFile );
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_fsync( int nFile )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		printk( "Error: sys_fsync() invalid file descriptor %d\n", nFile );
		return ( -EBADF );
	}

	Inode_s *psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );
	if ( NULL != psInode->i_psOperations->fsync )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->fsync( psInode->i_psVolume->v_pFSData, psInode->i_pFSData );
	}
	else
	{
		nError = ( -ENOSYS );
	}
	UNLOCK_INODE_RO( psInode );

	put_fd( psFile );

	return ( nError );
}

/* Whether a file is open for what nMode says, O_RDONLY or O_WRONLY */
static bool is_open_for( File_s *psFile, int nMode )
{
	int nOpen = psFile->f_nMode & O_ACCMODE;

	return ( nOpen == nMode || nOpen == O_RDWR );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_truncate( const char *a_pzPath, uint32 nLenLow, uint32 nLenHigh )
{
	Inode_s *psInode;
	char *pzPath;
	int nError;

	off_t nLength = ((off_t)nLenHigh << 32 ) | nLenLow;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_truncate() failed to dup source path\n" );
		return ( nError );
	}

	nError = get_named_inode( NULL, pzPath, &psInode, true, true );

	if ( nError < 0 )
	{
		goto error1;
	}

	nError = check_access( psInode, MAY_WRITE, true );
	if ( nError >= 0 )
	{
		nError = cfs_truncate( psInode, nLength );
	}

	put_inode( psInode );
      error1:
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_ftruncate( int nFile, uint32 nLenLow, uint32 nLenHigh )
{
	File_s *psFile;
	int nError;

	off_t nLength = ((off_t)nLenHigh << 32 ) | nLenLow;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		printk( "Error: sys_ftruncate() invalid file descriptor %d\n", nFile );
		return ( -EBADF );
	}

	nError = ( is_open_for( psFile, O_WRONLY ) ) ? cfs_truncate( psFile->f_psInode, nLength ) : -EINVAL;

	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_umask( int nMask )
{
	return ( atomic_swap( &CURRENT_THREAD->tr_nUMask, nMask & S_IRWXUGO ) );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int open_inode( bool bKernel, Inode_s *psInode, int nType, int nMode )
{
	File_s *psFile;
	int nError;

	psFile = alloc_fd();
	if ( psFile == NULL )
	{
		return ( -ENOMEM );
	}

	psFile->f_nMode = nMode & ~( O_OPEN_CONTROL_FLAGS );
	psFile->f_psInode = psInode;
	psFile->f_nType = nType;

	if ( psInode->i_psOperations->open != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->open( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, nMode, &psFile->f_pFSCookie );
		if ( nError < 0 )
		{
			goto error1;
		}
	}

	nError = new_fd( bKernel, -1, 0, psFile, false );
	if ( nError < 0 )
	{
		goto error2;
	}
	atomic_inc( &psInode->i_nCount );
	add_file_to_inode( psInode, psFile );
	return ( nError );
      error2:
	if ( psInode->i_psOperations->close != NULL )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		psInode->i_psOperations->close( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie );
	}
      error1:
	free_fd( psFile );
	return ( nError );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

/* What open() with nFlags does to the file */
static int get_open_access( int nFlags )
{
	int nMode = ( nFlags & O_TRUNC ) ? MAY_WRITE : 0;

	if ( ( nFlags & O_ACCMODE ) != O_WRONLY )
	{
		nMode |= MAY_READ;
	}
	if ( ( nFlags & O_ACCMODE ) != O_RDONLY )
	{
		nMode |= MAY_WRITE;
	}
	return ( nMode );
}

/*
 * Opens the file pzName in *ppsParent. Files that the kernel opens for
 * itself (bKernel) are not asked whether the caller may.
 */
static int open_file( bool bKernel, Inode_s **ppsParent, const char *pzName, int nNameLen, int nFlags, File_s *psFile )
{
	int nError = 0;

	if ( 0 == nNameLen || ( 1 == nNameLen && '.' == pzName[0] ) )
	{
		nError = ( bKernel ) ? 0 : check_access( *ppsParent, get_open_access( nFlags ), true );
		if ( nError < 0 )
		{
			return ( nError );
		}
		LOCK_INODE_RO( ( *ppsParent ) );

		if ( ( *ppsParent )->i_psOperations->open != NULL )
		{
			kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
			nError = ( *ppsParent )->i_psOperations->open( ( *ppsParent )->i_psVolume->v_pFSData, ( *ppsParent )->i_pFSData, nFlags, &psFile->f_pFSCookie );
		}
		if ( nError >= 0 )
		{
			add_file_to_inode( *ppsParent, psFile );
			atomic_inc( &( *ppsParent )->i_nCount );
			psFile->f_psInode = *ppsParent;
			psFile->f_nType = FDT_DIR;
		}
		UNLOCK_INODE_RO( ( *ppsParent ) );
		return ( nError );
	}
	else
	{
		Inode_s *psInode;
		struct stat sStat;

		nError = search_dir( *ppsParent, pzName, nNameLen, &psInode, true );

		if ( nError < 0 )
		{
			return ( nError );
		}
		if ( ( nFlags & O_CREAT ) && ( nFlags & O_EXCL ) )
		{
			put_inode( psInode );
			return ( -EEXIST );
		}

		nError = cfs_rstat( psInode, &sStat, true );

		if ( nError < 0 )
		{
			put_inode( psInode );
			return ( nError );
		}
		if ( S_ISLNK( sStat.st_mode ) )
		{
			if ( ( nFlags & O_NOTRAVERSE ) == 0 )
			{
				nError = follow_sym_link( ppsParent, &psInode, &sStat );

				if ( nError < 0 )
				{
					put_inode( psInode );
					return ( nError );
				}
			}
		}
		if ( ( ( nFlags & O_DIRECTORY ) || pzName[nNameLen] == '/' ) && S_ISDIR( sStat.st_mode ) == false )
		{
			put_inode( psInode );
			return ( -ENOTDIR );
		}
		if ( bKernel == false && S_ISLNK( sStat.st_mode ) == false )
		{
			nError = check_access( psInode, get_open_access( nFlags ), true );
			if ( nError < 0 )
			{
				put_inode( psInode );
				return ( nError );
			}
		}
		if ( sStat.st_dev == FSID_DEV && sStat.st_ino == DEVFS_DEVTTY )
		{
			Inode_s *psTTY = get_ctty();

			put_inode( psInode );
			if ( psTTY == NULL )
			{
				return ( -ENOTTY );
			}
			psInode = psTTY;
		}

		if ( S_ISFIFO( sStat.st_mode ) )
		{
			Inode_s *psPipe = create_fifo_inode( psInode );

			put_inode( psInode );
			if ( psPipe == NULL )
			{
				return ( -ENOMEM );
			}
			psInode = psPipe;
		}
		LOCK_INODE_RO( psInode );

		if ( psInode->i_psOperations->open != NULL )
		{
			kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
			nError = psInode->i_psOperations->open( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, nFlags, &psFile->f_pFSCookie );
		}
		if ( nError >= 0 )
		{
			add_file_to_inode( psInode, psFile );
			psFile->f_psInode = psInode;
			if ( S_ISDIR( sStat.st_mode ) )
			{
				psFile->f_nType = FDT_DIR;
			}
			else if ( S_ISLNK( sStat.st_mode ) )
			{
				psFile->f_nType = FDT_SYMLINK;
			}
			else if ( S_ISFIFO( sStat.st_mode ) )
			{
				psFile->f_nType = FDT_FIFO;
			}
			else
			{
				psFile->f_nType = FDT_FILE;
			}
		}
		UNLOCK_INODE_RO( psInode );

		if ( nError < 0 )
		{
			put_inode( psInode );
		}
		return ( nError );
	}
}

/*
 * Creates the file pzName in *ppsParent, for open() with O_CREAT once
 * opening it failed. When the name is a symbolic link, its target is
 * created, as on Linux, followed through links whose targets are links
 * again; O_EXCL and O_NOTRAVERSE create no file through a link, so they
 * get the link's -EEXIST. *ppsParent becomes the directory the file is
 * made in.
 */
static int create_file( bool bKernel, Inode_s **ppsParent, const char *pzName, int nNameLen, int nFlags, int nPerms, File_s *psFile, int nDepth );

/* open() with O_CREAT */
static int open_or_create_file( bool bKernel, Inode_s **ppsParent, const char *pzName, int nNameLen, int nFlags, int nPerms, File_s *psFile, int nDepth )
{
	int nError = open_file( bKernel, ppsParent, pzName, nNameLen, nFlags, psFile );

	/* a file that is there, and that the caller may not open */
	if ( nError >= 0 || nError == -EACCES || nError == -EEXIST )
	{
		return ( nError );
	}
	return ( create_file( bKernel, ppsParent, pzName, nNameLen, nFlags, nPerms, psFile, nDepth ) );
}

static int create_file( bool bKernel, Inode_s **ppsParent, const char *pzName, int nNameLen, int nFlags, int nPerms, File_s *psFile, int nDepth )
{
	Inode_s *psInode;
	Inode_s *psNewParent;
	struct stat sStat;
	const char *pzTarget;
	char *pzLinkBuffer;
	int nTargetLen;
	int nError;

	if ( ( nFlags & ( O_EXCL | O_NOTRAVERSE ) ) == 0 && 0 != nNameLen && !( 1 == nNameLen && '.' == pzName[0] ) &&
	     search_dir( *ppsParent, pzName, nNameLen, &psInode, true ) >= 0 )
	{
		nError = cfs_rstat( psInode, &sStat, true );
		if ( nError < 0 || S_ISLNK( sStat.st_mode ) == false )
		{
			put_inode( psInode );
			return ( cfs_create( *ppsParent, pzName, nNameLen, nFlags, nPerms, psFile ) );
		}
		if ( nDepth >= MAXSYMLINKS )
		{
			put_inode( psInode );
			return ( -ELOOP );
		}
		pzLinkBuffer = kmalloc( PATH_MAX, MEMF_KERNEL | MEMF_OKTOFAILHACK );
		if ( pzLinkBuffer == NULL )
		{
			put_inode( psInode );
			return ( -ENOMEM );
		}
		nError = cfs_readlink( psInode, pzLinkBuffer, PATH_MAX );
		put_inode( psInode );
		if ( nError == PATH_MAX )
		{
			nError = -ENAMETOOLONG;
		}
		if ( nError >= 0 )
		{
			pzLinkBuffer[nError] = '\0';
			nError = lookup_parent_inode( *ppsParent, pzLinkBuffer, &pzTarget, &nTargetLen, &psNewParent );
		}
		if ( nError >= 0 )
		{
			nError = open_or_create_file( bKernel, &psNewParent, pzTarget, nTargetLen, nFlags, nPerms, psFile, nDepth + 1 );
			put_inode( *ppsParent );
			*ppsParent = psNewParent;
		}
		kfree( pzLinkBuffer );
		return ( nError );
	}
	return ( cfs_create( *ppsParent, pzName, nNameLen, nFlags, nPerms, psFile ) );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int extended_open( bool bKernel, Inode_s *psRoot, const char *pzPath, Inode_s **ppsParent, int nFlags, int nPerms )
{
	Inode_s *psParent;
	File_s *psFile = NULL;
	int nLen;
	int nFile;
	int nError;
	const char *pzName;

	nError = lookup_parent_inode( psRoot, pzPath, &pzName, &nLen, &psParent );

	if ( nError < 0 )
	{
		goto error1;
	}

	psFile = alloc_fd();

	if ( psFile == NULL )
	{
		nError = -ENOMEM;
		printk( "Error: extended_open() out of memory\n" );
		goto error2;
	}

	if ( nFlags & O_CREAT )
	{
		nError = open_or_create_file( bKernel, &psParent, pzName, nLen, nFlags, nPerms, psFile, 0 );
	}
	else
	{
		nError = open_file( bKernel, &psParent, pzName, nLen, nFlags, psFile );
	}
	if ( nError < 0 )
	{
		goto error3;
	}
	psFile->f_nMode = nFlags & ~( O_OPEN_CONTROL_FLAGS );

	nFile = new_fd( bKernel, -1, 0, psFile, false );

	if ( nFile < 0 )
	{
		printk( "Error: extended_open() no free file descriptors\n" );
		nError = nFile;
		atomic_set( &psFile->f_nRefCount, 1 );
		put_fd( psFile );
		goto error2;
	}
	if ( ppsParent != NULL )
	{
		*ppsParent = psParent;
	}
	else
	{
		put_inode( psParent );
	}
	return ( nFile );
      error3:
	free_fd( psFile );
      error2:
	put_inode( psParent );
      error1:
	return ( nError );
}

/* The permissions are the optional argument after nFlags of the open()
 * family. Callers pass them only when they create a file.
 */
static int get_open_perms( int nFlags, va_list sArgs )
{
	return ( ( nFlags & O_CREAT ) ? va_arg( sArgs, int ) : 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_open( const char *a_pzPath, int nFlags, ... )
{
	char *pzPath;
	int nError;
	va_list sArgs;
	int nPerms;

	va_start( sArgs, nFlags );
	nPerms = get_open_perms( nFlags, sArgs );
	va_end( sArgs );

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_open() failed to dup path\n" );
		return ( nError );
	}
	nError = extended_open( false, NULL, pzPath, NULL, nFlags, nPerms );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int open( const char *pzPath, int nFlags, ... )
{
	va_list sArgs;
	int nPerms;

	va_start( sArgs, nFlags );
	nPerms = get_open_perms( nFlags, sArgs );
	va_end( sArgs );

	return ( extended_open( true, NULL, pzPath, NULL, nFlags, nPerms ) );
}

/** Open a file relative to a given directory.
 * \ingroup DriverAPI
 * \par Description:
 *	based_open() have the same semantics as open() except that you
 *	can specify the "current working directory" as a parameter.
 *
 *	The first parameter should be a file descriptor for a open
 *	directory and the path can be eighter absolute (starting with a "/")
 *	in which case the semantics is exactly the same as for open()
 *	or it can be relative to \p nRootFD.
 *
 *	The "real" current working directory is not affected.
 *
 *	This provide a thread-safe way to do do the following:
 *
 *	\code
 *		int nOldDir = open( ".", O_RDONLY );
 *		fchdir( nRootFD );
 *		nFile = open( pzPath, ... );
 *		fchdir( nOldDir );
 *		close( nOldDir );
 *	\endcode
 *
 *	The problem with the above example in a multithreaded environment
 *	is that other threads will be affected by the change of
 *	current working directory and might get into trouble while
 *	we temporarily change it. Using based_open() is also more
 *	efficient since only one kernel-call is done (based_open() is
 *	just as efficient as open()).
 *
 * \param nRootFD
 *	The directory to use as starting point when searching for
 *	\p pzPath
 * \param pzPath
 *	Path to the file to open. This can eighter be absolute or relative
 *	to \p nRootFD.
 * \param nFlags
 *	Flags controlling how to open the file. Look at open() for a
 *	full description of the flags.
 * \param nMode
 *	The access rights to set on the newly created file if O_CREAT
 *	is specified in \p nFlags
 *
 * \return
 *	based_open() return the new file descriptor on success or
 * \if document_driver_api
 *	a negatice error code if an error occurs.
 * \endif
 * \if document_syscalls
 *	-1 if an error occurs, placing the error code in the global
 *	variable errno.
 * \endif
 * \par Error codes:
 *	- \b EMFILE \p nRootFD is not a valid file descriptor
 *	- \b ENOTDIR \p nRootFD is not a directory
 *	- In addition all error-codes returned by open() can be returned.
 *
 * \sa open(), close()
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int based_open( int nRootFD, const char *pzPath, int nFlags, ... )
{
	File_s *psFile;
	int nError;
	va_list sArgs;
	int nPerms;

	va_start( sArgs, nFlags );
	nPerms = get_open_perms( nFlags, sArgs );
	va_end( sArgs );

	psFile = get_fd( true, nRootFD );

	if ( psFile == NULL )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = extended_open( false, psFile->f_psInode, pzPath, NULL, nFlags, nPerms );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_based_open( int nRootFD, const char *a_pzPath, int nFlags, ... )
{
	File_s *psFile;
	char *pzPath;
	int nError;
	va_list sArgs;
	int nPerms;

	va_start( sArgs, nFlags );
	nPerms = get_open_perms( nFlags, sArgs );
	va_end( sArgs );

	psFile = get_fd( false, nRootFD );

	if ( psFile == NULL )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError >= 0 )
	{
		nError = extended_open( false, psFile->f_psInode, pzPath, NULL, nFlags, nPerms );
		kfree( pzPath );
	}
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_open_image_file( bool bKernel, int nImageID )
{
	Process_s *psProc = CURRENT_PROC;
	int nFile;

	if ( nImageID == IMGFILE_BIN_DIR )
	{
		if ( psProc->pr_psIoContext->ic_psBinDir != NULL )
		{
			LOCK_INODE_RO( psProc->pr_psIoContext->ic_psBinDir );
			nFile = open_inode( bKernel, psProc->pr_psIoContext->ic_psBinDir, FDT_DIR, O_RDONLY );
			UNLOCK_INODE_RO( psProc->pr_psIoContext->ic_psBinDir );
		}
		else
		{
			nFile = -ENOENT;
		}
	}
	else
	{
		Inode_s *psInode = get_image_inode( nImageID );

		if ( psInode != NULL )
		{
			LOCK_INODE_RO( psInode );
			nFile = open_inode( bKernel, psInode, FDT_FILE, O_RDONLY );
			UNLOCK_INODE_RO( psInode );
			put_inode( psInode );
		}
		else
		{
			nFile = -ENOENT;
		}
	}
	return ( nFile );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int open_image_file( int nImageID )
{
	return ( do_open_image_file( true, nImageID ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_open_image_file( int nImageID )
{
	return ( do_open_image_file( false, nImageID ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int copy_fd( bool bKernel, File_s *psFile )
{
	int nFile;

	LOCK_INODE_RO( psFile->f_psInode );
	nFile = open_inode( bKernel, psFile->f_psInode, psFile->f_nType, psFile->f_nMode );
	UNLOCK_INODE_RO( psFile->f_psInode );

	if ( nFile >= 0 )
	{
		off_t nOrigPos = psFile->f_nPos;

		psFile = get_fd( bKernel, nFile );
		if ( psFile != NULL )
		{
			psFile->f_nPos = nOrigPos;
			put_fd( psFile );
		}
	}
	return ( nFile );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int create_pipe( bool bKernel, int *pnFiles )
{
	Inode_s *psInode;
	int nRdFile;
	int nWrFile;
	int nError;

	psInode = create_fifo_inode( NULL );
	if ( psInode == NULL )
	{
		return ( -ENOMEM );
	}
	LOCK_INODE_RO( psInode );
	nRdFile = open_inode( bKernel, psInode, FDT_FIFO, O_RDONLY );
	if ( nRdFile < 0 )
	{
		nError = nRdFile;
		goto error1;
	}
	nWrFile = open_inode( bKernel, psInode, FDT_FIFO, O_WRONLY );
	if ( nWrFile < 0 )
	{
		nError = nWrFile;
		goto error2;
	}
	UNLOCK_INODE_RO( psInode );

	put_inode( psInode );

	pnFiles[0] = nRdFile;
	pnFiles[1] = nWrFile;
	return ( 0 );
      error2:
	remove_fd( bKernel, nRdFile );
      error1:
	UNLOCK_INODE_RO( psInode );
	put_inode( psInode );
	return ( nError );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int sys_pipe( int *pnFiles )
{
	int anFiles[2];
	int nError;

	nError = create_pipe( false, anFiles );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( memcpy_to_user( pnFiles, anFiles, sizeof( int ) * 2 ) < 0 )
	{
		sys_close( anFiles[0] );
		sys_close( anFiles[1] );
		return ( -EFAULT );
	}
	return ( 0 );
}

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int pipe( int *pnFiles )
{
	return ( create_pipe( true, pnFiles ) );
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_close( int nFile )
{
	return ( remove_fd( false, nFile ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int close( int nFile )
{
	return ( remove_fd( true, nFile ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

IoContext_s *fs_alloc_ioctx( int nCount )
{
	IoContext_s *psCtx;
	const int nByteSize = sizeof( IoContext_s ) + 2 * BITSIZE( nCount ) / 8 + sizeof( File_s * ) * nCount;

	psCtx = kmalloc( nByteSize, MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );

	if ( psCtx == NULL )
	{
		printk( "Error: fs_alloc_ioctx() out of memory\n" );
		return ( NULL );
	}

	psCtx->ic_hLock = create_semaphore( "io_ctx", 1, SEM_RECURSIVE );

	if ( psCtx->ic_hLock < 0 )
	{
		printk( "Error: fs_alloc_ioctx() failed to create semaphore\n" );
		kfree( psCtx );
		return ( NULL );
	}

	psCtx->ic_psCurDir = NULL;
	psCtx->ic_psBinDir = NULL;
	psCtx->ic_psCtrlTTY = NULL;
	psCtx->ic_nCount = nCount;
	psCtx->ic_panAlloc = ( uint32 * )( ( ( char * )psCtx ) + sizeof( IoContext_s ) );
	psCtx->ic_panCloseOnExec = ( uint32 * )( ( ( char * )psCtx ) + sizeof( IoContext_s ) + BITSIZE( nCount ) / 8 );
	psCtx->ic_apsFiles = ( File_s ** )( ( ( char * )psCtx ) + sizeof( IoContext_s ) + BITSIZE( nCount ) * 2 / 8 );
	return ( psCtx );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

IoContext_s *fs_clone_io_context( IoContext_s * psSrc )
{
	IoContext_s *psCtx;
	int i;

	psCtx = fs_alloc_ioctx( psSrc->ic_nCount );

	if ( NULL == psCtx )
	{
		printk( "Error: fs_clone_io_context() out of memory\n" );
		return ( NULL );
	}
	memcpy( psCtx->ic_panAlloc, psSrc->ic_panAlloc, BITSIZE( psSrc->ic_nCount ) / 8 );
	memcpy( psCtx->ic_panCloseOnExec, psSrc->ic_panCloseOnExec, BITSIZE( psSrc->ic_nCount ) / 8 );
	memcpy( psCtx->ic_apsFiles, psSrc->ic_apsFiles, sizeof( File_s * ) * psSrc->ic_nCount );

	for ( i = 0; i < psCtx->ic_nCount; ++i )
	{
		if ( NULL != psCtx->ic_apsFiles[i] )
		{
			atomic_inc( &psCtx->ic_apsFiles[i]->f_nRefCount );
		}
	}
	psCtx->ic_psCurDir = psSrc->ic_psCurDir;
	if ( psCtx->ic_psCurDir != NULL )
	{
		atomic_inc( &psCtx->ic_psCurDir->i_nCount );
	}
	psCtx->ic_psBinDir = psSrc->ic_psBinDir;
	psCtx->ic_nBinNode = psSrc->ic_nBinNode;
	if ( psCtx->ic_psBinDir != NULL )
	{
		atomic_inc( &psCtx->ic_psBinDir->i_nCount );
	}
	clone_ctty( psCtx, psSrc );
	psCtx->ic_psRootDir = psSrc->ic_psRootDir;
	if ( psCtx->ic_psRootDir != NULL )
	{
		atomic_inc( &psCtx->ic_psRootDir->i_nCount );
	}
	return ( psCtx );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

void fs_free_ioctx( IoContext_s * psCtx )
{
	int i;

	nwatch_exit( psCtx );

	for ( i = 0; i < psCtx->ic_nCount; ++i )
	{
		if ( psCtx->ic_apsFiles[i] != NULL )
		{
			put_fd( psCtx->ic_apsFiles[i] );
		}
	}
	if ( psCtx->ic_psCurDir != NULL )
	{
		put_inode( psCtx->ic_psCurDir );
	}
	if ( psCtx->ic_psBinDir != NULL )
	{
		put_inode( psCtx->ic_psBinDir );
	}
	if ( psCtx->ic_psRootDir != NULL )
	{
		put_inode( psCtx->ic_psRootDir );
	}
	if ( psCtx->ic_psCtrlTTY != NULL )
	{
		put_inode( psCtx->ic_psCtrlTTY );
	}
	delete_semaphore( psCtx->ic_hLock );
	kfree( psCtx );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_symlink( Inode_s *psRoot, const char *pzSrc, const char *pzDst )
{
	Inode_s *psParent = NULL;
	int nLen;
	int nError;
	const char *pzDstName;

	nError = lookup_parent_inode( psRoot, pzDst, &pzDstName, &nLen, &psParent );

	if ( nError < 0 )
	{
		goto error;
	}
	nError = -EINVAL;

	if ( 0 != nLen )
	{
		nError = cfs_symlink( psParent, pzDstName, nLen, pzSrc );
	}
	put_inode( psParent );
      error:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int symlink( const char *pzSrc, const char *pzDst )
{
	return ( do_symlink( NULL, pzSrc, pzDst ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int based_symlink( int nDir, const char *pzSrc, const char *pzDst )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( true, nDir );

	if ( psFile == NULL )
	{
		return ( -EMFILE );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = do_symlink( psFile->f_psInode, pzSrc, pzDst );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_symlink( const char *a_pzSrc, const char *a_pzDst )
{
	char *pzSrc = NULL;
	char *pzDst = NULL;
	int nError;

	nError = strndup_from_user( a_pzSrc, PATH_MAX, &pzSrc );
	if ( nError < 0 )
	{
		printk( "Error: sys_symlink() failed to dup source path\n" );
		goto error;
	}
	nError = strndup_from_user( a_pzDst, PATH_MAX, &pzDst );

	if ( nError < 0 )
	{
		printk( "Error: sys_symlink() failed to dup dest path\n" );
		goto error;
	}
	nError = do_symlink( NULL, pzSrc, pzDst );
      error:
	kfree( pzSrc );
	kfree( pzDst );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_based_symlink( int nDir, const char *a_pzSrc, const char *a_pzDst )
{
	char *pzSrc = NULL;
	char *pzDst = NULL;
	File_s *psFile;
	int nError;

	psFile = get_fd( false, nDir );

	if ( psFile == NULL )
	{
		return ( -EMFILE );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = strndup_from_user( a_pzSrc, PATH_MAX, &pzSrc );
	if ( nError < 0 )
	{
		printk( "Error: sys_based_symlink() failed to dup source path\n" );
		goto error;
	}
	nError = strndup_from_user( a_pzDst, PATH_MAX, &pzDst );

	if ( nError < 0 )
	{
		printk( "Error: sys_based_symlink() failed to dup dest path\n" );
		goto error;
	}
	nError = do_symlink( psFile->f_psInode, pzSrc, pzDst );
      error:
	kfree( pzSrc );
	kfree( pzDst );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int do_freadlink( bool bKernel, int nFile, char *pzBuffer, size_t nBufSize )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType == FDT_SYMLINK )
	{
		nError = cfs_readlink( psFile->f_psInode, pzBuffer, nBufSize );
	}
	else
	{
		nError = -EINVAL;
	}
	put_fd( psFile );
	return ( nError );
}

/** Read the content of an previously opened symlink.
 * \ingroup DriverAPI
 * \par Description:
 *	Read the content of a symlink previously opened with
 *	open( path, O_NOTRAVERSE ).
 *
 *	The semantics is the same as for readlink() except that it take
 *	and already opened symlink rather than a path-name.
 *
 *	Normally when passing a symlink path to open() it will
 *	automatically open the file/dir that the link points to and
 *	not the link itself. To stop open() from traversing the links
 *	you can add the O_NOTRAVERSE flag to the open-mode. open()
 *	will then return a file-handle representing the link itself
 *	rather than the file the link points at.
 *
 * \param nFile
 *	File descriptor representing the symlink to read.
 * \param pzBuffer
 *	Pointer to a buffer of at least \p nBufSize bytes that will
 *	receive the content of the symlink. The buffer will not
 *	be NUL terminated but the number of bytes added to the
 *	buffer will be returned by freadlink().
 * \param nBufSize
 *	Size of pzBuffer.
 * \return
 *	The call returns the number of bytes placed in the buffers on
 *	success, or
 * \if document_driver_api
 *	a negatice error code if an error occurs.
 * \endif
 * \if document_syscalls
 *	-1 if an error occurs, placing the error code in the global
 *	variable errno.
 * \endif
 *
 * \par Error codes:
 *	- \b EBADF \p nFile is not a valid file descriptor or is not
 *		      open for reading
 *	- \b EINVAL \p nFile is not a symlink
 *	- \b ENOSYS The filesystem hosting \p nFile does not support
 *		      symbolic links.
 *
 * \sa readlink()
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/


int freadlink( int nFile, char *pzBuffer, size_t nBufSize )
{
	return ( do_freadlink( true, nFile, pzBuffer, nBufSize ) );
}

int sys_freadlink( int nFile, char *pzBuffer, size_t nBufSize )
{
	int nError;

	if ( verify_mem_area( pzBuffer, nBufSize, true ) < 0 )
	{
		return ( -EFAULT );
	}
	nError = do_freadlink( false, nFile, pzBuffer, nBufSize );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int readlink( const char *pzPath, char *pzBuffer, size_t nBufSize )
{
	Inode_s *psInode;
	int nError;

	nError = get_named_inode( NULL, pzPath, &psInode, true, false );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = cfs_readlink( psInode, pzBuffer, nBufSize );
	put_inode( psInode );
	return ( nError );
}

int sys_readlink( const char *a_pzPath, char *pzBuffer, size_t nBufSize )
{
	char *pzPath;
	int nError;

	if ( verify_mem_area( pzBuffer, nBufSize, true ) < 0 )
	{
		return ( -EFAULT );
	}
	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_readlink() failed to dup source path\n" );
		return ( nError );
	}
	nError = readlink( pzPath, pzBuffer, nBufSize );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * 	Some operations need to remove trailing slashes for POSIX.1
 * 	conformance. For rename we also need to change the behaviour
 * 	depending on whether we had a trailing slash or not.. (we
 * 	cannot rename normal files with trailing slashes, only dirs)
 *
 * 	"dummy" is used to make sure we don't do "/" -> "".
 *
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static bool remove_trailing_slashes( char *pzName )
{
	int nError;
	char nChar[1];
	char *pzRemove = nChar + 1;

	for ( ;; )
	{
		char c = *pzName;

		pzName++;
		if ( c == 0 )
		{
			break;
		}
		if ( c != '/' )
		{
			pzRemove = NULL;
			continue;
		}
		if ( pzRemove != NULL )
		{
			continue;
		}
		pzRemove = pzName;
	}

	nError = 0;
	if ( pzRemove != NULL )
	{
		pzRemove[-1] = 0;
		nError = 1;
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int rename_at( Inode_s *psOldRoot, const char *a_pzOldName, Inode_s *psNewRoot, const char *a_pzNewName )
{
	Inode_s *psOldDir;
	Inode_s *psNewDir;

	int nOldLen;
	int nNewLen;

	char *pzOldPath;
	char *pzNewPath;

	const char *pzOldName;
	const char *pzNewName;

	bool bMustBeDir;
	int nError;

	nError = strndup_from_user( a_pzNewName, PATH_MAX, &pzNewPath );
	if ( nError < 0 )
	{
		goto error1;
	}
	nError = strndup_from_user( a_pzOldName, PATH_MAX, &pzOldPath );
	if ( nError < 0 )
	{
		goto error2;
	}

	bMustBeDir = remove_trailing_slashes( pzNewPath );
	bMustBeDir = remove_trailing_slashes( pzOldPath ) || bMustBeDir;

	nError = lookup_parent_inode( psOldRoot, pzOldPath, &pzOldName, &nOldLen, &psOldDir );

	if ( nError < 0 )
	{
		goto error3;
	}

	nError = lookup_parent_inode( psNewRoot, pzNewPath, &pzNewName, &nNewLen, &psNewDir );

	if ( nError < 0 )
	{
		goto error4;
	}
	if ( psNewDir->i_psVolume->v_nDevNum != psOldDir->i_psVolume->v_nDevNum )
	{
		nError = -EXDEV;
		goto error5;
	}

	nError = check_remove( psOldDir, pzOldName, nOldLen, psNewDir );
	if ( nError >= 0 )
	{
		nError = check_remove( psNewDir, pzNewName, nNewLen, NULL );
		if ( nError == -ENOENT )
		{
			nError = check_create( psNewDir, pzNewName, nNewLen );
		}
	}
	if ( nError < 0 )
	{
		goto error5;
	}

	LOCK_INODE_RO( psOldDir );

	if ( psOldDir->i_psOperations->rename == NULL )
	{
		nError = -EINVAL;
		goto error6;
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psOldDir->i_psOperations->rename( psOldDir->i_psVolume->v_pFSData, psOldDir->i_pFSData, pzOldName, nOldLen, psNewDir->i_pFSData, pzNewName, nNewLen, bMustBeDir );
      error6:
	UNLOCK_INODE_RO( psOldDir );
      error5:
	put_inode( psNewDir );
      error4:
	put_inode( psOldDir );
      error3:
	kfree( pzNewPath );
      error2:
	kfree( pzOldPath );
      error1:
	return ( nError );
}

int sys_rename( const char *a_pzOldName, const char *a_pzNewName )
{
	return ( rename_at( NULL, a_pzOldName, NULL, a_pzNewName ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int lock_iovec_buffers( const struct iovec *psVector, size_t nCount, bool bWrite )
{
	int i;

	if ( nCount <= 0 )
	{
		return ( 0 );
	}
	if ( verify_mem_area( psVector, sizeof( struct iovec ) * nCount, false ) < 0 )
	{
		return ( -EFAULT );
	}
	for ( i = 0; i < nCount; ++i )
	{
		if ( psVector[i].iov_len == 0 )
		{
			continue;
		}
		if ( verify_mem_area( psVector[i].iov_base, psVector[i].iov_len, bWrite ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void unlock_iovec_buffers( const struct iovec *psVector, size_t nCount )
{
	if ( nCount <= 0 )
	{
		return;
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t read_pos_p( File_s *psFile, off_t nPos, void *pBuffer, size_t nLength )
{
	Inode_s *psInode;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	if ( NULL == psFile )
	{
		printk( "PANIC: read_pos_p() called with psFile == NULL!!!\n" );
		return ( -EBADF );
	}

	if ( is_open_for( psFile, O_RDONLY ) == false )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType == FDT_DIR )
	{
		return ( -EISDIR );
	}
	if ( psFile->f_nType == FDT_INDEX_DIR || psFile->f_nType == FDT_ATTR_DIR || psFile->f_nType == FDT_SYMLINK )
	{
		return ( -EINVAL );
	}

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );

	if ( psInode->i_psOperations->read == NULL )
	{
		nError = -EINVAL;
		goto error;
	}
	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psInode->i_psOperations->read( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, nPos, pBuffer, nLength );
	if ( nError < 0 )
	{
		goto error;
	}
      error:
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t readv_pos_p( File_s *psFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	Inode_s *psInode;
	int nError;

	if ( NULL == psFile )
	{
		printk( "PANIC: readv_pos_p() called with psFile == NULL!!!\n" );
		return ( -EBADF );
	}

	if ( is_open_for( psFile, O_RDONLY ) == false )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType == FDT_DIR )
	{
		return ( -EISDIR );
	}
	if ( psFile->f_nType == FDT_INDEX_DIR || psFile->f_nType == FDT_ATTR_DIR || psFile->f_nType == FDT_SYMLINK )
	{
		return ( -EINVAL );
	}

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );

	if ( psInode->i_psOperations->readv == NULL )
	{
		if ( psInode->i_psOperations->read == NULL )
		{
			nError = -EINVAL;
			goto error;
		}
		else
		{
			int i;

			nError = 0;
			for ( i = 0; i < nCount; ++i )
			{
				ssize_t nCurSize = psInode->i_psOperations->read( psInode->i_psVolume->v_pFSData, psInode->i_pFSData,
					psFile->f_pFSCookie, nPos + nError,
					psVector[i].iov_base, psVector[i].iov_len );

				if ( nCurSize < 0 )
				{
					nError = nCurSize;
					goto error;
				}
				nError += nCurSize;
				if ( nCurSize != psVector[i].iov_len )
				{
					break;
				}
			}
		}
	}
	else
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->readv( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, nPos, psVector, nCount );
	}
      error:
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t read_p( File_s *psFile, void *pBuffer, size_t nLength )
{
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	if ( NULL == psFile )
	{
		printk( "Panic: read_pos_p() called with psFile == NULL!!!\n" );
		return ( -EBADF );
	}

	nError = read_pos_p( psFile, psFile->f_nPos, pBuffer, nLength );

	if ( nError < 0 )
	{
		goto error;
	}

	psFile->f_nPos += nError;
      error:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t read_pos( int nFile, off_t nPos, void *pBuffer, size_t nLength )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = read_pos_p( psFile, nPos, pBuffer, nLength );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_read_pos( int nFile, off_t nPos, void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( nLength != 0 )
	{
		if ( verify_mem_area( pBuffer, nLength, true ) < 0 )
		{
			printk( "Error: sys_read_pos() failed to lock buffer\n" );
			nError = -EFAULT;
			goto error;
		}
	}

	nError = read_pos_p( psFile, nPos, pBuffer, nLength );
      error:
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t read( int nFile, void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}
	psFile = get_fd( true, nFile );
	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = read_p( psFile, pBuffer, nLength );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_read( int nFile, void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( nLength != 0 )
	{
		if ( verify_mem_area( pBuffer, nLength, true ) < 0 )
		{
			printk( "Error: sys_read() failed to lock buffer\n" );
			nError = -EFAULT;
			goto error;
		}
	}

	nError = read_p( psFile, pBuffer, nLength );
      error:
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t readv( int nFile, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = readv_pos_p( psFile, psFile->f_nPos, psVector, nCount );
	put_fd( psFile );

	if ( nError > 0 )
	{
		psFile->f_nPos += nError;
	}
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t readv_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = readv_pos_p( psFile, nPos, psVector, nCount );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_readv_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	if ( lock_iovec_buffers( psVector, nCount, true ) < 0 )
	{
		nError = -EFAULT;
		goto error;
	}

	nError = readv_pos_p( psFile, nPos, psVector, nCount );

	if ( nError > 0 )
	{
		nPos += nError;
	}
	unlock_iovec_buffers( psVector, nCount );
      error:
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_readv( int nFile, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	if ( lock_iovec_buffers( psVector, nCount, true ) < 0 )
	{
		nError = -EFAULT;
		goto error;
	}

	nError = readv_pos_p( psFile, psFile->f_nPos, psVector, nCount );

	if ( nError > 0 )
	{
		psFile->f_nPos += nError;
	}
	unlock_iovec_buffers( psVector, nCount );
      error:
	put_fd( psFile );
	return ( nError );

}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t write_pos_p( File_s *psFile, off_t nPos, const void *pBuffer, size_t nLength )
{
	Inode_s *psInode;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	if ( NULL == psFile )
	{
		printk( "PANIC: write_pos_p() called with psFile == NULL\n" );
		return ( -EBADF );
	}

	if ( is_open_for( psFile, O_WRONLY ) == false )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType == FDT_DIR )
	{
		return ( -EISDIR );
	}
	if ( psFile->f_nType == FDT_INDEX_DIR || psFile->f_nType == FDT_ATTR_DIR || psFile->f_nType == FDT_SYMLINK )
	{
		return ( -EINVAL );
	}

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );
	if ( psInode->i_psOperations->write == NULL )
	{
		nError = -EINVAL;
		goto error;
	}
	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psInode->i_psOperations->write( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, nPos, pBuffer, nLength );
      error:
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t write_pos( int nFile, off_t nPos, const void *pBuffer, size_t nLength )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = write_pos_p( psFile, nPos, pBuffer, nLength );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t write_p( File_s *psFile, const void *pBuffer, size_t nLength )
{
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	if ( NULL == psFile )
	{
		printk( "PANIC: write_p() called with psFile == NULL\n" );
		return ( -EBADF );
	}

	nError = write_pos_p( psFile, psFile->f_nPos, pBuffer, nLength );

	if ( nError < 0 )
	{
		goto error;
	}

	if ( ( psFile->f_nMode & O_APPEND ) == 0 )
	{
		psFile->f_nPos += nError;
	}
      error:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_write( int nFile, const void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( nLength != 0 )
	{
		if ( verify_mem_area( pBuffer, nLength, false ) < 0 )
		{
			printk( "Error: sys_write() failed to lock buffer\n" );
			nError = -EFAULT;
			goto error;
		}
	}

	nError = write_p( psFile, pBuffer, nLength );

      error:
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_write_pos( int nFile, off_t nPos, const void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( nLength != 0 )
	{
		if ( verify_mem_area( pBuffer, nLength, false ) < 0 )
		{
			printk( "Error: sys_write_pos() failed to lock buffer\n" );
			nError = -EFAULT;
			goto error;
		}
	}

	nError = write_pos_p( psFile, nPos, pBuffer, nLength );

      error:
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t write( int nFile, const void *pBuffer, size_t nLength )
{
	File_s *psFile;
	int nError;

	if ( nLength < 0 )
	{
		return ( -EINVAL );
	}

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = write_p( psFile, pBuffer, nLength );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t writev_pos_p( File_s *psFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	Inode_s *psInode;
	int nError;

	if ( NULL == psFile )
	{
		printk( "PANIC: writev_pos_p() called with psFile == NULL\n" );
		return ( -EBADF );
	}

	if ( is_open_for( psFile, O_WRONLY ) == false )
	{
		return ( -EBADF );
	}
	if ( psFile->f_nType == FDT_DIR )
	{
		return ( -EISDIR );
	}
	if ( psFile->f_nType == FDT_INDEX_DIR || psFile->f_nType == FDT_ATTR_DIR || psFile->f_nType == FDT_SYMLINK )
	{
		return ( -EINVAL );
	}

	psInode = psFile->f_psInode;

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );

	LOCK_INODE_RO( psInode );
	if ( psInode->i_psOperations->writev == NULL )
	{
		if ( psInode->i_psOperations->write == NULL )
		{
			nError = -EINVAL;
			goto error;
		}
		else
		{
			int i;

			nError = 0;
			for ( i = 0; i < nCount; ++i )
			{
				ssize_t nCurSize = psInode->i_psOperations->write( psInode->i_psVolume->v_pFSData, psInode->i_pFSData,
					psFile->f_pFSCookie, nPos + nError,
					psVector[i].iov_base, psVector[i].iov_len );

				if ( nCurSize < 0 )
				{
					nError = nCurSize;
					goto error;
				}
				nError += nCurSize;
				if ( nCurSize != psVector[i].iov_len )
				{
					break;
				}
			}
		}
	}
	else
	{
		nError = psInode->i_psOperations->writev( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, nPos, psVector, nCount );
	}
      error:
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t writev_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = writev_pos_p( psFile, nPos, psVector, nCount );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t writev( int nFile, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( true, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = writev_pos_p( psFile, psFile->f_nPos, psVector, nCount );
	put_fd( psFile );

	if ( nError > 0 )
	{
		psFile->f_nPos += nError;
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_writev( int nFile, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	if ( lock_iovec_buffers( psVector, nCount, false ) < 0 )
	{
		nError = -EFAULT;
		goto error;
	}
	nError = writev_pos_p( psFile, psFile->f_nPos, psVector, nCount );
	if ( nError > 0 )
	{
		psFile->f_nPos += nError;
	}
	unlock_iovec_buffers( psVector, nCount );
      error:
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

ssize_t sys_writev_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount )
{
	File_s *psFile;
	ssize_t nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( lock_iovec_buffers( psVector, nCount, false ) < 0 )
	{
		nError = -EFAULT;
		goto error;
	}
	nError = writev_pos_p( psFile, nPos, psVector, nCount );

	unlock_iovec_buffers( psVector, nCount );
      error:
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int do_getdents( bool bKernel, int nFile, struct kernel_dirent *psDirEnt, int nBufSize )
{
	File_s *psFile;
	Inode_s *psInode;
	int nError;
	struct kernel_dirent sEntry;

	if ( NULL == psDirEnt )
	{
		return ( -EINVAL );
	}

	memset( &sEntry, 0, sizeof( sEntry ) );

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -ENOENT );
	}


	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );

	if ( psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
		goto error;
	}

	if ( NULL == psInode->i_psOperations->readdir )
	{
		printk( "Error: sys_readdir() Filesystem %p does not support readdir\n", psInode->i_psOperations );
		nError = -EACCES;
		goto error;
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psInode->i_psOperations->readdir( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, psFile->f_nPos, &sEntry, sizeof( struct kernel_dirent ) );
	if ( psInode->i_nInode == psInode->i_psVolume->v_nRootInode )
	{
		if ( sEntry.d_namlen == 2 && sEntry.d_name[0] == '.' && sEntry.d_name[1] == '.' )
		{
			sEntry.d_ino = psInode->i_psVolume->v_psMountPoint->i_nInode;
		}
	}

	if ( nError > 0 )
	{
		psFile->f_nPos += nError;
	}
      error:
	UNLOCK_INODE_RO( psInode );
	put_fd( psFile );


	if ( nBufSize < sizeof( sEntry ) )
	{
		memcpy( psDirEnt, &sEntry, 1 + 255 + 8 );
	}
	else
	{
		if ( nBufSize != sizeof( sEntry ) )
		{
			printk( "do_getdents() invalid size %d (sizeof(kernel_dirent)=%d\n", nBufSize, sizeof( sEntry ) );
		}
		memcpy( psDirEnt, &sEntry, nBufSize );
	}

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_getdents( int nFile, struct kernel_dirent *psDirEnt, int nBufSize )
{
	int nError;

	nError = verify_mem_area( psDirEnt, nBufSize, true );
	if ( nError < 0 )
	{
		printk( "sys_getdents() failed to lock destination buffer (%d)\n", nBufSize );
		return ( -EFAULT );
	}
	nError = do_getdents( false, nFile, psDirEnt, nBufSize );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int getdents( int nFile, struct kernel_dirent *psDirEnt, int nBufSize )
{
	return ( do_getdents( true, nFile, psDirEnt, nBufSize ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int do_rewinddir( bool bKernel, int nFile )
{
	File_s *psFile;
	Inode_s *psInode;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	if ( psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
		goto error;
	}

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );


	if ( NULL == psInode->i_psOperations->rewinddir )
	{
		UNLOCK_INODE_RO( psInode );
		put_fd( psFile );
		return ( -ENOSYS );
	}
	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psInode->i_psOperations->rewinddir( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie );
	psFile->f_nPos = 0;
	UNLOCK_INODE_RO( psInode );
      error:
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_rewinddir( int nFile )
{
	return ( do_rewinddir( false, nFile ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_utime( const char *a_pzPath, const struct utimbuf *psBuf )
{
	Inode_s *psInode;
	struct stat sStat;
	int nError;
	char *pzPath;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_utime() failed to dup source path\n" );
		return ( nError );
	}

	nError = get_named_inode( NULL, pzPath, &psInode, true, true );
	kfree( pzPath );

	if ( nError < 0 )
	{
		goto error1;
	}
	if ( NULL != psBuf )
	{
		sStat.st_mtime = psBuf->modtime;
		sStat.st_atime = psBuf->actime;
	}
	else
	{
		sStat.st_mtime = sStat.st_atime = sys_GetTime( NULL );
	}

	nError = check_set_times( psInode, psBuf == NULL );
	if ( nError >= 0 )
	{
		nError = cfs_wstat( psInode, &sStat, WSTAT_ATIME | WSTAT_MTIME );
	}

	put_inode( psInode );
      error1:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_chmod( const char *a_pzPath, const mode_t nMode )
{
	return ( sys_fchmodat( -1, a_pzPath, nMode ) );
}

/* chmod(): for the owner of the file and the super user */
static int chmod_inode( Inode_s *psInode, mode_t nMode )
{
	struct stat sStat;
	int nError = cfs_rstat( psInode, &sStat, true );

	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( is_root( true ) == false )
	{
		if ( CURRENT_PROC->pr_nFSUID != sStat.st_uid )
		{
			return ( -EPERM );
		}
		/* nobody makes a program that runs with a group they are not in */
		if ( is_in_group( sStat.st_gid ) == false )
		{
			nMode &= ~S_ISGID;
		}
	}
	sStat.st_mode = nMode & S_IALLUGO;
	return ( cfs_wstat( psInode, &sStat, WSTAT_MODE ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_fchmod( bool bKernel, int nFile, mode_t nMode )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = chmod_inode( psFile->f_psInode, nMode );
	put_fd( psFile );
	return ( nError );
}


/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int fchmod( int nFile, mode_t nMode )
{
	return ( do_fchmod( true, nFile, nMode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_fchmod( int nFile, mode_t nMode )
{
	return ( do_fchmod( false, nFile, nMode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int chown_inode( Inode_s *psInode, uid_t nUID, gid_t nGID )
{
	struct stat sStat;
	int nWhat = 0;
	int nError;

	if ( nUID == -1 && nGID == -1 )
	{
		return ( 0 );
	}
	nError = cfs_rstat( psInode, &sStat, true );
	if ( nError < 0 )
	{
		return ( nError );
	}
	/* only the super user gives a file away; its owner may give it to
	 * another of their own groups */
	if ( is_root( true ) == false &&
	     ( CURRENT_PROC->pr_nFSUID != sStat.st_uid || ( nUID != -1 && nUID != sStat.st_uid ) ||
	       ( nGID != -1 && nGID != sStat.st_gid && is_in_group( nGID ) == false ) ) )
	{
		return ( -EPERM );
	}
	/* a program does not run as its new owner because the old one wanted
	 * it to run as them */
	if ( S_ISREG( sStat.st_mode ) && ( sStat.st_mode & ( S_ISUID | S_ISGID ) ) )
	{
		sStat.st_mode &= ~( S_ISUID | S_ISGID );
		nWhat |= WSTAT_MODE;
	}
	if ( nUID != -1 )
	{
		sStat.st_uid = nUID;
		nWhat |= WSTAT_UID;
	}
	if ( nGID != -1 )
	{
		sStat.st_gid = nGID;
		nWhat |= WSTAT_GID;
	}
	nError = cfs_wstat( psInode, &sStat, nWhat );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int chown( const char *pzPath, uid_t nUID, gid_t nGID )
{
	Inode_s *psInode;
	int nError;

	nError = get_named_inode( NULL, pzPath, &psInode, true, true );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = chown_inode( psInode, nUID, nGID );
	put_inode( psInode );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_chown( const char *a_pzPath, uid_t nUID, gid_t nGID )
{
	char *pzPath;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_chown() failed to dup source path\n" );
		return ( nError );
	}
	nError = chown( pzPath, nUID, nGID );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_fchown( bool bKernel, int nFile, uid_t nUID, gid_t nGID )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = chown_inode( psFile->f_psInode, nUID, nGID );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int fchown( int nFile, uid_t nUID, gid_t nGID )
{
	return ( do_fchown( true, nFile, nUID, nGID ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_fchown( int nFile, uid_t nUID, gid_t nGID )
{
	return ( do_fchown( false, nFile, nUID, nGID ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int stat( const char *pzPath, struct stat *psStat )
{
	Inode_s *psInode;
	int nError;

	nError = get_named_inode( NULL, pzPath, &psInode, true, true );

	if ( nError < 0 )
	{
		goto error1;
	}

	nError = cfs_rstat( psInode, psStat, false );

	if ( g_bFixMode )
	{
		psStat->st_mode |= 0777;
	}

	if ( 0 != nError )
	{
		printk( "Error: sys_stat() rstat() failed (%p)\n", psInode );
	}

	put_inode( psInode );
      error1:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_stat( const char *a_pzPath, struct stat *psStat )
{
	struct stat sStat;
	int nError;
	char *pzPath;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_stat() failed to dup source path\n" );
		return ( nError );
	}

	nError = stat( pzPath, &sStat );
	kfree( pzPath );

	if ( nError >= 0 )
	{
		if ( memcpy_to_user( psStat, &sStat, sizeof( sStat ) ) < 0 )
		{
			printk( "sys_stat() invalid buffer pointer\n" );
			return ( -EFAULT );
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

int sys_lstat( const char *a_pzPath, struct stat *psStat )
{
	struct stat sStat;
	Inode_s *psInode;
	int nError;
	char *pzPath;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_lstat() failed to dup source path\n" );
		return ( nError );
	}

	nError = get_named_inode( NULL, pzPath, &psInode, true, false );
	kfree( pzPath );

	if ( nError < 0 )
	{
		return ( nError );
	}

	nError = cfs_rstat( psInode, &sStat, false );

	if ( 0 == nError )
	{
		nError = memcpy_to_user( psStat, &sStat, sizeof( sStat ) );
	}
	else
	{
		printk( "Error: sys_lstat() rstat() failed\n" );
	}

	if ( g_bFixMode )
	{
		psStat->st_mode |= 0777;
	}

	put_inode( psInode );

	return ( nError );
}

int lstat( const char *pzPath, struct stat *psStat )
{
	Inode_s *psInode;
	int nError;

	nError = get_named_inode( NULL, pzPath, &psInode, true, false );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = cfs_rstat( psInode, psStat, false );
	put_inode( psInode );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/**
 * File information for a user program, into kernel memory: for pzPath, which
 * is relative to the directory open as nDir, or to the current directory if
 * nDir is negative; or for the file open as nDir if pzPath is NULL.
 */
int stat_at( int nDir, const char *pzPath, bool bFollowSymlink, struct stat *psStat )
{
	File_s *psFile = NULL;
	Inode_s *psInode;
	int nError;

	if ( nDir >= 0 )
	{
		psFile = get_fd( false, nDir );
		if ( psFile == NULL )
		{
			return ( -EBADF );
		}
	}
	if ( pzPath == NULL )
	{
		nError = ( psFile != NULL ) ? cfs_rstat( psFile->f_psInode, psStat, false ) : -EBADF;
	}
	else if ( psFile != NULL && pzPath[0] != '/' && psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
	}
	else
	{
		nError = get_named_inode( ( psFile != NULL ) ? psFile->f_psInode : NULL, pzPath, &psInode, true, bFollowSymlink );
		if ( nError >= 0 )
		{
			nError = cfs_rstat( psInode, psStat, false );
			put_inode( psInode );
		}
	}
	if ( psFile != NULL )
	{
		put_fd( psFile );
	}
	if ( nError >= 0 && g_bFixMode )
	{
		psStat->st_mode |= 0777;
	}
	return ( nError );
}

int do_fstat( bool bKernel, int nFile, struct stat *psStat )
{
	struct stat sStat;
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		printk( "Error: sys_fstat() invalid file descriptor %d\n", nFile );
		return ( -EBADF );
	}

	nError = cfs_rstat( psFile->f_psInode, &sStat, false );

	if ( 0 == nError )
	{
		if ( bKernel )
		{
			*psStat = sStat;
		}
		else
		{
			nError = memcpy_to_user( psStat, &sStat, sizeof( sStat ) );
		}
	}
	else
	{
		printk( "Error: sys_fstat() rstat() failed\n" );
	}

	if ( g_bFixMode )
	{
		psStat->st_mode |= 0777;
	}

	put_fd( psFile );

	return ( nError );
}

int sys_fstat( int nFile, struct stat *psStat )
{
	return ( do_fstat( false, nFile, psStat ) );
}

int fstat( int nFile, struct stat *psStat )
{
	return ( do_fstat( true, nFile, psStat ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_isatty( int nFile )
{
	File_s *psFile;
	Inode_s *psInode;
	int nError;

	printk( "Wheee!!!! someone called sys_isatty!!!\n" );
	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( 0 );
	}

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );
	if ( psInode->i_psOperations->isatty )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->isatty( psInode->i_psVolume->v_pFSData, psInode->i_pFSData );
	}
	else
	{
		nError = 0;
	}
	UNLOCK_INODE_RO( psInode );
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

off_t do_lseek( bool bKernel, int nFile, off_t nOffset, int nMode )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	if( psFile->f_nType == FDT_FIFO )
	{
		put_fd( psFile );
		return -ESPIPE;
	}

	switch ( nMode )
	{
	case SEEK_SET:
		if ( nOffset < 0 )
		{
			nError = -EINVAL;
		}
		else
		{
			psFile->f_nPos = nOffset;
			nError = 0;
		}
		break;
	case SEEK_CUR:
		if ( psFile->f_nPos + nOffset < 0 )
		{
			nError = -EINVAL;
		}
		else
		{
			psFile->f_nPos += nOffset;
			nError = 0;
		}
		break;
	case SEEK_END:
		{
			struct stat sStat;

			nError = cfs_rstat( psFile->f_psInode, &sStat, true );
			if ( 0 == nError )
			{
				if ( sStat.st_size + nOffset < 0 )
				{
					nError = -EINVAL;
				}
				else
				{
					psFile->f_nPos = sStat.st_size + nOffset;
				}
			}
			break;
		}
	default:
		nError = -EINVAL;
		break;
	}
	put_fd( psFile );

	return ( ( nError < 0 ) ? nError : psFile->f_nPos );
}

off_t lseek( int nFile, off_t nOffset, int nMode )
{
	return ( do_lseek( true, nFile, nOffset, nMode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_lseek( int nFile, uint32 nOffLow, uint32 nOffHigh, int nMode, off_t *pnNewPos )
{
	off_t nOffset = ((off_t)nOffHigh << 32 ) | nOffLow;
	off_t nNewPos = do_lseek( false, nFile, nOffset, nMode );

	if ( nNewPos < 0 )
	{
		return ( nNewPos );
	}
	else
	{
		if ( memcpy_to_user( pnNewPos, &nNewPos, sizeof( nNewPos ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( 0 );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_old_seek( int nFile, int nOffset, int nMode )
{
	return ( do_lseek( false, nFile, nOffset, nMode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int mknod( const char *pzPath, int nMode, dev_t nDev )
{
	Inode_s *psParent = NULL;
	int nLen;
	int nError;
	const char *pzName;

	nError = lookup_parent_inode( NULL, pzPath, &pzName, &nLen, &psParent );

	if ( 0 != nError )
	{
		return ( nError );
	}

	if ( 0 == nLen )
	{
		nError = -EINVAL;
		goto error1;
	}

	nError = check_create( psParent, pzName, nLen );
	if ( nError < 0 )
	{
		goto error1;
	}
	LOCK_INODE_RO( psParent );
	if ( psParent->i_psOperations->mknod == NULL )
	{
		nError = -EACCES;
		goto error2;
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psParent->i_psOperations->mknod( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nLen, nMode & ~CURRENT_THREAD->tr_nUMask, nDev );

      error2:
	UNLOCK_INODE_RO( psParent );
      error1:
	put_inode( psParent );
	return ( nError );
}

int sys_mknod( const char *a_pzPath, int nMode, dev_t nDev )
{
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_mknod() failed to dup source path\n" );
		return ( nError );
	}
	nError = mknod( pzPath, nMode, nDev );
	kfree( pzPath );
	return ( nError );
}

static int do_mkdir( Inode_s *psRoot, const char *pzPath, mode_t nMode )
{
	Inode_s *psParent = NULL;
	int nLen;
	int nError;
	const char *pzName;

	nError = lookup_parent_inode( psRoot, pzPath, &pzName, &nLen, &psParent );

	if ( nError != 0 )
	{
		return ( nError );
	}

	if ( nLen == 0 )
	{
		nError = -EINVAL;
		goto error1;
	}

	nError = check_create( psParent, pzName, nLen );
	if ( nError < 0 )
	{
		goto error1;
	}
	LOCK_INODE_RO( psParent );
	if ( psParent->i_psOperations->mkdir == NULL )
	{
		nError = -EACCES;
		goto error2;
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psParent->i_psOperations->mkdir( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nLen, nMode & ~CURRENT_THREAD->tr_nUMask );

      error2:
	UNLOCK_INODE_RO( psParent );
      error1:
	put_inode( psParent );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int mkdir( const char *pzPath, mode_t nMode )
{
	return ( do_mkdir( NULL, pzPath, nMode ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int based_mkdir( int nDir, const char *pzPath, mode_t nMode )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( true, nDir );

	if ( psFile == NULL )
	{
		return ( -EMFILE );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = do_mkdir( psFile->f_psInode, pzPath, nMode );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_mkdir( const char *a_pzPath, mode_t nMode )
{
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_mkdir() failed to dup source path\n" );
		return ( nError );
	}
	nError = do_mkdir( NULL, pzPath, nMode );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_based_mkdir( int nDir, const char *a_pzPath, mode_t nMode )
{
	File_s *psFile;
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_based_mkdir() failed to dup source path\n" );
		return ( nError );
	}

	psFile = get_fd( false, nDir );

	if ( psFile == NULL )
	{
		nError = -EMFILE;
		goto error1;
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
		goto error2;
	}
	nError = do_mkdir( psFile->f_psInode, pzPath, nMode );
      error2:
	put_fd( psFile );
      error1:
	kfree( pzPath );
	return ( nError );
}



/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_rmdir( Inode_s *psRoot, const char *pzPath )
{
	Inode_s *psParent = NULL;
	int nLen;
	int nError;
	const char *pzName;

	nError = lookup_parent_inode( psRoot, pzPath, &pzName, &nLen, &psParent );

	if ( nError != 0 )
	{
		return ( nError );
	}

	if ( nLen == 0 )
	{
		nError = -EINVAL;
		goto error1;
	}

	nError = check_remove( psParent, pzName, nLen, NULL );
	if ( nError < 0 )
	{
		goto error1;
	}
	LOCK_INODE_RO( psParent );

	if ( psParent->i_psOperations->rmdir == NULL )
	{
		nError = -EACCES;
		goto error2;
	}
	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psParent->i_psOperations->rmdir( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nLen );

      error2:
	UNLOCK_INODE_RO( psParent );
      error1:
	put_inode( psParent );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int rmdir( const char *pzPath )
{
	return ( do_rmdir( NULL, pzPath ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int based_rmdir( int nDir, const char *pzPath )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( true, nDir );

	if ( psFile == NULL )
	{
		return ( -EMFILE );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = do_rmdir( psFile->f_psInode, pzPath );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_rmdir( const char *a_pzPath )
{
	int nError;
	char *pzPath = NULL;
	int nLength;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_rmdir() failed to dup source path\n" );
		return ( nError );
	}

	nLength = strlen( pzPath );
	if ( pzPath[nLength - 1] == '/' )
	{
		pzPath[nLength - 1] = '\0';
	}

	nError = do_rmdir( NULL, pzPath );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_based_rmdir( int nDir, const char *a_pzPath )
{
	File_s *psFile;
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_based_rmdir() failed to dup source path\n" );
		return ( nError );
	}

	psFile = get_fd( false, nDir );

	if ( psFile == NULL )
	{
		nError = -EMFILE;
		goto error1;
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
		goto error2;
	}
	nError = do_rmdir( psFile->f_psInode, pzPath );
      error2:
	put_fd( psFile );
      error1:
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_dup( int nOldFile )
{
	File_s *psFile;
	int nNewFile;

	psFile = get_fd( false, nOldFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nNewFile = new_fd( false, -1, 0, psFile, false );

	put_fd( psFile );

	return ( nNewFile );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_dup2( int nSrc, int nDst )
{
	File_s *psFile;
	int nNewFile;

	psFile = get_fd( false, nSrc );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nNewFile = new_fd( false, nDst, 0, psFile, false );

	kassertw( nNewFile == nDst );

	put_fd( psFile );

	return ( nDst );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int change_dir( Inode_s *psInode )
{
	IoContext_s *psCtx = get_current_iocxt( false );
	Inode_s *psOldInode;
	struct stat sStat;
	int nError = cfs_rstat( psInode, &sStat, true );

	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( S_ISDIR( sStat.st_mode ) == false )
	{
		return ( -ENOTDIR );
	}
	nError = check_access( psInode, MAY_SEARCH, true );
	if ( nError < 0 )
	{
		return ( nError );
	}

	atomic_inc( &psInode->i_nCount );
	LOCK( psCtx->ic_hLock );
	psOldInode = psCtx->ic_psCurDir;
	psCtx->ic_psCurDir = psInode;
	UNLOCK( psCtx->ic_hLock );

	if ( psOldInode != NULL )
	{
		put_inode( psOldInode );
	}
	return ( 0 );
}

static int do_fchdir( bool bKernel, int nFile )
{
	File_s *psFile = get_fd( bKernel, nFile );
	int nError;

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = change_dir( psFile->f_psInode );
	put_fd( psFile );

	return ( nError );
}

int fchdir( int nFile )
{
	return ( do_fchdir( true, nFile ) );
}

int sys_fchdir( int nFile )
{
	return ( do_fchdir( false, nFile ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_chdir( const char *a_pzPath )
{
	Inode_s *psInode;
	char *pzPath;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = get_named_inode( NULL, pzPath, &psInode, true, true );
	kfree( pzPath );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = change_dir( psInode );
	put_inode( psInode );

	return ( nError );
}

int chdir( const char *pzPath )
{
	int nFile;
	int nError;

	nFile = open( pzPath, O_RDONLY );

	if ( nFile < 0 )
	{
		return ( nFile );
	}

	nError = fchdir( nFile );
	close( nFile );

	return ( nError );
}

int sys_chroot( const char *a_pzPath )
{
	IoContext_s *psCtx = get_current_iocxt( false );
	Inode_s *psInode;
	Inode_s *psOldInode;
	struct stat sStat;
	int nError;
	char *pzPath;

	if ( is_root( false ) == false )
	{
		return ( -EPERM );
	}
	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_chroot() failed to dup source path\n" );
		return ( nError );
	}

	nError = get_named_inode( NULL, pzPath, &psInode, true, true );
	kfree( pzPath );

	if ( nError < 0 )
	{
		goto error1;
	}
	nError = cfs_rstat( psInode, &sStat, true );

	if ( nError < 0 )
	{
		goto error2;
	}
	if ( S_ISDIR( sStat.st_mode ) == false )
	{
		nError = -ENOTDIR;
		goto error2;
	}
	LOCK( psCtx->ic_hLock );
	psOldInode = psCtx->ic_psRootDir;
	psCtx->ic_psRootDir = psInode;
	UNLOCK( psCtx->ic_hLock );

	if ( psOldInode != NULL )
	{
		put_inode( psOldInode );
	}
	return ( EOK );
      error2:
	put_inode( psInode );
      error1:
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_unlink( Inode_s *psRoot, const char *pzPath )
{
	Inode_s *psParent = NULL;
	int nLen;
	int nError;
	const char *pzName;

	nError = lookup_parent_inode( psRoot, pzPath, &pzName, &nLen, &psParent );

	if ( nError != 0 )
	{
		return ( nError );
	}

	if ( nLen == 0 )
	{
		nError = -ENOENT;
		goto error1;
	}
	nError = check_remove( psParent, pzName, nLen, NULL );
	if ( nError < 0 )
	{
		goto error1;
	}
	LOCK_INODE_RO( psParent );
	if ( psParent->i_psOperations->unlink == NULL )
	{
		nError = -EACCES;
		goto error2;
	}
	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psParent->i_psOperations->unlink( psParent->i_psVolume->v_pFSData, psParent->i_pFSData, pzName, nLen );
      error2:
	UNLOCK_INODE_RO( psParent );
      error1:
	put_inode( psParent );
	return ( nError );
}

int unlink( const char *pzPath )
{
	return ( do_unlink( NULL, pzPath ) );
}

int based_unlink( int nDir, const char *pzPath )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( true, nDir );

	if ( psFile == NULL )
	{
		return ( -EMFILE );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		return ( -ENOTDIR );
	}
	nError = do_unlink( psFile->f_psInode, pzPath );
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_unlink( const char *a_pzPath )
{
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_unlink() failed to dup source path\n" );
		return ( nError );
	}
	nError = do_unlink( NULL, pzPath );
	kfree( pzPath );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_based_unlink( int nDir, const char *a_pzPath )
{
	File_s *psFile;
	char *pzPath = NULL;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		printk( "Error: sys_based_unlink() failed to dup source path\n" );
		return ( nError );
	}

	psFile = get_fd( false, nDir );

	if ( psFile == NULL )
	{
		nError = -EMFILE;
		goto error1;
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		nError = -ENOTDIR;
		goto error2;
	}
	nError = do_unlink( psFile->f_psInode, pzPath );
      error2:
	put_fd( psFile );
      error1:
	kfree( pzPath );
	return ( nError );
}

/**
 * \par Description:
 * Sets the file flags (excluding any flags that are only pertinent at open).
 * Note that the flag changes are recorded even if the file's inode's driver
 * returns an error.
 */

static int set_file_flags( File_s *psFile, int nFlags )
{
	int nError = 0;

	Inode_s *psInode = psFile->f_psInode;

	psFile->f_nMode = nFlags & ~( O_OPEN_CONTROL_FLAGS );

	LOCK_INODE_RO( psInode );
	if ( NULL != psInode->i_psOperations->setflags )
	{
		kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
		nError = psInode->i_psOperations->setflags( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, psFile->f_pFSCookie, psFile->f_nMode );
	}
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

static off_t get_real_position( File_s *psFile, int nWhence, off_t nOffset )
{
	switch ( nWhence )
	{
	case SEEK_SET:
		return ( nOffset );
	case SEEK_CUR:
		return ( psFile->f_nPos + nOffset );
	case SEEK_END:
		{
			struct stat sStat;
			int nError = cfs_rstat( psFile->f_psInode, &sStat, true );

			if ( nError < 0 )
			{
				return ( nError );
			}
			return ( sStat.st_size + nOffset );
		}
	default:
		return ( -EINVAL );
	}
}

static int lock_file( File_s *psFile, bool bWait, struct flock *psLock )
{
	off_t nStart;
	off_t nEnd;

	nStart = get_real_position( psFile, psLock->l_whence, psLock->l_start );
	if ( nStart < 0 )
	{
		return ( nStart );
	}
	if ( psLock->l_len == 0 )
	{
		nEnd = MAX_FILE_OFFSET;
	}
	else
	{
		nEnd = nStart + psLock->l_len - 1;
		if ( nEnd < 0 || nEnd >= MAX_FILE_OFFSET )
		{
			return ( -EINVAL );
		}
	}
	return ( lock_inode_record( psFile->f_psInode, nStart, nEnd, psLock->l_type, bWait ) );
}

static int unlock_file( File_s *psFile, struct flock *psLock )
{
	off_t nStart;
	off_t nEnd;

	nStart = get_real_position( psFile, psLock->l_whence, psLock->l_start );
	if ( nStart < 0 )
	{
		return ( nStart );
	}
	if ( psLock->l_len == 0 )
	{
		nEnd = MAX_FILE_OFFSET;
	}
	else
	{
		nEnd = nStart + psLock->l_len - 1;
		if ( nEnd < 0 || nEnd >= MAX_FILE_OFFSET )
		{
			return ( -EINVAL );
		}
	}
	return ( unlock_inode_record( psFile->f_psInode, nStart, nEnd ) );
}

static int get_file_lock( File_s *psFile, struct flock *psLock )
{
	off_t nStart;
	off_t nEnd;

	nStart = get_real_position( psFile, psLock->l_whence, psLock->l_start );
	if ( nStart < 0 )
	{
		return ( nStart );
	}
	if ( psLock->l_len == 0 )
	{
		nEnd = MAX_FILE_OFFSET;
	}
	else
	{
		nEnd = nStart + psLock->l_len - 1;
		if ( nEnd < 0 || nEnd >= MAX_FILE_OFFSET )
		{
			return ( -EINVAL );
		}
	}
	return ( get_inode_lock_record( psFile->f_psInode, nStart, nEnd, psLock->l_type, psLock ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_fcntl( int nFile, int nCmd, int nArg )
{
	File_s *psFile;
	Inode_s *psInode;
	int nError;

	psFile = get_fd( false, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	psInode = psFile->f_psInode;

	switch ( nCmd )
	{
	case F_DUPFD:
		nError = new_fd( false, -1, nArg, psFile, false );
		break;
	case F_COPYFD:
		nError = copy_fd( false, psFile );
		break;
	case F_GETFL:
		nError = psFile->f_nMode;
		break;
	case F_SETFL:
		// In the case of an append-only file, O_APPEND cannot be cleared
		nError = set_file_flags( psFile, ( psFile->f_nMode & ~( O_APPEND | O_NONBLOCK ) ) | ( nArg & ( O_APPEND | O_NONBLOCK ) ) );
		break;
	case F_GETFD:		/* Get close-on-exec flag */
		{
			IoContext_s *psCtx = get_current_iocxt( false );

			LOCK( psCtx->ic_hLock );
			nError = ( GETBIT( psCtx->ic_panCloseOnExec, nFile ) ) ? 0x01 : 0x00;
			UNLOCK( psCtx->ic_hLock );
			break;
		}
	case F_SETFD:		/* Set close-on-exec flag */
		{
			IoContext_s *psCtx = get_current_iocxt( false );

			LOCK( psCtx->ic_hLock );
			if ( nArg & 0x01 )
			{
				SETBIT( psCtx->ic_panCloseOnExec, nFile, true );
			}
			else
			{
				SETBIT( psCtx->ic_panCloseOnExec, nFile, false );
			}
			UNLOCK( psCtx->ic_hLock );
			nError = 0;
			break;
		}

	case F_SETLK:
	case F_SETLKW:
		{
			struct flock sLock;

			nError = memcpy_from_user( &sLock, ( struct flock * )nArg, sizeof( sLock ) );
			if ( nError < 0 )
			{
				break;
			}
			if ( sLock.l_type == F_UNLCK )
			{
				nError = unlock_file( psFile, &sLock );
			}
			else
			{
				nError = lock_file( psFile, nCmd == F_SETLKW, &sLock );
			}
			break;
		}
	case F_GETLK:
		{
			struct flock sLock;

			nError = memcpy_from_user( &sLock, ( struct flock * )nArg, sizeof( sLock ) );
			if ( nError < 0 )
			{
				break;
			}

			nError = get_file_lock( psFile, &sLock );
			if ( nError >= 0 )
			{
				nError = memcpy_to_user( ( struct flock * )nArg, &sLock, sizeof( sLock ) );
			}
			break;
		}
	default:
		printk( "Error : Unknown fcntl() command %d\n", nCmd );
		nError = -EINVAL;
		break;

	}
	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static int do_ioctl( bool bKernel, int nFile, int nCmd, void *pBuffer )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( bKernel, nFile );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}

	nError = cfs_ioctl( psFile, nCmd, pBuffer, bKernel );

	put_fd( psFile );

	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_ioctl( int nFile, int nCmd, void *pBuffer )
{
	return ( do_ioctl( false, nFile, nCmd, pBuffer ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int ioctl( int nFile, int nCmd, void *pBuffer )
{
	return ( do_ioctl( true, nFile, nCmd, pBuffer ) );
}

/** The size in bytes of the device a program's file is open on (Linux's BLKGETSIZE64) */
int get_file_device_size( int nFile, off_t *pnSize )
{
	device_geometry sGeo;
	File_s *psFile;
	int nError;

	psFile = get_fd( false, nFile );
	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = cfs_ioctl( psFile, IOCTL_GET_DEVICE_GEOMETRY, &sGeo, true );
	put_fd( psFile );
	if ( nError < 0 )
	{
		return ( nError == -EINVAL ? -ENOTTY : nError );
	}
	*pnSize = sGeo.sector_count * sGeo.bytes_per_sector;
	return ( 0 );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	Waits until one of the requests is ready, a signal comes or the
 *	time is over. Each request has its file, descriptor and mode;
 *	sr_bReady then tells which are ready. Returns 0 or an error.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/** Information about an open file, for the kernel */
int stat_file( File_s *psFile, struct stat *psStat )
{
	return ( cfs_rstat( psFile->f_psInode, psStat, true ) );
}

int wait_for_select_requests( SelectRequest_s *pasRequests, int nCount, bigtime_t nTimeOut )
{
	sem_id hSyncSema;
	int nError = 0;
	int i;

	hSyncSema = create_semaphore( "select_sync", 0, 0 );

	if ( hSyncSema < 0 )
	{
		printk( "Error: wait_for_select_requests() failed to create semaphore : %d\n", hSyncSema );
		return ( hSyncSema );
	}

      /*** Send all request's	***/
	for ( i = 0; i < nCount; ++i )
	{
		kassertw( NULL != pasRequests[i].sr_pFile );

		pasRequests[i].sr_hSema = hSyncSema;
		nError = cfs_add_select_request( ( ( File_s * )pasRequests[i].sr_pFile ), &pasRequests[i] );

		if ( nError < 0 )
		{
			for ( i = 0; i < nCount; ++i )
			{
				if ( pasRequests[i].sr_bSendt )
				{
					cfs_rem_select_request( ( ( File_s * )pasRequests[i].sr_pFile ), &pasRequests[i] );
				}
			}
			printk( "Error: select(): failed to send descriptors %d\n", nError );
			goto error;
		}
		pasRequests[i].sr_bSendt = true;
	}

    /*** Wait for one, or more of the request's to be satisfied	***/
	nError = lock_semaphore( hSyncSema, 0, nTimeOut );

	if ( nError == -EWOULDBLOCK || nError == -ETIME )
	{
		nError = 0;
	}

	for ( i = 0; i < nCount; ++i )
	{
		cfs_rem_select_request( ( ( File_s * )pasRequests[i].sr_pFile ), &pasRequests[i] );
	}
      error:
	delete_semaphore( hSyncSema );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 *	select() with the time to wait in microseconds. The sets are in
 *	user memory. No more than FD_SETSIZE descriptors are looked at.
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int do_select( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, bigtime_t nTimeOut )
{
	fd_set *apsUserSets[3] = { psReadSet, psWriteSet, psExceptSet };
	static const int anModes[3] = { SELECT_READ, SELECT_WRITE, SELECT_EXCEPT };
	fd_set asSets[3];
	SelectRequest_s *pasRequests;
	int nRealCnt = 0;
	int nReadyCount = 0;
	int nSetSize;
	int nError = 0;
	int i;
	int j;

	if ( nMaxCnt < 0 )
	{
		return ( -EINVAL );
	}
	if ( nMaxCnt > FD_SETSIZE )
	{
		nMaxCnt = FD_SETSIZE;
	}
	nSetSize = ( nMaxCnt + 7 ) / 8;

	for ( j = 0; j < 3; ++j )
	{
		if ( apsUserSets[j] != NULL )
		{
			nError = memcpy_from_user( &asSets[j], apsUserSets[j], nSetSize );
			if ( nError < 0 )
			{
				return ( nError );
			}
			for ( i = 0; i < nMaxCnt; ++i )
			{
				if ( FD_ISSET( i, &asSets[j] ) )
				{
					nRealCnt++;
				}
			}
		}
	}

	if ( nRealCnt <= 0 && nTimeOut == INFINITE_TIMEOUT )
	{
		kerndbg( KERN_WARNING, "do_select(): Got request for 0 of %d descriptors with " "infinite timeout (read=%p)\n", nMaxCnt, psReadSet );
	}

	pasRequests = kmalloc( sizeof( SelectRequest_s ) * ( nRealCnt + 1 ), MEMF_KERNEL | MEMF_CLEAR );

	if ( NULL == pasRequests )
	{
		return ( -ENOMEM );
	}

      /*** Build list of requests	***/
	nRealCnt = 0;
	for ( i = 0; i < nMaxCnt; ++i )
	{
		for ( j = 0; j < 3; ++j )
		{
			if ( apsUserSets[j] != NULL && FD_ISSET( i, &asSets[j] ) )
			{
				pasRequests[nRealCnt].sr_nFileDesc = i;
				pasRequests[nRealCnt].sr_nMode = anModes[j];
				pasRequests[nRealCnt].sr_pFile = get_fd( false, i );

				if ( pasRequests[nRealCnt].sr_pFile == NULL )
				{
					nError = -EBADF;
					goto error;
				}
				nRealCnt++;
			}
		}
	}

	nError = wait_for_select_requests( pasRequests, nRealCnt, nTimeOut );
	if ( nError < 0 )
	{
		goto error;
	}

	for ( j = 0; j < 3; ++j )
	{
		memset( &asSets[j], 0, nSetSize );
	}
	for ( i = 0; i < nRealCnt; ++i )
	{
		if ( pasRequests[i].sr_bReady )
		{
			FD_SET( pasRequests[i].sr_nFileDesc, &asSets[pasRequests[i].sr_nMode - SELECT_READ] );
			nReadyCount++;
		}
	}
	for ( j = 0; j < 3; ++j )
	{
		if ( apsUserSets[j] != NULL )
		{
			nError = memcpy_to_user( apsUserSets[j], &asSets[j], nSetSize );
			if ( nError < 0 )
			{
				goto error;
			}
		}
	}
	nError = nReadyCount;

      error:
	for ( i = 0; i < nRealCnt; ++i )
	{
		put_fd( ( File_s * )pasRequests[i].sr_pFile );
	}
	kfree( pasRequests );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_select( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, struct kernel_timeval *psTimeOut )
{
	struct kernel_timeval sTimeOut;
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( psTimeOut != NULL )
	{
		int nError = memcpy_from_user( &sTimeOut, psTimeOut, sizeof( sTimeOut ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = ( bigtime_t )sTimeOut.tv_sec * 1000000LL + ( bigtime_t )sTimeOut.tv_usec;
	}
	return ( do_select( nMaxCnt, psReadSet, psWriteSet, psExceptSet, nTimeOut ) );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int sys_access( const char *a_pzPath, int nMode )
{
	return ( sys_faccessat( -1, a_pzPath, nMode, false ) );
}

void* sys_mmap( void *pStart, size_t nLen, int nFlags, int nFile, off_t nOffset )
{
	int nProtFlags, nMapFlags;
	area_id	hArea;
	void *pRet = (void*)MAP_FAILED;

	/* Protection & Flags arguments are muxed together so squeeze us in under the 5 arg limit */
	nProtFlags = PROT_FLAGS( nFlags );
	nMapFlags = MAP_FLAGS( nFlags );

	kerndbg( KERN_DEBUG_LOW, "sys_mmap( %p, %d, 0x%02x, 0x%02x, %d, %d ) ENTER\n",
			 pStart, nLen, nProtFlags, nMapFlags, nFile, (uint32)nOffset );

	/* PROT_WRITE always implies PROT_READ */
	if( nProtFlags & PROT_WRITE )
		nProtFlags |= PROT_READ;

	if( nMapFlags & MAP_FIXED )
		nProtFlags &= AREA_EXACT_ADDRESS;	

	if( nMapFlags & MAP_ANONYMOUS )
	{
		/* XXXKV: All MAP_ANONYMOUS maps are treated as MAP_PRIVATE I.e. no one else
		   can see changes. However it is likely to be created with MAP_SHARED
		   because MAP_PRIVATE may not be supported. Is there a difference between
		   the two when used with MAP_ANONYMOUS? */

		hArea = create_area( "mmap", &pStart, nLen, nLen, nProtFlags, AREA_NO_LOCK );
		pRet = pStart;
	}
	else if( nMapFlags & MAP_PRIVATE )
	{
		printk( "%s: Eeek, somone asked for MAP_PRIVATE!\n", __FUNCTION__ );

		/* XXXKV: Should be ENOTSUP but we don't have it(?!) */
		pRet = (void*)-EINVAL;
	}
	else
	{
		File_s *psFile;
		status_t nError;

		psFile = get_fd( false, nFile );
		if( NULL == psFile )
		{
			pRet = (void*)-EBADF;
			goto error;
		}

		if( ( ( nProtFlags & PROT_WRITE ) && is_open_for( psFile, O_WRONLY ) == false ) ||
			( ( nProtFlags & PROT_READ ) && is_open_for( psFile, O_RDONLY ) == false ) )
		{
			put_fd( psFile );
			pRet = (void*)-EBADF;
			goto error;
		}

		/* If it's not a normal file, pass it down for special handling */
		if( ( psFile->f_nType != FDT_FILE ) && ( psFile->f_nType != FDT_SYMLINK ) )
		{
			put_fd( psFile );

			/* XXXKV: Implement me */
			printk( "%s: Can't mmap() things which are not FDT_FILE or FDT_SYMLINK yet (is %d).\n", __FUNCTION__, psFile->f_nType );
			pRet = (void*)-EBADF;
			goto error;
		}

		/* XXXKV: We could check if /dev/zero (DEVFS_DEVZERO) is being mapped and redirect to the MAP_ANONYMOUS route */

		/* Create an area and attempt to map it to the file */
		hArea = create_area( "mmap", &pStart, nLen, nLen, nProtFlags, AREA_NO_LOCK );
		if( hArea < 0 )
		{
			put_fd( psFile );
			pRet = (void*)MAP_FAILED;
			goto error;
		}

		/* XXXKV: Hardwired for debugging... */
		nOffset = 0;

		nError = map_area_to_file( hArea, psFile, nProtFlags, nOffset, nLen );
		if( nError == EOK )
		{
			pRet = pStart;

			/* map_area_to_file() holds the File until it is no longer needed.
			   delete_area() will handle the cleanup & call to put_fd() */
		}
		else
		{
			printk( "%s: map_area_to_file() failed (%d)\n", __FUNCTION__, nError );
			put_fd( psFile );
			pRet = (void*)(0 - nError);
		}
	}

error:
	return( pRet );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int get_file_blocks_p( File_s *psFile, off_t nPos, int nBlockCount, off_t *pnStart, int *pnActualCount )
{
	Inode_s *psInode;
	int nError;

	psInode = psFile->f_psInode;

	LOCK_INODE_RO( psInode );
	if ( NULL == psInode->i_psOperations->get_file_blocks )
	{
		UNLOCK_INODE_RO( psInode );
		return ( -ENOSYS );
	}

	kassertw( is_semaphore_locked( g_hAreaTableSema ) == false );
	nError = psInode->i_psOperations->get_file_blocks( psInode->i_psVolume->v_pFSData, psInode->i_pFSData, nPos, nBlockCount, pnStart, pnActualCount );
	UNLOCK_INODE_RO( psInode );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

int32 sys_FileLength( int nFileDesc )
{
	struct stat sStat;
	int nError = sys_fstat( nFileDesc, &sStat );

	if ( 0 == nError )
	{
		return ( sStat.st_size );
	}
	else
	{
		return ( nError );
	}
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

/*
int Seek( int nFileDesc, int nDistance, int	nMode )
{
    return( sys_Seek( nFileDesc, nDistance, nMode ) );
}
*/

/** 
 * \par Description:
 * \par Note:
 * \par Warning:
 * \param
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int normalize_path( const char *pzPath, char **ppzResult )
{
	char *pzNewPath = kmalloc( PATH_MAX, MEMF_KERNEL );
	char *pzLinkBuf = kmalloc( PATH_MAX, MEMF_KERNEL );
	char *pzName = pzNewPath + 1;
	int nNewPathLen = 1;
	int nLinkCount = 0;
	int nError;

	if ( pzNewPath == NULL || pzLinkBuf == NULL )
	{
		nError = -ENOMEM;
		goto error;
	}
	pzNewPath[0] = '/';
	while ( *pzPath == '/' )
		pzPath++;

	while ( true )
	{
		if ( *pzPath == '/' || *pzPath == '\0' )
		{
			struct stat sStat;

			pzNewPath[nNewPathLen] = '\0';
			nError = lstat( pzNewPath, &sStat );
			if ( nError < 0 )
			{
				goto error;
			}
			if ( S_ISLNK( sStat.st_mode ) )
			{
				int nLinkLen;
				int j;
				int k;

				if ( nLinkCount++ > 25 )
				{
					goto error;
				}
				nLinkLen = readlink( pzNewPath, pzLinkBuf, PATH_MAX );
				if ( nLinkLen < 0 || nLinkLen == PATH_MAX )
				{
					if ( nLinkLen < 0 )
					{
						nError = nLinkLen;
					}
					else
					{
						nError = -ENAMETOOLONG;
					}
					goto error;
				}
				for ( j = 0, k = 0; j < nLinkLen; )
				{
					pzLinkBuf[k++] = pzLinkBuf[j];
					if ( pzLinkBuf[j] == '/' )
					{
						while ( pzLinkBuf[j] == '/' )
							j++;
					}
					else
					{
						j++;
					}
				}
				nLinkLen = k;
				if ( nLinkLen > 0 && pzLinkBuf[nLinkLen - 1] == '/' )
				{
					nLinkLen--;
				}
				if ( nLinkLen > 0 && pzLinkBuf[0] != '/' )
				{
					if ( nLinkLen + nNewPathLen + 1 > PATH_MAX )
					{
						nError = -ENAMETOOLONG;
						goto error;
					}
					memcpy( pzName, pzLinkBuf, nLinkLen );
					nNewPathLen = pzName - pzNewPath + nLinkLen;
				}
				else
				{
					memcpy( pzNewPath, pzLinkBuf, nLinkLen );
					nNewPathLen = nLinkLen;
				}
			}
			pzNewPath[nNewPathLen++] = '/';
			while ( *pzPath == '/' )
				pzPath++;
			if ( *pzPath == 0 )
			{
				pzNewPath[nNewPathLen] = '\0';
				break;
			}
			pzName = pzNewPath + nNewPathLen;
		}
		else
		{
			pzNewPath[nNewPathLen++] = *pzPath++;
		}
	}
	pzNewPath[nNewPathLen - 1] = '\0';	// Remove the trailing slash
	kfree( pzLinkBuf );
	*ppzResult = pzNewPath;
	return ( 0 );
      error:
	kfree( pzNewPath );
	kfree( pzLinkBuf );
	return ( nError );
}


/** Iterate a directory, calling a callback for each file.
 * \par Description:
 *	iterate_directory() iterates through all files in a directory and
 *	call a provided callback function for each file, and optionally
 *	each sub-dir. iterate_directory() also accepts a void pointer that
 *	is passed through to the callback along with the path of the file
 *	and the stat() buffer for the file currently being processed.
 *
 * \par Note:
 * \par Warning:
 * \param pzDst
 * \return
 * \sa
 * \author Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

int iterate_directory( const char *pzDirectory, bool bIncludeDirs, iterate_dir_callback *pfCallback, void *pArg )
{
	char *pzPathBuf;
	int nPathBase;
	int nDir;
	int nError = 0;

	struct kernel_dirent sDirEnt;

	pzPathBuf = kmalloc( 4096, MEMF_KERNEL );

	if ( pzPathBuf == NULL )
	{
		printk( "Error: iterate_directory() no memory for path-buffer\n" );
		return ( -ENOMEM );
	}
	strcpy( pzPathBuf, pzDirectory );
	nDir = open( pzDirectory, O_RDONLY );

	if ( nDir < 0 )
	{
		printk( "Error: iterate_directory() failed to open directory %s (%d)\n", pzDirectory, nDir );
		kfree( pzPathBuf );
		return ( nDir );
	}
	nPathBase = strlen( pzPathBuf );
	if ( pzPathBuf[nPathBase - 1] != '/' )
	{
		pzPathBuf[nPathBase] = '/';
		nPathBase++;
	}

	while ( getdents( nDir, &sDirEnt, sizeof( sDirEnt ) ) == 1 )
	{
		struct stat sStat;
		int nError;

		if ( strcmp( sDirEnt.d_name, "." ) == 0 || strcmp( sDirEnt.d_name, ".." ) == 0 )
		{
			continue;
		}
		strcpy( pzPathBuf + nPathBase, sDirEnt.d_name );
		nError = stat( pzPathBuf, &sStat );
		if ( nError < 0 )
		{
			printk( "Error: iterate_directory() failed to stat %s\n", pzPathBuf );
			continue;
		}
		if ( bIncludeDirs == false && S_ISDIR( sStat.st_mode ) )
		{
			continue;
		}
		nError = pfCallback( pzPathBuf, &sStat, pArg );
		if ( nError < 0 )
		{
			break;
		}
	}
	kfree( pzPathBuf );
	close( nDir );
	return ( nError );
}

static int insert_name( char *pzBuffer, int nCurPathLen, char *pzName, int nNameLen )
{
	if ( nCurPathLen > 0 )
	{
		memmove( pzBuffer + nNameLen + 1, pzBuffer, nCurPathLen );
	}
	pzBuffer[0] = '/';
	memcpy( pzBuffer + 1, pzName, nNameLen );
	return ( nCurPathLen + nNameLen + 1 );
}

status_t get_dirname( Inode_s *psInode, char *pzPath, size_t nBufSize )
{
	Process_s *psProc = CURRENT_PROC;
	Inode_s *psParent;
	int nError = 1;
	int nPathLen = 0;

	atomic_inc( &psInode->i_nCount );

	while ( nError == 1 )
	{
		struct kernel_dirent sDirEnt;
		int nDir;
		bool bIsMntPnt;

		nError = cfs_locate_inode( psInode, "..", 2, &psParent, true );
		if ( nError < 0 )
		{
			break;
		}
		LOCK_INODE_RO( psParent );
		nDir = open_inode( true, psParent, FDT_DIR, O_RDONLY );
		UNLOCK_INODE_RO( psParent );
		if ( nDir < 0 )
		{
			nError = nDir;
			put_inode( psParent );
			break;
		}
		bIsMntPnt = ( psInode->i_psVolume != psParent->i_psVolume );
		nError = -ENOENT;
		while ( getdents( nDir, &sDirEnt, sizeof( sDirEnt ) ) == 1 )
		{
			if ( strcmp( sDirEnt.d_name, "." ) == 0 || strcmp( sDirEnt.d_name, ".." ) == 0 )
			{
				continue;
			}
			if ( bIsMntPnt )
			{
				Inode_s *psTmp;

				nError = cfs_locate_inode( psParent, sDirEnt.d_name, sDirEnt.d_namlen, &psTmp, false );
				if ( nError < 0 )
				{
					break;
				}
				if ( psTmp->i_psMount == psInode )
				{
					if ( nPathLen + sDirEnt.d_namlen + 1 > nBufSize )
					{
						nError = -ENAMETOOLONG;
						break;
					}
					nPathLen = insert_name( pzPath, nPathLen, sDirEnt.d_name, sDirEnt.d_namlen );
					put_inode( psTmp );
					nError = 1;
					break;
				}
				else
				{
					put_inode( psTmp );
				}
			}
			else if ( sDirEnt.d_ino == psInode->i_nInode )
			{
				if ( nPathLen + sDirEnt.d_namlen + 1 > nBufSize )
				{
					nError = -ENAMETOOLONG;
					break;
				}
				nPathLen = insert_name( pzPath, nPathLen, sDirEnt.d_name, sDirEnt.d_namlen );
				nError = 1;
				break;
			}
		}
		close( nDir );
		put_inode( psInode );
		psInode = psParent;
		if ( nError == 1 && psInode == psProc->pr_psIoContext->ic_psRootDir )
		{
			nError = 0;
			if ( nPathLen < nBufSize )
			{
				pzPath[nPathLen] = '\0';
			}
			break;
		}
	}
	put_inode( psInode );
	return ( ( nError >= 0 ) ? nPathLen : nError );
}

/* The path from the root of the node nNode of the directory psDir: the
 * directory's path and the name the node has there, which its directory
 * entries tell. The length is returned.
 */
status_t get_child_path( Inode_s *psDir, ino_t nNode, char *pzPath, size_t nBufSize )
{
	struct kernel_dirent sDirEnt;
	int nPathLen = 0;
	int nDir;
	int nError;

	if ( psDir != CURRENT_PROC->pr_psIoContext->ic_psRootDir )
	{
		nPathLen = get_dirname( psDir, pzPath, nBufSize );
		if ( nPathLen < 0 )
		{
			return ( nPathLen );
		}
	}
	LOCK_INODE_RO( psDir );
	nDir = open_inode( true, psDir, FDT_DIR, O_RDONLY );
	UNLOCK_INODE_RO( psDir );
	if ( nDir < 0 )
	{
		return ( nDir );
	}
	nError = -ENOENT;
	while ( getdents( nDir, &sDirEnt, sizeof( sDirEnt ) ) == 1 )
	{
		if ( sDirEnt.d_ino != nNode || strcmp( sDirEnt.d_name, "." ) == 0 || strcmp( sDirEnt.d_name, ".." ) == 0 )
		{
			continue;
		}
		if ( nPathLen + 1 + sDirEnt.d_namlen >= nBufSize )
		{
			nError = -ENAMETOOLONG;
			break;
		}
		pzPath[nPathLen] = '/';
		memcpy( pzPath + nPathLen + 1, sDirEnt.d_name, sDirEnt.d_namlen );
		nPathLen += 1 + sDirEnt.d_namlen;
		pzPath[nPathLen] = '\0';
		nError = nPathLen;
		break;
	}
	close( nDir );
	return ( nError );
}

status_t get_directory_path( int nFD, char *pzBuffer, int nBufLen )
{
	File_s *psFile;
	int nError;

	psFile = get_fd( true, nFD );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	nError = get_dirname( psFile->f_psInode, pzBuffer, nBufLen );
	put_fd( psFile );
	return ( nError );
}

status_t sys_get_directory_path( int nFD, char *pzBuffer, int nBufLen )
{
	File_s *psFile;
	int nError = 0;

	psFile = get_fd( false, nFD );

	if ( NULL == psFile )
	{
		return ( -EBADF );
	}
	if ( verify_mem_area( pzBuffer, nBufLen, true ) >= 0 )
	{
		nError = get_dirname( psFile->f_psInode, pzBuffer, nBufLen );
	}
	else
	{
		nError = -EFAULT;
	}
	put_fd( psFile );
	return ( nError );
}

/*****************************************************************************
 * NAME:
 * DESC:
 * NOTE:
 * SEE ALSO:
 ****************************************************************************/

static void dbg_set_mask_mode( int argc, char **argv )
{
	if ( argc < 2 )
	{
		dbprintf( DBP_DEBUGGER, "Mode masking is now %s\n", ( g_bFixMode ) ? "on" : "off" );
	}
	else
	{
		g_bFixMode = atol( argv[1] ) != 0;
	}
	dbprintf( DBP_DEBUGGER, "Mode masking is now %s\n", ( g_bFixMode ) ? "on" : "off" );
}


void init_vfs( void )
{
	g_psKernelIoContext = fs_alloc_ioctx( 1024 );
	kassertw( g_psKernelIoContext != NULL );
	init_flock();
	nwatch_init();
	register_debug_cmd( "mode_msk", "mode_msk mode - if true stat() will merge 0777 into mode", dbg_set_mask_mode );
}

/*****************************************************************************
 * Calls on a path that is relative to an open directory, as the *at()
 * calls of Linux. nDir is the directory, or negative for the current
 * directory; an absolute path does not look at it.
 ****************************************************************************/

/* Copies the path from the caller and finds the directory it starts in:
 * NULL for the current one. end_path() gives both back.
 */
static int start_path( int nDir, const char *a_pzPath, char **ppzPath, Inode_s **ppsDir )
{
	File_s *psFile;
	int nError;

	*ppsDir = NULL;
	nError = strndup_from_user( a_pzPath, PATH_MAX, ppzPath );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( nDir < 0 || ( *ppzPath )[0] == '/' )
	{
		return ( 0 );
	}
	psFile = get_fd( false, nDir );
	if ( psFile == NULL )
	{
		kfree( *ppzPath );
		return ( -EBADF );
	}
	if ( psFile->f_nType != FDT_DIR )
	{
		put_fd( psFile );
		kfree( *ppzPath );
		return ( -ENOTDIR );
	}
	*ppsDir = psFile->f_psInode;
	atomic_inc( &( *ppsDir )->i_nCount );
	put_fd( psFile );
	return ( 0 );
}

static void end_path( char *pzPath, Inode_s *psDir )
{
	if ( psDir != NULL )
	{
		put_inode( psDir );
	}
	kfree( pzPath );
}

int sys_mkdirat( int nDir, const char *a_pzPath, mode_t nMode )
{
	Inode_s *psDir;
	char *pzPath;
	int nError = start_path( nDir, a_pzPath, &pzPath, &psDir );

	if ( nError >= 0 )
	{
		nError = do_mkdir( psDir, pzPath, nMode );
		end_path( pzPath, psDir );
	}
	return ( nError );
}

/** Removes a file, or with bDirectory an empty directory. */
int sys_unlinkat( int nDir, const char *a_pzPath, bool bDirectory )
{
	Inode_s *psDir;
	char *pzPath;
	int nError = start_path( nDir, a_pzPath, &pzPath, &psDir );

	if ( nError >= 0 )
	{
		nError = ( bDirectory ) ? do_rmdir( psDir, pzPath ) : do_unlink( psDir, pzPath );
		end_path( pzPath, psDir );
	}
	return ( nError );
}

/** Makes the link a_pzPath, which holds a_pzTarget. */
int sys_symlinkat( const char *a_pzTarget, int nDir, const char *a_pzPath )
{
	Inode_s *psDir;
	char *pzTarget;
	char *pzPath;
	int nError = strndup_from_user( a_pzTarget, PATH_MAX, &pzTarget );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = start_path( nDir, a_pzPath, &pzPath, &psDir );
	if ( nError >= 0 )
	{
		nError = do_symlink( psDir, pzTarget, pzPath );
		end_path( pzPath, psDir );
	}
	kfree( pzTarget );
	return ( nError );
}

/* An empty path reads the link that nDir is open on, opened with O_PATH
 * and O_NOFOLLOW, as on Linux. */
int sys_readlinkat( int nDir, const char *a_pzPath, char *pzBuffer, size_t nBufSize )
{
	Inode_s *psDir;
	Inode_s *psInode;
	char *pzPath;
	char cFirst;
	int nError;

	if ( verify_mem_area( pzBuffer, nBufSize, true ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( memcpy_from_user( &cFirst, a_pzPath, 1 ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( cFirst == '\0' && nDir >= 0 )
	{
		nError = do_freadlink( false, nDir, pzBuffer, nBufSize );
		return ( nError == -EINVAL ? -ENOENT : nError );
	}
	nError = start_path( nDir, a_pzPath, &pzPath, &psDir );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = get_named_inode( psDir, pzPath, &psInode, true, false );
	if ( nError >= 0 )
	{
		nError = cfs_readlink( psInode, pzBuffer, nBufSize );
		put_inode( psInode );
	}
	end_path( pzPath, psDir );
	return ( nError );
}

int sys_renameat( int nOldDir, const char *a_pzOldName, int nNewDir, const char *a_pzNewName )
{
	Inode_s *psOldDir;
	Inode_s *psNewDir;
	char *pzOldPath;
	char *pzNewPath;
	int nError = start_path( nOldDir, a_pzOldName, &pzOldPath, &psOldDir );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = start_path( nNewDir, a_pzNewName, &pzNewPath, &psNewDir );
	if ( nError >= 0 )
	{
		nError = rename_at( psOldDir, a_pzOldName, psNewDir, a_pzNewName );
		end_path( pzNewPath, psNewDir );
	}
	end_path( pzOldPath, psOldDir );
	return ( nError );
}

int sys_fchmodat( int nDir, const char *a_pzPath, mode_t nMode )
{
	Inode_s *psDir;
	Inode_s *psInode;
	char *pzPath;
	int nError = start_path( nDir, a_pzPath, &pzPath, &psDir );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = get_named_inode( psDir, pzPath, &psInode, true, true );
	end_path( pzPath, psDir );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = chmod_inode( psInode, nMode );
	put_inode( psInode );
	return ( nError );
}

int sys_fchownat( int nDir, const char *a_pzPath, uid_t nUID, gid_t nGID, bool bFollowSymlink )
{
	Inode_s *psDir;
	Inode_s *psInode;
	char *pzPath;
	int nError = start_path( nDir, a_pzPath, &pzPath, &psDir );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = get_named_inode( psDir, pzPath, &psInode, true, bFollowSymlink );
	end_path( pzPath, psDir );
	if ( nError >= 0 )
	{
		nError = chown_inode( psInode, nUID, nGID );
		put_inode( psInode );
	}
	return ( nError );
}

/*
 * -EROFS for a file, a directory or a link on a volume that cannot be
 * written, as Linux answers access() for writing: devices, fifos and
 * sockets can be written there all the same.
 */
static int check_read_only( Inode_s *psInode )
{
	struct stat sStat;
	fs_info *psInfo;
	int nError;

	if ( psInode->i_psOperations->rfsstat == NULL || cfs_rstat( psInode, &sStat, true ) < 0 ||
	     ( S_ISREG( sStat.st_mode ) == false && S_ISDIR( sStat.st_mode ) == false && S_ISLNK( sStat.st_mode ) == false ) )
	{
		return ( 0 );
	}
	psInfo = kmalloc( sizeof( *psInfo ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAILHACK );
	if ( psInfo == NULL )
	{
		return ( -ENOMEM );
	}
	nError = psInode->i_psOperations->rfsstat( psInode->i_psVolume->v_pFSData, psInfo );
	nError = ( nError >= 0 && ( psInfo->fi_flags & FS_IS_READONLY ) ) ? -EROFS : 0;
	kfree( psInfo );
	return ( nError );
}

/**
 * access(): whether the file is there (nMode 0), and whether the caller
 * may read, write or run it.
 */
int sys_faccessat( int nDir, const char *a_pzPath, int nMode, bool bEffective )
{
	Inode_s *psDir;
	Inode_s *psInode;
	char *pzPath;
	int nError;

	if ( ( nMode & ~7 ) != 0 )
	{
		return ( -EINVAL );
	}
	nError = start_path( nDir, a_pzPath, &pzPath, &psDir );
	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = get_named_inode( psDir, pzPath, &psInode, true, true );
	end_path( pzPath, psDir );
	if ( nError >= 0 )
	{
		nError = ( nMode & 2 ) ? check_read_only( psInode ) : 0;
		if ( nError >= 0 )
		{
			nError = ( nMode != 0 ) ? check_access( psInode, nMode, bEffective ) : 0;
		}
		put_inode( psInode );
	}
	return ( nError );
}

/**
 * Sets the times of a file: of a_pzPath, or of the file open as nDir if
 * that is NULL.
 * \param nWhat WSTAT_ATIME and WSTAT_MTIME for the times to set.
 * \param bNow the caller asked for the time of now, not for a time.
 */
int utime_at( int nDir, const char *a_pzPath, bool bFollowSymlink, int nWhat, time_t nAccess, time_t nModify, bool bNow )
{
	Inode_s *psDir;
	Inode_s *psInode;
	struct stat sStat;
	char *pzPath;
	int nError;

	if ( a_pzPath == NULL )
	{
		File_s *psFile = get_fd( false, nDir );

		if ( psFile == NULL )
		{
			return ( -EBADF );
		}
		psInode = psFile->f_psInode;
		atomic_inc( &psInode->i_nCount );
		put_fd( psFile );
	}
	else
	{
		nError = start_path( nDir, a_pzPath, &pzPath, &psDir );
		if ( nError < 0 )
		{
			return ( nError );
		}
		nError = get_named_inode( psDir, pzPath, &psInode, true, bFollowSymlink );
		end_path( pzPath, psDir );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	sStat.st_atime = nAccess;
	sStat.st_mtime = nModify;
	nError = check_set_times( psInode, bNow );
	if ( nError >= 0 )
	{
		nError = cfs_wstat( psInode, &sStat, nWhat & ( WSTAT_ATIME | WSTAT_MTIME ) );
	}
	put_inode( psInode );
	return ( nError );
}

/** Find the files of a volume by their attributes
 * \par Description:
 * The file system of the volume that pzVolume is on writes the paths of
 * the files that the query finds to pBuffer, each with its zero, and
 * leaves in psCursor where the next call goes on (see struct query_term in
 * <kernel/fs_attribs.h>).
 * \return the size of the paths, 0 when there are no more, or a negative
 *	   error code
 *****************************************************************************/
int sys_query( const char *pzVolume, const struct query_term *pasTerms, int nCount, struct query_cursor *psCursor, char *pBuffer, size_t nSize )
{
	Inode_s *psInode;
	Inode_s *psRoot;
	char *pzPrefix;
	int nPrefixLen;
	int nError;

	nError = get_named_inode( NULL, pzVolume, &psInode, true, true );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( psInode->i_psOperations->query == NULL || psInode->i_psVolume == NULL || psInode->i_psVolume->v_psMountPoint == NULL || psInode->i_psVolume->v_psMountPoint->i_psMount == NULL )
	{
		put_inode( psInode );
		return ( -ENOSYS );
	}
	pzPrefix = kmalloc( PATH_MAX, MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if ( pzPrefix == NULL )
	{
		put_inode( psInode );
		return ( -ENOMEM );
	}
	/* where the volume is mounted, which the paths start with */
	psRoot = psInode->i_psVolume->v_psMountPoint->i_psMount;
	atomic_inc( &psRoot->i_nCount );
	nPrefixLen = get_dirname( psRoot, pzPrefix, PATH_MAX );
	put_inode( psRoot );
	if ( nPrefixLen < 0 )
	{
		nError = nPrefixLen;
	}
	else
	{
		if ( nPrefixLen == 1 && pzPrefix[0] == '/' )
		{
			nPrefixLen = 0;
		}
		LOCK_INODE_RO( psInode );
		nError = psInode->i_psOperations->query( psInode->i_psVolume->v_pFSData, pasTerms, nCount, psCursor, pzPrefix, nPrefixLen, pBuffer, nSize );
		UNLOCK_INODE_RO( psInode );
	}
	kfree( pzPrefix );
	put_inode( psInode );
	return ( nError );
}
