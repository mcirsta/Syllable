/* A single outstanding presentation. The window owns both shared bitmaps.
 * The worker can write only the retired slot, after the last Sync. */
#ifdef PLAYBACK_TRACE
#include "playback_trace.h"
#endif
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
static constexpr uint32_t resizeSlot = 0x56494401, present = 0x56494402, complete = 0x56494403,
                          opened = 0x56494404, retired = 0x56494405;
static int64_t since( Clock::time_point t ) { return duration_cast<microseconds>( Clock::now() - t ).count(); }

#ifdef VIDEO_TIMINGS
// Linked only into the manual pacing test.
void recordPresentation( int, int, int64_t, int64_t, int64_t, int64_t, int64_t, int64_t );
#endif

struct VideoView::State
{
	struct Slot
	{
		std::unique_ptr<Bitmap> image;
		int w = 0, h = 0;
		double ratio = 1;
		int64_t pts = 0, frameUs = 0;
	};
#ifdef VIDEO_TIMINGS
	Clock::time_point posted;
	int64_t conversion;
#endif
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
	MediaInfo info;
	std::string file, nextFile;
	VideoOptions nextOptions;
	bool retiring = false, announced = false;
	std::unique_ptr<AudioSession> sound;
	std::atomic<bool> cancel{ false };
	bool primed = false, tail = false, preview = false, drained = false;
	bool notified = false;
	bool stop = false, paused = false, active = true, reset = true;
	int64_t seek = -1, requested = -1;
	Clock::time_point started, anchor;
	int64_t base = 0, durationUs = 0;

	bool interrupted() const { return stop || seek >= 0 || stats.error; }
	bool playing() const { return active && ( !paused || preview ); }
	bool advancing() const
	{
		// Prime the first picture even on an inactive desktop. Once the
		// audio ends, a genuine video tail can advance independently.
		return playing() || ( sound && !paused && ( !primed || drained ) );
	}

	int64_t playbackTime( const AudioStats &audio, int64_t picture ) const
	{
		if( requested >= 0 && ( seek >= 0 || !primed || paused ) )
			return requested;
		if( !audio.rate || !audio.finished )
			return audio.rate ? audio.timeUs : picture;
		return std::max( audio.timeUs, picture );
	}

	bool post( Lock &lock, uint32_t code )
	{
		lock.unlock();
		int rc = window->PostMessage( code, view );
		lock.lock();
		if( rc < 0 && code != complete )
			stats.error = -EIO;
		return rc >= 0;
	}

	// Keep just one pending picture. Audio completion wakes the view
	// even if no expose arrives. A paused view has no deadline.
	void ready( Lock &lock )
	{
		while( !interrupted() && ( !advancing() || pending >= 0 ) )
		{
			// A covered window may never acknowledge the last picture.
			// Never retire a slot already in Paint, or a paused preview.
			if( drained && !paused && pending >= 0 && pending != front )
			{
				auto &slot = slots[pending];
				auto expires = deadline( slot.pts ) + microseconds( slot.frameUs );
				if( expires <= Clock::now() )
				{
					pending = -1;
					continue;
				}
				changed.wait_until( lock, expires );
			}
			else
				changed.wait( lock );
		}
	}

	// Collapse bursts of preview requests. A replacement
	// or stop wakes this wait immediately. Never postpone the first seek
	// by more than one short interval. Playing seeks run immediately.
	int64_t takeSeek( Lock &lock )
	{
		if( paused )
			changed.wait_for( lock, milliseconds( 15 ), [&]{ return stop || stats.error; } );
		auto target = seek;
		seek = -1;
		return stop || stats.error ? -1 : target;
	}

