/* Compare the same binary on two builds using the bootable disk. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <gui/bitmap.h>
#include <gui/image.h>
#include <gui/window.h>
#include <gui/view.h>
#include <util/application.h>
#include <syllable/sysinfo.h>

using namespace os;

static double now()
{
	struct timespec sNow;
	clock_gettime( CLOCK_MONOTONIC, &sNow );
	return sNow.tv_sec * 1000.0 + sNow.tv_nsec / 1000000.0;
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	bool bProfile = argc == 3 && !strcmp( argv[2], "profile" );
	int nScale = ( argc > 1 && !strcmp( argv[1], "long" ) ) ? 10 : 1;
	if( !bProfile && argc > 1 && nScale == 1 )
	{
		static system_info sInfo;
		if( get_system_info( &sInfo ) < 0 )
			return 1;
		printf( "used KiB %d\n", ( sInfo.nMaxPages - sInfo.nFreePages ) * 4 );
		return 0;
	}
	new Application( "application/x-vnd.syllable-drawbench" );
	Window *pcWindow = new Window( Rect( 50, 50, 561, 433 ), "bench", "Drawing" );
	View *pcView = new View( Rect( 0, 0, 511, 383 ), "target" );
	pcWindow->AddChild( pcView );
	Bitmap cSource( 512, 384, CS_RGB32 );
	uint8_t *pPixels = cSource.LockRaster();
	for( int i = 0; i < 384 * cSource.GetBytesPerRow(); ++i )
		pPixels[i] = i;
	BitmapImage cImage;
	if( bProfile )
		cImage.SetBitmapData( pPixels, IPoint( 512, 384 ), CS_RGB32 );
	cSource.UnlockRaster();
	pcWindow->Show();
	usleep( 300000 );
	pcWindow->Lock();
	pcWindow->Sync();
	for( int i = 0; i < 8; ++i )
	{
		double vStart = now();
		for( int j = 0; j < 20000 * nScale; ++j )
			pcView->FillRect( Rect( 0, 0, 3, 3 ) );
		pcWindow->Sync();
		double vFill = now();
		Rect cSmall( 0, 0, 15, 15 );
		for( int j = 0; j < 10000 * nScale; ++j )
			pcView->DrawBitmap( &cSource, cSmall, cSmall );
		pcWindow->Sync();
		double vSmall = now();
		Rect cLarge = cSource.GetBounds();
		for( int j = 0; j < 100 * nScale; ++j )
			pcView->DrawBitmap( &cSource, cLarge, cLarge );
		pcWindow->Sync();
		double vLarge = now();
		for( int j = 0; j < 80 * nScale; ++j )
		{
			pcWindow->MoveTo( 50 + ( j & 1 ) * 10, 50 );
			pcView->DrawBitmap( &cSource, cLarge, cLarge );
			pcWindow->Sync();
		}
		double vMove = now();
		printf( "draw %d %.3f %.3f %.3f %.3f\n", i, vFill - vStart, vSmall - vFill, vLarge - vSmall, vMove - vLarge );
		if( !bProfile )
			continue;
		double vBegin = now();
		for( int j = 0; j < 2 * nScale; ++j )
		{
			BitmapImage cSmallImage( cImage, Point( 128, 96 ) );
			if( cSmallImage.GetSize() != Point( 128, 96 ) )
				return 1;
		}
		double vScale = now();
		for( int j = 0; j < 16 * nScale; ++j )
		{
			Window *pcNew = new Window( Rect( 20, 20, 219, 159 ), "new", "New" );
			pcNew->Sync();
			pcNew->Close();
		}
		printf( "gui %d %.3f %.3f\n", i, vScale - vBegin, now() - vScale );
	}
	pcWindow->Unlock();
	_exit( 0 );
}
