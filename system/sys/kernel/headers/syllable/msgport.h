#ifndef _SYLLABLE_MSGPORT_H
#define _SYLLABLE_MSGPORT_H
/* One of the kernel's headers for programs (kernel/headers): the types and
 * constants are the kernel's own, said once, for the kernel and the C library
 * both; the functions are the C library's (musl, src/syllable), so the kernel
 * does not see them. */

/* Message ports: Syllable's own calls, which Linux does not have. A port
 * is a queue of messages, each a code and some bytes, that any thread may
 * send to and its owner reads. The application server and the programs of
 * the desktop talk through them. Like every call in the C library, they
 * return -1 and set errno when they fail. */

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <syllable/types.h>

#define DEFAULT_PORT_SIZE	15	/* messages a port holds */
#define MSG_PORT_PUBLIC		(1 << 1)

/* When the last thread of a process has ended, the kernel sends this to
 * the application server's port, with the code -1. */
typedef struct {
	thread_id hThread;	/* the process, as getpid() gives it */
} DR_ThreadDied_s;

typedef struct {
	port_id pi_port_id;
	uint32_t pi_flags;
	int pi_max_count;
	int pi_cur_count;
	proc_id pi_owner;	/* as getpid() gives it */
	char pi_name[OS_NAME_LENGTH];
} port_info;

#ifndef __KERNEL__
port_id create_port(const char *const __name, int __max_count);
status_t delete_port(port_id __port);
status_t get_port_info(port_id __port, port_info *__info);
status_t get_next_port_info(port_info *__info);
#endif

/* A send waits while the port is full, a get while it is empty. */
#ifndef __KERNEL__
status_t send_msg(port_id __port, uint32_t __code, const void *__buf, int __size);
status_t get_msg(port_id __port, uint32_t *__code, void *__buf, int __size);
#endif
/* The same, waiting at most __timeout microseconds (errno ETIME) */
#ifndef __KERNEL__
status_t send_msg_x(port_id __port, uint32_t __code, const void *__buf, int __size, bigtime_t __timeout);
status_t get_msg_x(port_id __port, uint32_t *__code, void *__buf, int __size, bigtime_t __timeout);
status_t raw_send_msg_x(port_id __port, uint32_t __code, const void *__buf, int __size, const bigtime_t *__timeout);
status_t raw_get_msg_x(port_id __port, uint32_t *__code, void *__buf, int __size, const bigtime_t *__timeout);
#endif
/* The size of the next message, waiting for one */
#ifndef __KERNEL__
size_t get_msg_size(port_id __port);
#endif

/* A public port can be found by its name. */
#ifndef __KERNEL__
status_t make_port_public(port_id __port);
status_t make_port_private(port_id __port);
port_id find_port(const char *__name);

int set_app_server_port(port_id __port);
port_id get_app_server_port(void);
#endif

#ifdef __cplusplus
}
#endif

#endif
