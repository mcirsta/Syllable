/*
 * Run by hostname_test: sethostname() (Linux call 74), by the super user
 * and by another, and the node name of uname() (kernel/linux_calls.c).
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

static void show( void )
{
	struct utsname sName;

	uname( &sName );
	printf( "node name: %s\n", sName.nodename );
}

static void report( const char *pzWhat, int nResult )
{
	printf( "%s: %s\n", pzWhat, nResult == 0 ? "ok" : strerror( errno ) );
}

int main( void )
{
	char acLong[65];
	char acName[65];

	show();
	report( "sethostname syllable-pc", sethostname( "syllable-pc", 11 ) );
	show();
	gethostname( acName, sizeof( acName ) );
	printf( "gethostname: %s\n", acName );
	memset( acLong, 'a', sizeof( acLong ) );
	report( "sethostname of 65 bytes", sethostname( acLong, 65 ) );
	report( "sethostname of 64 bytes", sethostname( acLong, 64 ) );
	show();
	report( "sethostname pc2", sethostname( "pc2", 3 ) );
	report( "setuid 1000", setuid( 1000 ) );
	report( "sethostname by a user", sethostname( "x", 1 ) );
	show();
	return 0;
}
