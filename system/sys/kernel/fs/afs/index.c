
/*
 *  AFS - The native AtheOS file-system
 *  Copyright(C) 1999 - 2000 Kurt Skauen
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

#include <posix/fcntl.h>
#include <posix/errno.h>
#include <posix/ioctl.h>
#include <macros.h>

#include <kernel/types.h>
#include <kernel/time.h>
#include <kernel/filesystem.h>
#include <kernel/malloc.h>
#include <kernel/string.h>
#include <kernel/bcache.h>
#include <kernel/device.h>
#include <kernel/semaphore.h>
#include <kernel/stat.h>

#include "afs.h"
#include "btree.h"

/** Open an AFS attribute index directory
 * \par Description:
 * Reading an attribute directory is an iterative process.  Successive
 * reads of the directory return sucessive entries.  This will set up the
 * state necessary to do such a read, chiefly allocating an attribute
 * directory handle
 * \par Note:
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param ppCookie	Return parameter for the AFS attribute directory handle
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_open_indexdir( void *pVolume, void **ppCookie )
{
	AfsFileCookie_s *psCookie;

	psCookie = kmalloc( sizeof( AfsFileCookie_s ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAILHACK );

	if( NULL == psCookie )
	{
		return( -ENOMEM );
	}
	psCookie->fc_nOMode = O_RDONLY;
	psCookie->fc_sBIterator.bi_nCurNode = -1;

	*ppCookie = psCookie;

	return( 0 );
}

/** Close an AFS attribute index directory
 * \par Description:
 * Reading an attribute directory is an iterative process.  Successive
 * reads of the directory return sucessive entries.  This will free up the
 * state necessary to do such a read, chiefly freeing an attribute
 * directory handle.  After this call, a call to afs_open_indexdir must be
 * made before the handle can be used again.
 * \par Note:
 * Must be called on an open handle
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pCookie	AFS attribute directory handle
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_close_indexdir( void *pVolume, void *pCookie )
{
	kfree( pCookie );
	return( 0 );
}

/** Rewind an AFS attribute directory
 * \par Description:
 * Reading an attribute directory is an iterative process.  Successive
 * reads of the directory return sucessive entries.  This will reset the
 * handle so that the next read on the directory will return the first
 * entry in the directory, rather than the next.
 * \par Note:
 * Must be called on an open handle
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pCookie	AFS attribute directory handle
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_rewind_indexdir( void *pVolume, void *pCookie )
{
	AfsFileCookie_s *psCookie = pCookie;

	psCookie->fc_sBIterator.bi_nCurNode = -1;
	return( 0 );
}

/** Read from an AFS attribute directory
 * \par Description:
 * Reading an attribute directory is an iterative process.  Successive
 * reads of the directory return sucessive entries.  This will read the
 * next entry in the attribute directory into the given buffer.
 * \par Note:
 * Must be called on an open handle
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pCookie	AFS attribute directory handle
 * \param psBuffer	Entry buffer to fill
 * \param nBufferSize	Size of psBuffer
 * \return number of entries read on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_read_indexdir( void *pVolume, void *pCookie, struct kernel_dirent *psBuffer, size_t nBufferSize )
{
	AfsVolume_s *psVolume = pVolume;
	AfsSuperBlock_s *psSuperBlock = psVolume->av_psSuperBlock;
	AfsFileCookie_s *psCookie = pCookie;
	AfsInode_s *psIndexDir;
	int nError;

	LOCK( psVolume->av_hIndexDirMutex );
	nError = afs_do_read_inode( psVolume, &psSuperBlock->as_sIndexDir, &psIndexDir );

	if( nError < 0 )
	{
		printk( "Error: afs_create_index() failed to read index directory inode %d\n", nError );
		goto error;
	}
	nError = afs_do_read_dir( psVolume, psIndexDir, &psCookie->fc_sBIterator, -1, psBuffer, nBufferSize );

	kfree( psIndexDir );
      error:
	UNLOCK( psVolume->av_hIndexDirMutex );
	return( nError );
}

/* The type of the keys of an index of attributes of a type, e_KeyTypeNone
 * when there is no index of such: an attribute without a type is not indexed.
 */
