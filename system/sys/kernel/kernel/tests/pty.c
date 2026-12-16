/*
 * Run by pty_test: the terminal behaviour of a pseudo terminal, seen from
 * both of its ends by one process. What is written to the master is input
 * for the programs on the slave; what they write, and the echo of the input,
 * is read from the master.
 *
 * Both ends are opened non-blocking, so a missing byte shows as "nothing"
 * and the test cannot hang. Only test_modes() waits, with a second process.
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int g_nMaster;
static int g_nSlave;
static volatile sig_atomic_t g_nSignal;

static void handler( int nSignal )
{
	g_nSignal = nSignal;
}

/* Reads what is there and prints it, control characters as \xNN. */
static void show( const char *pzName, int nFile )
{
	unsigned char anText[256];
	int nBytes = read( nFile, anText, sizeof( anText ) );
	int i;

	printf( "  %s: ", pzName );
	if ( nBytes < 0 )
	{
		printf( "%s\n", ( errno == EAGAIN ) ? "nothing" : strerror( errno ) );
		return;
	}
	if ( nBytes == 0 )
	{
		printf( "end of file\n" );
		return;
	}
	putchar( '"' );
	for ( i = 0; i < nBytes; ++i )
	{
		if ( anText[i] == '\n' )
		{
			printf( "\\n" );
		}
		else if ( anText[i] == '\r' )
		{
			printf( "\\r" );
		}
		else if ( anText[i] < ' ' || anText[i] >= 0x7f )
		{
			printf( "\\x%02x", anText[i] );
		}
		else
		{
			putchar( anText[i] );
		}
	}
	printf( "\"\n" );
}

/* Types pzKeys on the terminal, then shows the echo and what a program reads. */
static void type( const char *pzTitle, const char *pzKeys )
{
	printf( "%s\n", pzTitle );
	if ( write( g_nMaster, pzKeys, strlen( pzKeys ) ) != ( int )strlen( pzKeys ) )
	{
		printf( "  write failed: %s\n", strerror( errno ) );
	}
	show( "echo", g_nMaster );
	show( "read", g_nSlave );
}

static void show_signal( void )
{
	printf( "  signal: %d\n", ( int )g_nSignal );
	g_nSignal = 0;
}

/* Writes pText to the master as far as it goes, and takes the echo away
 * after each write. Returns how much went, and in pnEcho the length of the
 * echo. */
static int fill( const char *pText, int nLen, int *pnEcho )
{
	char anEcho[4096];
	int nDone = 0;
	int nBytes;

	*pnEcho = 0;
	while ( nDone < nLen && ( nBytes = write( g_nMaster, pText + nDone, nLen - nDone ) ) > 0 )
	{
		nDone += nBytes;
		while ( ( nBytes = read( g_nMaster, anEcho, sizeof( anEcho ) ) ) > 0 )
		{
			*pnEcho += nBytes;
		}
	}
	return nDone;
}

/* More than the terminal holds, 1024 bytes */
static void test_full( void )
{
	char anText[3000];
	int nLeft = sizeof( anText );
	int nEcho;
	int nDone;
	int nRead = 0;
	int nBytes;
	int i;

	printf( "more lines than fit\n" );
	for ( i = 0; i < nLeft; ++i )
	{
		anText[i] = ( i % 4 == 3 ) ? '\n' : 'a';
	}
	nDone = fill( anText, nLeft, &nEcho );
	printf( "  taken: %d, echo: %d\n", nDone, nEcho );
	while ( nLeft > 0 )
	{
		char anLine[16];

		nBytes = read( g_nSlave, anLine, sizeof( anLine ) );
		if ( nBytes < 0 )
		{
			nLeft -= nDone;
			nDone = fill( anText + sizeof( anText ) - nLeft, nLeft, &nBytes );
			nEcho += nBytes;
			if ( nDone <= 0 )
			{
				break;
			}
			continue;
		}
		nRead += nBytes;
	}
	printf( "  in the end read: %d, echo: %d\n", nRead, nEcho );

	printf( "a line that does not fit\n" );
	memset( anText, 'a', sizeof( anText ) );
	nDone = fill( anText, 1500, &nEcho );
	printf( "  taken: %d, echo: %d\n", nDone, nEcho );
	write( g_nMaster, "\x08\n", 2 );
	show( "echo of erase and its end", g_nMaster );
	for ( nRead = 0; ( nBytes = read( g_nSlave, anText, sizeof( anText ) ) ) > 0; )
	{
		nRead += nBytes;
	}
	printf( "  read: %d\n", nRead );
}

