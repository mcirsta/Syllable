/*
 * rtc: the battery-backed clock of the PC, an MC146818 or what copies it,
 * as /dev/misc/rtc. It answers two of Linux's calls for /dev/rtc:
 * RTC_RD_TIME reads the clock and RTC_SET_TIME sets it. The clock holds the
 * time in UTC, which the kernel reads at its start (get_cmos_time()).
 * Like that reading and like Linux on the PC, the numbers are taken as BCD
 * and the hours as 24, with the years 1970 to 2069.
 */
#include <kernel/types.h>
#include <kernel/areas.h>
#include <kernel/device.h>
#include <kernel/isa_io.h>
#include <kernel/spinlock.h>
#include <kernel/pgroups.h>
#include <kernel/time.h>
#include <posix/errno.h>
#include <linux/rtc.h>

enum
{
	RTC_SECONDS = 0,
	RTC_MINUTES = 2,
	RTC_HOURS = 4,
	RTC_DAY_OF_MONTH = 7,
	RTC_MONTH = 8,
	RTC_YEAR = 9,
	RTC_FREQ_SELECT = 10,
	RTC_CONTROL = 11
};
#define RTC_UIP		0x80	/* in RTC_FREQ_SELECT: the clock is updating */
#define RTC_DIV_RESET2	0x70	/* in RTC_FREQ_SELECT: its divider stopped */
#define RTC_SET		0x80	/* in RTC_CONTROL: no updates */

/* The registers are chosen by a write to one port and read at the next, so
   nothing may come in between. */
static SpinLock_s g_sLock = INIT_SPIN_LOCK( "rtc" );
static int g_nNode = -1;

static uint8 rtc_read( uint8 nRegister )
{
	outb_p( nRegister, 0x70 );
	return ( inb_p( 0x71 ) );
}

static void rtc_write( uint8 nRegister, uint8 nValue )
{
	outb_p( nRegister, 0x70 );
	outb_p( nValue, 0x71 );
}

static int from_bcd( uint8 nValue )
{
	return ( ( nValue >> 4 ) * 10 + ( nValue & 0x0f ) );
}

static uint8 to_bcd( int nValue )
{
	return ( ( ( nValue / 10 ) << 4 ) | ( nValue % 10 ) );
}

/* The clock may not be read while it updates, which it does once a second
   for 2 ms at most; one that seems to update for a second is broken or not
   there. */
static int rtc_get( struct rtc_time *psTime )
{
	uint32 nFlags;
	uint8 nSeconds;
	int nTries;

	for ( nTries = 0;; ++nTries )
	{
		if ( nTries == 1000 )
		{
			return ( -EIO );
		}
		nFlags = spinlock_disable( &g_sLock );
		if ( ( rtc_read( RTC_FREQ_SELECT ) & RTC_UIP ) == 0 )
		{
			nSeconds = rtc_read( RTC_SECONDS );
			psTime->tm_min = from_bcd( rtc_read( RTC_MINUTES ) );
			psTime->tm_hour = from_bcd( rtc_read( RTC_HOURS ) );
			psTime->tm_mday = from_bcd( rtc_read( RTC_DAY_OF_MONTH ) );
			psTime->tm_mon = from_bcd( rtc_read( RTC_MONTH ) ) - 1;
			psTime->tm_year = from_bcd( rtc_read( RTC_YEAR ) );
			/* the same second: no update came in between */
			if ( ( rtc_read( RTC_FREQ_SELECT ) & RTC_UIP ) == 0 && rtc_read( RTC_SECONDS ) == nSeconds )
			{
				spinunlock_enable( &g_sLock, nFlags );
				break;
			}
		}
		spinunlock_enable( &g_sLock, nFlags );
		snooze( 1000 );
	}
	psTime->tm_sec = from_bcd( nSeconds );
	if ( psTime->tm_year < 70 )
	{
		psTime->tm_year += 100;
	}
	psTime->tm_wday = 0;
	psTime->tm_yday = 0;
	psTime->tm_isdst = 0;
	return ( 0 );
}

