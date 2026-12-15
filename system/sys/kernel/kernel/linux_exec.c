/*
 *  The Syllable kernel
 *  Loading of programs that use the Linux-shaped system calls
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
 * A Linux program is mapped into memory by its program headers and nothing
 * else is done with it: no symbols are read and nothing is relocated, as
 * kernel/elf.c does for the programs of the old interface. A program that
 * needs libraries names an interpreter, the dynamic loader of the C
 * library; the kernel maps that too and starts it instead of the program.
 */

#include <kernel/types.h>
#include <kernel/elf.h>
#include <kernel/areas.h>
#include <kernel/filesystem.h>
#include <kernel/fcntl.h>
#include <kernel/string.h>
#include <kernel/malloc.h>
#include <kernel/kdebug.h>
#include <posix/errno.h>
#include <posix/limits.h>
#include <macros.h>

#include <inc/scheduler.h>
#include <inc/areas.h>
#include <inc/linux_exec.h>

#include "vfs/vfs.h"

#define MAX_PROGRAM_HEADERS	64

/* The bits of ph_nFlags */
enum
{
	PF_X = 1,
	PF_W = 2,
	PF_R = 4
};

typedef struct
{
	int nFile;
	File_s *psFile;
	Elf32_ElfHdr_s sHeader;
	Elf32_PrgHeader_s *pasSegments;
} ElfFile_s;

static void close_elf_file( ElfFile_s *psElf )
{
	if ( psElf->pasSegments != NULL )
	{
		kfree( psElf->pasSegments );
	}
	if ( psElf->psFile != NULL )
	{
		put_fd( psElf->psFile );
	}
	if ( psElf->nFile >= 0 )
	{
		close( psElf->nFile );
	}
}

/* Opens a file and reads its ELF header and program headers. -ENOEXEC if
 * it is not an ELF file for this processor that we can map.
 */
static int open_elf_file( const char *pzPath, ElfFile_s *psElf )
{
	Elf32_ElfHdr_s *psHeader = &psElf->sHeader;
	int nSize;
	int nError;

	psElf->psFile = NULL;
	psElf->pasSegments = NULL;
	psElf->nFile = open( pzPath, O_RDONLY );
	if ( psElf->nFile < 0 )
	{
		return ( psElf->nFile );
	}
	nError = check_run( psElf->nFile );
	if ( nError < 0 )
	{
		goto error;
	}
	psElf->psFile = get_fd( true, psElf->nFile );
	if ( psElf->psFile == NULL )
	{
		nError = -EBADF;
		goto error;
	}
	nError = read_pos_p( psElf->psFile, 0, psHeader, sizeof( *psHeader ) );
	if ( nError != sizeof( *psHeader ) || psHeader->e_anIdent[0] != 0x7f || psHeader->e_anIdent[1] != 'E' ||
	     psHeader->e_anIdent[2] != 'L' || psHeader->e_anIdent[3] != 'F' || psHeader->e_anIdent[4] != ELFCLASS32 ||
	     psHeader->e_nMachine != EM_386 || psHeader->e_nProgHdrEntrySize != sizeof( Elf32_PrgHeader_s ) ||
	     psHeader->e_nProgHdrCount < 1 || psHeader->e_nProgHdrCount > MAX_PROGRAM_HEADERS )
	{
		nError = ( nError < 0 ) ? nError : -ENOEXEC;
		goto error;
	}
	nSize = psHeader->e_nProgHdrCount * sizeof( Elf32_PrgHeader_s );
	psElf->pasSegments = kmalloc( nSize, MEMF_KERNEL );
	if ( psElf->pasSegments == NULL )
	{
		nError = -ENOMEM;
		goto error;
	}
	nError = read_pos_p( psElf->psFile, psHeader->e_nProgHdrOff, psElf->pasSegments, nSize );
	if ( nError != nSize )
	{
		nError = ( nError < 0 ) ? nError : -ENOEXEC;
		goto error;
	}
	return ( 0 );
      error:
	close_elf_file( psElf );
	return ( nError );
}

/* Maps the segments of a file, each nBias above the address it names.
 * Returns the address of the program headers in memory in *pnHeaders, 0 if
 * no segment holds them.
 */
