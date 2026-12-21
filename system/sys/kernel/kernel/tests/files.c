/*
 * The second program for the Linux system calls, run by files_test:
 * memory from the heap, reading and writing files, file information, the
 * calls that take a directory to start from, access() and a directory
 * listing.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* What access() tells a user of the test file, asked in a child that becomes that user. */
static void access_as( const char *pzWho, uid_t nUser, gid_t nGroup )
{
	const char *pzFile = "/tmp/at/sub/file";
	int nStatus = 0;
	pid_t hChild = fork();

	if ( hChild == 0 )
	{
		if ( setgroups( 0, NULL ) != 0 || setgid( nGroup ) != 0 || setuid( nUser ) != 0 )
		{
			_exit( 64 );
		}
		_exit( ( access( pzFile, F_OK ) == 0 ? 8 : 0 ) + ( access( pzFile, R_OK ) == 0 ? 4 : 0 )
			+ ( access( pzFile, W_OK ) == 0 ? 2 : 0 ) + ( access( pzFile, X_OK ) == 0 ? 1 : 0 ) );
	}
	waitpid( hChild, &nStatus, 0 );
	nStatus = WEXITSTATUS( nStatus );
	printf( "access as %s: there %d read %d write %d run %d\n", pzWho, ( nStatus >> 3 ) & 1, ( nStatus >> 2 ) & 1, ( nStatus >> 1 ) & 1, nStatus & 1 );
}

