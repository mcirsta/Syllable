/*
 * The test of libsyllable's util/ and storage/ (libsyllable_test): messages,
 * a looper with its timer and without polling, files, attributes, links, directories, a node
 * monitor, threads and the program's own file. Nothing here needs the
 * application server.
 */
#include <atomic>
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>
#include <vector>

#include <syllable/threads.h>

#include <storage/directory.h>
#include <storage/file.h>
#include <storage/nodemonitor.h>
#include <storage/symlink.h>
#include <util/image.h>
#include <util/looper.h>
#include <util/message.h>
#include <util/thread.h>

static sem_t g_sEvent;

/* Waits for the looper to tell that it handled something. */
static void wait_event( const char *pzWhat )
{
	struct timespec sEnd;

	clock_gettime( CLOCK_REALTIME, &sEnd );
	sEnd.tv_sec += 5;
	while( sem_timedwait( &g_sEvent, &sEnd ) < 0 )
	{
		if( errno != EINTR )
		{
			printf( "%s: timed out\n", pzWhat );
			return;
		}
	}
}

class TestLooper : public os::Looper
{
public:
	TestLooper() : os::Looper( "test_looper" ) {}

	void HandleMessage( os::Message *pcMsg )
	{
		int32_t nValue = 0;
		const char *pzName = "";

		switch( pcMsg->GetCode() )
		{
		case 1:
			pcMsg->FindInt32( "value", &nValue );
			printf( "message: %d, in the looper's thread %d\n", (int)nValue, gettid() == GetThread() );
			sem_post( &g_sEvent );
			break;
		case M_NODE_MONITOR:
			pcMsg->FindInt32( "event", &nValue );
			pcMsg->FindString( "name", &pzName );
			printf( "node monitor: event %d, name %s\n", (int)nValue, pzName );
			sem_post( &g_sEvent );
			break;
		default:
			os::Looper::HandleMessage( pcMsg );
		}
	}

	void TimerTick( int nID )
	{
		printf( "timer %d\n", nID );
		sem_post( &g_sEvent );
	}
};

class Sleeper : public os::Thread
{
public:
	Sleeper() : os::Thread( "sleeper" ), m_bQuit( false ) {}
	int32_t Run()
	{
		while( !m_bQuit )
		{
			Delay( 100000 );
		}
		return 0;
	}
	std::atomic<bool> m_bQuit;
};

class Adder : public os::Thread
{
public:
	Adder() : os::Thread( "adder" ), m_nSum( 0 ) {}
	int32_t Run()
	{
		for( int i = 1; i <= 10; i++ )
		{
			m_nSum += i;
		}
		return 0;
	}
	int m_nSum;
};

/* A looper that is still ending when the program has run its exit handlers,
 * as one is that got M_QUIT just before main() returned. */
static sem_t g_sExiting;
static thread_id g_hLate = -1;

class LateLooper : public os::Looper
{
public:
	LateLooper() : os::Looper( "late_looper" ) {}
	~LateLooper()
	{
		sem_post( &g_sEvent );
		while( sem_wait( &g_sExiting ) < 0 )
		{
		}
	}
};

/* exit() calls this after the exit handlers, which are the destructors of
 * all static objects */
__attribute__((destructor)) static void after_exit_handlers()
{
	thread_info sInfo;

	if( g_hLate < 0 )
	{
		return;
	}
	sem_post( &g_sExiting );
	while( get_thread_info( g_hLate, &sInfo ) >= 0 )
	{
		usleep( 1000 );
	}
	printf( "late looper ended\n" );
}