static bool is_leap_year( int nYear )
{
	return ( ( nYear % 4 == 0 && nYear % 100 != 0 ) || nYear % 400 == 0 );
}

static int rtc_set( const struct rtc_time *psTime )
{
	static const int anDays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	uint32 nFlags;
	uint8 nControl;
	uint8 nFrequency;
	int nDays;

	if ( psTime->tm_year < 70 || psTime->tm_year > 169 || psTime->tm_mon < 0 || psTime->tm_mon > 11 )
	{
		return ( -EINVAL );
	}
	nDays = anDays[psTime->tm_mon] + ( psTime->tm_mon == 1 && is_leap_year( psTime->tm_year + 1900 ) );
	if ( psTime->tm_mday < 1 || psTime->tm_mday > nDays || psTime->tm_hour < 0 || psTime->tm_hour > 23 ||
	     psTime->tm_min < 0 || psTime->tm_min > 59 || psTime->tm_sec < 0 || psTime->tm_sec > 59 )
	{
		return ( -EINVAL );
	}
	/* stopped while it is set, as Linux does it */
	nFlags = spinlock_disable( &g_sLock );
	nControl = rtc_read( RTC_CONTROL );
	rtc_write( RTC_CONTROL, nControl | RTC_SET );
	nFrequency = rtc_read( RTC_FREQ_SELECT );
	rtc_write( RTC_FREQ_SELECT, nFrequency | RTC_DIV_RESET2 );
	rtc_write( RTC_YEAR, to_bcd( psTime->tm_year % 100 ) );
	rtc_write( RTC_MONTH, to_bcd( psTime->tm_mon + 1 ) );
	rtc_write( RTC_DAY_OF_MONTH, to_bcd( psTime->tm_mday ) );
	rtc_write( RTC_HOURS, to_bcd( psTime->tm_hour ) );
	rtc_write( RTC_MINUTES, to_bcd( psTime->tm_min ) );
	rtc_write( RTC_SECONDS, to_bcd( psTime->tm_sec ) );
	rtc_write( RTC_CONTROL, nControl & ~RTC_SET );
	rtc_write( RTC_FREQ_SELECT, nFrequency );
	spinunlock_enable( &g_sLock, nFlags );
	return ( 0 );
}

static status_t rtc_open( void *pNode, uint32 nFlags, void **ppCookie )
{
	return ( 0 );
}

static status_t rtc_close( void *pNode, void *pCookie )
{
	return ( 0 );
}

static status_t rtc_ioctl( void *pNode, void *pCookie, uint32 nCommand, void *pArgs, bool bFromKernel )
{
	struct rtc_time sTime;

	if ( bFromKernel )
	{
		return ( -EINVAL );
	}
	switch ( nCommand )
	{
	case RTC_RD_TIME:
		if ( rtc_get( &sTime ) < 0 )
		{
			return ( -EIO );
		}
		return ( ( memcpy_to_user( pArgs, &sTime, sizeof( sTime ) ) < 0 ) ? -EFAULT : 0 );
	case RTC_SET_TIME:
		/* as Linux asks for the right to set the time, whoever opened it */
		if ( geteuid() != 0 )
		{
			return ( -EPERM );
		}
		if ( memcpy_from_user( &sTime, pArgs, sizeof( sTime ) ) < 0 )
		{
			return ( -EFAULT );
		}
		return ( rtc_set( &sTime ) );
	default:
		return ( -ENOTTY );
	}
}

static DeviceOperations_s g_sOperations = {
	rtc_open,
	rtc_close,
	rtc_ioctl,
	NULL,	/* read */
	NULL	/* write */
};

status_t device_init( int nDeviceID )
{
	g_nNode = create_device_node( nDeviceID, -1, "misc/rtc", &g_sOperations, NULL );
	return ( ( g_nNode < 0 ) ? g_nNode : 0 );
}

status_t device_uninit( int nDeviceID )
{
	delete_device_node( g_nNode );
	return ( 0 );
}
