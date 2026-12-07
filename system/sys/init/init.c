/*
 * init: the first program of the system, /sbin/init.
 *
 * The kernel mounts the boot file system on /boot and starts
 * /boot/sbin/init with its output going to the kernel log. The root
 * directory is kept by the kernel and holds only directories and links, so
 * the usual places, named as on Linux, are made links into the boot file
 * system. A shell is then kept running on
 * the console, which is the first serial port: there is no other terminal
 * before the display server runs.
 *
 * Children that lose their parent go to the kernel's own first process;
 * this program has only its shells to wait for.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define CONSOLE	"/dev/misc/com/1"
#define SHELL	"/bin/bash"

static const char *const g_apzLinks[] = { "bin", "sbin", "lib", "etc", NULL };

static void make_places( void )
{
	char zTarget[64];
	char zLink[64];
	int i;

	for ( i = 0; g_apzLinks[i] != NULL; ++i )
	{
		snprintf( zTarget, sizeof( zTarget ), "/boot/%s", g_apzLinks[i] );
		snprintf( zLink, sizeof( zLink ), "/%s", g_apzLinks[i] );
		if ( symlink( zTarget, zLink ) < 0 )
		{
			printf( "init: %s: %s\n", zLink, strerror( errno ) );
		}
	}
	/* files that do not outlive the session, in memory */
	if ( mkdir( "/tmp", 0777 ) < 0 || mount( "", "/tmp", "tmpfs", 0, NULL ) < 0 )
	{
		printf( "init: /tmp: %s\n", strerror( errno ) );
	}
}

/* Makes the console the terminal of the calling process, with the modes
 * set for a person typing, and runs the shell on it. Returns only when
 * that fails.
 */
static int run_shell( void )
{
	char *apzArgs[] = { "-bash", NULL };
	struct termios sTermios;
	int nFile;

	if ( setsid() < 0 )
	{
		printf( "init: setsid: %s\n", strerror( errno ) );
		return( 1 );
	}
	nFile = open( CONSOLE, O_RDWR | O_NOCTTY );
	if ( nFile < 0 || ioctl( nFile, TIOCSCTTY, 0 ) < 0 || tcgetattr( nFile, &sTermios ) < 0 )
	{
		printf( "init: %s: %s\n", CONSOLE, strerror( errno ) );
		return( 1 );
	}
	sTermios.c_iflag = ICRNL | IXON;
	sTermios.c_oflag = OPOST | ONLCR;
	sTermios.c_cflag = B115200 | CS8 | CREAD | CLOCAL;
	sTermios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
	sTermios.c_cc[VERASE] = 0x7f;
	if ( tcsetattr( nFile, TCSANOW, &sTermios ) < 0 )
	{
		printf( "init: %s: cannot set the modes: %s\n", CONSOLE, strerror( errno ) );
		return( 1 );
	}
	dup2( nFile, 0 );
	dup2( nFile, 1 );
	dup2( nFile, 2 );
	if ( nFile > 2 )
	{
		close( nFile );
	}
	execv( SHELL, apzArgs );
	printf( "init: %s: %s\n", SHELL, strerror( errno ) );
	return( 1 );
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	printf( "init: starting\n" );
	make_places();
	clearenv();
	setenv( "PATH", "/sbin:/bin", 1 );
	setenv( "HOME", "/", 1 );
	setenv( "TERM", "vt100", 1 );
	chdir( "/" );

	for ( ;; )
	{
		int nStatus = 0;
		pid_t hChild = fork();

		if ( hChild == 0 )
		{
			_exit( run_shell() );
		}
		if ( hChild < 0 )
		{
			printf( "init: fork: %s\n", strerror( errno ) );
		}
		else
		{
			while ( waitpid( hChild, &nStatus, 0 ) < 0 && errno == EINTR )
			{
			}
			printf( "init: the shell ended, status %d\n", WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : 128 + WTERMSIG( nStatus ) );
		}
		/* not in a tight loop when the shell cannot run */
		sleep( 1 );
	}
}
