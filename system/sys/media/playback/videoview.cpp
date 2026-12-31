/* A single outstanding presentation. The window owns both shared bitmaps.
 * The worker can write only the retired slot, after the last Sync. */
#include <media/videoview.h>
#include <media/playback.h>
#include <gui/bitmap.h>
#include <gui/window.h>
#include <util/message.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

using namespace os;
using namespace std::chrono;
using Clock = steady_clock;
using Lock = std::unique_lock<std::mutex>;
static constexpr uint32_t resizeSlot = 0x56494401, present = 0x56494402, complete = 0x56494403;
static int64_t since( Clock::time_point t ) { return duration_cast<microseconds>( Clock::now() - t ).count(); }

struct VideoView::State
{
	struct Slot
	{
		std::unique_ptr<Bitmap> image;
		int w = 0, h = 0;
		double ratio = 1;
		int64_t pts = 0, frameUs = 0;
	};
	Slot slots[2];
	int front = -1, pending = -1, allocate = -1;
	int width = 0, height = 0;
	std::mutex mutex;
	std::condition_variable changed;
	std::thread worker;
	Window *window = nullptr;
	VideoView *view = nullptr;
	VideoOptions options;
	VideoStats stats;
	bool notified = false;
	bool stop = false, paused = false, active = true, reset = true;
	int64_t seek = -1, requested = -1;
	Clock::time_point started, anchor;
	int64_t base = 0, durationUs = 0;

	bool interrupted() const { return stop || seek >= 0 || stats.error; }
	bool playing() const { return active && !paused; }

	bool post( Lock &lock, uint32_t code )
	{
		lock.unlock();
		int rc = window->PostMessage( code, view );
		lock.lock();
		if( rc < 0 && code != complete )
			stats.error = -EIO;
		return rc >= 0;
	}

	// Do not let a long occlusion build up a backlog. There is no timer
	// while a frame is waiting for an expose or the user has paused.
	void ready( Lock &lock )
	{
		changed.wait( lock, [&]{ return interrupted() || ( playing() && pending < 0 ); } );
	}

	Clock::time_point deadline( int64_t pts )
	{
		// Treat large discontinuities as a new timeline. Keep arithmetic
		// bounded even for damaged timestamps near the signed limits.
		if( reset || pts < base || uint64_t( pts ) - uint64_t( base ) > 86400000000ULL )
		{
			anchor = Clock::now();
			base = pts;
			reset = false;
		}
		return anchor + microseconds( pts - base );
	}

