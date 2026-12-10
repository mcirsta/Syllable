/* The check of an afs volume for fsck.afs (see host.h).
 *
 * It reads the image itself, with the driver's description of what is on
 * the disk (afs.h, btree.h) and none of the driver's code: the driver takes
 * a volume to be sound, and here every step is bounded by the volume's
 * size. Everything that can be reached from the root, the directory of
 * deleted files and the directory of indexes is walked, and the blocks met
 * on the way are compared with the bitmap.
 *
 * Entries in the journal are read as if they were written back already, so
 * that a volume that was not unmounted is checked as mounting would leave
 * it.
 *
 * Repair writes the journal back, the bitmap as the walk found it and the
 * count of used blocks. It is done only when the walk itself found nothing
 * wrong: a bitmap from a walk that lost its way would free blocks in use.
 */
#include <stdarg.h>
#include <kernel/types.h>
#include <kernel/string.h>
#include <kernel/stat.h>
#include <posix/errno.h>
#include <macros.h>

#include "../afs.h"
#include "host.h"

int vsprintf( char *buf, const char *fmt, va_list args );

#define MAX_NESTING	200	/* directories inside directories */
#define MAX_SHOWN	50	/* faults that are printed */
#define INDEX_ENTRIES	128	/* targets in one index block of the journal */
#define FREE_NODE	0x12345678	/* what a free node of a tree has as its count of keys */

enum
{
	K_PLAIN,		/* named in a directory */
	K_TOP,			/* named in the superblock */
	K_ATTR_DIR,
	K_ATTR,
	K_INDEX_DIR,
	K_INDEX,
	K_DELETED_DIR,
	K_DELETED
};

typedef struct
{
	off_t nTarget;
	off_t nSource;
} Replay_s;

typedef struct
{
	off_t *pnBlocks;
	off_t nCount;
	off_t nMax;
} BlockList_s;

typedef struct
{
	off_t nInode;
	int nKind;
	int nKeyType;
	int nNesting;
	BlockList_s *psBlocks;
	uint32 *pnNodes;	/* nodes that were met */
	off_t nNodeCount;
	int nTreeDepth;
	bvalue_t nPrevLeaf;
	bvalue_t nPrevRight;
	bool bHavePrev;
	char anPrevKey[B_MAX_KEY_SIZE];
	int nPrevSize;
} Tree_s;

static int g_nFile;
static off_t g_nBase;
static uint8 g_anSuper[AFS_SUPERBLOCK_SIZE];
static AfsSuperBlock_s *g_psSuper = ( AfsSuperBlock_s * ) g_anSuper;
static off_t g_nSuperPos;
static int g_nBlockSize;
static off_t g_nNumBlocks;
static off_t g_nBitmapStart;
static off_t g_nLogFirst;
static uint32 *g_pnSeen;	/* blocks the walk met */
static uint32 *g_pnInodes;	/* those of them that are inodes */
static Replay_s *g_pasReplay;
static int g_nReplayCount;
static int g_nFaults;
static bool g_bLogMoved;
static off_t g_nFiles;
static char g_zIndexName[B_MAX_KEY_SIZE];	/* the attribute of the index that is walked */
static int g_nIndexNameSize;
static off_t g_nIndexKeys;
static int g_nIndexes;
static off_t g_nUnnamed;	/* files in a directory without their name in the inode */
static const char *g_pEntryName;	/* the name of the entry that check_inode() is called for */
static int g_nEntryNameSize;
static off_t g_nDirs;

static void check_inode( off_t nInode, off_t nParent, int nKind, int nNesting );

#define GET( map, bit )	( ( ( map )[( bit ) / 32] >> ( ( bit ) % 32 ) ) & 1 )
#define SET( map, bit )	( ( map )[( bit ) / 32] |= 1 << ( ( bit ) % 32 ) )

static void say( const char *pzFmt, ... )
{
	char zBuffer[512];
	va_list sArgs;

	va_start( sArgs, pzFmt );
	vsprintf( zBuffer, pzFmt, sArgs );
	va_end( sArgs );
	host_report( zBuffer );
}

static void fault( const char *pzFmt, ... )
{
	char zBuffer[512];
	va_list sArgs;

	if( g_nFaults++ < MAX_SHOWN )
	{
		va_start( sArgs, pzFmt );
		vsprintf( zBuffer, pzFmt, sArgs );
		va_end( sArgs );
		host_report( zBuffer );
	}
}

/* The volume starts at g_nBase of the image. */
static int image_read( void *pBuffer, unsigned nSize, off_t nPos )
{
	return( host_pread( g_nFile, pBuffer, nSize, g_nBase + nPos ) );
}

static int image_write( const void *pBuffer, unsigned nSize, off_t nPos )
{
	return( host_pwrite( g_nFile, pBuffer, nSize, g_nBase + nPos ) );
}

static int read_block( off_t nBlock, void *pBuffer )
{
	int i;

	if( nBlock < 0 || nBlock >= g_nNumBlocks )
	{
		return( -EINVAL );
	}
	for( i = g_nReplayCount - 1; i >= 0; --i )
	{
		if( g_pasReplay[i].nTarget == nBlock )
		{
			nBlock = g_pasReplay[i].nSource;
			break;
		}
	}
	if( image_read( pBuffer, g_nBlockSize, nBlock * g_nBlockSize ) < 0 )
	{
		fault( "Block %Ld cannot be read\n", nBlock );
		return( -EIO );
	}
	return( 0 );
}

static off_t run_start( const BlockRun_s * psRun )
{
	return( ( off_t )psRun->group * g_psSuper->as_nBlockPerGroup + psRun->start );
}

/* Notes that a block is in use. false: it is not on the volume, or in use
 * already.
 */
