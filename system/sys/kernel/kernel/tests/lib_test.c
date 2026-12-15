/*
 *  Behaviour test for the kernel's lib/ code and timecalc.c.
 *
 *  The sources are compiled with the kernel's own flags and run as a
 *  static 32-bit Linux program, so a compiler or flag change that alters
 *  their behaviour fails here before the kernel boots.
 *  Exit status is the number of failed checks.
 */

#include <kernel/types.h>
#include <kernel/ctype.h>
#include <kernel/string.h>
#include <kernel/stdlib.h>
#include <kernel/malloc.h>
#include <kernel/time.h>
#include <kernel/kdebug.h>
#include <posix/limits.h>
#include <inc/sysbase.h>

/* Step of the round-trip loop in test_time(); 1 checks every second. */
#ifndef TIME_TEST_STEP
#define TIME_TEST_STEP 9973
#endif

static int g_nFailed = 0;

/* Linux system calls; the test has no C library. */
static int linux_syscall( int nCall, int nArg1, int nArg2, int nArg3 )
{
	int nRet;

	__asm__ volatile ( "int $0x80":"=a" ( nRet ):"a"( nCall ), "b"( nArg1 ), "c"( nArg2 ), "d"( nArg3 ):"memory" );
	return nRet;
}

static void print( const char *pzText )
{
	linux_syscall( 4, 1, ( int )pzText, strlen( pzText ) );
}

static void check_failed( int nLine, const char *pzExpr )
{
	char zLine[16];

	sprintf( zLine, "%d", nLine );
	print( "FAIL line " );
	print( zLine );
	print( ": " );
	print( pzExpr );
	print( "\n" );
	g_nFailed++;
}

#define CHECK( expr ) do { if( !( expr ) ) check_failed( __LINE__, #expr ); } while( 0 )

/* What lib/string.c needs from the rest of the kernel. */
void *kmalloc( size_t nSize, int nFlags )
{
	return NULL;
}

int __kfree( void *pBlock )
{
	return 0;
}

int printk( const char *pzFmt, ... )
{
	return 0;
}

/* timecalc.c also holds the time system calls, which read this. */
struct SystemBase g_sSysBase;

void trace_stack( uint32 nEIP, uint32 *pStack )
{
}

static char g_zBuf[256];

/* Formats into g_zBuf and compares the text and the returned length. */
#define CHECK_FMT( expected, ... ) \
	CHECK( sprintf( g_zBuf, __VA_ARGS__ ) == ( int )( sizeof( expected ) - 1 ) && strcmp( g_zBuf, expected ) == 0 )

static void test_sprintf( void )
{
	int nCount = 0;

	CHECK_FMT( "plain", "plain" );
	CHECK_FMT( "-42", "%d", -42 );
	CHECK_FMT( "42", "%i", 42 );
	CHECK_FMT( "   42|42   |00042", "%5d|%-5d|%05d", 42, 42, 42 );
	CHECK_FMT( "007", "%.3d", 7 );
	CHECK_FMT( "+5  5", "%+d % d", 5, 5 );
	CHECK_FMT( "  -7", "%*d", 4, -7 );
	CHECK_FMT( "-7  |", "%*d|", -4, -7 );
	CHECK_FMT( "ff FF 0xff 377 0377", "%x %X %#x %o %#o", 255, 255, 255, 255, 255 );
	CHECK_FMT( "4294967295", "%u", 4294967295u );
	CHECK_FMT( "4000000000", "%lu", 4000000000ul );
	CHECK_FMT( "-5 5", "%ld %ld", -5l, 5l );
	CHECK_FMT( "-1234567890123", "%Ld", -1234567890123ll );
	CHECK_FMT( "123456789abcdef0", "%Lx", 0x123456789abcdef0ll );
	CHECK_FMT( "-32768 32768", "%hd %hu", 0x18000, 0x18000 );
	CHECK_FMT( "abc|       abc|abc       |ab", "%s|%10s|%-10s|%.2s", "abc", "abc", "abc", "abc" );
	CHECK_FMT( "<NULL>", "%s", ( char * )NULL );
	CHECK_FMT( "x|    x|x    |", "%c|%5c|%-5c|", 'x', 'x', 'x' );
	CHECK_FMT( "0x00001234", "%p", ( void * )0x1234 );
	CHECK_FMT( "100%", "100%%" );
	CHECK_FMT( "%q", "%q" );
	/* %n takes its argument and stores nothing */
	nCount = 7;
	CHECK_FMT( "abcdef 5", "abc%ndef %d", &nCount, 5 );
	CHECK( nCount == 7 );
}

