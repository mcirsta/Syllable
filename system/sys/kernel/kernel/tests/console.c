/*
 * console TERMINAL PROGRAM [ARGUMENT...]
 *
 * Runs PROGRAM on a terminal device, as a login does: in a session of its
 * own, with the device as its controlling terminal and as its standard
 * input, output and error, and with the modes set for a person typing.
 * Returns when the program ends, with its exit status.
 *
 * serial_test uses it to put bash on the first serial port.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int run( char **argv )
{
	struct termios sTermios;
	int nFile;

	if ( setsid() < 0 )
	{
		fprintf( stderr, "console: setsid: %s\n", strerror( errno ) );
		return 1;
	}
	nFile = open( argv[1], O_RDWR | O_NOCTTY );
	if ( nFile < 0 )
	{
		fprintf( stderr, "console: %s: %s\n", argv[1], strerror( errno ) );
		return 1;
	}
	if ( ioctl( nFile, TIOCSCTTY, 0 ) < 0 || tcgetattr( nFile, &sTermios ) < 0 )
	{
		fprintf( stderr, "console: %s is not a terminal we can have: %s\n", argv[1], strerror( errno ) );
		return 1;
	}
	sTermios.c_iflag = ICRNL | IXON;
	sTermios.c_oflag = OPOST | ONLCR;
	sTermios.c_cflag = B115200 | CS8 | CREAD | CLOCAL;
	sTermios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
	sTermios.c_cc[VERASE] = 0x7f;
	if ( tcsetattr( nFile, TCSANOW, &sTermios ) < 0 )
	{
		fprintf( stderr, "console: %s: cannot set the modes: %s\n", argv[1], strerror( errno ) );
		return 1;
	}
	dup2( nFile, 0 );
	dup2( nFile, 1 );
	dup2( nFile, 2 );
	if ( nFile > 2 )
	{
		close( nFile );
	}
	execv( argv[2], &argv[2] );
	fprintf( stderr, "console: %s: %s\n", argv[2], strerror( errno ) );
	return 1;
}

int main( int argc, char **argv )
{
	int nStatus = 1;
	pid_t hChild;

	if ( argc < 3 )
	{
		fprintf( stderr, "usage: console TERMINAL PROGRAM [ARGUMENT...]\n" );
		return 2;
	}
	/* a child, because setsid() is not for the leader of a process group */
	hChild = fork();
	if ( hChild < 0 )
	{
		fprintf( stderr, "console: fork: %s\n", strerror( errno ) );
		return 1;
	}
	if ( hChild == 0 )
	{
		_exit( run( argv ) );
	}
	while ( waitpid( hChild, &nStatus, 0 ) < 0 && errno == EINTR )
	{
	}
	return ( WIFEXITED( nStatus ) ) ? WEXITSTATUS( nStatus ) : 128 + WTERMSIG( nStatus );
}
