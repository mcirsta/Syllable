/*
 *  The Syllable kernel
 *  System calls with the numbers and semantics of Linux on i386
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
 * This file holds Linux's calls only, at Linux's numbers and with Linux's
 * meaning. Syllable's own calls, those Linux does not have, are numbered
 * from 4096 and live in syllable_calls.c; the C library has them in
 * src/syllable, under the names SYS_syllable_*. docs/system-calls.md tells
 * the two apart.
 */

#include <kernel/socket.h>
#include <kernel/random.h>
#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/kdebug.h>
#include <kernel/smp.h>
#include <kernel/stdlib.h>
#include <kernel/syscall.h>
#include <kernel/threads.h>
#include <kernel/areas.h>
#include <kernel/malloc.h>
#include <kernel/stat.h>
#include <kernel/mman.h>
#include <kernel/schedule.h>
#include <kernel/time.h>
#include <kernel/semaphore.h>
#include <kernel/string.h>
#include <kernel/spinlock.h>
#include <kernel/sysinfo.h>
#include <kernel/device.h>
#include <posix/resource.h>
#include <kernel/signal.h>
#include <posix/errno.h>
#include <net/sockios.h>
#include <posix/uio.h>
#include <posix/fcntl.h>
#include <posix/dirent.h>
#include <atheos/fs_attribs.h>
#include <posix/limits.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/intel.h>
#include <inc/smp.h>
#include <inc/areas.h>
#include <inc/syllable_calls.h>

ssize_t sys_read( int nFile, void *pBuffer, size_t nLength );
ssize_t sys_write( int nFile, const void *pBuffer, size_t nLength );
ssize_t sys_readv( int nFile, const struct iovec *psVector, int nCount );
ssize_t sys_writev( int nFile, const struct iovec *psVector, int nCount );
ssize_t sys_readv_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount );
ssize_t sys_writev_pos( int nFile, off_t nPos, const struct iovec *psVector, int nCount );
int sys_open( const char *a_pzPath, int nFlags, ... );
int sys_close( int nFile );
int sys_stat_attr( int nFile, const char *pzName, struct attr_info *psBuffer );
int sys_write_attr( WriteAttrParams_s * psParams );
int sys_read_attr( WriteAttrParams_s * psParams );
int sys_remove_attr( int nFile, const char *pzName );
int sys_open_attrdir( int nFile );
int sys_read_attrdir( int nFile, struct kernel_dirent *psBuffer, int nCount );
int sys_close_attrdir( int nFile );
int sys_create_index( const char *pzVolume, const char *pzName, int nType, int nFlags );
int sys_remove_index( const char *pzVolume, const char *pzName );
int sys_stat_index( const char *pzVolume, const char *pzName, struct index_info *psBuffer );
int sys_list_indexes( const char *pzVolume, char *pzList, size_t nSize );
int sys_query( const char *pzVolume, const struct query_term *pasTerms, int nCount, struct query_cursor *psCursor, char *pBuffer, size_t nSize );
int sys_unlink( const char *a_pzPath );
int sys_fcntl( int nFile, int nCmd, int nArg );
int sys_lseek( int nFile, uint32 nOffLow, uint32 nOffHigh, int nMode, off_t *pnNewPos );
int sys_ioctl( int nFile, int nCmd, void *pBuffer );
int get_file_device_size( int nFile, off_t *pnSize );
void *sys_sbrk( int nDelta );
ssize_t sys_read_pos( int nFile, off_t nPos, void *pBuffer, size_t nLength );
ssize_t sys_write_pos( int nFile, off_t nPos, const void *pBuffer, size_t nLength );
int do_getdents( bool bKernel, int nFile, struct kernel_dirent *psDirEnt, int nBufSize );

/* Values of Linux that only the calls here use */
enum
{
	LINUX_AT_FDCWD = -100,
	LINUX_AT_SYMLINK_NOFOLLOW = 0x100,
	LINUX_AT_EMPTY_PATH = 0x1000,
	LINUX_STATX_BASIC_STATS = 0x7ff
};

/* The result of statx() */
struct linux_statx_time
{
	int64 tv_sec;
	uint32 tv_nsec;
	int32 __pad;
};

struct linux_statx
{
	uint32 stx_mask;
	uint32 stx_blksize;
	uint64 stx_attributes;
	uint32 stx_nlink;
	uint32 stx_uid;
	uint32 stx_gid;
	uint16 stx_mode;
	uint16 __pad;
	uint64 stx_ino;
	uint64 stx_size;
	uint64 stx_blocks;
	uint64 stx_attributes_mask;
	struct linux_statx_time stx_atime;
	struct linux_statx_time stx_btime;
	struct linux_statx_time stx_ctime;
	struct linux_statx_time stx_mtime;
	uint32 stx_rdev_major;
	uint32 stx_rdev_minor;
	uint32 stx_dev_major;
	uint32 stx_dev_minor;
	uint64 __spare[14];
};

/* An entry of getdents64() */
struct linux_dirent64
{
	uint64 d_ino;
	int64 d_off;
	uint16 d_reclen;
	uint8 d_type;
	char d_name[NAME_MAX + 1];
} __attribute__ ( ( packed ) );

/* The argument of set_thread_area() */
struct user_desc
{
	uint32 entry_number;
	uint32 base_addr;
	uint32 limit;
	uint32 flags;
};

/**
 * Sets the address that the calling thread reaches through %gs. Only the
 * base address of the descriptor is used. There is one descriptor, entry 6
 * (GS_TLS) as on Linux, in each processor's GDT: Schedule() gives it the base
 * of the thread that the processor runs, and loads %gs with it. The entry
 * number asked for must be that one, or -1 for any.
 */
