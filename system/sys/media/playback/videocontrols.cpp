/* A transport bar drawn into the same server command batch as the picture.
 * Only the window thread owns the raster, input state and transition. */
#include <media/videocontrols.h>
#include <gui/bitmap.h>
#include <gui/window.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>

using namespace os;

namespace
{
using Clock = std::chrono::steady_clock;
constexpr int slideTimer = 0x56435001, hideTimer = 0x56435002;
constexpr int quieter = 10, mute = 11, louder = 12;
constexpr int height = 56, margin = 16;
constexpr uint32_t accent = 0xff50e3c2, white = 0xfff6f9ff, ink = 0xff11232d;

struct Layout
{
	int x, y, width, left, right;
	bool labels;
	Layout( Rect bounds, float reveal )
	{
		int w = bounds.Width()+1, h = bounds.Height()+1;
		width = std::min( w - 2*margin, 760 );
		if( width < 152 || h < height + margin )
			width = 0;
		x = ( w - width ) / 2;
		y = h - int( ( height + margin ) * reveal + .5f );
		labels = width >= 360;
		left = labels ? 122 : 60;
		right = width - left;
	}

	int hit( Point p ) const
	{
		int dx = int( p.x ) - x, dy = int( p.y ) - y;
		if( !width || dx < 0 || dx >= width || dy < 0 || dy >= height )
			return -1;
		if( dx < 54 ) return VideoControls::PlayPause;
		if( dx >= width-54 ) return VideoControls::Fullscreen;
		if( labels && dy >= 36 && std::abs( dx - width/2 ) <= 60 )
			return dx < width/2-30 ? quieter : dx > width/2+30 ? louder : mute;
		if( dx >= left-8 && dx <= right+8 ) return VideoControls::SeekTo;
		return -1;
	}

	int64_t timeAt( Point p, int64_t duration ) const
	{
		double fraction = std::clamp( ( p.x - x - left ) / ( right - left ), 0.f, 1.f );
		return int64_t( fraction * duration );
	}
};

static void formatTime( char *out, int64_t us )
{
	if( us < 0 )
	{
		snprintf( out, 16, "--:--" );
		return;
	}
	int s = std::min<int64_t>( us/1000000, 359999 );
	if( s >= 3600 )
		snprintf( out, 16, "%d:%02d:%02d", s/3600, s/60%60, s%60 );
	else
		snprintf( out, 16, "%02d:%02d", s/60, s%60 );
}
}

struct VideoControls::Bar
{
	Visibility mode = Automatic;
	float reveal = 0;
	bool showing = false, sliding = false, idle = true;
	Clock::time_point tick;
	int pressed = -1;
	int64_t preview = -1, duration = 0;
	std::unique_ptr<Bitmap> image;
	int width = 0, thumb = -1;
	bool play = false, audioOnly = false;

	void advance( Clock::time_point now )
	{
		float step = std::chrono::duration<float>( now - tick ).count() / .16f;
		tick = now;
		reveal = std::clamp( reveal + ( showing ? step : -step ), 0.f, 1.f );
		sliding = reveal != ( showing ? 1 : 0 );
	}

