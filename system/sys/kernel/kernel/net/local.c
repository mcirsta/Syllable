/*
 *  The Syllable kernel
 *  Local sockets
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
 * Sockets of the family AF_UNIX: connections between programs on this
 * machine, as streams (SOCK_STREAM) or as datagrams (SOCK_DGRAM).
 *
 * A socket that others reach has a name: a path, or, as in Linux, bytes that
 * start with a zero and are no path ("abstract"). bind() to a path makes
 * a node of the type socket in the file system, which must be able to
 * hold one (tmpfs is). The node is only the name: connect() finds the
 * socket by the device and inode number of the node. Removing the node
 * is left to the program.
 *
 * Each end of a connection has a buffer for what it has not yet read;
 * the other end writes into it.
 *
 * A datagram socket has a list of the datagrams it has not yet read.
 * connect() gives it the socket that it sends to, and from then on it
 * receives from that one only.
 *
 * Open files can be sent along with data (SCM_RIGHTS). While they are on
 * their way the socket holds them; the receiver gets a file descriptor
 * for each with the first byte of the data they were sent with.
 */

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/socket.h>
#include <kernel/net.h>
#include <kernel/semaphore.h>
#include <kernel/stdlib.h>
#include <kernel/string.h>
#include <kernel/malloc.h>
#include <kernel/filesystem.h>
#include <kernel/threads.h>
#include <kernel/signal.h>
#include <kernel/stat.h>
#include <posix/errno.h>
#include <posix/fcntl.h>
#include <posix/ioctls.h>
#include <macros.h>

#include <inc/scheduler.h>

uid_t sys_geteuid( void );
gid_t sys_getegid( void );
int sys_close( int nFile );

enum
{
	LOCAL_PATH_MAX = 108,		/* the room for a name in an address */
	LOCAL_BUFFER_SIZE = 16384,	/* what an end holds unread; the most a datagram holds */
	LOCAL_GRAM_MAX = 32,		/* the datagrams a socket holds unread */
	LOCAL_BACKLOG_MAX = 128,
	LOCAL_FILES_MAX = 253		/* the open files one message carries, as in Linux */
};

struct sockaddr_un
{
	uint16 sun_family;
	char sun_path[LOCAL_PATH_MAX];
};

/* What SO_PEERCRED gives. */
typedef struct
{
	int lc_nProcess;
	int lc_nUser;
	int lc_nGroup;
} LocalCred_s;

/* A name: a path, or bytes that start with a zero. No bytes is no name. */
typedef struct
{
	int ln_nSize;
	char ln_acBytes[LOCAL_PATH_MAX + 1];
} LocalName_s;

/* Open files on their way from one socket to another. */
typedef struct _LocalFiles LocalFiles_s;
struct _LocalFiles
{
	LocalFiles_s *lf_psNext;
	uint32 lf_nPosition;		/* in a stream: where the data they came with starts */
	int lf_nCount;
	File_s *lf_apsFiles[];
};

typedef struct _LocalGram LocalGram_s;
struct _LocalGram
{
	LocalGram_s *lg_psNext;
	LocalFiles_s *lg_psFiles;	/* what came with it, or NULL */
	LocalName_s lg_sFrom;		/* the name the sender had */
	int lg_nSize;
	uint8 lg_anData[];
};

typedef struct _LocalEnd LocalEnd_s;
struct _LocalEnd
{
	LocalEnd_s *le_psNextBound;	/* in the list of the sockets with a name */
	LocalEnd_s *le_psNextGramEnd;	/* in the list of the datagram sockets */
	LocalEnd_s *le_psPeer;		/* the other end; NULL once it is closed */
	bool le_bDatagram;
	bool le_bPeerGone;		/* of a datagram socket: the one it sent to was closed */
	LocalGram_s *le_psFirstGram;	/* datagrams not yet read; le_nCount is their bytes */
	int le_nGrams;
	LocalEnd_s *le_psFirstWaiting;	/* of a listener: connections not yet accepted */
	LocalEnd_s *le_psNextWaiting;
	int le_nWaiting;
	int le_nBacklog;
	bool le_bBound;
	bool le_bListening;
	bool le_bConnected;		/* stays true when the other end closes */
	bool le_bNonBlock;
	bool le_bReadShut;
	bool le_bWriteShut;

	LocalName_s le_sName;
	dev_t le_nDevice;		/* the node of a path name */
	ino_t le_nInode;
	LocalName_s le_sPeerName;
	LocalCred_s le_sCred;		/* of a listener: who listens */
	LocalCred_s le_sPeerCred;

	uint8 *le_pBuffer;		/* what was written to this end and not yet read */
	int le_nStart;
	int le_nCount;
	uint32 le_nReadPosition;	/* the bytes read from the buffer so far */
	LocalFiles_s *le_psFirstFiles;	/* of a stream: files not yet received, in order */

	sem_id le_hReadQueue;		/* who waits to read, or to accept */
	sem_id le_hWriteQueue;		/* who waits for room in the other end's buffer */
	SelectRequest_s *le_psFirstReadSelReq;
	SelectRequest_s *le_psFirstWriteSelReq;
};

static sem_id g_hLocalLock = -1;	/* all local sockets */
static LocalEnd_s *g_psFirstBound = NULL;
static LocalEnd_s *g_psFirstGramEnd = NULL;
static SocketOps_s g_sLocalOperations;
static SocketOps_s g_sLocalGramOperations;
static LocalFiles_s *g_psDroppedFiles = NULL;	/* files nobody will receive, to be closed */

/** Lets go of files from nFirst on, and frees the list. Not with g_hLocalLock held. */
static void local_put_files( LocalFiles_s *psFiles, int nFirst )
{
	int i;

	for ( i = nFirst; i < psFiles->lf_nCount; ++i )
	{
		put_fd( psFiles->lf_apsFiles[i] );
	}
	kfree( psFiles );
}

/**
 * Files that will not be received any more. Closing one may close a
 * local socket, which takes g_hLocalLock: they are kept for
 * local_release_dropped(). g_hLocalLock is held.
 */
static void local_drop_files( LocalFiles_s *psFiles )
{
	if ( psFiles != NULL )
	{
		psFiles->lf_psNext = g_psDroppedFiles;
		g_psDroppedFiles = psFiles;
	}
}

/** Closes what local_drop_files() kept. Called without g_hLocalLock. */
static void local_release_dropped( void )
{
	for ( ;; )
	{
		LocalFiles_s *psFiles;

		LOCK( g_hLocalLock );
		psFiles = g_psDroppedFiles;
		if ( psFiles != NULL )
		{
			g_psDroppedFiles = psFiles->lf_psNext;
		}
		UNLOCK( g_hLocalLock );
		if ( psFiles == NULL )
		{
			break;
		}
		local_put_files( psFiles, 0 );
	}
}

