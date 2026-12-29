/*
 * Run by memory_test: mmap, munmap and mprotect of the Linux system
 * calls on parts of a mapping, MAP_FIXED, and a mapped file.
 *
 * Check permissions both through the kernel (write and read) and by
 * touching a protected page with a SIGSEGV handler installed.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <syllable/areas.h>
#include "access_fault.h"

#define PAGE 4096

static int g_anPipe[2];

/* 'r' if the kernel can read the page for us, '-' if not */
static char readable( const char *pPage )
{
	char nByte;

	if ( write( g_anPipe[1], pPage, 1 ) != 1 )
	{
		return ( errno == EFAULT ) ? '-' : '?';
	}
	read( g_anPipe[0], &nByte, 1 );
	return 'r';
}

/* 'w' if the kernel can write the page for us, '-' if not. Puts back what was there. */
static char writable( char *pPage )
{
	char nByte = 0;
	char nOld = 0;

	if ( readable( pPage ) == 'r' )
	{
		nOld = pPage[0];
	}
	write( g_anPipe[1], &nOld, 1 );
	if ( read( g_anPipe[0], pPage, 1 ) != 1 )
	{
		read( g_anPipe[0], &nByte, 1 );
		return ( errno == EFAULT ) ? '-' : '?';
	}
	return 'w';
}

/* prints what can be done with each of nCount pages */
static void show( const char *pzWhat, char *pStart, int nCount )
{
	int i;

	printf( "  %s:", pzWhat );
	for ( i = 0; i < nCount; ++i )
	{
		printf( " %c%c", readable( pStart + i * PAGE ), writable( pStart + i * PAGE ) );
	}
	printf( "\n" );
}

/* writes the number of each page into it */
static void fill( char *pStart, int nCount )
{
	int i;

	for ( i = 0; i < nCount; ++i )
	{
		memset( pStart + i * PAGE, 'a' + i, PAGE );
	}
}

/* prints the first and last byte of each page that can be read */
static void contents( const char *pzWhat, char *pStart, int nCount )
{
	int i;

	printf( "  %s:", pzWhat );
	for ( i = 0; i < nCount; ++i )
	{
		char *pPage = pStart + i * PAGE;

		if ( readable( pPage ) != 'r' )
		{
			printf( " --" );
		}
		else
		{
			printf( " %c%c", pPage[0] ? pPage[0] : '0', pPage[PAGE - 1] ? pPage[PAGE - 1] : '0' );
		}
	}
	printf( "\n" );
}

static const char *result( int nResult )
{
	return ( nResult == 0 ) ? "ok" : strerror( errno );
}

/* "same" if the page holds what the file holds at nOffset */
static const char *compare( int nFile, const char *pPage, off_t nOffset )
{
	char acFile[PAGE];

	memset( acFile, 0, PAGE );
	if ( pread( nFile, acFile, PAGE, nOffset ) < 0 )
	{
		return strerror( errno );
	}
	return ( memcmp( pPage, acFile, PAGE ) == 0 ) ? "same" : "different";
}

/* A private fork keeps the old page. Later clones share the new page,
 * but only the writer may change it. */