/* Formats into the first nSize bytes of g_zBuf: the length is that of the
   whole text, the buffer has what fits with a 0 after it, and the byte
   after the nSize is not touched. */
#define CHECK_CUT( expected, length, nSize, ... ) \
	do { \
		memset( g_zBuf, '#', sizeof( g_zBuf ) ); \
		CHECK( snprintf( g_zBuf, nSize, __VA_ARGS__ ) == length ); \
		CHECK( ( nSize ) == 0 || strcmp( g_zBuf, expected ) == 0 ); \
		CHECK( g_zBuf[nSize] == '#' ); \
	} while( 0 )

static void test_snprintf( void )
{
	CHECK_CUT( "abc", 3, 4, "abc" );
	CHECK_CUT( "abc", 6, 4, "abcdef" );
	CHECK_CUT( "", 6, 1, "abcdef" );
	CHECK_CUT( "", 6, 0, "abcdef" );
	CHECK_CUT( "123", 6, 4, "%d", 123456 );
	CHECK_CUT( "0x0", 10, 4, "%p", ( void * )0x1234 );
	CHECK_CUT( "   ", 10, 4, "%10s", "ab" );
	CHECK_CUT( "ab ", 10, 4, "%-10s", "ab" );
	CHECK_CUT( "001", 12, 4, "%012Lx", 0x123456789all );
	CHECK_CUT( "a-1", 5, 4, "a%dbc", -1 );
	CHECK_CUT( "ab", 3, 3, "ab%c", 'c' );
	CHECK_CUT( "abc 12 de", 9, 32, "%s %d %s", "abc", 12, "de" );
}

static void test_strtol( void )
{
	char *pzEnd;
	const char *pzText;

	pzText = "123";
	CHECK( strtol( pzText, &pzEnd, 10 ) == 123 && pzEnd == pzText + 3 );
	pzText = "  -42x";
	CHECK( strtol( pzText, &pzEnd, 10 ) == -42 && pzEnd == pzText + 5 );
	pzText = "+17";
	CHECK( strtol( pzText, &pzEnd, 10 ) == 17 && pzEnd == pzText + 3 );
	pzText = "abc";
	CHECK( strtol( pzText, &pzEnd, 10 ) == 0 && pzEnd == pzText );
	CHECK( strtol( "0x1F", NULL, 0 ) == 31 );
	CHECK( strtol( "0X1f", NULL, 16 ) == 31 );
	CHECK( strtol( "077", NULL, 0 ) == 63 );
	CHECK( strtol( "77", NULL, 0 ) == 77 );
	CHECK( strtol( "zz", NULL, 36 ) == 1295 );
	CHECK( strtol( "129", NULL, 8 ) == 10 );
	CHECK( strtol( "2147483647", NULL, 10 ) == LONG_MAX );
	CHECK( strtol( "2147483648", NULL, 10 ) == LONG_MAX );
	CHECK( strtol( "-2147483648", NULL, 10 ) == LONG_MIN );
	CHECK( strtol( "-2147483649", NULL, 10 ) == LONG_MIN );
	CHECK( ( unsigned long )strtoul( "4294967295", NULL, 10 ) == ULONG_MAX );
	CHECK( ( unsigned long )strtoul( "4294967296", NULL, 10 ) == ULONG_MAX );
	CHECK( ( unsigned long )strtoul( "ffffffff", NULL, 16 ) == ULONG_MAX );
	CHECK( atol( "  99 bottles" ) == 99 );
}