/**
 * Takes the open files out of what was sent along with a message, and
 * holds each of them. Nothing else can be sent along.
 */
static int local_get_files( const struct msghdr *psMsg, LocalFiles_s **ppsFiles )
{
	LocalFiles_s *psFiles = NULL;
	int nCount = 0;
	int nPass;

	*ppsFiles = NULL;
	if ( psMsg->msg_control == NULL || psMsg->msg_controllen == 0 )
	{
		return ( 0 );
	}
	/* count them, then take them */
	for ( nPass = 0; nPass < 2; ++nPass )
	{
		const uint8 *pControl = psMsg->msg_control;
		size_t nLeft = psMsg->msg_controllen;

		while ( nLeft >= sizeof( struct cmsghdr ) )
		{
			const struct cmsghdr *psHeader = ( const struct cmsghdr * )pControl;
			const int *pnFiles = CMSG_DATA( psHeader );
			int nFiles;
			int i;

			if ( psHeader->cmsg_len < CMSG_LEN( 0 ) || psHeader->cmsg_len > nLeft || psHeader->cmsg_level != SOL_SOCKET || psHeader->cmsg_type != SCM_RIGHTS )
			{
				return ( -EINVAL );
			}
			nFiles = ( psHeader->cmsg_len - CMSG_LEN( 0 ) ) / sizeof( int );
			if ( nPass == 0 )
			{
				nCount += nFiles;
			}
			for ( i = 0; nPass == 1 && i < nFiles; ++i )
			{
				File_s *psFile = get_fd( false, pnFiles[i] );

				if ( psFile == NULL )
				{
					local_put_files( psFiles, 0 );
					return ( -EBADF );
				}
				psFiles->lf_apsFiles[psFiles->lf_nCount++] = psFile;
			}
			if ( CMSG_ALIGN( psHeader->cmsg_len ) >= nLeft )
			{
				break;
			}
			pControl += CMSG_ALIGN( psHeader->cmsg_len );
			nLeft -= CMSG_ALIGN( psHeader->cmsg_len );
		}
		if ( nPass == 0 )
		{
			if ( nCount == 0 )
			{
				return ( 0 );
			}
			if ( nCount > LOCAL_FILES_MAX )
			{
				return ( -EINVAL );
			}
			psFiles = kmalloc( sizeof( LocalFiles_s ) + nCount * sizeof( File_s * ), MEMF_KERNEL | MEMF_CLEAR );
			if ( psFiles == NULL )
			{
				return ( -ENOMEM );
			}
		}
	}
	*ppsFiles = psFiles;
	return ( 0 );
}

/**
 * Gives the receiver a file descriptor for each of the files, as far as
 * there is room to tell their numbers; the rest are let go, and
 * MSG_CTRUNC says so. psFiles may be NULL. Not with g_hLocalLock held.
 */
static void local_give_files( struct msghdr *psMsg, LocalFiles_s *psFiles, int nFlags )
{
	struct cmsghdr *psHeader = psMsg->msg_control;
	int nRoom = 0;
	int nGiven = 0;

	if ( psFiles == NULL )
	{
		psMsg->msg_controllen = 0;
		return;
	}
	if ( psHeader != NULL && psMsg->msg_controllen >= CMSG_LEN( 0 ) )
	{
		nRoom = ( psMsg->msg_controllen - CMSG_LEN( 0 ) ) / sizeof( int );
	}
	for ( ; nGiven < psFiles->lf_nCount && nGiven < nRoom; ++nGiven )
	{
		int nFile = new_fd( false, -1, 0, psFiles->lf_apsFiles[nGiven], ( nFlags & MSG_CMSG_CLOEXEC ) != 0 );

		if ( nFile < 0 )
		{
			break;
		}
		( ( int * )CMSG_DATA( psHeader ) )[nGiven] = nFile;
		put_fd( psFiles->lf_apsFiles[nGiven] );
	}
	if ( nGiven < psFiles->lf_nCount )
	{
		psMsg->msg_flags |= MSG_CTRUNC;
	}
	if ( nGiven > 0 )
	{
		psHeader->cmsg_len = CMSG_LEN( nGiven * sizeof( int ) );
		psHeader->cmsg_level = SOL_SOCKET;
		psHeader->cmsg_type = SCM_RIGHTS;
		psMsg->msg_controllen = min( psMsg->msg_controllen, CMSG_SPACE( nGiven * sizeof( int ) ) );
	}
	else
	{
		psMsg->msg_controllen = 0;
	}
	local_put_files( psFiles, nGiven );
}

/** Frees an end. Open files it held go to local_drop_files(). */
static void local_free_end( LocalEnd_s *psEnd )
{
	while ( psEnd->le_psFirstGram != NULL )
	{
		LocalGram_s *psGram = psEnd->le_psFirstGram;

		psEnd->le_psFirstGram = psGram->lg_psNext;
		local_drop_files( psGram->lg_psFiles );
		kfree( psGram );
	}
	while ( psEnd->le_psFirstFiles != NULL )
	{
		LocalFiles_s *psFiles = psEnd->le_psFirstFiles;

		psEnd->le_psFirstFiles = psFiles->lf_psNext;
		local_drop_files( psFiles );
	}
	if ( psEnd->le_hReadQueue >= 0 )
	{
		delete_semaphore( psEnd->le_hReadQueue );
	}
	if ( psEnd->le_hWriteQueue >= 0 )
	{
		delete_semaphore( psEnd->le_hWriteQueue );
	}
	if ( psEnd->le_pBuffer != NULL )
	{
		kfree( psEnd->le_pBuffer );
	}
	kfree( psEnd );
}

static LocalEnd_s *local_alloc_end( bool bBuffer )
{
	LocalEnd_s *psEnd = kmalloc( sizeof( LocalEnd_s ), MEMF_KERNEL | MEMF_CLEAR );

	if ( psEnd == NULL )
	{
		return ( NULL );
	}
	psEnd->le_hReadQueue = create_semaphore( "local_read_queue", 0, 0 );
	psEnd->le_hWriteQueue = create_semaphore( "local_write_queue", 0, 0 );
	if ( bBuffer )
	{
		psEnd->le_pBuffer = kmalloc( LOCAL_BUFFER_SIZE, MEMF_KERNEL );
	}
	if ( psEnd->le_hReadQueue < 0 || psEnd->le_hWriteQueue < 0 || ( bBuffer && psEnd->le_pBuffer == NULL ) )
	{
		local_free_end( psEnd );
		return ( NULL );
	}
	return ( psEnd );
}

static void local_get_cred( LocalCred_s *psCred )
{
	/* the process id that getpid() of the Linux-shaped calls gives */
	psCred->lc_nProcess = CURRENT_PROC->pr_hFirstThread;
	psCred->lc_nUser = sys_geteuid();
	psCred->lc_nGroup = sys_getegid();
}

