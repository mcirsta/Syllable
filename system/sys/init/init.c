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
 * script /etc/rc is run if there is one. The system has its name from
 * /etc/hostname. The network cards that /etc/network/interfaces says are
 * used get their addresses (ifup.c); one that comes from the network is not
 * waited for.
 *
 * The socket of the admin service, /run/admin, is listened on: when a
 * program connects to it, the service, /usr/libexec/admind, is started as
 * root with the socket, and it ends by itself when it has not been used for
 * a minute (docs/admin-service.md). The same activation mechanism starts
 * audiod without privileges for /run/audio.
 *
 * Then these are kept running, each started again when it ends: a shell on
 * the first serial port, and on the screen the desktop, which is the
 * application server with the login window or with a session. The login
 * window, /usr/bin/dlogin, ends when somebody has logged in and gives their
 * name to this program, which starts the session as that user: the registrar
 * and the dock. They wait for each other where they need to, so they start at
 * once. The dock ends when the user logs out, which brings the login window
 * back. What the desktop's programs write goes to /var/log/desktop.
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
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <poll.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "admin.h"

#define SHELL	"/bin/bash"
#define SCRIPT	"/etc/rc"
#define IFUP	"/sbin/ifup"
#define HOST_NAME	"/etc/hostname"
#define SYSLOGD	"/bin/syslogd"
#define KLOGD	"/bin/klogd"
/* The socket of the system log. syslog() sends to /dev/log, which is made
 * a link to it: the device file system holds links but no sockets. */
#define LOG_SOCKET	"/run/syslog"
#define HOME	"/root"
/* The screen that the boot loader left in a graphics mode, for one program */
#define FRAMEBUFFER	"/dev/graphics/framebuffer"

/* A program that fails sooner, in seconds, could not run */
#define RUN_TIME	10
#define MAX_FAILURES	3

/* The file that the login window writes the user's name to */
#define SESSION_FILE	3
/* Activated services inherit their listener here. */
#define SERVICE_FILE	3

/* The programs that are kept running: shells, with their terminal and its
 * type, and those of the desktop, which have no type.
 */
enum
{
	SERIAL_SHELL,
	SCREEN_SHELL,
	SERVER,
	LOGIN,
	REGISTRAR,
	DESKTOP,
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
	{ "/usr/bin/dlogin", NULL, -1, 0 },
	{ "/usr/bin/registrar", NULL, -1, 0 },
	{ "/usr/bin/desktop", NULL, -1, 0 },
	{ "/usr/bin/Dock", NULL, -1, 0 }
};

static int g_bTextMode;		/* no desktop is wanted */
static int g_bDesktop;		/* the screen has the desktop, not a shell */
static int g_bStartup;		/* the desktop program opens the user's startup files */
static int g_nFailures;		/* of the desktop's programs, in a row */
static int g_nDesktopLog = -1;
static char g_zUser[LOGIN_NAME_MAX];	/* whose session it is, "" without one */
static int g_nLoginPipe = -1;	/* what the login window writes is read here */
typedef struct
{
	const char *path, *program;
	int socket;
	pid_t pid;
	time_t started;
	int failures;
} Service;

enum { ADMIN, AUDIO, NUM_SERVICES };
static Service services[NUM_SERVICES] = {
	[ADMIN] = { ADMIN_SOCKET, "/usr/libexec/admind", -1, -1 },
	[AUDIO] = { "/run/audio", "/usr/libexec/audiod", -1, -1 }
};

static sigset_t g_sSignals;	/* those that the children start with */

