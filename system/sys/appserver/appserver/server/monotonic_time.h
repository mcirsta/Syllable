/* The application server's own: the time that only goes forward, as
 * libsyllable has it */
#ifndef __F_APPSERVER_MONOTONIC_TIME_H__
#define __F_APPSERVER_MONOTONIC_TIME_H__

#include <time.h>
#include <syllable/types.h>

/* Microseconds since the system started, as get_system_time() gave them. */
static inline bigtime_t monotonic_time()
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return ( bigtime_t( sTime.tv_sec ) * 1000000 + sTime.tv_nsec / 1000 );
}

#endif