static void local_wake( sem_id hQueue, SelectRequest_s *psReq )
{
	wakeup_sem( hQueue, false );
	for ( ; psReq != NULL; psReq = psReq->sr_psNext )
	{
		psReq->sr_bReady = true;
		UNLOCK( psReq->sr_hSema );
	}
}

static void local_wake_readers( LocalEnd_s *psEnd )
{
	local_wake( psEnd->le_hReadQueue, psEnd->le_psFirstReadSelReq );
}

static void local_wake_writers( LocalEnd_s *psEnd )
{
	local_wake( psEnd->le_hWriteQueue, psEnd->le_psFirstWriteSelReq );
}

/** No room for one more datagram. */
static bool local_gram_full( LocalEnd_s *psEnd )
{
	return ( psEnd->le_nGrams >= LOCAL_GRAM_MAX || psEnd->le_nCount >= LOCAL_BUFFER_SIZE );
}

static bool local_can_read( LocalEnd_s *psEnd )
{
	if ( psEnd->le_bDatagram )
	{
		return ( psEnd->le_nGrams > 0 || psEnd->le_bReadShut );
	}
	if ( psEnd->le_bListening )
	{
		return ( psEnd->le_nWaiting > 0 );
	}
	/* the end of the data is something to read too */
	return ( psEnd->le_bConnected && ( psEnd->le_nCount > 0 || psEnd->le_bReadShut || psEnd->le_psPeer == NULL || psEnd->le_psPeer->le_bWriteShut ) );
}

static bool local_can_write( LocalEnd_s *psEnd )
{
	if ( psEnd->le_bDatagram )
	{
		return ( psEnd->le_psPeer == NULL || local_gram_full( psEnd->le_psPeer ) == false );
	}
	/* a write that will fail does not wait either */
	return ( psEnd->le_bConnected && ( psEnd->le_bWriteShut || psEnd->le_psPeer == NULL || psEnd->le_psPeer->le_bReadShut || psEnd->le_psPeer->le_nCount < LOCAL_BUFFER_SIZE ) );
}

/** Takes the name out of an address. */
static int local_get_name( const struct sockaddr *psAddress, int nSize, LocalName_s *psName )
{
	const struct sockaddr_un *psLocal = ( const struct sockaddr_un * )psAddress;
	int nNameSize = nSize - ( int )sizeof( psLocal->sun_family );

	if ( nNameSize < 1 || nNameSize > LOCAL_PATH_MAX || psLocal->sun_family != AF_UNIX )
	{
		return ( -EINVAL );
	}
	if ( psLocal->sun_path[0] != '\0' )
	{
		/* a path ends at its first zero, or where the address ends */
		int i;

		for ( i = 0; i < nNameSize && psLocal->sun_path[i] != '\0'; ++i )
			/* EMPTY */ ;
		nNameSize = i;
	}
	memset( psName, 0, sizeof( *psName ) );
	psName->ln_nSize = nNameSize;
	memcpy( psName->ln_acBytes, psLocal->sun_path, nNameSize );
	return ( 0 );
}

/** Gives a name as an address. A socket without a name has the family only. */
static void local_put_name( const LocalName_s *psName, struct sockaddr *psAddress, int *pnSize )
{
	struct sockaddr_un sLocal;
	int nSize = sizeof( sLocal.sun_family ) + psName->ln_nSize;

	memset( &sLocal, 0, sizeof( sLocal ) );
	sLocal.sun_family = AF_UNIX;
	memcpy( sLocal.sun_path, psName->ln_acBytes, psName->ln_nSize );
	if ( psName->ln_nSize > 0 && psName->ln_nSize < LOCAL_PATH_MAX && psName->ln_acBytes[0] != '\0' )
	{
		++nSize;	/* the zero that ends a path */
	}
	memcpy( psAddress, &sLocal, min( *pnSize, nSize ) );
	*pnSize = nSize;
}

/** Finds the socket with a name. g_hLocalLock is held. */
static LocalEnd_s *local_find_bound( const LocalName_s *psName, dev_t nDevice, ino_t nInode )
{
	LocalEnd_s *psEnd;

	for ( psEnd = g_psFirstBound; psEnd != NULL; psEnd = psEnd->le_psNextBound )
	{
		if ( psName->ln_acBytes[0] != '\0' )
		{
			if ( psEnd->le_sName.ln_acBytes[0] != '\0' && psEnd->le_nDevice == nDevice && psEnd->le_nInode == nInode )
			{
				break;
			}
		}
		else if ( psEnd->le_sName.ln_nSize == psName->ln_nSize && memcmp( psEnd->le_sName.ln_acBytes, psName->ln_acBytes, psName->ln_nSize ) == 0 )
		{
			break;
		}
	}
	return ( psEnd );
}

/** Takes a socket out of the list of names. g_hLocalLock is held. */
static void local_unbind( LocalEnd_s *psEnd )
{
	LocalEnd_s **ppsTmp;

	for ( ppsTmp = &g_psFirstBound; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->le_psNextBound )
	{
		if ( *ppsTmp == psEnd )
		{
			*ppsTmp = psEnd->le_psNextBound;
			break;
		}
	}
	psEnd->le_bBound = false;
}

static int local_bind( Socket_s *psSocket, const struct sockaddr *psAddress, int nAddressSize )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalEnd_s *psOther;
	LocalName_s sName;
	struct stat sStat;
	int nError = local_get_name( psAddress, nAddressSize, &sName );

	if ( nError < 0 )
	{
		return ( nError );
	}
	memset( &sStat, 0, sizeof( sStat ) );
	if ( sName.ln_acBytes[0] != '\0' )
	{
		nError = mknod( sName.ln_acBytes, S_IFSOCK | 0777, 0 );
		if ( nError >= 0 )
		{
			nError = stat( sName.ln_acBytes, &sStat );
		}
		if ( nError < 0 )
		{
			return ( ( nError == -EEXIST ) ? -EADDRINUSE : nError );
		}
	}

	LOCK( g_hLocalLock );
	psOther = local_find_bound( &sName, sStat.st_dev, sStat.st_ino );
	if ( psEnd->le_bBound || psEnd->le_bConnected )
	{
		nError = -EINVAL;
	}
	else if ( psOther != NULL && sName.ln_acBytes[0] == '\0' )
	{
		nError = -EADDRINUSE;
	}
	else
	{
		if ( psOther != NULL )
		{
			/* its node was removed, and the file system gave the number to the new one */
			local_unbind( psOther );
		}
		psEnd->le_sName = sName;
		psEnd->le_nDevice = sStat.st_dev;
		psEnd->le_nInode = sStat.st_ino;
		psEnd->le_bBound = true;
		psEnd->le_psNextBound = g_psFirstBound;
		g_psFirstBound = psEnd;
		nError = 0;
	}
	UNLOCK( g_hLocalLock );
	return ( nError );
}

