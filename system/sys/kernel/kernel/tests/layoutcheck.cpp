/* Compare a packet with the same commands synchronized individually.
 * The window part also checks damage, visibility and input on the screen. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vector>
#include <gui/bitmap.h>
#include <gui/region.h>
#include <gui/view.h>
#include <gui/window.h>
#include <util/application.h>
#include <util/message.h>

using namespace os;

static const Color32_s red( 255, 0, 0 ), green( 0, 255, 0 ), blue( 0, 0, 255 );

static void check( bool ok, const char *what )
{
	if( !ok )
	{
		printf( "layout failed: %s\n", what );
		_exit( 1 );
	}
}

static std::vector<uint32_t> render( bool immediate )
{
	Bitmap target( 128, 64, CS_RGB32, Bitmap::ACCEPT_VIEWS | Bitmap::SHARE_FRAMEBUFFER );
	View *parent = new View( target.GetBounds(), "parent" );
	View *left = new View( Rect( 0, 0, 63, 63 ), "left" );
	View *right = new View( Rect( 64, 0, 127, 63 ), "right" );
	View *a = new View( Rect( 0, 0, 15, 15 ), "a" );
	View *b = new View( Rect( 32, 0, 47, 15 ), "b" );
	View *c = new View( Rect( 0, 0, 15, 15 ), "c" );
	left->AddChild( a );
	left->AddChild( b );
	right->AddChild( c );
	parent->AddChild( left );
	parent->AddChild( right );
	target.AddChild( parent );
	target.Sync();
	std::vector<uint32_t> result;
	uint8_t *pixels = target.LockRaster();
	memset( pixels, 0, target.GetBytesPerRow() * 64 );
	auto barrier = [&]() {
		if( immediate )
			target.Sync();
	};
	auto snapshot = [&]() {
		target.Sync();
		for( int y = 0; y < 64; ++y )
		{
			uint32_t *p = ( uint32_t * )( pixels + y * target.GetBytesPerRow() );
			result.insert( result.end(), p, p + 128 );
		}
	};

	a->FillRect( a->GetBounds(), red );
	b->FillRect( b->GetBounds(), green );
	c->FillRect( c->GetBounds(), blue );
	a->MoveBy( 2, 1 );
	barrier();
	b->MoveBy( 2, 1 );
	barrier();
	c->MoveBy( 2, 1 );
	snapshot();
	check( ( result[130] & 0xffffff ) == 0xff0000 && ( result[162] & 0xffffff ) == 0x00ff00 &&
	       ( result[194] & 0xffffff ) == 0x0000ff, "sibling or branch move" );

	/* Exchange places, with the first move covering the source of the second. */
	a->MoveTo( 34, 1 );
	barrier();
	b->MoveTo( 2, 1 );
	snapshot();
	a->SetDrawingRegion( Region( IRect( 1, 1, 4, 4 ) ) );
	barrier();
	c->SetDrawingRegion( Region( IRect( 3, 3, 6, 6 ) ) );
	a->FillRect( a->GetBounds(), blue );
	c->FillRect( c->GetBounds(), red );
	snapshot();
	a->ClearDrawingRegion();
	barrier();
	c->ClearDrawingRegion();
	c->SetShapeRegion( Region( IRect( 4, 4, 9, 9 ) ) );
	c->FillRect( c->GetBounds(), green );
	snapshot();
	c->ClearShapeRegion();
	left->SetFlags( WID_DRAW_ON_CHILDREN );
	barrier();
	right->SetFlags( WID_DRAW_ON_CHILDREN );
	left->FillRect( left->GetBounds(), blue );
	right->FillRect( right->GetBounds(), green );
	snapshot();

	/* Cross multiple render packets, ending with a draw after the last move. */
	for( int i = 0; i < 601; ++i )
	{
		c->MoveBy( 0, i & 1 ? -1 : 1 );
		barrier();
	}
	c->FillRect( c->GetBounds(), red );
	snapshot();
	check( ( result[result.size() - 128 * 64 + 2 * 128 + 66] & 0xffffff ) == 0xff0000, "packet boundary" );
	/* A scroll must see the preceding moves before it copies pixels. */
	a->MoveBy( 1, 0 );
	barrier();
	b->MoveBy( 1, 0 );
	barrier();
	left->ScrollBy( Point( 0, 3 ) );
	barrier();
	a->FillRect( a->GetBounds(), red );
	snapshot();
	target.UnlockRaster();
	return result;
}

class ButtonView : public View
{
public:
	ButtonView( int number, View *target ) : View( Rect( 0, 0, 49, 39 ), "button", CF_FOLLOW_NONE, WID_TRANSPARENT | WID_WILL_DRAW ),
		m_number( number ), m_target( target ) {}

	void Paint( const Rect &update ) override
	{
		FillRect( update, m_clicked ? green : red );
	}

	void MouseDown( const Point &, uint32_t ) override
	{
		if( m_clicked )
		{
			Application::GetInstance()->PostMessage( M_QUIT );
			return;
		}
		/* Present a state-only packet and then a direct draw in the
		 * other sibling before the transparent button repaints. */
		m_target->SetFgColor( blue );
		m_target->MovePenTo( Point( 10, 25 ) );
		m_target->Sync();
		m_target->FillRect( m_target->GetBounds(), red );
		m_target->DrawLine( Point( 10, -5 ) );
		m_target->DrawLine( Point( 75, 30 ), Point( 5, 30 ) );
		m_target->Sync();

		m_clicked = true;
		Invalidate( Rect( 0, 0, 24, 39 ) );
		Invalidate( Rect( 25, 0, 49, 39 ) );
		Sync();
		printf( "click %d\n", m_number );
	}

private:
	int m_number;
	View *m_target;
	bool m_clicked = false;
};

static void display( int number )
{
	int x = 100 + 300 * number;
	Window *window = new Window( Rect( x, 100, x + 199, 219 ), "layout", "Layout",
		WND_NO_BORDER | ( number ? WND_SINGLEBUFFER : 0 ) );
	View *group = new View( Rect( 0, 0, 189, 109 ), "group" );
	View *first = new View( Rect( 0, 0, 59, 49 ), "first" );
	View *second = new View( Rect( 110, 0, 169, 49 ), "second" );
	ButtonView *button = new ButtonView( number, second );
	window->AddChild( group );
	group->Show( false );
	group->Show( false );
	group->AddChild( first );
	group->AddChild( second );
	first->AddChild( button );
	button->Show( false );
	window->Show();
	window->Lock();
	group->Show( true );
	group->Show( true );
	check( !button->IsVisible(), "independent hide" );
	button->Show( true );
	check( button->IsVisible(), "inherited hide" );
	first->MoveBy( 30, 30 );
	second->MoveBy( 10, 30 );
	first->Invalidate( true );
	second->Invalidate();
	window->Sync();
	window->Unlock();
}

int main( int argc, char **argv )
{
	setvbuf( stdout, NULL, _IOLBF, 0 );
	Application *app = new Application( "application/x-vnd.syllable-layoutcheck" );
	auto reference = render( true );
	check( reference == render( false ), "batched pixels differ" );
	puts( "layout pixels passed" );
	if( argc == 2 && !strcmp( argv[1], "pixels" ) )
		app->PostMessage( M_QUIT );
	else
	{
		display( 0 );
		display( 1 );
		puts( "layout shown" );
	}
	app->Run();
	return 0;
}
