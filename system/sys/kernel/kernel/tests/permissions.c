/*
 * What a normal user may do to files, run by permissions_test: the super
 * user lays out files and directories, and a child that becomes the user
 * 1000 tries them. Each answer has to be Linux's.
 */
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <net/if.h>
#include <net/route.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <syllable/filesystem.h>
#include <syllable/msgport.h>
#include <unistd.h>

#define PLACE	"/tmp/permissions"
#define USER	1000
#define OTHER	1001
#define GROUP	100	/* the user is in it, besides their own */

static int g_nChecks;
static int g_nWrong;

/* nResult is what a call returned: below 0 it failed. nWanted is the error
 * it has to fail with, 0 if it has to work.
 */
static int check( const char *pzWhat, long nResult, int nWanted )
{
	int nError = ( nResult < 0 ) ? errno : 0;

	++g_nChecks;
	if ( nError != nWanted )
	{
		++g_nWrong;
		printf( "%s: %s, not %s\n", pzWhat, nError ? strerror( nError ) : "works", nWanted ? strerror( nWanted ) : "works" );
	}
	return ( nResult );
}

static void report( const char *pzWhat )
{
	printf( "%s: %d checks, %d wrong\n", pzWhat, g_nChecks, g_nWrong );
	fflush( stdout );
	g_nChecks = g_nWrong = 0;
}

static void check_open( const char *pzPath, int nFlags, int nWanted )
{
	char zWhat[128];
	int nFile = open( pzPath, nFlags, 0600 );

	snprintf( zWhat, sizeof( zWhat ), "open %s %o", pzPath, nFlags );
	if ( check( zWhat, nFile, nWanted ) >= 0 )
	{
		close( nFile );
	}
}

static void make_file( const char *pzPath, uid_t nUser, gid_t nGroup, mode_t nMode )
{
	int nFile = open( pzPath, O_WRONLY | O_CREAT, 0600 );

	if ( nFile < 0 || write( nFile, "text", 4 ) != 4 || close( nFile ) < 0 || chown( pzPath, nUser, nGroup ) < 0 || chmod( pzPath, nMode ) < 0 )
	{
		printf( "cannot make %s: %s\n", pzPath, strerror( errno ) );
		exit( 1 );
	}
}

static void make_dir( const char *pzPath, uid_t nUser, gid_t nGroup, mode_t nMode )
{
	if ( mkdir( pzPath, 0700 ) < 0 || chown( pzPath, nUser, nGroup ) < 0 || chmod( pzPath, nMode ) < 0 )
	{
		printf( "cannot make %s: %s\n", pzPath, strerror( errno ) );
		exit( 1 );
	}
}

static void copy_program( const char *pzPath, mode_t nMode )
{
	static char anBuffer[65536];
	int nFrom = open( "/proc/self/exe", O_RDONLY );
	int nTo = open( pzPath, O_WRONLY | O_CREAT, 0600 );
	ssize_t nSize;

	while ( ( nSize = read( nFrom, anBuffer, sizeof( anBuffer ) ) ) > 0 && write( nTo, anBuffer, nSize ) == nSize )
	{
	}
	close( nFrom );
	close( nTo );
	if ( nSize != 0 || chmod( pzPath, nMode ) < 0 )
	{
		printf( "cannot copy the program to %s: %s\n", pzPath, strerror( errno ) );
		exit( 1 );
	}
}

/* Runs a copy of this program. Returns its exit status, or the error. */
static int run( const char *pzPath )
{
	int nStatus = 0;
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		execl( pzPath, pzPath, "ids", NULL );
		_exit( errno );
	}
	waitpid( hChild, &nStatus, 0 );
	return ( WIFEXITED( nStatus ) ? WEXITSTATUS( nStatus ) : -1 );
}

static int run_as_error( const char *pzPath )
{
	int nStatus = run( pzPath );

	if ( nStatus >= 200 )	/* it ran, see main() */
	{
		return ( 0 );
	}
	errno = nStatus;
	return ( -1 );
}