static int local_listen( Socket_s *psSocket, int nBacklog )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	int nError = 0;

	LOCK( g_hLocalLock );
	if ( psEnd->le_bBound == false || psEnd->le_bConnected )
	{
		nError = -EINVAL;
	}
	else
	{
		psEnd->le_bListening = true;
		psEnd->le_nBacklog = ( nBacklog < 1 ) ? 1 : min( nBacklog, LOCAL_BACKLOG_MAX );
		local_get_cred( &psEnd->le_sCred );
	}
	UNLOCK( g_hLocalLock );
	return ( nError );
}

/** Makes two ends each other's. g_hLocalLock is held. */
static void local_join( LocalEnd_s *psFirst, LocalEnd_s *psSecond )
{
	psFirst->le_psPeer = psSecond;
	psSecond->le_psPeer = psFirst;
	psFirst->le_bConnected = true;
	psSecond->le_bConnected = true;
}

/**
 * connect() does not wait for accept(): the end that accept() will give
 * is made here, and data can be sent to it at once. When more connections
 * wait than listen() allowed, the answer is EAGAIN.
 */
static int local_connect( Socket_s *psSocket, const struct sockaddr *psAddress, int nAddressSize )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalEnd_s *psListener;
	LocalEnd_s *psNew;
	LocalEnd_s **ppsTmp;
	LocalName_s sName;
	struct stat sStat;
	uint8 *pBuffer;
	int nError = local_get_name( psAddress, nAddressSize, &sName );

	if ( nError < 0 )
	{
		return ( nError );
	}
	memset( &sStat, 0, sizeof( sStat ) );
	if ( sName.ln_acBytes[0] != '\0' )
	{
		nError = stat( sName.ln_acBytes, &sStat );
		if ( nError < 0 )
		{
			return ( nError );
		}
		if ( S_ISSOCK( sStat.st_mode ) == false )
		{
			return ( -ECONNREFUSED );
		}
		nError = check_path( sName.ln_acBytes, MAY_WRITE );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	psNew = local_alloc_end( true );
	pBuffer = kmalloc( LOCAL_BUFFER_SIZE, MEMF_KERNEL );
	if ( psNew == NULL || pBuffer == NULL )
	{
		nError = -ENOMEM;
		goto error;
	}

	LOCK( g_hLocalLock );
	psListener = local_find_bound( &sName, sStat.st_dev, sStat.st_ino );
	if ( psEnd->le_bConnected )
	{
		nError = -EISCONN;
	}
	else if ( psEnd->le_bListening )
	{
		nError = -EINVAL;
	}
	else if ( psListener != NULL && psListener->le_bDatagram )
	{
		nError = -EPROTOTYPE;
	}
	else if ( psListener == NULL || psListener->le_bListening == false )
	{
		nError = -ECONNREFUSED;
	}
	else if ( psListener->le_nWaiting >= psListener->le_nBacklog )
	{
		nError = -EAGAIN;
	}
	if ( nError < 0 )
	{
		UNLOCK( g_hLocalLock );
		goto error;
	}
	psEnd->le_pBuffer = pBuffer;
	local_join( psEnd, psNew );
	psNew->le_sName = psListener->le_sName;
	psNew->le_sPeerName = psEnd->le_sName;
	psEnd->le_sPeerName = psListener->le_sName;
	local_get_cred( &psEnd->le_sCred );
	psNew->le_sPeerCred = psEnd->le_sCred;
	psNew->le_sCred = psListener->le_sCred;
	psEnd->le_sPeerCred = psListener->le_sCred;

	for ( ppsTmp = &psListener->le_psFirstWaiting; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->le_psNextWaiting )
		/* EMPTY */ ;
	*ppsTmp = psNew;
	psListener->le_nWaiting++;
	local_wake_readers( psListener );
	UNLOCK( g_hLocalLock );
	return ( 0 );
      error:
	if ( psNew != NULL )
	{
		local_free_end( psNew );
	}
	if ( pBuffer != NULL )
	{
		kfree( pBuffer );
	}
	return ( nError );
}

/**
 * Ends one end: the other, if any, learns it. g_hLocalLock is held.
 */
static void local_drop_end( LocalEnd_s *psEnd )
{
	if ( psEnd->le_psPeer != NULL )
	{
		psEnd->le_psPeer->le_psPeer = NULL;
		local_wake_readers( psEnd->le_psPeer );
		local_wake_writers( psEnd->le_psPeer );
	}
	local_free_end( psEnd );
}

static int local_accept( Socket_s *psSocket, struct sockaddr *psAddress, int *pnSize )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalEnd_s *psNew;
	Socket_s *psNewSocket;
	int nFile;
	int nError;

	for ( ;; )
	{
		LOCK( g_hLocalLock );
		if ( psEnd->le_bListening == false )
		{
			UNLOCK( g_hLocalLock );
			return ( -EINVAL );
		}
		if ( psEnd->le_psFirstWaiting != NULL )
		{
			break;
		}
		if ( psEnd->le_bNonBlock )
		{
			UNLOCK( g_hLocalLock );
			return ( -EWOULDBLOCK );
		}
		nError = unlock_and_suspend( psEnd->le_hReadQueue, g_hLocalLock );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	psNew = psEnd->le_psFirstWaiting;
	psEnd->le_psFirstWaiting = psNew->le_psNextWaiting;
	psNew->le_psNextWaiting = NULL;
	psEnd->le_nWaiting--;
	UNLOCK( g_hLocalLock );

	nFile = create_socket( false, AF_UNIX, SOCK_STREAM, 0, false, &psNewSocket );
	if ( nFile < 0 )
	{
		LOCK( g_hLocalLock );
		local_drop_end( psNew );
		UNLOCK( g_hLocalLock );
		local_release_dropped();
		return ( nFile );
	}
	psNewSocket->sk_psOps = &g_sLocalOperations;
	psNewSocket->sk_pData = psNew;
	if ( psAddress != NULL && pnSize != NULL )
	{
		local_put_name( &psNew->le_sPeerName, psAddress, pnSize );
	}
	return ( nFile );
}