	int run( const std::string &path )
	{
		Playback decoder;
		PlaybackFrame frame;
		VideoConverter converter;
		int rc = decoder.Open( path.c_str() );
		if( rc < 0 )
			return rc;
		Lock lock( mutex );
		durationUs = decoder.DurationUs();
		int count = 0;
		auto end = Clock::now();
		auto last = end;
		while( !stop && !stats.error )
		{
			ready( lock );
			if( stop || stats.error )
				break;
			if( seek >= 0 )
			{
				auto target = seek;
				seek = -1;
				reset = true;
				count = 0;
				lock.unlock();
				rc = decoder.Seek( target );
				lock.lock();
				if( rc < 0 )
					return rc;
				continue;
			}
			lock.unlock();
			rc = options.frameLimit && count >= options.frameLimit ? 0 : decoder.Next( frame );
			lock.lock();
			if( interrupted() )
				continue;
			if( rc <= 0 )
			{
				if( rc < 0 || !count )
					return rc < 0 ? rc : -ENODATA;
				if( options.paced )
					changed.wait_until( lock, end, [&]{ return interrupted() || !playing(); } );
				if( interrupted() || !playing() )
					continue;
				return 0;
			}
			if( frame.GetFormat() != PlaybackFrame::YUV420P )
				continue;
			ready( lock );
			if( interrupted() )
				continue;
			++count;
			auto pts = frame.TimeUs();
			auto duration = microseconds( frame.DurationUs() > 0 ? std::min<int64_t>( frame.DurationUs(), 86400000000LL ) : 40000 );
			if( options.paced && Clock::now() >= deadline( pts ) + duration )
			{
				// A silent session can slow its clock if decoding alone
				// cannot keep up. Never discard an entire long sequence.
				if( since( last ) < 100000 )
				{
					++stats.dropped;
					continue;
				}
				++stats.rebased;
				reset = true;
			}
			auto src = frame.Picture();
			int w = width, h = height;
			if( !src.Fit( w,h ) )
				return -EINVAL;
			if( options.serverUpscale && w >= src.width && h >= src.height )
			{
				w = src.width;
				h = src.height;
			}
			int back = front == 0 ? 1 : 0;
			auto &slot = slots[back];
			if( !slot.image || slot.w != w || slot.h != h )
			{
				slot.w = w;
				slot.h = h;
				allocate = back;
				if( !post( lock, resizeSlot ) )
					break;
				changed.wait( lock, [&]{ return stop || allocate < 0; } );
				if( interrupted() )
					continue;
			}
			slot.ratio = double( src.width ) * src.aspectNum / ( double( src.height ) * src.aspectDen );
			slot.pts = pts;
			slot.frameUs = duration.count();
			lock.unlock();
			auto t = Clock::now();
			int stride = slot.image->GetBytesPerRow();
			rc = converter.Convert( src, slot.image->LockRaster(), size_t( stride )*h, stride,
			                        w, h, VideoConverter::RGB32, options.filter );
			slot.image->UnlockRaster();
			auto elapsed = since( t );
			frame.Release();
			lock.lock();
			if( rc < 0 )
				return rc;
			stats.convertUs += elapsed;
			if( count == 1 )
				reset = true;
			++stats.converted;
			while( !interrupted() )
			{
				ready( lock );
				if( interrupted() || !options.paced )
					break;
				auto due = deadline( pts );
				end = due + duration;
				if( Clock::now() >= due )
					break;
				changed.wait_until( lock, due );
			}
			if( interrupted() )
				continue;
			pending = back;
			auto sent = Clock::now();
			if( !post( lock, present ) )
				break;
			ready( lock );
			last = Clock::now();
			if( since( sent ) > 250000 )
				reset = true;
		}
		return stats.error;
	}
};

VideoView::VideoView( const Rect &frame ) :
	View( frame, "video", CF_FOLLOW_ALL, WID_WILL_DRAW | WID_FULL_UPDATE_ON_RESIZE ), state( new State )
{
	SetEraseColor( 0,0,0 );
	SetFgColor( 0,0,0 );
}

VideoView::~VideoView() { Close(); delete state; }
void VideoView::DetachedFromWindow() { Close(); View::DetachedFromWindow(); }

int VideoView::Open( const char *path, const VideoOptions &options )
{
	if( !GetWindow() || !path || !*path || options.frameLimit < 0 )
		return -EINVAL;
	Close();
	auto s = state;
	Lock lock( s->mutex );
	s->notified = s->stop = s->paused = false;
	s->reset = true;
	s->stats = {};
	s->durationUs = 0;
	s->seek = s->requested = -1;
	s->options = options;
	s->view = this;
	s->window = GetWindow();
	s->width = GetBounds().Width() + 1;
	s->height = GetBounds().Height() + 1;
	s->started = Clock::now();
	try
	{
		s->worker = std::thread( [s, name = std::string( path )] {
			for( ;; )
			{
				int result = s->run( name );
				Lock guard( s->mutex );
				// A seek can arrive while the decoder is closing at EOF.
				if( !result && !s->stop && s->seek >= 0 )
					continue;
				s->stats.error = result;
				s->stats.finished = true;
				s->changed.notify_all();
				if( !s->stop )
					s->post( guard, complete );
				break;
			}
		} );
	}
	catch( const std::exception & ) { return -EAGAIN; }
	return 0;
}

void VideoView::Close()
{
	auto s = state;
	if( !s->worker.joinable() )
		return;
	{
		Lock lock( s->mutex );
		s->stop = true;
		s->changed.notify_all();
	}
	s->worker.join();
	s->front = s->pending = s->allocate = -1;
	for( auto &slot : s->slots )
		slot = {};
	if( GetWindow() )
		Invalidate();
}

void VideoView::FrameSized( const Point &delta )
{
	View::FrameSized( delta );
	Lock lock( state->mutex );
	state->width = GetBounds().Width() + 1;
	state->height = GetBounds().Height() + 1;
}

void VideoView::Pause( bool paused )
{
	Lock lock( state->mutex );
	state->paused = paused;
	state->reset = true;
	state->changed.notify_all();
	if( state->front >= 0 || ( !paused && state->pending >= 0 ) )
	{
		Invalidate();
		Flush();
	}
}