static int afs_index_key_type( int nAttrType )
{
	switch( nAttrType )
	{
	case ATTR_TYPE_INT32:
		return( e_KeyTypeInt32 );
	case ATTR_TYPE_INT64:
		return( e_KeyTypeInt64 );
	case ATTR_TYPE_FLOAT:
		return( e_KeyTypeFloat );
	case ATTR_TYPE_DOUBLE:
		return( e_KeyTypeDouble );
	case ATTR_TYPE_STRING:
		return( e_KeyTypeIndexString );
	}
	return( e_KeyTypeNone );
}

/* The key of an index for a value and an inode, in pKey of B_MAX_KEY_SIZE
 * bytes. Returns its size, or -1 when the value is not one of its type, is
 * too long for a key, or has a type that is not indexed. With bCompare,
 * bytes without a type make a key as a string does: for comparing two of
 * them, not for an index.
 */
static int afs_index_make_key( int nType, const void *pValue, int nSize, int64 nInodeNum, char *pKey, bool bCompare )
{
	switch( afs_index_key_type( nType ) )
	{
	case e_KeyTypeNone:
		if( bCompare == false || nType != ATTR_TYPE_NONE || nSize < 0 || nSize > B_MAX_KEY_SIZE - 8 )
		{
			return( -1 );
		}
		break;
	case e_KeyTypeInt32:
	case e_KeyTypeFloat:
		if( nSize != 4 )
		{
			return( -1 );
		}
		break;
	case e_KeyTypeInt64:
	case e_KeyTypeDouble:
		if( nSize != 8 )
		{
			return( -1 );
		}
		break;
	default:
		if( nSize < 0 || nSize > B_MAX_KEY_SIZE - 8 )
		{
			return( -1 );
		}
		break;
	}
	memcpy( pKey, pValue, nSize );
	memcpy( pKey + nSize, &nInodeNum, 8 );
	return( nSize + 8 );
}

/* Loads the inode of the index of an attribute; -ENOENT when there is none.
 * The caller has av_hIndexDirMutex and frees the inode with kfree().
 */
static int afs_load_index( AfsVolume_s * psVolume, const char *pzName, int nNameLen, AfsInode_s ** ppsIndex )
{
	AfsSuperBlock_s *psSuperBlock = psVolume->av_psSuperBlock;
	AfsInode_s *psIndexDir;
	BlockRun_s sIndex;
	ino_t nInode;
	int nError;

	nError = afs_do_read_inode( psVolume, &psSuperBlock->as_sIndexDir, &psIndexDir );
	if( nError < 0 )
	{
		printk( "Error: afs_load_index() failed to read index directory inode %d\n", nError );
		return( nError );
	}
	nError = afs_lookup_inode( psVolume, psIndexDir, pzName, nNameLen, &nInode );
	kfree( psIndexDir );
	if( nError < 0 )
	{
		return( nError );
	}
	afs_num_to_run( psSuperBlock, &sIndex, nInode );
	return( afs_do_read_inode( psVolume, &sIndex, ppsIndex ) );
}

