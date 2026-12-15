/* A forced unmount (umount2() with MNT_FORCE; kernel/vfs/inode.c
 * sys_unmount()) of a volume that is in use.
 *
 * With a file open: a plain unmount is refused; a forced one closes the file
 * in the driver, and the file fails from then on.
 *
 * With a current directory in the volume: the directory is the volume's last
 * inode in use, and the volume is deleted with it. It is left at a moment
 * that moves through the time a forced unmount takes, so in some rounds
 * while the driver unmounts.
 *
 * Runs on our own image, with the FAT disk of make_fat_names.sh as hdd.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mount.h>
#include <sys/stat.h>

#define ROUNDS 40

static const char *disk = "/dev/disk/ata/hdd/raw";
static const char *dir = "/run/f";
static const char *file = "/run/f/x";
static const char *subdir = "/run/f/d";

static volatile int g_ready;
static volatile long long g_leave_at;	/* microseconds; 0: not set yet */
static int g_left;

static long long now( void )
{
	struct timespec ts;
	clock_gettime( CLOCK_MONOTONIC, &ts );
	return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static int mount_disk( void )
{
	return mount( disk, dir, "fatfs", 0, NULL );
}

/* leaves the directory in the volume at the time main() has set. It does
 * not sleep until then: a sleep ends at a tick of the timer, which is
 * coarser than the time of an unmount. */
static void *leave( void *arg )
{
	g_ready = 1;
	while( g_leave_at == 0 || now() < g_leave_at )
		;
	g_left = chdir( "/" );
	return NULL;
}

static int with_a_file( void )
{
	char buf[16];
	int fd = open( file, O_WRONLY | O_CREAT | O_TRUNC, 0666 );
	if( fd < 0 || write( fd, "hello\n", 6 ) != 6 || close( fd ) != 0 )
	{
		printf( "writing the file: %s\n", strerror( errno ) );
		return 1;
	}
	fd = open( file, O_RDONLY );
	if( fd < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	if( umount( dir ) == 0 )
		printf( "unmount with a file open: done\n" );
	else
		printf( "unmount with a file open: %s\n", strerror( errno ) );
	if( umount2( dir, MNT_FORCE ) != 0 )
	{
		printf( "forced unmount: %s\n", strerror( errno ) );
		return 1;
	}
	printf( "forced unmount: done\n" );
	if( read( fd, buf, sizeof( buf ) ) < 0 )
		printf( "read of the file: fails\n" );
	else
		printf( "read of the file: done\n" );
	close( fd );

	if( mount_disk() != 0 )
	{
		printf( "mount after it: %s\n", strerror( errno ) );
		return 1;
	}
	fd = open( file, O_RDONLY );
	ssize_t n = fd < 0 ? -1 : read( fd, buf, sizeof( buf ) );
	if( n == 6 && memcmp( buf, "hello\n", 6 ) == 0 )
		printf( "the file after it: as written\n" );
	else
		printf( "the file after it: %d bytes\n", ( int )n );
	if( fd >= 0 )
		close( fd );
	if( mkdir( subdir, 0777 ) != 0 && errno != EEXIST )
	{
		printf( "mkdir: %s\n", strerror( errno ) );
		return 1;
	}
	if( umount( dir ) != 0 )
	{
		printf( "unmount: %s\n", strerror( errno ) );
		return 1;
	}
	return 0;
}

static int with_a_directory( void )
{
	long long took = 0;
	int i;

	for( i = 0; i <= ROUNDS; i++ )
	{
		pthread_t thread;
		long long start;

		if( mount_disk() != 0 )
		{
			printf( "round %d: mount: %s\n", i, strerror( errno ) );
			return 1;
		}
		if( chdir( subdir ) != 0 )
		{
			printf( "round %d: chdir: %s\n", i, strerror( errno ) );
			return 1;
		}
		g_ready = 0;
		g_leave_at = 0;
		g_left = -1;
		if( pthread_create( &thread, NULL, leave, NULL ) != 0 )
		{
			printf( "round %d: no thread\n", i );
			return 1;
		}
		while( !g_ready )
			usleep( 100 );
		start = now();
		/* the first round measures: the directory is left after the
		 * unmount. Later ones leave it from before the unmount's start to
		 * half its time after its end. */
		if( i > 0 )
			g_leave_at = start + took * 3 / 2 * ( i - 1 ) / ( ROUNDS - 1 );
		if( umount2( dir, MNT_FORCE ) != 0 )
		{
			printf( "round %d: forced unmount: %s\n", i, strerror( errno ) );
			return 1;
		}
		if( i == 0 )
		{
			took = now() - start;
			g_leave_at = start;
		}
		pthread_join( thread, NULL );
		if( g_left != 0 )
		{
			printf( "round %d: the directory was not left\n", i );
			return 1;
		}
	}
	printf( "left a directory at the time of a forced unmount: %d times\n", ROUNDS );
	return 0;
}

int main( void )
{
	mkdir( dir, 0755 );
	if( mount_disk() != 0 )
	{
		printf( "mount: %s\n", strerror( errno ) );
		return 1;
	}
	if( with_a_file() != 0 )
		return 1;
	return with_a_directory();
}