static ssize_t local_recvmsg( Socket_s *psSocket, struct msghdr *psMsg, int nFlags )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalFiles_s *psFiles;
	int nSize = 0;
	int nStart;
	int nLeft;
	int nError;
	int i;

	for ( ;; )
	{
		LOCK( g_hLocalLock );
		if ( psEnd->le_bConnected == false )
		{
			UNLOCK( g_hLocalLock );
			return ( psEnd->le_bListening ? -EINVAL : -ENOTCONN );
		}
		if ( psEnd->le_nCount > 0 )
		{
			break;
		}
		if ( local_can_read( psEnd ) )
		{
			/* the end of the data */
			UNLOCK( g_hLocalLock );
			psMsg->msg_controllen = 0;
			return ( 0 );
		}
		if ( psEnd->le_bNonBlock || ( nFlags & MSG_DONTWAIT ) != 0 )
		{
			UNLOCK( g_hLocalLock );
			return ( -EWOULDBLOCK );
		}
		nError = unlock_and_suspend( psEnd->le_hReadQueue, g_hLocalLock );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	nStart = psEnd->le_nStart;
	nLeft = psEnd->le_nCount;
	psFiles = psEnd->le_psFirstFiles;
	if ( psFiles != NULL && psFiles->lf_psNext != NULL )
	{
		/* one read gives the files of one message: it ends where the data of the next such message starts */
		nLeft = min( ( uint32 )nLeft, psFiles->lf_psNext->lf_nPosition - psEnd->le_nReadPosition );
	}
	for ( i = 0; i < psMsg->msg_iovlen && nLeft > 0; ++i )
	{
		char *pTarget = psMsg->msg_iov[i].iov_base;
		int nRoom = psMsg->msg_iov[i].iov_len;

		while ( nRoom > 0 && nLeft > 0 )
		{
			int nPart = min( min( nRoom, nLeft ), LOCAL_BUFFER_SIZE - nStart );

			memcpy( pTarget, psEnd->le_pBuffer + nStart, nPart );
			pTarget += nPart;
			nRoom -= nPart;
			nLeft -= nPart;
			nSize += nPart;
			nStart = ( nStart + nPart ) % LOCAL_BUFFER_SIZE;
		}
	}
	if ( ( nFlags & MSG_PEEK ) == 0 && nSize > 0 )
	{
		if ( psFiles != NULL && psFiles->lf_nPosition - psEnd->le_nReadPosition < ( uint32 )nSize )
		{
			psEnd->le_psFirstFiles = psFiles->lf_psNext;
		}
		else
		{
			psFiles = NULL;
		}
		psEnd->le_nStart = nStart;
		psEnd->le_nCount -= nSize;
		psEnd->le_nReadPosition += nSize;
		if ( psEnd->le_psPeer != NULL )
		{
			local_wake_writers( psEnd->le_psPeer );
		}
	}
	else
	{
		psFiles = NULL;
	}
	UNLOCK( g_hLocalLock );
	local_give_files( psMsg, psFiles, nFlags );
	return ( nSize );
}

/**
 * send() waits until all of it is in the other end's buffer, unless the
 * socket does not wait: then it takes what there is room for.
 */
static ssize_t local_sendmsg( Socket_s *psSocket, const struct msghdr *psMsg, int nFlags )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalFiles_s *psFiles;
	const char *pSource = NULL;
	int nSourceLeft = 0;
	int nVector = 0;
	int nSize = 0;
	int nError = local_get_files( psMsg, &psFiles );

	if ( nError < 0 )
	{
		return ( nError );
	}
	LOCK( g_hLocalLock );
	for ( ;; )
	{
		LocalEnd_s *psPeer = psEnd->le_psPeer;

		while ( nSourceLeft == 0 && nVector < psMsg->msg_iovlen )
		{
			pSource = psMsg->msg_iov[nVector].iov_base;
			nSourceLeft = psMsg->msg_iov[nVector].iov_len;
			++nVector;
		}
		if ( nSourceLeft == 0 )
		{
			break;
		}
		if ( psEnd->le_bConnected == false )
		{
			nError = -ENOTCONN;
			break;
		}
		if ( psEnd->le_bWriteShut || psPeer == NULL || psPeer->le_bReadShut )
		{
			nError = -EPIPE;
			break;
		}
		if ( psPeer->le_nCount < LOCAL_BUFFER_SIZE )
		{
			int nEnd = ( psPeer->le_nStart + psPeer->le_nCount ) % LOCAL_BUFFER_SIZE;
			int nPart = min( min( nSourceLeft, LOCAL_BUFFER_SIZE - psPeer->le_nCount ), LOCAL_BUFFER_SIZE - nEnd );

			if ( psFiles != NULL )
			{
				/* the files go with the first byte */
				LocalFiles_s **ppsTmp;

				psFiles->lf_nPosition = psPeer->le_nReadPosition + psPeer->le_nCount;
				for ( ppsTmp = &psPeer->le_psFirstFiles; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->lf_psNext )
					/* EMPTY */ ;
				*ppsTmp = psFiles;
				psFiles = NULL;
			}
			memcpy( psPeer->le_pBuffer + nEnd, pSource, nPart );
			psPeer->le_nCount += nPart;
			pSource += nPart;
			nSourceLeft -= nPart;
			nSize += nPart;
			local_wake_readers( psPeer );
			continue;
		}
		if ( psEnd->le_bNonBlock || ( nFlags & MSG_DONTWAIT ) != 0 )
		{
			nError = -EWOULDBLOCK;
			break;
		}
		nError = unlock_and_suspend( psEnd->le_hWriteQueue, g_hLocalLock );
		LOCK( g_hLocalLock );
		if ( nError < 0 )
		{
			break;
		}
	}
	UNLOCK( g_hLocalLock );

	if ( psFiles != NULL )
	{
		/* nothing was sent */
		local_put_files( psFiles, 0 );
	}
	if ( nSize > 0 )
	{
		return ( nSize );
	}
	if ( nError == -EPIPE && ( nFlags & MSG_NOSIGNAL ) == 0 )
	{
		sys_kill( sys_get_thread_id( NULL ), SIGPIPE );
	}
	return ( nError );
}

/**
 * Wakes all who wait to send a datagram: they wait at their own socket,
 * whichever socket they send to. g_hLocalLock is held.
 */
static void local_wake_gram_writers( void )
{
	LocalEnd_s *psEnd;

	for ( psEnd = g_psFirstGramEnd; psEnd != NULL; psEnd = psEnd->le_psNextGramEnd )
	{
		local_wake( psEnd->le_hWriteQueue, local_can_write( psEnd ) ? psEnd->le_psFirstWriteSelReq : NULL );
	}
}

/** Looks up the address of a datagram socket: the name, and the node of a path. */
static int local_gram_address( const struct sockaddr *psAddress, int nAddressSize, LocalName_s *psName, struct stat *psStat )
{
	int nError = local_get_name( psAddress, nAddressSize, psName );

	memset( psStat, 0, sizeof( *psStat ) );
	if ( nError >= 0 && psName->ln_acBytes[0] != '\0' )
	{
		nError = stat( psName->ln_acBytes, psStat );
		if ( nError >= 0 && S_ISSOCK( psStat->st_mode ) == false )
		{
			nError = -ECONNREFUSED;
		}
		if ( nError >= 0 )
		{
			nError = check_path( psName->ln_acBytes, MAY_WRITE );
		}
	}
	return ( nError );
}