/** Keep the index of an attribute up to date
 * \par Description:
 * Adds the value an attribute of a file has to the index of that attribute,
 * or takes it out. Nothing happens when the attribute has no index, when
 * the index is of another type than the value, or when the value is no
 * value of its type or a string too long for a key.
 * \par Note:
 * The caller has a transaction, and the lock of the file if any. An index
 * holds what was written while it was there: nothing is added when it is
 * made.
 * \par Warning:
 * \param psVolume	AFS filesystem pointer
 * \param psInode	AFS Inode of the file
 * \param pzName		Name of the attribute
 * \param nNameLen	Length of pzName
 * \param nType		Type of the attribute (ATTR_TYPE_*)
 * \param pValue		The value
 * \param nSize		Size of the value
 * \param bAdd		The file has the value (true), or has it no more (false)
 * \return 1 when the value was added and the index did not have it, else 0 on
 *	   success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_index_update( AfsVolume_s * psVolume, AfsInode_s * psInode, const char *pzName, int nNameLen, int nType, const void *pValue, int nSize, bool bAdd )
{
	const int nKeyType = afs_index_key_type( nType );
	const int64 nInodeNum = afs_run_to_num( psVolume->av_psSuperBlock, &psInode->ai_sInodeNum );
	AfsInode_s *psIndex;
	char anKey[B_MAX_KEY_SIZE];
	int nKeySize;
	int nError;

	nKeySize = afs_index_make_key( nType, pValue, nSize, nInodeNum, anKey, false );
	if( nKeySize < 0 )
	{
		return( 0 );
	}
	LOCK( psVolume->av_hIndexDirMutex );
	nError = afs_load_index( psVolume, pzName, nNameLen, &psIndex );
	if( nError < 0 )
	{
		UNLOCK( psVolume->av_hIndexDirMutex );
		return( ( nError == -ENOENT ) ? 0 : nError );
	}
	if( ( psIndex->ai_nFlags & INF_INDEX ) != 0 && psIndex->ai_nIndexType == nKeyType )
	{
		if( bAdd )
		{
			nError = bt_insert_key( psVolume, psIndex, anKey, nKeySize, nInodeNum );
			if( nError == -EEXIST )
			{
				nError = 0;
			}
			else if( nError >= 0 )
			{
				nError = 1;
			}
		}
		else
		{
			nError = bt_delete_key( psVolume, psIndex, anKey, nKeySize );
			if( nError == -ENOENT )
			{
				nError = 0;
			}
		}
		if( nError < 0 )
		{
			printk( "Error: afs_index_update() failed to %s a key of the index %s: %d\n", bAdd ? "add" : "remove", pzName, nError );
		}
	}
	kfree( psIndex );
	UNLOCK( psVolume->av_hIndexDirMutex );
	return( nError );
}

/** Create an AFS attribute index
 * \par Description:
 * Attributes can be indexed for fast lookup.  This will create an index
 * with the given name and type on the given volume.  The index is a tree
 * in the index directory, keyed on the values of the attribute followed
 * by the inode that has the value (see afs_cmp_index_keys()).
 * \par Note:
 * The index is empty: it gets the values that are written from now on.
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pzName	Name of index
 * \param nNameLen	Length of pzName
 * \param nType		Type of the attriute being indexed
 * \param nFlags	Creation flags for index
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_create_index( void *pVolume, const char *pzName, int nNameLen, int nType, int nFlags )
{
	AfsVolume_s *psVolume = pVolume;
	AfsSuperBlock_s *psSuperBlock = psVolume->av_psSuperBlock;
	const int nKeyType = afs_index_key_type( nType );
	AfsInode_s *psIndexDir;
	int nError;

	if( psVolume->av_nFlags & FS_IS_READONLY )
		return( -EROFS );
	if( nKeyType == e_KeyTypeNone )
	{
		return( -EINVAL );
	}

	/* the transaction first: who writes an attribute has one when the
	 * index is locked
	 */
	nError = afs_begin_transaction( psVolume );
	if( nError < 0 )
	{
		printk( "PANIC : afs_create_index() failed to start transaction %d\n", nError );
		return( nError );
	}
	LOCK( psVolume->av_hIndexDirMutex );

	nError = afs_do_read_inode( psVolume, &psSuperBlock->as_sIndexDir, &psIndexDir );

	if( nError < 0 )
	{
		printk( "Error: afs_create_index() failed to read index directory inode %d\n", nError );
		goto error;
	}
	nError = afs_create_inode( psVolume, psIndexDir, 0777 | S_IFDIR, INF_LOGGED | INF_INDEX, nKeyType, pzName, nNameLen, NULL );
	kfree( psIndexDir );
      error:
	UNLOCK( psVolume->av_hIndexDirMutex );
	afs_end_transaction( psVolume, true );

	return( nError );
}

