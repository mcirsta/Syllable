/*
 *  The Syllable kernel
 *  Work that an interrupt handler leaves for a thread
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this program; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#ifndef __F_KERNEL_DEFERRED_H__
#define __F_KERNEL_DEFERRED_H__

#include <kernel/types.h>

/*
 * An interrupt handler cannot wait for a semaphore. What needs one is left
 * for a thread: the handler schedules a piece of work, and the kernel's one
 * thread for this runs the work's function soon after, with interrupts on.
 *
 * All drivers share that thread, and it runs one function at a time. A
 * function must therefore be short. It may wait for a lock that is held
 * briefly; it may not wait for a device or for a time to pass.
 */

typedef void deferred_function( void* pData );
typedef struct DeferredWork DeferredWork_s;

DeferredWork_s*	create_deferred_work( deferred_function* pfFunction, void* pData );
void		schedule_deferred_work( DeferredWork_s* psWork );
void		delete_deferred_work( DeferredWork_s* psWork );

#endif	/* __F_KERNEL_DEFERRED_H__ */