/**
 * Whether one datagram socket may send to another. A socket that
 * connect() gave another one takes datagrams from that one only.
 * g_hLocalLock is held.
 */
static int local_gram_may_send( LocalEnd_s *psEnd, LocalEnd_s *psTarget )
{
	if ( psTarget == NULL )
	{
		return ( -ECONNREFUSED );
	}
	if ( psTarget->le_bDatagram == false )
	{
		return ( -EPROTOTYPE );
	}
	if ( psTarget->le_psPeer != NULL && psTarget->le_psPeer != psEnd )
	{
		return ( -EPERM );
	}
	return ( 0 );
}

/** connect() of a datagram socket: sets where it sends to. It can be called again. */
static int local_gram_connect( Socket_s *psSocket, const struct sockaddr *psAddress, int nAddressSize )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalEnd_s *psTarget;
	LocalName_s sName;
	struct stat sStat;
	int nError = local_gram_address( psAddress, nAddressSize, &sName, &sStat );

	if ( nError < 0 )
	{
		return ( nError );
	}
	LOCK( g_hLocalLock );
	psTarget = local_find_bound( &sName, sStat.st_dev, sStat.st_ino );
	nError = local_gram_may_send( psEnd, psTarget );
	if ( nError >= 0 )
	{
		psEnd->le_psPeer = psTarget;
		psEnd->le_bPeerGone = false;
	}
	UNLOCK( g_hLocalLock );
	return ( nError );
}

static ssize_t local_gram_recvmsg( Socket_s *psSocket, struct msghdr *psMsg, int nFlags )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalGram_s *psGram;
	LocalFiles_s *psFiles = NULL;
	int nSize = 0;
	int nError;
	int i;

	for ( ;; )
	{
		LOCK( g_hLocalLock );
		psGram = psEnd->le_psFirstGram;
		if ( psGram != NULL )
		{
			break;
		}
		if ( psEnd->le_bReadShut )
		{
			UNLOCK( g_hLocalLock );
			psMsg->msg_controllen = 0;
			return ( 0 );
		}
		if ( psEnd->le_bNonBlock || ( nFlags & MSG_DONTWAIT ) != 0 )
		{
			UNLOCK( g_hLocalLock );
			return ( -EWOULDBLOCK );
		}
		nError = unlock_and_suspend( psEnd->le_hReadQueue, g_hLocalLock );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	/* what does not fit is lost */
	for ( i = 0; i < psMsg->msg_iovlen && nSize < psGram->lg_nSize; ++i )
	{
		int nPart = min( ( int )psMsg->msg_iov[i].iov_len, psGram->lg_nSize - nSize );

		memcpy( psMsg->msg_iov[i].iov_base, psGram->lg_anData + nSize, nPart );
		nSize += nPart;
	}
	if ( psMsg->msg_name != NULL && psGram->lg_sFrom.ln_nSize > 0 )
	{
		/* a sender without a name leaves the address alone */
		int nNameSize = psMsg->msg_namelen;

		local_put_name( &psGram->lg_sFrom, psMsg->msg_name, &nNameSize );
		psMsg->msg_namelen = nNameSize;
	}
	if ( ( nFlags & MSG_PEEK ) == 0 )
	{
		bool bWasFull = local_gram_full( psEnd );

		psFiles = psGram->lg_psFiles;
		psEnd->le_psFirstGram = psGram->lg_psNext;
		psEnd->le_nGrams--;
		psEnd->le_nCount -= psGram->lg_nSize;
		kfree( psGram );
		if ( bWasFull )
		{
			local_wake_gram_writers();
		}
	}
	UNLOCK( g_hLocalLock );
	local_give_files( psMsg, psFiles, nFlags );
	return ( nSize );
}

/**
 * Sends one datagram, to the address that comes with it or to the socket
 * that connect() set. Waits while the receiver holds all it can.
 */
static ssize_t local_gram_sendmsg( Socket_s *psSocket, const struct msghdr *psMsg, int nFlags )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalEnd_s *psTarget;
	LocalGram_s *psGram;
	LocalGram_s **ppsTmp;
	LocalFiles_s *psFiles;
	LocalName_s sName;
	struct stat sStat;
	int nSize = 0;
	int nError = 0;
	int i;

	for ( i = 0; i < psMsg->msg_iovlen; ++i )
	{
		if ( psMsg->msg_iov[i].iov_len > LOCAL_BUFFER_SIZE - nSize )
		{
			return ( -EMSGSIZE );
		}
		nSize += psMsg->msg_iov[i].iov_len;
	}
	if ( psMsg->msg_name != NULL )
	{
		nError = local_gram_address( psMsg->msg_name, psMsg->msg_namelen, &sName, &sStat );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	nError = local_get_files( psMsg, &psFiles );
	if ( nError < 0 )
	{
		return ( nError );
	}
	psGram = kmalloc( sizeof( LocalGram_s ) + nSize, MEMF_KERNEL );
	if ( psGram == NULL )
	{
		if ( psFiles != NULL )
		{
			local_put_files( psFiles, 0 );
		}
		return ( -ENOMEM );
	}
	psGram->lg_psFiles = psFiles;
	psGram->lg_psNext = NULL;
	psGram->lg_nSize = 0;
	for ( i = 0; i < psMsg->msg_iovlen; ++i )
	{
		memcpy( psGram->lg_anData + psGram->lg_nSize, psMsg->msg_iov[i].iov_base, psMsg->msg_iov[i].iov_len );
		psGram->lg_nSize += psMsg->msg_iov[i].iov_len;
	}

	LOCK( g_hLocalLock );
	for ( ;; )
	{
		/* looked up each time round: the receiver may be closed while this waits */
		if ( psEnd->le_bWriteShut )
		{
			nError = -EPIPE;
			break;
		}
		if ( psMsg->msg_name != NULL )
		{
			psTarget = local_find_bound( &sName, sStat.st_dev, sStat.st_ino );
		}
		else
		{
			psTarget = psEnd->le_psPeer;
			if ( psTarget == NULL && psEnd->le_bPeerGone == false )
			{
				nError = -ENOTCONN;
				break;
			}
			psEnd->le_bPeerGone = false;
		}
		nError = local_gram_may_send( psEnd, psTarget );
		if ( nError < 0 )
		{
			break;
		}
		if ( psTarget->le_bReadShut )
		{
			nError = -EPIPE;
			break;
		}
		if ( local_gram_full( psTarget ) == false )
		{
			psGram->lg_sFrom = psEnd->le_sName;
			for ( ppsTmp = &psTarget->le_psFirstGram; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->lg_psNext )
				/* EMPTY */ ;
			*ppsTmp = psGram;
			psTarget->le_nGrams++;
			psTarget->le_nCount += nSize;
			local_wake_readers( psTarget );
			break;
		}
		if ( psEnd->le_bNonBlock || ( nFlags & MSG_DONTWAIT ) != 0 )
		{
			nError = -EWOULDBLOCK;
			break;
		}
		nError = unlock_and_suspend( psEnd->le_hWriteQueue, g_hLocalLock );
		LOCK( g_hLocalLock );
		if ( nError < 0 )
		{
			break;
		}
	}
	UNLOCK( g_hLocalLock );

	if ( nError < 0 )
	{
		if ( psFiles != NULL )
		{
			local_put_files( psFiles, 0 );
		}
		kfree( psGram );
		return ( nError );
	}
	return ( nSize );
}

