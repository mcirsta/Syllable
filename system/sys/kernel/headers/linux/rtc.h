/*
 * Our own kernel headers: what programs written for Linux include as
 * <linux/...>. A header is here only when the kernel has what it names,
 * and holds only that. The set grows with the kernel.
 *
 * The battery-backed clock, /dev/misc/rtc. Of Linux's calls for it, the
 * driver answers two: read the clock and set it, in UTC. Its alarms and
 * interrupts are not there.
 */
#ifndef _LINUX_RTC_H
#define _LINUX_RTC_H

struct rtc_time
{
	int tm_sec;
	int tm_min;
	int tm_hour;
	int tm_mday;
	int tm_mon;	/* 0 to 11 */
	int tm_year;	/* since 1900 */
	int tm_wday;	/* not used */
	int tm_yday;	/* not used */
	int tm_isdst;	/* not used */
};

#define RTC_RD_TIME	0x80247009	/* _IOR( 'p', 0x09, struct rtc_time ) */
#define RTC_SET_TIME	0x4024700a	/* _IOW( 'p', 0x0a, struct rtc_time ) */

#endif
