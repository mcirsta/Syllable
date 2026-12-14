/* The application server's threads: detached POSIX threads, each with a
 * name and one of Syllable's priorities (<syllable/threads.h>), which is
 * the nice value times -5, as libsyllable's threads have them. */
#ifndef __F_APPSERVER_THREAD_H__
#define __F_APPSERVER_THREAD_H__

#include <syllable/threads.h>

/* Runs pfEntry( pData ) in a thread of its own. Returns 0, or -1 if the
 * thread could not be started. */
int start_thread( const char *pzName, int nPriority, void ( *pfEntry )( void * ), void *pData );

/* Names the calling thread; Linux keeps the first 15 bytes. */
void name_thread( const char *pzName );

#endif