static bool mark( off_t nBlock, const char *pzWhat, off_t nOwner )
{
	if( nBlock < 0 || nBlock >= g_nNumBlocks )
	{
		fault( "Inode %Ld: %s is block %Ld, which is not on the volume\n", nOwner, pzWhat, nBlock );
		return( false );
	}
	if( GET( g_pnSeen, nBlock ) )
	{
		fault( "Inode %Ld: %s is block %Ld, which is in use already\n", nOwner, pzWhat, nBlock );
		return( false );
	}
	SET( g_pnSeen, nBlock );
	return( true );
}

/* The blocks of a run, as pzWhat of an inode. Returns how many they are. */
static off_t mark_run( const BlockRun_s * psRun, const char *pzWhat, off_t nOwner, BlockList_s * psList )
{
	off_t nStart = run_start( psRun );
	int i;

	for( i = 0; i < psRun->len; ++i )
	{
		if( mark( nStart + i, pzWhat, nOwner ) == false )
		{
			break;
		}
		if( psList != NULL && psList->nCount < psList->nMax )
		{
			psList->pnBlocks[psList->nCount++] = nStart + i;
		}
	}
	return( psRun->len );
}

/* The data runs that a block of pointers holds. */
static off_t check_pointer_block( off_t nBlock, off_t nOwner, BlockList_s * psList )
{
	const int nPtrsPerBlock = g_nBlockSize / sizeof( BlockRun_s );
	BlockRun_s *pasRuns = host_alloc( g_nBlockSize );
	off_t nCount = 0;
	int i;

	if( pasRuns != NULL && read_block( nBlock, pasRuns ) >= 0 )
	{
		for( i = 0; i < nPtrsPerBlock; ++i )
		{
			nCount += mark_run( &pasRuns[i], "data", nOwner, psList );
		}
	}
	host_free( pasRuns );
	return( nCount );
}

/* The blocks of an inode's data. With psList they are listed in the order
 * of the data; the list is the caller's to free.
 */
static void check_stream( const AfsInode_s * psInode, off_t nInode, BlockList_s * psList )
{
	const DataStream_s *psStream = &psInode->ai_sData;
	const int nPtrsPerBlock = g_nBlockSize / sizeof( BlockRun_s );
	off_t nClaimed = ( psStream->ds_nMaxDoubleIndirectRange != 0 ) ? psStream->ds_nMaxDoubleIndirectRange : ( psStream->ds_nMaxIndirectRange != 0 ) ? psStream->ds_nMaxIndirectRange : psStream->ds_nMaxDirectRange;
	off_t nDirect = 0;
	off_t nIndirect = 0;
	off_t nDouble = 0;
	int i;
	int j;
	int k;

	if( nClaimed < 0 || nClaimed > g_nNumBlocks )
	{
		fault( "Inode %Ld says it has %Ld blocks of data\n", nInode, nClaimed );
		nClaimed = 0;
	}
	if( psList != NULL )
	{
		psList->nCount = 0;
		psList->nMax = nClaimed;
		psList->pnBlocks = host_alloc( ( nClaimed + 1 ) * sizeof( off_t ) );
		if( psList->pnBlocks == NULL )
		{
			psList->nMax = 0;
		}
	}
	for( i = 0; i < DIRECT_BLOCK_COUNT; ++i )
	{
		nDirect += mark_run( &psStream->ds_asDirect[i], "data", nInode, psList );
	}
	if( psStream->ds_sIndirect.len != 0 )
	{
		off_t nStart = run_start( &psStream->ds_sIndirect );

		for( i = 0; i < psStream->ds_sIndirect.len; ++i )
		{
			if( mark( nStart + i, "a block of pointers", nInode ) )
			{
				nIndirect += check_pointer_block( nStart + i, nInode, psList );
			}
		}
	}
	if( psStream->ds_sDoubleIndirect.len != 0 )
	{
		off_t nStart = run_start( &psStream->ds_sDoubleIndirect );
		BlockRun_s *pasRuns = host_alloc( g_nBlockSize );

		for( i = 0; pasRuns != NULL && i < psStream->ds_sDoubleIndirect.len; ++i )
		{
			if( mark( nStart + i, "a block of pointers to pointers", nInode ) == false || read_block( nStart + i, pasRuns ) < 0 )
			{
				continue;
			}
			for( j = 0; j < nPtrsPerBlock; ++j )
			{
				off_t nSecond = run_start( &pasRuns[j] );

				for( k = 0; k < pasRuns[j].len; ++k )
				{
					if( mark( nSecond + k, "a block of pointers", nInode ) )
					{
						nDouble += check_pointer_block( nSecond + k, nInode, psList );
					}
				}
			}
		}
		host_free( pasRuns );
	}
	if( nDirect != psStream->ds_nMaxDirectRange )
	{
		fault( "Inode %Ld has %Ld blocks in its direct runs and says %Ld\n", nInode, nDirect, psStream->ds_nMaxDirectRange );
	}
	if( ( nIndirect != 0 || psStream->ds_nMaxIndirectRange != 0 ) && nDirect + nIndirect != psStream->ds_nMaxIndirectRange )
	{
		fault( "Inode %Ld has %Ld blocks up to its indirect runs and says %Ld\n", nInode, nDirect + nIndirect, psStream->ds_nMaxIndirectRange );
	}
	if( ( nDouble != 0 || psStream->ds_nMaxDoubleIndirectRange != 0 ) && nDirect + nIndirect + nDouble != psStream->ds_nMaxDoubleIndirectRange )
	{
		fault( "Inode %Ld has %Ld blocks up to its double indirect runs and says %Ld\n", nInode, nDirect + nIndirect + nDouble, psStream->ds_nMaxDoubleIndirectRange );
	}
	if( psStream->ds_nSize < 0 || psStream->ds_nSize > ( nDirect + nIndirect + nDouble ) * g_nBlockSize )
	{
		fault( "Inode %Ld is %Ld bytes long and has %Ld blocks\n", nInode, psStream->ds_nSize, nDirect + nIndirect + nDouble );
	}
}