static void test_string( void )
{
	char zBuf[32];
	char zTok[] = "a,b;;c";

	CHECK( strlen( "" ) == 0 && strlen( "hello" ) == 5 );
	CHECK( strnlen( "hello", 3 ) == 3 && strnlen( "hello", 10 ) == 5 );

	CHECK( strcpy( zBuf, "hello" ) == zBuf && strcmp( zBuf, "hello" ) == 0 );
	CHECK( strcat( zBuf, " you" ) == zBuf && strcmp( zBuf, "hello you" ) == 0 );
	CHECK( strncat( zBuf, "!!!!", 2 ) == zBuf && strcmp( zBuf, "hello you!!" ) == 0 );

	memset( zBuf, 'x', sizeof( zBuf ) );
	strncpy( zBuf, "abc", 6 );
	CHECK( memcmp( zBuf, "abc\0\0\0x", 7 ) == 0 );
	strncpy( zBuf, "12345", 2 );
	CHECK( memcmp( zBuf, "12c", 4 ) == 0 );

	CHECK( strcmp( "abc", "abc" ) == 0 && strcmp( "abc", "abd" ) < 0 && strcmp( "abd", "abc" ) > 0 );
	CHECK( strcmp( "ab", "abc" ) < 0 && strcmp( "abc", "ab" ) > 0 );
	CHECK( strncmp( "abcX", "abcY", 3 ) == 0 && strncmp( "abcX", "abcY", 4 ) < 0 );
	CHECK( stricmp( "HeLLo", "hEllO" ) == 0 && stricmp( "abc", "ABD" ) < 0 );
	CHECK( strnicmp( "HELLO you", "hello me", 6 ) == 0 && strnicmp( "HELLO you", "hello me", 7 ) > 0 );

	strcpy( zBuf, "one two one" );
	CHECK( strchr( zBuf, 't' ) == zBuf + 4 && strchr( zBuf, 'q' ) == NULL );
	CHECK( strrchr( zBuf, 'o' ) == zBuf + 8 && strrchr( zBuf, 'q' ) == NULL );
	CHECK( strstr( zBuf, "two" ) == zBuf + 4 && strstr( zBuf, "one" ) == zBuf && strstr( zBuf, "three" ) == NULL );
	CHECK( strspn( "aabbcd", "ab" ) == 4 && strspn( "xyz", "ab" ) == 0 );
	CHECK( strpbrk( zBuf, "wt" ) == zBuf + 4 && strpbrk( zBuf, "qz" ) == NULL );

	CHECK( strcmp( strtok( zTok, ",;" ), "a" ) == 0 );
	CHECK( strcmp( strtok( NULL, ",;" ), "b" ) == 0 );
	CHECK( strcmp( strtok( NULL, ",;" ), "c" ) == 0 );
	CHECK( strtok( NULL, ",;" ) == NULL );

	CHECK( strlcpy( zBuf, "abcdef", 4 ) == 6 && strcmp( zBuf, "abc" ) == 0 );
	CHECK( strlcpy( zBuf, "ab", 4 ) == 2 && strcmp( zBuf, "ab" ) == 0 );
	CHECK( strlcat( zBuf, "cdef", 5 ) == 6 && strcmp( zBuf, "abcd" ) == 0 );
}

static void test_memory( void )
{
	uint8 anBuf[64];
	uint8 anCopy[64];
	int i;

	CHECK( memset( anBuf, 0xa5, sizeof( anBuf ) ) == anBuf );
	for( i = 0; i < 64; ++i )
		CHECK( anBuf[i] == 0xa5 );

	/* Every length and both alignments, so the word and byte paths are both used. */
	for( i = 0; i <= 33; ++i )
	{
		int j;

		for( j = 0; j < 64; ++j )
			anBuf[j] = j;
		memset( anCopy, 0, sizeof( anCopy ) );
		CHECK( memcpy( anCopy + 1, anBuf + 3, i ) == anCopy + 1 );
		CHECK( anCopy[0] == 0 && anCopy[i + 1] == 0 );
		CHECK( memcmp( anCopy + 1, anBuf + 3, i ) == 0 );

		memset( anCopy, 0xff, 4 );
		memset( anCopy + 4, 0, sizeof( anCopy ) - 4 );
		memset( anCopy + 5, i, i );
		CHECK( anCopy[4] == 0 && anCopy[5 + i] == 0 && ( i == 0 || ( anCopy[5] == i && anCopy[4 + i] == i ) ) );
	}

	for( i = 0; i < 64; ++i )
		anBuf[i] = i;
	memmove( anBuf + 4, anBuf, 20 );	/* overlapping, moving up */
	for( i = 0; i < 20; ++i )
		CHECK( anBuf[i + 4] == i );
	for( i = 0; i < 64; ++i )
		anBuf[i] = i;
	memmove( anBuf, anBuf + 4, 20 );	/* overlapping, moving down */
	for( i = 0; i < 20; ++i )
		CHECK( anBuf[i] == i + 4 );

	CHECK( memcmp( "abcd", "abcd", 4 ) == 0 && memcmp( "abcd", "abce", 4 ) < 0 && memcmp( "abce", "abcd", 4 ) > 0 );
	CHECK( memcmp( "abcd", "abce", 3 ) == 0 );

	for( i = 0; i < 64; ++i )
		anBuf[i] = i;
	CHECK( memscan( anBuf, 40, 64 ) == anBuf + 40 );
	CHECK( memscan( anBuf, 200, 64 ) == anBuf + 64 );
}