/** Delete an AFS attribute index
 * \par Description:
 * Delete the named index from the given volume: its entry in the index
 * directory, its tree and its inode.
 * \par Note:
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pzName	Name of index to delete
 * \param nNameLen	Length of pzName
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_remove_index( void *pVolume, const char *pzName, int nNameLen )
{
	AfsVolume_s *psVolume = pVolume;
	AfsSuperBlock_s *psSuperBlock = psVolume->av_psSuperBlock;
	AfsInode_s *psIndexDir;
	AfsInode_s *psIndex;
	int nError;

	if( psVolume->av_nFlags & FS_IS_READONLY )
		return( -EROFS );

	nError = afs_begin_transaction( psVolume );
	if( nError < 0 )
	{
		printk( "PANIC : afs_remove_index() failed to start transaction %d\n", nError );
		return( nError );
	}
	LOCK( psVolume->av_hIndexDirMutex );

	nError = afs_load_index( psVolume, pzName, nNameLen, &psIndex );
	if( nError < 0 )
	{
		goto error1;
	}
	nError = afs_do_read_inode( psVolume, &psSuperBlock->as_sIndexDir, &psIndexDir );
	if( nError < 0 )
	{
		printk( "Error: afs_remove_index() failed to read index directory inode %d\n", nError );
		goto error2;
	}
	nError = bt_delete_key( psVolume, psIndexDir, pzName, nNameLen );
	kfree( psIndexDir );
	if( nError < 0 )
	{
		printk( "Error: afs_remove_index() failed to remove %s from the index directory %d\n", pzName, nError );
		goto error2;
	}
	psIndex->ai_sData.ds_nSize = 0;
	nError = afs_truncate_stream( psVolume, psIndex );
	if( nError < 0 )
	{
		printk( "PANIC : afs_remove_index() Something went wrong during file truncation! Err = %d\n", nError );
	}
	afs_free_blocks( psVolume, &psIndex->ai_sInodeNum );
      error2:
	kfree( psIndex );
      error1:
	UNLOCK( psVolume->av_hIndexDirMutex );
	afs_end_transaction( psVolume, true );

	return( nError );
}

/** Get the stats for an index
 * \par Description:
 * Get the stat information (type, size, owner, etc.) for an attribute index.
 * \par Note:
 * The type is that of the attributes it indexes (ATTR_TYPE_*).
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pzName	Name of index to stat
 * \param nNameLen	Length of pzName
 * \param psBuffer	Index information to fill
 * \return 0 on success, negative error code on failure
 * \sa
 *****************************************************************************/
int afs_stat_index( void *pVolume, const char *pzName, int nNameLen, struct index_info *psBuffer )
{
	AfsVolume_s *psVolume = pVolume;
	AfsInode_s *psIndex;
	int nError;

	LOCK( psVolume->av_hIndexDirMutex );
	nError = afs_load_index( psVolume, pzName, nNameLen, &psIndex );
	UNLOCK( psVolume->av_hIndexDirMutex );
	if( nError < 0 )
	{
		return( nError );
	}
	psBuffer->ii_type = ( psIndex->ai_nIndexType == e_KeyTypeIndexString ) ? ATTR_TYPE_STRING : psIndex->ai_nIndexType;
	psBuffer->ii_size = psIndex->ai_sData.ds_nSize;
	psBuffer->ii_mtime = psIndex->ai_nModifiedTime / 1000000;
	psBuffer->ii_ctime = psIndex->ai_nCreateTime / 1000000;
	psBuffer->ii_uid = psIndex->ai_nUID;
	psBuffer->ii_gid = psIndex->ai_nGID;
	kfree( psIndex );
	return( 0 );
}

/*** Queries ***/

#define AFS_QUERY_HITS	16
#define AFS_QUERY_PATH	1024

typedef struct
{
	int64 qh_nInode;
	int qh_nKeySize;
	char qh_anKey[B_MAX_KEY_SIZE];
} AfsQueryHit_s;

/* What a query works with, too much for the stack. */
typedef struct
{
	char aq_anValue[B_MAX_KEY_SIZE];
	char aq_anKey1[B_MAX_KEY_SIZE];
	char aq_anKey2[B_MAX_KEY_SIZE];
	char aq_zName[B_MAX_KEY_SIZE];
	char aq_zPath[AFS_QUERY_PATH];
	BIterator_s aq_sIterator;
	AfsQueryHit_s aq_asHits[AFS_QUERY_HITS];
} AfsQuery_s;

