/* For aclock_test, dock_test, desktop_test, folders_test, aview_test,
 * settings_test and admin_test: what their talks need of the desktop that no
 * program of the system has.
 *   desk snapshot
 *      prints guest uptime and used memory after the desktop is visible
 *   desk waits SECONDS PROGRAM...
 *	prints how often the threads of each program went to sleep in that
 *	time, which is how often something woke them
 *   desk idle SECONDS MOST PROGRAM...
 *	does so again until each program runs and went to sleep no more than
 *	MOST times, for a minute: one that has just started first reads its
 *	files, and how long that takes depends on the machine
 *   desk pid PROGRAM
 *	prints the process id of a program that runs
 *   desk icon PROGRAM
 *	reads the icon in the program's file, which takes the server and a
 *	translator, and prints its size and how many of its pixels are not
 *	transparent; then it saves the picture and reads it again, and gives
 *	data that is no picture
 *   desk minimize
 *	has the application server minimize all windows
 *   desk logout
 *	has the application server close the applications
 *   desk off
 *	and turn the system off
 *   desk copy|move|replace|keep NEW OLD, desk delete PATH
 *	copies or moves a file or directory as the folder views do; replace
 *	and keep copy without asking when there is a file of that name
 *   desk type FILE
 *	prints what the registrar of the user $USER says of a file, given by
 *	its full path: its type, the name of that and the program that opens it
 *   desk applications
 *	prints the names and programs of the applications, as that registrar
 *	gives them
 *   desk mode WIDTH HEIGHT
 *	asks for that resolution of the screen and prints the one that it has
 *	then, with "refused" when the graphics driver does not have it
 *   desk admin USER PASSWORD|- [zone NAME|time SECONDS|
 *              add LOGIN NAME PASSWORD admin|user|edit LOGIN NAME admin|user|
 *              delete LOGIN|password LOGIN NEW|change OLD NEW|
 *              card NAME dhcp|off|"[off] ADDRESS MASK GATEWAY"|host NAME|
 *              servers "ADDRESS..." DOMAIN]...
 *	asks the admin service as the user, from root: proves who it is with
 *	the password, unless it is -, then asks for the tasks in turn, a time
 *	zone or a time in seconds since 1970; prints each answer, and whether
 *	that of the proof took 2 seconds or more
 *   desk hold USER
 *	connects to the admin service as the user, from root, and asks
 *	nothing; says when it is connected, and how soon the service closed
 *	the connection
 *   desk card NAME
 *	prints the address and the network mask of a network card, or "off"
 *   desk picture FILE.png|FILE.jpg WIDTH HEIGHT [BLOCK [ROWS]]
 *	writes a picture with blocks of BLOCK x BLOCK pixels, 100 if it is not
 *	given, red, green and blue in turn; a PNG file ends after about
 *	ROWS rows
 */
#include <arpa/inet.h>
#include <errno.h>
#include <grp.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pwd.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <syllable/sysinfo.h>

#include <algorithm>
#include <map>
#include <vector>

#include <jpeglib.h>
#include <png.h>

#include <syllable/msgport.h>
#include <syllable/threads.h>

#include <appserver/protocol.h>
#include <gui/bitmap.h>
#include <gui/desktop.h>
#include <gui/image.h>
#include <storage/file.h>
#include <storage/memfile.h>
#include <storage/operations.h>
#include <storage/registrar.h>
#include <util/admin.h>
#include <util/application.h>
#include <util/message.h>
#include <util/messenger.h>
#include <util/resources.h>

enum { MAX_THREAD_ID = 4000 };

typedef std::map<thread_id, thread_info> ThreadMap;

static ThreadMap all_threads()
{
	ThreadMap cThreads;

	for ( thread_id hThread = 0; hThread < MAX_THREAD_ID; ++hThread )
	{
		thread_info sInfo;

		if ( get_thread_info( hThread, &sInfo ) >= 0 )
		{
			cThreads[hThread] = sInfo;
		}
	}
	return ( cThreads );
}

