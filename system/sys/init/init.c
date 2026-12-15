/*
 * init: the first program of the system, /sbin/init.
 *
 * The kernel mounts the boot file system on /boot and starts
 * /boot/sbin/init with its output going to the kernel log. The root
 * directory is kept by the kernel and holds only directories and links, so
 * the usual places, named as on Linux, are made links into the boot file
 * system: one for each directory it has. /tmp and /run are in memory;
 * /run holds what the running system writes for others to read, such as
 * /run/resolv.conf, the name servers, which /etc/resolv.conf is a link to.
 * /proc is the kernel's proc file system.
 * The system log, toybox's syslogd, is started first
 * and waited for until programs can log; see start_log(). The start-up
 * script /etc/rc is run if there is one. When there is a network card, the DHCP client is
 * started on the first, eth0, as Syllable's own start did, and not waited
 * for. A shell is then kept running on the console, which
 * is the first serial port: there is no other terminal before the display
 * server runs.
 *
 * Children that lose their parent go to the kernel's own first process;
 * this program has only its shells to wait for.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define SHELL	"/bin/bash"
#define SCRIPT	"/etc/rc"
#define DHCPC	"/sbin/dhcpc"
#define SYSLOGD	"/bin/syslogd"
#define KLOGD	"/bin/klogd"
/* The socket of the system log. syslog() sends to /dev/log, which is made
 * a link to it: the device file system holds links but no sockets. */
#define LOG_SOCKET	"/run/syslog"
#define NETWORK_CARD	"eth0"

/* The terminals that get a shell: the first serial port, and the screen
 * when the console driver found one it can use. */
static const struct
{
	const char *pzPath;
	const char *pzTerm;
} g_asConsoles[] =
{
	{ "/dev/misc/com/1", "vt100" },
	{ "/dev/tty1", "xterm" }
};

#define NUM_CONSOLES	( sizeof( g_asConsoles ) / sizeof( g_asConsoles[0] ) )

static void make_places( void )
{
	static const char *const apzMemory[] = { "/tmp", "/run" };
	char zTarget[NAME_MAX + 8];
	char zLink[NAME_MAX + 8];
	struct dirent *psEntry;
	struct stat sStat;
	DIR *pDir = opendir( "/boot" );
	size_t i;

	if ( pDir == NULL )
	{
		printf( "init: /boot: %s\n", strerror( errno ) );
	}
	while ( pDir != NULL && ( psEntry = readdir( pDir ) ) != NULL )
	{
		if ( psEntry->d_name[0] == '.' )
		{
			continue;
		}
		snprintf( zTarget, sizeof( zTarget ), "/boot/%s", psEntry->d_name );
		snprintf( zLink, sizeof( zLink ), "/%s", psEntry->d_name );
		if ( stat( zTarget, &sStat ) == 0 && S_ISDIR( sStat.st_mode ) && symlink( zTarget, zLink ) < 0 )
		{
			printf( "init: %s: %s\n", zLink, strerror( errno ) );
		}
	}
	if ( pDir != NULL )
	{
		closedir( pDir );
	}
	/* files that do not outlive the session, in memory */
	for ( i = 0; i < sizeof( apzMemory ) / sizeof( apzMemory[0] ); ++i )
	{
		if ( mkdir( apzMemory[i], 0777 ) < 0 || mount( "", apzMemory[i], "tmpfs", 0, NULL ) < 0 )
		{
			printf( "init: %s: %s\n", apzMemory[i], strerror( errno ) );
		}
	}
	/* the kernel's view of the processes, as on Linux */
	if ( mkdir( "/proc", 0555 ) < 0 || mount( "proc", "/proc", "proc", 0, NULL ) < 0 )
	{
		printf( "init: /proc: %s\n", strerror( errno ) );
	}
}

/* Runs the start-up script, if there is one, and waits for it. What it
 * writes goes where the messages of init go.
 */
static void run_script( void )
{
	int nStatus;
	pid_t hChild;

	if ( access( SCRIPT, R_OK ) < 0 )
	{
		return;
	}
	hChild = fork();
	if ( hChild == 0 )
	{
		execl( SHELL, SHELL, SCRIPT, NULL );
		printf( "init: %s: %s\n", SHELL, strerror( errno ) );
		_exit( 1 );
	}
	if ( hChild < 0 )
	{
		printf( "init: fork: %s\n", strerror( errno ) );
		return;
	}
	while ( waitpid( hChild, &nStatus, 0 ) < 0 && errno == EINTR )
	{
	}
}

/* Runs the program apzArgs[0] and waits for it. The programs started so
 * go on by themselves in a child of their own and return when they are
 * ready.
 */