static void test_ctype( void )
{
	CHECK( isdigit( '7' ) && !isdigit( 'a' ) );
	CHECK( isalpha( 'q' ) && isalpha( 'Q' ) && !isalpha( '1' ) );
	CHECK( isupper( 'Q' ) && !isupper( 'q' ) && islower( 'q' ) && !islower( 'Q' ) );
	CHECK( isspace( ' ' ) && isspace( '\t' ) && isspace( '\n' ) && !isspace( 'x' ) );
	CHECK( isxdigit( 'f' ) && isxdigit( 'F' ) && !isxdigit( 'g' ) );
	CHECK( toupper( 'a' ) == 'A' && toupper( 'A' ) == 'A' && toupper( '1' ) == '1' );
	CHECK( tolower( 'A' ) == 'a' && tolower( 'a' ) == 'a' && tolower( '1' ) == '1' );
}

static int compare_ints( const void *pA, const void *pB )
{
	int nA = *( const int * )pA;
	int nB = *( const int * )pB;

	return ( nA > nB ) - ( nA < nB );
}

static int compare_strings( const void *pA, const void *pB )
{
	return strcmp( *( const char *const * )pA, *( const char *const * )pB );
}

static void test_qsort( void )
{
	static int anValues[500];
	const char *apzNames[] = { "pear", "apple", "fig", "apple", "banana" };
	uint32 nSeed = 12345;
	uint32 nSum = 0;
	uint32 nSortedSum = 0;
	int i;

	for( i = 0; i < 500; ++i )
	{
		nSeed = nSeed * 1103515245 + 12345;
		anValues[i] = ( int )( nSeed >> 8 ) % 1000 - 500;
		nSum += anValues[i];
	}
	qsort( anValues, 500, sizeof( int ), compare_ints );
	for( i = 0; i < 500; ++i )
	{
		nSortedSum += anValues[i];
		if( i > 0 )
			CHECK( anValues[i - 1] <= anValues[i] );
	}
	CHECK( nSum == nSortedSum );

	qsort( apzNames, 5, sizeof( char * ), compare_strings );
	CHECK( strcmp( apzNames[0], "apple" ) == 0 && strcmp( apzNames[1], "apple" ) == 0 );
	CHECK( strcmp( apzNames[2], "banana" ) == 0 && strcmp( apzNames[3], "fig" ) == 0 );
	CHECK( strcmp( apzNames[4], "pear" ) == 0 );

	qsort( anValues, 0, sizeof( int ), compare_ints );
	qsort( anValues, 1, sizeof( int ), compare_ints );
}

static void check_clock( uint32 nSecs, int nYear, int nMon, int nDay, int nHour, int nMin, int nSec )
{
	ClockTime_s sTime;

	SecToClock( nSecs, &sTime );
	CHECK( sTime.tm_year == nYear && sTime.tm_mon == nMon && sTime.tm_mday == nDay );
	CHECK( sTime.tm_hour == nHour && sTime.tm_min == nMin && sTime.tm_sec == nSec );
}

static void test_time( void )
{
	uint32 nSecs;

	/* tm_year counts from 1900; tm_mon and tm_mday start at 0. */
	check_clock( 0, 70, 0, 0, 0, 0, 0 );
	check_clock( 997, 70, 0, 0, 0, 16, 37 );
	check_clock( 86399, 70, 0, 0, 23, 59, 59 );
	check_clock( 86400, 70, 0, 1, 0, 0, 0 );
	check_clock( 951782399, 100, 1, 27, 23, 59, 59 );	/* 2000-02-28 */
	check_clock( 951782400, 100, 1, 28, 0, 0, 0 );		/* 2000-02-29 */
	check_clock( 951868800, 100, 2, 0, 0, 0, 0 );		/* 2000-03-01 */
	check_clock( 1234567890, 109, 1, 12, 23, 31, 30 );	/* 2009-02-13 */
	check_clock( 4107542399u, 200, 1, 27, 23, 59, 59 );	/* 2100-02-28, not a leap year */
	check_clock( 4107542400u, 200, 2, 0, 0, 0, 0 );	/* 2100-03-01 */
	check_clock( 4294967295u, 206, 1, 6, 6, 28, 15 );	/* 2106-02-07 */

	/* SecToClock() and ClockToSec() are inverses over the whole range. */
	for( nSecs = 0; nSecs < 0xffffd000; nSecs += TIME_TEST_STEP )
	{
		ClockTime_s sTime;

		SecToClock( nSecs, &sTime );
		if( ClockToSec( &sTime ) != nSecs )
		{
			CHECK( ClockToSec( &sTime ) == nSecs );
			break;
		}
	}
}

void _start( void )
{
	test_sprintf();
	test_snprintf();
	test_strtol();
	test_string();
	test_memory();
	test_ctype();
	test_qsort();
	test_time();

	print( g_nFailed == 0 ? "lib_test: all checks passed\n" : "lib_test: FAILED\n" );
	for( ;; )
		linux_syscall( 1, g_nFailed, 0, 0 );
}