	Clock::time_point deadline( int64_t pts )
	{
		if( sound && !tail )
		{
			auto clock = sound->Stats();
			if( !clock.finished )
			{
				int64_t delta = std::clamp<int64_t>( pts, 0, 86400000000LL ) - clock.timeUs;
				return Clock::now() + microseconds( delta );
			}
			// When video outlasts the audio, continue from the last
			// consumed sample. A slow picture must never reset live audio.
			tail = true;
			base = clock.timeUs;
			anchor = Clock::now();
			reset = false;
			if( pts < base )
				return anchor + microseconds( pts - base );
		}
		if( tail && !reset && pts < base )
			return anchor + microseconds( pts - base );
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

	// The audio feeder drives progress. There is no video decoder, frame
	// queue or raster in this mode. Wake only on second boundaries and
	// control changes, even for a minimized player.
	int audioOnly( Lock &lock )
	{
		primed = true;
		while( !stop && !stats.error )
		{
			if( seek >= 0 )
			{
				auto target = takeSeek( lock );
				if( target < 0 )
					break;
				lock.unlock();
				int rc = sound->Seek( target, true );
				lock.lock();
				if( rc < 0 )
					return rc;
				if( interrupted() )
					continue;
				requested = -1;
			}
			auto pos = sound->Stats();
			stats.positionUs = pos.timeUs;
			if( pos.finished )
				return pos.error;
			if( active && !post( lock, present ) )
				break;
			if( interrupted() )
				continue;
			sound->Pause( paused );
			if( paused )
				changed.wait( lock, [&]{ return interrupted() || !paused; } );
			else
			{
				lock.unlock();
				sound->WaitForTail( pos.timeUs / 1000000 );
				lock.lock();
			}
		}
		return stats.error;
	}

	int run( const std::string &path )
	{
#ifdef PLAYBACK_TRACE
		trace::stats.worker = trace::now();
#endif
		Playback decoder;
		bool audible = options.paced && options.audio;
		int rc = decoder.Open( path.c_str(), 0, audible ? Playback::Presentation : Playback::VideoOnly,
		                       options.videoIndex, options.audioIndex, 0, &cancel );
		if( rc < 0 )
			return rc;
#ifdef PLAYBACK_TRACE
		trace::stats.opened = trace::now();
#endif
		std::unique_ptr<AudioSession> session;
		bool audioFile = decoder.Info().video < 0;
		if( audible && decoder.HasAudio() )
		{
			try { session.reset( new AudioSession ); }
			catch( const std::exception & ) { return -ENOMEM; }
			if( !audioFile )
				session->OnFinish( []( void *context ) {
					auto s = static_cast<State *>( context );
					Lock guard( s->mutex );
					s->drained = true;
					s->changed.notify_all();
				}, this );
			rc = session->Open( path.c_str(), options.output, true, decoder.Info().audio, &cancel, options.audioDevice );
			if( rc < 0 )
				session.reset();
		}
		Lock lock( mutex );
		if( stop )
			return 0;
#ifdef PLAYBACK_TRACE
		trace::stats.session = trace::now();
#endif
		info = decoder.Info();
		stats.audioOnly = audioFile;
		primed = tail = drained = false;
		sound = std::move( session );
		if( sound )
			sound->Volume( stats.volume, stats.muted );
		else
			stats.audio.error = rc;
		durationUs = decoder.DurationUs();
		if( audioFile && !sound )
			return rc < 0 ? rc : -ENODATA;
		if( !post( lock, opened ) )
			return stats.error;
		if( audioFile )
		{
			decoder.Close();
			return audioOnly( lock );
		}
		PlaybackFrame frame;
		VideoConverter converter;
		int count = 0;
		int64_t observed = -1, previousLag = 0;
		auto videoEnd = decoder.VideoEndUs();
		auto end = Clock::now();
		auto last = end;
		while( !stop && !stats.error )
		{
			ready( lock );
			if( stop || stats.error )
				break;
			if( seek >= 0 )
			{
				auto target = takeSeek( lock );
				if( target < 0 )
					break;
				reset = preview = true;
				primed = tail = false;
				observed = -1;
				count = 0;
				lock.unlock();
				rc = sound ? sound->Seek( target, true ) : 0;
				lock.lock();
				drained = sound && sound->Stats().finished;
				if( interrupted() )
					continue;
				if( rc >= 0 )
				{
					lock.unlock();
					rc = decoder.Seek( target );
					lock.lock();
				}
				if( rc < 0 )
					return rc;
				continue;
			}
			lock.unlock();
#ifdef PLAYBACK_TRACE
			auto readStart = Clock::now();
#endif
			rc = options.frameLimit && count >= options.frameLimit ? 0 : decoder.Next( frame );
#ifdef PLAYBACK_TRACE
			if( !count ) trace::stats.decoded = trace::now();
			trace::stats.next.add( since( readStart ) );
			trace::stats.waits[trace::resumed.load()].add( since( readStart ) );
#endif
			lock.lock();
			if( interrupted() )
				continue;
			if( rc <= 0 )
			{
				if( rc < 0 || !count )
					return rc < 0 ? rc : -ENODATA;
				if( options.paced )
					changed.wait_until( lock, end, [&]{ return interrupted() || !advancing(); } );
				if( interrupted() || !advancing() )
					continue;
				if( sound && !options.frameLimit )
				{
					lock.unlock();
					sound->WaitForTail();
					lock.lock();
					if( interrupted() || !advancing() || !sound->Stats().finished )
						continue;
					return sound->Stats().error;
				}
				return 0;
			}
			if( frame.GetFormat() != PlaybackFrame::YUV420P && frame.GetFormat() != PlaybackFrame::YUV420P10 )
				continue;
			ready( lock );
			if( interrupted() )
				continue;
			++count;
			auto pts = frame.TimeUs();
			if( sound && ( pts < 0 || pts > 86400000000LL ) )
				return -ERANGE;
			auto duration = microseconds( frame.DurationUs() > 0 ? std::min<int64_t>( frame.DurationUs(), 86400000000LL ) : 40000 );
			auto lag = !preview && options.paced ? since( deadline( pts ) ) : int64_t( 0 );
			bool overdue = lag >= duration.count();
			if( drained && primed && !paused && !preview && !options.frameLimit )
			{
				auto clock = sound->Stats();
				if( clock.error )
					return clock.error;
				// Only abandon an obsolete backlog when the selected track
				// is known to have ended. Unknown lengths decode through EOF.
				if( ( overdue || !active ) && videoEnd > 0 && clock.timeUs >= videoEnd )
					return 0;
			}
			if( sound )
			{
				// Flushing references can be slower than decoding after one
				// stall. Only jump if lag persists without shrinking over
				// 200 ms of actual audio progress.
				int64_t recover = -1;
				if( !overdue || lag < 500000 || tail || options.frameLimit )
					observed = -1;
				else
				{
					auto clock = sound->Stats().timeUs;
					if( observed < 0 || clock-observed >= 200000 )
					{
						if( observed >= 0 && lag >= previousLag )
							recover = clock;
						observed = clock;
						previousLag = lag;
					}
				}
				decoder.CatchUp( overdue, recover );
			}
			if( overdue )
			{
				// A silent session can slow its clock if decoding alone
				// cannot keep up. Never discard an entire long sequence.
				if( sound || since( last ) < 100000 )
				{
#ifdef PLAYBACK_TRACE
					trace::stats.lateDecode.add( since( deadline( pts ) ) );
#endif
					++stats.dropped;
					continue;
				}
				++stats.rebased;
				reset = true;
			}
			if( drained && !active )
			{
				end = deadline( pts ) + duration;
				changed.wait_until( lock, end, [&]{ return interrupted() || paused || active; } );
				if( interrupted() || ( !active && !paused ) )
					continue;
				ready( lock );
				if( interrupted() )
					continue;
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
#ifdef PLAYBACK_TRACE
			if( count == 1 ) trace::stats.allocating = trace::now();
#endif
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
#ifdef PLAYBACK_TRACE
			if( count == 1 ) trace::stats.raster = trace::now();
#endif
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
#ifdef PLAYBACK_TRACE
			if( count == 1 ) trace::stats.converted = trace::now();
			trace::stats.conversion.add( elapsed );
			if( trace::stats.conversion.count == 2 )
				trace::stats.second = elapsed;
#endif
			stats.convertUs += elapsed;
			if( count == 1 )
				reset = true;
			++stats.converted;
			while( !interrupted() )
			{
				ready( lock );
				if( interrupted() || !options.paced || paused )
					break;
				if( sound && !primed )
				{
#ifdef PLAYBACK_TRACE
					if( count == 1 && getenv( "PACE_PRIME" ) )
					{
						lock.unlock();
						auto begin = trace::now();
						trace::stats.primed = decoder.PrimeVideo();
						trace::stats.prime = trace::now()-begin;
						lock.lock();
						if( interrupted() || paused )
							break;
					}
					trace::stats.audioStart = trace::now();
					trace::resumed = true;
#endif
					sound->Pause( false );
					primed = true;
				}
				auto due = deadline( pts );
				end = due + duration;
				if( Clock::now() + microseconds( sound ? 500 : 0 ) >= due )
					break;
				changed.wait_until( lock, due );
#ifdef PLAYBACK_TRACE
				if( Clock::now() > due )
					trace::stats.wake.add( since( due ) );
#endif
			}
			if( interrupted() )
				continue;
			pending = back;
			auto sent = Clock::now();
#ifdef VIDEO_TIMINGS
			posted = sent;
			conversion = elapsed;
#endif
			if( !post( lock, present ) )
				break;
			ready( lock );
			last = Clock::now();
			if( !sound && since( sent ) > 250000 )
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
	s->notified = s->stop = s->announced = false;
	s->cancel = false;
	s->paused = options.startPaused;
	s->preview = options.startPaused;
	s->info = {};
	s->file = path;
	s->reset = true;
	int volume = s->stats.volume;
	bool muted = s->stats.muted;
	s->stats = {};
	s->stats.volume = volume;
	s->stats.muted = muted;
	s->durationUs = 0;
	s->seek = s->requested = options.startUs > 0 ? options.startUs : -1;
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
				int result;
				try { result = s->run( name ); }
				catch( const std::bad_alloc & ) { result = -ENOMEM; }
				Lock guard( s->mutex );
				if( s->sound )
				{
					s->stats.audio = s->sound->Stats();
					auto old = std::move( s->sound );
					guard.unlock();
					old.reset();
					guard.lock();
				}
				// A seek can arrive while the decoder is closing at EOF.
				if( !result && !s->stop && s->seek >= 0 )
					continue;
				s->stats.error = s->stop ? 0 : result;
				s->stats.finished = true;
				s->changed.notify_all();
				if( !s->stop )
					s->post( guard, complete );
				else if( s->retiring )
					s->post( guard, retired );
				break;
			}
		} );
	}
	catch( const std::exception & ) { return -EAGAIN; }
	lock.unlock();
	PlaybackChanged( Opening );
	return 0;
}