static int shared_pages( void )
{
	char *pBase = NULL, *pRead = NULL, *pWrite = NULL;
	int nStatus, anWait[2];
	area_id hRead, hWrite;
	area_id hArea = create_area( "shared", ( void ** )&pBase, 2 * PAGE, AREA_READ | AREA_WRITE, AREA_NO_LOCK );

	if ( hArea < 0 || pipe( anWait ) < 0 )
		return 0;
	pBase[0] = 'a';
	pid_t hChild = fork();
	if ( hChild == 0 )
	{
		char nByte;

		close( anWait[1] );
		_exit( read( anWait[0], &nByte, 1 ) != 1 || pBase[0] != 'a' || pBase[PAGE] != 0 );
	}
	close( anWait[0] );
	hRead = clone_area( "reader", ( void ** )&pRead, AREA_READ, AREA_NO_LOCK, hArea );
	hWrite = clone_area( "writer", ( void ** )&pWrite, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea );
	if ( hChild < 0 || hRead < 0 || hWrite < 0 || !access_denied( pRead, 1 ) )
		return 0;
	pWrite[0] = 'b';
	pBase[PAGE] = 'c';
	if ( pBase[0] != 'b' || pRead[0] != 'b' || pRead[PAGE] != 'c' || pWrite[PAGE] != 'c' ||
	     writable( pRead ) != '-' || !access_denied( pRead, 1 ) || !access_denied( pRead + PAGE, 1 ) ||
	     write( anWait[1], "x", 1 ) != 1 || waitpid( hChild, &nStatus, 0 ) < 0 || nStatus != 0 )
		return 0;
	close( anWait[1] );
	if ( delete_area( hArea ) < 0 || delete_area( hWrite ) < 0 || pRead[0] != 'b' ||
	     !access_denied( pRead, 1 ) || delete_area( hRead ) < 0 )
		return 0;

	for ( int i = AREA_NO_LOCK; i <= AREA_CONTIGUOUS; ++i )
	{
		pBase = NULL;
		hArea = create_area( "read only", ( void ** )&pBase, PAGE, AREA_READ, i );
		if ( hArea < 0 || *pBase != 0 || !access_denied( pBase, 1 ) ||
		     grant_area( hArea, getpid(), AREA_READ | AREA_WRITE ) >= 0 || errno != EACCES ||
		     clone_area( "upgrade", NULL, AREA_READ | AREA_WRITE, AREA_NO_LOCK, hArea ) >= 0 ||
		     errno != EACCES || delete_area( hArea ) < 0 )
			return 0;
	}
	return 1;
}

/* a file, here the program itself, mapped into memory */
static void mapped_file( const char *pzPath )
{
	struct stat sStat;
	char *pFile;
	char *pOther;
	pid_t hChild;
	off_t nLast;
	int nFile = open( pzPath, O_RDONLY );
	int i;

	printf( "a mapped file\n" );
	if ( nFile < 0 || fstat( nFile, &sStat ) != 0 )
	{
		printf( "  open failed: %s\n", strerror( errno ) );
		return;
	}
	/* mmap returns an address. Bound the search for our own handle by
	 * two areas allocated on either side of the mapping. */
	area_id hBefore = create_area( "before", NULL, PAGE, AREA_READ, AREA_NO_LOCK );
	pFile = mmap( NULL, 4 * PAGE, PROT_READ, MAP_PRIVATE, nFile, 0 );
	if ( pFile == MAP_FAILED )
	{
		printf( "  mmap failed: %s\n", strerror( errno ) );
		return;
	}
	area_id hAfter = create_area( "after", NULL, PAGE, AREA_READ, AREA_NO_LOCK );
	AreaInfo_s sInfo;
	area_id hFile;

	for ( hFile = hBefore + 1; hFile < hAfter; ++hFile )
		if ( get_area_info( hFile, &sInfo ) == 0 && sInfo.pAddress == pFile )
			break;
	if ( hBefore < 0 || hFile >= hAfter ||
	     grant_area( hFile, getpid(), AREA_READ ) >= 0 || errno != EOPNOTSUPP ||
	     clone_area( "file", NULL, AREA_READ, AREA_NO_LOCK, hFile ) >= 0 || errno != EOPNOTSUPP )
		return;
	delete_area( hBefore );
	delete_area( hAfter );
	printf( "  file grants and clones refused\n" );
	show( "mapped for reading", pFile, 4 );
	if ( !access_denied( pFile, 1 ) )
		return;
	printf( "  starts with: %c%c%c\n", pFile[1], pFile[2], pFile[3] );
	printf( "  pages 0 and 2: %s, %s\n", compare( nFile, pFile, 0 ), compare( nFile, pFile + 2 * PAGE, 2 * PAGE ) );
	printf( "  page 1 read and write: %s\n", result( mprotect( pFile + PAGE, PAGE, PROT_READ | PROT_WRITE ) ) );
	show( "then", pFile, 4 );
	memset( pFile + PAGE, 'm', PAGE );
	printf( "  written: %c, and the file: %s\n", pFile[PAGE], compare( nFile, pFile + PAGE, PAGE ) );
	printf( "  pages 2 and 3 still: %s, %s\n", compare( nFile, pFile + 2 * PAGE, 2 * PAGE ), compare( nFile, pFile + 3 * PAGE, 3 * PAGE ) );
	printf( "  unmap page 0: %s\n", result( munmap( pFile, PAGE ) ) );
	show( "then", pFile, 4 );
	printf( "  page 3 after that: %s\n", compare( nFile, pFile + 3 * PAGE, 3 * PAGE ) );

	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		printf( "  the child has: %c, page 2 %s\n", pFile[PAGE], compare( nFile, pFile + 2 * PAGE, 2 * PAGE ) );
		fflush( stdout );
		_exit( 0 );
	}
	waitpid( hChild, &i, 0 );

	pOther = mmap( pFile + 2 * PAGE, PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, nFile, 5 * PAGE );
	printf( "  page 5 of the file over page 2: %s, %s\n", ( pOther == pFile + 2 * PAGE ) ? "there" : "failed", compare( nFile, pFile + 2 * PAGE, 5 * PAGE ) );
	show( "then", pFile, 4 );
	printf( "  page 3 after that: %s\n", compare( nFile, pFile + 3 * PAGE, 3 * PAGE ) );

	/* the end of the file: the rest of its last page, and a page after it, are zeroes */
	nLast = sStat.st_size & ~( off_t )( PAGE - 1 );
	pOther = mmap( NULL, 2 * PAGE, PROT_READ, MAP_PRIVATE, nFile, nLast );
	if ( pOther == MAP_FAILED )
	{
		printf( "  mmap of the end failed: %s\n", strerror( errno ) );
	}
	else
	{
		printf( "  the last page: %s, after it: %s\n", compare( nFile, pOther, nLast ), ( pOther[PAGE] == 0 && pOther[2 * PAGE - 1] == 0 ) ? "zeroes" : "something" );
		munmap( pOther, 2 * PAGE );
	}
	pOther = mmap( NULL, PAGE, PROT_READ, MAP_SHARED, nFile, 0 );
	printf( "  shared, for reading: %s\n", ( pOther == MAP_FAILED ) ? strerror( errno ) : compare( nFile, pOther, 0 ) );
	pOther = mmap( NULL, PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, nFile, 0 );
	printf( "  shared, for writing: %s\n", ( pOther == MAP_FAILED ) ? strerror( errno ) : "mapped" );
	printf( "  unmap the rest: %s\n", result( munmap( pFile, 4 * PAGE ) ) );
	show( "then", pFile, 4 );
	close( nFile );
	pOther = mmap( NULL, PAGE, PROT_READ, MAP_PRIVATE, g_anPipe[0], 0 );
	printf( "  a pipe: %s\n", ( pOther == MAP_FAILED ) ? strerror( errno ) : "mapped" );
}

