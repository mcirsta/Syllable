/* Opening the tray of a CD drive with Linux's CDROMEJECT (<linux/cdrom.h>):
 * the disc can be read before and not after. Runs on our own image, with a
 * second CD drive, cdd, whose disc is any file.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <linux/cdrom.h>

static const char *drive = "/dev/disk/ata/cdd/raw";

/* reads the block of the disc where an ISO 9660 volume has its descriptor */
static void read_disc( const char *when )
{
	char buf[2048];
	int fd = open( drive, O_RDONLY | O_NONBLOCK );
	if( fd < 0 )
	{
		printf( "%s: no block read (open: %s)\n", when, strerror( errno ) );
		return;
	}
	ssize_t n = pread( fd, buf, sizeof( buf ), 16 * 2048 );
	if( n == sizeof( buf ) )
		printf( "%s: a block read\n", when );
	else
		printf( "%s: no block read\n", when );
	close( fd );
}

int main( void )
{
	read_disc( "before" );
	int fd = open( drive, O_RDONLY | O_NONBLOCK );
	if( fd < 0 )
	{
		printf( "open: %s\n", strerror( errno ) );
		return 1;
	}
	if( ioctl( fd, CDROMEJECT, NULL ) == 0 )
		printf( "CDROMEJECT: done\n" );
	else
		printf( "CDROMEJECT: %s\n", strerror( errno ) );
	close( fd );
	read_disc( "after" );
	return 0;
}