int main()
{
	sem_init( &g_sEvent, 0, 0 );
	sem_init( &g_sExiting, 0, 0 );

	/* a message, flattened and read back */
	os::Message cMsg( 7 );
	cMsg.AddInt32( "number", 42 );
	cMsg.AddString( "text", "hello" );
	std::vector<uint8_t> cFlat( cMsg.GetFlattenedSize() );
	cMsg.Flatten( cFlat.data(), cFlat.size() );
	os::Message cCopy( cFlat.data() );
	int32_t nNumber = 0;
	const char *pzText = "";
	cCopy.FindInt32( "number", &nNumber );
	cCopy.FindString( "text", &pzText );
	printf( "flattened: code %d number %d text %s\n", (int)cCopy.GetCode(), (int)nNumber, pzText );

	/* a looper in its own thread */
	TestLooper *pcLooper = new TestLooper;
	thread_id hThread = pcLooper->Run();
	printf( "looper thread %d\n", hThread > 0 && hThread != gettid() );
	os::Message cOne( 1 );
	cOne.AddInt32( "value", 5 );
	pcLooper->PostMessage( &cOne );
	wait_event( "message" );

	/* a timer, set from this thread: the looper is woken for it */
	pcLooper->Lock();
	pcLooper->AddTimer( pcLooper, 3, 200000, true );
	pcLooper->Unlock();
	wait_event( "timer" );

	/* idle longer than the half second it used to wake after, it still
	 * answers at once */
	usleep( 1200000 );
	os::Message cTwo( 1 );
	cTwo.AddInt32( "value", 6 );
	pcLooper->PostMessage( &cTwo );
	wait_event( "message after idling" );

	/* messages spooled from another thread, here before it runs, wake it */
	TestLooper *pcSpooled = new TestLooper;
	os::Message cThree( 1 );
	cThree.AddInt32( "value", 7 );
	pcSpooled->PostMessage( &cThree );
	pcSpooled->SpoolMessages();
	pcSpooled->Run();
	wait_event( "spooled message" );
	pcSpooled->Terminate();

	/* files, attributes and a link */
	mkdir( "/tmp/lsy", 0755 );
	os::Directory cDir( "/tmp/lsy" );
	os::File cFile;
	printf( "create file: %d\n", (int)cDir.CreateFile( "file", &cFile ) );
	cFile.Write( "abc", 3 );
	cFile.Flush();	/* File buffers what it writes */
	cFile.WriteAttr( "type", O_TRUNC, ATTR_TYPE_STRING, "text/plain", 0, 10 );
	cFile.WriteAttr( "type", 0, ATTR_TYPE_STRING, "html", 5, 4 );
	char zValue[32];
	memset( zValue, 0, sizeof( zValue ) );
	ssize_t nLen = cFile.ReadAttr( "type", ATTR_TYPE_STRING, zValue, 0, sizeof( zValue ) - 1 );
	struct attr_info sInfo;
	cFile.StatAttr( "type", &sInfo );
	printf( "attribute: %d %s, type string %d\n", (int)nLen, zValue, sInfo.ai_type == ATTR_TYPE_STRING );
	os::String cName;
	while( cFile.GetNextAttrName( &cName ) == 1 )
	{
		printf( "attribute name: %s\n", cName.c_str() );
	}
	os::File cRead( "/tmp/lsy/file" );
	char zData[8];
	memset( zData, 0, sizeof( zData ) );
	cRead.Read( zData, sizeof( zData ) - 1 );
	printf( "read: %s\n", zData );

	os::SymLink cLink;
	printf( "create link: %d\n", (int)cDir.CreateSymlink( "link", "file", &cLink ) );
	os::SymLink cOpened( "/tmp/lsy/link" );
	printf( "link: %s\n", cOpened.ReadLink().c_str() );

	os::String cPath;
	cDir.GetPath( &cPath );
	printf( "directory path: %s\n", cPath.c_str() );
	os::Directory cDirCopy( cDir );
	std::vector<std::string> cNames;
	while( cDirCopy.GetNextEntry( &cName ) == 1 )
	{
		cNames.push_back( cName.c_str() );
	}
	std::sort( cNames.begin(), cNames.end() );
	printf( "directory:" );
	for( size_t i = 0; i < cNames.size(); i++ )
	{
		printf( " %s", cNames[i].c_str() );
	}
	printf( "\n" );

	/* a node monitor, whose messages go to the looper */
	os::NodeMonitor cMonitor( "/tmp/lsy", NWATCH_DIR | NWATCH_NAME, pcLooper, pcLooper );
	printf( "node monitor valid %d\n", cMonitor.IsValid() );
	int nNew = open( "/tmp/lsy/new", O_WRONLY | O_CREAT, 0644 );
	close( nNew );
	wait_event( "node monitor" );
	cMonitor.Unset();
	printf( "node monitor unset, valid %d\n", cMonitor.IsValid() );

	/* threads */
	Adder cAdder;
	cAdder.Start();
	cAdder.WaitFor();
	printf( "thread: sum %d\n", cAdder.m_nSum );
	Sleeper *pcSleeper = new Sleeper;
	pcSleeper->Start();
	printf( "sleeper: id %d\n", pcSleeper->GetThreadId() > 0 );
	pcSleeper->m_bQuit = true;
	pcSleeper->WaitFor();
	printf( "sleeper: ended, id %d\n", pcSleeper->GetThreadId() );
	delete pcSleeper;

	/* the program's own file */
	int nSelf = os::open_image_file( NULL );
	char zMagic[4] = { 0 };
	if( nSelf >= 0 )
	{
		read( nSelf, zMagic, 4 );
		close( nSelf );
	}
	printf( "program file: %d ELF %d\n", nSelf >= 0, memcmp( zMagic, "\177ELF", 4 ) == 0 );

	/* the looper ends */
	pcLooper->Terminate();
	printf( "looper terminated\n" );

	unlink( "/tmp/lsy/new" );
	unlink( "/tmp/lsy/link" );
	unlink( "/tmp/lsy/file" );
	printf( "cleanup: %d\n", rmdir( "/tmp/lsy" ) );

	/* a looper that outlives main() */
	LateLooper *pcLate = new LateLooper;
	g_hLate = pcLate->Run();
	pcLate->PostMessage( M_QUIT );
	wait_event( "late looper" );
	return 0;
}