int main( int argc, char **argv )
{
	char *pMemory;
	char *pOther;
	char acLine[16];
	int anData[2];
	pid_t hChild;
	int nStatus;
	int i;

	if ( pipe( g_anPipe ) != 0 || pipe( anData ) != 0 )
	{
		printf( "pipe failed: %s\n", strerror( errno ) );
		return 1;
	}

	printf( "a part of a mapping\n" );
	pMemory = mmap( NULL, 8 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	if ( pMemory == MAP_FAILED )
	{
		printf( "mmap failed: %s\n", strerror( errno ) );
		return 1;
	}
	fill( pMemory, 8 );
	show( "mapped", pMemory, 8 );
	printf( "  unmap pages 2 and 3: %s\n", result( munmap( pMemory + 2 * PAGE, 2 * PAGE ) ) );
	show( "then", pMemory, 8 );
	contents( "holds", pMemory, 8 );
	printf( "  unmap them again: %s\n", result( munmap( pMemory + 2 * PAGE, 2 * PAGE ) ) );

	printf( "protection\n" );
	printf( "  page 5 read only: %s\n", result( mprotect( pMemory + 5 * PAGE, PAGE, PROT_READ ) ) );
	printf( "  page 6 no access: %s\n", result( mprotect( pMemory + 6 * PAGE, PAGE, PROT_NONE ) ) );
	if ( !access_denied( pMemory + 5 * PAGE, 1 ) || !access_denied( pMemory + 6 * PAGE, 0 ) )
		return 1;
	show( "then", pMemory, 8 );
	contents( "holds", pMemory, 8 );
	printf( "  pages 4 to 7 read and write: %s\n", result( mprotect( pMemory + 4 * PAGE, 4 * PAGE, PROT_READ | PROT_WRITE ) ) );
	pMemory[5 * PAGE + 1] = 'X';
	pMemory[6 * PAGE + 1] = 'Y';
	show( "then", pMemory, 8 );
	contents( "holds", pMemory, 8 );
	printf( "  written: %c%c\n", pMemory[5 * PAGE + 1], pMemory[6 * PAGE + 1] );
	printf( "  over the hole: %s\n", result( mprotect( pMemory, 8 * PAGE, PROT_READ ) ) );
	show( "then", pMemory, 8 );
	printf( "  pages 0 and 1 read and write: %s\n", result( mprotect( pMemory, 2 * PAGE, PROT_READ | PROT_WRITE ) ) );

	printf( "a fixed address\n" );
	pOther = mmap( pMemory + PAGE, 4 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 );
	printf( "  pages 1 to 4: %s\n", ( pOther == pMemory + PAGE ) ? "there" : ( pOther == MAP_FAILED ) ? strerror( errno ) : "elsewhere" );
	show( "then", pMemory, 8 );
	contents( "holds", pMemory, 8 );
	pOther = mmap( pMemory + PAGE + 1, PAGE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 );
	printf( "  not on a page: %s\n", ( pOther == MAP_FAILED ) ? strerror( errno ) : "mapped" );
	pOther = mmap( ( void * )-PAGE, PAGE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0 );
	printf( "  the last page before 4 GB: %s\n", ( pOther == MAP_FAILED ) ? strerror( errno ) : "mapped" );
	pOther = mmap( NULL, PAGE, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	show( "mapped with no access", pOther, 1 );
	printf( "  then read and write: %s\n", result( mprotect( pOther, PAGE, PROT_READ | PROT_WRITE ) ) );
	pOther[0] = 'Z';
	printf( "  written: %c\n", pOther[0] );
	munmap( pOther, PAGE );

	printf( "the kernel fills memory that lies in two areas\n" );
	fill( pMemory, 8 );
	mprotect( pMemory + 3 * PAGE, PAGE, PROT_READ );
	mprotect( pMemory + 3 * PAGE, PAGE, PROT_READ | PROT_WRITE );
	write( anData[1], "0123456789", 10 );
	i = read( anData[0], pMemory + 3 * PAGE - 5, 10 );
	memcpy( acLine, pMemory + 3 * PAGE - 5, 10 );
	acLine[10] = 0;
	printf( "  read %d: %s\n", i, acLine );
	mprotect( pMemory + 4 * PAGE, PAGE, PROT_READ );
	write( anData[1], "0123456789", 10 );
	i = read( anData[0], pMemory + 4 * PAGE - 5, 10 );
	printf( "  into a page that is read only: %d %s\n", i, ( i < 0 ) ? strerror( errno ) : "" );
	read( anData[0], acLine, 10 );
	mprotect( pMemory + 4 * PAGE, PAGE, PROT_READ | PROT_WRITE );

	printf( "another process\n" );
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		contents( "the child has", pMemory, 8 );
		pMemory[0] = 'C';
		printf( "  the child unmaps pages 6 and 7: %s\n", result( munmap( pMemory + 6 * PAGE, 2 * PAGE ) ) );
		show( "the child then", pMemory, 8 );
		fflush( stdout );
		_exit( 0 );
	}
	waitpid( hChild, &nStatus, 0 );
	contents( "the parent has", pMemory, 8 );

	printf( "several mappings at once\n" );
	pOther = mmap( NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0 );
	munmap( pOther + 4 * PAGE, PAGE );
	mprotect( pOther + 8 * PAGE, PAGE, PROT_READ );
	printf( "  unmap: %s\n", result( munmap( pOther + PAGE, 14 * PAGE ) ) );
	show( "then", pOther, 16 );
	printf( "  the rest: %s\n", result( munmap( pOther, 16 * PAGE ) ) );
	show( "then", pOther, 16 );
	printf( "  the first mapping: %s\n", result( munmap( pMemory, 8 * PAGE ) ) );
	show( "then", pMemory, 8 );

	if ( !shared_pages() )
		return 1;
	printf( "private fork and shared pages keep their permissions\n" );
	mapped_file( argv[0] );

	printf( "the allocator\n" );
	for ( i = 0; i < 200; ++i )
	{
		char *pBlock = malloc( 3000 + i * 1500 );

		if ( pBlock == NULL )
		{
			printf( "  malloc failed at %d\n", i );
			return 1;
		}
		memset( pBlock, i, 3000 + i * 1500 );
		if ( i % 3 != 0 )
		{
			free( pBlock );
		}
	}
	printf( "  200 blocks\n" );
	return 0;
}