/* Whether a comparison that gave nCmp is what the operator asks for. */
static bool afs_query_op_holds( int nOp, int nCmp )
{
	switch( nOp )
	{
	case QUERY_EQ:
		return( nCmp == 0 );
	case QUERY_NE:
		return( nCmp != 0 );
	case QUERY_LT:
		return( nCmp < 0 );
	case QUERY_LE:
		return( nCmp <= 0 );
	case QUERY_GT:
		return( nCmp > 0 );
	case QUERY_GE:
		return( nCmp >= 0 );
	}
	return( false );
}

/* Whether every term from nFirst up to nEnd holds for a file. A term does
 * not hold when the file has no such attribute or one of another type,
 * but that an int32 and an int64 are compared as numbers. The caller has
 * the lock of the file.
 */
static bool afs_query_group_holds( AfsVolume_s * psVolume, AfsQuery_s * psWork, AfsInode_s * psInode, const struct query_term *pasTerms, int nFirst, int nEnd )
{
	int i;

	for( i = nFirst; i < nEnd; ++i )
	{
		const struct query_term *psTerm = &pasTerms[i];
		const void *pValue = psTerm->qt_value;
		int64 nWide;
		int nKeyType;
		int nType;
		int nSize1;
		int nSize2 = psTerm->qt_size;

		nSize1 = afs_get_attr_value( psVolume, psInode, psTerm->qt_name, strlen( psTerm->qt_name ), &nType, psWork->aq_anValue, B_MAX_KEY_SIZE - 8 );
		if( nSize1 < 0 )
		{
			return( false );
		}
		if( nType != psTerm->qt_type )
		{
			int32 nNarrow;

			/* a whole number is compared with one of the other size */
			if( nType == ATTR_TYPE_INT32 && psTerm->qt_type == ATTR_TYPE_INT64 && nSize1 == 4 )
			{
				memcpy( &nNarrow, psWork->aq_anValue, 4 );
				nWide = nNarrow;
				memcpy( psWork->aq_anValue, &nWide, 8 );
				nSize1 = 8;
				nType = ATTR_TYPE_INT64;
			}
			else if( nType == ATTR_TYPE_INT64 && psTerm->qt_type == ATTR_TYPE_INT32 && nSize2 == 4 )
			{
				memcpy( &nNarrow, pValue, 4 );
				nWide = nNarrow;
				pValue = &nWide;
				nSize2 = 8;
			}
			else
			{
				return( false );
			}
		}
		nKeyType = afs_index_key_type( nType );
		nSize1 = afs_index_make_key( nType, psWork->aq_anValue, nSize1, 0, psWork->aq_anKey1, true );
		nSize2 = afs_index_make_key( nType, pValue, nSize2, 0, psWork->aq_anKey2, true );
		if( nSize1 < 0 || nSize2 < 0 )
		{
			return( false );
		}
		if( nKeyType == e_KeyTypeNone )
		{
			nKeyType = e_KeyTypeIndexString;
		}
		if( afs_query_op_holds( psTerm->qt_op, afs_cmp_index_keys( nKeyType, psWork->aq_anKey1, nSize1, psWork->aq_anKey2, nSize2 ) ) == false )
		{
			return( false );
		}
	}
	return( true );
}

/* The name that a directory has for an inode, in aq_zName, for a file
 * that does not have it in its inode. Returns its length.
 */
static int afs_query_name_in_dir( AfsVolume_s * psVolume, AfsQuery_s * psWork, ino_t nDir, ino_t nInode )
{
	AfsVNode_s *psVnode;
	int nError;

	nError = get_vnode( psVolume->av_nFsID, nDir, ( void ** )&psVnode );
	if( nError < 0 )
	{
		return( nError );
	}
	AFS_LOCK( psVnode );
	if( psVnode->vn_psInode->ai_sData.ds_nSize == 0 )
	{
		nError = -ENOENT;
	}
	else
	{
		nError = bt_find_first_key( psVolume, psVnode->vn_psInode, &psWork->aq_sIterator );
	}
	while( nError >= 0 )
	{
		if( psWork->aq_sIterator.bi_nCurValue == nInode )
		{
			nError = psWork->aq_sIterator.bi_nKeySize;
			memcpy( psWork->aq_zName, psWork->aq_sIterator.bi_anKey, nError );
			break;
		}
		nError = bt_get_next_key( psVolume, psVnode->vn_psInode, &psWork->aq_sIterator );
	}
	AFS_UNLOCK( psVnode );
	put_vnode( psVolume->av_nFsID, nDir );
	return( nError );
}

