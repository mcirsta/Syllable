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
 * for.
 *
 * Then these are kept running, each started again when it ends: a shell on
 * the first serial port, and on the screen the desktop, which is the
 * application server, the registrar and the dock. They wait for each other
 * where they need to, so all start at once. The dock ends when the user
 * logs out; until there is a login, that starts the next session. What the
 * desktop's programs write goes to /var/log/desktop.
 *
 * The screen has a shell instead of the desktop with the kernel's argument
 * bootmode=text, without a frame buffer, and when the desktop fails
 * MAX_FAILURES times in a row; the desktop is tried again when that shell
 * ends.
 *
 * Children that lose their parent go to the kernel's own first process;
 * this program has only its own to wait for.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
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
#define HOME	"/root"
/* The screen that the boot loader left in a graphics mode, for one program */
#define FRAMEBUFFER	"/dev/graphics/framebuffer"

/* A program that fails sooner, in seconds, could not run */
#define RUN_TIME	10
#define MAX_FAILURES	3

/* The programs that are kept running: shells, with their terminal and its
 * type, and those of the desktop, which have no type.
 */
enum
{
	SERIAL_SHELL,
	SCREEN_SHELL,
	SERVER,
	REGISTRAR,
	DOCK,
	NUM_PROGRAMS
};

static struct
{
	const char *pzPath;
	const char *pzTerm;
	pid_t hProcess;		/* -1 when it does not run */
	time_t nStarted;
} g_asPrograms[NUM_PROGRAMS] =
{
	{ "/dev/misc/com/1", "vt100", -1, 0 },
	{ "/dev/tty1", "xterm", -1, 0 },
	{ "/usr/bin/appserver", NULL, -1, 0 },
	{ "/usr/bin/registrar", NULL, -1, 0 },
	{ "/usr/bin/Dock", NULL, -1, 0 }
};

static int g_bTextMode;		/* no desktop is wanted */
static int g_bDesktop;		/* the screen has the desktop, not a shell */
static int g_nFailures;		/* of the desktop's programs, in a row */
static int g_nDesktopLog = -1;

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

/* Where the logs are: /var/log, or /run/log where that cannot be written, as
 * on the CD.
 */
static const char *log_directory( void )
{
	return( access( "/var/log", W_OK ) < 0 ? "/run/log" : "/var/log" );
}

/* Starts the system log, with no timer (-m 0): it sleeps until a message
 * comes. It writes the file messages in log_directory(), and starts it anew
 * past a size.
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

/* Opens the file that the programs of the desktop write their messages to,
 * anew for each start of the system. The one of the last start is kept.
 */
static void open_desktop_log( void )
{
	const char *pzDir = log_directory();
	char zPath[64];
	char zOld[64];

	snprintf( zPath, sizeof( zPath ), "%s/desktop", pzDir );
	snprintf( zOld, sizeof( zOld ), "%s/desktop.old", pzDir );
	rename( zPath, zOld );
	g_nDesktopLog = open( zPath, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644 );
	if ( g_nDesktopLog < 0 )
	{
		printf( "init: %s: %s\n", zPath, strerror( errno ) );
	}
}

/* Runs the program pzPath of the desktop in the calling process. It is the
 * first one of its process group, which what it starts belongs to as well.
 * Returns only when that fails.
 */
static int run_desktop_program( const char *pzPath )
{
	int nNull = open( "/dev/null", O_RDWR | O_CLOEXEC );

	setsid();
	if ( chdir( HOME ) < 0 )
	{
		printf( "init: %s: %s\n", HOME, strerror( errno ) );
	}
	dup2( nNull, 0 );
	dup2( g_nDesktopLog >= 0 ? g_nDesktopLog : nNull, 1 );
	dup2( 1, 2 );
	execl( pzPath, pzPath, NULL );
	fprintf( stderr, "init: %s: %s\n", pzPath, strerror( errno ) );
	return( 1 );
}

static time_t get_seconds( void )
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return( sTime.tv_sec );
}

/* Whether there is a screen for the desktop and the programs for it, and it
 * is wanted.
 */
static int can_have_desktop( void )
{
	return( !g_bTextMode && access( FRAMEBUFFER, F_OK ) == 0 &&
		access( g_asPrograms[SERVER].pzPath, X_OK ) == 0 &&
		access( g_asPrograms[DOCK].pzPath, X_OK ) == 0 );
}