/* The calls that take a directory to start from, and access(). */
static void relative_calls( void )
{
	struct timespec asTimes[2] = { { 111, 0 }, { 222, 0 } };
	struct stat sStat;
	char zTarget[32];
	int anPipe[2];
	int nDir;
	int nFile;
	int nLink;
	int nResult;

	if ( mkdir( "/tmp/at", 0755 ) != 0 || ( nDir = open( "/tmp/at", O_RDONLY | O_DIRECTORY ) ) < 0 )
	{
		printf( "no directory: %s\n", strerror( errno ) );
		return;
	}
	nResult = mkdirat( nDir, "sub", 0755 );
	nFile = openat( nDir, "sub/file", O_WRONLY | O_CREAT, 0600 );
	printf( "mkdirat: %d file %d\n", nResult, nFile >= 0 );

	nResult = symlinkat( "sub/file", nDir, "link" );
	memset( zTarget, 0, sizeof( zTarget ) );
	readlinkat( nDir, "link", zTarget, sizeof( zTarget ) - 1 );
	printf( "symlinkat: %d readlinkat: %s\n", nResult, zTarget );

	/* the link itself: O_NOFOLLOW refuses it, with O_PATH it opens it */
	errno = 0;
	nResult = openat( nDir, "link", O_RDONLY | O_NOFOLLOW );
	printf( "O_NOFOLLOW: link %d %s", nResult, strerror( errno ) );
	nResult = openat( nDir, "sub/file", O_RDONLY | O_NOFOLLOW );
	printf( " file %d", nResult >= 0 );
	close( nResult );
	nLink = openat( nDir, "link", O_PATH | O_NOFOLLOW );
	memset( zTarget, 0, sizeof( zTarget ) );
	nResult = readlinkat( nLink, "", zTarget, sizeof( zTarget ) - 1 );
	fstat( nLink, &sStat );
	printf( " O_PATH: %d readlinkat: %d %s link %d", nLink >= 0, nResult, zTarget, S_ISLNK( sStat.st_mode ) );
	errno = 0;
	nResult = readlinkat( nFile, "", zTarget, sizeof( zTarget ) - 1 );
	printf( " of a file: %d %s\n", nResult, strerror( errno ) );
	close( nLink );

	nResult = fchmodat( nDir, "sub/file", 0640, 0 );
	fstatat( nDir, "link", &sStat, 0 );
	printf( "fchmodat: %d mode %o\n", nResult, (int)( sStat.st_mode & 0777 ) );

	nResult = utimensat( nDir, "sub/file", asTimes, 0 );
	fstatat( nDir, "sub/file", &sStat, 0 );
	printf( "utimensat: %d times %d %d\n", nResult, (int)sStat.st_atime, (int)sStat.st_mtime );
	asTimes[0].tv_nsec = UTIME_OMIT;
	asTimes[1].tv_sec = 333;
	nResult = futimens( nFile, asTimes );
	fstat( nFile, &sStat );
	printf( "futimens: %d times %d %d\n", nResult, (int)sStat.st_atime, (int)sStat.st_mtime );

	nResult = fchownat( nDir, "sub/file", 12, 34, 0 );
	fstatat( nDir, "sub/file", &sStat, 0 );
	printf( "fchownat: %d owner %d group %d\n", nResult, (int)sStat.st_uid, (int)sStat.st_gid );
	nResult = lchown( "/tmp/at/link", 56, 78 );
	fstatat( nDir, "link", &sStat, AT_SYMLINK_NOFOLLOW );
	printf( "lchown: %d link %d %d", nResult, (int)sStat.st_uid, (int)sStat.st_gid );
	fstatat( nDir, "link", &sStat, 0 );
	printf( " file %d %d\n", (int)sStat.st_uid, (int)sStat.st_gid );

	/* the file is rw-r----- of user 12 and group 34 */
	printf( "access as root: read and write %d", faccessat( nDir, "sub/file", R_OK | W_OK, 0 ) );
	errno = 0;
	nResult = faccessat( nDir, "sub/file", X_OK, 0 );
	printf( " run %d %s", nResult, strerror( errno ) );
	printf( " search %d", faccessat( nDir, "sub", X_OK, 0 ) );
	errno = 0;
	nResult = faccessat( nDir, "missing", F_OK, 0 );
	printf( " missing %d %s\n", nResult, strerror( errno ) );
	access_as( "its owner", 12, 1000 );
	access_as( "its group", 1000, 34 );
	access_as( "another", 1000, 1000 );

	nResult = renameat( nDir, "sub/file", nDir, "moved" );
	printf( "renameat: %d old %d new %d\n", nResult, faccessat( nDir, "sub/file", F_OK, 0 ), faccessat( nDir, "moved", F_OK, 0 ) );
	errno = 0;
	nResult = linkat( nDir, "moved", nDir, "hard", 0 );
	printf( "linkat: %d %s\n", nResult, strerror( errno ) );

	/* what must fail */
	errno = 0;
	nResult = mkdirat( nFile, "x", 0755 );
	printf( "from a file: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = mkdirat( 999, "x", 0755 );
	printf( "from nothing: %d %s\n", nResult, strerror( errno ) );
	nResult = mkdirat( 999, "/tmp/at/absolute", 0755 );
	printf( "absolute: %d\n", nResult );
	errno = 0;
	nResult = unlinkat( nDir, "missing", 0 );
	printf( "unlinkat missing: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = unlinkat( nDir, "sub", 0 );
	printf( "unlinkat of a directory: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = unlinkat( nDir, "moved", AT_REMOVEDIR );
	printf( "rmdir of a file: %d %s\n", nResult, strerror( errno ) );

	nResult = unlinkat( nDir, "sub", AT_REMOVEDIR ) + unlinkat( nDir, "absolute", AT_REMOVEDIR );
	nResult += unlinkat( nDir, "moved", 0 ) + unlinkat( nDir, "link", 0 );
	close( nFile );
	close( nDir );
	printf( "cleanup: %d %d\n", nResult, rmdir( "/tmp/at" ) );
}

static int all_zero( const unsigned char *pData, int nSize )
{
	int i;

	for ( i = 0; i < nSize; ++i )
	{
		if ( pData[i] != 0 )
		{
			return ( 0 );
		}
	}
	return ( 1 );
}

/* Random numbers: getrandom(), the devices, and the bytes a program is started with. */
static void random_numbers( void )
{
	static const char *const apzDevices[] = { "/dev/random", "/dev/urandom" };
	unsigned char anFirst[300];
	unsigned char anSecond[300];
	unsigned char *pnStart = ( unsigned char * )getauxval( AT_RANDOM );
	int nResult;
	int nFile;
	int i;

	memset( anFirst, 0, sizeof( anFirst ) );
	memset( anSecond, 0, sizeof( anSecond ) );
	nResult = getrandom( anFirst, sizeof( anFirst ), 0 );
	printf( "getrandom: %d", nResult );
	nResult = getrandom( anSecond, sizeof( anSecond ), GRND_NONBLOCK );
	/* every part of a long answer is filled, and no two answers are the same */
	printf( " %d filled %d %d differ %d", nResult, !all_zero( anFirst, 16 ), !all_zero( anFirst + 284, 16 ), memcmp( anFirst, anSecond, sizeof( anFirst ) ) != 0 );
	memset( anFirst, 0, sizeof( anFirst ) );
	nResult = getrandom( anFirst, 5, 0 );
	printf( " short %d untouched %d\n", nResult, all_zero( anFirst + 5, 16 ) );
	errno = 0;
	nResult = getrandom( anFirst, 16, 0x100 );
	printf( "getrandom with a wrong flag: %d %s\n", nResult, strerror( errno ) );
	errno = 0;
	nResult = getrandom( ( void * )4, 16, 0 );
	printf( "getrandom to nowhere: %d %s\n", nResult, strerror( errno ) );

	for ( i = 0; i < 2; ++i )
	{
		memset( anFirst, 0, sizeof( anFirst ) );
		nFile = open( apzDevices[i], O_RDONLY );
		nResult = ( nFile >= 0 ) ? read( nFile, anFirst, 23 ) : -1;
		printf( "%s: %d filled %d untouched %d\n", apzDevices[i], nResult, !all_zero( anFirst, 23 ), all_zero( anFirst + 23, 16 ) );
		close( nFile );
	}
	printf( "start-up bytes: %d\n", pnStart != NULL && !all_zero( pnStart, 16 ) );
}

static int compare_names( const void *pA, const void *pB )
{
	return strcmp( *( char *const * )pA, *( char *const * )pB );
}

/* /proc/self/exe, the program's file from the root, whatever path the
 * program was started by and whatever its current directory */
static void proc_self( void )
{
	char zPath[256];
	char zMagic[4];
	struct dirent *psEntry;
	DIR *pDir;
	ssize_t nLen;
	int nFile;

	nLen = readlink( "/proc/self/exe", zPath, sizeof( zPath ) - 1 );
	zPath[nLen < 0 ? 0 : nLen] = '\0';
	printf( "/proc/self/exe: %s\n", nLen < 0 ? strerror( errno ) : zPath );
	if ( chdir( "/tmp" ) == 0 )
	{
		nLen = readlink( "/proc/self/exe", zPath, sizeof( zPath ) - 1 );
		zPath[nLen < 0 ? 0 : nLen] = '\0';
		printf( "/proc/self/exe from /tmp: %s\n", nLen < 0 ? strerror( errno ) : zPath );
	}
	nFile = open( "/proc/self/exe", O_RDONLY );
	printf( "the program's file: %s\n", nFile >= 0 && read( nFile, zMagic, 4 ) == 4 && memcmp( zMagic, "\177ELF", 4 ) == 0 ? "ELF" : strerror( errno ) );
	if ( nFile >= 0 )
	{
		close( nFile );
	}
	pDir = opendir( "/proc/self" );
	printf( "/proc/self:" );
	while ( pDir != NULL && ( psEntry = readdir( pDir ) ) != NULL )
	{
		printf( " %s", psEntry->d_name );
	}
	printf( "\n" );
	if ( pDir != NULL )
	{
		closedir( pDir );
	}
	/* the path is made when it is read: it follows a rename */
	if ( strncmp( zPath, "/tmp/", 5 ) == 0 && rename( zPath, "/tmp/moved" ) == 0 )
	{
		nLen = readlink( "/proc/self/exe", zPath, sizeof( zPath ) - 1 );
		zPath[nLen < 0 ? 0 : nLen] = '\0';
		printf( "/proc/self/exe after a rename: %s\n", nLen < 0 ? strerror( errno ) : zPath );
		unlink( "/tmp/moved" );
	}
}

int main( int argc, char **argv )
{
	char zLine[64];
	char *apzNames[32];
	char *pSmall = malloc( 100 );
	char *pLarge = calloc( 1, 1024 * 1024 );
	struct stat sStat;
	struct dirent *psEntry;
	FILE *hFile;
	struct flock sLock;
	int anPipe[2];
	int nDir;
	int nCopy;
	DIR *hDir;
	int nFile;
	int nCount = 0;
	int i;

	if ( argc > 1 && strcmp( argv[1], "proc" ) == 0 )
	{
		proc_self();
		return 0;
	}

	/* memory */
	if ( pSmall == NULL || pLarge == NULL )
	{
		printf( "malloc failed\n" );
		return 1;
	}
	i = pLarge[0] + pLarge[1024 * 1024 - 1];	/* new memory is zero */
	memset( pLarge, 0x5a, 1024 * 1024 );
	printf( "memory: %d %d\n", i, pLarge[1024 * 1024 - 1] );
	free( pLarge );
	free( pSmall );

	/* read a file from the test CD */
	hFile = fopen( "/test/test.sh", "r" );
	if ( hFile == NULL || fgets( zLine, sizeof( zLine ), hFile ) == NULL )
	{
		printf( "read failed: %s\n", strerror( errno ) );
		return 1;
	}
	fclose( hFile );
	printf( "read: %s", zLine );

	/* a missing file */
	nFile = open( "/test/missing", O_RDONLY );
	printf( "missing: %d %s\n", nFile, strerror( errno ) );

	/* write, look at and remove a file */
	nFile = open( "/tmp/files_test", O_WRONLY | O_CREAT | O_TRUNC, 0640 );
	if ( nFile < 0 || write( nFile, "0123456789", 10 ) != 10 || close( nFile ) != 0 )
	{
		printf( "write failed: %s\n", strerror( errno ) );
		return 1;
	}
	if ( stat( "/tmp/files_test", &sStat ) != 0 )
	{
		printf( "stat failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "stat: size %ld mode %o regular %d\n", ( long )sStat.st_size, ( unsigned )( sStat.st_mode & 0777 ), S_ISREG( sStat.st_mode ) );
	nFile = open( "/tmp/files_test", O_RDONLY );
	if ( nFile < 0 || lseek( nFile, 7, SEEK_SET ) != 7 || read( nFile, zLine, 16 ) != 3 )
	{
		printf( "seek or read failed: %s\n", strerror( errno ) );
		return 1;
	}
	zLine[3] = 0;
	printf( "seek: %s\n", zLine );
	close( nFile );
	if ( unlink( "/tmp/files_test" ) != 0 || stat( "/tmp/files_test", &sStat ) == 0 )
	{
		printf( "unlink failed\n" );
		return 1;
	}
	printf( "unlink: %s\n", strerror( errno ) );

	/* an open file: information, flags, a copy of the descriptor, a lock */
	nFile = open( "/tmp/files_test", O_RDWR | O_CREAT | O_TRUNC, 0600 );
	if ( nFile < 0 || write( nFile, "abcde", 5 ) != 5 || fstat( nFile, &sStat ) != 0 )
	{
		printf( "fstat failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "fstat: size %ld blocks %ld\n", ( long )sStat.st_size, ( long )sStat.st_blocks );
	i = fcntl( nFile, F_GETFL );
	fcntl( nFile, F_SETFL, i | O_APPEND );
	printf( "flags: read-write %d append %d then %d\n", ( i & O_ACCMODE ) == O_RDWR, ( i & O_APPEND ) != 0, ( fcntl( nFile, F_GETFL ) & O_APPEND ) != 0 );
	nCopy = fcntl( nFile, F_DUPFD_CLOEXEC, 10 );
	printf( "copy: %d close-on-exec %d and %d\n", nCopy, fcntl( nCopy, F_GETFD ), fcntl( nFile, F_GETFD ) );
	close( nCopy );
	memset( &sLock, 0, sizeof( sLock ) );
	sLock.l_type = F_WRLCK;
	sLock.l_whence = SEEK_SET;
	sLock.l_len = 5;
	i = fcntl( nFile, F_SETLK, &sLock );
	sLock.l_type = F_UNLCK;
	printf( "lock: %d unlock: %d\n", i, fcntl( nFile, F_SETLK, &sLock ) );
	close( nFile );

	/* a file relative to an open directory */
	nDir = open( "/tmp", O_RDONLY | O_DIRECTORY );
	nFile = openat( nDir, "files_test", O_RDONLY );
	if ( nDir < 0 || nFile < 0 || fstatat( nDir, "files_test", &sStat, 0 ) != 0 )
	{
		printf( "openat or fstatat failed: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "relative: size %ld\n", ( long )sStat.st_size );
	i = fstatat( nFile, "files_test", &sStat, 0 );
	printf( "not a directory: %d %s\n", i, strerror( errno ) );
	close( nFile );
	close( nDir );
	unlink( "/tmp/files_test" );

	/* O_APPEND on the open that creates the file: each write goes on
	 * after the last */
	nFile = open( "/tmp/files_test", O_WRONLY | O_CREAT | O_EXCL | O_APPEND, 0600 );
	if ( nFile < 0 || write( nFile, "ab", 2 ) != 2 || write( nFile, "cd", 2 ) != 2 || fstat( nFile, &sStat ) != 0 )
	{
		printf( "append failed: %s\n", strerror( errno ) );
		return 1;
	}
	close( nFile );
	nFile = open( "/tmp/files_test", O_RDONLY );
	memset( zLine, 0, sizeof( zLine ) );
	i = read( nFile, zLine, sizeof( zLine ) - 1 );
	printf( "append on creation: size %ld %s\n", ( long )sStat.st_size, zLine );
	close( nFile );

	/* a slash at the end asks for a directory, behind a link too */
	mkdir( "/tmp/files_dir", 0700 );
	symlink( "/tmp/files_dir", "/tmp/files_link" );
	lstat( "/tmp/files_link", &sStat );
	printf( "link %o", sStat.st_mode & S_IFMT );
	lstat( "/tmp/files_link/", &sStat );
	printf( ", with a slash %o", sStat.st_mode & S_IFMT );
	printf( ", of a file %s", stat( "/tmp/files_test/", &sStat ) < 0 ? strerror( errno ) : "works" );
	printf( ", opened %s\n", open( "/tmp/files_test/", O_RDONLY ) < 0 ? strerror( errno ) : "works" );
	unlink( "/tmp/files_link" );
	rmdir( "/tmp/files_dir" );

	/* other sizes: longer with zeroes, shorter, and empty by O_TRUNC */
	nFile = open( "/tmp/files_test", O_RDWR );
	i = ftruncate( nFile, 6 );
	memset( zLine, 'x', sizeof( zLine ) );
	printf( "longer: %d read %d", i, ( int )read( nFile, zLine, sizeof( zLine ) ) );
	printf( " %.4s %d %d\n", zLine, zLine[4], zLine[5] );
	close( nFile );
	i = truncate( "/tmp/files_test", 2 );
	nFile = open( "/tmp/files_test", O_RDONLY );
	printf( "shorter: %d read %d", i, ( int )read( nFile, zLine, sizeof( zLine ) ) );
	close( nFile );
	close( open( "/tmp/files_test", O_WRONLY | O_TRUNC ) );
	stat( "/tmp/files_test", &sStat );
	printf( " O_TRUNC: size %ld\n", ( long )sStat.st_size );
	unlink( "/tmp/files_test" );

	/* what the kernel keeps of a file is written; a pipe has no such thing */
	nFile = open( "/tmp", O_RDONLY );
	printf( "fsync: %d", fsync( nFile ) );
	close( nFile );
	nFile = open( "/boot", O_RDONLY );
	printf( " %d", fsync( nFile ) );
	close( nFile );
	pipe( anPipe );
	printf( ", a pipe %s", fsync( anPipe[1] ) < 0 ? strerror( errno ) : "works" );
	close( anPipe[0] );
	close( anPipe[1] );
	printf( ", closed %s\n", fsync( anPipe[1] ) < 0 ? strerror( errno ) : "works" );

	relative_calls();
	random_numbers();
	printf( "AT_EXECFN: %s\n", ( char * )getauxval( AT_EXECFN ) );

	/* a device */
	hFile = fopen( "/dev/zero", "r" );
	if ( hFile == NULL || fread( zLine, 1, 4, hFile ) != 4 )
	{
		printf( "device failed: %s\n", strerror( errno ) );
		return 1;
	}
	fclose( hFile );
	printf( "device: %d\n", zLine[0] + zLine[3] );

	/* list a directory */
	hDir = opendir( "/test" );
	if ( hDir == NULL )
	{
		printf( "opendir failed: %s\n", strerror( errno ) );
		return 1;
	}
	while ( ( psEntry = readdir( hDir ) ) != NULL && nCount < 32 )
	{
		apzNames[nCount++] = strdup( psEntry->d_name );
	}
	closedir( hDir );
	qsort( apzNames, nCount, sizeof( char * ), compare_names );
	printf( "directory:" );
	for ( i = 0; i < nCount; ++i )
	{
		printf( " %s", apzNames[i] );
	}
	printf( "\n" );
	if ( stat( "/test", &sStat ) != 0 || !S_ISDIR( sStat.st_mode ) )
	{
		printf( "stat of a directory failed\n" );
		return 1;
	}
	printf( "done\n" );
	return 0;
}