/* The path of a file from the root of the volume, at the end of aq_zPath:
 * *pnStart is where it starts, and its length is returned. One inode is
 * locked at a time, so the path is of no single moment if files are
 * renamed meanwhile.
 */
static int afs_query_path( AfsVolume_s * psVolume, AfsQuery_s * psWork, ino_t nInode, int *pnStart )
{
	const ino_t nRoot = afs_run_to_num( psVolume->av_psSuperBlock, &psVolume->av_psSuperBlock->as_sRootDir );
	int nPos = AFS_QUERY_PATH - 1;
	int nDepth;

	for( nDepth = 0; nInode != nRoot; ++nDepth )
	{
		AfsVNode_s *psVnode;
		AfsInode_s *psInode;
		ino_t nParent = 0;
		int nNameLen;

		if( nDepth > 255 )
		{
			return( -ENAMETOOLONG );
		}
		nNameLen = get_vnode( psVolume->av_nFsID, nInode, ( void ** )&psVnode );
		if( nNameLen < 0 )
		{
			return( nNameLen );
		}
		AFS_LOCK( psVnode );
		psInode = psVnode->vn_psInode;
		if( psInode->ai_sParent.len == 0 || atomic_read( &psInode->ai_nLinkCount ) < 1 )
		{
			nNameLen = -EINVAL;
		}
		else
		{
			nParent = afs_run_to_num( psVolume->av_psSuperBlock, &psInode->ai_sParent );
			nNameLen = afs_get_inode_name( psVolume, psInode, psWork->aq_zName, B_MAX_KEY_SIZE );
		}
		AFS_UNLOCK( psVnode );
		put_vnode( psVolume->av_nFsID, nInode );
		if( nNameLen == -ENOENT )
		{
			nNameLen = afs_query_name_in_dir( psVolume, psWork, nParent, nInode );
		}
		if( nNameLen < 0 )
		{
			return( nNameLen );
		}
		if( nPos < nNameLen + 1 )
		{
			return( -ENAMETOOLONG );
		}
		nPos -= nNameLen;
		memcpy( psWork->aq_zPath + nPos, psWork->aq_zName, nNameLen );
		psWork->aq_zPath[--nPos] = '/';
		nInode = nParent;
	}
	*pnStart = nPos;
	return( AFS_QUERY_PATH - 1 - nPos );
}

/** Find files by their attributes
 * \par Description:
 * Writes the paths of the files that a query finds to pBuffer, each after
 * pzPrefix and with its zero, as many as fit, and leaves in psCursor where
 * the next call goes on.  The terms up to the next one with qt_or set are
 * a group, and a file is found when every term of one group holds for it.
 * For each group in turn: an index is chosen, that of the first term that
 * has one of the term's type and is not QUERY_NE; the keys of the index
 * that the term allows are walked, some at a time with the index locked;
 * and then, with the index unlocked, each file of those is looked at: it
 * is found when the whole group holds for it as it is now, and no group
 * before this one does, which has reported it already.
 * \par Note:
 * A file is found only through an index, and an index holds only what was
 * written while it was there.  Nothing is kept between calls but psCursor,
 * so a file that changes while a query goes on may be found twice or not
 * at all.
 * \par Warning:
 * \param pVolume	AFS filesystem pointer
 * \param pasTerms	The terms
 * \param nCount	Number of terms
 * \param psCursor	Where the query is; all zero at first
 * \param pzPrefix	What each path starts with: where the volume is mounted
 * \param nPrefixLen	Length of pzPrefix
 * \param pBuffer	Where the paths go
 * \param nSize		Size of pBuffer
 * \return The size of the paths written, 0 when there are no more, -ENOENT
 *	   when a group has no term with an index, -ERANGE when pBuffer is too
 *	   small for one path, or another negative error code
 * \sa
 *****************************************************************************/