static int connect_to( const char *pzPath )
{
	struct sockaddr_un sAddress = { .sun_family = AF_UNIX };
	int nSocket = socket( AF_UNIX, SOCK_STREAM, 0 );
	int nResult;
	int nError;

	strcpy( sAddress.sun_path, pzPath );
	nResult = connect( nSocket, ( struct sockaddr * )&sAddress, sizeof( sAddress ) );
	nError = errno;
	close( nSocket );
	errno = nError;
	return ( nResult );
}

static void lay_out( void )
{
	struct sockaddr_un sAddress = { .sun_family = AF_UNIX };
	int nSocket;

	umask( 0 );
	make_dir( PLACE, 0, 0, 0755 );
	chdir( PLACE );
	make_file( "secret", 0, 0, 0600 );
	make_file( "text", 0, 0, 0644 );
	make_file( "for_all", 0, 0, 0666 );
	make_file( "group", 0, GROUP, 0640 );
	make_file( "own", USER, USER, 0600 );
	make_file( "own_closed", USER, USER, 0 );
	/* the owner's bits count for the owner, also when all others may more */
	make_file( "not_owner", USER, USER, 0066 );
	copy_program( "run", 0755 );
	copy_program( "run_only", 0711 );
	copy_program( "run_not", 0644 );
	copy_program( "run_as_root", 04755 );
	make_dir( "hidden", 0, 0, 0700 );
	make_file( "hidden/file", 0, 0, 0666 );
	make_dir( "list_only", 0, 0, 0744 );
	make_file( "list_only/file", 0, 0, 0666 );
	make_dir( "drop", 0, 0, 0733 );
	make_dir( "read_dir", 0, 0, 0755 );
	make_file( "read_dir/file", USER, USER, 0644 );
	make_dir( "sticky", 0, 0, 01777 );
	make_file( "sticky/root", 0, 0, 0666 );
	make_file( "sticky/other", OTHER, OTHER, 0666 );
	make_file( "sticky/own", USER, USER, 0644 );
	make_dir( "home", USER, USER, 0755 );
	setxattr( "text", "user.note", "a", 1, 0 );
	setxattr( "secret", "user.note", "a", 1, 0 );

	nSocket = socket( AF_UNIX, SOCK_STREAM, 0 );
	strcpy( sAddress.sun_path, PLACE "/socket" );
	if ( bind( nSocket, ( struct sockaddr * )&sAddress, sizeof( sAddress ) ) < 0 || listen( nSocket, 4 ) < 0 )
	{
		printf( "no socket: %s\n", strerror( errno ) );
	}
	chmod( "socket", 0700 );
	umask( 022 );
}

static void try_opening( void )
{
	char zPath[PATH_MAX];
	int nResult = -1;
	int i = 0;

	check_open( "secret", O_RDONLY, EACCES );
	check_open( "secret", O_WRONLY | O_CREAT, EACCES );
	check_open( "text", O_RDONLY, 0 );
	check_open( "text", O_WRONLY, EACCES );
	check_open( "text", O_RDWR, EACCES );
	check_open( "text", O_RDONLY | O_TRUNC, EACCES );
	check_open( "text", O_RDONLY | O_CREAT, 0 );
	check_open( "for_all", O_RDWR, 0 );
	check_open( "group", O_RDONLY, 0 );
	check_open( "group", O_WRONLY, EACCES );
	check_open( "own", O_RDWR, 0 );
	check_open( "own", O_WRONLY | O_CREAT | O_EXCL, EEXIST );
	check_open( "secret", O_WRONLY | O_CREAT | O_EXCL, EEXIST );
	check_open( "own_closed", O_RDONLY, EACCES );
	check_open( "not_owner", O_RDONLY, EACCES );
	check_open( "hidden", O_RDONLY | O_DIRECTORY, EACCES );
	check_open( "hidden/file", O_RDONLY, EACCES );
	check_open( "hidden/none", O_RDONLY, EACCES );
	check_open( "list_only", O_RDONLY | O_DIRECTORY, 0 );
	check_open( "list_only/file", O_RDONLY, EACCES );
	check_open( "text/file", O_RDONLY, ENOTDIR );
	check_open( "none", O_RDONLY, ENOENT );
	check_open( "none", O_WRONLY | O_CREAT, EACCES );
	check_open( "/dev/null", O_RDWR, 0 );
	check_open( "/dev/urandom", O_RDONLY, 0 );
	check_open( "/dev/devices", O_RDONLY, 0 );
	check_open( "/dev/misc/com/1", O_RDONLY | O_NOCTTY, EACCES );
	check( "stat secret", access( "secret", F_OK ), 0 );
	check( "socket", connect_to( PLACE "/socket" ), EACCES );
	/* where the volumes are, which is for all to see */
	while ( i < get_mount_point_count() && ( nResult = get_mount_point( i, zPath, sizeof( zPath ) ) ) >= 0 )
	{
		++i;
	}
	check( "the mount points", nResult, 0 );
	report( "open" );
}