void VideoView::SetActive( bool active )
{
	Lock lock( state->mutex );
	state->active = active;
	state->reset = true;
	state->changed.notify_all();
	if( active && state->pending >= 0 )
	{
		Invalidate();
		Flush();
	}
}

bool VideoView::Seek( int64_t us )
{
	Lock lock( state->mutex );
	if( !state->worker.joinable() || state->stats.finished )
		return false;
	state->seek = state->requested = std::max<int64_t>( us, 0 );
	state->pending = -1;
	state->changed.notify_all();
	if( state->paused && state->front >= 0 )
	{
		Invalidate();
		Flush();
	}
	return true;
}

VideoStats VideoView::Stats() const
{
	Lock lock( state->mutex );
	return state->stats;
}

bool VideoView::WaitForEnd( int timeout ) const
{
	Lock lock( state->mutex );
	return state->changed.wait_for( lock, seconds( timeout ), [&]{ return state->stats.finished; } );
}

void VideoView::HandleMessage( Message *msg )
{
	auto s = state;
	if( msg->GetCode() == resizeSlot )
	{
		Lock lock( s->mutex );
		if( s->allocate < 0 )
			return;
		auto &slot = s->slots[s->allocate];
		try
		{
			slot.image.reset( new Bitmap( slot.w, slot.h, CS_RGB32,
				Bitmap::SHARE_FRAMEBUFFER | Bitmap::NO_ALPHA_CHANNEL ) );
		}
		catch( ... ) { s->stats.error = -ENOMEM; }
		s->allocate = -1;
		s->changed.notify_all();
	}
	else if( msg->GetCode() == complete )
	{
		Lock lock( s->mutex );
		if( !s->stop && s->stats.finished && !s->notified )
		{
			s->notified = true;
			int error = s->stats.error;
			lock.unlock();
			PlaybackEnded( error );
		}
	}
	else if( msg->GetCode() == present )
	{
		Invalidate();
		Flush();
	}
	else
		View::HandleMessage( msg );
}

void VideoView::Paint( const Rect &update )
{
	// An invalidation can already be in the window queue when Hide
	// reaches the server. Keep the pending slot until a visible paint.
	if( !IsVisible() )
		return;
	auto s = state;
	Lock lock( s->mutex );
	bool fresh = s->pending >= 0 && s->playing();
	if( fresh )
	{
		s->front = s->pending;
		s->requested = -1;
	}
	auto bounds = GetBounds();
	if( s->front < 0 )
	{
		FillRect( bounds );
		return;
	}
	auto &slot = s->slots[s->front];
	VideoOverlayFrame overlay{ {}, slot.pts, slot.frameUs, s->durationUs, s->requested, s->paused, s->stats.finished };
	auto start = Clock::now();
	lock.unlock();
	int w = bounds.Width()+1, h = bounds.Height()+1;
	int dw = std::max( 1, int( std::min( double( w ), h * slot.ratio + .5 ) ) );
	int dh = std::max( 1, int( std::min( double( h ), w / slot.ratio + .5 ) ) );
	int x = (w-dw)/2, y = (h-dh)/2;
	if( x ) FillRect( Rect( 0,0,x-1,h-1 ) );
	if( x+dw < w ) FillRect( Rect( x+dw,0,w-1,h-1 ) );
	if( y ) FillRect( Rect( x,0,w-1,y-1 ) );
	if( y+dh < h ) FillRect( Rect( x,y+dh,w-1,h-1 ) );
	overlay.picture = Rect( x,y,x+dw-1,y+dh-1 );
	DrawBitmap( slot.image.get(), slot.image->GetBounds(), overlay.picture );
	PaintOverlay( overlay );
	SetDrawingMode( DM_COPY );
	if( GetFgColor() != Color32_s( 0,0,0,255 ) )
		SetFgColor( 0,0,0 );
	GetWindow()->Sync();
	lock.lock();
	if( fresh )
	{
		s->pending = -1;
		s->stats.lastUs = since( s->started );
		if( !s->stats.displayed++ )
			s->stats.firstUs = s->stats.lastUs;
		s->stats.drawUs += since( start );
		s->stats.positionUs = slot.pts;
		s->stats.width = slot.w;
		s->stats.height = slot.h;
		s->changed.notify_all();
	}
	else
		++s->stats.repaints;
}
