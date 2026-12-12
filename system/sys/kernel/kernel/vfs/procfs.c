/*
 *  The Syllable kernel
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

/*
 * proc, the file system that init mounts on /proc, as on Linux. It holds
 * only what programs need of it so far: /proc/self/exe, a symbolic link to
 * the file of the program that reads it. execve() keeps the directory of
 * the file and its node (IoContext_s::ic_psBinDir, ic_nBinNode); the path
 * is made when the link is read, so it follows a rename. /proc/self is a
 * directory here, not a link to /proc/PID.
 */

#include <kernel/types.h>
#include <kernel/filesystem.h>
#include <kernel/string.h>
#include <kernel/dirent.h>
#include <kernel/stat.h>
#include <kernel/fcntl.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <posix/limits.h>
#include <posix/errno.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <vfs/vfs.h>

enum
{
	PROC_ROOT = 1,
	PROC_SELF,
	PROC_SELF_EXE
};

typedef struct
{
	ino_t pn_nInode;
	ino_t pn_nParent;
	const char *pn_pzName;
	int pn_nMode;
} ProcNode_s;

static ProcNode_s g_asNodes[] = {
	{ PROC_ROOT, PROC_ROOT, "", S_IFDIR | 0555 },
	{ PROC_SELF, PROC_ROOT, "self", S_IFDIR | 0555 },
	{ PROC_SELF_EXE, PROC_SELF, "exe", S_IFLNK | 0777 }
};

#define NODE_COUNT ( sizeof( g_asNodes ) / sizeof( g_asNodes[0] ) )

/* The volume is the device number: there is nothing else to keep. */
static int proc_mount( kdev_t nDevNum, const char *pzDevPath, uint32 nFlags, const void *pArgs, int nArgLen, void **ppVolData, ino_t *pnRootIno )
{
	*ppVolData = ( void * )nDevNum;
	*pnRootIno = PROC_ROOT;
	return ( 0 );
}

static int proc_unmount( void *pVolume )
{
	return ( 0 );
}

static int proc_read_inode( void *pVolume, ino_t nInode, void **ppNode )
{
	if ( nInode < 1 || nInode > NODE_COUNT )
	{
		return ( -ENOENT );
	}
	*ppNode = &g_asNodes[nInode - 1];
	return ( 0 );
}

static int proc_write_inode( void *pVolume, void *pNode )
{
	return ( 0 );
}

static int proc_lookup( void *pVolume, void *pParent, const char *pzName, int nNameLen, ino_t *pnResInode )
{
	ProcNode_s *psParent = pParent;
	int i;

	if ( nNameLen == 1 && pzName[0] == '.' )
	{
		*pnResInode = psParent->pn_nInode;
		return ( 0 );
	}
	if ( nNameLen == 2 && pzName[0] == '.' && pzName[1] == '.' )
	{
		*pnResInode = psParent->pn_nParent;
		return ( 0 );
	}
	for ( i = 1; i < NODE_COUNT; ++i )
	{
		if ( g_asNodes[i].pn_nParent == psParent->pn_nInode && strlen( g_asNodes[i].pn_pzName ) == nNameLen && strncmp( g_asNodes[i].pn_pzName, pzName, nNameLen ) == 0 )
		{
			*pnResInode = g_asNodes[i].pn_nInode;
			return ( 0 );
		}
	}
	return ( -ENOENT );
}

static int proc_readlink( void *pVolume, void *pNode, char *pzBuf, size_t nBufSize )
{
	ProcNode_s *psNode = pNode;
	IoContext_s *psCtx = CURRENT_PROC->pr_psIoContext;
	char *pzPath;
	int nLen;

	if ( psNode->pn_nInode != PROC_SELF_EXE )
	{
		return ( -EINVAL );
	}
	if ( psCtx->ic_psBinDir == NULL )
	{
		return ( -ENOENT );
	}
	pzPath = kmalloc( PATH_MAX, MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( pzPath == NULL )
	{
		return ( -ENOMEM );
	}
	nLen = get_child_path( psCtx->ic_psBinDir, psCtx->ic_nBinNode, pzPath, PATH_MAX );
	/* like readlink(): not terminated, cut to the buffer */
	if ( nLen > ( int )nBufSize )
	{
		nLen = nBufSize;
	}
	if ( nLen > 0 )
	{
		memcpy( pzBuf, pzPath, nLen );
	}
	kfree( pzPath );
	return ( nLen );
}

/* nPos counts ".", "..", and the nodes in the directory */
static int proc_readdir( void *pVolume, void *pNode, void *pCookie, int nPos, struct kernel_dirent *psEntry, size_t nBufSize )
{
	ProcNode_s *psDir = pNode;
	int i;

	if ( nPos < 2 )
	{
		strcpy( psEntry->d_name, nPos == 0 ? "." : ".." );
		psEntry->d_namlen = nPos + 1;
		psEntry->d_ino = nPos == 0 ? psDir->pn_nInode : psDir->pn_nParent;
		return ( 1 );
	}
	nPos -= 2;
	for ( i = 1; i < NODE_COUNT; ++i )
	{
		if ( g_asNodes[i].pn_nParent == psDir->pn_nInode && nPos-- == 0 )
		{
			strcpy( psEntry->d_name, g_asNodes[i].pn_pzName );
			psEntry->d_namlen = strlen( psEntry->d_name );
			psEntry->d_ino = g_asNodes[i].pn_nInode;
			return ( 1 );
		}
	}
	return ( 0 );
}

static int proc_open( void *pVolume, void *pNode, int nMode, void **ppCookie )
{
	ProcNode_s *psNode = pNode;

	if ( ( nMode & O_ACCMODE ) != O_RDONLY )
	{
		return ( -EACCES );
	}
	if ( !S_ISDIR( psNode->pn_nMode ) )
	{
		return ( -EINVAL );
	}
	*ppCookie = NULL;
	return ( 0 );
}

static int proc_close( void *pVolume, void *pNode, void *pCookie )
{
	return ( 0 );
}

static int proc_rstat( void *pVolume, void *pNode, struct stat *psStat )
{
	ProcNode_s *psNode = pNode;

	memset( psStat, 0, sizeof( *psStat ) );
	psStat->st_ino = psNode->pn_nInode;
	psStat->st_dev = ( kdev_t )pVolume;
	psStat->st_mode = psNode->pn_nMode;
	psStat->st_nlink = S_ISDIR( psNode->pn_nMode ) ? 2 : 1;
	/* the size of the link is 0, as on Linux: the path is made when read */
	return ( 0 );
}

static FSOperations_s g_sOperations = {
	.mount = proc_mount,
	.unmount = proc_unmount,
	.read_inode = proc_read_inode,
	.write_inode = proc_write_inode,
	.locate_inode = proc_lookup,
	.readlink = proc_readlink,
	.readdir = proc_readdir,
	.open = proc_open,
	.close = proc_close,
	.rstat = proc_rstat
};

void init_proc_fs( void )
{
	register_file_system( "proc", &g_sOperations, FSDRIVER_API_VERSION );
}