/*** Trees ***/

static int compare_keys( int nType, const void *pKey1, int nSize1, const void *pKey2, int nSize2 )
{
	switch ( nType )
	{
	case e_KeyTypeString:
		{
			/* as the driver orders them: by the bytes as signed chars */
			const char *pz1 = pKey1;
			const char *pz2 = pKey2;
			int nMin = min( nSize1, nSize2 );
			int i;

			for( i = 0; i < nMin; ++i )
			{
				if( pz1[i] != pz2[i] )
				{
					return( ( pz1[i] < pz2[i] ) ? -1 : 1 );
				}
			}
			return( nSize1 - nSize2 );
		}
	}
	/* the keys of an index: as the driver orders them (keycmp.c) */
	return( afs_cmp_index_keys( nType, pKey1, nSize1, pKey2, nSize2 ) );
}

/* A key of an index: the value of the attribute and the inode that has it.
 * The file is looked at when it has the attribute in its inode; one that
 * keeps it in its directory of attributes is not.
 */
static void check_index_key( Tree_s * psTree, const char *pKey, int nSize, bvalue_t nValue )
{
	const int nType = psTree->nKeyType;
	const int nFixed = ( nType == e_KeyTypeInt32 || nType == e_KeyTypeFloat ) ? 12 : ( nType == e_KeyTypeIndexString ) ? 0 : 16;
	AfsInode_s *psInode;
	AfsSmallData_s *psEntry;
	char *pEnd;

	g_nIndexKeys++;
	if( nSize < 8 || ( nFixed != 0 && nSize != nFixed ) || memcmp( pKey + nSize - 8, &nValue, 8 ) != 0 )
	{
		fault( "Index '%.*s' has a key of %d bytes for inode %Ld that is no value followed by that inode\n", g_nIndexNameSize, g_zIndexName, nSize, nValue );
		return;
	}
	if( nValue < 0 || nValue >= g_nNumBlocks || GET( g_pnInodes, nValue ) == 0 )
	{
		fault( "Index '%.*s' names inode %Ld, and there is none\n", g_nIndexNameSize, g_zIndexName, nValue );
		return;
	}
	psInode = host_alloc( g_nBlockSize );
	if( psInode == NULL || read_block( nValue, psInode ) < 0 )
	{
		host_free( psInode );
		return;
	}
	pEnd = ( char * )psInode + g_nBlockSize;
	for( psEntry = ( AfsSmallData_s * ) ( psInode + 1 ); ( char * )( psEntry + 1 ) <= pEnd && psEntry->sd_nNameSize != 0 && ( char * )NEXT_SD( psEntry ) <= pEnd; psEntry = NEXT_SD( psEntry ) )
	{
		if( psEntry->sd_nType != AFS_SD_TYPE_NAME && psEntry->sd_nNameSize == g_nIndexNameSize && memcmp( psEntry + 1, g_zIndexName, g_nIndexNameSize ) == 0 )
		{
			if( ( ( psEntry->sd_nType == ATTR_TYPE_STRING ) ? e_KeyTypeIndexString : ( int )psEntry->sd_nType ) != nType || psEntry->sd_nDataSize != nSize - 8 || memcmp( SD_DATA( psEntry ), pKey, nSize - 8 ) != 0 )
			{
				fault( "Index '%.*s' has a value for inode %Ld that is not the one the file has\n", g_nIndexNameSize, g_zIndexName, nValue );
			}
			host_free( psInode );
			return;
		}
	}
	if( psInode->ai_sAttribDir.len == 0 )
	{
		fault( "Index '%.*s' has a value for inode %Ld, which has no such attribute\n", g_nIndexNameSize, g_zIndexName, nValue );
	}
	host_free( psInode );
}

/* What a key of a tree's leaf says. */
static void check_entry( Tree_s * psTree, const char *pKey, int nSize, bvalue_t nValue )
{
	int i;

	switch ( psTree->nKind )
	{
	case K_INDEX:
		check_index_key( psTree, pKey, nSize, nValue );
		return;
	case K_ATTR_DIR:
		check_inode( nValue, psTree->nInode, K_ATTR, psTree->nNesting + 1 );
		return;
	case K_INDEX_DIR:
		g_nIndexes++;
		g_nIndexNameSize = nSize;
		memcpy( g_zIndexName, pKey, nSize );
		check_inode( nValue, psTree->nInode, K_INDEX, psTree->nNesting + 1 );
		return;
	case K_DELETED_DIR:
		check_inode( nValue, -1, K_DELETED, psTree->nNesting + 1 );
		return;
	}
	for( i = 0; i < nSize; ++i )
	{
		if( pKey[i] == '/' || pKey[i] == '\0' )
		{
			fault( "Directory %Ld has a name with a '/' or a zero in it\n", psTree->nInode );
			break;
		}
	}
	g_pEntryName = pKey;
	g_nEntryNameSize = nSize;
	check_inode( nValue, psTree->nInode, K_PLAIN, psTree->nNesting + 1 );
}

/* A node at nValue of the tree's data: its block is read into pBlock, and
 * NULL is returned if it is no sound node. A free node holds no keys.
 */