/* Returns the most that one of the programs has, -1 if one does not run. */
static int waits( int nSeconds, char **ppzNames )
{
	int nMost = 0;
	ThreadMap cBefore = all_threads();

	sleep( nSeconds );
	ThreadMap cAfter = all_threads();

	for ( ; *ppzNames != NULL; ++ppzNames )
	{
		int nThreads = 0;
		int nWaits = 0;

		for ( ThreadMap::iterator i = cAfter.begin(); i != cAfter.end(); ++i )
		{
			const thread_info &sInfo = i->second;

			if ( strcmp( sInfo.ti_process_name, *ppzNames ) != 0 )
			{
				continue;
			}
			int nNew = sInfo.ti_waits - ( cBefore.count( i->first ) ? cBefore[i->first].ti_waits : 0 );

			nThreads++;
			nWaits += nNew;
			if ( nNew > 0 )
			{
				printf( "  %s %s: %d\n", *ppzNames, sInfo.ti_thread_name, nNew );
			}
		}
		printf( "%s: %d threads, waits %d\n", *ppzNames, nThreads, nWaits );
		if ( nThreads == 0 || nMost < 0 )
		{
			nMost = -1;
		}
		else if ( nWaits > nMost )
		{
			nMost = nWaits;
		}
	}
	return ( nMost );
}

static int idle( int nSeconds, int nMost, char **ppzNames )
{
	for ( int nSpent = 0; nSpent < 60; nSpent += nSeconds )
	{
		int nWaits = waits( nSeconds, ppzNames );

		if ( nWaits >= 0 && nWaits <= nMost )
		{
			return ( 0 );
		}
	}
	return ( 1 );
}

static int pid( const char *pzName )
{
	for ( auto &cThread : all_threads() )
	{
		if ( strcmp( cThread.second.ti_process_name, pzName ) == 0 )
		{
			printf( "%d\n", ( int )cThread.first );
			return ( 0 );
		}
	}
	return ( 1 );
}

static int icon( const char *pzProgram )
{
	new os::Application( "application/x-vnd.syllable-desk" );
	os::File cFile( pzProgram );
	os::Resources cResources( &cFile );
	os::ResStream *pcStream = cResources.GetResourceStream( "icon48x48.png" );

	if ( pcStream == NULL )
	{
		printf( "%s has no icon\n", pzProgram );
		return ( 1 );
	}
	os::BitmapImage cImage( pcStream );
	os::Bitmap *pcBitmap = cImage.LockBitmap();

	if ( pcBitmap == NULL || pcBitmap->GetColorSpace() != os::CS_RGB32 )
	{
		printf( "the icon of %s cannot be read\n", pzProgram );
		return ( 1 );
	}
	int nWidth = ( int )pcBitmap->GetBounds().Width() + 1;
	int nHeight = ( int )pcBitmap->GetBounds().Height() + 1;
	int nSeen = 0;

	for ( int y = 0; y < nHeight; ++y )
	{
		uint32_t *pnRow = ( uint32_t * )( pcBitmap->LockRaster() + y * pcBitmap->GetBytesPerRow() );

		for ( int x = 0; x < nWidth; ++x )
		{
			nSeen += ( pnRow[x] >> 24 ) != 0;
		}
	}
	printf( "icon %d x %d, %d pixels seen\n", nWidth, nHeight, nSeen );

	os::MemFile cSaved;
	os::BitmapImage cAgain;
	int nSaved = cImage.Save( &cSaved, "image/png" );

	cSaved.Seek( 0, SEEK_SET );
	int nRead = cAgain.Load( &cSaved );

	printf( "saved %d, read %d, %d x %d\n", nSaved, nRead, ( int )cAgain.GetSize().x, ( int )cAgain.GetSize().y );

	os::MemFile cOther;
	os::BitmapImage cNone;

	cOther.Write( "this is no picture", 18 );
	cOther.Seek( 0, SEEK_SET );
	printf( "no picture: %s\n", cNone.Load( &cOther ) < 0 ? "refused" : "accepted" );
	return ( 0 );
}

static int type( const char *pzFile )
{
	os::RegistrarManager *pcManager = os::RegistrarManager::Get();
	os::RegistrarFileType cType;
	os::String zName;

	if ( pcManager->GetTypeAndIcon( pzFile, os::Point( 48, 48 ), &zName, NULL, &cType ) < 0 )
	{
		return ( 1 );
	}
	printf( "%s, %s, %s\n", cType.GetMimeType().c_str(), zName.c_str(), cType.GetDefaultHandler().c_str() );
	return ( 0 );
}

