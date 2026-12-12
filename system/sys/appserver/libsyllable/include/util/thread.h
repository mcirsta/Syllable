/*  thread.h - C++ wrapper for Syllable threads
 *  Copyright (C) 2002 Henrik Isaksson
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
 
#ifndef __F_UTIL_THREAD_H__
#define __F_UTIL_THREAD_H__

#include <string>
#include <pthread.h>
#include <semaphore.h>
#include <syllable/types.h>
#include <syllable/threads.h>
#include <util/exceptions.h>

namespace os {
#if 0
} // Fool Emacs autoindent
#endif

/** Thread class
 * \ingroup util
 * \par Description:
 *	This class is a wrapper class for pthreads, meant to simplify
 *	the use of threads.
 * \par
 *	To use it, you create a subclass of Thread, and override the Run()
 *	method with the code you want to run in the thread. Then simply
 *	instansiate your new class, and call Start() on it.
 * \par Example:
 * \code
 * #include <util/thread.h>
 * #include <stdio.h>	// printf()
 * #include <unistd.h>	// sleep()
 * #include <atomic>
 *
 * using namespace os;
 *
 * class MyThread : public Thread {
 *	public:
 *	MyThread() : Thread( "MyThread" ), m_bQuit( false ) {}
 *
 *	int32_t Run() {
 *		for( int i = 0; i < 10000 && !m_bQuit; i++ ) {
 *			Delay( 1000000 );
 *			printf( "In the loop: %d\n", i );
 *		}
 *		return 0;
 *	}
 *	std::atomic<bool> m_bQuit;
 * };
 *
 * int main(void)
 * {
 *	MyThread thread;
 *	thread.Start();
 *	printf( "The thread is running now!\n");
 *	sleep( 10 );	// Let it run for 10 secs
 *	thread.m_bQuit = true;	// a thread ends when its Run() returns
 *	thread.WaitFor();
 *	return 0;
 * }
 * \endcode
 *
 * \sa Run(), Start(), WaitFor()
 * \author	Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
class Thread
{
    private: // Unimplemented (can't copy a thread)
    Thread( const Thread& );
    Thread& operator=( const Thread& );

    public:
    Thread( const char *pzName, int nPriority = NORMAL_PRIORITY, int nStackSize = 0 );
    virtual ~Thread();

    void		Start();

    void		WaitFor();

    void		Initialize( const char *pzName, int nPriority = NORMAL_PRIORITY, int nStackSize = 0 ) ;

    void		SetPriority( int nPriority = IDLE_PRIORITY );
    int			GetPriority();
    
    thread_id		GetThreadId();
    proc_id		GetProcessId();

    /** Thread code
     * \par	Description:
     *		The code that is executed by the thread. This method must be
     *		overridden and implemented in a subclass.
     * \author Henrik Isaksson (henrik@boing.nu)
     *****************************************************************************/
    virtual int32_t	Run( void ) = 0;

    protected:
    void		Delay( uint32_t nMicros );

    private:
    static void*	_Entry( void* pvoid );
    thread_id		m_iThread;	/* gettid() of the thread */
    pthread_t		m_hThread;
    sem_t		m_sStarted;
    bool		m_bRunning;	/* started and not waited for */
    std::string		m_cName;
    int			m_nPriority;
    int			m_nStackSize;
};

typedef errno_exception ThreadException;

#define EINVALIDTHREAD	0

} // end of namespace

#endif // __F_UTIL_THREAD_H__