static BNode_s *load_node( Tree_s * psTree, bvalue_t nValue, void *pBlock, bool bFree )
{
	BNode_s *psNode;
	const int16 *pnEnds;
	int nPrev = 0;
	int i;

	if( nValue < B_NODE_SIZE || nValue % B_NODE_SIZE != 0 || nValue / B_NODE_SIZE >= psTree->nNodeCount )
	{
		fault( "The tree of inode %Ld has a node at %Ld, where none can be\n", psTree->nInode, nValue );
		return( NULL );
	}
	if( GET( psTree->pnNodes, nValue / B_NODE_SIZE ) )
	{
		fault( "The tree of inode %Ld reaches its node at %Ld twice\n", psTree->nInode, nValue );
		return( NULL );
	}
	SET( psTree->pnNodes, nValue / B_NODE_SIZE );
	if( nValue / g_nBlockSize >= psTree->psBlocks->nCount || read_block( psTree->psBlocks->pnBlocks[nValue / g_nBlockSize], pBlock ) < 0 )
	{
		fault( "The tree of inode %Ld has a node at %Ld that cannot be read\n", psTree->nInode, nValue );
		return( NULL );
	}
	psNode = ( BNode_s * ) ( ( char * )pBlock + nValue % g_nBlockSize );
	if( bFree || psNode->bn_nKeyCount == FREE_NODE )
	{
		if( bFree && psNode->bn_nKeyCount == FREE_NODE )
		{
			return( psNode );
		}
		fault( "The tree of inode %Ld has a node at %Ld that is %s\n", psTree->nInode, nValue, bFree ? "in the list of free nodes and not free" : "in use and marked free" );
		return( NULL );
	}
	if( psNode->bn_nKeyCount < 0 || psNode->bn_nKeyCount > B_NODE_SIZE || psNode->bn_nTotKeySize < 0 || psNode->bn_nTotKeySize > B_NODE_SIZE || B_HEADER_SIZE + B_TOT_KEY_SIZE( psNode ) > B_NODE_SIZE )
	{
		fault( "The tree of inode %Ld has a node at %Ld with %d keys of %d bytes\n", psTree->nInode, nValue, psNode->bn_nKeyCount, psNode->bn_nTotKeySize );
		return( NULL );
	}
	pnEnds = B_KEY_INDEX_OFFSET_CONST( psNode );
	for( i = 0; i < psNode->bn_nKeyCount; ++i )
	{
		if( pnEnds[i] <= nPrev || pnEnds[i] - nPrev > B_MAX_KEY_SIZE || pnEnds[i] > psNode->bn_nTotKeySize )
		{
			fault( "The tree of inode %Ld has a node at %Ld whose key %d ends at %d\n", psTree->nInode, nValue, i, pnEnds[i] );
			return( NULL );
		}
		nPrev = pnEnds[i];
	}
	if( nPrev != psNode->bn_nTotKeySize )
	{
		fault( "The tree of inode %Ld has a node at %Ld with %d bytes of keys and says %d\n", psTree->nInode, nValue, nPrev, psNode->bn_nTotKeySize );
		return( NULL );
	}
	return( psNode );
}

static void walk_node( Tree_s * psTree, bvalue_t nValue, int nLevel )
{
	void *pBlock = host_alloc( g_nBlockSize );
	BNode_s *psNode;
	const bvalue_t *pnValues;
	int i;

	if( pBlock == NULL || ( psNode = load_node( psTree, nValue, pBlock, false ) ) == NULL )
	{
		host_free( pBlock );
		return;
	}
	pnValues = B_KEY_VALUE_OFFSET_CONST( psNode );
	if( nLevel < psTree->nTreeDepth - 1 )
	{
		for( i = 0; i < psNode->bn_nKeyCount; ++i )
		{
			walk_node( psTree, pnValues[i], nLevel + 1 );
		}
		if( psNode->bn_nOverflow != NULL_VAL )
		{
			walk_node( psTree, psNode->bn_nOverflow, nLevel + 1 );
		}
		else
		{
			fault( "The tree of inode %Ld has a node at %Ld with nothing after its last key\n", psTree->nInode, nValue );
		}
	}
	else
	{
		if( psNode->bn_nLeft != psTree->nPrevLeaf || ( psTree->nPrevLeaf != NULL_VAL && psTree->nPrevRight != nValue ) )
		{
			fault( "The tree of inode %Ld has a leaf at %Ld that is not linked to the one before it\n", psTree->nInode, nValue );
		}
		psTree->nPrevLeaf = nValue;
		psTree->nPrevRight = psNode->bn_nRight;
		for( i = 0; i < psNode->bn_nKeyCount; ++i )
		{
			const void *pKey;
			int nSize;
			int nOrder;

			bt_get_key( psNode, i, &pKey, &nSize );
			if( psTree->bHavePrev )
			{
				nOrder = compare_keys( psTree->nKeyType, psTree->anPrevKey, psTree->nPrevSize, pKey, nSize );
				if( nOrder >= 0 )
				{
					fault( "The tree of inode %Ld has a leaf at %Ld whose key %d is out of order\n", psTree->nInode, nValue, i );
				}
			}
			memcpy( psTree->anPrevKey, pKey, nSize );
			psTree->nPrevSize = nSize;
			psTree->bHavePrev = true;
			check_entry( psTree, pKey, nSize, pnValues[i] );
		}
	}
	host_free( pBlock );
}

