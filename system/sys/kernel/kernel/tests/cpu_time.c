/* The processor time of a program that is busy goes on all the time, also
 * when no other one wants its processor: it was counted only when another
 * one got the processor, once a second at best, and so were the timers
 * ITIMER_VIRTUAL and ITIMER_PROF.
 */
#include <stdio.h>
#include <sys/resource.h>
#include <time.h>

#define RUN		4000		/* ms */
#define MAX_STANDSTILL	800

static long real_time( void )
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return sTime.tv_sec * 1000 + sTime.tv_nsec / 1000000;
}

static long cpu_time( void )
{
	struct rusage sUsage;

	getrusage( RUSAGE_SELF, &sUsage );
	return ( sUsage.ru_utime.tv_sec + sUsage.ru_stime.tv_sec ) * 1000
		+ ( sUsage.ru_utime.tv_usec + sUsage.ru_stime.tv_usec ) / 1000;
}

int main( void )
{
	long nStart = real_time();
	long nChanged = nStart;		/* when nLast was first seen */
	long nFirst = cpu_time();
	long nLast = nFirst;
	long nLongest = 0;
	long nNow;

	while ( ( nNow = real_time() ) - nStart < RUN )
	{
		long nTime = cpu_time();

		if ( nTime != nLast )
		{
			nLast = nTime;
			nChanged = nNow;
		}
		if ( nNow - nChanged > nLongest )
		{
			nLongest = nNow - nChanged;
		}
	}
	printf( "busy for %d ms: %ld counted, it stood still for %ld\n", RUN, nLast - nFirst, nLongest );
	printf( "counted all the time: %d\n", nLongest < MAX_STANDSTILL );
	return nLongest >= MAX_STANDSTILL;
}
