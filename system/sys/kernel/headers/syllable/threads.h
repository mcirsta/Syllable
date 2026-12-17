#ifndef _SYLLABLE_THREADS_H
#define _SYLLABLE_THREADS_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* What the kernel tells of a thread: a call of Syllable's own, which Linux
 * does not have. Threads are made with pthreads; their names and priorities
 * are set with Linux's calls (pthread_setname_np(), setpriority()). */

#ifdef __cplusplus
extern "C" {
#endif

#include <syllable/types.h>

enum {
	TS_INVALID,
	TS_RUN,
	TS_READY,
	TS_WAIT,
	TS_SLEEP,
	TS_STOPPED,
	TS_ZOMBIE
};

/* Syllable's priorities; setpriority() takes the nice value, -1/5 of one */
enum {
	IDLE_PRIORITY = -100,
	LOW_PRIORITY = -50,
	NORMAL_PRIORITY = 0,
	DISPLAY_PRIORITY = 50,
	URGENT_DISPLAY_PRIORITY = 100,
	REALTIME_PRIORITY = 150
};

typedef struct {
	thread_id ti_thread_id;
	proc_id ti_process_id;		/* Syllable's own number of the process */
	char ti_process_name[OS_NAME_LENGTH];
	char ti_thread_name[OS_NAME_LENGTH];
	int32_t ti_state;		/* TS_* */
	uint32_t ti_flags;
	sem_id ti_blocking_sema;
	int ti_priority;
	int ti_dynamic_pri;
	bigtime_t ti_sys_time;
	bigtime_t ti_user_time;
	bigtime_t ti_real_time;
	bigtime_t ti_quantum;
	void *ti_stack;
	uint32_t ti_stack_size;
	void *ti_kernel_stack;
	uint32_t ti_kernel_stack_size;
	uint32_t ti_waits;		/* how often it has gone to sleep */
	int ti_pid;			/* the process, as getpid() gives it */
} thread_info;

/* __id is a thread's id, as gettid() gives it; -1 is the first thread
 * of the system. */
#ifndef __KERNEL__
status_t get_thread_info(thread_id __id, thread_info *__info);
/* The thread after the one that ti_thread_id names, 0 at the start: 1, or
 * 0 when there is none. */
status_t get_next_thread_info(thread_info *__info);
#endif

#ifdef __cplusplus
}
#endif

#endif