static int applications()
{
	os::RegistrarAppList cList = os::RegistrarManager::Get()->GetAppList();

	for ( int i = 0; i < cList.GetCount(); ++i )
	{
		printf( "%s, %s\n", cList.GetName( i ).c_str(), cList.GetPath( i ).c_str() );
	}
	return ( 0 );
}

/* nAction: 0 to log out, 1 to turn the system off */
static int close_windows( int nAction )
{
	os::Message cMsg( os::DR_CLOSE_WINDOWS );

	cMsg.AddInt32( "action", nAction );
	if ( os::Messenger( get_app_server_port() ).SendMessage( &cMsg ) < 0 )
	{
		perror( "desk: the application server" );
		return ( 1 );
	}
	return ( 0 );
}

static int minimize()
{
	os::Message cMsg( os::DR_MINIMIZE_ALL );
	os::Message cReply;
	int32_t nCount = 0;

	cMsg.AddInt32( "desktop", 0 );
	if ( os::Messenger( get_app_server_port() ).SendMessage( &cMsg, &cReply ) < 0 )
	{
		perror( "desk: the application server" );
		return ( 1 );
	}
	cReply.FindInt32( "minimized", &nCount );
	printf( "minimized %d\n", ( int )nCount );
	return ( 0 );
}

class FileApp : public os::Application
{
public:
	FileApp() : os::Application( "application/x-vnd.syllable-desk" )
	{
	}
	void HandleMessage( os::Message *pcMessage )
	{
		bool bSuccess = false;

		pcMessage->FindBool( "success", &bSuccess );
		printf( "success %d\n", bSuccess );
		PostMessage( os::M_QUIT );
	}
};

static int files( const char *pzWhat, const char *pzNew, const char *pzOld )
{
	FileApp *pcApp = new FileApp;
	std::vector<os::String> cNew( 1, pzNew );
	std::vector<os::String> cOld( 1, pzOld );
	os::Message *pcMsg = new os::Message( 1 );

	if ( strcmp( pzWhat, "delete" ) == 0 )
	{
		os::delete_files( cOld, os::Messenger( pcApp ), pcMsg );
	}
	else if ( strcmp( pzWhat, "move" ) == 0 )
	{
		os::move_files( cNew, cOld, os::Messenger( pcApp ), pcMsg );
	}
	else
	{
		os::copy_files( cNew, cOld, os::Messenger( pcApp ), pcMsg, strcmp( pzWhat, "replace" ) == 0, strcmp( pzWhat, "keep" ) == 0 );
	}
	pcApp->Run();
	return ( 0 );
}

static int picture( const char *pzFile, int nWidth, int nHeight, int nBlock, int nRows )
{
	static const unsigned char anColours[3][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 } };
	const char *pzType = strrchr( pzFile, '.' );
	bool bPng = pzType != NULL && strcmp( pzType, ".png" ) == 0;
	FILE *psFile = fopen( pzFile, "wb" );
	std::vector<unsigned char> cRow( nWidth * 3 );
	unsigned char *pRow = cRow.data();

	if ( psFile == NULL )
	{
		perror( pzFile );
		return ( 1 );
	}

	png_structp psPng = png_create_write_struct( PNG_LIBPNG_VER_STRING, NULL, NULL, NULL );
	png_infop psInfo = png_create_info_struct( psPng );
	jpeg_compress_struct sJpeg;
	jpeg_error_mgr sError;

	sJpeg.err = jpeg_std_error( &sError );
	jpeg_create_compress( &sJpeg );
	if ( bPng )
	{
		png_init_io( psPng, psFile );
		png_set_IHDR( psPng, psInfo, nWidth, nHeight, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT,
			PNG_FILTER_TYPE_DEFAULT );
		if ( nRows < nHeight )
		{
			/* libpng keeps what it has compressed until it has some KB,
			 * which can be all of it */
			png_set_compression_level( psPng, 0 );
		}
		png_write_info( psPng, psInfo );
	}
	else
	{
		jpeg_stdio_dest( &sJpeg, psFile );
		sJpeg.image_width = nWidth;
		sJpeg.image_height = nHeight;
		sJpeg.input_components = 3;
		sJpeg.in_color_space = JCS_RGB;
		jpeg_set_defaults( &sJpeg );
		jpeg_set_quality( &sJpeg, 95, TRUE );
		jpeg_start_compress( &sJpeg, TRUE );
	}
	for ( int y = 0; y < std::min( nHeight, nRows ); ++y )
	{
		for ( int x = 0; x < nWidth; ++x )
		{
			memcpy( pRow + x * 3, anColours[( x / nBlock + y / nBlock ) % 3], 3 );
		}
		if ( bPng )
		{
			png_write_row( psPng, pRow );
		}
		else
		{
			jpeg_write_scanlines( &sJpeg, &pRow, 1 );
		}
	}
	if ( bPng && nRows >= nHeight )
	{
		png_write_end( psPng, psInfo );
	}
	else if ( !bPng )
	{
		jpeg_finish_compress( &sJpeg );
	}
	png_destroy_write_struct( &psPng, &psInfo );
	jpeg_destroy_compress( &sJpeg );
	return ( fclose( psFile ) != 0 );
}