	// Static artwork. The progress strip is rewritten only when its
	// thumb moves. The previous Paint has completed Sync before reuse.
	bool prepare( const Layout &l, bool showPlay, int position, bool audio )
	{
		bool resized = width != l.width || audioOnly != audio;
		audioOnly = audio;
		if( resized )
		{
			try { image.reset( new Bitmap( l.width, height, CS_RGBA32 ) ); }
			catch( ... ) { return false; }
			width = l.width;
		}
		if( !resized && play == showPlay && thumb == position )
			return true;
		auto pixels = image->LockRaster();
		auto row = [&]( int y ) { return reinterpret_cast<uint32_t *>( pixels + y*image->GetBytesPerRow() ); };
		constexpr uint32_t panel = 0xd5111a28;
		if( resized )
		{
			for( int y = 0; y < height; ++y )
			{
				auto line = row( y );
				int dy = std::max( 0, 13 - std::min( y, height-1-y ) );
				for( int x = 0; x < width; ++x )
				{
					int dx = std::max( 0, 13 - std::min( x, width-1-x ) );
					int r2 = dx*dx + dy*dy;
					bool edge = r2 > 144 || !x || !y || x == width-1 || y == height-1;
					line[x] = r2 > 169 ? 0 : edge ? 0xa4556676 : panel;
				}
			}
			for( int y = -9; y <= 9; ++y )
				for( int x = -10; x <= 10; ++x )
					if( audio ? abs( y ) <= 6 && abs( x ) <= 6 :
					    ( abs( y ) >= 8 && abs( x ) >= 4 ) || ( abs( x ) >= 9 && abs( y ) >= 3 ) )
						row( 28+y )[width-28+x] = white;
		}
		if( resized || play != showPlay )
		{
			play = showPlay;
			for( int y = -17; y <= 17; ++y )
				for( int x = -17; x <= 17; ++x )
				{
					bool triangle = x >= -4 && x + 3*abs( y )/2 <= 8;
					bool bars = abs( x ) >= 2 && abs( x ) <= 5 && abs( y ) <= 7;
					if( x*x + y*y <= 17*17 )
						row( 28+y )[28+x] = ( play ? triangle : bars ) ? ink : accent;
				}
		}
		if( resized || thumb != position )
		{
			thumb = position;
			for( int y = -6; y <= 6; ++y )
			{
				auto line = row( 28+y );
				std::fill( line+l.left-6, line+l.right+7, panel );
				if( y >= -2 && y < 2 )
				{
					std::fill( line+l.left, line+thumb, accent );
					std::fill( line+thumb, line+l.right+1, 0xff657586 );
				}
				for( int x = -6; x <= 6; ++x )
					if( x*x + y*y <= 36 )
						line[thumb+x] = white;
			}
		}
		image->UnlockRaster();
		return true;
	}
};

VideoControls::VideoControls( const Rect &frame ) : VideoView( frame ), bar( new Bar ) {}
VideoControls::~VideoControls() { Close(); delete bar; }

void VideoControls::Close()
{
	if( GetWindow() )
	{
		GetWindow()->RemoveTimer( this, hideTimer );
		GetWindow()->RemoveTimer( this, slideTimer );
	}
	Visibility mode = bar->mode;
	*bar = Bar{};
	bar->mode = mode;
	bar->reveal = mode == Visible ? 1 : 0;
	VideoView::Close();
}

void VideoControls::FrameSized( const Point &delta )
{
	if( bar->pressed >= 0 )
		RevealControls();
	bar->pressed = -1;
	bar->preview = -1;
	VideoView::FrameSized( delta );
}

void VideoControls::UpdateBar()
{
	Layout l( GetBounds(), 1 );
	if( l.width && GetWindow() && IsVisible() )
	{
		Invalidate( Rect( l.x, l.y, l.x+l.width-1, GetBounds().bottom ) );
		Flush();
	}
}

void VideoControls::SetControls( Visibility mode )
{
	if( GetWindow() )
	{
		GetWindow()->RemoveTimer( this, hideTimer );
		GetWindow()->RemoveTimer( this, slideTimer );
	}
	bar->mode = mode;
	bar->showing = bar->sliding = false;
	bar->pressed = -1;
	bar->preview = -1;
	bar->reveal = mode == Visible ? 1 : 0;
	UpdateBar();
}

void VideoControls::Animate( bool show )
{
	if( !GetWindow() )
		return;
	if( bar->showing != show )
	{
		bar->showing = show;
		bar->tick = Clock::now();
		bar->sliding = bar->reveal != ( show ? 1 : 0 );
		if( bar->sliding )
			GetWindow()->AddTimer( this, slideTimer, bar->idle ? 16000 : 40000 );
	}
}

float VideoControls::ControlsReveal() const { return bar->reveal; }

void VideoControls::RevealControls()
{
	if( bar->mode != Automatic || !GetWindow() )
		return;
	Animate( true );
	GetWindow()->AddTimer( this, hideTimer, 2500000 );
}

void VideoControls::TimerTick( int id )
{
	if( id == hideTimer )
	{
		if( bar->pressed < 0 )
			Animate( false );
	}
	else if( id == slideTimer )
	{
		// Prefer a normal video paint. Request just the band when
		// paused or no picture arrived in the last 40 ms.
		if( !bar->sliding )
			return;
		auto now = Clock::now();
		if( bar->idle || now - bar->tick >= std::chrono::milliseconds( 40 ) )
		{
			bar->advance( now );
			UpdateBar();
		}
		if( bar->sliding )
			GetWindow()->AddTimer( this, slideTimer, bar->idle ? 16000 : 40000 );
	}
	else
		VideoView::TimerTick( id );
}

