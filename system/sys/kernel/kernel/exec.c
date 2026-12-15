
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

#include <kernel/random.h>
#include <kernel/types.h>
#include <kernel/irq.h>
#include <kernel/kdebug.h>
#include <kernel/areas.h>
#include <kernel/elf.h>
#include <kernel/smp.h>
#include <kernel/stdlib.h>
#include <kernel/fcntl.h>
#include <kernel/syscall.h>
#include <kernel/malloc.h>
#include <posix/errno.h>
#include <posix/limits.h>
#include <macros.h>

#include <inc/frame_call.h>
#include <inc/linux_exec.h>
#include <inc/scheduler.h>
#include <inc/global.h>
#include <inc/areas.h>
#include <inc/image.h>
#include <inc/mman.h>
#include <inc/intel.h>
#include <inc/smp.h>
#include <vfs/vfs.h>
#include <kernel/kasan.h>

#define MAX_ARGS_PER_NODE 500

typedef struct _ArgCopy ArgCopy_s;
struct _ArgCopy
{
	ArgCopy_s *psNext;
	int nCount;
	int nBufSize;
	char *pBuffer;
	char *apzArgs[MAX_ARGS_PER_NODE];
	int anLengths[MAX_ARGS_PER_NODE];
};

static void free_arg_copy( ArgCopy_s *psNode )
{
	while ( psNode != NULL )
	{
		ArgCopy_s *psTmp = psNode->psNext;

		if ( psNode->pBuffer != NULL )
		{
			kfree( psNode->pBuffer );
		}
		kfree( psNode );
		psNode = psTmp;
	}
}

static ArgCopy_s *copy_arg_list( char *const *argv, int *pnArgCnt )
{
	int nArgCount = 0;
	ArgCopy_s *psNode;
	ArgCopy_s *psFirstNode;
	int nError;
	int i;
	
	if( argv == NULL )
	{
		*pnArgCnt = 0;
		return( NULL );
	}
	
	psNode = kmalloc( sizeof( ArgCopy_s ), MEMF_KERNEL | MEMF_OKTOFAIL );
	psFirstNode = psNode;

	if ( psNode == NULL )
	{
		printk( "Error: copy_arg_list() no memory for base node\n" );
		return ( NULL );
	}
	psNode->psNext = NULL;
	psNode->nCount = 0;
	psNode->nBufSize = 0;
	psNode->pBuffer = NULL;
	for ( i = 0;; ++i )
	{
		if ( psNode->nCount == MAX_ARGS_PER_NODE )
		{
			psNode->psNext = kmalloc( sizeof( ArgCopy_s ), MEMF_KERNEL | MEMF_OKTOFAIL );
			if ( psNode->psNext == NULL )
			{
				free_arg_copy( psFirstNode );
				printk( "Error: copy_arg_list() no memory for extention node\n" );
				return ( NULL );
			}
			psNode = psNode->psNext;
			psNode->psNext = NULL;
			psNode->nCount = 0;
			psNode->nBufSize = 0;
			psNode->pBuffer = NULL;
		}
		nError = memcpy_from_user( &psNode->apzArgs[psNode->nCount], &argv[i], sizeof( *argv ) );
		if ( nError < 0 )
		{
			free_arg_copy( psFirstNode );
			printk( "Error: copy_arg_list() failed to copy arg pointer %d\n", i );
			return ( NULL );
		}
		if ( psNode->apzArgs[psNode->nCount] == NULL )
		{
			break;
		}
		psNode->anLengths[psNode->nCount] = strlen_from_user( psNode->apzArgs[psNode->nCount] );
		if ( psNode->anLengths[psNode->nCount] < 0 )
		{
			free_arg_copy( psFirstNode );
			printk( "Error: copy_arg_list() failed get length of arg %d\n", i );
			return ( NULL );
		}
		psNode->nBufSize += psNode->anLengths[psNode->nCount] + 1;
		psNode->nCount++;
	}

	for ( psNode = psFirstNode; psNode != NULL; psNode = psNode->psNext )
	{
		char *pzDst;

		psNode->pBuffer = kmalloc( psNode->nBufSize, MEMF_KERNEL | MEMF_OKTOFAIL );
		if ( psNode->pBuffer == NULL )
		{
			free_arg_copy( psFirstNode );
			printk( "Error: copy_arg_list() no memory for string buffer\n" );
			return ( NULL );
		}
		pzDst = psNode->pBuffer;
		for ( i = 0; i < psNode->nCount; ++i )
		{
			if ( strncpy_from_user( pzDst, psNode->apzArgs[i], psNode->anLengths[i] + 1 ) != psNode->anLengths[i] )
			{
				free_arg_copy( psFirstNode );
				printk( "Error: copy_arg_list() failed to copy arg string %d\n", i );
				return ( NULL );
			}
			psNode->apzArgs[i] = pzDst;
			pzDst += psNode->anLengths[i] + 1;

			nArgCount++;
		}
	}
	*pnArgCnt = nArgCount;
	return ( psFirstNode );
}