static void try_open_files( void )
{
	char cByte = 'x';
	int nRead = open( "own", O_RDONLY );
	int nWrite = open( "own", O_WRONLY );
	void *pMemory;

	check( "write what is open for reading", write( nRead, &cByte, 1 ), EBADF );
	check( "read what is open for writing", read( nWrite, &cByte, 1 ), EBADF );
	check( "ftruncate what is open for reading", ftruncate( nRead, 0 ), EINVAL );
	check( "ftruncate what is open for writing", ftruncate( nWrite, 2 ), 0 );
	pMemory = mmap( NULL, 4096, PROT_READ, MAP_PRIVATE, nWrite, 0 );
	check( "map what is open for writing", ( pMemory == MAP_FAILED ) ? -1 : 0, EACCES );
	pMemory = mmap( NULL, 4096, PROT_READ, MAP_PRIVATE, nRead, 0 );
	check( "map what is open for reading", ( pMemory == MAP_FAILED ) ? -1 : 0, 0 );
	close( nRead );
	close( nWrite );
	report( "open files" );
}

static void try_names( void )
{
	struct stat sStat;

	check( "mkdir", mkdir( "none", 0755 ), EACCES );
	check( "mkdir of what is there", mkdir( "read_dir", 0755 ), EEXIST );
	check( "mkdir in the root", mkdir( "/none", 0755 ), EACCES );
	check( "symlink", symlink( "text", "none" ), EACCES );
	check( "unlink", unlink( "read_dir/file" ), EACCES );
	check( "unlink of what is not there", unlink( "read_dir/none" ), ENOENT );
	check( "rmdir", rmdir( "read_dir" ), EACCES );
	check( "rename out of a directory", rename( "read_dir/file", "home/file" ), EACCES );
	check( "rename into a directory", rename( "sticky/own", "read_dir/own" ), EACCES );

	check_open( "home/new", O_WRONLY | O_CREAT, 0 );
	check( "stat", stat( "home/new", &sStat ), 0 );
	errno = EINVAL;
	check( "the owner of a new file", ( sStat.st_uid == USER && sStat.st_gid == USER ) ? 0 : -1, 0 );
	check( "mkdir at home", mkdir( "home/dir", 0555 ), 0 );
	check( "mkdir at home", mkdir( "home/dir2", 0755 ), 0 );
	check( "rename of a directory that cannot be written", rename( "home/dir", "home/dir2/dir" ), EACCES );
	check( "rename of it in its place", rename( "home/dir", "home/dir3" ), 0 );
	check( "rename over a file", rename( "home/new", "home/new2" ), 0 );
	check( "rmdir at home", rmdir( "home/dir3" ), 0 );
	check( "unlink at home", unlink( "home/new2" ), 0 );

	check( "unlink of root's in a sticky directory", unlink( "sticky/root" ), EPERM );
	check( "unlink of another's in a sticky directory", unlink( "sticky/other" ), EPERM );
	check( "rename of another's in a sticky directory", rename( "sticky/other", "sticky/mine" ), EPERM );
	check( "rename over another's in a sticky directory", rename( "sticky/own", "sticky/other" ), EPERM );
	check( "rename in a sticky directory", rename( "sticky/own", "sticky/mine" ), 0 );
	check( "unlink in a sticky directory", unlink( "sticky/mine" ), 0 );
	check( "unlink in /tmp of root's", unlink( "/tmp/permissions_root" ), EPERM );
	report( "names" );
}