void VideoControls::MouseMove( const Point &pos, int code, uint32_t buttons, Message *data )
{
	if( bar->pressed == SeekTo )
	{
		bar->preview = Layout( GetBounds(), 1 ).timeAt( pos, bar->duration );
		UpdateBar();
	}
	else if( code == MOUSE_INSIDE || code == MOUSE_ENTERED )
		RevealControls();
}

void VideoControls::MouseDown( const Point &pos, uint32_t buttons )
{
	MakeFocus();
	RevealControls();
	if( buttons != 1 || !bar->image || bar->reveal < 1 )
		return;
	Layout l( GetBounds(), 1 );
	bar->pressed = l.hit( pos );
	if( bar->pressed == SeekTo )
	{
		if( bar->duration <= 0 )
			bar->pressed = -1;
		else
		{
			bar->preview = l.timeAt( pos, bar->duration );
			UpdateBar();
		}
	}
}

void VideoControls::MouseUp( const Point &pos, uint32_t buttons, Message *data )
{
	if( buttons != 1 || bar->pressed < 0 )
		return;
	Layout l( GetBounds(), 1 );
	int action = bar->pressed;
	bar->pressed = -1;
	bar->preview = -1;
	RevealControls();
	UpdateBar();
	if( action >= quieter && action == l.hit( pos ) )
	{
		auto stats = Stats();
		if( stats.audio.rate )
			Volume( stats.volume + ( action - mute ) * 5, action == mute && !stats.muted );
	}
	else if( action == SeekTo || action == l.hit( pos ) )
		ControlInvoked( action == Fullscreen && bar->audioOnly ? StopAudio : Action( action ), action == SeekTo ? l.timeAt( pos, bar->duration ) : 0 );
}

void VideoControls::PaintOverlay( const VideoOverlayFrame &frame )
{
	bar->idle = frame.paused || frame.finished;
	if( bar->sliding )
		bar->advance( Clock::now() );
	if( bar->reveal > 0 )
		DrawControls( frame, bar->reveal );
}

void VideoControls::DrawControls( const VideoOverlayFrame &frame, float reveal )
{
	Layout l( GetBounds(), std::clamp( reveal, 0.f, 1.f ) );
	if( !l.width || l.y > GetBounds().bottom )
		return;
	// Leave a frame at the end so seek preroll can find a picture.
	bar->duration = std::max<int64_t>( 0, frame.durationUs - frame.frameUs - 1 );
	int64_t time = frame.seekUs >= 0 ? frame.seekUs : frame.playbackUs;
	if( bar->preview >= 0 )
		time = bar->preview;
	double fraction = frame.durationUs > 0 ? std::clamp( double( time ) / frame.durationUs, 0., 1. ) : 0;
	if( !bar->prepare( l, frame.paused || frame.finished, l.left + int( fraction * ( l.right-l.left ) ), frame.audioOnly ) )
		return;
	SetDrawingMode( DM_BLEND );
	auto src = bar->image->GetBounds();
	DrawBitmap( bar->image.get(), src, src + Point( l.x, l.y ) );
	if( l.labels )
	{
		SetDrawingMode( DM_OVER );
		SetFgColor( Color32_s( white ) );
		char text[16];
		formatTime( text, time );
		DrawString( Point( l.x+56,l.y+33 ), text );
		formatTime( text, frame.durationUs );
		DrawString( Point( l.x+l.right+14,l.y+33 ), text );
		int center = l.x + l.width/2;
		if( frame.hasAudio )
		{
			DrawString( Point( center-48,l.y+49 ), "-" );
			DrawString( Point( center+42,l.y+49 ), "+" );
			snprintf( text, sizeof text, "%d%%", frame.volume );
			DrawString( Point( center-16,l.y+49 ), frame.muted ? "Mute" : text );
		}
		else if( frame.audioError )
			DrawString( Point( center-38,l.y+49 ), frame.audioError == -EBUSY ? "Audio busy" : "No audio" );
	}
}
