#include <util/resources.h>

#include "loginimageview.h"

os::BitmapImage* LoadPicture( const char* pzName )
{
	os::Resources cResources( os::this_image() );
	os::ResStream* pcStream = cResources.GetResourceStream( pzName );
	if( pcStream == NULL )
		return( NULL );
	os::BitmapImage* pcImage = new os::BitmapImage();
	if( pcImage->Load( pcStream ) < 0 )
	{
		delete( pcImage );
		pcImage = NULL;
	}
	delete( pcStream );
	return( pcImage );
}

LoginImageView::LoginImageView( const os::Rect& cRect ) : View( cRect, "login_image_view" )
{
	m_pcImage = LoadPicture( "images/background.png" );
	SetTabOrder( os::NO_TAB_ORDER );
}

LoginImageView::~LoginImageView()
{
	delete( m_pcImage );
}

void LoginImageView::Paint( const os::Rect& cRect )
{
	os::Point cSize = GetBounds().Size() + os::Point( 1, 1 );

	if( m_pcImage == NULL )
	{
		FillRect( cRect, get_default_color( os::COL_NORMAL ) );
		return;
	}
	if( m_pcImage->GetSize() != cSize )
		m_pcImage->SetSize( cSize );
	SetDrawingMode( os::DM_COPY );
	m_pcImage->Draw( cRect, cRect, this );
}