/** nMask: 1 to end reading, 2 to end writing, 3 for both. */
static int local_gram_shutdown( Socket_s *psSocket, uint32 nMask )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;

	LOCK( g_hLocalLock );
	if ( ( nMask & 1 ) != 0 )
	{
		psEnd->le_bReadShut = true;
	}
	if ( ( nMask & 2 ) != 0 )
	{
		psEnd->le_bWriteShut = true;
	}
	local_wake_readers( psEnd );
	local_wake_gram_writers();
	UNLOCK( g_hLocalLock );
	return ( 0 );
}

static int local_gram_listen( Socket_s *psSocket, int nBacklog )
{
	return ( -EOPNOTSUPP );
}

static int local_gram_accept( Socket_s *psSocket, struct sockaddr *psAddress, int *pnSize )
{
	return ( -EOPNOTSUPP );
}

/** nMask: 1 to end reading, 2 to end writing, 3 for both. */
static int local_shutdown( Socket_s *psSocket, uint32 nMask )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	int nError = 0;

	LOCK( g_hLocalLock );
	if ( psEnd->le_bConnected == false )
	{
		nError = -ENOTCONN;
	}
	else
	{
		if ( ( nMask & 1 ) != 0 )
		{
			psEnd->le_bReadShut = true;
		}
		if ( ( nMask & 2 ) != 0 )
		{
			psEnd->le_bWriteShut = true;
		}
		local_wake_readers( psEnd );
		local_wake_writers( psEnd );
		if ( psEnd->le_psPeer != NULL )
		{
			local_wake_readers( psEnd->le_psPeer );
			local_wake_writers( psEnd->le_psPeer );
		}
	}
	UNLOCK( g_hLocalLock );
	return ( nError );
}

static int local_getsockname( Socket_s *psSocket, struct sockaddr *psName, int *pnNameLen )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;

	LOCK( g_hLocalLock );
	local_put_name( &psEnd->le_sName, psName, pnNameLen );
	UNLOCK( g_hLocalLock );
	return ( 0 );
}

static int local_getpeername( Socket_s *psSocket, struct sockaddr *psName, int *pnNameLen )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	int nError = -ENOTCONN;

	LOCK( g_hLocalLock );
	if ( psEnd->le_bDatagram )
	{
		if ( psEnd->le_psPeer != NULL )
		{
			local_put_name( &psEnd->le_psPeer->le_sName, psName, pnNameLen );
			nError = 0;
		}
	}
	else if ( psEnd->le_bConnected )
	{
		local_put_name( &psEnd->le_sPeerName, psName, pnNameLen );
		nError = 0;
	}
	UNLOCK( g_hLocalLock );
	return ( nError );
}

static int local_add_select( Socket_s *psSocket, SelectRequest_s *psReq )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	bool bReady = false;

	LOCK( g_hLocalLock );
	switch ( psReq->sr_nMode )
	{
	case SELECT_READ:
		psReq->sr_psNext = psEnd->le_psFirstReadSelReq;
		psEnd->le_psFirstReadSelReq = psReq;
		bReady = local_can_read( psEnd );
		break;
	case SELECT_WRITE:
		psReq->sr_psNext = psEnd->le_psFirstWriteSelReq;
		psEnd->le_psFirstWriteSelReq = psReq;
		bReady = local_can_write( psEnd );
		break;
	default:
		break;
	}
	if ( bReady )
	{
		psReq->sr_bReady = true;
		UNLOCK( psReq->sr_hSema );
	}
	UNLOCK( g_hLocalLock );
	return ( 0 );
}

static int local_rem_select( Socket_s *psSocket, SelectRequest_s *psReq )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	SelectRequest_s **ppsTmp;

	if ( psReq->sr_nMode != SELECT_READ && psReq->sr_nMode != SELECT_WRITE )
	{
		return ( 0 );
	}
	LOCK( g_hLocalLock );
	ppsTmp = ( psReq->sr_nMode == SELECT_READ ) ? &psEnd->le_psFirstReadSelReq : &psEnd->le_psFirstWriteSelReq;
	for ( ; *ppsTmp != NULL; ppsTmp = &( *ppsTmp )->sr_psNext )
	{
		if ( *ppsTmp == psReq )
		{
			*ppsTmp = psReq->sr_psNext;
			break;
		}
	}
	UNLOCK( g_hLocalLock );
	return ( 0 );
}

static int local_set_fflags( Socket_s *psSocket, uint32 nFlags )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;

	psEnd->le_bNonBlock = ( nFlags & O_NONBLOCK ) != 0;
	return ( 0 );
}

/** The sizes of the buffers are fixed: setting them is taken and changes nothing. */
static int local_setsockopt( bool bFromKernel, Socket_s *psSocket, int nProtocol, int nOptName, const void *pOptVal, int nOptLen )
{
	if ( nProtocol == SOL_SOCKET && ( nOptName == SO_SNDBUF || nOptName == SO_RCVBUF ) )
	{
		return ( 0 );
	}
	return ( -ENOPROTOOPT );
}

static int local_getsockopt( bool bFromKernel, Socket_s *psSocket, int nProtocol, int nOptName, void *pOptVal, int nOptLen )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	LocalCred_s sCred;
	int nValue = 0;
	const void *pValue = &nValue;
	int nSize = sizeof( nValue );

	if ( nProtocol != SOL_SOCKET )
	{
		return ( -ENOPROTOOPT );
	}
	switch ( nOptName )
	{
	case SO_ERROR:
		break;
	case SO_SNDBUF:
	case SO_RCVBUF:
		nValue = LOCAL_BUFFER_SIZE;
		break;
	case SO_PEERCRED:
		LOCK( g_hLocalLock );
		sCred = psEnd->le_sPeerCred;
		/* a datagram socket always has an answer: nobody, unless it is one of a pair */
		nValue = psEnd->le_bConnected || psEnd->le_bDatagram;
		UNLOCK( g_hLocalLock );
		if ( nValue == 0 )
		{
			return ( -ENOTCONN );
		}
		pValue = &sCred;
		nSize = sizeof( sCred );
		break;
	default:
		return ( -ENOPROTOOPT );
	}
	if ( nOptLen < nSize )
	{
		return ( -EINVAL );
	}
	if ( bFromKernel )
	{
		memcpy( pOptVal, pValue, nSize );
		return ( 0 );
	}
	return ( ( memcpy_to_user( pOptVal, pValue, nSize ) < 0 ) ? -EFAULT : 0 );
}