static int sys_set_thread_area( struct user_desc *psUserDesc )
{
	Thread_s *psThread = CURRENT_THREAD;
	struct user_desc sDesc;
	uint32 nFlg;

	if ( memcpy_from_user( &sDesc, psUserDesc, sizeof( sDesc ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( sDesc.entry_number != ( uint32 )-1 && sDesc.entry_number != ( GS_TLS >> 3 ) )
	{
		return ( -EINVAL );
	}
	sDesc.entry_number = GS_TLS >> 3;
	nFlg = cli();
	psThread->tr_pThreadData = ( uint8 * )sDesc.base_addr;
	set_cpu_gdt_desc_base( get_processor_id(), GS_TLS, sDesc.base_addr );
	put_cpu_flags( nFlg );

	if ( memcpy_to_user( psUserDesc, &sDesc, sizeof( sDesc ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/**
 * Returns the id of the calling thread. The word at the address is cleared
 * and woken as a futex when the thread ends.
 */
static int sys_set_tid_address( int *pnTid )
{
	Thread_s *psThread = CURRENT_THREAD;

	psThread->tr_pnClearTid = pnTid;
	return ( psThread->tr_hThreadID );
}

enum
{
	LINUX_CLONE_VM = 0x100,
	LINUX_CLONE_FS = 0x200,
	LINUX_CLONE_FILES = 0x400,
	LINUX_CLONE_SIGHAND = 0x800,
	LINUX_CLONE_VFORK = 0x4000,
	LINUX_CLONE_THREAD = 0x10000,
	LINUX_CLONE_SYSVSEM = 0x40000,
	LINUX_CLONE_SETTLS = 0x80000,
	LINUX_CLONE_PARENT_SETTID = 0x100000,
	LINUX_CLONE_CHILD_CLEARTID = 0x200000,
	LINUX_CLONE_DETACHED = 0x400000
};

/**
 * clone(), for a new thread of the calling process: the flags that share
 * everything must all be given. The one other use is that of
 * posix_spawn(): a new process that ends with SIGCHLD (17), while the
 * caller waits until it has started a program (fork_and_wait()). Not yet:
 * any other new process that shares some things with its parent.
 */
int sys_linux_clone( SysCallRegs_s *psRegs )
{
	const uint32 nShared = LINUX_CLONE_VM | LINUX_CLONE_FS | LINUX_CLONE_FILES | LINUX_CLONE_SIGHAND | LINUX_CLONE_THREAD;
	const uint32 nKnown = nShared | LINUX_CLONE_SYSVSEM | LINUX_CLONE_SETTLS | LINUX_CLONE_PARENT_SETTID | LINUX_CLONE_CHILD_CLEARTID | LINUX_CLONE_DETACHED;
	uint32 nFlags = psRegs->ebx;
	uint32 nStack = psRegs->ecx;
	int *pnParentTid = ( int * )psRegs->edx;
	struct user_desc *psUserDesc = ( struct user_desc * )psRegs->esi;
	int *pnChildTid = ( int * )psRegs->edi;
	uint8 *pThreadData = CURRENT_THREAD->tr_pThreadData;

	if ( nFlags == ( LINUX_CLONE_VM | LINUX_CLONE_VFORK | 17 ) && nStack != 0 )
	{
		return ( fork_and_wait( psRegs, nStack ) );
	}
	if ( ( nFlags & nShared ) != nShared || ( nFlags & ~nKnown ) != 0 || nStack == 0 )
	{
		printk( "clone(): flags %x are not implemented\n", nFlags );
		return ( -EINVAL );
	}
	if ( nFlags & LINUX_CLONE_SETTLS )
	{
		struct user_desc sDesc;

		if ( memcpy_from_user( &sDesc, psUserDesc, sizeof( sDesc ) ) < 0 )
		{
			return ( -EFAULT );
		}
		pThreadData = ( uint8 * )sDesc.base_addr;
	}
	return ( clone_thread( psRegs, nStack, pThreadData, ( nFlags & LINUX_CLONE_PARENT_SETTID ) ? pnParentTid : NULL, ( nFlags & LINUX_CLONE_CHILD_CLEARTID ) ? pnChildTid : NULL ) );
}

/**
 * pipe2(): pipe() with O_CLOEXEC and O_NONBLOCK for both ends.
 */
static int sys_pipe2( int *pnFiles, int nFlags )
{
	int anFiles[2];
	int nError;
	int i;

	if ( ( nFlags & ~( O_CLOEXEC | O_NONBLOCK ) ) != 0 )
	{
		printk( "pipe2(): flags %x are not implemented\n", nFlags );
		return ( -EINVAL );
	}
	nError = create_pipe( false, anFiles );
	if ( nError < 0 )
	{
		return ( nError );
	}
	for ( i = 0; i < 2; ++i )
	{
		if ( nFlags & O_CLOEXEC )
		{
			sys_fcntl( anFiles[i], F_SETFD, FD_CLOEXEC );
		}
		if ( nFlags & O_NONBLOCK )
		{
			sys_fcntl( anFiles[i], F_SETFL, O_NONBLOCK );
		}
	}
	if ( memcpy_to_user( pnFiles, anFiles, sizeof( anFiles ) ) < 0 )
	{
		sys_close( anFiles[0] );
		sys_close( anFiles[1] );
		return ( -EFAULT );
	}
	return ( 0 );
}

/**
 * dup3(): dup2() that refuses the same file twice and takes O_CLOEXEC.
 */
static int sys_dup3( int nSrc, int nDst, int nFlags )
{
	int nFile;

	if ( nSrc == nDst || ( nFlags & ~O_CLOEXEC ) != 0 )
	{
		return ( -EINVAL );
	}
	nFile = sys_dup2( nSrc, nDst );
	if ( nFile >= 0 && ( nFlags & O_CLOEXEC ) )
	{
		sys_fcntl( nFile, F_SETFD, FD_CLOEXEC );
	}
	return ( nFile );
}

int sys_linux_vfork( SysCallRegs_s *psRegs )
{
	return ( fork_and_wait( psRegs, 0 ) );
}

/**
 * exit(): ends the calling thread. The first thread is the process for its
 * parent and for getpid(), so it stays until the other threads have ended.
 */
static int sys_linux_exit( int nCode )
{
	/* a thread that joins the first need not wait for the others too */
	futex_thread_exit( CURRENT_THREAD );
	wait_for_other_threads( false );
	return ( do_exit( ( nCode & 0xff ) << 8 ) );
}

/** exit_group(): ends all threads of the process, with one exit code */
static int sys_linux_exit_group( int nCode )
{
	Process_s *psProc = CURRENT_PROC;

	psProc->pr_nExitGroupCode = ( nCode & 0xff ) << 8;
	psProc->pr_bExitGroup = true;
	return ( sys_exit( nCode ) );
}

enum
{
	LINUX_FUTEX_WAIT = 0,
	LINUX_FUTEX_WAKE = 1,
	LINUX_FUTEX_REQUEUE = 3,
	LINUX_FUTEX_PRIVATE_FLAG = 128
};

/* futex(), with the time to wait in microseconds. Without the private flag
 * a futex is still one of the calling process only.
 */
static int linux_futex( uint32 nAddress, int nOp, uint32 nValue, bigtime_t nTimeOut, uint32 nValue2, uint32 nAddress2 )
{
	switch ( nOp & ~LINUX_FUTEX_PRIVATE_FLAG )
	{
	case LINUX_FUTEX_WAIT:
		return ( futex_wait( nAddress, nValue, nTimeOut ) );
	case LINUX_FUTEX_WAKE:
		return ( futex_wake( nAddress, min( nValue, 0x7fffffff ) ) );
	case LINUX_FUTEX_REQUEUE:
		return ( futex_requeue( nAddress, min( nValue, 0x7fffffff ), min( nValue2, 0x7fffffff ), nAddress2 ) );
	}
	printk( "futex(): operation %d is not implemented\n", nOp );
	return ( -ENOSYS );
}

/* The fourth argument is a time to wait only for FUTEX_WAIT; other
 * operations pass a number there.
 */
static int sys_linux_futex( uint32 nAddress, int nOp, uint32 nValue, const long *pnTime, uint32 nAddress2, uint32 nValue3 )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( ( nOp & ~LINUX_FUTEX_PRIVATE_FLAG ) == LINUX_FUTEX_WAIT && pnTime != NULL )
	{
		long anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = ( bigtime_t )anTime[0] * 1000000LL + anTime[1] / 1000;
	}
	return ( linux_futex( nAddress, nOp, nValue, nTimeOut, ( uint32 )pnTime, nAddress2 ) );
}

static int sys_linux_futex_time64( uint32 nAddress, int nOp, uint32 nValue, const int64 *pnTime, uint32 nAddress2, uint32 nValue3 )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( ( nOp & ~LINUX_FUTEX_PRIVATE_FLAG ) == LINUX_FUTEX_WAIT && pnTime != NULL )
	{
		int64 anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = anTime[0] * 1000000LL + anTime[1] / 1000;
	}
	return ( linux_futex( nAddress, nOp, nValue, nTimeOut, ( uint32 )pnTime, nAddress2 ) );
}

/**
 * open(): large files need no flag, and O_CLOEXEC sets the close-on-exec
 * flag of the new file. O_NOFOLLOW fails with ELOOP on a symbolic link;
 * with O_PATH it opens the link itself, as Syllable's O_NOTRAVERSE does.
 * O_PATH ignores the other flags, as on Linux, but the file is opened for
 * reading (open item 81).
 */
static int sys_linux_openat( int nDir, const char *pzPath, int nLinuxFlags, int nPerms )
{
	int nFlags = nLinuxFlags & ~( O_LARGEFILE | O_NOATIME | O_CLOEXEC | O_PATH );
	int nFile;

	if ( nLinuxFlags & ~( O_ACCMODE | O_CREAT | O_EXCL | O_NOCTTY | O_TRUNC | O_APPEND | O_NONBLOCK | O_ASYNC | O_SYNC | O_DIRECT | O_LARGEFILE | O_DIRECTORY | O_NOFOLLOW | O_NOATIME | O_CLOEXEC | O_PATH ) )
	{
		printk( "open(): flags %o are not implemented\n", nLinuxFlags );
		return ( -EINVAL );
	}
	if ( nLinuxFlags & O_PATH )
	{
		nFlags = O_RDONLY | ( nLinuxFlags & ( O_DIRECTORY | O_NOFOLLOW ) );
	}
	if ( nDir == LINUX_AT_FDCWD )
	{
		nFile = sys_open( pzPath, nFlags, nPerms );
	}
	else
	{
		nFile = sys_based_open( nDir, pzPath, nFlags, nPerms );
	}
	if ( nFile >= 0 && ( nLinuxFlags & O_NOFOLLOW ) && !( nLinuxFlags & O_PATH ) )
	{
		File_s *psFile = get_fd( false, nFile );
		bool bLink = psFile != NULL && psFile->f_nType == FDT_SYMLINK;

		if ( psFile != NULL )
		{
			put_fd( psFile );
		}
		if ( bLink )
		{
			sys_close( nFile );
			return ( -ELOOP );
		}
	}
	if ( nFile >= 0 && ( nLinuxFlags & O_CLOEXEC ) )
	{
		sys_fcntl( nFile, F_SETFD, FD_CLOEXEC );
	}
	return ( nFile );
}

static int sys_linux_open( const char *pzPath, int nLinuxFlags, int nPerms )
{
	return ( sys_linux_openat( LINUX_AT_FDCWD, pzPath, nLinuxFlags, nPerms ) );
}

/*
 * fork() and execve() need the saved registers of the caller: these are the
 * entries of syscall.s that pass them on. sys_execve() takes the path, the
 * arguments and the environment from the same registers as Linux.
 */
extern void _sys_Fork( void );
extern void _sys_linux_clone( void );
extern void _sys_linux_vfork( void );
extern void _sys_execve( void );
extern void _sys_linux_sigreturn( void );
extern void _sys_linux_rt_sigreturn( void );
extern void _sys_linux_sigaltstack( void );
pid_t sys_getppid( void );

/**
 * getpid(): a process is known to wait4() and kill() by the id of its first
 * thread, whichever thread asks.
 */
static pid_t sys_linux_getpid( void )
{
	return ( CURRENT_PROC->pr_hFirstThread );
}

static pid_t sys_gettid( void )
{
	return ( CURRENT_THREAD->tr_hThreadID );
}

/** struct sigaction as Linux passes it to rt_sigaction() */
struct linux_sigaction
{
	sighandler_t sa_handler;
	unsigned long sa_flags;
	void ( *sa_restorer )( void );
	sigset_t sa_mask;
};

/** rt_sigaction(): the flags have the values of Linux; the order of the fields differs. */
static int sys_rt_sigaction( int nSigNum, const struct linux_sigaction *psAction, struct linux_sigaction *psOldAction, size_t nSetSize )
{
	struct linux_sigaction sLinux;
	SigAction_s sNew;
	SigAction_s sOld;
	int nError;

	if ( nSetSize != sizeof( sigset_t ) )
	{
		return ( -EINVAL );
	}
	if ( psAction != NULL )
	{
		if ( memcpy_from_user( &sLinux, psAction, sizeof( sLinux ) ) < 0 )
		{
			return ( -EFAULT );
		}
		sNew.sa_handler = sLinux.sa_handler;
		sNew.sa_mask = sLinux.sa_mask;
		sNew.sa_flags = sLinux.sa_flags;
		sNew.sa_restorer = sLinux.sa_restorer;
	}
	nError = do_sigaction( nSigNum, ( psAction != NULL ) ? &sNew : NULL, &sOld );
	if ( nError >= 0 && psAction != NULL && atomic_read( &CURRENT_PROC->pr_nThreadCount ) > 1 )
	{
		/* The kernel keeps the actions per thread. Those of a Linux
		 * program are of the process: the other threads get the same.
		 */
		Thread_s *psThread = CURRENT_THREAD;
		Thread_s *psOther;
		thread_id hOther;
		int nFlg = cli();

		sched_lock();
		FOR_EACH_THREAD( hOther, psOther )
		{
			if ( psOther != psThread && psOther->tr_psProcess == psThread->tr_psProcess )
			{
				psOther->tr_apsSigHandlers[nSigNum - 1] = psThread->tr_apsSigHandlers[nSigNum - 1];
			}
		}
		sched_unlock();
		put_cpu_flags( nFlg );
	}
	if ( nError >= 0 && psOldAction != NULL )
	{
		sLinux.sa_handler = sOld.sa_handler;
		sLinux.sa_mask = sOld.sa_mask;
		sLinux.sa_flags = sOld.sa_flags;
		sLinux.sa_restorer = sOld.sa_restorer;
		if ( memcpy_to_user( psOldAction, &sLinux, sizeof( sLinux ) ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( nError );
}

static int sys_rt_sigpending( sigset_t *pSet, size_t nSetSize )
{
	if ( nSetSize != sizeof( sigset_t ) )
	{
		return ( -EINVAL );
	}
	return ( sys_sigpending( pSet ) );
}

static int sys_rt_sigsuspend( const sigset_t *pMask, size_t nSetSize )
{
	sigset_t sMask;

	if ( nSetSize != sizeof( sigset_t ) )
	{
		return ( -EINVAL );
	}
	if ( memcpy_from_user( &sMask, pMask, sizeof( sMask ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( do_sigsuspend( sMask ) );
}

/** tkill(): a signal for one thread. */
static int sys_tkill( thread_id hThread, int nSigNum )
{
	if ( hThread <= 0 )
	{
		return ( -EINVAL );
	}
	return ( sys_kill( hThread, nSigNum ) );
}

/** rt_sigprocmask(): the kernel's signal set is that of Linux, 64 signals. */
static int sys_rt_sigprocmask( int nHow, const sigset_t *pSet, sigset_t *pOldSet, size_t nSetSize )
{
	if ( nSetSize != sizeof( sigset_t ) )
	{
		return ( -EINVAL );
	}
	return ( sys_sigprocmask( nHow, pSet, pOldSet ) );
}

/**
 * fcntl64(). The commands up to F_SETFL have the numbers of the native call.
 * The lock commands are those for 64-bit offsets, whose structure is the
 * native struct flock. Not here: F_SETOWN, F_GETOWN and the signal commands,
 * which the kernel does not have.
 */
static int sys_fcntl64( int nFile, int nCmd, int nArg )
{
	int nResult;

	switch ( nCmd )
	{
	case F_DUPFD:
	case F_GETFD:
	case F_SETFD:
	case F_SETFL:
	case F_GETLK:
	case F_SETLK:
	case F_SETLKW:
		return ( sys_fcntl( nFile, nCmd, nArg ) );
	case F_GETFL:
		nResult = sys_fcntl( nFile, F_GETFL, 0 );
		return ( ( nResult < 0 ) ? nResult : ( nResult | O_LARGEFILE ) );
	case F_DUPFD_CLOEXEC:
		nResult = sys_fcntl( nFile, F_DUPFD, nArg );
		if ( nResult >= 0 )
		{
			sys_fcntl( nResult, F_SETFD, FD_CLOEXEC );
		}
		return ( nResult );
	case F_GETPIPE_SZ:	/* pipes have one size */
	{
		struct stat sStat;

		nResult = stat_at( nFile, NULL, true, &sStat );
		if ( nResult >= 0 )
		{
			nResult = S_ISFIFO( sStat.st_mode ) ? PIPE_BUF : -EBADF;
		}
		return ( nResult );
	}
	default:
		printk( "fcntl64(): command %d is not implemented\n", nCmd );
		return ( -EINVAL );
	}
}

/** _llseek(): the same call as the native one with the arguments in another order. */
static int sys_llseek( int nFile, uint32 nOffHigh, uint32 nOffLow, off_t *pnNewPos, int nMode )
{
	return ( sys_lseek( nFile, nOffLow, nOffHigh, nMode, pnNewPos ) );
}

/**
 * statx(): for a path, which may be relative to an open directory, or for
 * an open file (an empty path with AT_EMPTY_PATH). No file system reports
 * the blocks that a file takes, so that number comes from its size.
 */
static int sys_statx( int nDir, const char *a_pzPath, int nFlags, uint32 nMask, struct linux_statx *psUserStat )
{
	struct linux_statx sResult;
	struct stat sStat;
	char *pzPath;
	int nError;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( nDir == LINUX_AT_FDCWD )
	{
		nDir = -1;
	}
	else if ( nDir < 0 )
	{
		kfree( pzPath );
		return ( -EBADF );
	}
	if ( pzPath[0] != '\0' )
	{
		nError = stat_at( nDir, pzPath, ( nFlags & LINUX_AT_SYMLINK_NOFOLLOW ) == 0, &sStat );
	}
	else if ( ( nFlags & LINUX_AT_EMPTY_PATH ) == 0 )
	{
		nError = -ENOENT;
	}
	else if ( nDir < 0 )
	{
		nError = stat_at( -1, ".", true, &sStat );
	}
	else
	{
		nError = stat_at( nDir, NULL, true, &sStat );
	}
	kfree( pzPath );
	if ( nError < 0 )
	{
		return ( nError );
	}
	memset( &sResult, 0, sizeof( sResult ) );
	sResult.stx_mask = LINUX_STATX_BASIC_STATS;
	sResult.stx_blksize = sStat.st_blksize;
	sResult.stx_nlink = sStat.st_nlink;
	sResult.stx_uid = sStat.st_uid;
	sResult.stx_gid = sStat.st_gid;
	sResult.stx_mode = sStat.st_mode;
	sResult.stx_ino = sStat.st_ino;
	sResult.stx_size = sStat.st_size;
	sResult.stx_blocks = ( sStat.st_size + 511 ) / 512;
	sResult.stx_atime.tv_sec = sStat.st_atim.tv_sec;
	sResult.stx_atime.tv_nsec = sStat.st_atim.tv_nsec;
	sResult.stx_ctime.tv_sec = sStat.st_ctim.tv_sec;
	sResult.stx_ctime.tv_nsec = sStat.st_ctim.tv_nsec;
	sResult.stx_mtime.tv_sec = sStat.st_mtim.tv_sec;
	sResult.stx_mtime.tv_nsec = sStat.st_mtim.tv_nsec;
	sResult.stx_rdev_minor = sStat.st_rdev;
	sResult.stx_dev_minor = sStat.st_dev;

	if ( memcpy_to_user( psUserStat, &sResult, sizeof( sResult ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/**
 * getdents64(): as many entries as fit. The type of an entry is not known
 * here (DT_UNKNOWN).
 */
static int sys_getdents64( int nFile, void *pBuffer, uint32 nSize )
{
	struct linux_dirent64 sEntry;
	struct kernel_dirent sNative;
	uint32 nUsed = 0;
	int nError;

	/* An entry that has been read cannot be put back: stop while the largest one still fits */
	while ( nSize - nUsed >= sizeof( sEntry ) )
	{
		nError = do_getdents( false, nFile, &sNative, sizeof( sNative ) );
		if ( nError < 0 )
		{
			return ( nUsed > 0 ? nUsed : nError );
		}
		if ( nError == 0 )
		{
			return ( nUsed );
		}
		sEntry.d_ino = sNative.d_ino;
		sEntry.d_reclen = ( offsetof( struct linux_dirent64, d_name ) + sNative.d_namlen + 1 + 7 ) & ~7;
		sEntry.d_off = nUsed + sEntry.d_reclen;
		sEntry.d_type = 0;
		memset( sEntry.d_name, 0, sizeof( sEntry.d_name ) );
		memcpy( sEntry.d_name, sNative.d_name, sNative.d_namlen );

		if ( memcpy_to_user( ( char * )pBuffer + nUsed, &sEntry, sEntry.d_reclen ) < 0 )
		{
			return ( -EFAULT );
		}
		nUsed += sEntry.d_reclen;
	}
	return ( nUsed > 0 ? nUsed : -EINVAL );
}

/**
 * brk(): sets the end of the heap and returns it, or returns the current
 * end if the heap cannot be changed. The heap is the area of sys_sbrk().
 */
static uint32 sys_brk( uint32 nNewBrk )
{
	Process_s *psProc = CURRENT_PROC;
	uint32 nBase = AREA_FIRST_USER_ADDRESS + 128 * 1024 * 1024;	/* where sys_sbrk() puts the heap */
	uint32 nMapped = 0;
	uint32 nWanted;
	AreaInfo_s sInfo;

	if ( psProc->pr_nHeapArea != -1 && get_area_info( psProc->pr_nHeapArea, &sInfo ) >= 0 )
	{
		nBase = ( uint32 )sInfo.pAddress;
		nMapped = sInfo.nSize;
	}
	if ( psProc->pr_nBrk == 0 )
	{
		psProc->pr_nBrk = nBase;
	}
	if ( nNewBrk < nBase )
	{
		return ( psProc->pr_nBrk );
	}
	nWanted = ( nNewBrk - nBase + PAGE_SIZE - 1 ) & PAGE_MASK;
	if ( nWanted != nMapped )
	{
		if ( sys_sbrk( nWanted - nMapped ) == ( void * )-1 )
		{
			return ( psProc->pr_nBrk );
		}
		if ( nMapped == 0 )
		{
			/* a new heap: it must lie where the program was told it starts */
			if ( get_area_info( psProc->pr_nHeapArea, &sInfo ) < 0 || ( uint32 )sInfo.pAddress != nBase )
			{
				sys_sbrk( -nWanted );
				return ( psProc->pr_nBrk );
			}
		}
	}
	psProc->pr_nBrk = nNewBrk;
	return ( nNewBrk );
}

/** pread64() and pwrite64(): the position comes in two halves */
static int sys_pread64( int nFile, void *pBuffer, size_t nLength, uint32 nPosLow, uint32 nPosHigh )
{
	return ( sys_read_pos( nFile, ( ( off_t )nPosHigh << 32 ) | nPosLow, pBuffer, nLength ) );
}

static int sys_pwrite64( int nFile, const void *pBuffer, size_t nLength, uint32 nPosLow, uint32 nPosHigh )
{
	return ( sys_write_pos( nFile, ( ( off_t )nPosHigh << 32 ) | nPosLow, pBuffer, nLength ) );
}

/**
 * preadv() and pwritev(), and preadv2() and pwritev2() with no flags but
 * RWF_NOAPPEND, which musl's pwrite() asks for: a write at the position
 * given is what is done anyway. A position of -1 is the file's own, for
 * the second pair.
 */
#define LINUX_RWF_NOAPPEND	0x00000020

static ssize_t sys_preadv( int nFile, const struct iovec *psVector, int nCount, uint32 nPosLow, uint32 nPosHigh )
{
	return ( sys_readv_pos( nFile, ( ( off_t )nPosHigh << 32 ) | nPosLow, psVector, nCount ) );
}

static ssize_t sys_pwritev( int nFile, const struct iovec *psVector, int nCount, uint32 nPosLow, uint32 nPosHigh )
{
	return ( sys_writev_pos( nFile, ( ( off_t )nPosHigh << 32 ) | nPosLow, psVector, nCount ) );
}

static ssize_t sys_preadv2( int nFile, const struct iovec *psVector, int nCount, uint32 nPosLow, uint32 nPosHigh, int nFlags )
{
	off_t nPos = ( ( off_t )nPosHigh << 32 ) | nPosLow;

	if ( nFlags & ~LINUX_RWF_NOAPPEND )
	{
		return ( -EOPNOTSUPP );
	}
	if ( nPos == -1 )
	{
		return ( sys_readv( nFile, psVector, nCount ) );
	}
	return ( sys_readv_pos( nFile, nPos, psVector, nCount ) );
}

static ssize_t sys_pwritev2( int nFile, const struct iovec *psVector, int nCount, uint32 nPosLow, uint32 nPosHigh, int nFlags )
{
	off_t nPos = ( ( off_t )nPosHigh << 32 ) | nPosLow;

	if ( nFlags & ~LINUX_RWF_NOAPPEND )
	{
		return ( -EOPNOTSUPP );
	}
	if ( nPos == -1 )
	{
		return ( sys_writev( nFile, psVector, nCount ) );
	}
	return ( sys_writev_pos( nFile, nPos, psVector, nCount ) );
}

/* True for a range of whole pages in the memory of programs */
static bool linux_is_user_range( uint32 nAddress, uint32 nSize )
{
	return ( ( nAddress & ~PAGE_MASK ) == 0 && nAddress >= AREA_FIRST_USER_ADDRESS && nAddress + ( nSize - 1 ) >= nAddress && nAddress + ( nSize - 1 ) <= AREA_LAST_USER_ADDRESS );
}

/**
 * mmap2(), for private memory: zeroed, or with what a regular file holds.
 * Without MAP_FIXED the kernel chooses the address. A shared mapping is
 * taken only of a file and only for reading, where it is the same as a
 * private one as long as nobody writes the file. Not yet: shared memory.
 */
static uint32 sys_mmap2( uint32 nAddress, uint32 nSize, int nProtection, int nFlags, int nFile, uint32 nPageOffset )
{
	uintptr_t nMapped = nAddress;
	File_s *psFile = NULL;
	size_t nFileSize = 0;
	status_t nError;

	if ( ( nFlags & MAP_SHARED ) && ( ( nFlags & MAP_ANONYMOUS ) || ( nProtection & AREA_WRITE ) ) )
	{
		printk( "mmap2(): shared memory is not implemented (flags %x)\n", nFlags );
		return ( -EINVAL );
	}
	if ( nSize == 0 || nSize > 0xfffff000 )
	{
		return ( ( nSize == 0 ) ? -EINVAL : -ENOMEM );
	}
	nSize = ( nSize + PAGE_SIZE - 1 ) & PAGE_MASK;
	if ( ( nFlags & MAP_FIXED ) && linux_is_user_range( nAddress, nSize ) == false )
	{
		return ( ( nAddress & ~PAGE_MASK ) ? -EINVAL : -ENOMEM );
	}
	/* PROT_READ, PROT_WRITE and PROT_EXEC have the values of AREA_READ, AREA_WRITE and AREA_EXEC.
	 * Memory that can be written can be read.
	 */
	if ( nProtection & AREA_WRITE )
	{
		nProtection |= AREA_READ;
	}
	if ( ( nFlags & MAP_ANONYMOUS ) == 0 )
	{
		struct stat sStat;
		off_t nOffset = ( off_t )nPageOffset << PAGE_SHIFT;

		psFile = get_fd( false, nFile );
		if ( psFile == NULL )
		{
			return ( -EBADF );
		}
		if ( ( psFile->f_nMode & O_ACCMODE ) == O_WRONLY )
		{
			put_fd( psFile );
			return ( -EACCES );
		}
		nError = stat_file( psFile, &sStat );
		if ( nError < 0 || psFile->f_nType != FDT_FILE || !S_ISREG( sStat.st_mode ) )
		{
			put_fd( psFile );
			return ( ( nError < 0 ) ? nError : -ENODEV );
		}
		if ( nOffset < sStat.st_size )
		{
			nFileSize = min( ( off_t )nSize, sStat.st_size - nOffset );
		}
	}
	bool bPopulate = ( nFlags & ( MAP_TYPE | MAP_ANONYMOUS | MAP_POPULATE | MAP_NONBLOCK ) ) ==
	                 ( MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE );
	nError = map_memory( &nMapped, nSize, nProtection & AREA_FULL_ACCESS, ( nFlags & MAP_FIXED ) != 0,
	                     bPopulate, psFile, ( off_t )nPageOffset << PAGE_SHIFT, nFileSize );
	if ( psFile != NULL )
	{
		put_fd( psFile );
	}
	if ( nError < 0 )
	{
		return ( ( nError == -EINVAL ) ? -EINVAL : -ENOMEM );
	}
	return ( nMapped );
}

/* mremap of an entire private anonymous mapping. No fixed target or alias. */
static uint32 sys_linux_mremap( uint32 nAddress, uint32 nOldSize, uint32 nNewSize, uint32 nFlags )
{
	const uint32 nMayMove = 1;
	uintptr_t nResult = nAddress;
	status_t nError;

	if ( ( nFlags & ~nMayMove ) || ( nAddress & ~PAGE_MASK ) || !nOldSize || !nNewSize )
		return ( -EINVAL );
	if ( nOldSize > PAGE_MASK || nNewSize > AREA_LAST_USER_ADDRESS - AREA_FIRST_USER_ADDRESS + 1 )
		return ( -ENOMEM );
	nOldSize = ( nOldSize + PAGE_SIZE - 1 ) & PAGE_MASK;
	nNewSize = ( nNewSize + PAGE_SIZE - 1 ) & PAGE_MASK;
	if ( !linux_is_user_range( nAddress, nOldSize ) )
		return ( -EFAULT );
	nError = resize_mapping( &nResult, nOldSize, nNewSize, nFlags & nMayMove );
	if ( nError < 0 )
		return ( nError );
	return ( nResult );
}

/** munmap(): of whole mappings, parts of them and several at once */
static int sys_linux_munmap( uint32 nAddress, uint32 nSize )
{
	if ( nSize == 0 || nSize > 0xfffff000 )
	{
		return ( -EINVAL );
	}
	nSize = ( nSize + PAGE_SIZE - 1 ) & PAGE_MASK;
	if ( linux_is_user_range( nAddress, nSize ) == false )
	{
		return ( -EINVAL );
	}
	return ( unmap_memory( nAddress, nSize ) );
}

/** mprotect(), also of a part of a mapping */
static int sys_linux_mprotect( uint32 nAddress, uint32 nSize, int nProtection )
{
	if ( ( nProtection & ~AREA_FULL_ACCESS ) != 0 || nSize > 0xfffff000 )
	{
		return ( -EINVAL );
	}
	nSize = ( nSize + PAGE_SIZE - 1 ) & PAGE_MASK;
	if ( nSize == 0 )
	{
		return ( ( nAddress & ~PAGE_MASK ) ? -EINVAL : 0 );
	}
	if ( linux_is_user_range( nAddress, nSize ) == false )
	{
		return ( ( nAddress & ~PAGE_MASK ) ? -EINVAL : -ENOMEM );
	}
	if ( nProtection & AREA_WRITE )
	{
		nProtection |= AREA_READ;
	}
	return ( protect_memory( nAddress, nSize, nProtection ) );
}


/*
 * Calls of the kernel that Linux has with the same arguments and meaning.
 * User and group ids are 32 bits wide here, so these are the "32" calls of
 * Linux for i386.
 */
int sys_chdir( const char *pzPath );
int sys_fchdir( int nFile );
int sys_chmod( const char *pzPath, mode_t nMode );
int sys_fchmod( int nFile, mode_t nMode );
int sys_chown( const char *pzPath, uid_t nUID, gid_t nGID );
unsigned int sys_alarm( const unsigned int nSeconds );
int sys_setitimer( int nWhich, struct kernel_itimerval *psNew, struct kernel_itimerval *psOld );
int sys_getitimer( int nWhich, struct kernel_itimerval *psValue );
int sys_fchown( int nFile, uid_t nUID, gid_t nGID );
int sys_access( const char *pzPath, int nMode );
int sys_sync( void );
int sys_unmount( const char *pzPath, bool bForce );
int sys_reboot( void );
int sys_apm_poweroff( void );
int sys_fsync( int nFile );
int sys_rename( const char *pzOldName, const char *pzNewName );
int sys_mkdir( const char *pzPath, mode_t nMode );
int sys_rmdir( const char *pzPath );
int sys_dup( int nOldFile );
int sys_umask( int nMask );
int sys_symlink( const char *pzSrc, const char *pzDst );
int sys_readlink( const char *pzPath, char *pzBuffer, size_t nBufSize );
int sys_truncate( const char *pzPath, uint32 nLenLow, uint32 nLenHigh );
int sys_ftruncate( int nFile, uint32 nLenLow, uint32 nLenHigh );
uid_t sys_getuid( void );
uid_t sys_geteuid( void );
gid_t sys_getgid( void );
gid_t sys_getegid( void );
int sys_setuid( uid_t uid );
int sys_setgid( gid_t gid );
int sys_setreuid( uid_t ruid, uid_t euid );
int sys_setregid( gid_t rgid, gid_t egid );
int sys_setresuid( uid_t ruid, uid_t euid, uid_t suid );
int sys_setresgid( gid_t rgid, gid_t egid, gid_t sgid );
int sys_getresuid( uid_t *ruid, uid_t *euid, uid_t *suid );
int sys_getresgid( gid_t *rgid, gid_t *egid, gid_t *sgid );
int sys_getgroups( int gidsetsize, gid_t *grouplist );
int sys_setgroups( int gidsetsize, gid_t *grouplist );
int sys_setpgid( pid_t hDest, pid_t hGroup );
int sys_getpgid( pid_t hPid );
pid_t sys_getpgrp( void );
int sys_setsid( void );
int sys_getsid( pid_t hPid );

/** struct __kernel_timespec: 64-bit seconds on every machine */
struct linux_timespec64
{
	int64 tv_sec;
	int64 tv_nsec;
};

enum
{
	LINUX_CLOCK_REALTIME = 0,
	LINUX_CLOCK_MONOTONIC = 1,
	LINUX_CLOCK_PROCESS_CPUTIME_ID = 2,
	LINUX_CLOCK_THREAD_CPUTIME_ID = 3,
	LINUX_CLOCK_MONOTONIC_RAW = 4,
	LINUX_CLOCK_REALTIME_COARSE = 5,
	LINUX_CLOCK_MONOTONIC_COARSE = 6,
	LINUX_CLOCK_BOOTTIME = 7,
	LINUX_TIMER_ABSTIME = 1,
	LINUX_RLIMIT_STACK = 3,
	LINUX_RLIMIT_NOFILE = 7,
	LINUX_RLIM_NLIMITS = 16,
	LINUX_RUSAGE_SELF = 0,
	LINUX_RUSAGE_CHILDREN = -1,
	LINUX_RUSAGE_THREAD = 1,
	LINUX_AF_UNIX = 1,
	LINUX_AT_EACCESS = 0x200
};

/** The time of a clock in microseconds, or a negative error. */
static int64 clock_time( int nClock )
{
	switch ( nClock )
	{
	case LINUX_CLOCK_REALTIME:
	case LINUX_CLOCK_REALTIME_COARSE:
		return ( get_real_time() );
	case LINUX_CLOCK_MONOTONIC:
	case LINUX_CLOCK_MONOTONIC_RAW:
	case LINUX_CLOCK_MONOTONIC_COARSE:
	case LINUX_CLOCK_BOOTTIME:
		return ( get_system_time() );
	case LINUX_CLOCK_PROCESS_CPUTIME_ID:	/* one thread, until thread creation is here */
	case LINUX_CLOCK_THREAD_CPUTIME_ID:
		return ( CURRENT_THREAD->tr_nCPUTime );
	default:
		return ( -EINVAL );
	}
}

/** clock_gettime64(). The clocks tick in microseconds. */
static int sys_clock_gettime64( int nClock, struct linux_timespec64 *psUserTime )
{
	struct linux_timespec64 sTime;
	int64 nTime = clock_time( nClock );

	if ( nTime < 0 )
	{
		return ( nTime );
	}
	sTime.tv_sec = nTime / 1000000;
	sTime.tv_nsec = ( nTime % 1000000 ) * 1000;
	if ( memcpy_to_user( psUserTime, &sTime, sizeof( sTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

static int sys_clock_getres64( int nClock, struct linux_timespec64 *psUserTime )
{
	struct linux_timespec64 sTime = { 0, 1000 };

	if ( clock_time( nClock ) < 0 )
	{
		return ( -EINVAL );
	}
	if ( psUserTime != NULL && memcpy_to_user( psUserTime, &sTime, sizeof( sTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/* clock_settime64(): only the time of day can be set, and only by the super
 * user. The time since the boot goes on unchanged.
 */
static int linux_clock_settime( int nClock, const struct linux_timespec64 *psTime )
{
	if ( nClock != LINUX_CLOCK_REALTIME || psTime->tv_sec < 0 || psTime->tv_sec >= 1000000000000LL ||
	     psTime->tv_nsec < 0 || psTime->tv_nsec >= 1000000000 )
	{
		return ( -EINVAL );
	}
	if ( is_root( false ) == false )
	{
		return ( -EPERM );
	}
	set_real_time( psTime->tv_sec * 1000000 + psTime->tv_nsec / 1000 );
	return ( 0 );
}

static int sys_clock_settime( int nClock, const long *pnUserTime )
{
	struct linux_timespec64 sTime;
	long anTime[2];

	if ( memcpy_from_user( anTime, pnUserTime, sizeof( anTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	sTime.tv_sec = anTime[0];
	sTime.tv_nsec = anTime[1];
	return ( linux_clock_settime( nClock, &sTime ) );
}

static int sys_clock_settime64( int nClock, const struct linux_timespec64 *psUserTime )
{
	struct linux_timespec64 sTime;

	if ( memcpy_from_user( &sTime, psUserTime, sizeof( sTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( linux_clock_settime( nClock, &sTime ) );
}

/* Sleeps for a time, or until a time of the clock with TIMER_ABSTIME. A
 * signal ends it with -EINTR; the time left is then put into *psTime, and
 * *pbLeft is set, for a sleep that is not absolute.
 */
static int linux_clock_nanosleep( int nClock, int nFlags, struct linux_timespec64 *psTime, bool *pbLeft )
{
	int64 nNow = clock_time( nClock );
	int64 nDelay;
	int64 nEnd;
	int64 nLeft;

	*pbLeft = false;
	if ( nNow < 0 || nClock == LINUX_CLOCK_PROCESS_CPUTIME_ID || nClock == LINUX_CLOCK_THREAD_CPUTIME_ID )
	{
		return ( -EINVAL );
	}
	if ( psTime->tv_sec < 0 || psTime->tv_nsec < 0 || psTime->tv_nsec >= 1000000000 )
	{
		return ( -EINVAL );
	}
	nDelay = psTime->tv_sec * 1000000 + ( psTime->tv_nsec + 999 ) / 1000;
	if ( nFlags & LINUX_TIMER_ABSTIME )
	{
		nDelay -= nNow;
	}
	if ( nDelay <= 0 )
	{
		return ( 0 );
	}
	nEnd = get_system_time() + nDelay;
	if ( sys_snooze( nDelay ) >= 0 )
	{
		return ( 0 );
	}
	if ( ( nFlags & LINUX_TIMER_ABSTIME ) == 0 )
	{
		nLeft = nEnd - get_system_time();
		if ( nLeft < 0 )
		{
			nLeft = 0;
		}
		psTime->tv_sec = nLeft / 1000000;
		psTime->tv_nsec = ( nLeft % 1000000 ) * 1000;
		*pbLeft = true;
	}
	return ( -EINTR );
}

/** clock_nanosleep_time64() */
static int sys_clock_nanosleep64( int nClock, int nFlags, const struct linux_timespec64 *psUserTime, struct linux_timespec64 *psUserLeft )
{
	struct linux_timespec64 sTime;
	bool bLeft;
	int nError;

	if ( memcpy_from_user( &sTime, psUserTime, sizeof( sTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	nError = linux_clock_nanosleep( nClock, nFlags, &sTime, &bLeft );
	if ( bLeft && psUserLeft != NULL && memcpy_to_user( psUserLeft, &sTime, sizeof( sTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( nError );
}

/** clock_nanosleep(), with seconds of 32 bits: the C library uses it when the time fits */
static int sys_clock_nanosleep( int nClock, int nFlags, const long *pnUserTime, long *pnUserLeft )
{
	struct linux_timespec64 sTime;
	long anTime[2];
	bool bLeft;
	int nError;

	if ( memcpy_from_user( anTime, pnUserTime, sizeof( anTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	sTime.tv_sec = anTime[0];
	sTime.tv_nsec = anTime[1];
	nError = linux_clock_nanosleep( nClock, nFlags, &sTime, &bLeft );
	anTime[0] = sTime.tv_sec;
	anTime[1] = sTime.tv_nsec;
	if ( bLeft && pnUserLeft != NULL && memcpy_to_user( pnUserLeft, anTime, sizeof( anTime ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( nError );
}

/** nanosleep() */
static int sys_linux_nanosleep( const long *pnUserTime, long *pnUserLeft )
{
	return ( sys_clock_nanosleep( LINUX_CLOCK_REALTIME, 0, pnUserTime, pnUserLeft ) );
}

/** sched_yield(): the thread gives up the rest of its time, so that all that are ready run before it */
static int sys_sched_yield( void )
{
	CURRENT_THREAD->tr_nQuantum = 0;
	Schedule();
	return ( 0 );
}

/** pause(): waits for a signal with the mask as it is. */
static int sys_pause( void )
{
	return ( do_sigsuspend( CURRENT_THREAD->tr_sSigBlock ) );
}

/** struct new_utsname */
struct linux_utsname
{
	char sysname[65];
	char nodename[65];
	char release[65];
	char version[65];
	char machine[65];
	char domainname[65];
};

/* The host name, "localhost" until sethostname() sets it: init sets it from
 * /etc/hostname, and the admin service when the user changes it. */
static SPIN_LOCK( g_sHostNameLock, "hostname_slock" );
static char g_zHostName[65] = "localhost";

/**
 * sethostname(): up to 64 bytes, by the super user only, as Linux.
 */
static int sys_sethostname( const char *pzUserName, int nLen )
{
	char zName[65];
	uint32 nFlags;

	if ( is_root( false ) == false )
	{
		return ( -EPERM );
	}
	if ( nLen < 0 || nLen > 64 )
	{
		return ( -EINVAL );
	}
	if ( memcpy_from_user( zName, pzUserName, nLen ) < 0 )
	{
		return ( -EFAULT );
	}
	zName[nLen] = 0;
	spinlock_cli( &g_sHostNameLock, nFlags );
	memcpy( g_zHostName, zName, nLen + 1 );
	spinunlock_restore( &g_sHostNameLock, nFlags );
	return ( 0 );
}

/**
 * uname(). The node name is the host name (sethostname()).
 */
static int sys_uname( struct linux_utsname *psUserName )
{
	struct linux_utsname *psName = kmalloc( sizeof( *psName ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );
	system_info *psInfo = kmalloc( sizeof( *psInfo ), MEMF_KERNEL | MEMF_CLEAR | MEMF_OKTOFAIL );
	int nError = -ENOMEM;

	if ( psName != NULL && psInfo != NULL )
	{
		get_system_info( psInfo, SYS_INFO_VERSION );
		strcpy( psName->sysname, "Syllable" );
		uint32 nFlags;

		spinlock_cli( &g_sHostNameLock, nFlags );
		strcpy( psName->nodename, g_zHostName );
		spinunlock_restore( &g_sHostNameLock, nFlags );
		sprintf( psName->release, "%d.%d.%d", ( int )( ( psInfo->nKernelVersion >> 32 ) & 0xffff ), ( int )( ( psInfo->nKernelVersion >> 16 ) & 0xffff ), ( int )( psInfo->nKernelVersion & 0xffff ) );
		strncpy( psName->version, psInfo->zKernelBuildDate, sizeof( psName->version ) - 1 );
		strcpy( psName->machine, "i686" );
		strcpy( psName->domainname, "(none)" );
		nError = ( memcpy_to_user( psUserName, psName, sizeof( *psName ) ) < 0 ) ? -EFAULT : 0;
	}
	if ( psName != NULL )
	{
		kfree( psName );
	}
	if ( psInfo != NULL )
	{
		kfree( psInfo );
	}
	return ( nError );
}

/**
 * getcwd(): the path of the current directory, and its length with the
 * terminating 0.
 */
static int sys_getcwd( char *pzUserBuffer, uint32 nSize )
{
	IoContext_s *psCtx = get_current_iocxt( false );
	Inode_s *psDir;
	char *pzPath;
	int nLength;

	pzPath = kmalloc( PATH_MAX, MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( pzPath == NULL )
	{
		return ( -ENOMEM );
	}
	LOCK( psCtx->ic_hLock );
	psDir = psCtx->ic_psCurDir;
	atomic_inc( &psDir->i_nCount );
	UNLOCK( psCtx->ic_hLock );

	if ( psDir == psCtx->ic_psRootDir )
	{
		strcpy( pzPath, "/" );
		nLength = 1;
	}
	else
	{
		nLength = get_dirname( psDir, pzPath, PATH_MAX - 1 );
		if ( nLength >= 0 )
		{
			pzPath[nLength] = '\0';
		}
	}
	put_inode( psDir );

	if ( nLength >= 0 )
	{
		if ( nLength + 1 > nSize )
		{
			nLength = -ERANGE;
		}
		else
		{
			nLength = ( memcpy_to_user( pzUserBuffer, pzPath, nLength + 1 ) < 0 ) ? -EFAULT : nLength + 1;
		}
	}
	kfree( pzPath );
	return ( nLength );
}

/** struct rlimit64 */
struct linux_rlimit64
{
	uint64 rlim_cur;
	uint64 rlim_max;
};

/**
 * prlimit64(), for the calling process. The kernel enforces no limits: all
 * are reported as unlimited but the stack, which has a fixed size, and
 * setting one to anything else fails.
 */
static int sys_prlimit64( pid_t hPid, int nResource, const struct linux_rlimit64 *psUserNew, struct linux_rlimit64 *psUserOld )
{
	struct linux_rlimit64 sLimit = { ~0ULL, ~0ULL };
	struct linux_rlimit64 sNew;

	if ( hPid != 0 && hPid != sys_linux_getpid() )
	{
		return ( -ESRCH );
	}
	if ( nResource < 0 || nResource >= LINUX_RLIM_NLIMITS )
	{
		return ( -EINVAL );
	}
	if ( nResource == LINUX_RLIMIT_STACK )
	{
		sLimit.rlim_cur = sLimit.rlim_max = MAIN_THREAD_STACK_SIZE;
	}
	if ( psUserNew != NULL )
	{
		if ( memcpy_from_user( &sNew, psUserNew, sizeof( sNew ) ) < 0 )
		{
			return ( -EFAULT );
		}
		if ( sNew.rlim_cur != sLimit.rlim_cur || sNew.rlim_max != sLimit.rlim_max )
		{
			return ( -EPERM );
		}
	}
	if ( psUserOld != NULL && memcpy_to_user( psUserOld, &sLimit, sizeof( sLimit ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/* setpriority() and getpriority() for PRIO_PROCESS, which on Linux is one
 * thread, named by its id (0: the caller). Linux's nice values, -20 to 19,
 * are Syllable's priorities, -5 times the nice value: 0 is NORMAL_PRIORITY,
 * -10 DISPLAY_PRIORITY, -20 URGENT_DISPLAY_PRIORITY and 19 close to
 * IDLE_PRIORITY. A priority between those is read as the nice value below
 * it. As on Linux, only the super user raises a priority or changes that of
 * another user's thread.
 */
#define LINUX_PRIO_PROCESS	0

static int linux_nice_to_priority( int nNice )
{
	return ( -5 * nNice );
}

static int linux_priority_to_nice( int nPriority )
{
	int nNice = ( nPriority >= 0 ) ? -( nPriority / 5 ) : ( -nPriority + 4 ) / 5;

	return ( ( nNice < -20 ) ? -20 : ( ( nNice > 19 ) ? 19 : nNice ) );
}

static int sys_linux_setpriority( int nWhich, int nWho, int nNice )
{
	Process_s *psCaller = CURRENT_PROC;
	Thread_s *psThread;
	int nPriority;
	int nError = 0;
	int nFlg;

	if ( nWhich != LINUX_PRIO_PROCESS )
	{
		return ( -EINVAL );
	}
	nNice = ( nNice < -20 ) ? -20 : ( ( nNice > 19 ) ? 19 : nNice );
	nPriority = linux_nice_to_priority( nNice );
	if ( nWho == 0 )
	{
		nWho = CURRENT_THREAD->tr_hThreadID;
	}
	nFlg = cli();
	sched_lock();
	psThread = get_thread_by_handle( nWho );
	if ( psThread == NULL )
	{
		nError = -ESRCH;
	}
	else if ( psCaller->pr_nEUID != 0 && psCaller->pr_nEUID != psThread->tr_psProcess->pr_nUID && psCaller->pr_nEUID != psThread->tr_psProcess->pr_nEUID )
	{
		nError = -EPERM;
	}
	else if ( psCaller->pr_nEUID != 0 && nPriority > psThread->tr_nPriority )
	{
		nError = -EACCES;
	}
	else
	{
		psThread->tr_nPriority = nPriority;
	}
	sched_unlock();
	put_cpu_flags( nFlg );
	if ( nError == 0 )
	{
		Schedule();
	}
	return ( nError );
}

/* As Linux's call gives it: 20 minus the nice value, so that it is never
 * negative. The C library turns it back.
 */
static int sys_linux_getpriority( int nWhich, int nWho )
{
	Thread_s *psThread;
	int nResult;
	int nFlg;

	if ( nWhich != LINUX_PRIO_PROCESS )
	{
		return ( -EINVAL );
	}
	if ( nWho == 0 )
	{
		nWho = CURRENT_THREAD->tr_hThreadID;
	}
	nFlg = cli();
	sched_lock();
	psThread = get_thread_by_handle( nWho );
	nResult = ( psThread == NULL ) ? -ESRCH : 20 - linux_priority_to_nice( psThread->tr_nPriority );
	sched_unlock();
	put_cpu_flags( nFlg );
	return ( nResult );
}

/* prctl(): only the name of the calling thread, at most 15 characters, as
 * Linux keeps it.
 */
#define LINUX_PR_SET_NAME	15
#define LINUX_PR_GET_NAME	16

static int sys_linux_prctl( int nOption, unsigned long nArg2 )
{
	char zName[16];
	int nError;
	int nFlg;

	switch ( nOption )
	{
	case LINUX_PR_SET_NAME:
		nError = strncpy_from_user( zName, ( const char * )nArg2, sizeof( zName ) - 1 );
		if ( nError < 0 )
		{
			return ( nError );
		}
		zName[sizeof( zName ) - 1] = '\0';
		return ( rename_thread( -1, zName ) );
	case LINUX_PR_GET_NAME:
		memset( zName, 0, sizeof( zName ) );
		nFlg = cli();
		sched_lock();
		strncpy( zName, CURRENT_THREAD->tr_zName, sizeof( zName ) - 1 );
		sched_unlock();
		put_cpu_flags( nFlg );
		if ( memcpy_to_user( ( void * )nArg2, zName, sizeof( zName ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( 0 );
	default:
		return ( -EINVAL );
	}
}

/**
 * reboot(), for the super user: starts the machine again or turns it off.
 * Unlike on Linux the kernel first ends every program, writes what is not
 * on disk yet and unmounts the file systems itself (kernel.c). To halt is
 * to turn off. There is no Ctrl-Alt-Del to switch on or off.
 */
static int sys_linux_reboot( uint32 nMagic1, uint32 nMagic2, uint32 nCommand, void *pArgument )
{
	if ( nMagic1 != 0xfee1dead || ( nMagic2 != 672274793 && nMagic2 != 85072278 && nMagic2 != 369367448 && nMagic2 != 537993216 ) )
	{
		return ( -EINVAL );
	}
	if ( is_root( false ) == false )
	{
		return ( -EPERM );
	}
	switch ( nCommand )
	{
	case 0x01234567:	/* LINUX_REBOOT_CMD_RESTART */
		return ( sys_reboot() );
	case 0x4321fedc:	/* LINUX_REBOOT_CMD_POWER_OFF */
	case 0xcdef0123:	/* LINUX_REBOOT_CMD_HALT */
		return ( sys_apm_poweroff() );
	}
	return ( -EINVAL );
}

/**
 * getrandom(): random numbers fit for keys. The generator never waits, so
 * the flags (GRND_NONBLOCK, GRND_RANDOM, GRND_INSECURE) change nothing.
 */
static int sys_getrandom( void *pBuffer, size_t nSize, unsigned int nFlags )
{
	uint8 anPart[256];
	size_t nDone;
	int nError = 0;

	if ( ( nFlags & ~7 ) != 0 )
	{
		return ( -EINVAL );
	}
	if ( nSize > 0x1ffffff )
	{
		nSize = 0x1ffffff;	/* as on Linux: the caller asks again for the rest */
	}
	for ( nDone = 0; nDone < nSize && nError >= 0; nDone += sizeof( anPart ) )
	{
		size_t nPart = ( nSize - nDone < sizeof( anPart ) ) ? nSize - nDone : sizeof( anPart );

		get_random_bytes( anPart, nPart );
		nError = memcpy_to_user( ( uint8 * )pBuffer + nDone, anPart, nPart );
	}
	memset( anPart, 0, sizeof( anPart ) );
	return ( ( nError < 0 ) ? -EFAULT : ( int )nSize );
}

/**
 * lchown(): chown() of a link itself.
 */
static int sys_lchown( const char *pzPath, uid_t nUID, gid_t nGID )
{
	return ( sys_fchownat( -1, pzPath, nUID, nGID, false ) );
}

/**
 * times(): the processor time of the caller, in hundredths of a second, as
 * getrusage() has it: of the calling thread, and nothing for its children.
 * \return the time since the system started, in the same unit.
 */
static int sys_times( int32 *pnUserTimes )
{
	Thread_s *psThread = CURRENT_THREAD;
	int32 anTimes[4] = { 0, 0, 0, 0 };

	anTimes[0] = ( psThread->tr_nCPUTime - psThread->tr_nSysTime ) / 10000;
	anTimes[1] = psThread->tr_nSysTime / 10000;
	if ( pnUserTimes != NULL && memcpy_to_user( pnUserTimes, anTimes, sizeof( anTimes ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( ( get_system_time() / 10000 ) & 0x7fffffff );
}

/**
 * getrusage(): the times and waits of the caller. The times of children that ended
 * are not added up anywhere, so RUSAGE_CHILDREN reports zero.
 */
static int sys_getrusage( int nWho, struct rusage *psUserUsage )
{
	Thread_s *psThread = CURRENT_THREAD;
	struct rusage sUsage;

	memset( &sUsage, 0, sizeof( sUsage ) );
	if ( nWho == LINUX_RUSAGE_SELF || nWho == LINUX_RUSAGE_THREAD )
	{
		int64 nUserTime = psThread->tr_nCPUTime - psThread->tr_nSysTime;

		sUsage.ru_utime.tv_sec = nUserTime / 1000000;
		sUsage.ru_utime.tv_usec = nUserTime % 1000000;
		sUsage.ru_stime.tv_sec = psThread->tr_nSysTime / 1000000;
		sUsage.ru_stime.tv_usec = psThread->tr_nSysTime % 1000000;
		sUsage.ru_nvcsw = psThread->tr_nWaits;
	}
	else if ( nWho != LINUX_RUSAGE_CHILDREN )
	{
		return ( -EINVAL );
	}
	if ( memcpy_to_user( psUserUsage, &sUsage, sizeof( sUsage ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

/*
 * Sockets. The kernel's own calls have the numbers and structures of
 * Linux, but its protocols read and write the caller's memory as it is
 * given to them. So addresses and message headers are copied here, and the
 * memory for the data is checked first.
 */
int sys_socket( int nFamily, int nType, int nProtocol );
int sys_bind( int nFile, const struct sockaddr *psAddr, int nAddrSize );
int sys_connect( int nFile, const struct sockaddr *psAddr, int nAddrSize );
int sys_listen( int nFile, int nQueueSize );
int sys_accept( int nFile, struct sockaddr *psAddr, int *pnSize );
int sys_getsockname( int nFile, struct sockaddr *psName, int *pnNameLen );
int sys_getpeername( int nFile, struct sockaddr *psName, int *pnNameLen );
int sys_setsockopt( int nFile, int nLevel, int nOptName, const void *pOptVal, int nOptLen );
int sys_getsockopt( int nFile, int nLevel, int nOptName, void *pOptVal, int nOptLen );
int sys_shutdown( int nFile, int nHow );

enum
{
	LINUX_SOCK_TYPE = 0xf,
	LINUX_SOCK_NONBLOCK = 04000,
	LINUX_SOCK_CLOEXEC = 02000000,
	LINUX_MSG_NOSIGNAL = 0x4000,
	LINUX_ADDRESS_MAX = 128,	/* sizeof( struct sockaddr_storage ) */
	LINUX_IOV_MAX = 1024,
	LINUX_CONTROL_MAX = 1024	/* what comes along with a message: room for 253 file descriptors */
};

/** SOCK_NONBLOCK and SOCK_CLOEXEC for a new socket. */
static void set_socket_flags( int nFile, int nFlags )
{
	if ( nFlags & LINUX_SOCK_CLOEXEC )
	{
		sys_fcntl( nFile, F_SETFD, FD_CLOEXEC );
	}
	if ( nFlags & LINUX_SOCK_NONBLOCK )
	{
		sys_fcntl( nFile, F_SETFL, O_NONBLOCK );
	}
}

/* The calls of the disk devices have numbers of their own in this kernel */
enum
{
	LINUX_BLKRRPART = 0x125f,		/* _IO( 0x12, 95 ) */
	LINUX_BLKGETSIZE64 = 0x80041272		/* _IOR( 0x12, 114, size_t ) */
};

static int sys_linux_ioctl( int nFile, int nCmd, void *pBuffer )
{
	switch ( nCmd )
	{
	case LINUX_BLKRRPART:
		nCmd = IOCTL_REREAD_PTABLE;
		break;
	case LINUX_BLKGETSIZE64:
		{
			off_t nSize;
			uint64 nValue;
			int nError = get_file_device_size( nFile, &nSize );

			if ( nError < 0 )
			{
				return ( nError );
			}
			nValue = nSize;
			return ( memcpy_to_user( pBuffer, &nValue, sizeof( nValue ) ) );
		}
	}
	return ( sys_ioctl( nFile, nCmd, pBuffer ) );
}

/** socket() */
static int sys_linux_socket( int nFamily, int nType, int nProtocol )
{
	int nFile;

	if ( ( nType & ~( LINUX_SOCK_TYPE | LINUX_SOCK_NONBLOCK | LINUX_SOCK_CLOEXEC ) ) != 0 )
	{
		return ( -EINVAL );
	}
	nFile = sys_socket( nFamily, nType & LINUX_SOCK_TYPE, nProtocol );
	if ( nFile >= 0 )
	{
		set_socket_flags( nFile, nType );
	}
	return ( nFile );
}

/** socketpair(): only local sockets come in pairs. */
static int sys_socketpair( int nFamily, int nType, int nProtocol, int *pnUserFiles )
{
	int anFiles[2];
	int nError;

	if ( nFamily != AF_UNIX )
	{
		return ( -EAFNOSUPPORT );
	}
	if ( ( nType & ~( LINUX_SOCK_TYPE | LINUX_SOCK_NONBLOCK | LINUX_SOCK_CLOEXEC ) ) != 0 )
	{
		return ( -EINVAL );
	}
	if ( nProtocol != 0 && nProtocol != AF_UNIX )
	{
		return ( -EPROTONOSUPPORT );
	}
	nError = local_socketpair( nType & LINUX_SOCK_TYPE, anFiles );
	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( memcpy_to_user( pnUserFiles, anFiles, sizeof( anFiles ) ) < 0 )
	{
		sys_close( anFiles[0] );
		sys_close( anFiles[1] );
		return ( -EFAULT );
	}
	set_socket_flags( anFiles[0], nType );
	set_socket_flags( anFiles[1], nType );
	return ( 0 );
}

/** Copies an address that a program gives. */
static int get_user_address( void *pAddress, const void *pUserAddress, int nSize )
{
	if ( nSize < 0 || nSize > LINUX_ADDRESS_MAX )
	{
		return ( -EINVAL );
	}
	return ( ( memcpy_from_user( pAddress, pUserAddress, nSize ) < 0 ) ? -EFAULT : 0 );
}

/**
 * Gives a program an address: as much of it as the program has room for,
 * and its whole size.
 */
static int put_user_address( const void *pAddress, int nSize, void *pUserAddress, int *pnUserSize )
{
	int nRoom;

	if ( memcpy_from_user( &nRoom, pnUserSize, sizeof( nRoom ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( nRoom < 0 )
	{
		return ( -EINVAL );
	}
	if ( nRoom > nSize )
	{
		nRoom = nSize;
	}
	if ( memcpy_to_user( pUserAddress, pAddress, nRoom ) < 0 || memcpy_to_user( pnUserSize, &nSize, sizeof( nSize ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( 0 );
}

static int sys_linux_bind( int nFile, const void *pUserAddress, int nSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	int nError = get_user_address( anAddress, pUserAddress, nSize );

	return ( ( nError < 0 ) ? nError : sys_bind( nFile, ( struct sockaddr * )anAddress, nSize ) );
}

static int sys_linux_connect( int nFile, const void *pUserAddress, int nSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	int nError = get_user_address( anAddress, pUserAddress, nSize );

	return ( ( nError < 0 ) ? nError : sys_connect( nFile, ( struct sockaddr * )anAddress, nSize ) );
}

static int sys_accept4( int nFile, void *pUserAddress, int *pnUserSize, int nFlags )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	int nSize = sizeof( anAddress );
	int nNewFile;

	if ( ( nFlags & ~( LINUX_SOCK_NONBLOCK | LINUX_SOCK_CLOEXEC ) ) != 0 )
	{
		return ( -EINVAL );
	}
	memset( anAddress, 0, sizeof( anAddress ) );
	nNewFile = sys_accept( nFile, ( struct sockaddr * )anAddress, &nSize );
	if ( nNewFile < 0 )
	{
		return ( nNewFile );
	}
	set_socket_flags( nNewFile, nFlags );
	if ( pUserAddress != NULL && put_user_address( anAddress, nSize, pUserAddress, pnUserSize ) < 0 )
	{
		sys_close( nNewFile );
		return ( -EFAULT );
	}
	return ( nNewFile );
}

static int sys_linux_getsockname( int nFile, void *pUserAddress, int *pnUserSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	int nSize = sizeof( anAddress );
	int nError;

	memset( anAddress, 0, sizeof( anAddress ) );
	nError = sys_getsockname( nFile, ( struct sockaddr * )anAddress, &nSize );
	return ( ( nError < 0 ) ? nError : put_user_address( anAddress, nSize, pUserAddress, pnUserSize ) );
}

static int sys_linux_getpeername( int nFile, void *pUserAddress, int *pnUserSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	int nSize = sizeof( anAddress );
	int nError;

	memset( anAddress, 0, sizeof( anAddress ) );
	nError = sys_getpeername( nFile, ( struct sockaddr * )anAddress, &nSize );
	return ( ( nError < 0 ) ? nError : put_user_address( anAddress, nSize, pUserAddress, pnUserSize ) );
}

/**
 * The flags of send and receive that the protocols know. MSG_NOSIGNAL asks
 * for nothing: writing to a closed connection sends no signal here.
 */
static int get_message_flags( int nLinuxFlags, int *pnFlags )
{
	*pnFlags = nLinuxFlags;
	if ( ( nLinuxFlags & ~( MSG_OOB | MSG_PEEK | MSG_DONTROUTE | MSG_DONTWAIT | MSG_NOSIGNAL | MSG_CMSG_CLOEXEC ) ) != 0 )
	{
		printk( "send or receive: flags %x are not implemented\n", nLinuxFlags );
		return ( -EINVAL );
	}
	return ( 0 );
}

static int sys_sendto( int nFile, const void *pBuffer, size_t nSize, int nLinuxFlags, const void *pUserAddress, int nAddressSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	struct iovec sVector = { ( void * )pBuffer, nSize };
	struct msghdr sMsg;
	int nFlags;
	int nError = get_message_flags( nLinuxFlags, &nFlags );

	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( verify_mem_area( pBuffer, nSize, false ) < 0 )
	{
		return ( -EFAULT );
	}
	memset( &sMsg, 0, sizeof( sMsg ) );
	sMsg.msg_iov = &sVector;
	sMsg.msg_iovlen = 1;
	if ( pUserAddress != NULL )
	{
		nError = get_user_address( anAddress, pUserAddress, nAddressSize );
		if ( nError < 0 )
		{
			return ( nError );
		}
		sMsg.msg_name = anAddress;
		sMsg.msg_namelen = nAddressSize;
	}
	return ( do_sendmsg( false, nFile, &sMsg, nFlags ) );
}

static int sys_recvfrom( int nFile, void *pBuffer, size_t nSize, int nLinuxFlags, void *pUserAddress, int *pnUserSize )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	struct iovec sVector = { pBuffer, nSize };
	struct msghdr sMsg;
	int nFlags;
	int nResult = get_message_flags( nLinuxFlags, &nFlags );

	if ( nResult < 0 )
	{
		return ( nResult );
	}
	if ( verify_mem_area( pBuffer, nSize, true ) < 0 )
	{
		return ( -EFAULT );
	}
	memset( &sMsg, 0, sizeof( sMsg ) );
	sMsg.msg_iov = &sVector;
	sMsg.msg_iovlen = 1;
	if ( pUserAddress != NULL )
	{
		memset( anAddress, 0, sizeof( anAddress ) );
		sMsg.msg_name = anAddress;
		sMsg.msg_namelen = sizeof( anAddress );
	}
	nResult = do_recvmsg( false, nFile, &sMsg, nFlags );
	if ( nResult >= 0 && pUserAddress != NULL )
	{
		/* a connection has no address to give with each message, and leaves the buffer alone */
		int nAddressSize = ( ( ( struct sockaddr * )anAddress )->sa_family == 0 ) ? 0 : sMsg.msg_namelen;

		if ( put_user_address( anAddress, nAddressSize, pUserAddress, pnUserSize ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( nResult );
}

/**
 * Copies a message header and its list of buffers from the program, and
 * checks the buffers. The list is the caller's to free.
 */
static int get_user_message( struct msghdr *psMsg, const struct msghdr *psUserMsg, uint8 *pAddress, bool bWrite )
{
	struct iovec *pasVectors;
	size_t i;

	if ( memcpy_from_user( psMsg, psUserMsg, sizeof( *psMsg ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( psMsg->msg_iovlen > LINUX_IOV_MAX )
	{
		return ( -EMSGSIZE );
	}
	pasVectors = kmalloc( ( psMsg->msg_iovlen + 1 ) * sizeof( struct iovec ), MEMF_KERNEL | MEMF_OKTOFAIL );
	if ( pasVectors == NULL )
	{
		return ( -ENOMEM );
	}
	if ( memcpy_from_user( pasVectors, psMsg->msg_iov, psMsg->msg_iovlen * sizeof( struct iovec ) ) < 0 )
	{
		kfree( pasVectors );
		return ( -EFAULT );
	}
	for ( i = 0; i < psMsg->msg_iovlen; ++i )
	{
		if ( verify_mem_area( pasVectors[i].iov_base, pasVectors[i].iov_len, bWrite ) < 0 )
		{
			kfree( pasVectors );
			return ( -EFAULT );
		}
	}
	psMsg->msg_iov = pasVectors;
	return ( 0 );
}

/** sendmsg(). What is sent along with the data is for the socket to make sense of. */
static int sys_linux_sendmsg( int nFile, const struct msghdr *psUserMsg, int nLinuxFlags )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	struct msghdr sMsg;
	void *pControl = NULL;
	int nFlags;
	int nResult = get_message_flags( nLinuxFlags, &nFlags );

	if ( nResult < 0 )
	{
		return ( nResult );
	}
	nResult = get_user_message( &sMsg, psUserMsg, anAddress, false );
	if ( nResult < 0 )
	{
		return ( nResult );
	}
	if ( sMsg.msg_name != NULL )
	{
		nResult = get_user_address( anAddress, sMsg.msg_name, sMsg.msg_namelen );
		sMsg.msg_name = anAddress;
	}
	if ( nResult >= 0 && sMsg.msg_control != NULL && sMsg.msg_controllen != 0 )
	{
		if ( sMsg.msg_controllen > LINUX_CONTROL_MAX )
		{
			nResult = -ENOBUFS;
		}
		else
		{
			pControl = kmalloc( sMsg.msg_controllen, MEMF_KERNEL | MEMF_OKTOFAIL );
			if ( pControl == NULL )
			{
				nResult = -ENOMEM;
			}
			else if ( memcpy_from_user( pControl, sMsg.msg_control, sMsg.msg_controllen ) < 0 )
			{
				nResult = -EFAULT;
			}
		}
	}
	else
	{
		sMsg.msg_controllen = 0;
	}
	sMsg.msg_control = pControl;
	if ( nResult >= 0 )
	{
		nResult = do_sendmsg( false, nFile, &sMsg, nFlags );
	}
	if ( pControl != NULL )
	{
		kfree( pControl );
	}
	kfree( sMsg.msg_iov );
	return ( nResult );
}

/** recvmsg(). What comes along with the data is the socket's to give. */
static int sys_linux_recvmsg( int nFile, struct msghdr *psUserMsg, int nLinuxFlags )
{
	uint8 anAddress[LINUX_ADDRESS_MAX];
	struct msghdr sMsg;
	void *pUserAddress;
	void *pUserControl;
	void *pControl = NULL;
	int nUserAddressSize;
	int nFlags;
	int nResult = get_message_flags( nLinuxFlags, &nFlags );

	if ( nResult < 0 )
	{
		return ( nResult );
	}
	nResult = get_user_message( &sMsg, psUserMsg, anAddress, true );
	if ( nResult < 0 )
	{
		return ( nResult );
	}
	pUserAddress = sMsg.msg_name;
	nUserAddressSize = sMsg.msg_namelen;
	if ( pUserAddress != NULL )
	{
		memset( anAddress, 0, sizeof( anAddress ) );
		sMsg.msg_name = anAddress;
		sMsg.msg_namelen = sizeof( anAddress );
	}
	pUserControl = sMsg.msg_control;
	if ( pUserControl != NULL && sMsg.msg_controllen != 0 )
	{
		if ( sMsg.msg_controllen > LINUX_CONTROL_MAX )
		{
			sMsg.msg_controllen = LINUX_CONTROL_MAX;
		}
		pControl = kmalloc( sMsg.msg_controllen, MEMF_KERNEL | MEMF_OKTOFAIL | MEMF_CLEAR );
		if ( pControl == NULL )
		{
			kfree( sMsg.msg_iov );
			return ( -ENOMEM );
		}
	}
	else
	{
		sMsg.msg_controllen = 0;
	}
	sMsg.msg_control = pControl;
	sMsg.msg_flags = 0;
	nResult = do_recvmsg( false, nFile, &sMsg, nFlags );
	kfree( sMsg.msg_iov );
	if ( nResult >= 0 && sMsg.msg_controllen != 0 && memcpy_to_user( pUserControl, pControl, sMsg.msg_controllen ) < 0 )
	{
		nResult = -EFAULT;
	}
	if ( pControl != NULL )
	{
		kfree( pControl );
	}
	if ( nResult >= 0 )
	{
		struct msghdr sAnswer;
		int nAddressSize = 0;

		if ( pUserAddress != NULL && ( ( struct sockaddr * )anAddress )->sa_family != 0 )
		{
			nAddressSize = sMsg.msg_namelen;
			if ( nUserAddressSize < 0 || memcpy_to_user( pUserAddress, anAddress, ( nUserAddressSize < nAddressSize ) ? nUserAddressSize : nAddressSize ) < 0 )
			{
				return ( -EFAULT );
			}
		}
		/* only these three fields of the program's header change */
		if ( memcpy_from_user( &sAnswer, psUserMsg, sizeof( sAnswer ) ) < 0 )
		{
			return ( -EFAULT );
		}
		sAnswer.msg_namelen = nAddressSize;
		sAnswer.msg_controllen = sMsg.msg_controllen;
		sAnswer.msg_flags = sMsg.msg_flags;
		if ( memcpy_to_user( psUserMsg, &sAnswer, sizeof( sAnswer ) ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( nResult );
}

/** getsockopt(). Every option the kernel has is one int, but SO_PEERCRED, which is three. */
static int sys_linux_getsockopt( int nFile, int nLevel, int nOptName, void *pOptVal, int *pnUserSize )
{
	int nValueSize = ( nLevel == SOL_SOCKET && nOptName == SO_PEERCRED ) ? 3 * sizeof( int ) : sizeof( int );
	int nSize;
	int nError;

	if ( memcpy_from_user( &nSize, pnUserSize, sizeof( nSize ) ) < 0 )
	{
		return ( -EFAULT );
	}
	if ( nSize < nValueSize )
	{
		return ( -EINVAL );
	}
	if ( verify_mem_area( pOptVal, nValueSize, true ) < 0 )
	{
		return ( -EFAULT );
	}
	nError = sys_getsockopt( nFile, nLevel, nOptName, pOptVal, nValueSize );
	if ( nError >= 0 )
	{
		nSize = nValueSize;
		if ( memcpy_to_user( pnUserSize, &nSize, sizeof( nSize ) ) < 0 )
		{
			return ( -EFAULT );
		}
	}
	return ( nError );
}

static int sys_linux_setsockopt( int nFile, int nLevel, int nOptName, const void *pOptVal, int nSize )
{
	if ( nSize < 0 || verify_mem_area( pOptVal, nSize, false ) < 0 )
	{
		return ( ( nSize < 0 ) ? -EINVAL : -EFAULT );
	}
	return ( sys_setsockopt( nFile, nLevel, nOptName, pOptVal, nSize ) );
}

/* select and poll. The time to wait is given in four ways; all become
 * microseconds.
 */
struct linux_pollfd
{
	int fd;
	short events;
	short revents;
};

enum
{
	LINUX_POLLIN = 0x001,
	LINUX_POLLPRI = 0x002,
	LINUX_POLLOUT = 0x004,
	LINUX_POLLNVAL = 0x020,
	LINUX_POLLRDNORM = 0x040,
	LINUX_POLLWRNORM = 0x100
};

/* The signal mask of pselect6 and ppoll, which comes as a pointer and a
 * size. Returns 1 when a mask was set, 0 when none was given.
 */
static int linux_set_wait_sigmask( const sigset_t *psMask, size_t nSize )
{
	sigset_t sMask;
	int nError;

	if ( psMask == NULL )
	{
		return ( 0 );
	}
	if ( nSize != sizeof( sMask ) )
	{
		return ( -EINVAL );
	}
	nError = memcpy_from_user( &sMask, psMask, sizeof( sMask ) );
	if ( nError < 0 )
	{
		return ( nError );
	}
	set_wait_sigmask( sMask );
	return ( 1 );
}

/* Keep zero distinct from a finite deadline, even during setup.
 * Round a fractional microsecond up and saturate huge time64 waits. */
static bigtime_t poll_timeout( int64 nSeconds, int64 nNanos )
{
	if ( nSeconds < 0 || nNanos < 0 || nNanos >= 1000000000 )
		return ( -EINVAL );
	bigtime_t nMicros = ( nNanos + 999 ) / 1000;
	if ( nSeconds > ( INFINITE_TIMEOUT - nMicros ) / 1000000 )
		return ( INFINITE_TIMEOUT );
	return ( nSeconds * 1000000 + nMicros );
}

#ifdef SYLLABLE_POLL_TIMINGS
static void trace_poll( bigtime_t nDeadline, bigtime_t nTimeOut, int nResult )
{
	Thread_s *psThread = CURRENT_THREAD;
	PollTiming_s *ps = &psThread->tr_sPoll;

	ps->nEnd = get_system_time();
	if ( nTimeOut > 0 && nDeadline != INFINITE_TIMEOUT && ps->nEnd - nDeadline >= 2000 )
	{
		ps->nStart = nDeadline - nTimeOut;
		ps->nDeadline = nDeadline;
		ps->nResult = nResult;
		/* Keep the worst waits. Later moderate delays would otherwise
		 * displace an underrun before the application exits. */
		PollTiming_s *psMin = psThread->tr_asLatePoll;
		for ( unsigned i = 1; i < 4; ++i )
		{
			PollTiming_s *psEntry = &psThread->tr_asLatePoll[i];
			if ( psEntry->nEnd - psEntry->nDeadline < psMin->nEnd - psMin->nDeadline )
				psMin = psEntry;
		}
		if ( ps->nEnd - nDeadline > psMin->nEnd - psMin->nDeadline )
			*psMin = *ps;
		psThread->tr_nLatePoll++;
	}
	*ps = (PollTiming_s){ 0 };
}
#endif

static int linux_pselect( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, bigtime_t nTimeOut, const void *pSigArg )
{
	struct
	{
		const sigset_t *psMask;
		size_t nSize;
	} sSigArg = { NULL, 0 };
	int nMasked;
	int nError;

	if ( nTimeOut < 0 )
		return ( -EINVAL );
	bigtime_t nDeadline = nTimeOut == 0 ? 0 : get_resume_time( nTimeOut );
	if ( pSigArg != NULL )
	{
		nError = memcpy_from_user( &sSigArg, pSigArg, sizeof( sSigArg ) );
		if ( nError < 0 )
		{
			return ( nError );
		}
	}
	nMasked = linux_set_wait_sigmask( sSigArg.psMask, sSigArg.nSize );
	if ( nMasked < 0 )
	{
		return ( nMasked );
	}
	nError = do_select( nMaxCnt, psReadSet, psWriteSet, psExceptSet, nDeadline );
#ifdef SYLLABLE_POLL_TIMINGS
	trace_poll( nDeadline, nTimeOut, nError );
#endif
	if ( nMasked )
	{
		restore_wait_sigmask( nError == -EINTR );
	}
	return ( ( nError == -EINTR ) ? -ERESTARTNOHAND : nError );
}

static int sys_linux_select( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, const long *pnTime )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( pnTime != NULL )
	{
		long anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		if ( anTime[0] < 0 || anTime[1] < 0 )
			return ( -EINVAL );
		nTimeOut = ( bigtime_t )anTime[0] * 1000000LL + anTime[1];
	}
	return ( linux_pselect( nMaxCnt, psReadSet, psWriteSet, psExceptSet, nTimeOut, NULL ) );
}

static int sys_linux_pselect6( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, const long *pnTime, const void *pSigArg )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( pnTime != NULL )
	{
		long anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = poll_timeout( anTime[0], anTime[1] );
	}
	return ( linux_pselect( nMaxCnt, psReadSet, psWriteSet, psExceptSet, nTimeOut, pSigArg ) );
}

static int sys_linux_pselect6_time64( int nMaxCnt, fd_set *psReadSet, fd_set *psWriteSet, fd_set *psExceptSet, const int64 *pnTime, const void *pSigArg )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( pnTime != NULL )
	{
		int64 anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = poll_timeout( anTime[0], anTime[1] );
	}
	return ( linux_pselect( nMaxCnt, psReadSet, psWriteSet, psExceptSet, nTimeOut, pSigArg ) );
}

/* poll() on the select requests of the file systems, which know reading,
 * writing and "exceptions" (POLLPRI here). They cannot tell a hang-up or an
 * error, so POLLHUP and POLLERR never come.
 */
static int linux_poll( struct linux_pollfd *pasUserFds, unsigned int nCount, bigtime_t nDeadline )
{
	static const struct
	{
		short nEvents;
		int nMode;
	} asKinds[3] = {
		{ LINUX_POLLIN | LINUX_POLLRDNORM, SELECT_READ },
		{ LINUX_POLLOUT | LINUX_POLLWRNORM, SELECT_WRITE },
		{ LINUX_POLLPRI, SELECT_EXCEPT }
	};
	struct linux_pollfd *pasFds;
	SelectRequest_s *pasRequests;
	int nRequests = 0;
	int nReady = 0;
	int nError;
	int i;
	int j;
	int k;

	if ( nCount > FD_SETSIZE )
	{
		return ( -EINVAL );
	}
	pasFds = kmalloc( sizeof( *pasFds ) * ( nCount + 1 ), MEMF_KERNEL );
	pasRequests = kmalloc( sizeof( *pasRequests ) * ( nCount * 3 + 1 ), MEMF_KERNEL | MEMF_CLEAR );
	if ( pasFds == NULL || pasRequests == NULL )
	{
		nError = -ENOMEM;
		goto error;
	}
	if ( nCount > 0 )
	{
		nError = memcpy_from_user( pasFds, pasUserFds, sizeof( *pasFds ) * nCount );
		if ( nError < 0 )
		{
			goto error;
		}
	}

	for ( i = 0; i < nCount; ++i )
	{
		File_s *psFile;

		pasFds[i].revents = 0;
		if ( pasFds[i].fd < 0 )
		{
			continue;
		}
		psFile = get_fd( false, pasFds[i].fd );
		if ( psFile == NULL )
		{
			pasFds[i].revents = LINUX_POLLNVAL;
			nDeadline = 0;	/* an answer is there already */
			continue;
		}
		for ( j = 0; j < 3; ++j )
		{
			if ( pasFds[i].events & asKinds[j].nEvents )
			{
				pasRequests[nRequests].sr_nFileDesc = pasFds[i].fd;
				pasRequests[nRequests].sr_nMode = asKinds[j].nMode;
				pasRequests[nRequests].sr_pFile = get_fd( false, pasFds[i].fd );
				if ( pasRequests[nRequests].sr_pFile != NULL )
				{
					nRequests++;
				}
			}
		}
		put_fd( psFile );
	}

	nError = wait_for_select_requests( pasRequests, nRequests, nDeadline );

	/* the requests are in the order in which they were made above */
	k = 0;
	for ( i = 0; i < nCount; ++i )
	{
		for ( j = 0; j < 3 && k < nRequests; ++j )
		{
			if ( pasFds[i].fd >= 0 && pasFds[i].revents != LINUX_POLLNVAL && ( pasFds[i].events & asKinds[j].nEvents ) )
			{
				if ( pasRequests[k].sr_nFileDesc != pasFds[i].fd || pasRequests[k].sr_nMode != asKinds[j].nMode )
				{
					continue;	/* its file was closed between the two get_fd() */
				}
				if ( pasRequests[k].sr_bReady )
				{
					pasFds[i].revents |= pasFds[i].events & asKinds[j].nEvents;
				}
				k++;
			}
		}
		if ( pasFds[i].revents != 0 )
		{
			nReady++;
		}
	}
	for ( k = 0; k < nRequests; ++k )
	{
		put_fd( ( File_s * )pasRequests[k].sr_pFile );
	}
	if ( nError >= 0 && nCount > 0 )
	{
		nError = memcpy_to_user( pasUserFds, pasFds, sizeof( *pasFds ) * nCount );
		if ( nError >= 0 )
		{
			nError = nReady;
		}
	}
      error:
	if ( pasFds != NULL )
	{
		kfree( pasFds );
	}
	if ( pasRequests != NULL )
	{
		kfree( pasRequests );
	}
	return ( nError );
}

static int linux_ppoll( struct linux_pollfd *pasFds, unsigned int nCount, bigtime_t nTimeOut, const sigset_t *psMask, size_t nSize )
{
	if ( nTimeOut < 0 )
		return ( -EINVAL );
	bigtime_t nDeadline = nTimeOut == 0 ? 0 : get_resume_time( nTimeOut );
	int nMasked = linux_set_wait_sigmask( psMask, nSize );
	int nError;

	if ( nMasked < 0 )
	{
		return ( nMasked );
	}
	nError = linux_poll( pasFds, nCount, nDeadline );
#ifdef SYLLABLE_POLL_TIMINGS
	trace_poll( nDeadline, nTimeOut, nError );
#endif
	if ( nMasked )
	{
		restore_wait_sigmask( nError == -EINTR );
	}
	return ( ( nError == -EINTR ) ? -ERESTARTNOHAND : nError );
}

static int sys_linux_poll( struct linux_pollfd *pasFds, unsigned int nCount, int nMilliSeconds )
{
	return ( linux_ppoll( pasFds, nCount, ( nMilliSeconds < 0 ) ? INFINITE_TIMEOUT : ( bigtime_t )nMilliSeconds * 1000LL, NULL, 0 ) );
}

static int sys_linux_ppoll( struct linux_pollfd *pasFds, unsigned int nCount, const long *pnTime, const sigset_t *psMask, size_t nSize )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( pnTime != NULL )
	{
		long anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = poll_timeout( anTime[0], anTime[1] );
	}
	return ( linux_ppoll( pasFds, nCount, nTimeOut, psMask, nSize ) );
}

static int sys_linux_ppoll_time64( struct linux_pollfd *pasFds, unsigned int nCount, const int64 *pnTime, const sigset_t *psMask, size_t nSize )
{
	bigtime_t nTimeOut = INFINITE_TIMEOUT;

	if ( pnTime != NULL )
	{
		int64 anTime[2];
		int nError = memcpy_from_user( anTime, pnTime, sizeof( anTime ) );

		if ( nError < 0 )
		{
			return ( nError );
		}
		nTimeOut = poll_timeout( anTime[0], anTime[1] );
	}
	return ( linux_ppoll( pasFds, nCount, nTimeOut, psMask, nSize ) );
}

/**
 * faccessat2(): with AT_EACCESS the check is made as the ids that file
 * operations use, else as the real ids.
 */
static int sys_faccessat2( int nDir, const char *pzPath, int nMode, int nFlags )
{
	if ( ( nFlags & ~LINUX_AT_EACCESS ) != 0 )
	{
		printk( "faccessat2(): flags %x are not implemented\n", nFlags );
		return ( -ENOSYS );
	}
	return ( sys_faccessat( nDir, pzPath, nMode, ( nFlags & LINUX_AT_EACCESS ) != 0 ) );
}

static int sys_linux_faccessat( int nDir, const char *pzPath, int nMode )
{
	return ( sys_faccessat( nDir, pzPath, nMode, false ) );
}

/*
 * The calls that take a directory to start from. The functions of the
 * file system take AT_FDCWD as it is: any negative number is the current
 * directory.
 */
enum
{
	LINUX_AT_REMOVEDIR = 0x200,
	LINUX_UTIME_NOW = 0x3fffffff,
	LINUX_UTIME_OMIT = 0x3ffffffe
};

static int sys_linux_unlinkat( int nDir, const char *pzPath, int nFlags )
{
	if ( ( nFlags & ~LINUX_AT_REMOVEDIR ) != 0 )
	{
		return ( -EINVAL );
	}
	return ( sys_unlinkat( nDir, pzPath, ( nFlags & LINUX_AT_REMOVEDIR ) != 0 ) );
}

/* renameat2(): the kernel cannot exchange two files or refuse to replace one */
static int sys_linux_renameat2( int nOldDir, const char *pzOldName, int nNewDir, const char *pzNewName, uint32 nFlags )
{
	if ( nFlags != 0 )
	{
		return ( -EINVAL );
	}
	return ( sys_renameat( nOldDir, pzOldName, nNewDir, pzNewName ) );
}

/* fchmodat2(): a symbolic link has no mode of its own, as on Linux */
static int sys_linux_fchmodat2( int nDir, const char *pzPath, mode_t nMode, int nFlags )
{
	if ( ( nFlags & ~LINUX_AT_SYMLINK_NOFOLLOW ) != 0 )
	{
		return ( -EINVAL );
	}
	if ( nFlags & LINUX_AT_SYMLINK_NOFOLLOW )
	{
		return ( -EOPNOTSUPP );
	}
	return ( sys_fchmodat( nDir, pzPath, nMode ) );
}

static int sys_linux_fchownat( int nDir, const char *pzPath, uid_t nUID, gid_t nGID, int nFlags )
{
	if ( ( nFlags & ~LINUX_AT_SYMLINK_NOFOLLOW ) != 0 )
	{
		printk( "fchownat(): flags %x are not implemented\n", nFlags );
		return ( -ENOSYS );
	}
	return ( sys_fchownat( nDir, pzPath, nUID, nGID, ( nFlags & LINUX_AT_SYMLINK_NOFOLLOW ) == 0 ) );
}

/* The kernel keeps the times of a file in seconds. */
static int linux_utimens( int nDir, const char *pzPath, const struct linux_timespec64 *pasTimes, int nFlags )
{
	time_t nNow = get_real_time() / 1000000;
	time_t nAccess = nNow;
	time_t nModify = nNow;
	int nWhat = WSTAT_ATIME | WSTAT_MTIME;
	bool bNow = true;

	if ( ( nFlags & ~LINUX_AT_SYMLINK_NOFOLLOW ) != 0 )
	{
		return ( -EINVAL );
	}
	if ( pasTimes != NULL )
	{
		if ( pasTimes[0].tv_nsec == LINUX_UTIME_OMIT )
		{
			nWhat &= ~WSTAT_ATIME;
			bNow = false;
		}
		else if ( pasTimes[0].tv_nsec != LINUX_UTIME_NOW )
		{
			nAccess = pasTimes[0].tv_sec;
			bNow = false;
		}
		if ( pasTimes[1].tv_nsec == LINUX_UTIME_OMIT )
		{
			nWhat &= ~WSTAT_MTIME;
			bNow = false;
		}
		else if ( pasTimes[1].tv_nsec != LINUX_UTIME_NOW )
		{
			nModify = pasTimes[1].tv_sec;
			bNow = false;
		}
	}
	if ( nWhat == 0 )
	{
		return ( 0 );
	}
	return ( utime_at( nDir, pzPath, ( nFlags & LINUX_AT_SYMLINK_NOFOLLOW ) == 0, nWhat, nAccess, nModify, bNow ) );
}

/* utimensat() with 64-bit times. Without a path it is for the open file nDir. */
static int sys_utimensat64( int nDir, const char *pzPath, const struct linux_timespec64 *pasUserTimes, int nFlags )
{
	struct linux_timespec64 asTimes[2];

	if ( pasUserTimes != NULL && memcpy_from_user( asTimes, pasUserTimes, sizeof( asTimes ) ) < 0 )
	{
		return ( -EFAULT );
	}
	return ( linux_utimens( nDir, pzPath, ( pasUserTimes != NULL ) ? asTimes : NULL, nFlags ) );
}

/* utimensat() with 32-bit times: seconds and nanoseconds, twice */
static int sys_utimensat( int nDir, const char *pzPath, const int32 *pasUserTimes, int nFlags )
{
	int32 anShort[4];
	struct linux_timespec64 asTimes[2];
	int i;

	if ( pasUserTimes != NULL )
	{
		if ( memcpy_from_user( anShort, pasUserTimes, sizeof( anShort ) ) < 0 )
		{
			return ( -EFAULT );
		}
		for ( i = 0; i < 2; ++i )
		{
			asTimes[i].tv_sec = anShort[i * 2];
			asTimes[i].tv_nsec = anShort[i * 2 + 1];
		}
	}
	return ( linux_utimens( nDir, pzPath, ( pasUserTimes != NULL ) ? asTimes : NULL, nFlags ) );
}

/* link() and linkat(): no file system of ours has hard links, and the
 * kernel has no call for them. Linux answers the same for such a file
 * system.
 */
static int linux_no_links( void )
{
	return ( -EPERM );
}

/* mount(): the kernel's call takes the same arguments. Of Linux's flags the
 * file systems know MS_RDONLY, as MNTF_READONLY. MS_SILENT asks for nothing:
 * toybox mount always sets it. No other flag is taken.
 */
static int sys_linux_mount( const char *pzDevice, const char *pzDir, const char *pzFileSystem, uint32 nFlags, const void *pData )
{
	if ( ( nFlags & ~( 0x8000 /* MS_SILENT */ | 1 /* MS_RDONLY */ ) ) != 0 )
	{
		printk( "mount(): flags %x are not implemented\n", nFlags );
		return ( -ENOSYS );
	}
	return ( sys_mount( pzDevice, pzDir, pzFileSystem, ( nFlags & 1 ) ? MNTF_READONLY : 0, pData ) );
}

/* umount2(): MNT_FORCE is the kernel's own "force"; the other flags of
 * Linux have nothing here.
 */
static int sys_linux_umount2( const char *pzPath, int nFlags )
{
	if ( ( nFlags & ~1 /* MNT_FORCE */ ) != 0 )
	{
		printk( "umount2(): flags %x are not implemented\n", nFlags );
		return ( -EINVAL );
	}
	return ( sys_unmount( pzPath, ( nFlags & 1 ) != 0 ) );
}

/* Extended attributes are the file system's attributes: "user.NAME" is the
 * attribute NAME, and there are no other kinds. Linux has no types. An
 * attribute that is there keeps its type when it is written, and what is
 * written must then be of that type's size; a new one has no type. The
 * type is asked for and set with Syllable's own calls.
 */
static int linux_xattr_name( const char *pzName, const char **ppzAttr )
{
	if ( strncmp( pzName, "user.", 5 ) != 0 || pzName[5] == '\0' )
	{
		return ( -EOPNOTSUPP );
	}
	*ppzAttr = pzName + 5;
	return ( 0 );
}

/* The kernel's errors for a file system without attributes and for an
 * attribute that is not there, as Linux has them.
 */
static int linux_xattr_error( int nError )
{
	if ( nError == -ENOSYS )
	{
		return ( -EOPNOTSUPP );
	}
	return ( ( nError == -ENOENT ) ? -ENODATA : nError );
}

static int sys_linux_fsetxattr( int nFile, const char *pzName, const void *pValue, size_t nSize, int nFlags )
{
	static const uint8 anSizes[ATTR_TYPE_COUNT] = {[ATTR_TYPE_INT32] = 4,[ATTR_TYPE_INT64] = 8,[ATTR_TYPE_FLOAT] = 4,[ATTR_TYPE_DOUBLE] = 8 };
	WriteAttrParams_s sParams;
	struct attr_info sInfo;
	const char *pzAttr;
	int nType = ATTR_TYPE_NONE;
	int nError = linux_xattr_name( pzName, &pzAttr );

	if ( nError < 0 )
	{
		return ( nError );
	}
	if ( nFlags & ~3 )
	{
		return ( -EINVAL );
	}
	nError = sys_stat_attr( nFile, pzAttr, &sInfo );
	if ( nError >= 0 )
	{
		if ( nFlags & 1 /* XATTR_CREATE */  )
		{
			return ( -EEXIST );
		}
		nType = sInfo.ai_type;
		if ( nType < 0 || nType >= ATTR_TYPE_COUNT || ( anSizes[nType] != 0 && nSize != anSizes[nType] ) )
		{
			return ( -EINVAL );
		}
	}
	else if ( nError != -ENOENT || ( nFlags & 2 /* XATTR_REPLACE */  ) )
	{
		return ( linux_xattr_error( nError ) );
	}
	sParams.wa_nFile = nFile;
	sParams.wa_pzName = pzAttr;
	sParams.wa_nFlags = O_TRUNC;
	sParams.wa_nType = nType;
	sParams.wa_pBuffer = ( void * )pValue;
	sParams.wa_nPos = 0;
	sParams.wa_nLen = nSize;
	nError = sys_write_attr( &sParams );
	return ( ( nError < 0 ) ? linux_xattr_error( nError ) : 0 );
}

static int sys_linux_fgetxattr( int nFile, const char *pzName, void *pValue, size_t nSize )
{
	WriteAttrParams_s sParams;
	struct attr_info sInfo;
	const char *pzAttr;
	int nError = linux_xattr_name( pzName, &pzAttr );

	if ( nError < 0 )
	{
		return ( nError );
	}
	nError = sys_stat_attr( nFile, pzAttr, &sInfo );
	if ( nError < 0 )
	{
		return ( linux_xattr_error( nError ) );
	}
	if ( nSize == 0 )
	{
		return ( sInfo.ai_size );
	}
	if ( sInfo.ai_size > nSize )
	{
		return ( -ERANGE );
	}
	sParams.wa_nFile = nFile;
	sParams.wa_pzName = pzAttr;
	sParams.wa_nFlags = 0;
	sParams.wa_nType = sInfo.ai_type;
	sParams.wa_pBuffer = pValue;
	sParams.wa_nPos = 0;
	sParams.wa_nLen = sInfo.ai_size;
	return ( linux_xattr_error( sys_read_attr( &sParams ) ) );
}

/* The names, each with its zero; with no room given, how much is needed. */
static int sys_linux_flistxattr( int nFile, char *pzList, size_t nSize )
{
	struct kernel_dirent sEntry;
	int nTotal = 0;
	int nError;
	int nDir = sys_open_attrdir( nFile );

	if ( nDir < 0 )
	{
		return ( linux_xattr_error( nDir ) );
	}
	while ( ( nError = sys_read_attrdir( nDir, &sEntry, 1 ) ) == 1 )
	{
		int nLen = 5 + sEntry.d_namlen + 1;

		if ( nSize != 0 )
		{
			if ( nTotal + nLen > nSize )
			{
				nError = -ERANGE;
				break;
			}
			memcpy( pzList + nTotal, "user.", 5 );
			memcpy( pzList + nTotal + 5, sEntry.d_name, sEntry.d_namlen );
			pzList[nTotal + nLen - 1] = '\0';
		}
		nTotal += nLen;
	}
	sys_close_attrdir( nDir );
	return ( ( nError < 0 ) ? nError : nTotal );
}

static int sys_linux_fremovexattr( int nFile, const char *pzName )
{
	const char *pzAttr;
	int nError = linux_xattr_name( pzName, &pzAttr );

	if ( nError < 0 )
	{
		return ( nError );
	}
	return ( linux_xattr_error( sys_remove_attr( nFile, pzAttr ) ) );
}

/* The calls that take a path open the file for the time of the call; the
 * "l" ones take a link itself.
 */
#define LINUX_XATTR_PATH( name, follow, declare, pass ) \
static int sys_linux_##name declare \
{ \
	int nFile = sys_open( pzPath, O_RDONLY | ( follow ? 0 : O_NOTRAVERSE ) ); \
	int nResult; \
	if ( nFile < 0 ) \
	{ \
		return ( nFile ); \
	} \
	nResult = sys_linux_f##pass; \
	sys_close( nFile ); \
	return ( nResult ); \
}

LINUX_XATTR_PATH( setxattr, true, ( const char *pzPath, const char *pzName, const void *pValue, size_t nSize, int nFlags ), setxattr( nFile, pzName, pValue, nSize, nFlags ) )
LINUX_XATTR_PATH( lsetxattr, false, ( const char *pzPath, const char *pzName, const void *pValue, size_t nSize, int nFlags ), setxattr( nFile, pzName, pValue, nSize, nFlags ) )
LINUX_XATTR_PATH( getxattr, true, ( const char *pzPath, const char *pzName, void *pValue, size_t nSize ), getxattr( nFile, pzName, pValue, nSize ) )
LINUX_XATTR_PATH( lgetxattr, false, ( const char *pzPath, const char *pzName, void *pValue, size_t nSize ), getxattr( nFile, pzName, pValue, nSize ) )
LINUX_XATTR_PATH( listxattr, true, ( const char *pzPath, char *pzList, size_t nSize ), listxattr( nFile, pzList, nSize ) )
LINUX_XATTR_PATH( llistxattr, false, ( const char *pzPath, char *pzList, size_t nSize ), listxattr( nFile, pzList, nSize ) )
LINUX_XATTR_PATH( removexattr, true, ( const char *pzPath, const char *pzName ), removexattr( nFile, pzName ) )
LINUX_XATTR_PATH( lremovexattr, false, ( const char *pzPath, const char *pzName ), removexattr( nFile, pzName ) )


static int linux_nosys( void )
{
	return ( -ENOSYS );
}


static const void *const g_apLinuxCalls[] = {
	[1] = sys_linux_exit,
	[2] = _sys_Fork,
	[3] = sys_read,
	[4] = sys_write,
	[5] = sys_linux_open,
	[6] = sys_close,
	[9] = linux_no_links,
	[10] = sys_unlink,
	[11] = _sys_execve,
	[12] = sys_chdir,
	[15] = sys_chmod,
	[20] = sys_linux_getpid,
	[21] = sys_linux_mount,
	[29] = sys_pause,
	[33] = sys_access,
	[36] = sys_sync,
	[37] = sys_kill,
	[38] = sys_rename,
	[39] = sys_mkdir,
	[40] = sys_rmdir,
	[27] = sys_alarm,
	[41] = sys_dup,
	[42] = sys_pipe,
	[43] = sys_times,
	[52] = sys_linux_umount2,
	[45] = sys_brk,
	[54] = sys_linux_ioctl,
	[57] = sys_setpgid,
	[60] = sys_umask,
	[63] = sys_dup2,
	[64] = sys_getppid,
	[65] = sys_getpgrp,
	[66] = sys_setsid,
	[74] = sys_sethostname,
	[77] = sys_getrusage,
	[83] = sys_symlink,
	[85] = sys_readlink,
	[91] = sys_linux_munmap,
	[94] = sys_fchmod,
	[96] = sys_linux_getpriority,
	[97] = sys_linux_setpriority,
	[114] = sys_wait4,
	[118] = sys_fsync,
	[119] = _sys_linux_sigreturn,
	[88] = sys_linux_reboot,
	[103] = sys_syslog,
	[104] = sys_setitimer,
	[105] = sys_getitimer,
	[120] = _sys_linux_clone,
	[190] = _sys_linux_vfork,
	[122] = sys_uname,
	[125] = sys_linux_mprotect,
	[132] = sys_getpgid,
	[133] = sys_fchdir,
	[140] = sys_llseek,
	[142] = sys_linux_select,
	[145] = sys_readv,
	[146] = sys_writev,
	[147] = sys_getsid,
	[148] = sys_fsync,	// fdatasync: as fsync, which writes one file
	[158] = sys_sched_yield,
	[162] = sys_linux_nanosleep,
	[163] = sys_linux_mremap,
	[168] = sys_linux_poll,
	[172] = sys_linux_prctl,
	[173] = _sys_linux_rt_sigreturn,
	[174] = sys_rt_sigaction,
	[175] = sys_rt_sigprocmask,
	[176] = sys_rt_sigpending,
	[179] = sys_rt_sigsuspend,
	[180] = sys_pread64,
	[181] = sys_pwrite64,
	[183] = sys_getcwd,
	[186] = _sys_linux_sigaltstack,
	[192] = sys_mmap2,
	[193] = sys_truncate,
	[194] = sys_ftruncate,
	[198] = sys_lchown,
	[199] = sys_getuid,
	[200] = sys_getgid,
	[201] = sys_geteuid,
	[202] = sys_getegid,
	[203] = sys_setreuid,
	[204] = sys_setregid,
	[205] = sys_getgroups,
	[206] = sys_setgroups,
	[207] = sys_fchown,
	[208] = sys_setresuid,
	[209] = sys_getresuid,
	[210] = sys_setresgid,
	[211] = sys_getresgid,
	[212] = sys_chown,
	[213] = sys_setuid,
	[214] = sys_setgid,
	[220] = sys_getdents64,
	[221] = sys_fcntl64,
	[224] = sys_gettid,
	[226] = sys_linux_setxattr,
	[227] = sys_linux_lsetxattr,
	[228] = sys_linux_fsetxattr,
	[229] = sys_linux_getxattr,
	[230] = sys_linux_lgetxattr,
	[231] = sys_linux_fgetxattr,
	[232] = sys_linux_listxattr,
	[233] = sys_linux_llistxattr,
	[234] = sys_linux_flistxattr,
	[235] = sys_linux_removexattr,
	[236] = sys_linux_lremovexattr,
	[237] = sys_linux_fremovexattr,
	[238] = sys_tkill,
	[243] = sys_set_thread_area,
	[240] = sys_linux_futex,
	[252] = sys_linux_exit_group,
	[258] = sys_set_tid_address,
	[264] = sys_clock_settime,
	[267] = sys_clock_nanosleep,
	[295] = sys_linux_openat,
	[296] = sys_mkdirat,
	[298] = sys_linux_fchownat,
	[301] = sys_linux_unlinkat,
	[302] = sys_renameat,
	[303] = linux_no_links,
	[304] = sys_symlinkat,
	[305] = sys_readlinkat,
	[306] = sys_fchmodat,
	[307] = sys_linux_faccessat,
	[308] = sys_linux_pselect6,
	[309] = sys_linux_ppoll,
	[320] = sys_utimensat,
	[340] = sys_prlimit64,
	[330] = sys_dup3,
	[331] = sys_pipe2,
	[333] = sys_preadv,
	[334] = sys_pwritev,
	[353] = sys_linux_renameat2,
	[355] = sys_getrandom,
	[359] = sys_linux_socket,
	[360] = sys_socketpair,
	[361] = sys_linux_bind,
	[362] = sys_linux_connect,
	[363] = sys_listen,
	[364] = sys_accept4,
	[365] = sys_linux_getsockopt,
	[366] = sys_linux_setsockopt,
	[367] = sys_linux_getsockname,
	[368] = sys_linux_getpeername,
	[369] = sys_sendto,
	[370] = sys_linux_sendmsg,
	[371] = sys_recvfrom,
	[372] = sys_linux_recvmsg,
	[373] = sys_shutdown,
	/* membarrier(): musl then signals each thread itself (dlopen() of a
	 * library with thread-local data). */
	[375] = linux_nosys,
	/* copy_file_range(): programs then read and write themselves */
	[377] = linux_nosys,
	[378] = sys_preadv2,
	[379] = sys_pwritev2,
	[383] = sys_statx,
	[403] = sys_clock_gettime64,
	[404] = sys_clock_settime64,
	[406] = sys_clock_getres64,
	[407] = sys_clock_nanosleep64,
	[412] = sys_utimensat64,
	[413] = sys_linux_pselect6_time64,
	[414] = sys_linux_ppoll_time64,
	[422] = sys_linux_futex_time64,
	[439] = sys_faccessat2,
	[452] = sys_linux_fchmodat2,
};


/* The number of a call is its table, in the bits from 12 up, and its place
 * in that table, in the 12 bits below.
 */
static const struct
{
	const void *const *ct_apCalls;
	uint32 ct_nCount;
} g_asCallTables[] = {
	{ g_apLinuxCalls, sizeof( g_apLinuxCalls ) / sizeof( g_apLinuxCalls[0] ) },
	{ g_apSyllableCalls, SYLLABLE_CALL_COUNT },	/* syllable_calls.c */
};

/** Called from SysCallEntry. Returns the function for a call of a program. */
const void *get_system_call( uint32 nNumber )
{
	uint32 nTable = nNumber >> 12;
	uint32 nIndex = nNumber & 4095;

	if ( nTable < sizeof( g_asCallTables ) / sizeof( g_asCallTables[0] ) && nIndex < g_asCallTables[nTable].ct_nCount && g_asCallTables[nTable].ct_apCalls[nIndex] != NULL )
	{
		return ( g_asCallTables[nTable].ct_apCalls[nIndex] );
	}
	printk( "Unimplemented system call %d\n", nNumber );
	return ( linux_nosys );
}