/* The tree in the data of a directory or an index. */
static void check_tree( const AfsInode_s * psInode, off_t nInode, int nKind, int nNesting, BlockList_s * psBlocks )
{
	Tree_s *psTree;
	void *pBlock;
	BTree_s *psHeader;
	bvalue_t nFree;
	off_t nLost = 0;
	off_t i;

	if( psInode->ai_sData.ds_nSize == 0 )
	{
		return;		/* nothing was ever put into it */
	}
	psTree = host_alloc( sizeof( Tree_s ) );
	pBlock = host_alloc( g_nBlockSize );
	if( psTree == NULL || pBlock == NULL || psBlocks->nCount == 0 || read_block( psBlocks->pnBlocks[0], pBlock ) < 0 )
	{
		fault( "The tree of inode %Ld cannot be read\n", nInode );
		goto done;
	}
	psHeader = pBlock;
	psTree->nInode = nInode;
	psTree->nKind = nKind;
	psTree->nKeyType = psInode->ai_nIndexType;
	if( ( nKind == K_INDEX ) ? ( ( psInode->ai_nFlags & INF_INDEX ) == 0 || psTree->nKeyType < e_KeyTypeInt32 || psTree->nKeyType > e_KeyTypeIndexString || psTree->nKeyType == e_KeyTypeString ) : ( psTree->nKeyType != e_KeyTypeString ) )
	{
		fault( "The tree of inode %Ld has keys of type %d, which is not what is expected there\n", nInode, psTree->nKeyType );
		goto done;
	}
	psTree->nNesting = nNesting;
	psTree->psBlocks = psBlocks;
	psTree->nNodeCount = psInode->ai_sData.ds_nSize / B_NODE_SIZE;
	psTree->nTreeDepth = psHeader->bt_nTreeDepth;
	psTree->nPrevLeaf = NULL_VAL;
	if( psHeader->bt_nMagic != BTREE_MAGIC || psHeader->bt_nTreeDepth < 1 || psHeader->bt_nTreeDepth > 100 )
	{
		fault( "The tree of inode %Ld starts with %x and is %d deep\n", nInode, psHeader->bt_nMagic, psHeader->bt_nTreeDepth );
		goto done;
	}
	if( psHeader->bt_nLastNode != psInode->ai_sData.ds_nSize )
	{
		fault( "The tree of inode %Ld ends at %Ld and its data at %Ld\n", nInode, psHeader->bt_nLastNode, psInode->ai_sData.ds_nSize );
	}
	psTree->pnNodes = host_alloc( ( psTree->nNodeCount / 32 + 1 ) * 4 );
	if( psTree->pnNodes == NULL )
	{
		goto done;
	}
	nFree = psHeader->bt_nFirstFree;
	walk_node( psTree, psHeader->bt_nRoot, 0 );
	if( psTree->nPrevLeaf != NULL_VAL && psTree->nPrevRight != NULL_VAL )
	{
		fault( "The tree of inode %Ld has a last leaf at %Ld with one after it\n", nInode, psTree->nPrevLeaf );
	}
	while( nFree != NULL_VAL )
	{
		BNode_s *psNode = load_node( psTree, nFree, pBlock, true );

		if( psNode == NULL )
		{
			break;
		}
		nFree = psNode->bn_nRight;
	}
	for( i = 1; i < psTree->nNodeCount; ++i )
	{
		if( GET( psTree->pnNodes, i ) == 0 )
		{
			nLost++;
		}
	}
	if( nLost != 0 )
	{
		fault( "The tree of inode %Ld has %Ld nodes that are neither in it nor free\n", nInode, nLost );
	}
      done:
	if( psTree != NULL )
	{
		host_free( psTree->pnNodes );
	}
	host_free( psTree );
	host_free( pBlock );
}

/*** Inodes ***/