static void try_changes( void )
{
	struct timespec asTimes[2] = { { 111, 0 }, { 222, 0 } };
	struct stat sStat;
	char zValue[8];

	check( "truncate", truncate( "text", 0 ), EACCES );
	check( "truncate of one's own", truncate( "own", 1 ), 0 );
	check( "chmod", chmod( "text", 0666 ), EPERM );
	check( "chmod of the group's", chmod( "group", 0666 ), EPERM );
	check( "chmod of one's own", chmod( "own", 02640 ), 0 );
	check( "chown", chown( "text", USER, -1 ), EPERM );
	check( "chown to another", chown( "own", OTHER, -1 ), EPERM );
	check( "chown to a group", chown( "own", -1, GROUP ), 0 );
	stat( "own", &sStat );
	errno = EINVAL;
	check( "a new group takes the group's rights to run", ( ( sStat.st_mode & 07777 ) == 0640 && sStat.st_gid == GROUP ) ? 0 : -1, 0 );
	check( "chown to a foreign group", chown( "own", -1, 5 ), EPERM );
	check( "times", utimensat( AT_FDCWD, "text", NULL, 0 ), EACCES );
	check( "times of what can be written", utimensat( AT_FDCWD, "for_all", NULL, 0 ), 0 );
	check( "other times of what can be written", utimensat( AT_FDCWD, "for_all", asTimes, 0 ), EPERM );
	check( "other times of one's own", utimensat( AT_FDCWD, "own", asTimes, 0 ), 0 );
	check( "attribute", getxattr( "text", "user.note", zValue, sizeof( zValue ) ), 0 );
	check( "attribute of a secret", getxattr( "secret", "user.note", zValue, sizeof( zValue ) ), EACCES );
	check( "set an attribute", setxattr( "text", "user.note", "b", 1, 0 ), EACCES );
	check( "remove an attribute", removexattr( "text", "user.note" ), EACCES );
	check( "set an attribute of one's own", setxattr( "own", "user.note", "b", 1, 0 ), 0 );
	report( "changes" );
}

static void try_directories( void )
{
	char zPath[64];

	check( "chdir to a hidden one", chdir( "hidden" ), EACCES );
	check( "chdir to one that cannot be searched", chdir( "list_only" ), EACCES );
	check( "chdir to a file", chdir( "text" ), ENOTDIR );
	check( "chdir to one that cannot be listed", chdir( "drop" ), 0 );
	check( "its path", getcwd( zPath, sizeof( zPath ) ) == NULL ? -1 : 0, 0 );
	check( "its path", strcmp( zPath, PLACE "/drop" ) == 0 ? 0 : -1, 0 );
	check_open( ".", O_RDONLY | O_DIRECTORY, EACCES );
	check_open( "dropped", O_WRONLY | O_CREAT, 0 );
	check_open( "dropped", O_RDONLY, 0 );
	chdir( PLACE );
	report( "directories" );
}

static void try_running( void )
{
	int nStatus;

	check( "run", run_as_error( "./run" ), 0 );
	check( "run what cannot be read", run_as_error( "./run_only" ), 0 );
	check( "run what is no program", run_as_error( "./run_not" ), EACCES );
	nStatus = run( "./run_as_root" );
	errno = EINVAL;
	check( "run as its owner", ( nStatus == 203 ) ? 0 : -1, 0 );
	report( "running" );
}

