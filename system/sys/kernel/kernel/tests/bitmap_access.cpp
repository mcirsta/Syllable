/* Exercise the server's checks directly, including requests that the toolkit
 * would never send. The two applications exchange identifiers, no areas. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <appserver/protocol.h>
#include <gui/bitmap.h>
#include <gui/exceptions.h>
#include <util/application.h>
#include <util/message.h>
#include <util/messenger.h>

using namespace os;

#define CHECK(test) do { if( !(test) ) { printf( "bitmap_access: line %d failed\n", __LINE__ ); _exit( 1 ); } } while( 0 )

struct Picture
{
	int hBitmap;
	int hTop;
	int hView;
};

static port_id app_port()
{
	return Application::GetInstance()->GetAppPort();
}

static int open_bitmap( int hBitmap )
{
	Message cReq( AR_OPEN_BITMAP_WINDOW ), cReply;
	int hTop;
	cReq.AddInt32( "bitmap_handle", hBitmap );
	cReq.AddPointer( "user_obj", NULL );
	CHECK( Messenger( app_port() ).SendMessage( &cReq, &cReply ) == 0 );
	CHECK( cReply.FindInt( "top_view", &hTop ) == 0 );
	return hTop;
}

static int add_view( int hTop, int hParent )
{
	Message cReq( WR_CREATE_VIEW ), cReply;
	int hView = -1;
	cReq.AddInt32( "top_view", hTop );
	cReq.AddInt32( "parent_view", hParent );
	cReq.AddString( "name", "target" );
	cReq.AddRect( "frame", Rect( 0, 0, 7, 7 ) );
	cReq.AddPointer( "user_object", NULL );
	CHECK( Messenger( app_port() ).SendMessage( &cReq, &cReply ) == 0 );
	cReply.FindInt( "handle", &hView );
	return hView;
}

static Picture target( Bitmap &cBitmap )
{
	Picture s = { cBitmap.GetHandle(), -1, -1 };
	s.hTop = open_bitmap( s.hBitmap );
	s.hView = add_view( s.hTop, s.hTop );
	CHECK( s.hTop >= 0 && s.hView >= 0 );
	return s;
}

static void draw( int hTop, int hView, int hSource, int hNextView = -1 )
{
	WR_Render_s sPacket = {};
	sPacket.m_hTopView = hTop;
	sPacket.hReply = create_port( "sync", 1 );
	sPacket.nCount = 1;
	GRndDrawBitmap_s sDraw = {};
	sDraw.sHdr.nCmd = DRC_DRAW_BITMAP;
	sDraw.sHdr.nSize = sizeof( sDraw );
	sDraw.sHdr.hViewToken = hView;
	sDraw.hBitmapToken = hSource;
	sDraw.cSrcRect = sDraw.cDstRect = Rect( 0, 0, 7, 7 );
	memcpy( sPacket.aBuffer, &sDraw, sizeof( sDraw ) );
	if( hNextView >= 0 )
	{
		sDraw.sHdr.hViewToken = hNextView;
		memcpy( sPacket.aBuffer + sizeof( sDraw ), &sDraw, sizeof( sDraw ) );
		++sPacket.nCount;
	}
	CHECK( send_msg( app_port(), WR_RENDER, &sPacket, sizeof( sPacket ) - RENDER_BUFFER_SIZE + sPacket.nCount * sizeof( sDraw ) ) == 0 );
	CHECK( get_msg( sPacket.hReply, NULL, NULL, 0 ) >= 0 );
	delete_port( sPacket.hReply );
}

static void icon( int hForeign )
{
	Message cOpen( AR_OPEN_WINDOW ), cWindow;
	int hPort;
	cOpen.AddString( "title", "Icon" );
	cOpen.AddInt32( "event_port", Application::GetInstance()->GetMsgPort() );
	cOpen.AddRect( "frame", Rect( 50, 50, 150, 150 ) );
	cOpen.AddPointer( "user_obj", NULL );
	CHECK( Messenger( app_port() ).SendMessage( &cOpen, &cWindow ) == 0 );
	CHECK( cWindow.FindInt( "cmd_port", &hPort ) == 0 && hPort >= 0 );
	Messenger cTarget( hPort );
	{
		Bitmap cIcon( 8, 8, CS_RGB32 );
		memset( cIcon.LockRaster(), 37, 8 * 8 * 4 );
		cIcon.UnlockRaster();
		Message cSet( WR_SET_ICON ), cReply;
		cSet.AddInt32( "handle", cIcon.GetHandle() );
		CHECK( cTarget.SendMessage( &cSet, &cReply ) == 0 );
	}
	Message cBad( WR_SET_ICON ), cError;
	int nError;
	cBad.AddInt32( "handle", hForeign );
	CHECK( cTarget.SendMessage( &cBad, &cError ) == 0 );
	CHECK( cError.FindInt( "error", &nError ) == 0 && nError < 0 );

	Message cDrag( WR_BEGIN_DRAG ), cDenied;
	cDrag.AddInt32( "bitmap", hForeign );
	cDrag.AddPoint( "hot_spot", Point( 0, 0 ) );
	CHECK( cTarget.SendMessage( &cDrag, &cDenied ) == 0 );
	CHECK( cDenied.FindInt( "error", &nError ) == 0 && nError < 0 );

	Message cGet( WR_GET_ICON ), cReply;
	const void *pData;
	size_t nBytes;
	CHECK( cTarget.SendMessage( &cGet, &cReply ) == 0 );
	CHECK( cReply.FindData( "pixels", T_RAW, &pData, &nBytes ) == 0 );
	CHECK( nBytes == 24 * 24 * 4 && static_cast<const uint8_t *>( pData )[0] == 37 );
}

int main()
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	int anPipe[2];
	CHECK( pipe( anPipe ) == 0 );
	pid_t hChild = fork();
	CHECK( hChild >= 0 );
	if( hChild == 0 )
	{
		close( anPipe[1] );
		Picture sOther;
		CHECK( read( anPipe[0], &sOther, sizeof( sOther ) ) == sizeof( sOther ) );
		new Application( "application/x-vnd.syllable-reader" );
		Bitmap cLocal( 8, 8, CS_RGB32 ), cSource( 8, 8, CS_RGB32 );
		Picture sLocal = target( cLocal );
		try
		{
			Bitmap cInvalid( sOther.hBitmap );
			CHECK( false );
		}
		catch( const GeneralFailure &cError )
		{
			CHECK( cError.code() == EINVAL );
		}
		port_id hReply = create_port( "sprite", 1 );
		AR_CreateSprite_s sRequest( hReply, Rect( 0, 0, 7, 7 ), sOther.hBitmap );
		AR_CreateSpriteReply_s sReply;
		CHECK( send_msg( app_port(), AR_CREATE_SPRITE, &sRequest, sizeof( sRequest ) ) == 0 );
		CHECK( get_msg( hReply, NULL, &sReply, sizeof( sReply ) ) >= 0 && sReply.m_nError == -EINVAL );
		delete_port( hReply );
		CHECK( open_bitmap( sOther.hBitmap ) == -1 );
		CHECK( add_view( sLocal.hTop, sOther.hView ) == -1 );
		CHECK( add_view( sOther.hTop, sOther.hTop ) == -1 );
		uint8_t *pLocal = cLocal.LockRaster();
		pLocal[0] = 11;
		cSource.LockRaster()[0] = 42;
		cSource.UnlockRaster();
		draw( sLocal.hTop, sLocal.hView, sOther.hBitmap );
		CHECK( pLocal[0] == 11 );
		draw( sLocal.hTop, sOther.hView, cSource.GetHandle() );
		draw( sOther.hTop, sOther.hView, sOther.hBitmap );
		draw( sLocal.hTop, sLocal.hView, cSource.GetHandle() );
		CHECK( pLocal[0] == 42 );
		Bitmap cSibling( 8, 8, CS_RGB32 );
		Picture sSibling = target( cSibling );
		uint8_t *pSibling = cSibling.LockRaster();
		pSibling[0] = 19;
		draw( sLocal.hTop, sLocal.hView, cSource.GetHandle(), sSibling.hView );
		CHECK( pSibling[0] == 19 );
		icon( sOther.hBitmap );
		_exit( 0 );
	}
	close( anPipe[0] );
	new Application( "application/x-vnd.syllable-owner" );
	// Exercise the eager path with the same cross-application grant checks.
	Bitmap cOwner( 8, 8, CS_RGB32, Bitmap::SHARE_FRAMEBUFFER | Bitmap::PREALLOCATE );
	Picture sOwner = target( cOwner );
	uint8_t *pOwner = cOwner.LockRaster();
	pOwner[0] = 77;
	CHECK( write( anPipe[1], &sOwner, sizeof( sOwner ) ) == sizeof( sOwner ) );
	int nStatus;
	CHECK( waitpid( hChild, &nStatus, 0 ) == hChild && nStatus == 0 );
	CHECK( pOwner[0] == 77 );
	_exit( 0 );
}