static void check_inode( off_t nInode, off_t nParent, int nKind, int nNesting )
{
	AfsInode_s *psInode;
	AfsSmallData_s *psEntry;
	char *pEnd;
	BlockList_s sBlocks;
	bool bTree;
	bool bNamed = false;
	char zEntryName[B_MAX_KEY_SIZE];
	int nEntryNameSize = 0;
	int nLinks;

	if( nKind == K_PLAIN && g_nEntryNameSize <= B_MAX_KEY_SIZE )
	{
		nEntryNameSize = g_nEntryNameSize;
		memcpy( zEntryName, g_pEntryName, nEntryNameSize );
	}
	if( nNesting > MAX_NESTING )
	{
		fault( "Inode %Ld is more than %d directories deep\n", nInode, MAX_NESTING );
		return;
	}
	if( nInode < 0 || nInode >= g_nNumBlocks )
	{
		fault( "Directory %Ld names inode %Ld, which is not on the volume\n", nParent, nInode );
		return;
	}
	if( GET( g_pnInodes, nInode ) )
	{
		fault( "Inode %Ld has a second name, in directory %Ld\n", nInode, nParent );
		return;
	}
	psInode = host_alloc( g_nBlockSize );
	if( psInode == NULL || read_block( nInode, psInode ) < 0 )
	{
		host_free( psInode );
		return;
	}
	if( psInode->ai_nMagic1 != INODE_MAGIC )
	{
		fault( "Directory %Ld names inode %Ld, and there is no inode there\n", nParent, nInode );
		host_free( psInode );
		return;
	}
	if( mark( nInode, "the inode itself", nInode ) == false )
	{
		host_free( psInode );
		return;
	}
	SET( g_pnInodes, nInode );
	if( run_start( &psInode->ai_sInodeNum ) != nInode || psInode->ai_sInodeNum.len != 1 )
	{
		fault( "Inode %Ld says it is inode %Ld\n", nInode, run_start( &psInode->ai_sInodeNum ) );
	}
	if( psInode->ai_nInodeSize != g_nBlockSize )
	{
		fault( "Inode %Ld says it is %d bytes large\n", nInode, psInode->ai_nInodeSize );
	}
	nLinks = atomic_read( &psInode->ai_nLinkCount );
	if( nLinks < 0 || nLinks > 1 || ( nLinks == 0 ) != ( nKind == K_DELETED ) )
	{
		fault( "Inode %Ld has %d links\n", nInode, nLinks );
	}
	if( nKind == K_PLAIN && ( psInode->ai_sParent.len != 1 || run_start( &psInode->ai_sParent ) != nParent ) )
	{
		fault( "Inode %Ld is in directory %Ld and says it is in %Ld\n", nInode, nParent, run_start( &psInode->ai_sParent ) );
	}
	if( ( S_ISDIR( psInode->ai_nMode ) || S_ISREG( psInode->ai_nMode ) || S_ISLNK( psInode->ai_nMode ) || S_ISFIFO( psInode->ai_nMode ) || S_ISCHR( psInode->ai_nMode ) || S_ISBLK( psInode->ai_nMode ) || S_ISSOCK( psInode->ai_nMode ) ) == 0 )
	{
		fault( "Inode %Ld has mode %o, which is no kind of file\n", nInode, psInode->ai_nMode );
	}
	bTree = S_ISDIR( psInode->ai_nMode );
	if( nKind != K_PLAIN && nKind != K_DELETED && bTree != ( nKind != K_ATTR ) )
	{
		fault( "Inode %Ld has mode %o, which is not what is expected there\n", nInode, psInode->ai_nMode );
		bTree = false;
	}
	if( bTree )
	{
		g_nDirs++;
	}
	else
	{
		g_nFiles++;
	}

	/* small attributes, in the inode's own block after the inode */
	pEnd = ( char * )psInode + g_nBlockSize;
	psEntry = ( AfsSmallData_s * ) ( psInode + 1 );
	while( ( char * )( psEntry + 1 ) <= pEnd && psEntry->sd_nNameSize != 0 )
	{
		if( ( char * )NEXT_SD( psEntry ) > pEnd )
		{
			fault( "Inode %Ld has an attribute that does not end inside it\n", nInode );
			break;
		}
		/* the name the file has in its directory, kept in the inode too */
		if( psEntry->sd_nType == AFS_SD_TYPE_NAME )
		{
			if( bNamed )
			{
				fault( "Inode %Ld has its name in it twice\n", nInode );
			}
			else if( nKind == K_PLAIN && ( psEntry->sd_nDataSize != nEntryNameSize || memcmp( SD_DATA( psEntry ), zEntryName, nEntryNameSize ) != 0 ) )
			{
				fault( "Inode %Ld is named '%.*s' in directory %Ld and says it is named '%.*s'\n", nInode, nEntryNameSize, zEntryName, nParent, ( int )psEntry->sd_nDataSize, SD_DATA( psEntry ) );
			}
			bNamed = true;
		}
		psEntry = NEXT_SD( psEntry );
	}
	if( nKind == K_PLAIN && bNamed == false )
	{
		g_nUnnamed++;
	}

	sBlocks.pnBlocks = NULL;
	check_stream( psInode, nInode, bTree ? &sBlocks : NULL );
	if( psInode->ai_sAttribDir.len == 1 )
	{
		check_inode( run_start( &psInode->ai_sAttribDir ), nInode, K_ATTR_DIR, nNesting + 1 );
	}
	else if( psInode->ai_sAttribDir.len != 0 )
	{
		fault( "Inode %Ld has a directory of attributes of %d blocks\n", nInode, psInode->ai_sAttribDir.len );
	}
	if( bTree )
	{
		if( nKind == K_PLAIN || nKind == K_DELETED )
		{
			nKind = K_TOP;	/* a directory: what it names is K_PLAIN */
		}
		check_tree( psInode, nInode, nKind, nNesting, &sBlocks );
		host_free( sBlocks.pnBlocks );
	}
	host_free( psInode );
}

/*** The volume ***/

