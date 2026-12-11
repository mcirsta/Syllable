/*
 *  BSD names for a driver ported from NetBSD or OpenBSD.
 *
 *  Each name here is one line that maps to a Syllable call with the same
 *  meaning, or a macro without any state of its own. A name is added when
 *  a driver that is being ported needs it. What needs logic or state of
 *  its own is a Syllable service with a Syllable name (<kernel/dma_map.h>,
 *  <kernel/deferred.h>) or is rewritten in the driver. No other Syllable
 *  code includes this file.
 *
 *  Only for a little-endian machine: the byte order names do nothing.
 */

#ifndef __F_KERNEL_BSD_COMPAT_H__
#define __F_KERNEL_BSD_COMPAT_H__

#include <kernel/types.h>
#include <kernel/kdebug.h>
#include <kernel/malloc.h>
#include <kernel/areas.h>
#include <kernel/semaphore.h>
#include <kernel/udelay.h>
#include <posix/errno.h>
#include <macros.h>

/* Types */

typedef unsigned int	u_int;
typedef uint32		bus_size_t;
typedef uint64		bus_addr_t;

/* Bits */

#define NBBY		8
#define __BIT( n )	( ( uint64 )( n ) >= 64 ? 0 : ( uint64 )1 << ( ( n ) & 63 ) )
#define __BITS( m, n )	( ( __BIT( ( ( m ) > ( n ) ? ( m ) : ( n ) ) + 1 ) - 1 ) ^ ( __BIT( ( m ) < ( n ) ? ( m ) : ( n ) ) - 1 ) )
#define __LOWEST_SET_BIT( mask )	( ( ( ( mask ) - 1 ) & ( mask ) ) ^ ( mask ) )
#define __SHIFTOUT( x, mask )	( ( ( x ) & ( mask ) ) / __LOWEST_SET_BIT( mask ) )
#define __SHIFTIN( x, mask )	( ( x ) * __LOWEST_SET_BIT( mask ) )
#define ISSET( x, bits )	( ( x ) & ( bits ) )
#define __arraycount( a )	( sizeof( a ) / sizeof( ( a )[0] ) )
#define howmany( x, y )		( ( ( x ) + ( ( y ) - 1 ) ) / ( y ) )
#define roundup2( x, m )	( ( ( x ) + ( m ) - 1 ) & ~( ( m ) - 1 ) )
#define __aligned( n )		__attribute__(( aligned( n ) ))
#define __packed			__attribute__(( packed ))
#define __unused			__attribute__(( unused ))
#define __predict_false( x )	__builtin_expect( ( x ) != 0, 0 )
#define ffs( x )		__builtin_ffs( x )
#ifndef MAX
#define MAX( a, b )		( ( a ) > ( b ) ? ( a ) : ( b ) )
#endif

/* Byte order */

#define htole32( x )	( ( uint32 )( x ) )
#define htole64( x )	( ( uint64 )( x ) )
#define le32toh( x )	( ( uint32 )( x ) )
#define le64toh( x )	( ( uint64 )( x ) )

/* Device registers that are mapped into memory. The handle is the address
   they are mapped at; the tag is not used. */

typedef int		bus_space_tag_t;
typedef uint8*		bus_space_handle_t;

#define bus_space_read_1( t, h, o )	( *( volatile uint8 * )( ( h ) + ( o ) ) )
#define bus_space_read_2( t, h, o )	( *( volatile uint16 * )( ( h ) + ( o ) ) )
#define bus_space_read_4( t, h, o )	( *( volatile uint32 * )( ( h ) + ( o ) ) )
#define bus_space_write_1( t, h, o, v )	( *( volatile uint8 * )( ( h ) + ( o ) ) = ( v ) )
#define bus_space_write_4( t, h, o, v )	( *( volatile uint32 * )( ( h ) + ( o ) ) = ( v ) )
#define bus_space_subregion( t, h, o, size, ph )	( ( void )( size ), *( ph ) = ( h ) + ( o ), 0 )

/* Memory */

#define KM_SLEEP		0
#define kmem_zalloc( size, f )	kmalloc( ( size ), MEMF_KERNEL | MEMF_CLEAR )
#define kmem_free( p, size )	kfree( p )

/* Checks and messages. The device a message is about is not printed. */

#define KASSERT( x )			kassertw( x )
#define KASSERTMSG( x, ... )		kassertw( x )
#define aprint_error_dev( dev, ... )	printk( __VA_ARGS__ )
#define aprint_normal_dev( dev, ... )	printk( __VA_ARGS__ )
#define aprint_verbose_dev( dev, ... )	kerndbg( KERN_DEBUG, __VA_ARGS__ )
#define aprint_debug_dev( dev, ... )	kerndbg( KERN_DEBUG, __VA_ARGS__ )

/* Waiting */

#define DELAY( us )		udelay( us )

/* A lock that a thread may sleep with (a kmutex_t made at IPL_NONE or at a
   soft interrupt level). One made at an interrupt level is a spinlock in
   NetBSD under the same name: the driver uses a SpinLock_s for it. */

typedef sem_id		kmutex_t;

#define mutex_init( m, type, ipl )	( *( m ) = create_semaphore( "bsd_mutex", 1, 0 ) )
#define mutex_destroy( m )		delete_semaphore( *( m ) )
#define mutex_enter( m )		LOCK( *( m ) )
#define mutex_exit( m )			UNLOCK( *( m ) )
#define mutex_owned( m )		is_semaphore_locked( *( m ) )	/* by anyone, not only by the caller */

/* A condition to wait for with such a lock held. The time is in
   microseconds, not in ticks. As in NetBSD, a signal does not end the
   wait. */

typedef sem_id		kcondvar_t;

#define cv_init( c, name )		( *( c ) = create_semaphore( name, 0, 0 ) )
#define cv_destroy( c )			delete_semaphore( *( c ) )
#define cv_signal( c )			wakeup_sem( *( c ), false )
#define cv_broadcast( c )		wakeup_sem( *( c ), true )
#define cv_wait( c, m )			( unlock_and_suspend_ex( *( c ), *( m ), SEM_NOSIG, INFINITE_TIMEOUT ), LOCK( *( m ) ) )
#define cv_timedwait( c, m, time )	( unlock_and_suspend_ex( *( c ), *( m ), SEM_NOSIG, ( time ) ) == -ETIME ? ( LOCK( *( m ) ), EWOULDBLOCK ) : ( LOCK( *( m ) ), 0 ) )

#endif	/* __F_KERNEL_BSD_COMPAT_H__ */