static int map_segments( ElfFile_s *psElf, uint32 nBias, uint32 *pnHeaders )
{
	int i;

	*pnHeaders = 0;
	for ( i = 0; i < psElf->sHeader.e_nProgHdrCount; ++i )
	{
		Elf32_PrgHeader_s *psSegment = &psElf->pasSegments[i];
		uint32 nPageOffset = psSegment->ph_nVirtualAddress & ~PAGE_MASK;
		uintptr_t nStart = ( psSegment->ph_nVirtualAddress & PAGE_MASK ) + nBias;
		uint32 nSize = ( nPageOffset + psSegment->ph_nMemSize + PAGE_SIZE - 1 ) & PAGE_MASK;
		uint32 nProtection = 0;
		int nError;

		if ( psSegment->ph_nType != PT_LOAD || psSegment->ph_nMemSize == 0 )
		{
			continue;
		}
		/* in the memory of programs, and at the same place in its page as in the file */
		if ( nStart < AREA_FIRST_USER_ADDRESS || nStart + ( nSize - 1 ) < nStart || psSegment->ph_nFileSize > psSegment->ph_nMemSize ||
		     ( psSegment->ph_nOffset & ~PAGE_MASK ) != nPageOffset )
		{
			printk( "Error: map_segments(): segment %d at %08x cannot be mapped\n", i, psSegment->ph_nVirtualAddress );
			return ( -ENOEXEC );
		}
		if ( psSegment->ph_nFlags & PF_R )
		{
			nProtection |= AREA_READ;
		}
		if ( psSegment->ph_nFlags & PF_W )
		{
			nProtection |= AREA_READ | AREA_WRITE;
		}
		if ( psSegment->ph_nFlags & PF_X )
		{
			nProtection |= AREA_EXEC;
		}
		/* What the segment has above its part of the file is zeroed: an
		 * area takes only as many bytes from its file as it is told to.
		 */
		if ( psSegment->ph_nFileSize > 0 )
		{
			nError = map_memory( &nStart, nSize, nProtection, true, psElf->psFile, psSegment->ph_nOffset - nPageOffset, nPageOffset + psSegment->ph_nFileSize );
		}
		else
		{
			nError = map_memory( &nStart, nSize, nProtection, true, NULL, 0, 0 );
		}
		if ( nError < 0 )
		{
			printk( "Error: map_segments(): segment %d at %08x: error %d\n", i, psSegment->ph_nVirtualAddress, nError );
			return ( nError );
		}
		if ( psElf->sHeader.e_nProgHdrOff >= psSegment->ph_nOffset &&
		     psElf->sHeader.e_nProgHdrOff + psElf->sHeader.e_nProgHdrCount * sizeof( Elf32_PrgHeader_s ) <= psSegment->ph_nOffset + psSegment->ph_nFileSize )
		{
			*pnHeaders = nBias + psSegment->ph_nVirtualAddress + ( psElf->sHeader.e_nProgHdrOff - psSegment->ph_nOffset );
		}
	}
	return ( 0 );
}

/* The addresses that the segments of a file name: the page of the first
 * and the last byte. false if it has no segments to map.
 */
static bool segment_range( ElfFile_s *psElf, uint32 *pnFirst, uint32 *pnLast )
{
	int i;

	*pnFirst = 0xffffffff;
	*pnLast = 0;
	for ( i = 0; i < psElf->sHeader.e_nProgHdrCount; ++i )
	{
		Elf32_PrgHeader_s *psSegment = &psElf->pasSegments[i];

		if ( psSegment->ph_nType == PT_LOAD && psSegment->ph_nMemSize > 0 )
		{
			*pnFirst = min( *pnFirst, psSegment->ph_nVirtualAddress & PAGE_MASK );
			*pnLast = max( *pnLast, psSegment->ph_nVirtualAddress + psSegment->ph_nMemSize - 1 );
		}
	}
	return ( *pnFirst <= *pnLast );
}

/* Maps a position-independent file where there is room for all of it.
 * Returns in *pnBias what was added to the addresses it names.
 */
static int map_segments_anywhere( ElfFile_s *psElf, uint32 *pnBias, uint32 *pnHeaders )
{
	uint32 nFirst;
	uint32 nLast;
	uintptr_t nAddress = 0;
	int nError;

	if ( segment_range( psElf, &nFirst, &nLast ) == false )
	{
		return ( -ENOEXEC );
	}
	/* find room for the whole of it, then map the segments into that room */
	nError = map_memory( &nAddress, ( nLast - nFirst + PAGE_SIZE ) & PAGE_MASK, 0, false, NULL, 0, 0 );
	if ( nError < 0 )
	{
		return ( nError );
	}
	*pnBias = nAddress - nFirst;
	return ( map_segments( psElf, *pnBias, pnHeaders ) );
}