/* The kernel's answer to taking a route away over a netlink socket */
static int delete_route( void )
{
	struct
	{
		struct nlmsghdr sHead;
		struct rtmsg sRoute;
	} sRequest = { { sizeof( sRequest ), RTM_DELROUTE, NLM_F_REQUEST | NLM_F_ACK, 1, 0 }, { .rtm_family = AF_INET } };
	struct
	{
		struct nlmsghdr sHead;
		struct nlmsgerr sError;
	} sAnswer = { { 0 } };
	int nSocket = socket( AF_NETLINK, SOCK_RAW, NETLINK_ROUTE );

	if ( nSocket < 0 || send( nSocket, &sRequest, sizeof( sRequest ), 0 ) < 0 || recv( nSocket, &sAnswer, sizeof( sAnswer ), 0 ) < 0 )
	{
		return ( -1 );
	}
	close( nSocket );
	errno = -sAnswer.sError.error;
	return ( errno == 0 ? 0 : -1 );
}

/* What is the super user's alone, whatever the modes of files say */
static void try_system( void )
{
	struct rtentry sRoute = { .rt_flags = RTF_UP };
	struct ifreq sRequest = { .ifr_name = "lo" };
	int nSocket = socket( AF_INET, SOCK_DGRAM, 0 );

	check( "mount", mount( "", PLACE "/home", "tmpfs", 0, NULL ), EPERM );
	check( "umount", umount( "/tmp" ), EPERM );
	check( "format", initialize_fs( "/dev/null", "afs", "none", NULL, 0 ), EPERM );
	check( "create_index", create_index( "/tmp", "none", ATTR_TYPE_STRING ), EPERM );
	check( "remove_index", remove_index( "/tmp", "none" ), EPERM );
	check( "set_app_server_port", set_app_server_port( 1 ), EPERM );
	check( "flags of an interface that is not there", ioctl( nSocket, SIOCGIFFLAGS, &sRequest ), ENODEV );
	check( "set flags of an interface", ioctl( nSocket, SIOCSIFFLAGS, &sRequest ), EPERM );
	check( "set the address of a card", ioctl( nSocket, SIOCSIFHWADDR, &sRequest ), EPERM );
	check( "add a route", ioctl( nSocket, SIOCADDRT, &sRoute ), EPERM );
	check( "remove a route", ioctl( nSocket, SIOCDELRT, &sRoute ), EPERM );
	check( "remove a route over netlink", delete_route(), EPERM );
	check( "kill", kill( 1, 0 ), EPERM );
	check( "setuid", setuid( 0 ), EPERM );
	check( "setgid", setgid( 0 ), EPERM );
	check( "setgroups", setgroups( 0, NULL ), EPERM );
	close( nSocket );
	report( "the system" );
}

static int be_user( void )
{
	gid_t nGroup = GROUP;
	gid_t anGroups[4];

	if ( setgroups( 1, &nGroup ) < 0 || setgroups( 0, NULL ) < 0 || getgroups( 4, anGroups ) != 0 )
	{
		printf( "the groups do not go\n" );
	}
	if ( setgroups( 1, &nGroup ) < 0 || setgid( USER ) < 0 || setuid( USER ) < 0 )
	{
		printf( "cannot become the user: %s\n", strerror( errno ) );
		return ( 1 );
	}
	try_opening();
	try_open_files();
	try_names();
	try_changes();
	try_directories();
	try_running();
	try_system();
	return ( 0 );
}

/* A child that is the user 1000. Returns 0 in the child, as fork() does. */
static pid_t fork_user( void )
{
	pid_t hChild = fork();

	if ( hChild == 0 && ( setgroups( 0, NULL ) < 0 || setgid( USER ) < 0 || setuid( USER ) < 0 ) )
	{
		_exit( 1 );
	}
	return ( hChild );
}

/* The kernel keeps the mode and the owner of a file that it has checked.
 * Here they change all the time, while two processes have the kernel look at
 * them, and a third one is asked after each change to read the file: the
 * answer has to be that of the last change.
 */
