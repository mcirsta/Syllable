/*
 * time_test: setting the time of day (clock_settime(), which musl makes
 * Linux's call 264 before 2038 and 404 after) and the battery-backed clock
 * (/dev/misc/rtc, drivers/misc/rtc). QEMU's clock starts at 2031-02-03
 * 04:05:06, which the kernel reads at its start. Only the super user may
 * set either; this program runs as root and tries the rest as user 1000.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/rtc.h>

static void print_time( const char *pzWhat, time_t nTime )
{
	struct tm sTime;
	char zText[32];

	gmtime_r( &nTime, &sTime );
	strftime( zText, sizeof( zText ), "%Y-%m-%d %H:%M", &sTime );
	printf( "%s %s\n", pzWhat, zText );
}

static void print_rtc( const char *pzWhat, int nFile )
{
	struct rtc_time sTime;

	if ( ioctl( nFile, RTC_RD_TIME, &sTime ) < 0 )
	{
		printf( "%s: %s\n", pzWhat, strerror( errno ) );
		return;
	}
	printf( "%s %04d-%02d-%02d %02d:%02d\n", pzWhat, sTime.tm_year + 1900, sTime.tm_mon + 1, sTime.tm_mday,
		sTime.tm_hour, sTime.tm_min );
}

/* sets the time of day to a date at midnight */
static void set_clock( const char *pzWhat, int nYear, int nMonth, int nDay )
{
	struct tm sTime = { .tm_year = nYear - 1900, .tm_mon = nMonth - 1, .tm_mday = nDay };
	struct timespec sNow = { timegm( &sTime ), 0 };
	struct timespec sBefore, sAfter;

	clock_gettime( CLOCK_MONOTONIC, &sBefore );
	if ( clock_settime( CLOCK_REALTIME, &sNow ) < 0 )
	{
		printf( "%s: %s\n", pzWhat, strerror( errno ) );
		return;
	}
	clock_gettime( CLOCK_MONOTONIC, &sAfter );
	print_time( pzWhat, time( NULL ) );
	/* the time since the boot did not jump with it */
	if ( sAfter.tv_sec >= sBefore.tv_sec && sAfter.tv_sec - sBefore.tv_sec <= 1 )
	{
		printf( "%s: the monotonic clock went on\n", pzWhat );
	}
}

static void try_set( const char *pzWhat, clockid_t nClock, long nNanoSeconds )
{
	struct timespec sTime = { time( NULL ), nNanoSeconds };

	printf( "%s: %s\n", pzWhat, ( clock_settime( nClock, &sTime ) < 0 ) ? strerror( errno ) : "set" );
}

int main( void )
{
	struct rtc_time sTime = { .tm_sec = 7, .tm_min = 6, .tm_hour = 5, .tm_mday = 4, .tm_mon = 2, .tm_year = 132 };
	int nFile;
	pid_t hChild;

	print_time( "start", time( NULL ) );

	nFile = open( "/dev/misc/rtc", O_RDONLY );
	if ( nFile < 0 )
	{
		printf( "/dev/misc/rtc: %s\n", strerror( errno ) );
		return ( 1 );
	}
	print_rtc( "rtc", nFile );
	printf( "rtc set: %s\n", ( ioctl( nFile, RTC_SET_TIME, &sTime ) < 0 ) ? strerror( errno ) : "done" );
	print_rtc( "rtc now", nFile );
	sTime.tm_mon = 1;
	sTime.tm_mday = 30;
	printf( "February 30: %s\n", ( ioctl( nFile, RTC_SET_TIME, &sTime ) < 0 ) ? strerror( errno ) : "set" );
	sTime.tm_mday = 29;
	printf( "February 29, 2032: %s\n", ( ioctl( nFile, RTC_SET_TIME, &sTime ) < 0 ) ? strerror( errno ) : "set" );
	sTime.tm_year = 170;
	printf( "2070: %s\n", ( ioctl( nFile, RTC_SET_TIME, &sTime ) < 0 ) ? strerror( errno ) : "set" );
	printf( "another call: %s\n", ( ioctl( nFile, 0x7001, &sTime ) < 0 ) ? strerror( errno ) : "answered" );

	set_clock( "clock", 2033, 1, 1 );
	set_clock( "after 2038", 2040, 7, 1 );
	try_set( "a billion nanoseconds", CLOCK_REALTIME, 1000000000 );
	try_set( "the monotonic clock", CLOCK_MONOTONIC, 0 );

	hChild = fork();
	if ( hChild == 0 )
	{
		if ( setuid( 1000 ) < 0 )
		{
			printf( "setuid: %s\n", strerror( errno ) );
			_exit( 1 );
		}
		try_set( "as a user", CLOCK_REALTIME, 0 );
		printf( "/dev/misc/rtc as a user: %s\n", ( open( "/dev/misc/rtc", O_RDONLY ) < 0 ) ? strerror( errno ) : "opened" );
		_exit( 0 );
	}
	waitpid( hChild, NULL, 0 );
	print_time( "end", time( NULL ) );
	return ( 0 );
}
