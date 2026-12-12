/* libsyllable's own: starting a thread nobody waits for */
#ifndef __F_STORAGE_DETACHED_THREAD_H__
#define __F_STORAGE_DETACHED_THREAD_H__

#include <pthread.h>

/* Runs pfEntry( pData ) in a new thread, which ends by itself. Returns 0,
 * or the error of pthread_create(). */
static inline int start_detached_thread( void *( *pfEntry )( void * ), void *pData )
{
	pthread_attr_t sAttr;
	pthread_t hThread;
	int nError;

	pthread_attr_init( &sAttr );
	pthread_attr_setdetachstate( &sAttr, PTHREAD_CREATE_DETACHED );
	nError = pthread_create( &hThread, &sAttr, pfEntry, pData );
	pthread_attr_destroy( &sAttr );
	return ( nError );
}

#endif