/** Copies the strings of a list to the user stack and stores their addresses. */
static int copy_strings_to_stack( ArgCopy_s *psNode, uint32 **ppnVector, char **ppStrings )
{
	int i;

	for ( ; psNode != NULL; psNode = psNode->psNext )
	{
		for ( i = 0; i < psNode->nCount; ++i )
		{
			if ( memcpy_to_user( *ppnVector, ppStrings, sizeof( char * ) ) < 0 )
			{
				return ( -EFAULT );
			}
			if ( memcpy_to_user( *ppStrings, psNode->apzArgs[i], psNode->anLengths[i] + 1 ) < 0 )
			{
				return ( -EFAULT );
			}
			*ppStrings += psNode->anLengths[i] + 1;
			( *ppnVector )++;
		}
	}
	return ( 0 );
}

/**
 * Builds the start-up stack of a program that uses the Linux-shaped system
 * calls: the argument count, the argument pointers, NULL, the environment
 * pointers, NULL and the auxiliary vector, with the strings above them.
 * pzPath is the path the program was started by, as execve() was given it
 * (AT_EXECFN). Returns the stack pointer for the program, or NULL.
 */
static uint32 *init_sysv_stack( uint32 *pnStack, ArgCopy_s *psArgs, int nArgCount, ArgCopy_s *psEnv, int nEnvCount, LinuxProgram_s *psProgram, const char *pzPath )
{
	Process_s *psProc = CURRENT_PROC;
	uint8 anRandom[16];
	int nPathSize = strlen( pzPath ) + 1;
	char *pzExecFn = ( char * )pnStack - sizeof( anRandom ) - ( ( nPathSize + 3 ) & ~3 );
	uint32 anAuxVec[] = {
		AT_PHDR, psProgram->lp_nHeaders,
		AT_PHENT, psProgram->lp_nHeaderSize,
		AT_PHNUM, psProgram->lp_nHeaderCount,
		AT_PAGESZ, PAGE_SIZE,
		AT_BASE, psProgram->lp_nInterpreterBase,
		AT_ENTRY, psProgram->lp_nProgramEntry,
		AT_UID, psProc->pr_nUID,
		AT_EUID, psProc->pr_nEUID,
		AT_GID, psProc->pr_nGID,
		AT_EGID, psProc->pr_nEGID,
		/* the C library then does not trust the environment */
		AT_SECURE, psProc->pr_nUID != psProc->pr_nEUID || psProc->pr_nGID != psProc->pr_nEGID,
		/* 16 random bytes at the top of the stack, for the C library's guard of the stack */
		AT_RANDOM, ( uint32 )pnStack - sizeof( anRandom ),
		/* the path of the program, below them */
		AT_EXECFN, ( uint32 )pzExecFn,
		AT_NULL, 0
	};
	uint32 nArgCountWord = nArgCount;
	uint32 nNull = 0;
	ArgCopy_s *psNode;
	int nStringSize = 0;
	char *pStrings;
	uint32 *pnVector;
	uint32 *pnEntry;

	for ( psNode = psArgs; psNode != NULL; psNode = psNode->psNext )
	{
		nStringSize += psNode->nBufSize;
	}
	for ( psNode = psEnv; psNode != NULL; psNode = psNode->psNext )
	{
		nStringSize += psNode->nBufSize;
	}
	get_random_bytes( anRandom, sizeof( anRandom ) );
	if ( memcpy_to_user( ( char * )pnStack - sizeof( anRandom ), anRandom, sizeof( anRandom ) ) < 0 )
	{
		return ( NULL );
	}
	if ( memcpy_to_user( pzExecFn, pzPath, nPathSize ) < 0 )
	{
		return ( NULL );
	}
	pStrings = pzExecFn - ( ( nStringSize + 3 ) & ~3 );
	pnVector = ( uint32 * )pStrings - ( 1 + nArgCount + 1 + nEnvCount + 1 ) - sizeof( anAuxVec ) / sizeof( uint32 );
	pnEntry = pnVector;

	if ( memcpy_to_user( pnVector++, &nArgCountWord, sizeof( uint32 ) ) < 0 )
	{
		return ( NULL );
	}
	if ( copy_strings_to_stack( psArgs, &pnVector, &pStrings ) < 0 || memcpy_to_user( pnVector++, &nNull, sizeof( uint32 ) ) < 0 )
	{
		return ( NULL );
	}
	if ( copy_strings_to_stack( psEnv, &pnVector, &pStrings ) < 0 || memcpy_to_user( pnVector++, &nNull, sizeof( uint32 ) ) < 0 )
	{
		return ( NULL );
	}
	if ( memcpy_to_user( pnVector, anAuxVec, sizeof( anAuxVec ) ) < 0 )
	{
		return ( NULL );
	}
	return ( pnEntry );
}