static int set_mode( int nWidth, int nHeight )
{
	new os::Application( "application/x-vnd.syllable-desk" );
	const bool bSet = os::Desktop().SetResolution( nWidth, nHeight );
	const os::IPoint cSize = os::Desktop().GetResolution();

	printf( "%dx%d%s\n", cSize.x, cSize.y, bSet ? "" : ", refused" );
	return ( bSet ? 0 : 1 );
}

static bool become( const char *pzUser )
{
	struct passwd *psUser = getpwnam( pzUser );

	if ( psUser == NULL || initgroups( pzUser, psUser->pw_gid ) < 0 || setgid( psUser->pw_gid ) < 0 ||
		setuid( psUser->pw_uid ) < 0 )
	{
		printf( "no user %s\n", pzUser );
		return ( false );
	}
	return ( true );
}

static long long get_ms()
{
	struct timespec sTime;

	clock_gettime( CLOCK_MONOTONIC, &sTime );
	return ( sTime.tv_sec * 1000LL + sTime.tv_nsec / 1000000 );
}

static int hold( const char *pzUser )
{
	struct sockaddr_un sAddress = {};
	char nByte;

	if ( !become( pzUser ) )
	{
		return ( 1 );
	}
	sAddress.sun_family = AF_UNIX;
	strcpy( sAddress.sun_path, "/run/admin" );
	const int nFile = socket( AF_UNIX, SOCK_STREAM, 0 );
	if ( nFile < 0 || connect( nFile, ( struct sockaddr * )&sAddress, sizeof( sAddress ) ) < 0 )
	{
		printf( "hold of %s: %s\n", pzUser, strerror( errno ) );
		return ( 1 );
	}
	printf( "hold of %s: connected\n", pzUser );
	fflush( stdout );

	const long long nStart = get_ms();
	const ssize_t nSize = recv( nFile, &nByte, 1, 0 );
	const long long nTime = get_ms() - nStart;

	if ( nSize != 0 )
	{
		printf( "hold of %s: not closed: %s\n", pzUser, ( nSize < 0 ) ? strerror( errno ) : "an answer" );
	}
	else if ( nTime < 1000 )
	{
		printf( "hold of %s: closed at once\n", pzUser );
	}
	else if ( nTime >= 4500 && nTime < 8000 )
	{
		printf( "hold of %s: closed after 5 s\n", pzUser );
	}
	else
	{
		printf( "hold of %s: closed after %lld ms\n", pzUser, nTime );
	}
	return ( 0 );
}

static int card( const char *pzName )
{
	struct ifaddrs *psFirst = NULL;

	if ( getifaddrs( &psFirst ) < 0 )
	{
		perror( "getifaddrs" );
		return ( 1 );
	}
	for ( struct ifaddrs *psCard = psFirst; psCard != NULL; psCard = psCard->ifa_next )
	{
		char zAddress[INET_ADDRSTRLEN], zMask[INET_ADDRSTRLEN];

		if ( strcmp( psCard->ifa_name, pzName ) != 0 || psCard->ifa_addr == NULL || psCard->ifa_addr->sa_family != AF_INET )
		{
			continue;
		}
		if ( psCard->ifa_flags & IFF_UP )
		{
			printf( "%s has %s %s\n", pzName,
				inet_ntop( AF_INET, &( ( struct sockaddr_in * )psCard->ifa_addr )->sin_addr, zAddress, sizeof( zAddress ) ),
				inet_ntop( AF_INET, &( ( struct sockaddr_in * )psCard->ifa_netmask )->sin_addr, zMask, sizeof( zMask ) ) );
			return ( 0 );
		}
	}
	printf( "%s is off\n", pzName );
	return ( 0 );
}