static bool check_superblock( void )
{
	AfsSuperBlock_s *psSuper = g_psSuper;
	off_t nSize = host_size( g_nFile ) - g_nBase;
	off_t nRun;
	int i;

	for( g_nSuperPos = 1024; ; g_nSuperPos = 0 )
	{
		if( image_read( g_anSuper, AFS_SUPERBLOCK_SIZE, g_nSuperPos ) < 0 )
		{
			say( "The superblock cannot be read\n" );
			return( false );
		}
		if( psSuper->as_nMagic1 == SUPER_BLOCK_MAGIC1 && psSuper->as_nMagic2 == SUPER_BLOCK_MAGIC2 && psSuper->as_nMagic3 == SUPER_BLOCK_MAGIC3 )
		{
			break;
		}
		if( g_nSuperPos == 0 )
		{
			say( "There is no afs superblock\n" );
			return( false );
		}
	}
	if( psSuper->as_nByteOrder != BO_LITTLE_ENDIAN )
	{
		say( "The volume is not little-endian\n" );
		return( false );
	}
	g_nBlockSize = psSuper->as_nBlockSize;
	g_nNumBlocks = psSuper->as_nNumBlocks;
	if( ( g_nBlockSize != 1024 && g_nBlockSize != 2048 && g_nBlockSize != 4096 && g_nBlockSize != 8192 ) || ( 1 << psSuper->as_nBlockShift ) != g_nBlockSize || psSuper->as_nInodeSize != g_nBlockSize )
	{
		say( "The superblock has blocks of %d bytes (shift %d) and inodes of %d\n", g_nBlockSize, psSuper->as_nBlockShift, psSuper->as_nInodeSize );
		return( false );
	}
	if( g_nNumBlocks <= 0 || g_nNumBlocks > nSize / g_nBlockSize )
	{
		say( "The superblock has %Ld blocks, and the image holds %Ld\n", g_nNumBlocks, nSize / g_nBlockSize );
		return( false );
	}
	if( psSuper->as_nBlockPerGroup != g_nBlockSize * 8 || psSuper->as_nAllocGroupCount <= 0 || ( off_t )psSuper->as_nAllocGroupCount * psSuper->as_nBlockPerGroup < g_nNumBlocks || ( off_t )( psSuper->as_nAllocGroupCount - 1 ) * psSuper->as_nBlockPerGroup >= g_nNumBlocks )
	{
		say( "The superblock has %d groups of %d blocks for %Ld blocks\n", psSuper->as_nAllocGroupCount, psSuper->as_nBlockPerGroup, g_nNumBlocks );
		return( false );
	}
	g_nBitmapStart = ( g_nSuperPos == 0 ) ? 1 : ( ( off_t )psSuper->as_nBootLoaderSize * g_nBlockSize + AFS_SUPERBLOCK_SIZE + 1024 + g_nBlockSize - 1 ) / g_nBlockSize;
	g_nLogFirst = run_start( &psSuper->as_sLogBlock );
	if( psSuper->as_nBootLoaderSize < 0 || g_nBitmapStart + psSuper->as_nAllocGroupCount > g_nLogFirst )
	{
		say( "The superblock has the bitmap at %Ld and the journal at %Ld\n", g_nBitmapStart, g_nLogFirst );
		return( false );
	}
	if( psSuper->as_nLogSize <= 0 || psSuper->as_sLogBlock.len != psSuper->as_nLogSize || g_nLogFirst + psSuper->as_nLogSize > g_nNumBlocks || psSuper->as_nValidLogBlocks < 0 || psSuper->as_nValidLogBlocks > psSuper->as_nLogSize )
	{
		say( "The superblock has a journal of %d blocks (run of %d) at %Ld, %d of them in use\n", psSuper->as_nLogSize, psSuper->as_sLogBlock.len, g_nLogFirst, psSuper->as_nValidLogBlocks );
		return( false );
	}
	if( psSuper->as_nLogStart < g_nLogFirst || psSuper->as_nLogStart >= g_nLogFirst + psSuper->as_nLogSize )
	{
		say( "The superblock has the journal's entries start at %Ld, outside the journal (%Ld to %Ld)\n", psSuper->as_nLogStart, g_nLogFirst, g_nLogFirst + psSuper->as_nLogSize - 1 );
		return( false );
	}
	if( psSuper->as_nValidLogBlocks == 0 && psSuper->as_nLogStart != g_nLogFirst )
	{
		/* So it is while the system runs, and so a power cut leaves
		 * it. On a volume that was unmounted it is what a driver
		 * left that took the journal to start where its entries did
		 * (afs_mount() until 2026-12), and that then wrote the
		 * journal over the blocks after it.
		 */
		say( "The journal is empty and its entries start at %Ld, not at its first block %Ld\n", psSuper->as_nLogStart, g_nLogFirst );
		g_bLogMoved = true;
	}
	for( i = 0; i < 3; ++i )
	{
		const BlockRun_s *psRun = ( i == 0 ) ? &psSuper->as_sRootDir : ( i == 1 ) ? &psSuper->as_sDeletedFiles : &psSuper->as_sIndexDir;

		nRun = run_start( psRun );
		if( psRun->len != 1 || nRun < g_nLogFirst + psSuper->as_nLogSize || nRun >= g_nNumBlocks )
		{
			say( "The superblock has one of its three directories at block %Ld\n", nRun );
			return( false );
		}
	}
	return( true );
}

/* Reads the journal's entries as mounting would write them back. */
static bool read_journal( void )
{
	AfsSuperBlock_s *psSuper = g_psSuper;
	const off_t nLogEnd = g_nLogFirst + psSuper->as_nLogSize - 1;
	off_t nLogBlock = psSuper->as_nLogStart;
	int nValid = psSuper->as_nValidLogBlocks;
	off_t *pnIndex;
	int i;

	if( nValid == 0 )
	{
		return( true );
	}
	say( "The volume was not unmounted: its journal has %d blocks\n", nValid );
	pnIndex = host_alloc( g_nBlockSize );
	g_pasReplay = host_alloc( ( nValid + 1 ) * sizeof( Replay_s ) );
	if( pnIndex == NULL || g_pasReplay == NULL )
	{
		return( false );
	}
	while( nValid > 0 )
	{
		if( image_read( pnIndex, g_nBlockSize, nLogBlock * g_nBlockSize ) < 0 )
		{
			say( "The journal cannot be read\n" );
			return( false );
		}
		nValid--;
		if( ++nLogBlock > nLogEnd )
		{
			nLogBlock = g_nLogFirst;
		}
		for( i = 0; i < INDEX_ENTRIES && pnIndex[i] != 0 && nValid > 0; ++i )
		{
			if( pnIndex[i] < 0 || pnIndex[i] >= g_nNumBlocks || ( pnIndex[i] >= g_nLogFirst && pnIndex[i] <= nLogEnd ) )
			{
				say( "The journal has an entry for block %Ld\n", pnIndex[i] );
				return( false );
			}
			g_pasReplay[g_nReplayCount].nTarget = pnIndex[i];
			g_pasReplay[g_nReplayCount++].nSource = nLogBlock;
			nValid--;
			if( ++nLogBlock > nLogEnd )
			{
				nLogBlock = g_nLogFirst;
			}
		}
	}
	host_free( pnIndex );
	return( true );
}

/* 0: the volume is sound. 1: the bitmap or the count of used blocks was
 * wrong, or the journal had entries or is said to start where it does
 * not, and with bRepair that is put right.
 * 4: something else is wrong, and nothing was changed. 8: the volume
 * could not be checked. The volume starts nBase bytes into the image.
 * *pbUnnamed: files are without their name in the inode. *pbIndexes: the
 * volume has indexes. afsh_fill() is for those.
 */