static void change_modes( void )
{
	static const struct
	{
		const char *pzPath;
		uid_t nUser;
		mode_t nMode;
		int nWanted;
	} asSteps[] =
	{
		{ "turn", 0, 0700, EACCES },
		{ "turn", 0, 0711, 0 },
		{ "turn/file", 0, 0600, EACCES },
		{ "turn/file", USER, 0600, 0 },
		{ "turn/file", USER, 0, EACCES },
		{ "turn/file", 0, 0644, 0 }
	};
	const int nSteps = sizeof( asSteps ) / sizeof( asSteps[0] );
	pid_t ahChildren[3];
	char zWhat[64];
	int anAsk[2];
	int anAnswer[2];
	int nError;
	int i;

	make_dir( "turn", 0, 0, 0711 );
	make_file( "turn/file", 0, 0, 0644 );
	pipe( anAsk );
	pipe( anAnswer );
	for ( i = 0; i < 2; ++i )
	{
		ahChildren[i] = fork_user();
		while ( ahChildren[i] == 0 )
		{
			access( "turn/file", R_OK );
		}
	}
	ahChildren[2] = fork_user();
	while ( ahChildren[2] == 0 )
	{
		char nByte;
		int nFile;

		if ( read( anAsk[0], &nByte, 1 ) != 1 )
		{
			_exit( 1 );
		}
		nFile = open( "turn/file", O_RDONLY );
		nError = ( nFile < 0 ) ? errno : 0;
		close( nFile );
		write( anAnswer[1], &nError, sizeof( nError ) );
	}
	for ( i = 0; i < 300 * nSteps; ++i )
	{
		int nStep = i % nSteps;

		if ( chown( asSteps[nStep].pzPath, asSteps[nStep].nUser, -1 ) < 0 || chmod( asSteps[nStep].pzPath, asSteps[nStep].nMode ) < 0 )
		{
			printf( "cannot change %s: %s\n", asSteps[nStep].pzPath, strerror( errno ) );
			break;
		}
		nError = EPIPE;
		write( anAsk[1], "", 1 );
		read( anAnswer[0], &nError, sizeof( nError ) );
		errno = nError;
		snprintf( zWhat, sizeof( zWhat ), "round %d, step %d", i / nSteps, nStep );
		check( zWhat, ( nError != 0 ) ? -1 : 0, asSteps[nStep].nWanted );
	}
	for ( i = 0; i < 3; ++i )
	{
		kill( ahChildren[i], SIGKILL );
		waitpid( ahChildren[i], NULL, 0 );
	}
	report( "modes that change" );
}

int main( int argc, char **argv )
{
	struct stat sStat;
	pid_t hChild;

	if ( argc > 1 )
	{
		/* run by run(): bit 0, runs as root, bit 1, knows of it */
		return ( 200 + ( geteuid() == 0 && getuid() != 0 ? 1 : 0 ) + ( getauxval( AT_SECURE ) ? 2 : 0 ) );
	}
	lay_out();
	make_file( "/tmp/permissions_root", 0, 0, 0666 );
	stat( "/tmp", &sStat );
	printf( "/tmp has mode %o\n", sStat.st_mode & 07777 );
	fflush( stdout );

	hChild = fork();
	if ( hChild == 0 )
	{
		int nResult = be_user();

		fflush( stdout );
		_exit( nResult );
	}
	waitpid( hChild, NULL, 0 );

	/* the super user may do all that, but for running what is no program */
	check_open( "own_closed", O_RDWR, 0 );
	check_open( "hidden/file", O_RDWR, 0 );
	check_open( "drop", O_RDONLY | O_DIRECTORY, 0 );
	check( "unlink", unlink( "sticky/other" ), 0 );
	check( "chown", chown( "own", OTHER, OTHER ), 0 );
	check( "chown", chown( "run_as_root", USER, -1 ), 0 );
	stat( "run_as_root", &sStat );
	errno = EINVAL;
	check( "another owner takes the right to run as them", ( sStat.st_mode & 07777 ) == 0755 ? 0 : -1, 0 );
	check( "run", run_as_error( "./run_only" ), 0 );
	check( "run what is no program", run_as_error( "./run_not" ), EACCES );
	report( "the super user" );
	change_modes();
	return ( 0 );
}