static int admin( const char *pzUser, const char *pzPassword, char **apzTasks )
{
	if ( !become( pzUser ) )
	{
		return ( 1 );
	}

	os::Admin cAdmin;
	int nFailures = 0;

	printf( "%s is %s administrator\n", pzUser, os::Admin::IsAdministrator() ? "an" : "no" );
	if ( strcmp( pzPassword, "-" ) != 0 )
	{
		struct timespec sStart, sEnd;

		clock_gettime( CLOCK_MONOTONIC, &sStart );
		const int nResult = cAdmin.Prove( pzPassword );
		const int nError = errno;
		clock_gettime( CLOCK_MONOTONIC, &sEnd );
		const long long nTime = ( sEnd.tv_sec - sStart.tv_sec ) * 1000LL + ( sEnd.tv_nsec - sStart.tv_nsec ) / 1000000;

		printf( "proof of %s: %s, %s\n", pzUser, nResult == 0 ? "done" : strerror( nError ),
			nTime >= 2000 ? "after 2 s or more" : "sooner" );
		nFailures += ( nResult != 0 );
	}
	while ( apzTasks[0] != NULL )
	{
		/* the task and how many words it takes */
		static const struct
		{
			const char *pzName;
			int nCount;
		} asTasks[] = { { "zone", 1 }, { "time", 1 }, { "add", 4 }, { "edit", 3 }, { "delete", 1 }, { "password", 2 }, { "change", 2 },
			{ "card", 2 }, { "host", 1 }, { "servers", 2 } };
		const char *pzTask = apzTasks[0];
		char **a = apzTasks + 1;
		int nCount = -1;
		int nResult;

		for ( const auto &sTask : asTasks )
		{
			nCount = ( strcmp( pzTask, sTask.pzName ) == 0 ) ? sTask.nCount : nCount;
		}
		for ( int i = 0; i < nCount; ++i )
		{
			nCount = ( a[i] == NULL ) ? -1 : nCount;
		}
		if ( nCount < 0 )
		{
			printf( "no task %s\n", pzTask );
			return ( 2 );
		}
		if ( strcmp( pzTask, "zone" ) == 0 )
		{
			nResult = cAdmin.SetTimeZone( a[0] );
		}
		else if ( strcmp( pzTask, "time" ) == 0 )
		{
			nResult = cAdmin.SetTime( strtoll( a[0], NULL, 10 ) * 1000000LL );
		}
		else if ( strcmp( pzTask, "add" ) == 0 )
		{
			nResult = cAdmin.AddUser( a[0], a[1], a[2], strcmp( a[3], "admin" ) == 0 );
		}
		else if ( strcmp( pzTask, "edit" ) == 0 )
		{
			nResult = cAdmin.EditUser( a[0], a[1], strcmp( a[2], "admin" ) == 0 );
		}
		else if ( strcmp( pzTask, "delete" ) == 0 )
		{
			nResult = cAdmin.DeleteUser( a[0] );
		}
		else if ( strcmp( pzTask, "password" ) == 0 )
		{
			nResult = cAdmin.SetPassword( a[0], a[1] );
		}
		else if ( strcmp( pzTask, "card" ) == 0 && ( strcmp( a[1], "dhcp" ) == 0 || strcmp( a[1], "off" ) == 0 ) )
		{
			nResult = cAdmin.SetNetworkCard( a[0], strcmp( a[1], "dhcp" ) == 0 );
		}
		else if ( strcmp( pzTask, "card" ) == 0 )
		{
			char zAddress[32] = "", zMask[32] = "", zGateway[32] = "";

			const bool bUsed = strncmp( a[1], "off ", 4 ) != 0;

			sscanf( a[1] + ( bUsed ? 0 : 4 ), "%31s %31s %31s", zAddress, zMask, zGateway );
			nResult = cAdmin.SetNetworkCard( a[0], bUsed, zAddress, zMask, zGateway );
		}
		else if ( strcmp( pzTask, "host" ) == 0 )
		{
			nResult = cAdmin.SetHostName( a[0] );
		}
		else if ( strcmp( pzTask, "servers" ) == 0 )
		{
			nResult = cAdmin.SetNameServers( a[0], a[1] );
		}
		else
		{
			nResult = cAdmin.ChangePassword( a[0], a[1] );
		}
		printf( "%s %s of %s: %s\n", pzTask, a[0], pzUser, nResult == 0 ? "done" : strerror( errno ) );
		nFailures += ( nResult != 0 );
		apzTasks = a + nCount;
	}
	return ( nFailures != 0 );
}

