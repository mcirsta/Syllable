#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

#include <syllable/threads.h>
#include <util/thread.h>

using namespace os;

/* Syllable's priority is the nice value times -5. A nice value below 0
 * needs the super user. */
static int nice_value( int nPriority )
{
	return ( -nPriority / 5 );
}

void *Thread::_Entry( void *pvoid )
{
	Thread *pThis = ( Thread * ) pvoid;
	char zName[16];

	/* Linux takes 15 bytes of a thread's name */
	strncpy( zName, pThis->m_cName.c_str(), sizeof( zName ) - 1 );
	zName[sizeof( zName ) - 1] = '\0';
	pthread_setname_np( pthread_self(), zName );
	setpriority( PRIO_PROCESS, 0, nice_value( pThis->m_nPriority ) );
	pThis->m_iThread = gettid();
	sem_post( &pThis->m_sStarted );

	return ( ( void * )( intptr_t )pThis->Run() );
}

/** Constructor
 * \par		Description:
 *		Create a new thread.
 * \param	pzName Name of the thread.
 * \param	nPriority Thread priority (IDLE_PRIORITY, LOW_PRIORITY,
 *		NORMAL_PRIORITY, DISPLAY_PRIORITY, URGENT_DISPLAY_PRIORITY or
 *		REALTIME_PRIORITY).
 * \param	nStackSize Size of the stack, or 0 for the C library's.
 * \note	The thread does not run until Start() is called.
 * \sa Start()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
Thread::Thread( const char *pzName, int nPriority, int nStackSize )
{
	m_iThread = -1;
	m_bRunning = false;
	Initialize( pzName, nPriority, nStackSize );
}

/** Destructor
 * \par		Description:
 *		Ends the thread with Terminate(), if it runs.
 * \sa Terminate()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
Thread::~Thread( void )
{
	Terminate();
}

/** Begin execution
 * \par	Description:
 *	Starts the thread: Run() is called in it. A thread that runs, or ran
 *	and was not waited for, is not started again.
 * \sa WaitFor(), Terminate(), Initialize()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::Start( void )
{
	pthread_attr_t sAttr;
	int nError;

	if( m_bRunning )
		return;
	pthread_attr_init( &sAttr );
	if( m_nStackSize > 0 )
		pthread_attr_setstacksize( &sAttr, m_nStackSize );
	sem_init( &m_sStarted, 0, 0 );
	nError = pthread_create( &m_hThread, &sAttr, _Entry, this );
	pthread_attr_destroy( &sAttr );
	if( nError != 0 )
	{
		sem_destroy( &m_sStarted );
		throw ThreadException ( "pthread_create() failed", nError );
	}
	/* _Entry() sets m_iThread */
	while( sem_wait( &m_sStarted ) < 0 && errno == EINTR )
		;
	sem_destroy( &m_sStarted );
	m_bRunning = true;
}

/** Wait for thread to finish
 * \par	Description:
 *	Waits until Run() returns.
 * \sa Start(), Terminate()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::WaitFor( void )
{
	if( m_bRunning )
	{
		pthread_join( m_hThread, NULL );
		m_bRunning = false;
		m_iThread = -1;
	}
}

/** Terminate the thread
 * \par	Description:
 *	Cancels the thread, which ends at its next cancellation point, such as
 *	Delay(), a sleep or a read, and waits for it. Destructors of objects
 *	on its stack are not called.
 * \sa Start(), WaitFor()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::Terminate( void )
{
	if( m_bRunning )
	{
		pthread_cancel( m_hThread );
		WaitFor();
	}
}

/** Reinitialize thread
 * \par	Description:
 *	Ends the thread with Terminate() if it runs, and sets the name,
 *	priority and stack size for the next Start().
 * \param	pzName Name of the thread.
 * \param	nPriority Thread priority.
 * \param	nStackSize Size of the stack, or 0 for the C library's.
 * \sa Start()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::Initialize( const char *pzName, int nPriority, int nStackSize )
{
	Terminate();
	m_cName = pzName;
	m_nPriority = nPriority;
	m_nStackSize = nStackSize;
}

/** Delay execution
 * \par	Description:
 *	Puts the thread to sleep for a number of microseconds. A cancellation
 *	point.
 * \param	nMicros Delay in microseconds.
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::Delay( uint32_t nMicros )
{
	struct timespec sTime;

	sTime.tv_sec = nMicros / 1000000;
	sTime.tv_nsec = ( nMicros % 1000000 ) * 1000;
	nanosleep( &sTime, NULL );
}

/** Set thread priority
 * \par	Description:
 *	Changes the thread's priority. A priority above NORMAL_PRIORITY needs
 *	the super user.
 * \param	nPriority New priority.
 * \sa GetPriority()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
void Thread::SetPriority( int nPriority )
{
	m_nPriority = nPriority;
	if( m_bRunning )
		setpriority( PRIO_PROCESS, m_iThread, nice_value( nPriority ) );
}

/** Get thread priority
 * \par	Description:
 *	Returns the thread's priority.
 * \sa SetPriority()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
int Thread::GetPriority()
{
	thread_info sTI;

	if( !m_bRunning || get_thread_info( m_iThread, &sTI ) < 0 )
		return m_nPriority;
	return sTI.ti_priority;
}

/** Get thread ID
 * \par	Description:
 *	Returns the thread's id, as gettid() gives it, or -1 if it does not
 *	run.
 * \sa GetProcessId()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
thread_id Thread::GetThreadId()
{
	return m_iThread;
}

/** Get process ID
 * \par	Description:
 *	Returns the ID of the process the thread belongs to: this one.
 * \sa GetThreadId()
 * \author Henrik Isaksson (henrik@boing.nu)
 *****************************************************************************/
proc_id Thread::GetProcessId()
{
	if( m_iThread < 0 )
		return -1;
	return getpid();
}