static int is_wanted( int nProgram )
{
	switch ( nProgram )
	{
	case SERIAL_SHELL:
		return( access( g_asPrograms[nProgram].pzPath, F_OK ) == 0 );
	case SCREEN_SHELL:
		return( !g_bDesktop && access( g_asPrograms[nProgram].pzPath, F_OK ) == 0 );
	default:
		return( g_bDesktop );
	}
}

static void start_program( int nProgram )
{
	const char *pzPath = g_asPrograms[nProgram].pzPath;
	const char *pzTerm = g_asPrograms[nProgram].pzTerm;
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		if ( pzTerm == NULL )
		{
			_exit( run_desktop_program( pzPath ) );
		}
		setenv( "TERM", pzTerm, 1 );
		_exit( run_shell( pzPath ) );
	}
	if ( hChild < 0 )
	{
		printf( "init: fork: %s\n", strerror( errno ) );
	}
	g_asPrograms[nProgram].hProcess = hChild;
	g_asPrograms[nProgram].nStarted = get_seconds();
}

/* Ends a program of the desktop with all that it started. They have nothing
 * to save: the server, and their windows with it, is gone.
 */
static void stop_program( int nProgram )
{
	pid_t hProcess = g_asPrograms[nProgram].hProcess;

	if ( hProcess < 0 )
	{
		return;
	}
	kill( -hProcess, SIGKILL );
	while ( waitpid( hProcess, NULL, 0 ) < 0 && errno == EINTR )
	{
	}
	g_asPrograms[nProgram].hProcess = -1;
}

/* A program has ended. Returns whether it looks as if it cannot run, so that
 * it is not started again at once.
 */
static int program_ended( int nProgram, int nStatus )
{
	int bFailed = nStatus != 0 && get_seconds() - g_asPrograms[nProgram].nStarted < RUN_TIME;

	printf( "init: %s ended, status %d\n", g_asPrograms[nProgram].pzPath,
		WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : 128 + WTERMSIG( nStatus ) );
	g_asPrograms[nProgram].hProcess = -1;

	if ( nProgram == SERIAL_SHELL )
	{
		return( bFailed );
	}
	if ( nProgram == SCREEN_SHELL )
	{
		g_bDesktop = can_have_desktop();
		g_nFailures = 0;
		return( bFailed );
	}
	/* without the server all windows are gone, and the dock does not find
	 * a registrar that started after it knew another one */
	if ( nProgram == SERVER )
	{
		stop_program( REGISTRAR );
		stop_program( DOCK );
	}
	if ( nProgram == REGISTRAR )
	{
		stop_program( DOCK );
	}
	g_nFailures = bFailed ? g_nFailures + 1 : 0;
	if ( g_nFailures == MAX_FAILURES )
	{
		printf( "init: the desktop cannot run, see %s/desktop\n", log_directory() );
		g_bDesktop = 0;
		stop_program( SERVER );
		stop_program( REGISTRAR );
		stop_program( DOCK );
	}
	return( bFailed );
}

int main( int argc, char **argv )
{
	int i;

	setvbuf( stdout, NULL, _IOLBF, 0 );
	printf( "init: starting\n" );
	/* the kernel's argument bootmode=, or "normal" */
	g_bTextMode = argc > 1 && strcmp( argv[argc - 1], "text" ) == 0;
	make_places();
	clearenv();
	setenv( "PATH", "/sbin:/bin:/usr/bin", 1 );
	setenv( "HOME", HOME, 1 );
	setenv( "USER", "root", 1 );
	chdir( "/" );
	start_log();
	start_kernel_log();
	run_script();
	start_network();
	g_bDesktop = can_have_desktop();
	if ( g_bDesktop )
	{
		open_desktop_log();
	}

	for ( ;; )
	{
		int bFailed = 0;
		int nStatus = 0;
		pid_t hChild;

		for ( i = 0; i < NUM_PROGRAMS; ++i )
		{
			if ( g_asPrograms[i].hProcess < 0 && is_wanted( i ) )
			{
				start_program( i );
			}
		}
		hChild = waitpid( -1, &nStatus, 0 );
		if ( hChild < 0 && errno != EINTR )
		{
			bFailed = 1;
		}
		while ( hChild > 0 )
		{
			for ( i = 0; i < NUM_PROGRAMS; ++i )
			{
				if ( g_asPrograms[i].hProcess == hChild )
				{
					bFailed |= program_ended( i, nStatus );
				}
			}
			hChild = waitpid( -1, &nStatus, WNOHANG );
		}
		/* When the system is turned off, its programs end first and this
		 * one moments later: nothing is started again in between. And a
		 * program that cannot run is not tried in a tight loop.
		 */
		usleep( bFailed ? 1000000 : 100000 );
	}
}