static void make_places( void )
{
	static const struct
	{
		const char *pzPath;
		mode_t nMode;
	} asMemory[] = { { "/tmp", 01777 }, { "/run", 0755 }, { "/home", 0755 } };
	int nMemory = 3;
	char zTarget[NAME_MAX + 8];
	char zLink[NAME_MAX + 8];
	struct dirent *psEntry;
	struct stat sStat;
	DIR *pDir = opendir( "/boot" );
	int i;

	if ( pDir == NULL )
	{
		printf( "init: /boot: %s\n", strerror( errno ) );
	}
	/* the homes are in memory too where the disk cannot be written, as on
	 * the CD */
	if ( access( "/boot/home", W_OK ) == 0 )
	{
		nMemory = 2;
	}
	while ( pDir != NULL && ( psEntry = readdir( pDir ) ) != NULL )
	{
		if ( psEntry->d_name[0] == '.' || ( nMemory == 3 && strcmp( psEntry->d_name, "home" ) == 0 ) )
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
	for ( i = 0; i < nMemory; ++i )
	{
		if ( mkdir( asMemory[i].pzPath, 0755 ) < 0 || mount( "", asMemory[i].pzPath, "tmpfs", 0, NULL ) < 0 ||
		     chmod( asMemory[i].pzPath, asMemory[i].nMode ) < 0 )
		{
			printf( "init: %s: %s\n", asMemory[i].pzPath, strerror( errno ) );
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
	/* for the messages of every user's programs */
	chmod( LOG_SOCKET, 0666 );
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

/* Gives the system the name in /etc/hostname, or leaves it "localhost".
 */
static void set_name( void )
{
	char zName[HOST_NAME_MAX + 2];
	FILE *psFile = fopen( HOST_NAME, "re" );

	if ( psFile == NULL )
	{
		return;
	}
	if ( fgets( zName, sizeof( zName ), psFile ) != NULL )
	{
		zName[strcspn( zName, " \t\r\n" )] = '\0';
		if ( zName[0] != '\0' && sethostname( zName, strlen( zName ) ) < 0 )
		{
			printf( "init: the name %s: %s\n", zName, strerror( errno ) );
		}
	}
	fclose( psFile );
}

/* Puts the network cards in use. The program does not wait for an address
 * that comes from the network.
 */
static void start_network( void )
{
	char *apzArgs[] = { IFUP, "-a", NULL };

	start_service( apzArgs );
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

/* Makes the calling process one of the user g_zUser. */
static int become_user( void )
{
	struct passwd *psUser = getpwnam( g_zUser );

	if ( psUser == NULL || initgroups( psUser->pw_name, psUser->pw_gid ) < 0 ||
	     setgid( psUser->pw_gid ) < 0 || setuid( psUser->pw_uid ) < 0 )
	{
		fprintf( stderr, "init: cannot become the user %s: %s\n", g_zUser, strerror( errno ) );
		return( -1 );
	}
	setenv( "HOME", psUser->pw_dir, 1 );
	setenv( "USER", psUser->pw_name, 1 );
	setenv( "LOGNAME", psUser->pw_name, 1 );
	setenv( "SHELL", psUser->pw_shell, 1 );
	return( 0 );
}

/* Runs a program of the desktop in the calling process. It is the first one
 * of its process group, which what it starts belongs to as well. Returns only
 * when that fails.
 */
static int run_desktop_program( int nProgram, int nLoginPipe )
{
	const char *pzPath = g_asPrograms[nProgram].pzPath;
	int nNull = open( "/dev/null", O_RDWR | O_CLOEXEC );

	setsid();
	dup2( nNull, 0 );
	dup2( g_nDesktopLog >= 0 ? g_nDesktopLog : nNull, 1 );
	dup2( 1, 2 );
	if ( nProgram == LOGIN )
	{
		/* dup2() of a file to itself would leave it to be closed */
		if ( nLoginPipe == SESSION_FILE )
		{
			fcntl( SESSION_FILE, F_SETFD, 0 );
		}
		else
		{
			dup2( nLoginPipe, SESSION_FILE );
		}
	}
	if ( nProgram >= REGISTRAR && become_user() < 0 )
	{
		return( 1 );
	}
	if ( chdir( getenv( "HOME" ) ) < 0 )
	{
		fprintf( stderr, "init: %s: %s\n", getenv( "HOME" ), strerror( errno ) );
	}
	execl( pzPath, pzPath, nProgram == DESKTOP && g_bStartup ? "-s" : NULL, NULL );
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
		access( g_asPrograms[LOGIN].pzPath, X_OK ) == 0 &&
		access( g_asPrograms[DESKTOP].pzPath, X_OK ) == 0 &&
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
	case LOGIN:
		return( g_bDesktop && g_zUser[0] == '\0' );
	case REGISTRAR:
	case DESKTOP:
	case DOCK:
		return( g_bDesktop && g_zUser[0] != '\0' );
	default:
		return( g_bDesktop );
	}
}

static void start_program( int nProgram )
{
	const char *pzPath = g_asPrograms[nProgram].pzPath;
	const char *pzTerm = g_asPrograms[nProgram].pzTerm;
	int anPipe[2] = { -1, -1 };
	pid_t hChild;

	if ( nProgram == LOGIN )
	{
		close( g_nLoginPipe );
		if ( pipe2( anPipe, O_CLOEXEC ) < 0 )
		{
			printf( "init: pipe: %s\n", strerror( errno ) );
		}
		g_nLoginPipe = anPipe[0];
	}
	hChild = fork();
	if ( hChild == 0 )
	{
		sigprocmask( SIG_SETMASK, &g_sSignals, NULL );
		if ( pzTerm == NULL )
		{
			_exit( run_desktop_program( nProgram, anPipe[1] ) );
		}
		setenv( "TERM", pzTerm, 1 );
		_exit( run_shell( pzPath ) );
	}
	if ( hChild < 0 )
	{
		printf( "init: fork: %s\n", strerror( errno ) );
	}
	close( anPipe[1] );
	if ( nProgram == DESKTOP )
	{
		g_bStartup = 0;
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

	if ( nProgram == DESKTOP )
	{
		g_bStartup = 1;	/* what it opened ends with it */
	}
	if ( hProcess < 0 )
	{
		return;
	}
	/* A process that has only just been started has no group yet. The first
	 * signal ends it before it gets one, the second all that it started.
	 */
	kill( hProcess, SIGKILL );
	kill( -hProcess, SIGKILL );
	while ( waitpid( hProcess, NULL, 0 ) < 0 && errno == EINTR )
	{
	}
	g_asPrograms[nProgram].hProcess = -1;
}

/* The login window has ended: starts the session of the user whose name it
 * wrote, if it did. Their home is made when it is not there yet. Returns
 * whether there is a session.
 */
static int start_session( void )
{
	ssize_t nSize = read( g_nLoginPipe, g_zUser, sizeof( g_zUser ) - 1 );
	struct passwd *psUser;

	g_zUser[nSize > 0 ? nSize : 0] = '\0';
	g_zUser[strcspn( g_zUser, "\n" )] = '\0';
	if ( g_zUser[0] == '\0' )
	{
		return( 0 );
	}
	psUser = getpwnam( g_zUser );
	if ( psUser == NULL )
	{
		printf( "init: there is no user %s\n", g_zUser );
		g_zUser[0] = '\0';
		return( 0 );
	}
	if ( mkdir( psUser->pw_dir, 0700 ) == 0 )
	{
		chown( psUser->pw_dir, psUser->pw_uid, psUser->pw_gid );
	}
	/* those of the last session, should they still be there */
	stop_program( REGISTRAR );
	stop_program( DESKTOP );
	printf( "init: %s has logged in\n", g_zUser );
	return( 1 );
}

static void open_service( Service *s )
{
	struct sockaddr_un sAddress = { .sun_family = AF_UNIX };
	strcpy( sAddress.sun_path, s->path );

	if ( access( s->program, X_OK ) < 0 )
	{
		return;
	}
	s->socket = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );
	if ( s->socket < 0 || bind( s->socket, ( struct sockaddr * )&sAddress, sizeof( sAddress ) ) < 0 ||
	     chmod( s->path, 0666 ) < 0 || listen( s->socket, 16 ) < 0 )
	{
		printf( "init: %s: %s\n", s->path, strerror( errno ) );
		close( s->socket );
		s->socket = -1;
	}
}

/* Counts the quick failures of each service in a row. After
 * MAX_FAILURES the socket is closed, so that programs are refused and do not
 * wait for it. Returns whether it failed.
 */
static int service_failed( Service *s, int bFailed )
{
	s->failures = bFailed ? s->failures + 1 : 0;
	if ( s->failures == MAX_FAILURES )
	{
		printf( "init: %s cannot run\n", s->program );
		close( s->socket );
		unlink( s->path );
		s->socket = -1;
	}
	return( bFailed );
}

static void activate_service( Service *s )
{
	s->started = get_seconds();
	s->pid = fork();
	if ( s->pid == 0 )
	{
		int nNull = open( "/dev/null", O_RDONLY | O_CLOEXEC );

		sigprocmask( SIG_SETMASK, &g_sSignals, NULL );
		setsid();
		if ( nNull < 0 || dup2( nNull, 0 ) < 0 )
		{
			close( 0 );
		}
		/* dup2() of a file to itself would leave it to be closed */
		if ( s->socket == SERVICE_FILE )
		{
			if ( fcntl( SERVICE_FILE, F_SETFD, 0 ) < 0 )
				_exit( 1 );
		}
		else
		{
			if ( dup2( s->socket, SERVICE_FILE ) < 0 )
				_exit( 1 );
		}
		if ( s == &services[AUDIO] )
		{
			/* Keep up with DMA even under video load. No account or
			 * supplementary groups are needed to open the PCM node. */
			setpriority( PRIO_PROCESS, 0, -10 );
			if ( setgroups( 0, NULL ) < 0 || setgid( 65534 ) < 0 || setuid( 65534 ) < 0 )
				_exit( 1 );
		}
		execl( s->program, s->program, NULL );
		printf( "init: %s: %s\n", s->program, strerror( errno ) );
		_exit( 1 );
	}
	/* as a quick failure of the service: the connection waits */
	if ( s->pid < 0 )
	{
		printf( "init: fork: %s\n", strerror( errno ) );
		service_failed( s, 1 );
		sleep( 1 );
	}
}

static int service_ended( Service *s, int nStatus )
{
	s->pid = -1;
	if ( nStatus != 0 )
	{
		printf( "init: %s ended, status %d\n", s->program,
			WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : 128 + WTERMSIG( nStatus ) );
	}
	return( service_failed( s, nStatus != 0 && get_seconds() - s->started < RUN_TIME ) );
}

/* SIGCHLD comes only while init waits, and ends the wait */
static void child_ended( int nSignal )
{
}

/* The dock has ended as it does when the user logs out */
static void end_session( void )
{
	printf( "init: %s has logged out\n", g_zUser );
	g_zUser[0] = '\0';
	/* it writes what the last programs told it */
	if ( g_asPrograms[REGISTRAR].hProcess >= 0 )
	{
		kill( g_asPrograms[REGISTRAR].hProcess, SIGTERM );
	}
}

/* Ends the whole desktop: without the server all windows are gone. */
static void stop_desktop( void )
{
	stop_program( SERVER );
	stop_program( LOGIN );
	stop_program( REGISTRAR );
	stop_program( DESKTOP );
	stop_program( DOCK );
	g_zUser[0] = '\0';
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
	switch ( nProgram )
	{
	case SERVER:
		stop_desktop();
		break;
	case LOGIN:
		if ( nStatus == 0 && !start_session() )
		{
			bFailed = 1;
		}
		break;
	case REGISTRAR:
		/* the desktop and the dock do not find a registrar that started
		 * after they knew another one */
		stop_program( DESKTOP );
		stop_program( DOCK );
		break;
	case DOCK:
		if ( nStatus == 0 )
		{
			end_session();
		}
		break;
	}
	g_nFailures = bFailed ? g_nFailures + 1 : 0;
	if ( g_nFailures == MAX_FAILURES )
	{
		printf( "init: the desktop cannot run, see %s/desktop\n", log_directory() );
		g_bDesktop = 0;
		stop_desktop();
	}
	return( bFailed );
}

int main( int argc, char **argv )
{
	sigset_t sChild;
	int i;

	setvbuf( stdout, NULL, _IOLBF, 0 );
	printf( "init: starting\n" );
	/* the kernel's argument bootmode=, or "normal" */
	g_bTextMode = argc > 1 && strcmp( argv[argc - 1], "text" ) == 0;
	umask( 022 );
	make_places();
	clearenv();
	setenv( "PATH", "/sbin:/bin:/usr/bin", 1 );
	setenv( "HOME", HOME, 1 );
	setenv( "USER", "root", 1 );
	setenv( "LOGNAME", "root", 1 );
	setenv( "SHELL", SHELL, 1 );
	chdir( "/" );
	set_name();
	start_log();
	start_kernel_log();
	run_script();
	start_network();
	g_bDesktop = can_have_desktop();
	if ( g_bDesktop )
	{
		open_desktop_log();
	}

	for ( i = 0; i < NUM_SERVICES; ++i )
		open_service( &services[i] );
	sigemptyset( &sChild );
	sigaddset( &sChild, SIGCHLD );
	signal( SIGCHLD, child_ended );
	sigprocmask( SIG_BLOCK, &sChild, &g_sSignals );

	for ( ;; )
	{
		struct pollfd listeners[NUM_SERVICES];
		Service *waiting[NUM_SERVICES];
		struct timespec sSecond = { 1, 0 };
		int bRunning = 0, count = 0;
		int bEnded = 0;
		int bFailed = 0;
		int nStatus = 0;
		pid_t hChild;

		for ( i = 0; i < NUM_PROGRAMS; ++i )
		{
			if ( g_asPrograms[i].hProcess < 0 && is_wanted( i ) )
			{
				start_program( i );
			}
			bRunning |= g_asPrograms[i].hProcess >= 0;
		}
		for ( i = 0; i < NUM_SERVICES; ++i )
		{
			Service *s = &services[i];
			bRunning |= s->pid >= 0;
			if ( s->pid < 0 && s->socket >= 0 )
			{
				waiting[count] = s;
				listeners[count++] = (struct pollfd){ s->socket, POLLIN, 0 };
			}
		}
		if ( ppoll( listeners, count, bRunning ? NULL : &sSecond, &g_sSignals ) > 0 )
		{
			for ( i = 0; i < count; ++i )
				if ( listeners[i].revents & POLLIN )
					activate_service( waiting[i] );
		}
		while ( ( hChild = waitpid( -1, &nStatus, WNOHANG ) ) > 0 )
		{
			bEnded = 1;
			for ( i = 0; i < NUM_SERVICES; ++i )
				if ( hChild == services[i].pid )
					bFailed |= service_ended( &services[i], nStatus );
			for ( i = 0; i < NUM_PROGRAMS; ++i )
			{
				if ( g_asPrograms[i].hProcess == hChild )
				{
					bFailed |= program_ended( i, nStatus );
				}
			}
		}
		/* When the system is turned off, its programs end first and this
		 * one moments later: nothing is started again in between. And a
		 * program that cannot run is not tried in a tight loop.
		 */
		if ( bEnded )
		{
			usleep( bFailed ? 1000000 : 100000 );
		}
	}
}