static void start_service( char *const *apzArgs )
{
	int nStatus;
	pid_t hChild;

	if ( access( apzArgs[0], X_OK ) < 0 )
	{
		return;
	}
	hChild = fork();
	if ( hChild == 0 )
	{
		execv( apzArgs[0], apzArgs );
		printf( "init: %s: %s\n", apzArgs[0], strerror( errno ) );
		_exit( 1 );
	}
	if ( hChild < 0 )
	{
		printf( "init: fork: %s\n", strerror( errno ) );
		return;
	}
	while ( waitpid( hChild, &nStatus, 0 ) < 0 && errno == EINTR )
	{
	}
}

/* Starts the system log, with no timer (-m 0): it sleeps until a message
 * comes. It writes /var/log/messages, and starts it anew past a size; where
 * /var/log cannot be written, as on the CD, /run/log/messages.
 */
static void start_log( void )
{
	char *apzArgs[] = { SYSLOGD, "-p", LOG_SOCKET, "-m", "0", NULL, NULL, NULL };

	if ( access( "/var/log", W_OK ) < 0 )
	{
		mkdir( "/run/log", 0755 );
		apzArgs[5] = "-O";
		apzArgs[6] = "/run/log/messages";
	}
	if ( symlink( LOG_SOCKET, "/dev/log" ) < 0 )
	{
		printf( "init: /dev/log: %s\n", strerror( errno ) );
	}
	start_service( apzArgs );
}

/* Starts klogd, which passes the kernel's log to the system log, from the
 * start of the boot on: it reads it with the syslog() call (-s), as there
 * is no /proc/kmsg.
 */
static void start_kernel_log( void )
{
	char *apzArgs[] = { KLOGD, "-s", NULL };

	start_service( apzArgs );
}

/* Starts the DHCP client on the first network card, if there is one. It
 * keeps the address, and logs to the system log.
 */
static void start_network( void )
{
	char *apzArgs[] = { DHCPC, "-d", NETWORK_CARD, NULL };

	if ( if_nametoindex( NETWORK_CARD ) != 0 )
	{
		start_service( apzArgs );
	}
}

/* Makes pzConsole the terminal of the calling process, with the modes
 * set for a person typing, and runs the shell on it. Returns only when
 * that fails.
 */
static int run_shell( const char *pzConsole )
{
	char *apzArgs[] = { "-bash", NULL };
	struct termios sTermios;
	int nFile;

	if ( setsid() < 0 )
	{
		printf( "init: setsid: %s\n", strerror( errno ) );
		return( 1 );
	}
	nFile = open( pzConsole, O_RDWR | O_NOCTTY );
	if ( nFile < 0 || ioctl( nFile, TIOCSCTTY, 0 ) < 0 || tcgetattr( nFile, &sTermios ) < 0 )
	{
		printf( "init: %s: %s\n", pzConsole, strerror( errno ) );
		return( 1 );
	}
	sTermios.c_iflag = ICRNL | IXON;
	sTermios.c_oflag = OPOST | ONLCR;
	sTermios.c_cflag = B115200 | CS8 | CREAD | CLOCAL;
	sTermios.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHOCTL | ECHOKE | IEXTEN;
	sTermios.c_cc[VERASE] = 0x7f;
	if ( tcsetattr( nFile, TCSANOW, &sTermios ) < 0 )
	{
		printf( "init: %s: cannot set the modes: %s\n", pzConsole, strerror( errno ) );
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
	pid_t ahShell[NUM_CONSOLES];
	int i;

	setvbuf( stdout, NULL, _IOLBF, 0 );
	printf( "init: starting\n" );
	make_places();
	clearenv();
	setenv( "PATH", "/sbin:/bin:/usr/bin", 1 );
	setenv( "HOME", "/root", 1 );
	setenv( "USER", "root", 1 );
	chdir( "/" );
	start_log();
	start_kernel_log();
	run_script();
	start_network();

	for ( i = 0; i < NUM_CONSOLES; ++i )
	{
		ahShell[i] = -1;
	}
	for ( ;; )
	{
		int nStatus = 0;
		pid_t hChild;

		for ( i = 0; i < NUM_CONSOLES; ++i )
		{
			if ( ahShell[i] >= 0 || access( g_asConsoles[i].pzPath, F_OK ) < 0 )
			{
				continue;
			}
			ahShell[i] = fork();
			if ( ahShell[i] == 0 )
			{
				setenv( "TERM", g_asConsoles[i].pzTerm, 1 );
				_exit( run_shell( g_asConsoles[i].pzPath ) );
			}
			if ( ahShell[i] < 0 )
			{
				printf( "init: fork: %s\n", strerror( errno ) );
			}
		}
		hChild = waitpid( -1, &nStatus, 0 );
		if ( hChild < 0 && errno == EINTR )
		{
			continue;
		}
		for ( i = 0; i < NUM_CONSOLES; ++i )
		{
			if ( hChild >= 0 && ahShell[i] == hChild )
			{
				ahShell[i] = -1;
				printf( "init: the shell on %s ended, status %d\n", g_asConsoles[i].pzPath, WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : 128 + WTERMSIG( nStatus ) );
			}
		}
		/* not in a tight loop when a shell cannot run */
		sleep( 1 );
	}
}