static int local_ioctl( Socket_s *psSocket, int nCmd, void *pBuffer, bool bFromKernel )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;
	int nCount;

	if ( nCmd != FIONREAD )
	{
		return ( -ENOSYS );
	}
	LOCK( g_hLocalLock );
	nCount = psEnd->le_nCount;
	if ( psEnd->le_bDatagram )
	{
		/* as in Linux: the size of the next datagram */
		nCount = ( psEnd->le_psFirstGram != NULL ) ? psEnd->le_psFirstGram->lg_nSize : 0;
	}
	UNLOCK( g_hLocalLock );
	if ( bFromKernel )
	{
		*( ( int * )pBuffer ) = nCount;
		return ( 0 );
	}
	return ( ( memcpy_to_user( pBuffer, &nCount, sizeof( nCount ) ) < 0 ) ? -EFAULT : 0 );
}

static int local_close( Socket_s *psSocket )
{
	LocalEnd_s *psEnd = psSocket->sk_pData;

	LOCK( g_hLocalLock );
	if ( psEnd->le_bBound )
	{
		local_unbind( psEnd );
	}
	while ( psEnd->le_psFirstWaiting != NULL )
	{
		LocalEnd_s *psWaiting = psEnd->le_psFirstWaiting;

		psEnd->le_psFirstWaiting = psWaiting->le_psNextWaiting;
		local_drop_end( psWaiting );
	}
	if ( psEnd->le_bDatagram )
	{
		LocalEnd_s **ppsTmp = &g_psFirstGramEnd;

		while ( *ppsTmp != NULL )
		{
			if ( *ppsTmp == psEnd )
			{
				*ppsTmp = psEnd->le_psNextGramEnd;
				continue;
			}
			if ( ( *ppsTmp )->le_psPeer == psEnd )
			{
				( *ppsTmp )->le_psPeer = NULL;
				( *ppsTmp )->le_bPeerGone = true;
			}
			ppsTmp = &( *ppsTmp )->le_psNextGramEnd;
		}
		local_free_end( psEnd );
		local_wake_gram_writers();
	}
	else
	{
		local_drop_end( psEnd );
	}
	psSocket->sk_pData = NULL;
	UNLOCK( g_hLocalLock );
	local_release_dropped();
	return ( 0 );
}

int local_open( Socket_s *psSocket )
{
	LocalEnd_s *psEnd;

	if ( psSocket->sk_nType != SOCK_STREAM && psSocket->sk_nType != SOCK_DGRAM )
	{
		return ( -ESOCKTNOSUPPORT );
	}
	if ( psSocket->sk_nProto != 0 && psSocket->sk_nProto != AF_UNIX )
	{
		return ( -EPROTONOSUPPORT );
	}
	psEnd = local_alloc_end( false );
	if ( psEnd == NULL )
	{
		return ( -ENOMEM );
	}
	psSocket->sk_pData = psEnd;
	psSocket->sk_psOps = &g_sLocalOperations;
	if ( psSocket->sk_nType == SOCK_DGRAM )
	{
		psSocket->sk_psOps = &g_sLocalGramOperations;
		psEnd->le_bDatagram = true;
		psEnd->le_sPeerCred.lc_nUser = -1;
		psEnd->le_sPeerCred.lc_nGroup = -1;
		LOCK( g_hLocalLock );
		psEnd->le_psNextGramEnd = g_psFirstGramEnd;
		g_psFirstGramEnd = psEnd;
		UNLOCK( g_hLocalLock );
	}
	return ( 0 );
}

/**
 * socketpair(): two sockets that are connected to each other. Gives two
 * file descriptors of the calling process.
 */
int local_socketpair( int nType, int *pnFiles )
{
	Socket_s *apsSocket[2];
	LocalEnd_s *apsEnd[2];
	int i;

	for ( i = 0; i < 2; ++i )
	{
		pnFiles[i] = create_socket( false, AF_UNIX, nType, 0, true, &apsSocket[i] );
		if ( pnFiles[i] >= 0 )
		{
			apsEnd[i] = apsSocket[i]->sk_pData;
			if ( nType == SOCK_STREAM )
			{
				apsEnd[i]->le_pBuffer = kmalloc( LOCAL_BUFFER_SIZE, MEMF_KERNEL );
			}
		}
		if ( pnFiles[i] < 0 || ( nType == SOCK_STREAM && apsEnd[i]->le_pBuffer == NULL ) )
		{
			int nError = ( pnFiles[i] < 0 ) ? pnFiles[i] : -ENOMEM;

			for ( ; i >= 0; --i )
			{
				if ( pnFiles[i] >= 0 )
				{
					sys_close( pnFiles[i] );
				}
			}
			return ( nError );
		}
	}
	LOCK( g_hLocalLock );
	if ( nType == SOCK_STREAM )
	{
		local_join( apsEnd[0], apsEnd[1] );
	}
	else
	{
		apsEnd[0]->le_psPeer = apsEnd[1];
		apsEnd[1]->le_psPeer = apsEnd[0];
	}
	local_get_cred( &apsEnd[0]->le_sCred );
	apsEnd[0]->le_sPeerCred = apsEnd[0]->le_sCred;
	apsEnd[1]->le_sCred = apsEnd[0]->le_sCred;
	apsEnd[1]->le_sPeerCred = apsEnd[0]->le_sCred;
	UNLOCK( g_hLocalLock );
	return ( 0 );
}

static SocketOps_s g_sLocalOperations = {
	local_open,
	local_close,
	local_shutdown,
	local_bind,
	local_connect,
	local_getsockname,
	local_getpeername,
	local_recvmsg,
	local_sendmsg,
	local_add_select,
	local_rem_select,
	local_listen,
	local_accept,
	local_setsockopt,
	local_getsockopt,
	local_set_fflags,
	local_ioctl
};

static SocketOps_s g_sLocalGramOperations = {
	local_open,
	local_close,
	local_gram_shutdown,
	local_bind,
	local_gram_connect,
	local_getsockname,
	local_getpeername,
	local_gram_recvmsg,
	local_gram_sendmsg,
	local_add_select,
	local_rem_select,
	local_gram_listen,
	local_gram_accept,
	local_setsockopt,
	local_getsockopt,
	local_set_fflags,
	local_ioctl
};

int init_local( void )
{
	g_hLocalLock = create_semaphore( "local_socket_lock", 1, 0 );
	if ( g_hLocalLock < 0 )
	{
		kerndbg( KERN_FATAL, "Failed to initialise local sockets!\n" );
		return ( g_hLocalLock );
	}
	return ( 0 );
}