/* Maps the interpreter, a position-independent file. Returns its base
 * address and its entry point.
 */
static int load_interpreter( const char *pzPath, uint32 *pnBase, uint32 *pnEntry )
{
	ElfFile_s sElf;
	uint32 nHeaders;
	int nError;

	nError = open_elf_file( pzPath, &sElf );
	if ( nError < 0 )
	{
		printk( "Error: the interpreter %s cannot be loaded: error %d\n", pzPath, nError );
		return ( nError );
	}
	nError = -ENOEXEC;
	if ( sElf.sHeader.e_nType == ET_DYN )
	{
		nError = map_segments_anywhere( &sElf, pnBase, &nHeaders );
		*pnEntry = *pnBase + sElf.sHeader.e_nEntry;
	}
	close_elf_file( &sElf );
	return ( nError );
}

/**
 * Maps a Linux program into the memory of the calling process, which
 * sys_execve() has emptied, and its interpreter if it names one.
 * \param pzPath the program.
 * \param psProgram what the start-up stack and the first jump need.
 * \return 0; 1 if the file is not a Linux program (nothing is mapped then:
 *     it may be one for the old interface); or a negative error code.
 */
int load_linux_program( const char *pzPath, LinuxProgram_s *psProgram )
{
	ElfFile_s sElf;
	char *pzInterpreter;
	uint32 nFirst;
	uint32 nLast;
	uint32 nBias = 0;
	int nError;
	int i;

	nError = open_elf_file( pzPath, &sElf );
	if ( nError < 0 )
	{
		return ( ( nError == -ENOEXEC ) ? 1 : nError );
	}
	/* A Linux program is linked at a fixed address (ET_EXEC), or it is
	 * position independent and linked at address 0. The programs built
	 * for the old system calls are ET_DYN too, but linked at the address
	 * they run at.
	 */
	if ( sElf.sHeader.e_nType != ET_EXEC &&
	     ( sElf.sHeader.e_nType != ET_DYN || segment_range( &sElf, &nFirst, &nLast ) == false || nFirst != 0 ) )
	{
		close_elf_file( &sElf );
		return ( 1 );
	}
	memset( psProgram, 0, sizeof( *psProgram ) );
	psProgram->lp_nHeaderSize = sizeof( Elf32_PrgHeader_s );
	psProgram->lp_nHeaderCount = sElf.sHeader.e_nProgHdrCount;

	if ( sElf.sHeader.e_nType == ET_EXEC )
	{
		nError = map_segments( &sElf, 0, &psProgram->lp_nHeaders );
	}
	else
	{
		nError = map_segments_anywhere( &sElf, &nBias, &psProgram->lp_nHeaders );
	}
	psProgram->lp_nProgramEntry = nBias + sElf.sHeader.e_nEntry;
	psProgram->lp_nEntry = psProgram->lp_nProgramEntry;

	for ( i = 0; nError >= 0 && i < sElf.sHeader.e_nProgHdrCount; ++i )
	{
		Elf32_PrgHeader_s *psSegment = &sElf.pasSegments[i];

		if ( psSegment->ph_nType != PT_INTERP )
		{
			continue;
		}
		if ( psSegment->ph_nFileSize < 2 || psSegment->ph_nFileSize > PATH_MAX )
		{
			nError = -ENOEXEC;
			break;
		}
		pzInterpreter = kmalloc( psSegment->ph_nFileSize, MEMF_KERNEL );
		if ( pzInterpreter == NULL )
		{
			nError = -ENOMEM;
			break;
		}
		nError = read_pos_p( sElf.psFile, psSegment->ph_nOffset, pzInterpreter, psSegment->ph_nFileSize );
		if ( nError != psSegment->ph_nFileSize || pzInterpreter[psSegment->ph_nFileSize - 1] != '\0' )
		{
			nError = ( nError < 0 ) ? nError : -ENOEXEC;
		}
		else
		{
			nError = load_interpreter( pzInterpreter, &psProgram->lp_nInterpreterBase, &psProgram->lp_nEntry );
		}
		kfree( pzInterpreter );
		break;
	}
	close_elf_file( &sElf );
	return ( ( nError < 0 ) ? nError : 0 );
}