int afs_query( void *pVolume, const struct query_term *pasTerms, int nCount, struct query_cursor *psCursor, const char *pzPrefix, int nPrefixLen, char *pBuffer, size_t nSize )
{
	AfsVolume_s *psVolume = pVolume;
	AfsQuery_s *psWork;
	BIterator_s *psIterator;
	int nWritten = 0;
	int nError = 0;
	int i;

	if( nCount < 1 || nCount > QUERY_MAX_TERMS || psCursor->qc_group < 0 || psCursor->qc_key_size < 0 || psCursor->qc_key_size > B_MAX_KEY_SIZE )
	{
		return( -EINVAL );
	}
	for( i = 0; i < nCount; ++i )
	{
		const int nNameLen = strlen( pasTerms[i].qt_name );

		if( nNameLen < 1 || nNameLen >= B_MAX_KEY_SIZE || pasTerms[i].qt_op < QUERY_EQ || pasTerms[i].qt_op > QUERY_GE || pasTerms[i].qt_size < 0 || pasTerms[i].qt_size > B_MAX_KEY_SIZE - 8 )
		{
			return( -EINVAL );
		}
	}
	psWork = kmalloc( sizeof( AfsQuery_s ), MEMF_KERNEL | MEMF_OKTOFAILHACK );
	if( psWork == NULL )
	{
		return( -ENOMEM );
	}
	psIterator = &psWork->aq_sIterator;

	for( ;; )
	{
		const struct query_term *psTerm = NULL;
		AfsInode_s *psIndex = NULL;
		int nFirst = -1;
		int nEnd;
		int nGroup = -1;
		int nKeyType = e_KeyTypeNone;
		int nKeySize = 0;
		int nHits = 0;
		bool bEnd = false;

		/* the group that the query is at */
		for( i = 0; i < nCount; ++i )
		{
			if( ( i == 0 || pasTerms[i].qt_or != 0 ) && ++nGroup == psCursor->qc_group )
			{
				nFirst = i;
				break;
			}
		}
		if( nFirst < 0 )
		{
			break;
		}
		for( nEnd = nFirst + 1; nEnd < nCount && pasTerms[nEnd].qt_or == 0; ++nEnd )
		{
		}

		/* the term whose index is walked, and its key with no inode */
		LOCK( psVolume->av_hIndexDirMutex );
		for( i = nFirst; i < nEnd && psIndex == NULL; ++i )
		{
			psTerm = &pasTerms[i];
			nKeyType = afs_index_key_type( psTerm->qt_type );
			nKeySize = afs_index_make_key( psTerm->qt_type, psTerm->qt_value, psTerm->qt_size, 0, psWork->aq_anKey2, false );
			if( psTerm->qt_op == QUERY_NE || nKeySize < 0 || afs_load_index( psVolume, psTerm->qt_name, strlen( psTerm->qt_name ), &psIndex ) < 0 )
			{
				psIndex = NULL;
			}
			else if( ( psIndex->ai_nFlags & INF_INDEX ) == 0 || psIndex->ai_nIndexType != nKeyType )
			{
				kfree( psIndex );
				psIndex = NULL;
			}
		}
		if( psIndex == NULL )
		{
			UNLOCK( psVolume->av_hIndexDirMutex );
			nError = -ENOENT;
			break;
		}

		/* The first key to look at: the one after where the last call
		 * came to, or the first that the term allows. A key of the
		 * value with the lowest inode number is before all keys of
		 * the value, one with the highest is after them.
		 */
		if( psIndex->ai_sData.ds_nSize == 0 )
		{
			nError = -ENOENT;
		}
		else if( psCursor->qc_key_size == 0 && ( psTerm->qt_op == QUERY_LT || psTerm->qt_op == QUERY_LE ) )
		{
			nError = bt_find_first_key( psVolume, psIndex, psIterator );
		}
		else
		{
			int nStartSize = psCursor->qc_key_size;

			if( nStartSize != 0 )
			{
				memcpy( psWork->aq_anKey1, psCursor->qc_key, nStartSize );
			}
			else
			{
				const int64 nInodeNum = ( psTerm->qt_op == QUERY_GT ) ? 0x7fffffffffffffffLL : ( -0x7fffffffffffffffLL - 1 );

				nStartSize = nKeySize;
				memcpy( psWork->aq_anKey1, psWork->aq_anKey2, nKeySize - 8 );
				memcpy( psWork->aq_anKey1 + nKeySize - 8, &nInodeNum, 8 );
			}
			psIterator->bi_nKeySize = 0;
			nError = bt_lookup_key( psVolume, psIndex, psWork->aq_anKey1, nStartSize, psIterator );
			/* found, which is where the last call came to, or nothing
			 * from there on in that node of the tree
			 */
			if( nError == 1 || ( nError == 0 && psIterator->bi_nKeySize == 0 ) )
			{
				nError = bt_get_next_key( psVolume, psIndex, psIterator );
			}
		}
		while( nError >= 0 && nHits < AFS_QUERY_HITS )
		{
			AfsQueryHit_s *psHit = &psWork->aq_asHits[nHits];
			int nCmp;

			/* the value of the key against the term's: with the same inode */
			if( psIterator->bi_nKeySize < 8 )
			{
				bEnd = true;
				break;
			}
			memcpy( psWork->aq_anKey2 + nKeySize - 8, psIterator->bi_anKey + psIterator->bi_nKeySize - 8, 8 );
			nCmp = afs_cmp_index_keys( nKeyType, psIterator->bi_anKey, psIterator->bi_nKeySize, psWork->aq_anKey2, nKeySize );
			if( ( psTerm->qt_op == QUERY_EQ && nCmp != 0 ) || ( psTerm->qt_op == QUERY_LT && nCmp >= 0 ) || ( psTerm->qt_op == QUERY_LE && nCmp > 0 ) )
			{
				bEnd = true;
				break;
			}
			psHit->qh_nInode = psIterator->bi_nCurValue;
			psHit->qh_nKeySize = psIterator->bi_nKeySize;
			memcpy( psHit->qh_anKey, psIterator->bi_anKey, psIterator->bi_nKeySize );
			nHits++;
			nError = bt_get_next_key( psVolume, psIndex, psIterator );
		}
		if( nError < 0 )
		{
			bEnd = true;
		}
		nError = 0;
		kfree( psIndex );
		UNLOCK( psVolume->av_hIndexDirMutex );

		/* the files, with the index unlocked */
		for( i = 0; i < nHits; ++i )
		{
			AfsQueryHit_s *psHit = &psWork->aq_asHits[i];
			AfsVNode_s *psVnode;
			bool bFound = false;

			if( get_vnode( psVolume->av_nFsID, psHit->qh_nInode, ( void ** )&psVnode ) >= 0 )
			{
				AFS_LOCK( psVnode );
				if( atomic_read( &psVnode->vn_psInode->ai_nLinkCount ) >= 1 )
				{
					int nOther = 0;
					int j;

					bFound = afs_query_group_holds( psVolume, psWork, psVnode->vn_psInode, pasTerms, nFirst, nEnd );
					for( j = 1; j <= nFirst && bFound; ++j )
					{
						if( j == nFirst || pasTerms[j].qt_or != 0 )
						{
							bFound = afs_query_group_holds( psVolume, psWork, psVnode->vn_psInode, pasTerms, nOther, j ) == false;
							nOther = j;
						}
					}
				}
				AFS_UNLOCK( psVnode );
				put_vnode( psVolume->av_nFsID, psHit->qh_nInode );
			}
			if( bFound )
			{
				int nStart;
				int nLen = afs_query_path( psVolume, psWork, psHit->qh_nInode, &nStart );

				if( nLen >= 0 )
				{
					if( nWritten + nPrefixLen + nLen + 1 > nSize )
					{
						if( nWritten == 0 )
						{
							nError = -ERANGE;
						}
						goto done;
					}
					memcpy( pBuffer + nWritten, pzPrefix, nPrefixLen );
					memcpy( pBuffer + nWritten + nPrefixLen, psWork->aq_zPath + nStart, nLen + 1 );
					nWritten += nPrefixLen + nLen + 1;
				}
			}
			psCursor->qc_key_size = psHit->qh_nKeySize;
			memcpy( psCursor->qc_key, psHit->qh_anKey, psHit->qh_nKeySize );
		}
		if( bEnd )
		{
			psCursor->qc_group++;
			psCursor->qc_key_size = 0;
		}
	}
      done:
	kfree( psWork );
	return( ( nError < 0 ) ? nError : nWritten );
}