int sys_execve( SysCallRegs_s *psRegs )
{
	const char *a_pzPath = ( const char * )psRegs->ebx;
	char *const *argv = ( char *const * )psRegs->ecx;
	char *const *envv = ( char *const * )psRegs->edx;
	Thread_s *psThread;
	Process_s *psProc;
	LinuxProgram_s sProgram;
	int nFile;
	int nAllowed;
	int nEnvCount;
	ArgCopy_s *psEnvCopy = NULL;
	ArgCopy_s *psArgCopy = NULL;
	Inode_s *psBinDir;
	int nArgCount;
	char *pzPath;
	int nError;
	char zCommand[OS_NAME_LENGTH];
	area_id nStackArea;
	AreaInfo_s sAreaInfo;
	uint32 *plUserStack;
	uint32 *plEntryStack;
	uint32 nFlg;
	struct stat sStat;
	int i;

	nError = strndup_from_user( a_pzPath, PATH_MAX, &pzPath );

	if ( nError < 0 )
	{
		return ( nError );
	}

	psThread = CURRENT_THREAD;
	psProc = psThread->tr_psProcess;

	/* The directory the file is in, after a link at the end of the path,
	 * becomes the program's (IoContext_s::ic_psBinDir).
	 */
	nFile = extended_open( true, NULL, pzPath, &psBinDir, O_RDONLY, 0 );

	if ( nFile < 0 )
	{
		kfree( pzPath );
		return ( nFile );
	}
	nError = fstat( nFile, &sStat );
	if ( nError < 0 )
	{
		printk( "Error: sys_execve() failed to stat %s\n", pzPath );
		close( nFile );
		put_inode( psBinDir );
		kfree( pzPath );
		return ( nError );
	}
	nAllowed = check_run( nFile );
	close( nFile );
	if ( S_ISDIR( sStat.st_mode ) )
	{
		put_inode( psBinDir );
		kfree( pzPath );
		return ( -EISDIR );
	}
	if ( !S_ISREG( sStat.st_mode ) )
	{
		put_inode( psBinDir );
		kfree( pzPath );
		return ( -EINVAL );
	}
	if ( nAllowed < 0 )
	{
		put_inode( psBinDir );
		kfree( pzPath );
		return ( nAllowed );
	}

	psEnvCopy = copy_arg_list( envv, &nEnvCount );

	if ( psEnvCopy == NULL && envv != NULL )
	{
		printk( "Error: execve() failed to clone environment %p\n", envv );
		put_inode( psBinDir );
		kfree( pzPath );
		return ( -ENOMEM );
	}
	psArgCopy = copy_arg_list( argv, &nArgCount );
	if ( psArgCopy == NULL )
	{
		printk( "Error: execve() failed to clone argument list\n" );
		free_arg_copy( psEnvCopy );
		put_inode( psBinDir );
		kfree( pzPath );
		return ( -ENOMEM );
	}
	/* past the point of no return: the program's file, for "^/" paths
	 * and /proc/self/exe
	 */
	if ( psProc->pr_psIoContext->ic_psBinDir != NULL )
	{
		put_inode( psProc->pr_psIoContext->ic_psBinDir );
	}
	psProc->pr_psIoContext->ic_psBinDir = psBinDir;
	psProc->pr_psIoContext->ic_nBinNode = sStat.st_ino;
	close_all_images( psProc->pr_psImageContext );

	empty_mem_context( psProc->tc_psMemSeg );

	if ( psArgCopy->nCount > 0 )
	{
		const char *pzCmd = strrchr( psArgCopy->apzArgs[0], '/' );

		strncpy( zCommand, ( NULL != pzCmd ) ? pzCmd + 1 : psArgCopy->apzArgs[0], OS_NAME_LENGTH - 1 );
		zCommand[OS_NAME_LENGTH - 1] = '\0';
	}
	else
		zCommand[0] = '\0';

	nError = load_linux_program( pzPath, &sProgram );
	if ( nError < 0 )
	{
		goto error;
	}

	psProc->pr_nHeapArea = -1;
	psProc->pr_nBrk = 0;

	/* before the start-up stack, which tells the program its ids */
	if ( sStat.st_mode & S_ISUID )
	{
		psProc->pr_nSUID = psProc->pr_nEUID = psProc->pr_nFSUID = sStat.st_uid;
	}
	if ( sStat.st_mode & S_ISGID )
	{
		psProc->pr_nSGID = psProc->pr_nEGID = psProc->pr_nFSGID = sStat.st_gid;
	}

	for ( i = 0; i < psProc->pr_psIoContext->ic_nCount; ++i )
	{
		if ( GETBIT( psProc->pr_psIoContext->ic_panCloseOnExec, i ) )
		{
			sys_close( i );
			SETBIT( psProc->pr_psIoContext->ic_panCloseOnExec, i, false );
		}
	}
	exec_free_semaphores( psProc );

	psThread->tr_nFlags = 0;	// clear FPU usage flags
	psThread->tr_nUStackSize = MAIN_THREAD_STACK_SIZE;
	psThread->tr_pUserStack = NULL;
	nStackArea = create_area( "main_stack", &psThread->tr_pUserStack, psThread->tr_nUStackSize, psThread->tr_nUStackSize, AREA_FULL_ACCESS | AREA_ANY_ADDRESS | AREA_TOP_DOWN, AREA_NO_LOCK );

	if ( nStackArea < 0 )
	{
		nError = nStackArea;
		printk( "sys_execve() : Failed to create stack area\n" );
		goto error;
	}

	get_area_info( nStackArea, &sAreaInfo );
	psThread->tr_nStackArea = nStackArea;
	psThread->tr_pThreadData = NULL;	/* until set_thread_area() */
	plUserStack = ( uint32 * )( ( uint8 * )sAreaInfo.pAddress + psThread->tr_nUStackSize );

	/* Signals with a handler go back to the default action. Ignored
	 * signals stay ignored, and the mask and pending signals are kept. */
	for ( i = 0; i < _NSIG; ++i )
	{
		bool bIgnored = ( psThread->tr_apsSigHandlers[i].sa_handler == SIG_IGN );

		memset( &psThread->tr_apsSigHandlers[i], 0, sizeof( SigAction_s ) );
		if ( bIgnored )
		{
			psThread->tr_apsSigHandlers[i].sa_handler = SIG_IGN;
		}
	}
	psThread->tr_nAltStack = 0;
	psThread->tr_nAltStackSize = 0;

	plEntryStack = init_sysv_stack( plUserStack, psArgCopy, nArgCount, psEnvCopy, nEnvCount, &sProgram, pzPath );
	free_arg_copy( psEnvCopy );
	free_arg_copy( psArgCopy );
	if ( plEntryStack == NULL )
	{
		nError = -EFAULT;
		goto error;
	}

	rename_thread( -1, zCommand );
	rename_process( -1, zCommand );

	psRegs->oldss = DS_USER;
	psRegs->oldesp = ( uint32 )plEntryStack;
	psRegs->eip = sProgram.lp_nEntry;
	psRegs->cs = CS_USER;

	psRegs->ds = DS_USER;
	psRegs->es = DS_USER;
	psRegs->fs = DS_USER;

	nFlg = cli();
	psRegs->gs = GS_TLS;
	set_cpu_gdt_desc_base( get_processor_id(), GS_TLS, ( uint32 )psThread->tr_pThreadData );

	g_bKernelInitialized = true;

	__asm__ __volatile__( "mov %0,%%ax; mov %%ax,%%gs"::"r"( psRegs->gs ):"ax" );

	put_cpu_flags( nFlg );

	kfree( pzPath );
	end_exec_wait( psProc );

	/* A kernel thread that becomes a program (init) leaves the frame
	 * that made this call, above its registers (KASAN). */
	kasan_unpoison_stack_above( psRegs );

	return ( 0 );
      error:
	printk( "ERROR : execve(%s) failed. Too late to recover, will exit\n", pzPath );
	kfree( pzPath );
	do_exit( 1 << 8 );	/* We did pass the point of no return :(        */
	return ( -1 );		// If we got this far something went seriously wrong!
}


int execve( const char *pzPath, char *const *argv, char *const *envv )
{
	int nError;
	__asm__ volatile ( FRAME_CALL( _frame_execve ):"=a" ( nError ):"b"( ( int )pzPath ), "c"( ( int )argv ), "d"( ( int )envv ) : "cc", "memory" );

	return ( nError );
}