/* A terminal is found by its whole name, not by the start of another's. */
static void test_names( void )
{
	struct stat sOpen;
	struct stat sNamed;
	int nOther = open( "/dev/pty/mst/pty_test2", O_RDWR | O_CREAT, 0600 );

	memset( &sNamed, 0, sizeof( sNamed ) );
	fstat( g_nSlave, &sOpen );
	stat( "/dev/pty/slv/pty_test", &sNamed );
	printf( "names: second terminal %s, first one is %s", ( nOther >= 0 ) ? "open" : strerror( errno ), ( sOpen.st_ino == sNamed.st_ino ) ? "itself" : "another" );
	printf( ", a part of its name: %s\n", ( stat( "/dev/pty/slv/pty_tes", &sNamed ) < 0 ) ? strerror( errno ) : "found" );
	close( nOther );
}

#define MODE_ROUNDS	4000

/* A character that comes while the reader turns line editing off, as a shell
 * does before its prompt: the reader must get it, whether the terminal took it
 * before or after that. One that nobody is woken for is pushed by another. */
static void test_modes( void )
{
	struct termios sLine, sRaw;
	int anGo[2], anDone[2];
	int nPushed = 0;
	int i;
	char c = 0;

	tcgetattr( g_nSlave, &sLine );
	sRaw = sLine;
	sRaw.c_lflag &= ~( ICANON | ECHO | ISIG );
	pipe( anGo );
	pipe( anDone );
	fcntl( g_nSlave, F_SETFL, 0 );	/* the reader waits here */
	if ( fork() == 0 )
	{
		for ( i = 0; i < MODE_ROUNDS; ++i )
		{
			struct pollfd sDone = { anDone[0], POLLIN, 0 };
			volatile int nWait;

			read( anGo[0], &c, 1 );
			for ( nWait = ( i % 200 ) * 20; nWait > 0; --nWait )
			{
			}
			write( g_nMaster, "x", 1 );
			if ( poll( &sDone, 1, 2000 ) == 0 )
			{
				nPushed++;
				write( g_nMaster, "y", 1 );
			}
			read( anDone[0], &c, 1 );
		}
		_exit( nPushed > 100 ? 100 : nPushed );
	}
	for ( i = 0; i < MODE_ROUNDS; ++i )
	{
		struct pollfd sSlave = { g_nSlave, POLLIN, 0 };
		char anText[4];

		tcsetattr( g_nSlave, TCSANOW, &sLine );
		write( anGo[1], &c, 1 );
		tcsetattr( g_nSlave, TCSANOW, &sRaw );
		if ( i % 2 )
		{
			poll( &sSlave, 1, -1 );
		}
		read( g_nSlave, anText, sizeof( anText ) );
		write( anDone[1], &c, 1 );
	}
	wait( &nPushed );
	printf( "typed while the modes change\n  lost: %d\n", WEXITSTATUS( nPushed ) );
	tcsetattr( g_nSlave, TCSAFLUSH, &sLine );
	fcntl( g_nSlave, F_SETFL, O_NONBLOCK );
}

