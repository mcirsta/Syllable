/*  libatheos.so - the highlevel API library for AtheOS
 *  Copyright (C) 1999 - 2001 Kurt Skauen
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public
 *  License along with this library; if not, write to the Free
 *  Software Foundation, Inc., 59 Temple Place - Suite 330, Boston,
 *  MA 02111-1307, USA
 */

#ifndef __F_ATHEOS_LOCKER_H__
#define __F_ATHEOS_LOCKER_H__

#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <syllable/types.h>

namespace os
{
#if 0 // Fool Emacs auto-indent
}
#endif

/**
 * \ingroup util
 * \par Description:
 *	A recursive mutex: the thread that holds it can lock it again, and
 *	holds it until it unlocks it as many times. A pthread mutex.
 *	Lock() and Unlock() return 0, or -1 with errno set.
 * \sa
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

class Locker
{
public:
    /* Every Locker is recursive, as it always was; the name and
     * bInterruptible are kept for the callers and not used. */
    Locker( const char* pzName, bool bRecursive = true, bool bInterruptible = false )
    {
	pthread_mutexattr_t sAttr;
	pthread_mutexattr_init( &sAttr );
	pthread_mutexattr_settype( &sAttr, PTHREAD_MUTEX_RECURSIVE );
	pthread_mutex_init( &m_sMutex, &sAttr );
	pthread_mutexattr_destroy( &sAttr );
	m_nOwner = -1;
	m_nNestCount = 0;
    }
    /* Its owner may delete it without unlocking it, as a looper that ends
     * itself does. The C library has a list of the mutexes that a thread
     * holds, which must not keep this one. */
    ~Locker()
    {
	while ( IsLocked() ) {
	    Unlock();
	}
	pthread_mutex_destroy( &m_sMutex );
    }
    inline int    Lock() const;
    inline int    Lock( bigtime_t nTimeout ) const;
    inline int    Unlock() const;
    int		GetLockCount() const { return( m_nNestCount ); }
    thread_id	GetOwner() const { return( m_nOwner ); }
    inline bool 	IsLocked() const;
private:
    Locker( const Locker& );
    Locker& operator=(const Locker&);
    inline int	_Locked( int nError ) const;
    mutable pthread_mutex_t m_sMutex;
    mutable thread_id m_nOwner;
    mutable int	      m_nNestCount;
};

/**
 * \ingroup util
 * \par Description:
 *
 * \sa
 * \author	Kurt Skauen (kurt@atheos.cx)
 *****************************************************************************/

class AutoLocker
{
public:
    AutoLocker( Locker* pcMutex ) { m_pcMutex = pcMutex; pcMutex->Lock(); }
    ~AutoLocker() { m_pcMutex->Unlock(); }
private:
    Locker* m_pcMutex;
};

int Locker::_Locked( int nError ) const
{
    if ( nError != 0 ) {
	errno = nError;
	return( -1 );
    }
    m_nOwner = gettid();
    m_nNestCount++;
    return( 0 );
}

int Locker::Lock() const
{
    return( _Locked( pthread_mutex_lock( &m_sMutex ) ) );
}

/* nTimeout is in microseconds from now; it fails with ETIMEDOUT. */
int Locker::Lock( bigtime_t nTimeout ) const
{
    if ( nTimeout == INFINITE_TIMEOUT ) {
	return( Lock() );
    }
    struct timespec sEnd;
    clock_gettime( CLOCK_REALTIME, &sEnd );
    sEnd.tv_sec += nTimeout / 1000000;
    sEnd.tv_nsec += ( nTimeout % 1000000 ) * 1000;
    if ( sEnd.tv_nsec >= 1000000000 ) {
	sEnd.tv_sec++;
	sEnd.tv_nsec -= 1000000000;
    }
    return( _Locked( pthread_mutex_timedlock( &m_sMutex, &sEnd ) ) );
}

int Locker::Unlock() const
{
    if ( m_nOwner != gettid() ) {
	errno = EPERM;
	return( -1 );
    }
    if ( --m_nNestCount == 0 ) {
	m_nOwner = -1;
    }
    int nError = pthread_mutex_unlock( &m_sMutex );
    if ( nError != 0 ) {
	errno = nError;
	return( -1 );
    }
    return( 0 );
}

inline bool Locker::IsLocked() const
{
    return( m_nNestCount > 0 && m_nOwner == gettid() );
}

/**
 * \ingroup util
 * \par Description:
 *	A gate: any number of threads pass it together (Lock()), but none
 *	while one has closed it (Close()). A pthread read-write lock. The
 *	name and the flags are kept for the callers and not used.
 *	Each returns 0, or -1 with errno set.
 *****************************************************************************/

class Gate
{
public:
    Gate( const char* pzName, bool bRecursive = true, bool bInterruptible = false ) { pthread_rwlock_init( &m_sLock, NULL ); }
    ~Gate() { pthread_rwlock_destroy( &m_sLock ); }
    int Lock() const       { return( _Result( pthread_rwlock_rdlock( &m_sLock ) ) ); }
    int Unlock() const     { return( _Result( pthread_rwlock_unlock( &m_sLock ) ) ); }

    int Close() const     { return( _Result( pthread_rwlock_wrlock( &m_sLock ) ) ); }
    int Open() const      { return( _Result( pthread_rwlock_unlock( &m_sLock ) ) ); }

private:
    Gate( const Gate& );
    Gate& operator=(const Gate&);
    static int _Result( int nError ) { if ( nError != 0 ) { errno = nError; return( -1 ); } return( 0 ); }
    mutable pthread_rwlock_t m_sLock;
};

} // end of namespace

#endif // __F_ATHEOS_LOCKER_H__