int main( int argc, char **argv )
{
	if ( argc == 2 && strcmp( argv[1], "snapshot" ) == 0 )
	{
		system_info sInfo;
		if ( get_system_info( &sInfo ) < 0 )
			return 1;
		printf( "desktop uptime_ms=%lld used_KiB=%d\n", get_ms(), ( sInfo.nMaxPages - sInfo.nFreePages ) * 4 );
		return 0;
	}
	if ( argc >= 4 && strcmp( argv[1], "waits" ) == 0 )
	{
		return ( waits( atoi( argv[2] ), argv + 3 ) < 0 );
	}
	if ( argc >= 5 && strcmp( argv[1], "idle" ) == 0 && atoi( argv[2] ) > 0 )
	{
		return ( idle( atoi( argv[2] ), atoi( argv[3] ), argv + 4 ) );
	}
	if ( argc == 3 && strcmp( argv[1], "pid" ) == 0 )
	{
		return ( pid( argv[2] ) );
	}
	if ( argc == 3 && strcmp( argv[1], "icon" ) == 0 )
	{
		return ( icon( argv[2] ) );
	}
	if ( argc == 4 && ( strcmp( argv[1], "copy" ) == 0 || strcmp( argv[1], "move" ) == 0 || strcmp( argv[1], "replace" ) == 0 ||
			strcmp( argv[1], "keep" ) == 0 ) )
	{
		return ( files( argv[1], argv[2], argv[3] ) );
	}
	if ( argc == 3 && strcmp( argv[1], "delete" ) == 0 )
	{
		return ( files( argv[1], "", argv[2] ) );
	}
	if ( argc == 3 && strcmp( argv[1], "type" ) == 0 )
	{
		return ( type( argv[2] ) );
	}
	if ( argc == 2 && strcmp( argv[1], "applications" ) == 0 )
	{
		return ( applications() );
	}
	if ( argc == 4 && strcmp( argv[1], "mode" ) == 0 )
	{
		return ( set_mode( atoi( argv[2] ), atoi( argv[3] ) ) );
	}
	if ( argc == 2 && strcmp( argv[1], "minimize" ) == 0 )
	{
		return ( minimize() );
	}
	if ( argc == 2 && strcmp( argv[1], "off" ) == 0 )
	{
		return ( close_windows( 1 ) );
	}
	if ( argc == 2 && strcmp( argv[1], "logout" ) == 0 )
	{
		return ( close_windows( 0 ) );
	}
	if ( argc == 3 && strcmp( argv[1], "card" ) == 0 )
	{
		return ( card( argv[2] ) );
	}
	if ( argc == 3 && strcmp( argv[1], "hold" ) == 0 )
	{
		return ( hold( argv[2] ) );
	}
	if ( argc >= 4 && strcmp( argv[1], "admin" ) == 0 )
	{
		return ( admin( argv[2], argv[3], argv + 4 ) );
	}
	if ( argc >= 5 && argc <= 7 && strcmp( argv[1], "picture" ) == 0 )
	{
		return ( picture( argv[2], atoi( argv[3] ), atoi( argv[4] ), argc > 5 ? atoi( argv[5] ) : 100,
				argc > 6 ? atoi( argv[6] ) : atoi( argv[4] ) ) );
	}
	fprintf( stderr, "Usage: desk snapshot | waits SECONDS PROGRAM... | pid PROGRAM | icon PROGRAM | minimize | logout | off |\n"
		"       copy|move|replace|keep NEW OLD | delete PATH |\n"
		"       admin USER PASSWORD|- [zone NAME|time SECONDS|add LOGIN NAME PASSWORD admin|user|\n"
		"             edit LOGIN NAME admin|user|delete LOGIN|password LOGIN NEW|change OLD NEW|\n"
		"             card NAME dhcp|off|\"[off] ADDRESS MASK GATEWAY\"|host NAME|servers \"ADDRESS...\" DOMAIN]... |\n"
		"       hold USER | card NAME |\n"
		"       picture FILE WIDTH HEIGHT [BLOCK [ROWS]]\n" );
	return ( 2 );
}