MediaInfo VideoView::Info() const
{
	Lock lock( state->mutex );
	return state->info;
}

void VideoView::Load( const char *path, const VideoOptions &options )
{
	auto s = state;
	Lock lock( s->mutex );
	if( s->worker.joinable() && !s->stats.finished )
	{
		s->nextFile = path ? path : "";
		s->nextOptions = options;
		s->retiring = s->stop = true;
		s->cancel = true;
		if( s->sound )
			s->sound->Pause( true );
		s->changed.notify_all();
		return;
	}
	lock.unlock();
	if( path && *path )
	{
		int rc = Open( path, options );
		if( rc < 0 )
			PlaybackEnded( rc );
	}
	else
	{
		Close();
		PlaybackChanged( Stopped );
	}
}

void VideoView::Stop() { Load( nullptr ); }

void VideoView::Restart()
{
	auto path = state->file;
	auto options = state->options;
	options.startUs = 0;
	options.startPaused = false;
	if( !path.empty() )
		Load( path.c_str(), options );
}

void VideoView::Close()
{
	auto s = state;
	if( !s->worker.joinable() )
		return;
	{
		Lock lock( s->mutex );
		s->retiring = false;
		s->nextFile.clear();
		s->stop = true;
		s->cancel = true;
		if( s->sound )
			s->sound->Pause( true );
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
	if( state->sound && state->primed && state->seek < 0 )
		state->sound->Pause( paused );
	state->reset = true;
	state->changed.notify_all();
	if( state->stats.audioOnly || state->front >= 0 || ( !paused && state->pending >= 0 ) )
	{
		Invalidate();
		Flush();
	}
	lock.unlock();
	PlaybackChanged( paused ? Paused : Playing );
}

void VideoView::Volume( int percent, bool muted )
{
	Lock lock( state->mutex );
	state->stats.volume = std::clamp( percent, 0, 100 );
	state->stats.muted = muted;
	if( state->sound )
		state->sound->Volume( state->stats.volume, muted );
	Invalidate();
	Flush();
}

void VideoView::SetActive( bool active )
{
	Lock lock( state->mutex );
	state->active = active;
	state->reset = true;
	state->changed.notify_all();
	if( active && ( state->stats.audioOnly || state->pending >= 0 ) )
	{
		Invalidate();
		Flush();
	}
}

bool VideoView::Seek( int64_t us )
{
	Lock lock( state->mutex );
	if( !state->worker.joinable() || state->stop || state->stats.finished )
		return false;
	state->seek = state->requested = std::max<int64_t>( us, 0 );
	state->pending = -1;
	if( state->sound )
		state->sound->Pause( true );
	state->changed.notify_all();
	if( state->paused && ( state->stats.audioOnly || state->front >= 0 ) )
	{
		Invalidate();
		Flush();
	}
	return true;
}

VideoStats VideoView::Stats() const
{
	Lock lock( state->mutex );
	auto stats = state->stats;
	stats.paused = state->paused;
	if( state->sound )
		stats.audio = state->sound->Stats();
	if( stats.audioOnly )
		stats.positionUs = stats.audio.timeUs;
	stats.playbackUs = state->playbackTime( stats.audio, stats.positionUs );
	return stats;
}

bool VideoView::WaitForEnd( int timeout ) const
{
	Lock lock( state->mutex );
	return state->changed.wait_for( lock, seconds( timeout ), [&]{ return state->stats.finished; } );
}

void VideoView::HandleMessage( Message *msg )
{
	auto s = state;
	if( msg->GetCode() == retired )
	{
		Lock lock( s->mutex );
		if( !s->retiring || !s->stats.finished )
			return;
		auto file = std::move( s->nextFile );
		auto options = s->nextOptions;
		lock.unlock();
		Load( file.c_str(), options );
	}
	else if( msg->GetCode() == opened )
	{
		Lock lock( s->mutex );
		if( s->stop || s->announced || s->info.tracks.empty() )
			return;
		s->announced = true;
		auto change = s->paused ? Paused : Playing;
		lock.unlock();
		PlaybackChanged( Ready );
		PlaybackChanged( change );
	}
	else if( msg->GetCode() == resizeSlot )
	{
		Lock lock( s->mutex );
		if( s->allocate < 0 )
			return;
		auto &slot = s->slots[s->allocate];
		try
		{
			slot.image.reset( new Bitmap( slot.w, slot.h, CS_RGB32,
				Bitmap::SHARE_FRAMEBUFFER | Bitmap::NO_ALPHA_CHANNEL | Bitmap::PREALLOCATE ) );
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
	bool fresh = !s->stop && s->pending >= 0 && s->playing();
	auto audio = s->sound ? s->sound->Stats() : s->stats.audio;
	if( fresh && !s->preview && s->sound && s->front >= 0 )
	{
		auto &next = s->slots[s->pending];
		// A queued paint can be arbitrarily stale after restore.
		if( audio.timeUs >= next.pts + next.frameUs )
		{
			s->pending = -1;
#ifdef PLAYBACK_TRACE
			trace::stats.latePaint.add( audio.timeUs-next.pts );
#endif
			++s->stats.dropped;
			s->changed.notify_all();
			fresh = false;
		}
	}
	if( fresh )
	{
		// Paused previews consume exactly one picture. Leave the audio
		// endpoint frozen until Pause(false), even on the last frame.
		if( s->preview && s->paused )
			s->primed = true;
		s->preview = false;
		s->front = s->pending;
		s->requested = -1;
	}
	auto bounds = GetBounds();
	if( s->front < 0 )
	{
		FillRect( bounds );
		if( !s->stop && s->stats.audioOnly )
		{
			VideoOverlayFrame overlay{ bounds, audio.timeUs, 0, s->durationUs, s->requested, s->paused,
				s->stats.finished, s->stats.volume, audio.error, s->stats.muted, audio.rate > 0, true };
			overlay.playbackUs = audio.timeUs;
			lock.unlock();
			PaintOverlay( overlay );
			SetDrawingMode( DM_COPY );
			SetFgColor( 0,0,0 );
			GetWindow()->Sync();
		}
		return;
	}
	auto &slot = s->slots[s->front];
	VideoOverlayFrame overlay{ {}, slot.pts, slot.frameUs, s->durationUs, s->requested, s->paused, s->stats.finished,
	                           s->stats.volume, s->stats.audio.error, s->stats.muted, bool( s->sound ) || s->stats.audio.rate > 0 };
	overlay.playbackUs = s->playbackTime( audio, slot.pts );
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
#ifdef VIDEO_TIMINGS
	auto submitted = Clock::now();
#endif
	GetWindow()->Sync();
#ifdef VIDEO_TIMINGS
	auto completed = Clock::now();
#endif
	lock.lock();
	if( fresh )
	{
		s->pending = -1;
		s->stats.lastUs = since( s->started );
		if( !s->stats.displayed++ )
			s->stats.firstUs = s->stats.lastUs;
		s->stats.drawUs += since( start );
#ifdef VIDEO_TIMINGS
		auto us = []( auto t ) { return duration_cast<microseconds>( t ).count(); };
		recordPresentation( dw, dh, s->conversion, us( start-s->posted ), us( completed-start ),
		                    us( completed-submitted ), us( completed.time_since_epoch() ),
		                    s->sound ? s->sound->Stats().timeUs-slot.pts : 0 );
#endif
		s->stats.positionUs = slot.pts;
		s->stats.width = slot.w;
		s->stats.height = slot.h;
		s->changed.notify_all();
	}
	else
		++s->stats.repaints;
}