int afsh_check( const char *pzImage, long long nBase, int bRepair, int *pbUnnamed, int *pbIndexes )
{
	AfsSuperBlock_s *psSuper = g_psSuper;
	uint32 *pnBitmap = NULL;
	off_t nUsed = 0;
	off_t nNotMarked = 0;
	off_t nNotUsed = 0;
	off_t nBits;
	off_t i;
	int nResult = 8;

	g_nFile = host_open( pzImage, bRepair );
	g_nBase = nBase;
	if( g_nFile < 0 )
	{
		say( "%s cannot be opened\n", pzImage );
		return( 8 );
	}
	if( check_superblock() == false || read_journal() == false )
	{
		goto done;
	}
	nBits = ( off_t )psSuper->as_nAllocGroupCount * psSuper->as_nBlockPerGroup;
	g_pnSeen = host_alloc( nBits / 8 );
	g_pnInodes = host_alloc( nBits / 8 );
	pnBitmap = host_alloc( nBits / 8 );
	if( g_pnSeen == NULL || g_pnInodes == NULL || pnBitmap == NULL )
	{
		say( "No memory for %Ld blocks\n", g_nNumBlocks );
		goto done;
	}
	/* what is not a file: all up to the end of the journal */
	for( i = 0; i < g_nLogFirst + psSuper->as_nLogSize; ++i )
	{
		SET( g_pnSeen, i );
	}
	check_inode( run_start( &psSuper->as_sRootDir ), -1, K_TOP, 0 );
	check_inode( run_start( &psSuper->as_sDeletedFiles ), -1, K_DELETED_DIR, 0 );
	/* last: an index names files */
	check_inode( run_start( &psSuper->as_sIndexDir ), -1, K_INDEX_DIR, 0 );

	for( i = 0; i < psSuper->as_nAllocGroupCount; ++i )
	{
		if( read_block( g_nBitmapStart + i, ( char * )pnBitmap + i * g_nBlockSize ) < 0 )
		{
			goto done;
		}
	}
	for( i = 0; i < g_nNumBlocks; ++i )
	{
		if( GET( g_pnSeen, i ) )
		{
			nUsed++;
			if( GET( pnBitmap, i ) == 0 && nNotMarked++ < 5 )
			{
				say( "Block %Ld is in use and the bitmap has it free\n", i );
			}
		}
		else if( GET( pnBitmap, i ) )
		{
			nNotUsed++;
		}
	}
	/* the bits after the last block are set */
	for( i = g_nNumBlocks; i < nBits; ++i )
	{
		if( GET( pnBitmap, i ) == 0 )
		{
			nNotUsed++;
		}
		SET( g_pnSeen, i );
	}
	if( nNotMarked != 0 )
	{
		say( "%Ld blocks are in use and the bitmap has them free\n", nNotMarked );
	}
	if( nNotUsed != 0 )
	{
		say( "%Ld blocks are not in use and the bitmap has them taken\n", nNotUsed );
	}
	if( psSuper->as_nUsedBlocks != nUsed )
	{
		say( "The superblock counts %Ld used blocks, and %Ld are in use\n", psSuper->as_nUsedBlocks, nUsed );
	}
	if( g_nFaults > MAX_SHOWN )
	{
		say( "... and %d more\n", g_nFaults - MAX_SHOWN );
	}
	say( "%Ld files, %Ld directories, %Ld of %Ld blocks in use\n", g_nFiles, g_nDirs, nUsed, g_nNumBlocks );
	if( g_nIndexKeys != 0 )
	{
		say( "%Ld values in the indexes\n", g_nIndexKeys );
	}
	if( g_nUnnamed != 0 )
	{
		say( "%Ld of them do not have their name in the inode\n", g_nUnnamed );
	}
	if( g_nFaults != 0 )
	{
		nResult = 4;
		goto done;
	}
	nResult = ( nNotMarked != 0 || nNotUsed != 0 || psSuper->as_nUsedBlocks != nUsed || g_nReplayCount != 0 || psSuper->as_nValidLogBlocks != 0 || g_bLogMoved ) ? 1 : 0;
	if( nResult == 1 && bRepair )
	{
		void *pBlock = host_alloc( g_nBlockSize );
		int j;

		nResult = 8;
		if( pBlock == NULL )
		{
			goto done;
		}
		/* the journal, in its order, then the bitmap, and last the
		 * superblock that says the journal is empty
		 */
		for( j = 0; j < g_nReplayCount; ++j )
		{
			if( image_read( pBlock, g_nBlockSize, g_pasReplay[j].nSource * g_nBlockSize ) < 0 || image_write( pBlock, g_nBlockSize, g_pasReplay[j].nTarget * g_nBlockSize ) < 0 )
			{
				say( "The journal cannot be written back\n" );
				goto done;
			}
		}
		host_free( pBlock );
		if( image_write( g_pnSeen, nBits / 8, g_nBitmapStart * g_nBlockSize ) < 0 )
		{
			say( "The bitmap cannot be written\n" );
			goto done;
		}
		psSuper->as_nUsedBlocks = nUsed;
		psSuper->as_nValidLogBlocks = 0;
		psSuper->as_nLogStart = g_nLogFirst;
		if( image_write( g_anSuper, AFS_SUPERBLOCK_SIZE, g_nSuperPos ) < 0 )
		{
			say( "The superblock cannot be written\n" );
			goto done;
		}
		say( "Repaired\n" );
		nResult = 1;
	}
      done:
	*pbUnnamed = g_nUnnamed != 0;
	*pbIndexes = g_nIndexes != 0;
	host_close( g_nFile );
	return( nResult );
}