static int test( void )
{
	struct termios sTermios;
	struct winsize sSize;
	int nCount = -1;

	if ( setsid() < 0 )
	{
		printf( "setsid failed: %s\n", strerror( errno ) );
		return 1;
	}
	g_nMaster = open( "/dev/pty/mst/pty_test", O_RDWR | O_CREAT | O_NONBLOCK, 0600 );
	g_nSlave = open( "/dev/pty/slv/pty_test", O_RDWR | O_NONBLOCK );
	if ( g_nMaster < 0 || g_nSlave < 0 )
	{
		printf( "open failed: %d %d %s\n", g_nMaster, g_nSlave, strerror( errno ) );
		return 1;
	}
	test_names();
	signal( SIGINT, handler );
	signal( SIGQUIT, handler );
	signal( SIGWINCH, handler );
	signal( SIGTSTP, handler );

	printf( "terminal: %d %d, foreground group ours: %d\n", isatty( g_nSlave ), isatty( g_nMaster ), tcgetpgrp( g_nSlave ) == getpgrp() );
	if ( ioctl( g_nSlave, TIOCGWINSZ, &sSize ) == 0 )
	{
		printf( "size: %d rows, %d columns\n", sSize.ws_row, sSize.ws_col );
	}

	printf( "output\n" );
	write( g_nSlave, "hello\n", 6 );
	show( "terminal", g_nMaster );
	write( g_nSlave, "a\tb\rc\n", 6 );
	show( "terminal", g_nMaster );

	type( "a line in two parts", "abc" );
	type( "erase", "\x08" "d\n" );
	type( "kill line", "one two\x15" "x\n" );
	type( "erase word", "one two  \x17\n" );
	type( "erase a tab", "a\tb\x08\x08\x08\n" );
	type( "control character", "\x01\n" );
	type( "erase a control character", "\x01\x08\n" );
	type( "literal next", "\x16\x03\n" );
	show_signal();
	type( "carriage return", "line\r" );
	type( "reprint", "abc\x12" );
	type( "end of the reprinted line", "\n" );
	type( "end of file after text", "partial\x04" );
	type( "end of file alone", "\x04" );

	type( "two lines", "one\ntwo\n" );
	show( "read", g_nSlave );

	type( "interrupt", "\x03" );
	show_signal();
	type( "quit", "\x1c" );
	show_signal();
	type( "suspend", "\x1a" );
	show_signal();
	type( "interrupt after a line and a half", "one\ntwo\x03" );
	show_signal();
	type( "the next line", "x\n" );

	printf( "bytes waiting\n" );
	write( g_nMaster, "ab", 2 );
	ioctl( g_nSlave, FIONREAD, &nCount );
	printf( "  before the end of the line: %d\n", nCount );
	write( g_nMaster, "\n", 1 );
	ioctl( g_nSlave, FIONREAD, &nCount );
	printf( "  after: %d\n", nCount );
	show( "echo", g_nMaster );
	show( "read", g_nSlave );

	printf( "stop and start\n" );
	write( g_nMaster, "\x13", 1 );
	write( g_nSlave, "out", 3 );
	show( "stopped", g_nMaster );
	write( g_nMaster, "\x11", 1 );
	show( "started", g_nMaster );
	show( "read", g_nSlave );

	if ( tcgetattr( g_nSlave, &sTermios ) != 0 )
	{
		printf( "tcgetattr failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "modes: canonical %d, echo %d, signals %d, interrupt key %d\n", ( sTermios.c_lflag & ICANON ) != 0, ( sTermios.c_lflag & ECHO ) != 0, ( sTermios.c_lflag & ISIG ) != 0, sTermios.c_cc[VINTR] );
	sTermios.c_lflag &= ~( ICANON | ECHO | ISIG );
	if ( tcsetattr( g_nSlave, TCSANOW, &sTermios ) != 0 )
	{
		printf( "tcsetattr failed: %s\n", strerror( errno ) );
		return 1;
	}
	type( "raw", "x\x03y" );
	show_signal();
	sTermios.c_lflag |= ICANON | ECHO | ISIG;
	printf( "set after output: %d, set and flush: %d\n", tcsetattr( g_nSlave, TCSADRAIN, &sTermios ), tcsetattr( g_nSlave, TCSAFLUSH, &sTermios ) );

	printf( "window size\n" );
	sSize.ws_row = 24;
	sSize.ws_col = 132;
	printf( "  set: %d\n", ioctl( g_nMaster, TIOCSWINSZ, &sSize ) );
	show_signal();
	memset( &sSize, 0, sizeof( sSize ) );
	ioctl( g_nSlave, TIOCGWINSZ, &sSize );
	printf( "  size: %d rows, %d columns\n", sSize.ws_row, sSize.ws_col );

	printf( "foreground group: set %d\n", tcsetpgrp( g_nSlave, getpgrp() ) );

	test_full();
	test_modes();

	printf( "master closed\n" );
	signal( SIGHUP, handler );
	close( g_nMaster );
	show_signal();
	show( "read", g_nSlave );
	return 0;
}

int main( void )
{
	int nStatus = -1;
	pid_t hChild;

	/* setsid() is not for the leader of a process group, which we may be */
	fflush( stdout );
	hChild = fork();
	if ( hChild == 0 )
	{
		int nResult = test();

		fflush( stdout );
		_exit( nResult );
	}
	waitpid( hChild, &nStatus, 0 );
	printf( "status %d\n", WEXITSTATUS( nStatus ) );
	return 0;
}
