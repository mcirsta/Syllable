#ifndef _SYLLABLE_TYPES_H
#define _SYLLABLE_TYPES_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* The types of Syllable's own calls (<syllable/msgport.h>,
 * <syllable/areas.h>), with the names they have always had. */

#include <stdint.h>

typedef int status_t;		/* below zero: an error */
typedef int port_id;		/* a message port */
typedef int area_id;		/* an area of memory */
typedef int proc_id;		/* a process */
typedef int thread_id;		/* a thread: its id is Linux's thread id */
typedef int sem_id;		/* a semaphore of the old interface */
typedef int64_t bigtime_t;	/* a time in microseconds */
typedef uint32_t flags_t;

#define OS_NAME_LENGTH		64	/* of a port or an area, with its zero */
#define INFINITE_TIMEOUT	INT64_MAX

#endif
